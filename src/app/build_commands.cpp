#include "app/icons.hpp"
#include "app/main_window.hpp"
#include "editor/terminal.hpp"

#include <QBoxLayout>
#include <QDir>
#include <QMessageBox>
#include <QToolButton>

namespace cppcode {
void MainWindow::setupBuild() {
    using Task = Build::Task;
    command(
        "実行", "cmakeConfigure", "CMake を構成", {}, [this] { startBuild(Task::Configure); },
        "gear");
    command(
        "実行", "cmakeBuild", "プロジェクトをビルド", "Ctrl+Shift+B",
        [this] { startBuild(Task::BuildProject); }, "build");
    command(
        "実行", "cmakeTest", "ビルドして CTest を実行", {}, [this] { startBuild(Task::Test); },
        "check");
    command(
        "実行", "selectTarget", "実行するターゲットを選択…", {},
        [this] { chooseTarget(false, false); }, "build");
    command(
        "実行", "runFile", "現在の C / C++ ファイルをコンパイルして実行", {},
        [this] { startBuild(Task::RunFile); }, "play");
    auto* run = command(
        "実行", "run", "デバッグなしで実行", "Ctrl+F5", [this] { startBuild(defaultTask()); },
        "play");
    command("実行", "stopBuild", "ビルド・テストを中止", {}, [this] { build_.stop(); }, "stop");
    command(
        "実行", "stopRun", "実行中のプログラムを停止", {},
        [this] {
            if (runTerminal_)
                runTerminal_->stop();
        },
        "stop");
    auto* button = toolButton("play", run->text());
    button->setObjectName("top-run");
    topActions_->addWidget(button);
    connect(button, &QToolButton::clicked, run, &QAction::trigger);
    connect(this, &MainWindow::workspaceChanged, this, [this] {
        build_.stop();
        target_.clear();
        updateBuildIssues({});
    });
    connect(this, &MainWindow::documentOpened, this, [this](Buffer* file) {
        const auto issues = buildIssues_.take(file->path);
        const bool found = !issues.isEmpty();
        if (found)
            file->setIssues("Build", issues);
    });
    connect(&build_, &Build::output, this, &MainWindow::appendOutput);
    connect(&build_, &Build::diagnostics, this, &MainWindow::updateBuildIssues);
    connect(&build_, &Build::finished, this, [this](bool success, const QString& message) {
        tell(message);
        const bool problems = !success && hasBuildIssues_;
        if (problems)
            showPanel("problems", false);
    });
    connect(&build_, &Build::chooseTarget, this, [this](bool debug) { chooseTarget(true, debug); });
    connect(&build_, &Build::launch, this,
            [this](const QString& program, const QString& directory, bool debug) {
                if (debug) {
                    launchDebug(program, directory);
                    return;
                }
                runTerminal_ = startTerminal(program, {}, directory);
                connect(runTerminal_, &Terminal::exited, this, [this](int code) {
                    const auto status = QString("プログラム終了（コード %1）").arg(code);
                    appendOutput(status + "\n");
                    tell(status);
                });
            });
}

void MainWindow::updateBuildIssues(const QVector<Diagnostic>& issues) {
    hasBuildIssues_ = !issues.isEmpty();
    buildIssues_.clear();
    for (const auto& issue : issues)
        buildIssues_[issue.path].append(issue);
    for (auto* file : std::as_const(documents_)) {
        const auto updated = buildIssues_.take(file->path);
        const auto existing = file->issues();
        const bool change =
            !updated.isEmpty() || std::any_of(existing.cbegin(), existing.cend(),
                                              [](const auto& d) { return d.source == "Build"; });
        if (change)
            file->setIssues("Build", updated);
    }
    refreshProblems();
}

Build::Task MainWindow::defaultTask() const {
    const bool project =
        !root_.isEmpty() && QFileInfo::exists(QDir(root_).filePath("CMakeLists.txt"));
    return project ? Build::Task::RunProject : Build::Task::RunFile;
}

void MainWindow::startBuild(Build::Task task, bool debug) {
    const bool busy = build_.busy();
    if (busy) {
        tell("すでにビルド中です。");
        return;
    }
    const bool single = task == Build::Task::RunFile;
    auto* file = buffer();
    const bool noFile = single && (!file || !isCpp(file->name()));
    if (noFile) {
        tell("C / C++ のソースを選んでください。");
        return;
    }
    QList<Buffer*> modified;
    for (auto* doc : std::as_const(documents_)) {
        const bool included = single ? doc == file : insideDirectory(root_, doc->path);
        const bool dirty = included && (doc->document.isModified() || doc->path.isEmpty());
        if (dirty)
            modified.append(doc);
    }
    const bool saveFirst = !modified.isEmpty();
    if (saveFirst) {
        const bool accepted =
            QMessageBox::question(
                this, "ビルド前に保存",
                QString("対象の %1 ファイルを保存して続行しますか？").arg(modified.size())) ==
            QMessageBox::Yes;
        if (!accepted)
            return;
        for (auto* doc : std::as_const(modified)) {
            const bool saved = save(doc);
            if (!saved)
                return;
        }
    }
    showPanel("output", false);
    build_.start({task, root_, single ? file->path : QString{}, target_, debug});
}

void MainWindow::chooseTarget(bool execute, bool debug) {
    const auto targets = executableTargets(QDir(root_).filePath("build"));
    const bool empty = targets.isEmpty();
    if (empty) {
        tell("「CMake を構成」で実行可能なターゲットを生成してください。");
        return;
    }
    QList<Choice> options;
    for (const auto& target : targets)
        options.append({target.name,
                        target.name,
                        QDir(root_).relativeFilePath(target.executable),
                        "play",
                        {}});
    auto* picker = new Picker(this, "実行するターゲットを選択", options,
                              [this, execute, debug](const QString& name, const QString&) {
                                  target_ = name;
                                  tell("実行対象  " + name);
                                  if (execute)
                                      startBuild(Build::Task::RunProject, debug);
                              });
    picker->popup();
}
} // namespace cppcode
