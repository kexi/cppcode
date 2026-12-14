#include "platform/canvas.hpp"

#include <QPainter>
#include <QTest>
using namespace cppcode;

class CanvasTest : public QObject {
    Q_OBJECT
    static Scene sample(int n) {
        Scene scene{{320 + n, 146}, QColor("#131820"), {}};
        scene.fill(QRect(-40, 14, 340, 30), QColor("#253141"));
        scene.fill(QRect(24 + n, 14, 3, 30), QColor("#69dcb1"));
        QImage row(290, 34, QImage::Format_ARGB32_Premultiplied);
        row.fill(Qt::transparent);
        QPainter painter(&row);
        painter.setPen(QColor("#9ecefa"));
        painter.drawText(8, 20, QString("int main() { return %1; }  // 日本語").arg(n));
        painter.end();
        scene.tile({32, 16}, row);
        scene.tile({-11, 78}, row);
        scene.fill({22, 22, 114, 12}, QColor(10, 130, 224, 64));
        return scene;
    }
private slots:
    void clipsAndBlends() {
        const auto image = sample(0).rasterize();
        QCOMPARE(image.pixelColor(0, 0), QColor("#131820"));
        QCOMPARE(image.pixelColor(0, 18), QColor("#253141"));
        QCOMPARE(image.pixelColor(24, 15), QColor("#69dcb1"));
        QVERIFY(image.pixelColor(24, 26) != image.pixelColor(24, 15));
    }
    void metalMatchesRasterAfterReusingAllThreeFrames() {
        QString error;
        auto gpu = Canvas::create(nullptr, error);
        const bool require = qEnvironmentVariableIsSet("CPPCODE_REQUIRE_METAL");
        const bool unavailable = !gpu && !require;
        if (unavailable)
            QSKIP(qPrintable(error));
        QVERIFY2(gpu, qPrintable(error));
        qInfo() << "Metal 4:" << gpu->device();
        for (int i = 0; i < 12; ++i) {
            const auto scene = sample(i);
            const QImage cpu = scene.rasterize();
            const QImage actual = gpu->readback(scene);
            QCOMPARE(actual.size(), cpu.size());
            int maxDifference = 0;
            for (qsizetype p = 0; p < cpu.sizeInBytes(); ++p)
                maxDifference =
                    std::max(maxDifference, std::abs(cpu.constBits()[p] - actual.constBits()[p]));
            QVERIFY2(maxDifference <= 2,
                     qPrintable(QString("max channel difference %1").arg(maxDifference)));
        }
    }
};
QTEST_MAIN(CanvasTest)
#include "canvas_test.moc"
