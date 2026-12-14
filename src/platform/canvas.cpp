#include "platform/canvas.hpp"

#include <QGuiApplication>
#include <QPainter>

namespace cppcode {
void Scene::fill(const QRect& pixels, const QColor& color) {
    const bool visible = pixels.intersects(QRect({}, size)) && color.alpha() > 0;
    if (visible)
        layers.push_back({pixels, color, {}});
}

void Scene::tile(const QPoint& origin, const QImage& pixels) {
    const bool visible = QRect(origin, pixels.size()).intersects(QRect({}, size));
    if (!visible)
        return;
    const bool premultiplied = pixels.format() == QImage::Format_ARGB32_Premultiplied;
    layers.push_back(
        {QRect(origin, pixels.size()),
         {},
         premultiplied ? pixels : pixels.convertToFormat(QImage::Format_ARGB32_Premultiplied)});
}

QImage Scene::rasterize() const {
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(background);
    QPainter painter(&image);
    for (const auto& layer : layers) {
        const bool solid = layer.image.isNull();
        if (solid)
            painter.fillRect(layer.bounds, layer.color);
        else
            painter.drawImage(layer.bounds, layer.image);
    }
    return image;
}

#ifdef CPPCODE_METAL4
std::unique_ptr<Canvas> createMetalCanvas(QWidget* viewport, QString& error);
#endif

std::unique_ptr<Canvas> Canvas::create(QWidget* viewport, QString& error) {
    error.clear();
#ifdef CPPCODE_METAL4
    const bool native = viewport == nullptr || QGuiApplication::platformName() == "cocoa";
    if (native)
        return createMetalCanvas(viewport, error);
    error = "画面のない環境では CPU で描画します。";
#else
    Q_UNUSED(viewport)
    error = "このビルドでは Metal 4 が無効です。";
#endif
    return {};
}
} // namespace cppcode
