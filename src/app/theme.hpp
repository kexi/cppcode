#pragma once

#include <QColor>
#include <QFont>
#include <QString>

namespace cppcode {
struct Colors {
    QColor base, sidebar, rail, raised, hover, stroke, text, muted, faint, accent, accentText,
        selection;
    QColor keyword, function, type, string, number, comment, variable, red, yellow, blue;
    bool light;
};
const Colors& colors();
void setTheme(const QString& name);
QString themeName();
QFont editorFont(int size);
QString styleSheet();
} // namespace cppcode
