#include "app/main_window.hpp"
#include "services/clang_tools.hpp"

#include <QFile>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeWidget>

using namespace cppcode;

class ClangTest : public QObject {
    Q_OBJECT
    QTemporaryDir dir_;
    QString path_;
    static bool put(const QString& path, const QString& text) {
        TextFile file{text};
        return writeFile(path, file, true).status == SaveStatus::Saved;
    }
private slots:
    void initTestCase() {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName("CppCodeTests");
        QCoreApplication::setApplicationName("ClangIntegration");
        qApp->setProperty("noLanguageServer", true);
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir_.path());
        QVERIFY(!findTool("clang-format").isEmpty());
        QVERIFY(!findTool("clang-tidy").isEmpty());
        path_ = dir_.filePath("日本語 test.cpp");
        QVERIFY(
            put(dir_.filePath(".clang-format"),
                "BasedOnStyle: LLVM\nIndentWidth: 3\nAllowShortFunctionsOnASingleLine: None\n"));
        QVERIFY(put(dir_.filePath(".clang-tidy"), "Checks: '-*,modernize-use-nullptr'\n"));
    }
    void init() {
        QSettings().clear();
        QVERIFY(put(path_, "int main(){return 0;}\n"));
    }
    void formatUsesProjectStylePreservesCursorAndUndo() {
        Buffer file("test.cpp");
        const QString source = "// 日本語\nint f(){return 42;}\n";
        file.load(path_, TextFile{source});
        CodeEditor view(&file);
        view.select(static_cast<int>(source.indexOf("42")), 0);
        ClangTools tools;
        QSignalSpy spy(&tools, &ClangTools::formatted);
        tools.format(&view, dir_.path());
        QTRY_COMPARE_WITH_TIMEOUT(spy.size(), 1, 10000);
        QVERIFY(spy.at(0).at(0).toBool());
        QCOMPARE(file.text(), QString("// 日本語\nint f() {\n   return 42;\n}\n"));
        QCOMPARE(view.textCursor().position(), file.text().indexOf("42"));
        view.undo();
        QCOMPARE(file.text(), source);
        QCOMPARE(readFile(path_).file.text, QString("int main(){return 0;}\n"));
    }
    void selectionOnlyExcludesTheFollowingLine() {
        Buffer file("test.cpp");
        file.load(path_, TextFile{"int   a;\nint   b;\nint   c;\n"});
        CodeEditor view(&file);
        view.select(9, 9);
        ClangTools tools;
        QSignalSpy spy(&tools, &ClangTools::formatted);
        tools.format(&view, dir_.path(), true);
        QTRY_COMPARE_WITH_TIMEOUT(spy.size(), 1, 10000);
        QCOMPARE(file.text(), QString("int   a;\nint b;\nint   c;\n"));
    }
    void staleFormatterCannotOverwriteNewTyping() {
        Buffer file("test.cpp");
        file.load(path_, readFile(path_).file);
        CodeEditor view(&file);
        ClangTools tools;
        QSignalSpy spy(&tools, &ClangTools::formatted);
        tools.format(&view, dir_.path());
        view.insertPlainText("// keep\n");
        QTRY_COMPARE_WITH_TIMEOUT(spy.size(), 1, 10000);
        QVERIFY(!spy.at(0).at(0).toBool());
        QCOMPARE(file.text(), QString("// keep\nint main(){return 0;}\n"));
    }
    void checksUnsavedUtf8WithoutTouchingDiskAndNavigatesToDiagnostic() {
        MainWindow window;
        window.start({path_}, false);
        auto* file = window.buffer();
        QVERIFY(file);
        file->replaceAll("// 編集中\nint *pointer = 0;\n");
        window.runCommand("tidy");
        QTRY_VERIFY_WITH_TIMEOUT(!file->issues().isEmpty(), 20000);
        const auto issue = file->issues().front();
        QVERIFY2(issue.message.contains("modernize-use-nullptr"), qPrintable(issue.message));
        QCOMPARE(issue.line, 2);
        QCOMPARE(issue.path, normalizedPath(path_));
        QCOMPARE(readFile(path_).file.text, QString("int main(){return 0;}\n"));
        window.runCommand("nextProblem");
        QCOMPARE(window.editor()->textCursor().blockNumber(), 1);
        file->replaceAll("int *pointer = nullptr;\n");
        QVERIFY(file->issues().isEmpty());
    }
    void formatOnSaveWritesExactlyTheFormattedBuffer() {
        QSettings().setValue("tools/formatOnSave", true);
        MainWindow window;
        window.start({path_}, false);
        window.editor()->insertPlainText("// 開始\n");
        QVERIFY(window.save(window.buffer()));
        const auto disk = readFile(path_).file;
        QCOMPARE(disk.text, QString("// 開始\nint main() {\n   return 0;\n}\n"));
        QCOMPARE(window.buffer()->text(), disk.text);
        QVERIFY(!window.buffer()->document.isModified());
    }
};
QTEST_MAIN(ClangTest)
#include "clang_test.moc"
