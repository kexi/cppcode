#pragma once
#include <QColor>
#include <QIcon>

class QToolButton;
class QLabel;
namespace cppcode {
QIcon icon(const QString& name, QColor color = {});
QIcon fileIcon(const QString& name);
QToolButton* toolButton(const QString& iconId, const QString& label, QWidget* parent = nullptr,
                        int size = 17);
QLabel* label(const QString& text, const QString& style = {});
QWidget* rule();
} // namespace cppcode
