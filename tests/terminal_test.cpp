#include "app/main_window.hpp"
#include "editor/terminal.hpp"
#include "ui_fixture.hpp"

#include <QComboBox>
#include <QInputMethodEvent>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTest>

using namespace cppcode;
class TerminalTest final : public QObject {
    Q_OBJECT
    QTemporaryDir folder_;
    QString shell_;
private slots:
    void initTestCase() {
        test::isolate("Terminal", folder_);
        shell_ = QStandardPaths::findExecutable("bash");
        QVERIFY(!shell_.isEmpty());
        qputenv("SHELL", shell_.toUtf8());
        qputenv("HOME", folder_.path().toUtf8());
        qunsetenv("BASH_ENV");
        qunsetenv("ENV");
    }
    void ansiUnicodeAndScrollback() {
        Terminal view;
        view.resize(610, 220);
        view.show();
        view.consume("\033[32m緑色\033[0m  sample\r\n");
        view.consume("01234\rAB\033[K");
        QVERIFY(view.text().startsWith("緑色  sample\nAB\n"));
        view.consume("\033[?1049h\033[2J\033[Halternate");
        QVERIFY(view.text().startsWith("alternate"));
        view.consume("\033[?1049l");
        QVERIFY(view.text().startsWith("緑色"));
        for (int i = 0; i < 100; ++i)
            view.consume("\r\nline" + QByteArray::number(i));
        QVERIFY(view.verticalScrollBar()->maximum() > 0);
        QVERIFY(view.text().contains("line0\n"));
        QVERIFY(view.text().contains("line99"));
        view.resize(740, 420);
        QVERIFY(view.text().contains("line99"));
        view.clear();
        QVERIFY(view.text().trimmed().isEmpty());
        QCOMPARE(view.verticalScrollBar()->maximum(), 0);
    }
    void readsWritesAndResizesAnActualPty() {
        Terminal view;
        view.resize(650, 300);
        view.show();
        QSignalSpy errors(&view, &Terminal::failed);
        QSignalSpy exited(&view, &Terminal::exited);
        view.start(shell_,
                   {"--noprofile", "--norc", "-c",
                    "test -t 0 && test -t 1 && test -t 2 || exit 4; printf 'ready\\n'; read -r s; "
                    "printf 'reply=%s\\n' \"$s\"; stty size; exit 7"},
                   folder_.path());
        const bool sandbox = qEnvironmentVariableIsSet("CPPCODE_PACKAGE_TEST") && !errors.isEmpty();
        if (sandbox)
            QSKIP("Nix sandbox denied openpty. Run the native test outside the store build.");
        QTRY_VERIFY_WITH_TIMEOUT(
            view.text().contains("ready") || !errors.isEmpty() || !exited.isEmpty(), 5000);
        QVERIFY2(errors.isEmpty(), qPrintable(errors.value(0).value(0).toString()));
        QVERIFY2(view.text().contains("ready"), qPrintable(view.text()));
        view.resize(800, 336);
        const auto grid = view.gridSize();
        QInputMethodEvent input;
        input.setCommitString("こんにちは");
        QApplication::sendEvent(&view, &input);
        QTest::keyClick(&view, Qt::Key_Return);
        QTRY_COMPARE(exited.count(), 1);
        QCOMPARE(exited.first().first().toInt(), 7);
        QVERIFY2(view.text().contains("reply=こんにちは"), qPrintable(view.text()));
        QVERIFY2(view.text().contains(QString("%1 %2").arg(grid.height()).arg(grid.width())),
                 qPrintable(view.text()));
        QVERIFY(!view.running());
    }
    void physicalControlCInterruptsForegroundJob() {
        const bool sandbox = qEnvironmentVariableIsSet("CPPCODE_PACKAGE_TEST");
        if (sandbox)
            QSKIP("Native CI exercises terminal signals.");
        Terminal view;
        view.resize(480, 250);
        view.show();
        QSignalSpy exited(&view, &Terminal::exited);
        view.start(shell_,
                   {"--noprofile", "--norc", "-c",
                    "trap 'exit 18' INT; printf 'waiting\\n'; read -r value"},
                   folder_.path());
        QTRY_VERIFY(view.text().contains("waiting"));
#ifdef Q_OS_MACOS
        QTest::keyClick(&view, Qt::Key_C, Qt::MetaModifier);
#else
        QTest::keyClick(&view, Qt::Key_C, Qt::ControlModifier);
#endif
        QTRY_COMPARE(exited.size(), 1);
        QCOMPARE(exited.first().first().toInt(), 18);
    }
    void failedStartIsReportedOnce() {
        Terminal view;
        QSignalSpy errors(&view, &Terminal::failed);
        QSignalSpy exited(&view, &Terminal::exited);
        view.start(folder_.filePath("missing"), {}, folder_.path());
        QTRY_COMPARE(exited.count(), 1);
        QCOMPARE(errors.size(), 1);
        QVERIFY(!view.running());
    }
    void panelKeepsSeparateShells() {
        const bool sandbox = qEnvironmentVariableIsSet("CPPCODE_PACKAGE_TEST");
        if (sandbox)
            QSKIP("Interactive shells run in the native test.");
        MainWindow window;
        window.start({folder_.path()}, false);
        window.show();
        window.runCommand("terminal");
        auto* first = window.findChild<Terminal*>();
        QVERIFY(first && first->isVisible());
        QTRY_VERIFY(first->running());
        window.runCommand("terminalNew");
        auto* list = window.findChild<QComboBox*>("terminalList");
        QVERIFY(list);
        QCOMPARE(list->count(), 2);
        QVERIFY(!first->isVisible());
        window.runCommand("terminalClose");
        QCOMPARE(list->count(), 1);
        QVERIFY(first->isVisible());
        QVERIFY(first->running());
        window.runCommand("terminalClose");
        QCOMPARE(list->count(), 0);
    }
};
QTEST_MAIN(TerminalTest)
#include "terminal_test.moc"
