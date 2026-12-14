#pragma once

#include <QRegularExpression>
#include <QVector>
#include <atomic>
#include <memory>

namespace cppcode {
struct SearchQuery {
    QString pattern;
    bool caseSensitive = false;
    bool wholeWord = false;
    bool regex = false;
    QRegularExpression expression() const;
};
struct Match {
    int start = 0;
    int length = 0;
    QString replacement;
};
QVector<Match> matches(const QString& text, const SearchQuery& query,
                       const QString& replacement = {}, int limit = 10000);
QString replaced(QString text, const QVector<Match>& edits);
bool validEdits(const QString& text, const QVector<Match>& edits);
QByteArray textDigest(const QString& text);
struct FileEdit {
    QByteArray digest;
    QVector<Match> edits;
};
int fuzzyScore(QStringView query, QStringView candidate);
struct SearchHit {
    QString path;
    int line;
    int column;
    int length;
    QString preview;
    QByteArray digest;
};
using Stop = std::shared_ptr<std::atomic_bool>;
QStringList listFiles(const QString& root, const Stop& stop);
QVector<SearchHit> searchFiles(const QStringList& files, const SearchQuery& query, const Stop& stop,
                               const QHash<QString, QString>& buffers, const QString& filter = {});
} // namespace cppcode
