#pragma once

#include <QString>
#include <QVector>
#include <optional>

namespace cppcode {
struct Placeholder {
    int start;
    int length;
    int number;
};

struct Snippet {
    QString text;
    QVector<Placeholder> stops;
};

std::optional<Snippet> expandSnippet(const QString& body, const QString& indent,
                                     const QString& selection);
} // namespace cppcode
