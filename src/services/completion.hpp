#pragma once

#include "core/search.hpp"

#include <QJsonObject>
#include <QTextDocument>
#include <optional>

namespace cppcode {
struct Candidate {
    QString label;
    QString detail;
    QString icon;
    Match insertion;
    QVector<Match> additional;
    bool snippet = false;
};

namespace lsp {
std::optional<Match> textEdit(const QTextDocument& doc, const QJsonObject& edit);
QList<Candidate> completions(const QTextDocument& doc, const QJsonValue& result, int position,
                             const QString& prefix);
} // namespace lsp
} // namespace cppcode
