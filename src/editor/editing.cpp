#include "editor/code_editor.hpp"
#include "editor/snippet.hpp"

#include <QApplication>
#include <QClipboard>
#include <QKeyEvent>
#include <QTextCursor>
#include <utility>

namespace cppcode {
namespace {
QString whitespace(const QString& text) {
    qsizetype n = 0;
    while (n < text.size() && (text.at(n) == ' ' || text.at(n) == '\t'))
        ++n;
    return text.left(n);
}
QString selectedText(const QTextCursor& cursor) {
    return cursor.selectedText().replace(QChar::ParagraphSeparator, QChar('\n'));
}
} // namespace

QString CodeEditor::word() const {
    auto c = textCursor();
    const bool selected = c.hasSelection();
    if (!selected)
        c.select(QTextCursor::WordUnderCursor);
    return selectedText(c);
}

QString CodeEditor::prefix() const {
    auto c = textCursor();
    const auto text = c.block().text();
    const int end = c.positionInBlock();
    int begin = end;
    while (begin > 0 && (text.at(begin - 1).isLetterOrNumber() || text.at(begin - 1) == '_'))
        --begin;
    return text.mid(begin, end - begin);
}

void CodeEditor::selectLines(QTextCursor& cursor) const {
    const int first = cursor.selectionStart();
    const int last = std::max(first, cursor.selectionEnd() - 1);
    const auto start = document()->findBlock(first);
    const auto end = document()->findBlock(last);
    cursor.setPosition(start.position());
    cursor.setPosition(end.position() + end.length() - 1, QTextCursor::KeepAnchor);
}

void CodeEditor::changeLines(const std::function<void(QStringList&)>& edit) {
    resetCarets();
    auto cursor = textCursor();
    const bool selected = cursor.hasSelection();
    const int previous = cursor.positionInBlock();
    const auto oldSize = cursor.block().length();
    selectLines(cursor);
    auto lines = selectedText(cursor).split('\n');
    edit(lines);
    const int start = cursor.selectionStart();
    cursor.beginEditBlock();
    cursor.insertText(lines.join('\n'));
    cursor.endEditBlock();
    if (selected)
        cursor.setPosition(start, QTextCursor::KeepAnchor);
    else
        cursor.setPosition(start + std::clamp(previous + cursor.block().length() - oldSize, 0,
                                              cursor.block().length() - 1));
    setTextCursor(cursor);
}

void CodeEditor::toggleComment() {
    const auto id = languageId(buffer_->name());
    const bool hash = id == "python" || id == "shellscript" || id == "cmake" || id == "nix" ||
                      id == "yaml" || id == "toml";
    const QString marker = hash ? "#" : "//";
    changeLines([&](QStringList& lines) {
        const bool remove =
            std::all_of(lines.cbegin(), lines.cend(),
                        [&](const auto& line) {
                            return line.trimmed().isEmpty() || line.trimmed().startsWith(marker);
                        }) &&
            std::any_of(lines.cbegin(), lines.cend(),
                        [](const auto& s) { return !s.trimmed().isEmpty(); });
        for (auto& line : lines) {
            const bool blank = lines.size() > 1 && line.trimmed().isEmpty();
            if (blank)
                continue;
            const auto start = whitespace(line).size();
            if (remove) {
                const auto count =
                    marker.size() + (line.mid(start + marker.size(), 1) == " " ? 1 : 0);
                line.remove(start, count);
            } else
                line.insert(start, marker + " ");
        }
    });
}

void CodeEditor::indent(bool outdent) {
    changeLines([&](QStringList& lines) {
        for (auto& line : lines) {
            if (!outdent) {
                line.prepend(QString(options_.spaces, ' '));
                continue;
            }
            const bool tab = line.startsWith('\t');
            const auto count = tab ? 1 : std::min<int>(options_.spaces, whitespace(line).size());
            line.remove(0, count);
        }
    });
}

void CodeEditor::duplicateLines() {
    resetCarets();
    auto cursor = textCursor();
    const auto column = cursor.positionInBlock();
    const bool selected = cursor.hasSelection();
    selectLines(cursor);
    const auto contents = selectedText(cursor);
    const int first = cursor.selectionEnd() + 1;
    cursor.setPosition(first - 1);
    cursor.insertText("\n" + contents);
    select(first + (selected ? 0 : column), selected ? static_cast<int>(contents.size()) : 0);
}

void CodeEditor::deleteLines() {
    resetCarets();
    auto cursor = textCursor();
    selectLines(cursor);
    const bool hasNext = cursor.selectionEnd() < document()->characterCount() - 1;
    const bool hasPrevious = cursor.selectionStart() > 0;
    if (hasNext)
        cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
    else if (hasPrevious) {
        const int start = cursor.selectionStart();
        cursor.setPosition(cursor.selectionEnd());
        cursor.setPosition(start - 1, QTextCursor::KeepAnchor);
    }
    cursor.removeSelectedText();
    setTextCursor(cursor);
}

void CodeEditor::moveLines(int delta) {
    resetCarets();
    auto cursor = textCursor();
    const bool selected = cursor.hasSelection();
    const int column = cursor.positionInBlock();
    selectLines(cursor);
    const bool up = delta < 0;
    const auto before = document()->findBlock(cursor.selectionStart()).previous();
    const auto after = document()->findBlock(cursor.selectionEnd()).next();
    const auto other = up ? before : after;
    const bool missing = !other.isValid();
    if (missing)
        return;
    const auto source = selectedText(cursor);
    const auto neighbor = other.text();
    const int start = up ? other.position() : cursor.selectionStart();
    const int end = up ? cursor.selectionEnd() : other.position() + other.length() - 1;
    cursor.setPosition(start);
    cursor.setPosition(end, QTextCursor::KeepAnchor);
    cursor.insertText(up ? source + "\n" + neighbor : neighbor + "\n" + source);
    const int offset = up ? 0 : static_cast<int>(neighbor.size()) + 1;
    select(start + offset + (selected ? 0 : column),
           selected ? static_cast<int>(source.size()) : 0);
}

void CodeEditor::newline() {
    auto cursor = textCursor();
    cursor.beginEditBlock();
    cursor.removeSelectedText();
    const auto line = cursor.block().text();
    const auto before = line.left(cursor.positionInBlock());
    const auto after = line.mid(cursor.positionInBlock());
    const auto leading = whitespace(before);
    const auto trimmed = before.trimmed();
    const bool increase = trimmed.endsWith('{') || trimmed.endsWith('[') || trimmed.endsWith('(') ||
                          (languageId(buffer_->name()) == "python" && trimmed.endsWith(':'));
    const bool close =
        increase && (after.startsWith('}') || after.startsWith(']') || after.startsWith(')'));
    cursor.insertText("\n" + leading + (increase ? QString(options_.spaces, ' ') : QString{}));
    if (close) {
        const auto pos = cursor.position();
        cursor.insertText("\n" + leading);
        cursor.setPosition(pos);
    }
    cursor.endEditBlock();
    setTextCursor(cursor);
}

bool CodeEditor::handlePairs(QKeyEvent* event) {
    const QString left = "([{\"'";
    const QString right = ")]}\"'";
    const bool enabled = options_.autoPairs && carets_.isEmpty();
    if (!enabled)
        return false;
    auto cursor = textCursor();
    const int pos = cursor.position();
    const auto next = document()->characterAt(pos);
    const auto prev = pos > 0 ? document()->characterAt(pos - 1) : QChar();
    const auto prevIndex = left.indexOf(prev);
    const bool erase = event->key() == Qt::Key_Backspace && event->modifiers() == Qt::NoModifier &&
                       !cursor.hasSelection() && prevIndex >= 0 && right.at(prevIndex) == next;
    if (erase) {
        cursor.setPosition(pos - 1);
        cursor.setPosition(pos + 1, QTextCursor::KeepAnchor);
        cursor.removeSelectedText();
        setTextCursor(cursor);
        return true;
    }
    const bool one = event->text().size() == 1 && !event->modifiers().testFlag(Qt::ControlModifier);
    if (!one)
        return false;
    const auto key = event->text().front();
    const bool skip = !cursor.hasSelection() && right.contains(key) && key == next;
    if (skip) {
        cursor.movePosition(QTextCursor::NextCharacter);
        setTextCursor(cursor);
        return true;
    }
    const auto index = left.indexOf(key);
    const bool quote = key == '\'' || key == '"';
    const bool avoid =
        index < 0 ||
        (!cursor.hasSelection() &&
         (next.isLetterOrNumber() || (quote && (prev.isLetterOrNumber() || prev == '\\'))));
    if (avoid)
        return false;
    const auto content = selectedText(cursor);
    const auto start = cursor.selectionStart();
    cursor.insertText(QString(key) + content + right.at(index));
    select(start + 1, static_cast<int>(content.size()));
    return true;
}

int CodeEditor::caretCount() const {
    return static_cast<int>(carets_.size()) + 1;
}

void CodeEditor::resetCarets() {
    const bool single = carets_.isEmpty();
    if (single)
        return;
    carets_.clear();
    emit multiCursorChanged();
    updateMarks();
}

void CodeEditor::addOccurrence(bool all) {
    auto cursor = textCursor();
    const bool selectWord = !cursor.hasSelection();
    if (selectWord) {
        cursor.select(QTextCursor::WordUnderCursor);
        setTextCursor(cursor);
        if (!all)
            return;
    }
    const auto pattern = selectedText(cursor);
    const bool empty = pattern.isEmpty();
    if (empty)
        return;
    const auto text = buffer_->text();
    QSet<int> existing{cursor.selectionStart()};
    for (const auto& c : carets_)
        existing.insert(c.selectionStart());
    const auto from = carets_.isEmpty() ? cursor.selectionEnd() : carets_.back().selectionEnd();
    auto hits = matches(text, {pattern, true}, {}, 4096);
    const auto next =
        std::lower_bound(hits.begin(), hits.end(), from,
                         [](const Match& hit, int start) { return hit.start < start; });
    std::rotate(hits.begin(), next, hits.end());
    for (const auto& hit : hits) {
        const bool seen = existing.contains(hit.start);
        if (seen)
            continue;
        QTextCursor extra(document());
        extra.setPosition(hit.start);
        extra.setPosition(hit.start + hit.length, QTextCursor::KeepAnchor);
        carets_.append(extra);
        if (!all)
            break;
    }
    emit multiCursorChanged();
    updateMarks();
}

bool CodeEditor::editCarets(QKeyEvent* event) {
    const bool erase = event->key() == Qt::Key_Backspace;
    const bool forwardDelete = event->key() == Qt::Key_Delete;
    const bool paste = event->matches(QKeySequence::Paste);
    const bool newLine = event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter;
    const bool typed = !event->text().isEmpty() &&
                       !(event->modifiers() & (Qt::ControlModifier | Qt::MetaModifier)) &&
                       (event->text().front().isPrint() || event->text().front().isHighSurrogate());
    const bool supported = erase || forwardDelete || paste || newLine || typed;
    if (!supported)
        return false;
    const QString text = paste     ? QApplication::clipboard()->text()
                         : newLine ? QString("\n")
                                   : event->text();
    auto primary = textCursor();
    auto list = carets_;
    list.push_front(primary);
    QVector<int> order;
    for (int i = 0; i < list.size(); ++i)
        order.append(i);
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        return list.at(a).selectionStart() > list.at(b).selectionStart();
    });
    primary.beginEditBlock();
    for (const int i : order) {
        auto& cursor = list[i];
        if (erase)
            cursor.deletePreviousChar();
        else if (forwardDelete)
            cursor.deleteChar();
        else
            cursor.insertText(text);
    }
    primary.endEditBlock();
    const auto newPrimary = list.takeFirst();
    carets_ = list;
    setTextCursor(newPrimary);
    updateMarks();
    return true;
}

