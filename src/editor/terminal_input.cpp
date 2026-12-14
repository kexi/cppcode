#include "editor/terminal.hpp"

#include <QApplication>
#include <QClipboard>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QScrollBar>

namespace cppcode {
namespace {
#ifdef Q_OS_MACOS
constexpr auto control = Qt::MetaModifier;
constexpr auto clipboard = Qt::ControlModifier;
#else
constexpr auto control = Qt::ControlModifier;
constexpr auto clipboard = Qt::ControlModifier | Qt::ShiftModifier;
#endif
VTermKey special(int key) {
    const bool function = key >= Qt::Key_F1 && key <= Qt::Key_F35;
    if (function)
        return static_cast<VTermKey>(VTERM_KEY_FUNCTION(1 + key - Qt::Key_F1));
    switch (key) {
    case Qt::Key_Return:
    case Qt::Key_Enter:
        return VTERM_KEY_ENTER;
    case Qt::Key_Tab:
    case Qt::Key_Backtab:
        return VTERM_KEY_TAB;
    case Qt::Key_Backspace:
        return VTERM_KEY_BACKSPACE;
    case Qt::Key_Escape:
        return VTERM_KEY_ESCAPE;
    case Qt::Key_Up:
        return VTERM_KEY_UP;
    case Qt::Key_Down:
        return VTERM_KEY_DOWN;
    case Qt::Key_Left:
        return VTERM_KEY_LEFT;
    case Qt::Key_Right:
        return VTERM_KEY_RIGHT;
    case Qt::Key_Insert:
        return VTERM_KEY_INS;
    case Qt::Key_Delete:
        return VTERM_KEY_DEL;
    case Qt::Key_Home:
        return VTERM_KEY_HOME;
    case Qt::Key_End:
        return VTERM_KEY_END;
    case Qt::Key_PageUp:
        return VTERM_KEY_PAGEUP;
    case Qt::Key_PageDown:
        return VTERM_KEY_PAGEDOWN;
    default:
        return VTERM_KEY_NONE;
    }
}
} // namespace

void Terminal::follow() {
    anchor_ = end_ = -1;
    verticalScrollBar()->setValue(historySize());
    viewport()->update();
}

void Terminal::sendText(const QString& text, bool paste) {
    follow();
    if (paste)
        vterm_keyboard_start_paste(vt_);
    pty_.send(text.toUtf8());
    if (paste)
        vterm_keyboard_end_paste(vt_);
}
void Terminal::copy() const {
    const auto value = selectedText();
    const bool selected = !value.isEmpty();
    if (selected)
        QApplication::clipboard()->setText(value);
}
void Terminal::paste() {
    auto value = QApplication::clipboard()->text();
    const bool oversized = value.toUtf8().size() > 1024 * 1024;
    if (oversized) {
        emit failed("端末への貼り付けは 1 MiB までです。");
        return;
    }
    value.remove(QChar(0x1b));
    value.replace("\r\n", "\n").replace('\n', '\r');
    sendText(value, true);
}
bool Terminal::event(QEvent* event) {
    const bool shortcut = event->type() == QEvent::ShortcutOverride;
    const bool pressed = event->type() == QEvent::KeyPress;
    if (shortcut || pressed) {
        auto* key = static_cast<QKeyEvent*>(event);
        const auto mods = key->modifiers();
        const bool intercept =
            (mods.testFlag(control) && key->key() != Qt::Key_QuoteLeft) ||
            (mods == clipboard && (key->key() == Qt::Key_C || key->key() == Qt::Key_V)) ||
            (mods == Qt::NoModifier && special(key->key()) != VTERM_KEY_NONE);
        if (intercept) {
            if (pressed)
                keyPressEvent(key);
            key->accept();
            return true;
        }
    }
    return QAbstractScrollArea::event(event);
}
void Terminal::keyPressEvent(QKeyEvent* event) {
    const auto mods = event->modifiers();
    const auto key = event->key();
    const bool copying = mods == clipboard && key == Qt::Key_C;
    if (copying) {
        copy();
        return;
    }
    const bool pasting = mods == clipboard && key == Qt::Key_V;
    if (pasting) {
        paste();
        return;
    }
    const bool scrolling =
        mods == Qt::ShiftModifier && (key == Qt::Key_PageUp || key == Qt::Key_PageDown);
    if (scrolling) {
        verticalScrollBar()->triggerAction(key == Qt::Key_PageUp
                                               ? QAbstractSlider::SliderPageStepSub
                                               : QAbstractSlider::SliderPageStepAdd);
        return;
    }
    follow();
    const bool ctrl = mods.testFlag(control);
    const bool alt = mods.testFlag(Qt::AltModifier);
    const auto modifiers =
        static_cast<VTermModifier>((ctrl ? VTERM_MOD_CTRL : 0) | (alt ? VTERM_MOD_ALT : 0) |
                                   (mods.testFlag(Qt::ShiftModifier) ? VTERM_MOD_SHIFT : 0));
    const auto action = special(key);
    const bool mapped = action != VTERM_KEY_NONE;
    if (mapped) {
        vterm_keyboard_key(vt_, action, modifiers);
        return;
    }
    const bool chord = ctrl && key >= Qt::Key_Space && key <= Qt::Key_AsciiTilde;
    if (chord) {
        // Qt reports capital key codes. Passing them to libvterm would encode
        // Control+C as a CSI-u sequence instead of the terminal's interrupt byte.
        const bool asciiControl =
            key == Qt::Key_Space || (key >= Qt::Key_At && key <= Qt::Key_Underscore);
        if (asciiControl) {
            QByteArray bytes;
            if (alt)
                bytes.append('\x1b');
            bytes.append(char(key & 31));
            pty_.send(bytes);
        } else
            vterm_keyboard_unichar(vt_, key, modifiers);
        return;
    }
    const auto typed = event->text();
    const bool printable = !typed.isEmpty() && typed[0].unicode() >= 0x20;
    if (printable) {
        const bool meta = alt && typed.size() == 1 && typed[0].unicode() <= 0x7e;
        if (meta)
            vterm_keyboard_unichar(vt_, typed[0].unicode(), VTERM_MOD_ALT);
        else
            sendText(typed, false);
    }
}
void Terminal::inputMethodEvent(QInputMethodEvent* event) {
    preedit_ = event->preeditString();
    const auto committed = event->commitString();
    const bool entered = !committed.isEmpty();
    if (entered)
        sendText(committed, false);
    viewport()->update();
    event->accept();
}
QVariant Terminal::inputMethodQuery(Qt::InputMethodQuery query) const {
    const bool cursor = query == Qt::ImCursorRectangle;
    if (cursor)
        return cursorRect();
    return QAbstractScrollArea::inputMethodQuery(query);
}
int Terminal::indexAt(QPoint point) const {
    const auto x = std::clamp((point.x() - 8) / cellWidth_, 0, columns_ - 1);
    const auto y = std::clamp((point.y() - 4) / cellHeight_, 0, rows_ - 1);
    return (verticalScrollBar()->value() + y) * columns_ + x;
}
void Terminal::mousePressEvent(QMouseEvent* event) {
    const bool select = event->button() == Qt::LeftButton;
    if (select) {
        setFocus();
        anchor_ = end_ = indexAt(event->pos());
        viewport()->update();
    }
}
void Terminal::mouseMoveEvent(QMouseEvent* event) {
    const bool dragging = event->buttons().testFlag(Qt::LeftButton) && anchor_ >= 0;
    if (dragging) {
        end_ = indexAt(event->pos());
        viewport()->update();
    }
}
void Terminal::contextMenuEvent(QContextMenuEvent* event) {
    QMenu menu;
    auto* copyAction = menu.addAction("コピー", this, &Terminal::copy);
    copyAction->setEnabled(!selectedText().isEmpty());
    menu.addAction("貼り付け", this, &Terminal::paste);
    menu.exec(event->globalPos());
}
void Terminal::focusInEvent(QFocusEvent* event) {
    QAbstractScrollArea::focusInEvent(event);
    vterm_state_focus_in(state_);
    viewport()->update();
}
void Terminal::focusOutEvent(QFocusEvent* event) {
    QAbstractScrollArea::focusOutEvent(event);
    vterm_state_focus_out(state_);
    viewport()->update();
}
} // namespace cppcode
