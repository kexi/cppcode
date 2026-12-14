#include "platform/canvas.hpp"

#import <AppKit/AppKit.h>
#import <Metal/Metal.h>
#include <QWidget>
#import <QuartzCore/CAMetalLayer.h>
#import <QuartzCore/CATransaction.h>
#include <array>
#include <atomic>
#include <cstring>
#include <simd/simd.h>

namespace cppcode {
#if __MAC_OS_X_VERSION_MAX_ALLOWED >= 260000
namespace {
// Pixel coordinates and premultiplied BGRA are shared with the Qt raster fallback.
// The atlas is one buffer of variable-height strips, so wrapped lines need no texture padding.
constexpr auto shader = R"metal(
#include <metal_stdlib>
using namespace metal;

struct Patch {
    float4 rectangle;
    float4 tint;
    uint4 image;
};
struct Raster {
    float4 position [[position]];
    float2 uv;
    float4 tint [[flat]];
    uint4 image [[flat]];
};
vertex Raster compose(uint corner [[vertex_id]], uint instance [[instance_id]],
                      device const Patch* patches [[buffer(0)]]) {
    const Patch item = patches[instance];
    float2 uv = float2(corner & 1u, corner >> 1u);
    Raster out;
    out.position = float4(item.rectangle.xy + uv * item.rectangle.zw, 0.f, 1.f);
    out.uv = uv;
    out.tint = item.tint;
    out.image = item.image;
    return out;
}
fragment float4 shade(Raster in [[stage_in]], device const uchar4* atlas [[buffer(1)]]) {
    if (in.image.y == 0u) return in.tint;
    uint2 size = in.image.yz;
    uint2 pos = min(uint2(in.uv * float2(size)), size - 1u);
    return float4(atlas[in.image.x + pos.y * in.image.w + pos.x].bgra) / 255.f;
}
)metal";

struct alignas(16) Patch {
    simd_float4 rectangle;
    simd_float4 tint;
    simd_uint4 image;
};
static_assert(sizeof(Patch) == 48);

struct API_AVAILABLE(macos(26.0)) Frame {
    id<MTL4CommandAllocator> allocator = nil;
    id<MTL4CommandBuffer> commands = nil;
    id<MTL4ArgumentTable> table = nil;
    id<MTLResidencySet> residents = nil;
    id<MTLBuffer> geometry = nil;
    id<MTLBuffer> atlas = nil;
    QHash<qsizetype, qint64> keys;
    uint64_t fence = 0;
};

API_AVAILABLE(macos(26.0))
id<MTLRenderPipelineState> makePipeline(id<MTLDevice> device, NSError** failure) {
    id<MTL4Compiler> compiler = [device newCompilerWithDescriptor:[MTL4CompilerDescriptor new]
                                                            error:failure];
    const bool missing = compiler == nil;
    if (missing)
        return nil;
    MTL4LibraryDescriptor* source = [MTL4LibraryDescriptor new];
    source.source = [NSString stringWithUTF8String:shader];
    id<MTLLibrary> library = [compiler newLibraryWithDescriptor:source error:failure];
    const bool compiled = library != nil;
    if (!compiled)
        return nil;

    auto function = [library](NSString* name) {
        MTL4LibraryFunctionDescriptor* entry = [MTL4LibraryFunctionDescriptor new];
        entry.library = library;
        entry.name = name;
        return entry;
    };
    MTL4RenderPipelineDescriptor* pipeline = [MTL4RenderPipelineDescriptor new];
    pipeline.vertexFunctionDescriptor = function(@"compose");
    pipeline.fragmentFunctionDescriptor = function(@"shade");
    auto* attachment = pipeline.colorAttachments[0];
    attachment.pixelFormat = MTLPixelFormatBGRA8Unorm;
    attachment.blendingState = MTL4BlendStateEnabled;
    attachment.sourceRGBBlendFactor = MTLBlendFactorOne;
    attachment.sourceAlphaBlendFactor = MTLBlendFactorOne;
    attachment.destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    attachment.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    return [compiler newRenderPipelineStateWithDescriptor:pipeline
                                      compilerTaskOptions:nil
                                                    error:failure];
}

class API_AVAILABLE(macos(26.0)) MetalCanvas final : public Canvas {
public:
    ~MetalCanvas() override {
        [layer_ removeFromSuperlayer];
        // Metal 4 does not retain the resources referenced via GPU addresses.
        const bool pending = serial_ > 0 && timeline_.signaledValue < serial_;
        if (pending)
            [timeline_ waitUntilSignaledValue:serial_ timeoutMS:2000];
    }