void CodeEditor::insertSnippet(const QString& body) {
    const auto cursor = textCursor();
    insertCompletion(
        {cursor.selectionStart(), cursor.selectionEnd() - cursor.selectionStart(), body}, {}, true);
}

bool CodeEditor::insertCompletion(Match insertion, QVector<Match> additional, bool snippet) {
    const bool blocked = isReadOnly() || !carets_.isEmpty();
    if (blocked)
        return false;
    const auto cursor = textCursor();
    QVector<Placeholder> stops;
    insertion.replacement.replace("\r\n", "\n");
    if (snippet) {
        const auto expanded = expandSnippet(
            insertion.replacement, whitespace(cursor.block().text()), selectedText(cursor));
        const bool valid = expanded.has_value();
        if (!valid)
            return false;
        insertion.replacement = expanded->text;
        stops = expanded->stops;
    }
    int start = insertion.start;
    for (auto& edit : additional) {
        edit.replacement.replace("\r\n", "\n");
        const bool before = edit.start < insertion.start;
        if (before)
            start += static_cast<int>(edit.replacement.size()) - edit.length;
    }
    const int end = start + static_cast<int>(insertion.replacement.size());
    additional.append(std::move(insertion));
    std::sort(additional.begin(), additional.end(),
              [](const Match& a, const Match& b) { return a.start < b.start; });
    const bool applied = buffer_->edit(additional);
    if (!applied)
        return false;
    completionTimer_.stop();
    snippetStops_.clear();
    snippetIndex_ = 0;
    const bool plain = stops.isEmpty();
    if (plain) {
        select(end, 0);
        return true;
    }
    for (const auto& stop : std::as_const(stops)) {
        QTextCursor begin(document());
        begin.setPosition(start + stop.start);
        QTextCursor finish(begin);
        finish.setPosition(start + stop.start + stop.length);
        snippetStops_.append({begin, finish});
    }
    selectStop(0);
    return true;
}

