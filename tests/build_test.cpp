#include "app/main_window.hpp"
#include "editor/terminal.hpp"
#include "services/build.hpp"
#include "ui_fixture.hpp"

#include <QDir>
#include <QPlainTextEdit>
#include <QSignalSpy>
#include <QTest>

using namespace cppcode;
namespace {
bool write(const QString& path, const QString& code) {
    TextFile data{code};
    return writeFile(path, data, true).status == SaveStatus::Saved;
}
bool project(const QString& folder) {
    return QDir().mkpath(folder) &&
           write(folder + "/CMakeLists.txt", R"cmake(cmake_minimum_required(VERSION 3.24)
project(orbit LANGUAGES CXX)
enable_testing()
add_executable(orbit main.cpp)
add_executable(viewer main.cpp)
add_test(NAME orbit COMMAND orbit)
)cmake") &&
           write(folder + "/main.cpp",
                 "#include <cstdio>\nint main(){std::puts(\"hello orbit\");}\n");
}
} // namespace
class BuildTest final : public QObject {
    Q_OBJECT
    QTemporaryDir settings_;
private slots:
    void initTestCase() {
        test::isolate("Build", settings_);
    }
    void configuresBuildsTestsAndResolvesTheChosenArtifact() {
        QTemporaryDir dir;
        const auto root = dir.filePath("project with spaces");
        QVERIFY(project(root));
        Build build;
        QString output;
        connect(&build, &Build::output, this, [&output](const auto& text) { output += text; });
        QSignalSpy finished(&build, &Build::finished);
        QSignalSpy launched(&build, &Build::launch);
        QSignalSpy choices(&build, &Build::chooseTarget);
        build.start({Build::Task::Test, root});
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 40000);
        QVERIFY2(finished.takeFirst().first().toBool(), qPrintable(output));
        QVERIFY(output.contains("100% tests passed"));
        QVERIFY(QFileInfo::exists(root + "/build/compile_commands.json"));
        const auto list = executableTargets(root + "/build");
        QCOMPARE(list.size(), 2);
        build.start({Build::Task::RunProject, root});
        QCOMPARE(choices.size(), 1);
        QVERIFY(launched.isEmpty());
        build.start({Build::Task::RunProject, root, {}, "viewer"});
        QTRY_COMPARE_WITH_TIMEOUT(launched.size(), 1, 10000);
        const auto program = launched.first()[0].toString();
        QCOMPARE(QFileInfo(program).fileName(), "viewer");
        QVERIFY(QFileInfo(program).isExecutable());
        build.start({Build::Task::RunProject, root, {}, "--clean-first"});
        QVERIFY(!finished.last()[0].toBool());
        QCOMPARE(launched.size(), 1);
    }
    void compilesSingleFileAndReportsBrokenSource() {
        QTemporaryDir dir;
        const auto path = dir.filePath("hello world.cpp");
        QVERIFY(write(path, "int main(){return ???;}\n"));
        Build build;
        QSignalSpy launched(&build, &Build::launch);
        QSignalSpy finished(&build, &Build::finished);
        QVector<Diagnostic> issues;
        connect(&build, &Build::diagnostics, this, [&issues](const auto& list) { issues = list; });
        const Build::Request request{Build::Task::RunFile, dir.path(), path};
        build.start(request);
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 15000);
        QVERIFY(!finished.takeFirst()[0].toBool());
        QVERIFY(launched.isEmpty());
        QVERIFY(!issues.isEmpty());
        QCOMPARE(issues.first().path, normalizedPath(path));
        QCOMPARE(issues.first().line, 1);
        QVERIFY(write(path, "int main(){return 0;}\n"));
        build.start(request);
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 15000);
        QVERIFY(finished.first()[0].toBool());
        QVERIFY(issues.isEmpty());
        QCOMPARE(launched.size(), 1);
        QVERIFY(QFileInfo(launched.first()[0].toString()).isExecutable());
        QVERIFY(!QFileInfo::exists(dir.filePath("a.out")));
        build.start(request);
        build.stop();
        QTRY_VERIFY(!build.busy());
        QCOMPARE(launched.size(), 1);
    }
    void failedCompileIsNavigableInTheEditor() {
        QTemporaryDir dir;
        const auto path = dir.filePath("broken.cpp");
        QVERIFY(write(path, "int main(){\nreturn missing;\n}\n"));
        MainWindow window;
        window.start({dir.path(), path}, false);
        window.show();
        window.runCommand("runFile");
        QTRY_VERIFY_WITH_TIMEOUT(!window.toolsBusy(), 20000);
        const auto issues = window.buffer()->issues();
        QVERIFY(!issues.isEmpty());
        QCOMPARE(issues.first().line, 2);
        QCOMPARE(issues.first().source, "Build");
        window.runCommand("nextProblem");
        QCOMPARE(window.editor()->textCursor().blockNumber(), 1);
        QVERIFY(!window.findChild<Terminal*>());
    }

    void runsFileInTheIntegratedTerminal() {
        const bool sandbox = qEnvironmentVariableIsSet("CPPCODE_PACKAGE_TEST");
        if (sandbox)
            QSKIP("Native CI exercises interactive terminals.");
        QTemporaryDir dir;
        const auto path = dir.filePath("orbit.cpp");
        QVERIFY(write(path, "#include <iostream>\nint main(){std::cout << 6*7 << std::endl;}\n"));
        MainWindow window;
        window.start({dir.path(), path}, false);
        window.show();
        window.runCommand("run");
        QTRY_VERIFY_WITH_TIMEOUT(!window.toolsBusy(), 20000);
        auto* terminal = window.findChild<Terminal*>();
        auto* output = window.findChild<QPlainTextEdit*>("output");
        QVERIFY2(terminal, qPrintable(output->toPlainText()));
        QTRY_VERIFY(!terminal->running());
        const auto details = (output->toPlainText() + "\n" + terminal->text()).toUtf8();
        QVERIFY2(output->toPlainText().contains("プログラム終了（コード 0）"), details.constData());
        QCOMPARE(terminal->text().trimmed(), "42");
    }
};
QTEST_MAIN(BuildTest)
#include "build_test.moc"
