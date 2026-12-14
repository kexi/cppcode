#include "services/build.hpp"

#include "core/files.hpp"

#include <QDir>
#include <QFile>
#include <QStringConverter>

namespace cppcode {
namespace {
QString compiler() {
    const auto clang = findTool("clang++");
    return clang.isEmpty() ? findTool("c++") : clang;
}

bool requestCodeModel(const QString& directory) {
    const QDir query(QDir(directory).filePath(".cmake/api/v1/query"));
    const bool prepared = query.mkpath(".");
    if (!prepared)
        return false;
    QFile marker(query.filePath("codemodel-v2"));
    return QFileInfo(marker).isFile() || marker.open(QIODevice::WriteOnly | QIODevice::NewOnly);
}
} // namespace

void Build::start(const Request& request) {
    const bool active = busy();
    if (active)
        return;
    request_ = request;
    cancelled_ = false;
    span_ = std::make_unique<trace::Span>("build");
    const trace::Scope scope(span_->context());
    emit diagnostics({});
    const bool single = request.task == Task::RunFile;
    if (single) {
        const auto source = normalizedPath(request.source);
        const bool valid = QFileInfo(source).isFile() && isCpp(source) && scratch_.isValid();
        if (!valid) {
            end("保存済みの C / C++ ファイルを選んでください。");
            return;
        }
        const auto program = scratch_.filePath("program-" + QString::number(++serial_));
        const auto language = languageId(source);
        const bool c = language == "c" || language == "objective-c";
        const auto dialect = language == "cpp"             ? QString("c++")
                             : language == "objective-cpp" ? QString("objective-c++")
                                                           : language;
        const QStringList args{"-x",    dialect, c ? "-std=c17" : "-std=c++20", "-O0", "-g", "-o",
                               program, source};
        run({compiler(), args, QFileInfo(source).absolutePath()}, "build.file",
            [this, program] { end({}, program); });
        return;
    }
    const bool project = !request.root.isEmpty() &&
                         QFileInfo(QDir(request.root).filePath("CMakeLists.txt")).isFile();
    if (!project) {
        end("CMakeLists.txt のあるフォルダーを開いてください。");
        return;
    }
    buildDir_ = QDir(request.root).filePath("build");
    const bool configured = QFileInfo(QDir(buildDir_).filePath("CMakeCache.txt")).isFile();
    const bool needsTargets =
        request.task == Task::RunProject && executableTargets(buildDir_).isEmpty();
    const bool configureFirst = !configured || request.task == Task::Configure || needsTargets;
    if (configureFirst)
        configure();
    else
        compile();
}

void Build::configure() {
    const bool ready = requestCodeModel(buildDir_);
    if (!ready) {
        end("build に CMake File API の要求を作成できません。");
        return;
    }
    QStringList args{"-S", request_.root, "-B", buildDir_, "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON"};
    const bool initial = !QFileInfo::exists(QDir(buildDir_).filePath("CMakeCache.txt"));
    if (initial) {
        args << "-DCMAKE_BUILD_TYPE=Debug";
        const bool ninja = !findTool("ninja").isEmpty();
        if (ninja)
            args << "-G" << "Ninja";
    }
    run({findTool("cmake"), args, request_.root}, "build.configure", [this] {
        const bool configureOnly = request_.task == Task::Configure;
        if (configureOnly)
            end();
        else
            compile();
    });
}

void Build::compile() {
    QStringList args{"--build", buildDir_, "--parallel", "6", "--config", "Debug"};
    const bool runTarget = request_.task == Task::RunProject;
    if (runTarget) {
        const auto targets = executableTargets(buildDir_);
        const bool choose = targets.size() > 1 && request_.target.isEmpty();
        if (choose) {
            const bool debug = request_.debug;
            end();
            emit chooseTarget(debug);
            return;
        }
        const bool only = targets.size() == 1 && request_.target.isEmpty();
        if (only)
            request_.target = targets.first().name;
        const bool found =
            std::any_of(targets.cbegin(), targets.cend(),
                        [this](const auto& target) { return target.name == request_.target; });
        if (!found) {
            end("実行可能な CMake ターゲットがありません。再構成または選択してください。");
            return;
        }
        args << "--target" << request_.target;
    }
    run({findTool("cmake"), args, request_.root}, "build.compile", [this] {
        const bool test = request_.task == Task::Test;
        const bool execute = request_.task == Task::RunProject;
        if (test) {
            run({findTool("ctest"),
                 {"--test-dir", buildDir_, "-C", "Debug", "--output-on-failure",
                  "--no-tests=error"},
                 request_.root},
                "build.test", [this] { end(); });
        } else if (execute)
            executeProject();
        else
            end();
    });
}

void Build::executeProject() {
    const auto targets = executableTargets(buildDir_);
    for (const auto& target : targets) {
        const bool selected = target.name == request_.target;
        if (selected) {
            end({}, target.executable);
            return;
        }
    }
    end("ビルド後のターゲットが見つかりません。");
}

void Build::run(Command task, const QString& event, auto next) {
    task.event = event;
    task.timeoutMs = 10 * 60 * 1000;
    const auto directory = event == "build.compile" ? buildDir_ : task.directory;
    emit output("\n› " + QFileInfo(task.program).fileName() + " " + task.args.join(" ") + "\n");
    job_ = Job::run(
        this, std::move(task), [this, directory, next = std::move(next)](const RunResult& result) {
            job_ = nullptr;
            const bool cancelled = cancelled_;
            if (cancelled) {
                end("処理を中止しました。");
                return;
            }
            const auto issues = parseDiagnostics(QString::fromUtf8(result.out) + "\n" +
                                                     QString::fromUtf8(result.err),
                                                 directory, "Build");
            const bool found = !issues.isEmpty();
            if (found)
                emit diagnostics(issues);
            const bool success = result.ok();
            if (!success) {
                end(result.error.isEmpty()
                        ? QString("処理に失敗しました（終了コード %1）。").arg(result.code)
                        : result.error);
                return;
            }
            next();
        });
    const auto out = std::make_shared<QStringDecoder>(QStringDecoder::Utf8);
    const auto err = std::make_shared<QStringDecoder>(QStringDecoder::Utf8);
    connect(job_, &Job::output, this, [this, out, err](const QByteArray& data, bool error) {
        emit output((error ? err : out)->decode(data));
    });
}

void Build::stop() {
    const bool processing = job_ != nullptr;
    if (!processing)
        return;
    cancelled_ = true;
    job_->cancel();
}

void Build::end(const QString& reason, const QString& program) {
    const bool valid =
        program.isEmpty() || (QFileInfo(program).isExecutable() && QFileInfo(program).isFile());
    const bool success = reason.isEmpty() && valid;
    const auto message = success ? QString("処理が完了しました。")
                         : valid ? reason
                                 : QString("実行ファイルを確認できません。");
    const bool debug = request_.debug;
    const auto directory =
        request_.root.isEmpty() ? QFileInfo(request_.source).absolutePath() : request_.root;
    const trace::Scope scope(span_->context());
    span_->finish(success ? "ok" : cancelled_ ? "cancelled" : "error");
    span_.reset();
    emit output(message + "\n");
    emit finished(success, message);
    const bool launchable = success && !program.isEmpty();
    if (launchable)
        emit launch(program, directory, debug);
}
} // namespace cppcode
