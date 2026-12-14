#pragma once

#include "core/search.hpp"

#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <functional>
#include <optional>

namespace cppcode::lsp {
struct EditSource {
    QString text;
    int version = -1;
};
using Changes = QMap<QString, FileEdit>;
struct ProposedEdit {
    QString title;
    Changes files;
};
using ResolveDocument = std::function<std::optional<EditSource>(const QString&)>;

Changes workspaceEdits(const QJsonObject& value, const QString& root,
                       const ResolveDocument& resolve);
QList<ProposedEdit> codeActions(const QJsonArray& result, const QString& root,
                                const ResolveDocument& resolve);
} // namespace cppcode::lsp
