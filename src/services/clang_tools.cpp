#include "services/clang_tools.hpp"

#include "editor/code_editor.hpp"

#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QTemporaryDir>
#include <memory>

namespace cppcode {
namespace {
QString fileName(const Buffer* file, const QString& root) {
    return file->path.isEmpty() ? QDir(root).absoluteFilePath(file->name()) : file->path;
}

bool writeBytes(const QString& path, const QByteArray& contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::NewOnly) &&
           file.write(contents) == contents.size() && file.flush();
}

bool overlay(const QString& path, const QString& contents, const QTemporaryDir& dir) {
    const auto snapshot = dir.filePath("source");
    const QJsonObject root{{"type", "file"},
                           {"name", path},
                           {"external-contents", snapshot},
                           {"use-external-name", false}};
    const QJsonDocument description(QJsonObject{{"version", 0}, {"roots", QJsonArray{root}}});
    return dir.isValid() && writeBytes(snapshot, contents.toUtf8()) &&
           writeBytes(dir.filePath("overlay.json"), description.toJson(QJsonDocument::Compact));
}

int utf16Offset(const QByteArray& bytes, int offset) {
    const auto clamped = std::clamp<qsizetype>(offset, 0, bytes.size());
    return static_cast<int>(QString::fromUtf8(bytes.constData(), clamped).size());
}
} // namespace

ClangTools::ClangTools(QObject* parent) : QObject(parent) {}

void ClangTools::stop() {
    if (formatter_)
        formatter_->cancel();
    if (analyzer_)
        analyzer_->cancel();
}

Job* ClangTools::launchFormat(Buffer* file, CodeEditor* view, const QString& path, int firstLine,
                              int lastLine) {
    const auto serial = ++formatSerial_;
    if (formatter_)
        formatter_->cancel();
    const auto text = file->text();
    const auto input = text.toUtf8();
    auto args = formatArgs(path, firstLine, lastLine);
    const auto cursor = view ? view->textCursor().position() : 0;
    const auto byteOffset = text.first(std::min<qsizetype>(cursor, text.size())).toUtf8().size();
    args << "--cursor=" + QString::number(byteOffset);
    const auto name = file->path;
    const auto revision = file->revision();
    emit message("clang-format で整形中…");
    const Command command{
        findTool("clang-format"), args, QFileInfo(path).absolutePath(), input, 15000,
        2 * maxDocumentBytes};
    return Job::run(
        this, command,
        [this, doc = QPointer(file), target = QPointer(view), name, revision, cursor, text,
         serial](const RunResult& result) {
            const bool superseded = serial != formatSerial_;
            if (superseded)
                return;
            formatter_ = nullptr;
            const bool stale = !doc || doc->path != name || doc->revision() != revision;
            if (stale) {
                emit message("整形中に編集されたため、結果を破棄しました。");
                emit formatted(false);
                return;
            }
            const auto newline = result.out.indexOf('\n');
            const auto meta = QJsonDocument::fromJson(result.out.left(newline)).object();
            const bool valid = result.ok() && newline >= 0 && meta.value("Cursor").isDouble();
            if (!valid) {
                const auto reason =
                    result.ok() ? QString("カーソル情報のない応答です。") : result.message();
                emit output("clang-format\n" + reason + "\n");
                emit message("整形できません。出力を確認してください。");
                emit formatted(false);
                return;
            }
            const auto data = result.out.mid(newline + 1);
            const auto content = decode(data);
            const bool safe =
                content && (text.trimmed().isEmpty() || !content.file.text.trimmed().isEmpty());
            if (!safe) {
                emit output("clang-format の出力が不正なため変更しませんでした。\n");
                emit formatted(false);
                return;
            }
            const bool different = text != content.file.text;
            if (different) {
                const bool follow = target && target->textCursor().position() == cursor;
                if (target)
                    target->replaceText(content.file.text);
                else
                    doc->replaceAll(content.file.text);
                if (follow)
                    target->select(utf16Offset(data, meta.value("Cursor").toInt()), 0);
            }
            const bool incomplete = meta.value("IncompleteFormat").toBool();
            emit message(incomplete  ? "構文が不完全な箇所を除いて整形しました。"
                         : different ? "clang-format で整形しました。"
                                     : "整形済みです。");
            emit formatted(true);
        });
}