    bool setup(QWidget* viewport, QString& error) {
        device_ = MTLCreateSystemDefaultDevice();
        const bool supported = device_ != nil && [device_ supportsFamily:MTLGPUFamilyMetal4];
        if (!supported) {
            error = "Metal 4 対応 GPU が見つかりません。";
            return false;
        }
        NSError* failure = nil;
        queue_ = [device_ newMTL4CommandQueue];
        timeline_ = [device_ newSharedEvent];
        pipeline_ = makePipeline(device_, &failure);
        const bool ready = queue_ && timeline_ && pipeline_;
        if (!ready) {
            error = failure ? QString::fromNSString(failure.localizedDescription)
                            : "Metal 4 の初期化に失敗しました。";
            return false;
        }

        MTL4ArgumentTableDescriptor* desc = [MTL4ArgumentTableDescriptor new];
        desc.maxBufferBindCount = 2;
        desc.initializeBindings = YES;
        for (auto& frame : frames_) {
            frame.allocator = [device_ newCommandAllocator];
            frame.commands = [device_ newCommandBuffer];
            frame.table = [device_ newArgumentTableWithDescriptor:desc error:&failure];
            frame.residents = [device_ newResidencySetWithDescriptor:[MTLResidencySetDescriptor new]
                                                               error:&failure];
            const bool valid = frame.allocator && frame.commands && frame.table && frame.residents;
            if (!valid) {
                error = "Metal 4 用の描画リソースを確保できません。";
                return false;
            }
        }
        const bool offscreen = viewport == nullptr;
        if (offscreen)
            return true;
        NSView* view = (__bridge NSView*)reinterpret_cast<void*>(viewport->winId());
        view.wantsLayer = YES;
        layer_ = [CAMetalLayer layer];
        layer_.device = device_;
        layer_.opaque = YES;
        layer_.pixelFormat = MTLPixelFormatBGRA8Unorm;
        layer_.framebufferOnly = YES;
        layer_.maximumDrawableCount = 3;
        layer_.hidden = YES;
        layer_.frame = view.bounds;
        [view.layer addSublayer:layer_];
        const bool attached = layer_.superlayer != nil && layer_.residencySet != nil;
        if (!attached) {
            error = "Metal レイヤーを接続できません。";
            return false;
        }
        [queue_ addResidencySet:layer_.residencySet];
        return true;
    }

    QString device() const override {
        return QString::fromNSString(device_.name);
    }

    void hide() override {
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        layer_.hidden = YES;
        [CATransaction commit];
    }

    bool present(const Scene& scene, qreal scale) override {
        @autoreleasepool {
            const bool invalid = !layer_ || scene.size.isEmpty() || failed_->load();
            if (invalid)
                return false;
            [CATransaction begin];
            [CATransaction setDisableActions:YES];
            layer_.contentsScale = scale;
            layer_.frame = layer_.superlayer.bounds;
            layer_.drawableSize = CGSizeMake(scene.size.width(), scene.size.height());
            layer_.hidden = NO;
            [CATransaction commit];
            id<CAMetalDrawable> drawable = [layer_ nextDrawable];
            return drawable && submit(scene, drawable.texture, drawable);
        }
    }

