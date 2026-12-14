#include "core/files.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QSaveFile>
#include <QStringConverter>

namespace cppcode {
namespace {
QByteArray fingerprint(const QByteArray& data) {
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256);
}

const QByteArray utf8Bom = QByteArray::fromHex("efbbbf");
const QByteArray littleBom = QByteArray::fromHex("fffe");
const QByteArray bigBom = QByteArray::fromHex("feff");
} // namespace

QString normalizedPath(const QString& path) {
    const bool empty = path.isEmpty();
    if (empty)
        return {};
    const QFileInfo info(path);
    const auto canonical = info.canonicalFilePath();
    return canonical.isEmpty() ? info.absoluteFilePath() : canonical;
}

bool insideDirectory(const QString& root, const QString& path) {
    const auto relative = QDir(normalizedPath(root)).relativeFilePath(normalizedPath(path));
    return !root.isEmpty() && !path.isEmpty() && relative != ".." && !relative.startsWith("../") &&
           !QDir::isAbsolutePath(relative);
}

QString encodingName(Encoding encoding) {
    switch (encoding) {
    case Encoding::Utf8Bom:
        return "UTF-8 BOM";
    case Encoding::Utf16LE:
        return "UTF-16 LE";
    case Encoding::Utf16BE:
        return "UTF-16 BE";
    default:
        return "UTF-8";
    }
}

QString eolName(Eol eol) {
    return eol == Eol::CRLF ? "CRLF" : eol == Eol::CR ? "CR" : "LF";
}

QString languageId(const QString& path) {
    static const QHash<QString, QString> languages{{"c", "c"},
                                                   {"h", "cpp"},
                                                   {"cpp", "cpp"},
                                                   {"cc", "cpp"},
                                                   {"cxx", "cpp"},
                                                   {"c++", "cpp"},
                                                   {"hpp", "cpp"},
                                                   {"hh", "cpp"},
                                                   {"hxx", "cpp"},
                                                   {"ipp", "cpp"},
                                                   {"ixx", "cpp"},
                                                   {"cppm", "cpp"},
                                                   {"m", "objective-c"},
                                                   {"mm", "objective-cpp"},
                                                   {"js", "javascript"},
                                                   {"jsx", "javascript"},
                                                   {"ts", "typescript"},
                                                   {"tsx", "typescript"},
                                                   {"py", "python"},
                                                   {"md", "markdown"},
                                                   {"mdx", "markdown"},
                                                   {"toml", "toml"},
                                                   {"json", "json"},
                                                   {"jsonc", "json"},
                                                   {"rs", "rust"},
                                                   {"go", "go"},
                                                   {"nix", "nix"},
                                                   {"cmake", "cmake"},
                                                   {"yml", "yaml"},
                                                   {"yaml", "yaml"},
                                                   {"metal", "metal"},
                                                   {"sh", "shellscript"},
                                                   {"fish", "shellscript"},
                                                   {"zsh", "shellscript"},
                                                   {"swift", "swift"},
                                                   {"java", "java"},
                                                   {"css", "css"},
                                                   {"html", "html"},
                                                   {"xml", "xml"},
                                                   {"diff", "diff"},
                                                   {"patch", "diff"}};
    const QFileInfo info(path);
    const bool isCMake = info.fileName() == "CMakeLists.txt";
    if (isCMake)
        return "cmake";
    return languages.value(info.suffix().toLower(), "plaintext");
}

QString languageName(const QString& path) {
    static const QHash<QString, QString> labels{{"cpp", "C++"},
                                                {"c", "C"},
                                                {"objective-c", "Objective-C"},
                                                {"objective-cpp", "Objective-C++"},
                                                {"javascript", "JavaScript"},
                                                {"typescript", "TypeScript"},
                                                {"plaintext", "Plain Text"},
                                                {"json", "JSON"},
                                                {"cmake", "CMake"},
                                                {"yaml", "YAML"},
                                                {"html", "HTML"},
                                                {"xml", "XML"},
                                                {"shellscript", "Shell"},
                                                {"css", "CSS"},
                                                {"toml", "TOML"}};
    const auto id = languageId(path);
    return labels.value(id, id.left(1).toUpper() + id.mid(1));
}

bool isCpp(const QString& path) {
    const auto id = languageId(path);
    return id == "cpp" || id == "c" || id == "objective-c" || id == "objective-cpp";
}

