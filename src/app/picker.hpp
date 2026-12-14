#pragma once
#include <QDialog>
#include <QIcon>
#include <functional>
class QLineEdit;
class QListWidget;

namespace cppcode {
struct Choice {
    QString id;
    QString title;
    QString detail;
    QString icon;
    QString shortcut;
};
class Picker final : public QDialog {
public:
    using Accept = std::function<void(const QString&, const QString&)>;
    Picker(QWidget* parent, QString prompt, QList<Choice> choices, Accept accept,
           bool paths = false);
    void popup();
    QString current() const;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void filter();
    void choose();
    QLineEdit* input_;
    QListWidget* list_;
    QList<Choice> items_;
    Accept accept_;
    bool paths_;
};
} // namespace cppcode