    QImage readback(const Scene& scene) override {
        @autoreleasepool {
            const bool empty = scene.size.isEmpty();
            if (empty)
                return {};
            auto* desc =
                [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                   width:scene.size.width()
                                                                  height:scene.size.height()
                                                               mipmapped:NO];
            desc.usage = MTLTextureUsageRenderTarget;
            desc.storageMode = MTLStorageModeShared;
            id<MTLTexture> target = [device_ newTextureWithDescriptor:desc];
            const bool done = target && submit(scene, target, nil) &&
                              [timeline_ waitUntilSignaledValue:serial_ timeoutMS:3000] &&
                              !failed_->load();
            if (!done)
                return {};
            QImage result(scene.size, QImage::Format_ARGB32_Premultiplied);
            [target getBytes:result.bits()
                 bytesPerRow:result.bytesPerLine()
                  fromRegion:MTLRegionMake2D(0, 0, target.width, target.height)
                 mipmapLevel:0];
            return result;
        }
    }

private:
    bool prepare(Frame& frame, const Scene& scene) {
        const bool busy = frame.fence && timeline_.signaledValue < frame.fence &&
                          ![timeline_ waitUntilSignaledValue:frame.fence timeoutMS:100];
        if (busy)
            return false;
        [frame.allocator reset];
        qsizetype bytes = 0;
        for (const auto& layer : scene.layers)
            bytes += layer.image.sizeInBytes();
        const auto vertices =
            static_cast<NSUInteger>(std::max<qsizetype>(1, scene.layers.size())) * sizeof(Patch);
        const auto storage = static_cast<NSUInteger>(std::max<qsizetype>(4, bytes));
        const bool tooLarge =
            storage > std::min<NSUInteger>(device_.maxBufferLength, 128 * 1024 * 1024);
        if (tooLarge)
            return false;
        const bool growGeometry = frame.geometry.length < vertices;
        if (growGeometry)
            frame.geometry = [device_ newBufferWithLength:vertices + 4096
                                                  options:MTLResourceStorageModeShared];
        const bool growAtlas = frame.atlas.length < storage;
        if (growAtlas) {
            frame.atlas = [device_ newBufferWithLength:storage + 65536
                                               options:MTLResourceStorageModeShared];
            frame.keys.clear();
        }
        const bool missing = !frame.atlas || !frame.geometry;
        if (missing)
            return false;
        auto* geometry = static_cast<Patch*>(frame.geometry.contents);
        auto* atlas = static_cast<char*>(frame.atlas.contents);
        const float dx = 2.f / static_cast<float>(scene.size.width());
        const float dy = -2.f / static_cast<float>(scene.size.height());
        qsizetype offset = 0;
        QHash<qsizetype, qint64> updated;
        for (const auto& layer : scene.layers) {
            const auto& b = layer.bounds;
            const auto& img = layer.image;
            Patch patch{};
            patch.rectangle = {
                dx * static_cast<float>(b.x()) - 1.f, dy * static_cast<float>(b.y()) + 1.f,
                dx * static_cast<float>(b.width()), dy * static_cast<float>(b.height())};
            const bool solid = img.isNull();
            if (solid) {
                const auto a = layer.color.alphaF();
                patch.tint = {layer.color.redF() * a, layer.color.greenF() * a,
                              layer.color.blueF() * a, a};
            } else {
                const bool dirty = frame.keys.value(offset, -1) != img.cacheKey();
                if (dirty)
                    std::memcpy(atlas + offset, img.constBits(), img.sizeInBytes());
                updated.insert(offset, img.cacheKey());
                patch.image = {static_cast<uint>(offset / 4), static_cast<uint>(img.width()),
                               static_cast<uint>(img.height()),
                               static_cast<uint>(img.bytesPerLine() / 4)};
                offset += img.sizeInBytes();
            }
            *geometry++ = patch;
        }
        frame.keys = std::move(updated);
        [frame.table setAddress:frame.geometry.gpuAddress atIndex:0];
        [frame.table setAddress:frame.atlas.gpuAddress atIndex:1];
        return true;
    }

