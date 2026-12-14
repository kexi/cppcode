#include "services/refactor.hpp"

#include "core/files.hpp"
#include "services/completion.hpp"
#include "services/language_server.hpp"

namespace cppcode::lsp {
namespace {
struct Patch {
    QJsonValue uri;
    QJsonValue version;
    QJsonArray edits;
};

QList<Patch> patches(const QJsonObject& value) {
    const bool simple = value.contains("changes");
    const bool versioned = value.contains("documentChanges");
    const bool supported = simple != versioned && !value.contains("changeAnnotations");
    if (!supported)
        return {};
    QList<Patch> result;
    if (simple) {
        const auto files = value["changes"].toObject();
        for (auto it = files.constBegin(); it != files.constEnd(); ++it)
            result.append({it.key(), QJsonValue::Null, it.value().toArray()});
        return result;
    }
    const auto changes = value["documentChanges"].toArray();
    for (const auto& entry : changes) {
        const auto change = entry.toObject();
        // A partial edit would be wrong for an operation that also creates or renames a file.
        const bool resource = change.contains("kind") || !change["textDocument"].isObject();
        if (resource)
            return {};
        const auto document = change["textDocument"].toObject();
        result.append({document["uri"], document["version"], change["edits"].toArray()});
    }
    return result;
}
} // namespace

Changes workspaceEdits(const QJsonObject& value, const QString& root,
                       const ResolveDocument& resolve) {
    const auto files = patches(value);
    const bool supported = !files.isEmpty() && files.size() <= 100;
    if (!supported)
        return {};
    qsizetype size = 0;
    qsizetype count = 0;
    Changes result;
    for (const auto& file : files) {
        const auto name = path(file.uri);
        count += file.edits.size();
        const bool allowed = !name.isEmpty() && insideDirectory(root, name) &&
                             !result.contains(name) && !file.edits.isEmpty() && count <= 5000;
        if (!allowed)
            return {};
        const auto content = resolve(name);
        if (!content)
            return {};
        size += content->text.size();
        const bool current = file.version.isNull() || file.version.isUndefined() ||
                             (content->version >= 0 && file.version.toInt(-1) == content->version);
        const bool usable = current && size <= maxDocumentBytes;
        if (!usable)
            return {};
        QTextDocument document;
        document.setPlainText(content->text);
        FileEdit change{textDigest(content->text), {}};
        for (const auto& item : file.edits) {
            const auto data = item.toObject();
            const bool supportedRange = data["range"].isObject() && !data.contains("annotationId");
            if (!supportedRange)
                return {};
            const auto edit = textEdit(document, data);
            if (!edit)
                return {};
            change.edits.append(*edit);
        }
        std::sort(change.edits.begin(), change.edits.end(),
                  [](const auto& a, const auto& b) { return a.start < b.start; });
        const bool valid = validEdits(content->text, change.edits);
        if (!valid)
            return {};
        result.insert(name, std::move(change));
    }
    return result;
}

QList<ProposedEdit> codeActions(const QJsonArray& result, const QString& root,
                                const ResolveDocument& resolve) {
    QList<ProposedEdit> actions;
    for (const auto& entry : result) {
        const auto action = entry.toObject();
        const auto title = action["title"].toString();
        const bool textOnly = !title.isEmpty() && !action.contains("disabled") &&
                              !action.contains("command") && action["edit"].isObject();
        if (!textOnly)
            continue;
        auto edits = workspaceEdits(action["edit"].toObject(), root, resolve);
        const bool valid = !edits.isEmpty();
        if (valid)
            actions.append({title, std::move(edits)});
        const bool enough = actions.size() >= 50;
        if (enough)
            break;
    }
    return actions;
}
} // namespace cppcode::lsp
