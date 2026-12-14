#include "services/completion.hpp"

#include "services/language_server.hpp"

namespace cppcode::lsp {
std::optional<Match> textEdit(const QTextDocument& doc, const QJsonObject& edit) {
    const auto range = edit.value("range").toObject(edit.value("replace").toObject());
    const int start = offset(doc, range.value("start").toObject());
    const int end = offset(doc, range.value("end").toObject());
    const auto text = edit.value("newText");
    const bool valid = text.isString() && start >= 0 && end >= start;
    if (!valid)
        return std::nullopt;
    return Match{start, end - start, text.toString()};
}

QList<Candidate> completions(const QTextDocument& doc, const QJsonValue& result, int position,
                             const QString& prefix) {
    QList<Candidate> items;
    const auto data =
        result.isArray() ? result.toArray() : result.toObject().value("items").toArray();
    for (const auto& value : data) {
        const auto item = value.toObject();
        const auto label = item.value("label").toString().trimmed();
        const bool empty = label.isEmpty();
        if (empty)
            continue;
        const int size = static_cast<int>(prefix.size());
        Match change{position - size, size, item.value("insertText").toString(label)};
        const bool custom = item.contains("textEdit");
        if (custom) {
            const auto parsed = textEdit(doc, item.value("textEdit").toObject());
            const bool applicable =
                parsed && parsed->start <= position && parsed->start + parsed->length >= position;
            if (!applicable)
                continue;
            change = *parsed;
        }
        const auto extra = item.value("additionalTextEdits").toArray();
        QVector<Match> additional;
        for (const auto& entry : extra) {
            const auto edit = textEdit(doc, entry.toObject());
            const bool valid = edit.has_value();
            if (valid)
                additional.append(*edit);
        }
        const bool invalid = extra.size() != additional.size() || additional.size() > 64;
        if (invalid)
            continue;
        const auto kind = item.value("kind").toInt();
        const auto details = item.value("detail").toString();
        const bool snippet = item.value("insertTextFormat").toInt() == 2;
        const QString icon = kind == 17               ? "file"
                             : kind == 19             ? "folder"
                             : kind == 3 || kind == 2 ? "outline"
                                                      : "code";
        items.append({label, details, icon, change, additional, snippet});
        const bool full = items.size() >= 150;
        if (full)
            break;
    }
    return items;
}
} // namespace cppcode::lsp
