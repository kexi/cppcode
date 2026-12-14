#pragma once
#include <QColor>
#include <QImage>
#include <QPoint>
#include <QRect>
#include <QVector>
#include <memory>

class QWidget;

namespace cppcode {
struct Layer {
    QRect bounds;
    QColor color;
    QImage image;
};

struct Scene {
    QSize size;
    QColor background;
    QVector<Layer> layers;
    void fill(const QRect& pixels, const QColor& color);
    void tile(const QPoint& origin, const QImage& pixels);
    QImage rasterize() const;
};

class Canvas {
public:
    virtual ~Canvas() = default;
    virtual QString device() const = 0;
    virtual bool present(const Scene& scene, qreal scale) = 0;
    virtual QImage readback(const Scene& scene) = 0;
    virtual void hide() = 0;
    static std::unique_ptr<Canvas> create(QWidget* viewport, QString& error);
};
} // namespace cppcode
