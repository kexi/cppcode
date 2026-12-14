#include "app/automation.hpp"
#include "app/main_window.hpp"
#include "editor/terminal.hpp"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QApplication>
#include <QInputMethodEvent>
#include <QJsonArray>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPlainTextEdit>

namespace cppcode {
namespace {
QJsonObject inspect(QWidget* widget) {
    QJsonObject data{{"target", widget->objectName()},
                     {"type", widget->metaObject()->className()},
                     {"visible", widget->isVisible()},
                     {"enabled", widget->isEnabled()},
                     {"focused", widget->hasFocus()}};
    const auto* button = qobject_cast<QAbstractButton*>(widget);
    if (button) {
        data.insert("text", button->text());
        data.insert("checked", button->isChecked());
    }
    const auto* field = qobject_cast<QLineEdit*>(widget);
    const bool readable = field && field->echoMode() == QLineEdit::Normal;
    if (readable)
        data.insert("text", field->text());
    const auto* label = qobject_cast<QLabel*>(widget);
    if (label)
        data.insert("text", label->text());
    const auto* text = qobject_cast<QPlainTextEdit*>(widget);
    if (text)
        data.insert("text", text->toPlainText());
    const auto* terminal = qobject_cast<Terminal*>(widget);
    if (terminal)
        data.insert("text", terminal->text());
    const auto* table = qobject_cast<QAbstractItemView*>(widget);
    const bool hasRows = table && table->model();
    if (hasRows) {
        QJsonArray rows;
        const auto parent = table->rootIndex();
        const auto* model = table->model();
        const int size = std::min(1000, model->rowCount(parent));
        for (int i = 0; i < size; ++i)
            rows.append(model->index(i, 0, parent).data().toString());
        data.insert("rows", rows);
    }
    return data;
}

bool clickRow(QAbstractItemView* view, int row) {
    const bool usable =
        view && view->model() && row >= 0 && row < view->model()->rowCount(view->rootIndex());
    if (!usable)
        return false;
    const auto index = view->model()->index(row, 0, view->rootIndex());
    view->scrollTo(index);
    const auto rect = view->visualRect(index);
    const bool shown = rect.isValid() && view->viewport()->rect().intersects(rect);
    if (!shown)
        return false;
    QPointer<QWidget> viewport = view->viewport();
    const auto pos = rect.intersected(viewport->rect()).center();
    const auto global = viewport->mapToGlobal(pos);
    QMouseEvent down(QEvent::MouseButtonPress, pos, global, Qt::LeftButton, Qt::LeftButton,
                     Qt::NoModifier);
    QMouseEvent up(QEvent::MouseButtonRelease, pos, global, Qt::LeftButton, Qt::NoButton,
                   Qt::NoModifier);
    QApplication::sendEvent(viewport, &down);
    if (viewport)
        QApplication::sendEvent(viewport, &up);
    return true;
}

bool sendKey(QWidget* target, const QString& text) {
    const auto sequence = QKeySequence::fromString(text, QKeySequence::PortableText);
    const bool valid = sequence.count() == 1 && sequence[0].key() != Qt::Key_unknown;
    if (!valid)
        return false;
    const auto code = sequence[0].key();
    const auto mods = sequence[0].keyboardModifiers();
    QString typed;
    const bool printable = code >= Qt::Key_Space && code <= Qt::Key_AsciiTilde &&
                           (mods == Qt::NoModifier || mods == Qt::ShiftModifier);
    if (printable) {
        const auto literal = QString(QChar(static_cast<ushort>(code)));
        typed = mods == Qt::NoModifier ? literal.toLower() : literal;
    }
    QPointer<QWidget> guarded = target;
    QKeyEvent press(QEvent::KeyPress, code, mods, typed);
    QKeyEvent release(QEvent::KeyRelease, code, mods, typed);
    QApplication::sendEvent(target, &press);
    if (guarded)
        QApplication::sendEvent(guarded, &release);
    return true;
}
} // namespace

QWidget* Automation::target(const QString& name) const {
    const bool active = name == "codeEditor";
    if (active)
        return window_.editor();
    const bool focused = name.isEmpty();
    if (focused) {
        auto* focus = QApplication::focusWidget();
        return focus ? focus : window_.editor();
    }
    const auto matches = window_.findChildren<QWidget*>(name);
    for (auto* widget : matches) {
        const bool shown = widget->isVisible();
        if (shown)
            return widget;
    }
    return matches.value(0);
}

Automation::Response Automation::interact() {
    auto* widget = target(params_.value("target").toString());
    if (!widget)
        return error("not_found", "操作対象がありません。");
    const bool query = method_ == "widget";
    if (query)
        return {inspect(widget), {}, {}};
    const bool available = widget->isVisible() && widget->isEnabled();
    if (!available)
        return error("blocked", "操作対象は非表示または無効です。");
    const bool focus = method_ == "focus";
    if (focus) {
        widget->setFocus(Qt::OtherFocusReason);
        return {};
    }
    const bool click = method_ == "click";
    if (click) {
        const bool row = params_.contains("row");
        if (row) {
            const bool clicked =
                clickRow(qobject_cast<QAbstractItemView*>(widget), params_.value("row").toInt());
            if (!clicked)
                return error("invalid_range", "指定した行をクリックできません。");
            return {};
        }
        auto* button = qobject_cast<QAbstractButton*>(widget);
        if (!button)
            return error("blocked", "ボタンを指定してください。");
        button->click();
        return {};
    }
    const bool key = method_ == "key";
    if (key) {
        const bool sent = sendKey(widget, params_.value("key").toString());
        if (!sent)
            return error("invalid_params", "認識できないキーです。");
        return {};
    }
    auto* edit = qobject_cast<QPlainTextEdit*>(widget);
    auto* line = qobject_cast<QLineEdit*>(widget);
    const auto text = params_.value("text").toString();
    auto* terminal = qobject_cast<Terminal*>(widget);
    const bool writable = ((edit && !edit->isReadOnly()) || (line && !line->isReadOnly()) ||
                           (terminal && terminal->running())) &&
                          text.isValidUtf16() && !text.contains(QChar::Null);
    if (!writable)
        return error("blocked", "書き込み可能な入力欄を指定してください。");
    QInputMethodEvent input;
    input.setCommitString(text);
    QApplication::sendEvent(widget, &input);
    return {};
}
} // namespace cppcode
