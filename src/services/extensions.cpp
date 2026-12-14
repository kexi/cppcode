#include "services/extensions.hpp"

#include "core/files.hpp"
#include "editor/code_editor.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QUuid>
#include <utility>

namespace cppcode {
namespace {
bool identifier(const QString& name) {
    static const QRegularExpression pattern(R"(^[a-zA-Z][a-zA-Z0-9_.-]{0,95}$)");
    return pattern.match(name).hasMatch() && !name.contains("..");
}
QString setting(const Extension& ext) {
    return "extensions/" + ext.id + (ext.builtin ? "/bundled" : "/digest");
}

QByteArray digest(const QString& directory, const QByteArray& manifest, const QString& program) {
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(directory.toUtf8());
    hash.addData(QByteArrayView("\0", 1));
    hash.addData(manifest);
    hash.addData(QByteArrayView("\0", 1));
    const bool executable = !program.isEmpty();
    if (executable) {
        QFile file(program);
        const bool readable = file.open(QIODevice::ReadOnly) && hash.addData(&file);
        if (!readable)
            return {};
    }
    return hash.result().toHex();
}
} // namespace

Extensions::Extensions(QObject* parent) : QObject(parent) {}

QString Extensions::bundledPath() {
    const auto base = QDir(QCoreApplication::applicationDirPath());
#ifdef Q_OS_MACOS
    return base.absoluteFilePath("../PlugIns/CppCode");
#else
    return base.absoluteFilePath("../libexec/cppcode/extensions");
#endif
}

QString Extensions::userPath() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation))
        .filePath("extensions");
}

Extension Extensions::read(const QString& path, QString& error) {
    error.clear();
    Extension result;
    result.directory = normalizedPath(path);
    QFile file(QDir(path).filePath("plugin.json"));
    const bool readable = QFileInfo(file).isFile() && !QFileInfo(file).isSymLink() &&
                          file.open(QIODevice::ReadOnly) && file.size() <= 256 * 1024;
    if (!readable) {
        error = "plugin.json が見つからないか、読み込めません。";
        return {};
    }
    const auto bytes = file.readAll();
    const auto manifest = QJsonDocument::fromJson(bytes).object();
    result.id = manifest.value("id").toString();
    result.name = manifest.value("name").toString();
    result.description = manifest.value("description").toString();
    result.version = manifest.value("version").toString();
    const bool valid = manifest.value("apiVersion").toInt() == 1 && identifier(result.id) &&
                       !result.name.trimmed().isEmpty() && !result.version.isEmpty();
    if (!valid) {
        error = "API バージョンまたは拡張機能の情報が不正です。";
        return {};
    }
    const auto entry = manifest.value("executable").toString();
    const bool binary = !entry.isEmpty();
    if (binary) {
        const QFileInfo info(QDir(path).filePath(entry));
        const bool allowed = identifier(entry) && !info.isSymLink() && info.isExecutable() &&
                             info.isFile() && info.size() <= 128 * 1024 * 1024 &&
                             insideDirectory(path, info.absoluteFilePath());
        if (!allowed) {
            error = "実行ファイルは拡張機能ディレクトリ直下の通常ファイルを指定してください。";
            return {};
        }
        result.program = info.canonicalFilePath();
    }
    result.onSave = manifest.value("events").toArray().contains("didSave");
    QSet<QString> ids;
    for (const auto* field : {"commands", "snippets"}) {
        const auto values = manifest.value(field).toArray();
        const bool snippets = QStringView(u"snippets") == QLatin1StringView(field);
        for (const auto& value : values) {
            const auto item = value.toObject();
            Contribution c{item.value("id").toString(),
                           item.value("title").toString(),
                           item.value("shortcut").toString(),
                           item.value("language").toString(),
                           snippets ? item.value("body").toString() : QString{},
                           item.value("prefix").toString()};
            const bool known = identifier(c.id) && !ids.contains(c.id) && ids.size() < 128 &&
                               !c.title.isEmpty() && (snippets ? !c.body.isEmpty() : binary);
            if (!known) {
                error = "コマンドまたはスニペットの宣言が不正です。";
                return {};
            }
            ids.insert(c.id);
            result.commands.append(c);
        }
    }
    const bool usable = (!result.commands.isEmpty() || result.onSave) && (!result.onSave || binary);
    if (!usable) {
        error = "利用可能なコマンドまたはイベントがありません。";
        return {};
    }
    result.digest = QString::fromLatin1(digest(result.directory, bytes, result.program));
    const bool hashed = !result.digest.isEmpty();
    if (!hashed) {
        error = "拡張機能を検証できません。";
        return {};
    }
    return result;
}

void Extensions::cancel() {
    ++generation_;
    const auto jobs = std::exchange(jobs_, {});
    for (const auto& job : jobs) {
        if (job)
            job->cancel();
    }
}