void CodeEditor::selectStop(int index) {
    snippetStops_[snippetIndex_].first.setKeepPositionOnInsert(false);
    snippetIndex_ = index;
    auto& [start, end] = snippetStops_[index];
    start.setKeepPositionOnInsert(true);
    select(start.position(), end.position() - start.position());
    const bool final = index + 1 == snippetStops_.size();
    if (final)
        snippetStops_.clear();
}

bool CodeEditor::advanceSnippet(bool backward) {
    const bool idle = snippetStops_.isEmpty();
    if (idle)
        return false;
    const auto& [start, end] = snippetStops_.at(snippetIndex_);
    const auto cursor = textCursor();
    const bool inside =
        cursor.selectionStart() >= start.position() && cursor.selectionEnd() <= end.position();
    if (!inside) {
        snippetStops_.clear();
        return false;
    }
    selectStop(std::max(0, snippetIndex_ + (backward ? -1 : 1)));
    return true;
}

void CodeEditor::keyPressEvent(QKeyEvent* event) {
    const auto key = event->key();
    const auto mods = event->modifiers();
    const bool escape = key == Qt::Key_Escape;
    if (escape) {
        emit completionCancelled();
        snippetStops_.clear();
        resetCarets();
        completionTimer_.stop();
        auto cursor = textCursor();
        cursor.clearSelection();
        setTextCursor(cursor);
        return;
    }
    const bool writable = !isReadOnly();
    if (!writable) {
        QPlainTextEdit::keyPressEvent(event);
        return;
    }
    const bool reset = event->matches(QKeySequence::Undo) || event->matches(QKeySequence::Redo);
    if (reset)
        snippetStops_.clear();
    const bool multi = !carets_.isEmpty();
    if (multi) {
        const bool handled = editCarets(event);
        if (handled)
            return;
        resetCarets();
    }
    const bool paired = handlePairs(event);
    if (paired)
        return;
    const bool enter = key == Qt::Key_Return || key == Qt::Key_Enter;
    if (enter) {
        newline();
        return;
    }
    const bool tab = key == Qt::Key_Tab && mods == Qt::NoModifier;
    const bool backward =
        key == Qt::Key_Backtab || (key == Qt::Key_Tab && mods == Qt::ShiftModifier);
    const bool tabKey = tab || backward;
    if (tabKey) {
        const bool moved = advanceSnippet(backward);
        if (moved)
            return;
        const bool lines = textCursor().hasSelection() || backward;
        if (lines)
            indent(backward);
        else
            insertPlainText(
                QString(options_.spaces - textCursor().positionInBlock() % options_.spaces, ' '));
        return;
    }
    const bool smartErase =
        key == Qt::Key_Backspace && mods == Qt::NoModifier && !textCursor().hasSelection();
    if (smartErase) {
        auto c = textCursor();
        const auto before = c.block().text().left(c.positionInBlock());
        const bool indentOnly =
            before.size() > 1 && before.trimmed().isEmpty() && !before.contains('\t');
        if (indentOnly) {
            const int count = (c.positionInBlock() - 1) % options_.spaces + 1;
            c.setPosition(c.position() - count, QTextCursor::KeepAnchor);
            c.removeSelectedText();
            return;
        }
    }
    QPlainTextEdit::keyPressEvent(event);
    const auto typed = event->text();
    const bool punctuation =
        typed == "." ||
        (typed == ">" &&
         textCursor().block().text().left(textCursor().positionInBlock()).endsWith("->")) ||
        (typed == ":" &&
         textCursor().block().text().left(textCursor().positionInBlock()).endsWith("::"));
    const bool request =
        !event->text().isEmpty() && !(mods & (Qt::ControlModifier | Qt::MetaModifier)) &&
        (punctuation || (event->text().front().isLetterOrNumber() && prefix().size() >= 2));
    if (request) {
        completionOrigin_ = trace::current();
        completionTimer_.start();
    }
}
} // namespace cppcode
