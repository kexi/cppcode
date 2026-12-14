#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

namespace cppcode {
enum class Encoding { Utf8, Utf8Bom, Utf16LE, Utf16BE };
enum class Eol { LF, CRLF, CR };

struct TextFile {
    QString text;
    Encoding encoding = Encoding::Utf8;
    Eol eol = Eol::LF;
    QByteArray fingerprint;
};

struct FileResult {
    TextFile file;
    QString error;
    explicit operator bool() const {
        return error.isEmpty();
    }
};

constexpr qint64 maxDocumentBytes = 32 * 1024 * 1024;
QString normalizedPath(const QString& path);
bool insideDirectory(const QString& root, const QString& path);
QString encodingName(Encoding encoding);
QString eolName(Eol eol);
QString languageId(const QString& path);
QString languageName(const QString& path);
bool isCpp(const QString& path);
QString compileDirectory(const QString& path, const QString& root);
FileResult decode(const QByteArray& data);
QByteArray encode(const TextFile& file);
FileResult readFile(const QString& path);
enum class SaveStatus { Saved, Conflict, Error };
struct SaveResult {
    SaveStatus status;
    QString error;
};
SaveResult writeFile(const QString& path, TextFile& file, bool overwrite = false);
} // namespace cppcode
