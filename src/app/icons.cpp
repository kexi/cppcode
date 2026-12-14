#include "app/icons.hpp"

#include "app/theme.hpp"
#include "core/files.hpp"

#include <QFrame>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QToolButton>

namespace cppcode {
namespace {
void draw(QPainter& p, const QString& name, QColor color) {
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(color, 1.65, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const auto line = [&](int x1, int y1, int x2, int y2) { p.drawLine(x1, y1, x2, y2); };
    const auto poly = [&](QPolygon pts) { p.drawPolyline(pts); };
    const auto circle = [&](int x, int y, int r) { p.drawEllipse(QPoint(x, y), r, r); };
    const auto box = [&](int x, int y, int w, int h) {
        p.drawRoundedRect(QRectF(x, y, w, h), 1.6, 1.6);
    };
    const auto key = name.section(':', 0, 0);
    if (const bool isLogo = key == "logo"; isLogo) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#61dac4"));
        p.drawPolygon(
            QPolygon{{10, 1}, {2, 6}, {2, 18}, {10, 23}, {10, 18}, {6, 15}, {6, 9}, {10, 6}});
        p.setBrush(QColor("#78aefc"));
        p.drawPolygon(
            QPolygon{{14, 1}, {22, 6}, {22, 18}, {14, 23}, {14, 18}, {18, 15}, {18, 9}, {14, 6}});
        p.setPen(QPen(QColor("#e0edf8"), 1.8, Qt::SolidLine, Qt::RoundCap));
        line(13, 8, 10, 16);
    } else if (const bool isFiles = key == "files"; isFiles) {
        box(8, 7, 12, 14);
        poly({{5, 17}, {3, 17}, {3, 3}, {15, 3}, {15, 4}});
    } else if (const bool isFile = key == "file" || key == "new"; isFile) {
        poly({{5, 2}, {14, 2}, {19, 7}, {19, 22}, {5, 22}, {5, 2}});
        poly({{14, 2}, {14, 7}, {19, 7}});
        if (const bool isNew = key == "new"; isNew) {
            line(8, 14, 16, 14);
            line(12, 10, 12, 18);
        }
    } else if (const bool isSearch = key == "search"; isSearch) {
        circle(10, 10, 7);
        line(15, 15, 21, 21);
    } else if (const bool isBranch = key == "branch"; isBranch) {
        circle(6, 5, 2);
        circle(6, 19, 2);
        circle(18, 5, 2);
        line(6, 7, 6, 17);
        QPainterPath path;
        path.moveTo(18, 7);
        path.cubicTo(18, 15, 6, 10, 6, 17);
        p.drawPath(path);
    } else if (const bool isExtensions = key == "extensions"; isExtensions) {
        box(3, 4, 7, 7);
        box(3, 14, 7, 7);
        box(13, 14, 7, 7);
        p.translate(17, 6);
        p.rotate(30);
        box(-3, -3, 6, 6);
    } else if (const bool isBug = key == "bug"; isBug) {
        box(6, 7, 12, 13);
        line(12, 13, 12, 20);
        line(9, 7, 7, 3);
        line(15, 7, 17, 3);
        for (int y : {9, 13, 17}) {
            line(3, y, 6, y);
            line(18, y, 21, y);
        }
    } else if (const bool isPlay = key == "play"; isPlay) {
        p.setBrush(color);
        p.drawPolygon(QPolygon{{6, 4}, {20, 12}, {6, 20}});
    } else if (const bool isPause = key == "pause"; isPause) {
        line(8, 4, 8, 20);
        line(16, 4, 16, 20);
    } else if (const bool isStop = key == "stop"; isStop) {
        p.setBrush(color);
        box(5, 5, 14, 14);
    } else if (const bool isGear = key == "gear"; isGear) {
        circle(12, 12, 7);
        circle(12, 12, 3);
        p.translate(12, 12);
        for (int i = 0; i < 8; ++i) {
            line(0, 8, 0, 10);
            p.rotate(45);
        }
    } else if (const bool isFolder = key == "folder" || key == "open"; isFolder) {
        poly({{2, 20}, {2, 5}, {9, 5}, {11, 8}, {22, 8}, {22, 20}, {2, 20}});
        if (const bool isOpen = key == "open"; isOpen)
            line(2, 11, 22, 11);
    } else if (const bool isTerminal = key == "terminal"; isTerminal) {
        box(2, 4, 20, 16);
        poly({{6, 9}, {9, 12}, {6, 15}});
        line(12, 15, 17, 15);
    } else if (const bool isPanel = key == "panel" || key == "side" || key == "split"; isPanel) {
        box(2, 4, 20, 16);
        if (const bool isPanel = key == "panel"; isPanel)
            line(2, 14, 22, 14);
        else {
            const int x = key == "side" ? 9 : 12;
            line(x, 4, x, 20);
        }
    } else if (const bool isSettings = key == "settings"; isSettings) {
        for (int i = 0; i < 3; ++i) {
            const int y = 5 + i * 7;
            const int x = i == 1 ? 16 : 8;
            line(3, y, x - 2, y);
            circle(x, y, 2);
            line(x + 2, y, 21, y);
        }
    } else if (const bool isAdd = key == "add"; isAdd) {
        line(5, 12, 19, 12);
        line(12, 5, 12, 19);
    } else if (const bool isMinus = key == "minus"; isMinus) {
        line(5, 12, 19, 12);
    } else if (const bool isClose = key == "close"; isClose) {
        line(6, 6, 18, 18);
        line(6, 18, 18, 6);
    } else if (const bool isError = key == "error"; isError) {
        circle(12, 12, 9);
        line(9, 9, 15, 15);
        line(9, 15, 15, 9);
    } else if (const bool isWarning = key == "warning"; isWarning) {
        p.drawPolygon(QPolygon{{12, 3}, {22, 20}, {2, 20}});
        line(12, 9, 12, 13);
        line(12, 16, 12, 17);
    } else if (const bool isInfo = key == "info"; isInfo) {
        circle(12, 12, 9);
        line(12, 11, 12, 16);
        line(12, 7, 12, 8);
    } else if (const bool isCheck = key == "check"; isCheck) {
        poly({{4, 12}, {10, 18}, {20, 6}});
    } else if (const bool isBack =
                   key == "back" || key == "forward" || key == "up" || key == "down";
               isBack) {
        p.translate(12, 12);
        p.rotate(key == "forward" ? 180 : key == "up" ? 90 : key == "down" ? 270 : 0);
        line(-8, 0, 8, 0);
        poly({{-2, -6}, {-8, 0}, {-2, 6}});
    } else if (const bool isChevron = key == "chevron"; isChevron) {
        poly({{8, 5}, {15, 12}, {8, 19}});
    } else if (const bool isRefresh = key == "refresh"; isRefresh) {
        p.drawArc(4, 4, 16, 16, 45 * 16, 280 * 16);
        poly({{20, 3}, {20, 9}, {14, 9}});
    } else if (const bool isSave = key == "save"; isSave) {
        poly({{4, 3}, {17, 3}, {21, 7}, {21, 21}, {3, 21}, {3, 3}, {4, 3}});
        box(7, 13, 10, 8);
        poly({{8, 3}, {8, 9}, {15, 9}, {15, 3}});
    } else if (const bool isCode = key == "code"; isCode) {
        poly({{8, 6}, {2, 12}, {8, 18}});
        poly({{16, 6}, {22, 12}, {16, 18}});
        line(14, 4, 10, 20);
    } else if (const bool isOutline = key == "outline"; isOutline) {
        for (int y : {5, 12, 19}) {
            circle(4, y, 1);
            line(9, y, 21, y);
        }
    } else if (const bool isBuild = key == "build"; isBuild) {
        poly({{3, 18}, {14, 7}, {17, 10}, {6, 21}, {3, 18}});
        poly({{10, 6}, {15, 2}, {22, 9}, {18, 13}, {10, 6}});
    } else if (const bool isTag = key == "tag"; isTag) {
        auto f = editorFont(14);
        f.setBold(true);
        p.setFont(f);
        p.drawText(QRectF(0, 0, 24, 24), Qt::AlignCenter, name.section(':', 1));
    } else {
        circle(12, 12, 8);
        line(9, 12, 15, 12);
    }
}
} // namespace
QIcon icon(const QString& name, QColor color) {
    const bool specified = color.isValid();
    if (!specified)
        color = colors().muted;
    static QHash<QString, QIcon> cache;
    const auto cacheKey = themeName() + name + color.name() + (specified ? "!" : "");
    const auto cached = cache.constFind(cacheKey);
    const bool found = cached != cache.cend();
    if (found)
        return cached.value();
    QIcon result;
    for (auto mode : {QIcon::Normal, QIcon::Active, QIcon::Selected, QIcon::Disabled}) {
        QPixmap image(64, 64);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        painter.scale(64. / 24., 64. / 24.);
        const auto tint = mode == QIcon::Disabled               ? colors().faint
                          : mode == QIcon::Selected             ? colors().accent
                          : mode == QIcon::Active && !specified ? colors().text
                                                                : color;
        draw(painter, name, tint);
        painter.end();
        result.addPixmap(image, mode);
    }
    cache.insert(cacheKey, result);
    return result;
}

QIcon fileIcon(const QString& name) {
    const auto id = languageId(name);
    const auto& c = colors();
    static const QHash<QString, QString> names{{"cpp", "C+"},        {"c", "C"},
                                               {"python", "Py"},     {"javascript", "JS"},
                                               {"typescript", "TS"}, {"json", "{}"},
                                               {"markdown", "M↓"},   {"cmake", "△"},
                                               {"nix", "N"},         {"rust", "R"},
                                               {"yaml", "Y"},        {"objective-cpp", "M+"},
                                               {"metal", "M"},       {"shellscript", ">_"},
                                               {"go", "Go"}};
    const bool isHeader = name.endsWith(".h") || name.endsWith(".hpp");
    const bool known = names.contains(id);
    if (!known)
        return icon("file");
    const auto tag = isHeader ? QString("H") : names.value(id);
    const auto tint = isHeader                               ? c.keyword
                      : id == "json" || id == "javascript"   ? c.yellow
                      : id == "rust"                         ? c.number
                      : id == "cmake" || id == "shellscript" ? c.accent
                                                             : c.blue;
    return icon("tag:" + tag, tint);
}

QToolButton* toolButton(const QString& iconId, const QString& title, QWidget* parent, int size) {
    auto* button = new QToolButton(parent);
    button->setProperty("iconId", iconId);
    button->setIcon(icon(iconId));
    button->setIconSize({size, size});
    button->setAccessibleName(title);
    button->setToolTip(title);
    button->setCursor(Qt::PointingHandCursor);
    button->setAutoRaise(true);
    button->setFocusPolicy(Qt::NoFocus);
    return button;
}
QLabel* label(const QString& text, const QString& style) {
    auto* widget = new QLabel;
    widget->setTextFormat(Qt::PlainText);
    widget->setText(text);
    widget->setObjectName(style);
    return widget;
}
QWidget* rule() {
    auto* widget = new QFrame;
    widget->setObjectName("rule");
    widget->setFixedHeight(1);
    return widget;
}
} // namespace cppcode