void Extensions::discover(const QString& bundled, const QStringList& userRoots) {
    cancel();
    installed_.clear();
    QSet<QString> known;
    const auto scan = [&](const QString& directory, bool builtin) {
        const bool exists = !directory.isEmpty() && QFileInfo(directory).isDir();
        if (!exists)
            return;
        QDir parent(directory);
        auto paths =
            parent.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Name);
        const bool direct = !builtin && parent.exists("plugin.json");
        if (direct)
            paths = {QFileInfo(directory)};
        for (const auto& info : paths) {
            const auto path = info.absoluteFilePath();
            const bool manifest = QFileInfo::exists(QDir(path).filePath("plugin.json"));
            if (!manifest)
                continue;
            QString error;
            auto extension = read(path, error);
            const bool failed = !error.isEmpty();
            if (failed) {
                emit failure(path + "   " + error);
                continue;
            }
            const bool duplicate = known.contains(extension.id);
            if (duplicate) {
                emit failure(path + "   ID が重複しています。 " + extension.id);
                continue;
            }
            known.insert(extension.id);
            extension.builtin = builtin && extension.id == "dev.kexi.cppcode.text-tools" &&
                                info.fileName() == "text-tools";
            extension.enabled =
                extension.builtin
                    ? QSettings().value(setting(extension), true).toBool()
                    : QSettings().value(setting(extension)).toString() == extension.digest;
            installed_.push_back(extension);
        }
    };
    scan(bundled, true);
    for (const auto& root : userRoots)
        scan(root, false);
    emit changed();
}

bool Extensions::setEnabled(const QString& id, bool enabled) {
    for (auto& ext : installed_) {
        const bool selected = ext.id == id;
        if (!selected)
            continue;
        cancel();
        ext.enabled = enabled;
        if (ext.builtin)
            QSettings().setValue(setting(ext), enabled);
        else
            QSettings().setValue(setting(ext), enabled ? ext.digest : QString{});
        emit changed();
        return true;
    }
    return false;
}

void Extensions::invoke(const QString& id, const QString& command, CodeEditor* view,
                        const QString& workspace) {
    const bool available = view != nullptr;
    if (!available) {
        emit message("エディタを開いてください。");
        return;
    }
    for (const auto& ext : std::as_const(installed_)) {
        const bool selected = ext.enabled && ext.id == id;
        if (!selected)
            continue;
        for (const auto& item : ext.commands) {
            const bool found = item.id == command;
            if (!found)
                continue;
            const bool relevant =
                item.language.isEmpty() || item.language == languageId(view->buffer()->name());
            if (!relevant) {
                emit message("この言語には対応していません。");
                return;
            }
            const bool snippet = !item.body.isEmpty();
            if (snippet) {
                view->insertSnippet(item.body);
                emit completed(id);
                return;
            }
            const auto cursor = view->textCursor();
            start(ext, command, view->buffer(), cursor.selectionStart(), cursor.selectionEnd(),
                  workspace, false);
            return;
        }
    }
    emit failure("使用できない拡張コマンドです。 " + id + "." + command);
}

void Extensions::saved(Buffer* file, const QString& workspace) {
    for (const auto& ext : std::as_const(installed_)) {
        const bool handle = ext.enabled && ext.onSave;
        if (handle)
            start(ext, {}, file, 0, 0, workspace, true);
    }
}

QJsonObject ExtensionRequest::encode(const Buffer& file) const {
    return {{"apiVersion", 1},
            {"requestId", requestId},
            {"traceId", traceId},
            {"workspace", workspace},
            {"command", command},
            {"event", command.isEmpty() ? "didSave" : "command"},
            {"document", QJsonObject{{"path", file.path},
                                     {"language", languageId(file.name())},
                                     {"text", file.text()},
                                     {"revision", file.revision()}}},
            {"selection", QJsonObject{{"start", start}, {"end", end}}}};
}

bool ExtensionRequest::accepts(const QJsonObject& response) const {
    // Version 1 extensions released before trace correlation only echo the request ID.
    const auto trace = response.value("traceId");
    return response.value("apiVersion").toInt() == 1 &&
           response.value("requestId").toString() == requestId &&
           (trace.isUndefined() || (trace.isString() && trace.toString() == traceId));
}

