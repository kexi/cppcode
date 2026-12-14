#pragma once
#include "core/files.hpp"
#include "core/process.hpp"
#include "core/search.hpp"
#include "editor/highlighter.hpp"

#include <QPointer>
#include <QTextDocument>

namespace cppcode {
class Buffer final : public QObject {
    Q_OBJECT
public:
    explicit Buffer(QString name, QObject* parent = nullptr);
    ~Buffer() override;
    QString text() const;
    QString title() const;
    QString name() const;
    int revision() const;
    void load(QString fileName, TextFile file);
    SaveResult save(const QString& fileName, bool overwrite = false);
    void changeMetadata(Encoding encoding, Eol eol);
    bool edit(const QVector<Match>& edits);
    void replaceAll(const QString& replacement);
    void setIssues(const QString& source, const QVector<Diagnostic>& issues);
    QVector<Diagnostic> issues() const;
    void clearExtensionIssues(const QSet<QString>& enabled);
    void toggleBreakpoint(int line);
    QList<int> breakpoints() const;
    void applyFont(const QFont& font, int spaces);

    QTextDocument document;
    Highlighter highlighter;
    QString path;
    Encoding encoding = Encoding::Utf8;
    Eol eol = Eol::LF;
    QByteArray fingerprint;
    bool externalChange = false;
signals:
    void metadataChanged();
    void issuesChanged();
    void breakpointsChanged();

private:
    QString untitled_;
    QMap<QString, QVector<Diagnostic>> issues_;
    QList<QTextBlock> breakpoints_;
};
} // namespace cppcode