QString compileDirectory(const QString& path, const QString& root) {
    auto dir = QFileInfo(path).absoluteDir();
    const auto limit = normalizedPath(root);
    do {
        for (const auto* sub : {".", "build", "out/build", "cmake-build-debug", "build/Debug"}) {
            const QDir folder(dir.filePath(sub));
            const bool found = QFileInfo::exists(folder.filePath("compile_commands.json"));
            if (found)
                return folder.absolutePath();
        }
        const bool reachedRoot = dir.absolutePath() == limit;
        if (reachedRoot)
            break;
    } while (dir.cdUp());
    return {};
}

FileResult decode(const QByteArray& data) {
    TextFile file;
    file.fingerprint = fingerprint(data);
    auto codec = QStringConverter::Utf8;
    QByteArrayView contents(data);
    const bool little = data.startsWith(littleBom);
    const bool big = data.startsWith(bigBom);
    const bool bom = data.startsWith(utf8Bom);
    const bool utf16 = little || big;
    if (utf16) {
        codec = little ? QStringConverter::Utf16LE : QStringConverter::Utf16BE;
        file.encoding = little ? Encoding::Utf16LE : Encoding::Utf16BE;
        contents = contents.sliced(2);
    } else if (bom) {
        file.encoding = Encoding::Utf8Bom;
        contents = contents.sliced(3);
    }
    QStringDecoder decoder(codec, QStringConverter::Flag::Stateless |
                                      QStringConverter::Flag::ConvertInitialBom);
    file.text = decoder.decode(contents);
    const bool invalid = decoder.hasError() || (utf16 && contents.size() % 2 != 0) ||
                         !file.text.isValidUtf16() || file.text.contains(QChar::Null);
    if (invalid)
        return {
            {},
            "バイナリまたは未対応の文字コードです。UTF-8 / UTF-16 (BOM 付き) を使用してください。"};
    const auto first = file.text.indexOf(QChar('\r'));
    const bool hasCR = first >= 0;
    if (hasCR) {
        file.eol = file.text.mid(first, 2) == "\r\n" ? Eol::CRLF : Eol::CR;
        file.text.replace("\r\n", "\n").replace('\r', '\n');
    }
    return {file, {}};
}

QByteArray encode(const TextFile& file) {
    QString text = file.text;
    const bool convert = file.eol != Eol::LF;
    if (convert)
        text.replace("\n", file.eol == Eol::CRLF ? "\r\n" : "\r");
    switch (file.encoding) {
    case Encoding::Utf8Bom:
        return utf8Bom + text.toUtf8();
    case Encoding::Utf16LE:
    case Encoding::Utf16BE: {
        const bool little = file.encoding == Encoding::Utf16LE;
        QStringEncoder encoder(little ? QStringConverter::Utf16LE : QStringConverter::Utf16BE);
        const QByteArray bytes = encoder.encode(text);
        return (little ? littleBom : bigBom) + bytes;
    }
    default:
        return text.toUtf8();
    }
}

FileResult readFile(const QString& path) {
    QFile input(path);
    const bool regular = QFileInfo(path).isFile();
    if (!regular)
        return {{}, "ファイルが見つかりません。"};
    const bool opened = input.open(QIODevice::ReadOnly);
    if (!opened)
        return {{}, input.errorString()};
    const auto bytes = input.read(maxDocumentBytes + 1);
    const bool failed = input.error() != QFile::NoError;
    if (failed)
        return {{}, input.errorString()};
    const bool tooLarge = bytes.size() > maxDocumentBytes;
    if (tooLarge)
        return {{}, "32 MiB を超えるファイルは開けません。"};
    return decode(bytes);
}

SaveResult writeFile(const QString& path, TextFile& file, bool overwrite) {
    const bool shouldCheck = !overwrite && (!file.fingerprint.isEmpty() || QFileInfo::exists(path));
    if (shouldCheck) {
        QFile original(path);
        const bool same = !file.fingerprint.isEmpty() && original.open(QIODevice::ReadOnly) &&
                          original.size() <= maxDocumentBytes &&
                          fingerprint(original.readAll()) == file.fingerprint &&
                          original.error() == QFile::NoError;
        if (!same)
            return {SaveStatus::Conflict, "ディスク上のファイルが変更または削除されています。"};
    }
    const auto data = encode(file);
    const bool tooLarge = data.size() > maxDocumentBytes;
    if (tooLarge)
        return {SaveStatus::Error, "保存すると 32 MiB を超えて再度開けなくなります。"};
    QSaveFile output(path);
    const bool saved =
        output.open(QIODevice::WriteOnly) && output.write(data) == data.size() && output.commit();
    if (!saved)
        return {SaveStatus::Error, output.errorString()};
    file.fingerprint = fingerprint(data);
    return {SaveStatus::Saved, {}};
}
} // namespace cppcode
