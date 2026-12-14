#include "services/git.hpp"

#include <QDir>
#include <QFileInfo>
#include <utility>

namespace cppcode {
namespace {
QString gitFolder(const QString& folder) {
    const bool valid = !folder.isEmpty() && QFileInfo(folder).isDir();
    if (!valid)
        return {};
    QDir dir(folder);
    do {
        const QFileInfo marker(dir.filePath(".git"));
        const bool found = marker.isDir() || marker.isFile();
        if (found)
            return dir.absolutePath();
    } while (dir.cdUp());
    return {};
}

Command git(const QString& root, const QStringList& args, bool write = false) {
    QStringList options{"--no-pager"};
    const bool paths = args.contains("--");
    if (paths)
        options << "--literal-pathspecs";
    if (!write)
        options << "--no-optional-locks" << "-c" << "core.fsmonitor=false";
    Command task{findTool("git"), options + args, root};
    task.event = "git." + args.first();
    // A parent Git hook can point these at a different working tree.
    for (const auto* name :
         {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_OBJECT_DIRECTORY",
          "GIT_ALTERNATE_OBJECT_DIRECTORIES", "GIT_PREFIX"})
        task.environment.insert(name, QString{});
    task.environment.insert("GIT_NO_LAZY_FETCH", "1");
    return task;
}

QString pathName(const QByteArray& bytes) {
    const auto path = QString::fromUtf8(bytes);
    const bool valid = !path.isEmpty() && !path.startsWith('/') && path.toUtf8() == bytes &&
                       !path.split('/').contains("..") && QDir::cleanPath(path) == path &&
                       path != ".";
    return valid ? path : QString{};
}

QByteArray lastField(const QByteArray& line, int separators) {
    qsizetype start = 0;
    for (int i = 0; i < separators; ++i) {
        const auto index = line.indexOf(' ', start);
        const bool missing = index < start;
        if (missing)
            return {};
        start = index + 1;
    }
    return line.mid(start);
}

QStringList paths(const GitChange& file) {
    QStringList result{file.path};
    const bool renamed = file.code == 'R' && !file.original.isEmpty();
    if (renamed)
        result << file.original;
    return result;
}
} // namespace

GitStatus parseGitStatus(const QByteArray& data) {
    GitStatus report;
    const bool complete = data.endsWith('\0');
    if (!complete)
        return {};
    const auto fields = data.split('\0');
    for (qsizetype i = 0; i < fields.size() - 1; ++i) {
        const auto& row = fields.at(i);
        const bool header = row.startsWith("# ");
        if (header) {
            const auto field = row.split(' ').value(1);
            const auto value = QString::fromUtf8(lastField(row, 2));
            if (const bool head = field == "branch.oid"; head) {
                report.initial = value == "(initial)";
                report.head = value;
            } else if (const bool branch = field == "branch.head"; branch)
                report.branch = value;
            else if (const bool upstream = field == "branch.upstream"; upstream)
                report.upstream = value;
            else if (const bool divergence = field == "branch.ab"; divergence)
                report.divergence = value;
            continue;
        }
        const bool untracked = row.startsWith("? ");
        if (untracked) {
            const auto path = pathName(row.mid(2));
            const bool bad = path.isEmpty();
            if (bad)
                return {};
            report.changes.append({path, {}, '?'});
            continue;
        }
        const bool ignored = row.startsWith("! ");
        if (ignored)
            continue;
        const bool rename = row.startsWith("2 ");
        const bool conflict = row.startsWith("u ");
        const bool tracked = row.startsWith("1 ") || rename || conflict;
        const bool possible = tracked && row.size() >= 5 && row[4] == ' ';
        if (!possible)
            return {};
        const auto path = pathName(lastField(row, rename ? 9 : conflict ? 10 : 8));
        const auto original = rename ? pathName(fields.value(++i)) : QString{};
        const bool bad = path.isEmpty() || (rename && original.isEmpty());
        if (bad)
            return {};
        if (conflict) {
            report.changes.append({path, {}, 'U', false, true});
            continue;
        }
        for (int side = 0; side < 2; ++side) {
            const char code = row.at(2 + side);
            const bool unchanged = code == '.';
            if (unchanged)
                continue;
            const bool valid = QByteArrayLiteral("MADRTCU").contains(code);
            if (!valid)
                return {};
            const bool moved = code == 'R' || code == 'C';
            report.changes.append(
                {path, moved ? original : QString{}, QChar::fromLatin1(code), side == 0});
        }
    }
    report.valid = !report.branch.isEmpty() && !report.head.isEmpty();
    return report;
}

GitRepository::GitRepository(QObject* parent) : QObject(parent) {}

void GitRepository::stopPreview() {
    ++diffSequence_;
    const auto old = std::exchange(preview_, {});
    if (old)
        old->cancel();
}

void GitRepository::setFolder(const QString& folder) {
    ++generation_;
    stopPreview();
    root_ = gitFolder(folder);
    status_ = {};
    pending_ = false;
    busy_ = false;
    emit changed();
    emit busyChanged();
}

void GitRepository::begin() {
    busy_ = true;
    stopPreview();
    emit busyChanged();
}

void GitRepository::finish(const QString& problem) {
    busy_ = false;
    emit busyChanged();
    const bool failed = !problem.isEmpty();
    if (failed)
        emit failure(problem.left(4096));
    const bool requested = std::exchange(pending_, false);
    if (requested)
        refresh();
}

void GitRepository::refresh() {
    const bool missing = root_.isEmpty();
    if (missing)
        return;
    if (busy_) {
        pending_ = true;
        return;
    }
    begin();
    readStatus(++generation_);
}

void GitRepository::readStatus(quint64 generation) {
    auto task = git(root_, {"status", "--porcelain=v2", "--branch", "-z", "--untracked-files=all",
                            "--ignore-submodules=all"});
    Job::run(this, std::move(task), [this, generation](const RunResult& result) {
        const bool stale = generation != generation_;
        if (stale)
            return;
        status_ = result.ok() ? parseGitStatus(result.out) : GitStatus{};
        const bool failed = !status_.valid;
        if (failed)
            status_ = {};
        emit changed();
        finish(!result.ok() ? result.message()
               : failed     ? QString("Git の状態を読み取れません。")
                            : QString{});
    });
}

void GitRepository::preview(const GitChange& file) {
    stopPreview();
    const bool valid = !busy_ && status_.valid && status_.changes.contains(file);
    if (!valid)
        return;
    QStringList args{"diff", "--no-ext-diff", "--no-textconv", "--no-color", "--no-relative"};
    const bool untracked = file.code == '?';
    if (untracked) {
        const QFileInfo info(root_ + "/" + file.path);
        const bool regular = info.isFile() || info.isSymLink();
        if (!regular) {
            emit failure("通常のファイルのみ差分を表示できます。");
            return;
        }
        args << "--no-index" << "--" << "/dev/null" << file.path;
    } else {
        if (file.staged)
            args << "--cached";
        args << "--" << paths(file);
    }
    auto task = git(root_, args);
    task.byteLimit = 2 * 1024 * 1024;
    // --no-index implies --exit-code. A difference is a successful preview.
    if (untracked)
        task.successCodes.append(1);
    preview_ =
        Job::run(this, std::move(task), [this, file, id = diffSequence_](const RunResult& result) {
            const bool current = id == diffSequence_;
            if (!current)
                return;
            preview_ = nullptr;
            const bool failed = !result.ok();
            if (failed) {
                emit failure(result.message().left(4096));
                return;
            }
            emit diffReady(file.path, QString::fromUtf8(result.out));
        });
}

void GitRepository::stage(const GitChange& file) {
    const bool valid = !file.staged && status_.changes.contains(file);
    if (valid)
        write(QStringList{"add", "-A", "--"} + paths(file));
}

void GitRepository::unstage(const GitChange& file) {
    const bool valid = file.staged && status_.changes.contains(file);
    if (!valid)
        return;
    const auto args = status_.initial ? QStringList{"rm", "--cached", "--"}
                                      : QStringList{"restore", "--staged", "--"};
    write(args + paths(file));
}

void GitRepository::commit(const QString& message) {
    const auto& files = status_.changes;
    const bool staged =
        std::any_of(files.cbegin(), files.cend(), [](const auto& f) { return f.staged; });
    const bool conflict =
        std::any_of(files.cbegin(), files.cend(), [](const auto& f) { return f.conflicted; });
    const bool ready = staged && !conflict && !message.trimmed().isEmpty();
    if (!ready) {
        emit failure("競合を解決し、変更をステージしてメッセージを入力してください。");
        return;
    }
    write({"commit", "--file=-"}, message);
}

void GitRepository::write(const QStringList& args, const QString& message) {
    const bool ready = !busy_ && status_.valid && !root_.isEmpty();
    if (!ready)
        return;
    begin();
    const auto generation = ++generation_;
    auto task = git(root_, args, true);
    task.input = message.toUtf8();
    task.timeoutMs = 120000;
    Job::run(this, std::move(task),
             [this, generation, commit = !message.isEmpty()](const RunResult& result) {
                 const bool stale = generation != generation_;
                 if (stale)
                     return;
                 const bool success = result.ok();
                 if (!success)
                     emit failure(result.message().left(4096));
                 else if (commit)
                     emit committed(QString::fromUtf8(result.out).trimmed());
                 pending_ = false;
                 readStatus(generation);
             });
}
} // namespace cppcode
