#include "app/suggestions.hpp"

#include "app/icons.hpp"
#include "app/theme.hpp"
#include "editor/code_editor.hpp"

#include <QHeaderView>
#include <QKeyEvent>
#include <QScreen>
#include <QScrollBar>

namespace cppcode {
Suggestions::Suggestions(CodeEditor* editor, QList<Candidate> items)
    : QTreeWidget(editor), editor_(editor), items_(std::move(items)),
      position_(editor->textCursor().position()), revision_(editor->buffer()->revision()) {
    setObjectName("suggestions");
    setAccessibleName("補完候補");
    setWindowFlags(Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setFocusPolicy(Qt::NoFocus);
    setRootIsDecorated(false);
    setIndentation(0);
    setColumnCount(2);
    setHeaderHidden(true);
    setUniformRowHeights(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setSelectionMode(SingleSelection);
    setSelectionBehavior(SelectRows);
    setMouseTracking(true);
    setIconSize({15, 15});
    setStyleSheet(
        QString("QTreeWidget#suggestions { background: %1; border: 1px solid %2; padding: 3px; }"
                "QTreeWidget#suggestions::item { height: 25px; padding: 0 4px; }"
                "QTreeWidget#suggestions::item:selected { color: %3; background: %4; }")
            .arg(colors().raised.name(), colors().stroke.name(), colors().text.name(),
                 colors().selection.name()));
    for (const auto& entry : std::as_const(items_)) {
        auto* row = new QTreeWidgetItem(this, {entry.label, entry.detail});
        row->setIcon(0, icon(entry.icon, colors().accent));
        row->setForeground(1, colors().muted);
        row->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        row->setToolTip(0, (entry.label + "\n" + entry.detail).toHtmlEscaped());
    }
    setCurrentItem(topLevelItem(0));
    editor->installEventFilter(this);
    connect(this, &QTreeWidget::itemClicked, this, [this] { acceptCurrent(); });
    connect(editor, &QPlainTextEdit::cursorPositionChanged, this, &Suggestions::dismiss);
    connect(editor, &QPlainTextEdit::selectionChanged, this, &Suggestions::dismiss);
    connect(editor->verticalScrollBar(), &QScrollBar::valueChanged, this, &Suggestions::dismiss);
    connect(editor->horizontalScrollBar(), &QScrollBar::valueChanged, this, &Suggestions::dismiss);
    connect(editor->document(), &QTextDocument::contentsChange, this,
            [this](int, int removed, int added) {
                const bool changed = removed || added;
                if (changed)
                    dismiss();
            });
}

void Suggestions::showNearCursor() {
    const QRect bounds = editor_->screen()->availableGeometry().adjusted(5, 5, -5, -5);
    const QRect cursor = editor_->cursorRect();
    auto anchor = editor_->viewport()->mapToGlobal(cursor.bottomLeft());
    const int width = std::min(bounds.width(), 480);
    const int height = std::min(bounds.height(), std::min(topLevelItemCount(), 10) * 25 + 12);
    const bool below = anchor.y() + height <= bounds.bottom();
    const int y = below ? anchor.y() + 2 : anchor.y() - cursor.height() - height;
    resize(width, height);
    setColumnWidth(0, width * 2 / 3);
    move(std::clamp(anchor.x(), bounds.left(), bounds.right() - width + 1),
         std::clamp(y, bounds.top(), bounds.bottom() - height + 1));
    show();
}

void Suggestions::dismiss() {
    if (editor_)
        editor_->removeEventFilter(this);
    hide();
    deleteLater();
}

void Suggestions::acceptCurrent() {
    const auto index = indexOfTopLevelItem(currentItem());
    const bool valid = index >= 0 && index < items_.size() && editor_ &&
                       position_ == editor_->textCursor().position() &&
                       revision_ == editor_->buffer()->revision();
    dismiss();
    if (!valid)
        return;
    const auto entry = items_.at(index);
    editor_->insertCompletion(entry.insertion, entry.additional, entry.snippet);
}

bool Suggestions::eventFilter(QObject* watched, QEvent* event) {
    const bool active = editor_ && watched == editor_ && isVisible();
    if (!active)
        return QTreeWidget::eventFilter(watched, event);
    const bool blurred = event->type() == QEvent::FocusOut || event->type() == QEvent::Hide ||
                         event->type() == QEvent::MouseButtonPress ||
                         event->type() == QEvent::InputMethod;
    if (blurred)
        dismiss();
    const bool key = event->type() == QEvent::KeyPress;
    if (!key)
        return false;
    auto* pressed = static_cast<QKeyEvent*>(event);
    const int code = pressed->key();
    const bool accept = code == Qt::Key_Enter || code == Qt::Key_Return || code == Qt::Key_Tab;
    if (accept) {
        acceptCurrent();
        return true;
    }
    const bool cancel = code == Qt::Key_Escape;
    if (cancel) {
        dismiss();
        return true;
    }
    const int delta = code == Qt::Key_Up         ? -1
                      : code == Qt::Key_Down     ? 1
                      : code == Qt::Key_PageUp   ? -8
                      : code == Qt::Key_PageDown ? 8
                                                 : 0;
    const bool navigation = delta != 0 && pressed->modifiers() == Qt::NoModifier;
    if (!navigation)
        return false;
    const int count = topLevelItemCount();
    const bool empty = count == 0;
    if (empty)
        return false;
    const int index = (indexOfTopLevelItem(currentItem()) + delta % count + count) % count;
    setCurrentItem(topLevelItem(index));
    scrollToItem(currentItem());
    return true;
}
} // namespace cppcode