void Extensions::start(const Extension& ext, const QString& command, Buffer* file, int from, int to,
                       const QString& workspace, bool onSave) {
    jobs_.removeIf([](const auto& job) { return job.isNull(); });
    const bool full = jobs_.size() >= 8;
    if (full) {
        emit failure("同時に実行できる拡張機能は 8 件までです。");
        return;
    }
    QString error;
    const auto current = read(ext.directory, error);
    const bool consistent =
        error.isEmpty() && current.digest == ext.digest && current.program == ext.program;
    if (!consistent) {
        emit failure(ext.name + " が変更されました。拡張機能を再読み込みしてください。");
        return;
    }
    const bool large = file->document.characterCount() - 1 > 4 * 1024 * 1024;
    if (large) {
        emit failure("拡張機能に渡せるテキストは UTF-16 で 4M コード単位までです。");
        return;
    }
    const auto requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto span = std::make_shared<trace::Span>(
        "extension.request", QJsonObject{{"extensionId", ext.id},
                                         {"extensionRequestId", requestId},
                                         {"kind", onSave ? "didSave" : "command"}});
    const trace::Scope scope(span->context());
    const auto revision = file->revision();
    const auto path = file->path;
    const ExtensionRequest envelope{requestId, span->context().traceId, workspace, command, from,
                                    to};
    const auto request = envelope.encode(*file);
    const Command task{ext.program,   {},
                       ext.directory, QJsonDocument(request).toJson(QJsonDocument::Compact),
                       8000,          8 * 1024 * 1024};
    auto* job =
        Job::run(this, task,
                 [this, doc = QPointer(file), envelope, span, revision, path, onSave, id = ext.id,
                  generation = generation_](const RunResult& result) {
                     const bool cancelled = generation != generation_ || !doc;
                     if (cancelled)
                         return;
                     const bool stale = doc->revision() != revision || doc->path != path;
                     if (stale) {
                         span->finish("stale");
                         emit message("実行中に内容が変わったため拡張機能の結果を破棄しました。");
                         return;
                     }
                     const auto response = QJsonDocument::fromJson(result.out).object();
                     const bool valid = result.ok() && envelope.accepts(response);
                     if (!valid) {
                         span->finish("error", {{"reason", result.ok() ? "response" : "process"}});
                         emit failure(id + "   " +
                                      (result.ok() ? QString("応答が不正です。")
                                                   : result.message().left(2048)));
                         return;
                     }
                     const auto problem = apply(doc, response, id, !onSave);
                     const bool rejected = !problem.isEmpty();
                     if (rejected) {
                         span->finish("error", {{"reason", "edits"}});
                         emit failure(id + "   " + problem);
                         return;
                     }
                     const auto notice = response.value("message").toString();
                     const bool show = !notice.isEmpty();
                     if (show)
                         emit message(notice.left(500));
                     span->finish();
                     emit completed(id);
                 });
    jobs_.append(job);
}

QString Extensions::apply(Buffer* file, const QJsonObject& response, const QString& source,
                          bool allowChanges) {
    const auto changes = response.value("edits");
    const auto items = response.value("diagnostics");
    const bool invalid = (!changes.isUndefined() && !changes.isArray()) ||
                         (!items.isUndefined() && !items.isArray()) ||
                         changes.toArray().size() > 4000 || items.toArray().size() > 4000;
    if (invalid)
        return "編集または診断の形式が不正です。";
    const bool readOnly = !allowChanges && !changes.toArray().isEmpty();
    if (readOnly)
        return "保存イベントからの編集はできません。";
    QVector<Match> edits;
    const auto array = changes.toArray();
    for (const auto& value : array) {
        const auto edit = value.toObject();
        const int start = edit.value("start").toInt(-1);
        const int end = edit.value("end").toInt(-1);
        const auto replacement = edit.value("text");
        const bool safe = start >= 0 && end >= start && replacement.isString();
        if (!safe)
            return "編集範囲または文字列が不正です。";
        edits.push_back({start, end - start, replacement.toString()});
    }
    std::sort(edits.begin(), edits.end(),
              [](const auto& a, const auto& b) { return a.start < b.start; });
    QVector<Diagnostic> diagnostics;
    const auto notes = items.toArray();
    for (const auto& value : notes) {
        const auto data = value.toObject();
        const auto kind = data.value("severity").toString();
        const auto line = data.value("line").toInt();
        const auto column = data.value("column").toInt();
        const auto message = data.value("message").toString();
        const auto block = file->document.findBlockByNumber(line - 1);
        const bool valid = line > 0 && block.isValid() && column > 0 && column <= block.length() &&
                           !message.isEmpty();
        if (!valid)
            return "診断位置またはメッセージが不正です。";
        const auto severity = kind == "error"     ? Severity::Error
                              : kind == "warning" ? Severity::Warning
                                                  : Severity::Info;
        diagnostics.push_back({file->path, line, column,
                               std::clamp(data.value("length").toInt(1), 1, block.length()),
                               severity, message.left(2048), source});
    }
    const bool rejected = !edits.isEmpty() && !file->edit(edits);
    if (rejected)
        return "編集範囲が重複しているか、変更後の文書が不正です。";
    const bool reporting = !items.isUndefined();
    if (reporting)
        file->setIssues("extension:" + source, diagnostics);
    return {};
}
} // namespace cppcode