    bool submit(const Scene& scene, id<MTLTexture> target, id<CAMetalDrawable> drawable) {
        auto& frame = frames_[serial_ % frames_.size()];
        const bool prepared = prepare(frame, scene);
        if (!prepared)
            return false;
        [frame.residents removeAllAllocations];
        [frame.residents addAllocation:frame.atlas];
        [frame.residents addAllocation:frame.geometry];
        const bool onScreen = drawable != nil;
        if (!onScreen)
            [frame.residents addAllocation:target];
        [frame.residents commit];
        auto* pass = [MTL4RenderPassDescriptor new];
        pass.renderTargetWidth = target.width;
        pass.renderTargetHeight = target.height;
        auto* color = pass.colorAttachments[0];
        color.texture = target;
        color.loadAction = MTLLoadActionClear;
        color.storeAction = MTLStoreActionStore;
        const auto& bg = scene.background;
        color.clearColor = MTLClearColorMake(bg.redF(), bg.greenF(), bg.blueF(), 1.0);

        [frame.commands beginCommandBufferWithAllocator:frame.allocator];
        [frame.commands useResidencySet:frame.residents];
        id<MTL4RenderCommandEncoder> encoder =
            [frame.commands renderCommandEncoderWithDescriptor:pass];
        const bool encoded = encoder != nil;
        if (!encoded) {
            [frame.commands endCommandBuffer];
            return false;
        }
        [encoder setRenderPipelineState:pipeline_];
        [encoder setArgumentTable:frame.table
                         atStages:MTLRenderStageVertex | MTLRenderStageFragment];
        const bool nonempty = !scene.layers.isEmpty();
        if (nonempty)
            [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip
                        vertexStart:0
                        vertexCount:4
                      instanceCount:scene.layers.size()];
        [encoder endEncoding];
        [frame.commands endCommandBuffer];
        auto* options = [MTL4CommitOptions new];
        auto failed = failed_;
        [options addFeedbackHandler:^(id<MTL4CommitFeedback> feedback) {
            const bool bad = feedback.error != nil;
            if (bad) {
                failed->store(true);
                qWarning() << "Metal 4"
                           << QString::fromNSString(feedback.error.localizedDescription);
            }
        }];
        if (onScreen)
            [queue_ waitForDrawable:drawable];
        id<MTL4CommandBuffer> buffers[] = {frame.commands};
        [queue_ commit:buffers count:1 options:options];
        if (onScreen) {
            [queue_ signalDrawable:drawable];
            [drawable present];
        }
        frame.fence = ++serial_;
        [queue_ signalEvent:timeline_ value:serial_];
        return true;
    }

    id<MTLDevice> device_ = nil;
    id<MTL4CommandQueue> queue_ = nil;
    id<MTLSharedEvent> timeline_ = nil;
    id<MTLRenderPipelineState> pipeline_ = nil;
    CAMetalLayer* layer_ = nil;
    std::array<Frame, 3> frames_{};
    uint64_t serial_ = 0;
    std::shared_ptr<std::atomic_bool> failed_ = std::make_shared<std::atomic_bool>(false);
};
} // namespace
#endif

std::unique_ptr<Canvas> createMetalCanvas(QWidget* viewport, QString& error) {
#if __MAC_OS_X_VERSION_MAX_ALLOWED >= 260000
    if (@available(macOS 26.0, *)) {
        auto canvas = std::make_unique<MetalCanvas>();
        const bool ready = canvas->setup(viewport, error);
        if (!ready)
            return {};
        return canvas;
    }
#else
    Q_UNUSED(viewport)
#endif
    error = "Metal 4 には macOS 26 以降と対応 SDK が必要です。";
    return {};
}
} // namespace cppcode