void ClangTools::format(CodeEditor* view, const QString& root, bool selectionOnly) {
    const bool valid = view != nullptr;
    if (!valid)
        return;
    auto* file = view->buffer();
    const auto path = fileName(file, root);
    int first = 0;
    int last = 0;
    if (selectionOnly) {
        const auto cursor = view->textCursor();
        const bool selected = cursor.hasSelection();
        if (!selected) {
            emit message("整形する範囲を選択してください。");
            return;
        }
        first = view->document()->findBlock(cursor.selectionStart()).blockNumber() + 1;
        last = view->document()->findBlock(cursor.selectionEnd() - 1).blockNumber() + 1;
    }
    formatter_ = launchFormat(file, view, path, first, last);
}

bool ClangTools::beforeSave(Buffer* file, const QString& path, CodeEditor* view) {
    const bool empty = file->document.isEmpty();
    if (empty)
        return true;
    // Closing a dirty tab must wait for the same snapshot that is about to be saved.
    QEventLoop loop;
    bool success = false;
    connect(this, &ClangTools::formatted, &loop, [&](bool ok) {
        success = ok;
        loop.quit();
    });
    formatter_ = launchFormat(file, view, path, 0, 0);
    loop.exec(QEventLoop::ExcludeUserInputEvents);
    return success;
}

void ClangTools::inspect(Buffer* file, const QString& root) {
    const bool supported = file && isCpp(file->name());
    if (!supported) {
        emit message("clang-tidy で検査する C または C++ ファイルを開いてください。");
        return;
    }
    const auto serial = ++inspectSerial_;
    if (analyzer_)
        analyzer_->cancel();
    const auto path = fileName(file, root);
    auto scratch = std::make_shared<QTemporaryDir>();
    const auto text = file->text();
    const bool prepared = overlay(path, text, *scratch);
    if (!prepared) {
        emit message("検査用の一時ファイルを作成できません。");
        return;
    }
    auto args = tidyArgs(path, root);
    args.prepend("--vfsoverlay=" + scratch->filePath("overlay.json"));
    args.prepend("--use-color=false");
    const auto cwd = QFileInfo(path).absolutePath();
    const auto revision = file->revision();
    const auto original = file->path;
    file->setIssues("clang-tidy", {});
    emit message("clang-tidy で検査中…");
    analyzer_ = Job::run(
        this, {findTool("clang-tidy"), args, cwd, {}, 120000},
        [this, doc = QPointer(file), original, path, revision, scratch, cwd,
         serial](const RunResult& result) {
            const bool superseded = serial != inspectSerial_;
            if (superseded)
                return;
            analyzer_ = nullptr;
            const bool stale = !doc || doc->path != original || doc->revision() != revision;
            if (stale) {
                emit message("検査中に編集されたため、古い診断を破棄しました。");
                return;
            }
            const auto log = QString::fromUtf8(result.out) + "\n" + QString::fromUtf8(result.err);
            auto issues = parseDiagnostics(log, cwd, "clang-tidy");
            const bool failed = !result.ok() && issues.isEmpty();
            if (failed) {
                emit output("clang-tidy\n" + result.message() + "\n");
                emit message("検査できません。出力を確認してください。");
                return;
            }
            for (auto& issue : issues) {
                const bool local = issue.path == path || issue.path == scratch->filePath("source");
                if (!local)
                    continue;
                issue.path = original;
                const auto line = doc->document.findBlockByNumber(issue.line - 1).text();
                issue.column = utf16Offset(line.toUtf8(), issue.column - 1) + 1;
                int size = 0;
                while (issue.column - 1 + size < line.size() &&
                       (line.at(issue.column - 1 + size).isLetterOrNumber() ||
                        line.at(issue.column - 1 + size) == '_'))
                    ++size;
                issue.length = std::max(1, size);
            }
            doc->setIssues("clang-tidy", issues);
            emit message(QString("clang-tidy  ·  %1 件").arg(issues.size()));
            emit inspected(doc);
        });
}
} // namespace cppcode
