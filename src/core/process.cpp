#include "core/process.hpp"

#include "core/files.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <utility>

namespace cppcode {
QString RunResult::message() const {
    QStringList parts;
    const bool hasError = !error.isEmpty();
    if (hasError)
        parts << error;
    const auto details = QString::fromUtf8(err.isEmpty() ? out : err).trimmed();
    const bool hasDetails = !details.isEmpty();
    if (hasDetails)
        parts << details;
    return parts.isEmpty() ? QString("終了コード %1").arg(code) : parts.join('\n');
}

Job* Job::run(QObject* owner, Command command, Completion callback) {
    return new Job(owner, command, std::move(callback));
}

namespace {
QString toolName(const QString& path) {
    const auto name = QFileInfo(path).fileName();
    static const QStringList known{"clang-format", "clang-tidy", "clangd",   "cmake", "ctest",
                                   "git",          "clang++",    "lldb-dap", "rg"};
    return known.contains(name) ? name : QString("external");
}
} // namespace
Job::Job(QObject* owner, const Command& command, Completion callback)
    : QObject(owner), callback_(std::move(callback)), limit_(command.byteLimit),
      span_(command.event,
            {{"tool", toolName(command.program)}, {"inputBytes", command.input.size()}}) {
    result_.successCodes = command.successCodes;
    process_.setWorkingDirectory(command.directory);
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("NO_COLOR", "1");
    env.insert("GIT_TERMINAL_PROMPT", "0");
    for (auto it = command.environment.cbegin(); it != command.environment.cend(); ++it) {
        const bool remove = it.value().isNull();
        if (remove)
            env.remove(it.key());
        else
            env.insert(it.key(), it.value());
    }
    process_.setProcessEnvironment(env);
    timer_.setSingleShot(true);
    connect(&timer_, &QTimer::timeout, this, [this] {
        outcome_ = "timeout";
        abort("実行がタイムアウトしました。");
    });
    connect(&process_, &QProcess::readyReadStandardOutput, this, [this] { collect(false); });
    connect(&process_, &QProcess::readyReadStandardError, this, [this] { collect(true); });
    connect(&process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        const bool failed = error == QProcess::FailedToStart;
        if (!failed)
            return;
        result_.error = process_.program() + " を起動できません。 " + process_.errorString();
        finish(-1);
    });
    connect(&process_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        const bool crashed = status == QProcess::CrashExit && result_.error.isEmpty();
        if (crashed)
            result_.error = "プロセスが異常終了しました。";
        finish(code);
    });
    // Start on the next turn so even immediate failures reach the caller after it has connected.
    QTimer::singleShot(0, this, [this, command] {
        const bool cancelled = !callback_;
        if (cancelled)
            return;
        const bool missing = command.program.isEmpty();
        if (missing) {
            result_.error = "実行ファイルが見つかりません。設定でパスを指定してください。";
            finish(-1);
            return;
        }
        process_.start(command.program, command.args);
        const bool hasInput = !command.input.isEmpty();
        if (hasInput)
            process_.write(command.input);
        process_.closeWriteChannel();
        const bool timed = command.timeoutMs > 0;
        if (timed)
            timer_.start(command.timeoutMs);
    });
}

Job::~Job() {
    process_.disconnect(this);
    const bool running = process_.state() != QProcess::NotRunning;
    if (running) {
        process_.kill();
        process_.waitForFinished(1000);
    }
}

void Job::collect(bool errorStream) {
    const bool closed = !process_.isOpen();
    if (closed)
        return;
    const auto bytes =
        errorStream ? process_.readAllStandardError() : process_.readAllStandardOutput();
    const bool ignore = bytes.isEmpty() || !callback_;
    if (ignore)
        return;
    const bool overLimit = bytes.size() + result_.out.size() + result_.err.size() > limit_;
    if (overLimit) {
        result_.error = "出力が上限を超えたため停止しました。";
        const bool running = process_.state() != QProcess::NotRunning;
        if (running)
            process_.kill();
        return;
    }
    (errorStream ? result_.err : result_.out).append(bytes);
    const trace::Scope active(span_.context());
    emit output(bytes, errorStream);
}

void Job::cancel() {
    outcome_ = "cancelled";
    abort("中止しました。");
}

void Job::abort(const QString& error) {
    const bool done = !callback_;
    if (done)
        return;
    result_.error = error;
    const bool running = process_.state() != QProcess::NotRunning;
    if (running)
        process_.kill();
    else
        finish(-1);
}

void Job::finish(int code) {
    const bool done = !callback_;
    if (done)
        return;
    timer_.stop();
    collect(false);
    collect(true);
    result_.code = code;
    const trace::Scope active(span_.context());
    const auto status = outcome_.isEmpty() ? (result_.ok() ? "ok" : "error") : outcome_;
    span_.finish(status, {{"exitCode", code},
                          {"outputBytes", result_.out.size()},
                          {"errorBytes", result_.err.size()}});
    auto callback = std::exchange(callback_, {});
    deleteLater();
    callback(result_);
}

QVector<Diagnostic> parseDiagnostics(const QString& output, const QString& directory,
                                     const QString& source) {
    static const QRegularExpression pattern(
        R"(^(.+?):(\d+):(\d+):\s*(fatal error|error|warning|note|remark):\s*(.+)$)");
    static const QRegularExpression ansi("\\x1b\\[[0-9;]*m");
    QVector<Diagnostic> results;
    for (auto line : output.split('\n')) {
        const auto match = pattern.match(line.remove(ansi).trimmed());
        const bool valid = match.hasMatch();
        if (!valid)
            continue;
        const auto level = match.captured(4);
        const auto severity = level.contains("error") ? Severity::Error
                              : level == "warning"    ? Severity::Warning
                                                      : Severity::Info;
        const auto path = normalizedPath(QDir(directory).absoluteFilePath(match.captured(1)));
        results.push_back({path, match.captured(2).toInt(), match.captured(3).toInt(), 1, severity,
                           match.captured(5), source});
    }
    return results;
}

QStringList formatArgs(const QString& path, int firstLine, int lastLine) {
    QStringList args{"--style=file", "--fallback-style=LLVM", "--assume-filename=" + path};
    const bool range = firstLine > 0 && lastLine >= firstLine;
    if (range)
        args << QString("--lines=%1:%2").arg(firstLine).arg(lastLine);
    return args;
}

QStringList tidyArgs(const QString& path, const QString& root) {
    auto db = compileDirectory(path, root);
    QStringList args{path, "--quiet"};
    const bool hasDb = !db.isEmpty();
    if (hasDb)
        return args << "-p" << db;
    const bool c = languageId(path) == "c" || languageId(path) == "objective-c";
    return args << "--" << (c ? "-std=c17" : "-std=c++20");
}

QString findTool(const QString& name) {
    const auto setting = QSettings().value("tools/" + name).toString().trimmed();
    const bool override = !setting.isEmpty();
    if (override)
        return setting;
    auto path = QStandardPaths::findExecutable(name);
    const bool found = !path.isEmpty();
    if (found)
        return path;
    const QStringList common{QDir::homePath() + "/.nix-profile/bin",
                             "/etc/profiles/per-user/" + qEnvironmentVariable("USER") + "/bin",
                             "/run/current-system/sw/bin", "/usr/bin", "/usr/local/bin"};
    return QStandardPaths::findExecutable(name, common);
}
} // namespace cppcode
