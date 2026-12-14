#include "app/main_window.hpp"
#include "app/suggestions.hpp"

namespace cppcode {
namespace {
QList<Candidate> collectWords(const CodeEditor& view, const QString& prefix, int position) {
    QList<Candidate> entries;
    const bool shortPrefix = prefix.size() < 2;
    if (shortPrefix)
        return entries;
    static const QRegularExpression word(R"([\p{L}_][\p{L}\p{N}_]{1,79})");
    QTextCursor range(view.document());
    range.setPosition(std::max(0, position - 32768));
    range.setPosition(std::min(view.document()->characterCount() - 1, position + 32768),
                      QTextCursor::KeepAnchor);
    const auto text = range.selectedText();
    auto it = word.globalMatch(text);
    QSet<QString> seen;
    const int size = static_cast<int>(prefix.size());
    while (it.hasNext() && entries.size() < 40) {
        const auto name = it.next().captured();
        const bool matches =
            name.startsWith(prefix, Qt::CaseInsensitive) && name != prefix && !seen.contains(name);
        if (!matches)
            continue;
        seen.insert(name);
        entries.append({name, "このファイル", "code", {position - size, size, name}, {}, false});
    }
    return entries;
}
} // namespace

void MainWindow::complete(CodeEditor* view, int position, bool automatic) {
    const bool eligible = view && view == editor() && view->caretCount() == 1 &&
                          !view->isReadOnly() && !view->textCursor().hasSelection() &&
                          position == view->textCursor().position();
    if (!eligible)
        return;
    const auto prefix = view->prefix();
    const auto generation = ++completionGeneration_;
    const auto revision = view->buffer()->revision();
    const auto callback = [this, view = QPointer(view), prefix, position, revision, automatic,
                           generation](const QJsonValue& result, const QString&) {
        const bool current = generation == completionGeneration_ && view && view == editor() &&
                             view->buffer()->revision() == revision &&
                             position == view->textCursor().position() &&
                             !view->textCursor().hasSelection() && (!automatic || view->hasFocus());
        if (!current)
            return;
        auto entries = lsp::completions(*view->document(), result, position, prefix);
        const bool fallback = entries.isEmpty();
        if (fallback)
            entries = collectWords(*view, prefix, position);
        const auto language = languageId(view->buffer()->name());
        const int size = static_cast<int>(prefix.size());
        for (const auto& extension : extensions_.installed()) {
            const bool enabled = extension.enabled && (!automatic || !prefix.isEmpty());
            if (!enabled)
                continue;
            for (const auto& contribution : extension.commands) {
                const bool match =
                    !contribution.body.isEmpty() && !contribution.prefix.isEmpty() &&
                    (contribution.language.isEmpty() || contribution.language == language) &&
                    contribution.prefix.startsWith(prefix, Qt::CaseInsensitive);
                if (!match)
                    continue;
                Candidate entry{contribution.prefix,
                                contribution.title,
                                "extensions",
                                {position - size, size, contribution.body},
                                {},
                                true};
                const bool exact = contribution.prefix == prefix;
                if (exact)
                    entries.prepend(entry);
                else
                    entries.append(entry);
            }
        }
        if (suggestions_)
            suggestions_->dismiss();
        const bool empty = entries.isEmpty();
        if (empty) {
            if (!automatic)
                tell("補完候補がありません。");
            return;
        }
        suggestions_ = new Suggestions(view, std::move(entries));
        suggestions_->showNearCursor();
    };
    clangd_.request(view->buffer(), "completion", position,
                    {{"context", QJsonObject{{"triggerKind", 1}}}}, callback);
}
} // namespace cppcode
