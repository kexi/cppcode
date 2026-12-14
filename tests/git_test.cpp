#include "app/main_window.hpp"
#include "services/git.hpp"
#include "ui_fixture.hpp"

#include <QDir>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QTest>
#include <QToolButton>
#include <QTreeWidget>

using namespace cppcode;

class GitTest final : public QObject {
    Q_OBJECT
    QTemporaryDir settings_;
    static bool run(const QString& path, const QStringList& args) {
        QProcess child;
        child.setWorkingDirectory(path);
        child.start(findTool("git"), args);
        const bool ok = child.waitForFinished(10000) && child.exitCode() == 0;
        if (!ok)
            qWarning() << child.errorString() << child.readAllStandardError();
        return ok;
    }
    static bool initRepo(const QString& path) {
        return run(path, {"init", "-b", "main"}) &&
               run(path, {"config", "user.name", "CppCode test"}) &&
               run(path, {"config", "user.email", "test@example.invalid"});
    }
    static bool write(const QString& path, const QString& text) {
        TextFile data{text};
        return writeFile(path, data, true).status == SaveStatus::Saved;
    }
private slots:
    void initTestCase() {
        test::isolate("Git", settings_);
        qputenv("GIT_CONFIG_GLOBAL", "/dev/null");
        qputenv("GIT_CONFIG_NOSYSTEM", "1");
        for (const auto* name : {"GIT_DIR", "GIT_INDEX_FILE", "GIT_WORK_TREE", "GIT_COMMON_DIR"})
            qunsetenv(name);
    }
    void porcelainHandlesBothSidesRenamesAndConflicts() {
        const auto report = parseGitStatus(QByteArrayLiteral(
            "# branch.oid c321\0# branch.head dev\0# branch.upstream origin/dev\0# branch.ab +1 "
            "-2\0"
            "2 RM N... 100644 100644 100644 ab cd R100 src/new name\0src/old name\0"
            "u UU N... 100644 100644 100644 100644 a b c merge.cpp\0"
            "? :literal\nfile\0"));
        QVERIFY(report.valid);
        QCOMPARE(report.branch, "dev");
        QCOMPARE(report.divergence, "+1 -2");
        QCOMPARE(report.changes.size(), 4);
        QCOMPARE(report.changes.at(0).original, "src/old name");
        QCOMPARE(report.changes.at(0).path, "src/new name");
        QVERIFY(report.changes.at(0).staged);
        QVERIFY(!report.changes.at(1).staged);
        QVERIFY(report.changes.at(2).conflicted);
        QCOMPARE(report.changes.at(3).path, ":literal\nfile");
        QVERIFY(!parseGitStatus(
                     QByteArrayLiteral("# branch.oid abc\0# branch.head main\0? ../outside\0"))
                     .valid);
        QVERIFY(
            !parseGitStatus(QByteArrayLiteral("# branch.oid abc\0# branch.head main\0? incomplete"))
                 .valid);
    }
    void stageLiteralPathsWithoutTouchingOtherFiles() {
        QTemporaryDir dir;
        QVERIFY(initRepo(dir.path()));
        QVERIFY(QDir(dir.path()).mkdir("src"));
        const QString literal = ":*.cpp";
        QVERIFY(write(dir.path() + "/" + literal, "first\n"));
        QVERIFY(write(dir.filePath("src/青 空.cpp"), "other\n"));
        GitRepository repo;
        QSignalSpy errors(&repo, &GitRepository::failure);
        QSignalSpy diffs(&repo, &GitRepository::diffReady);
        QSignalSpy commits(&repo, &GitRepository::committed);
        repo.setFolder(dir.filePath("src"));
        repo.refresh();
        QTRY_VERIFY(!repo.busy());
        QVERIFY2(errors.isEmpty(), qPrintable(errors.value(0).value(0).toString()));
        QVERIFY(repo.status().initial);
        QCOMPARE(repo.status().changes.size(), 2);
        const auto file = repo.status().changes.first();
        QCOMPARE(file.path, literal);
        repo.preview(file);
        QTRY_VERIFY(!repo.busy());
        QVERIFY2(errors.isEmpty(), qPrintable(errors.value(0).value(0).toString()));
        QCOMPARE(diffs.size(), 1);
        QVERIFY(diffs.takeFirst().at(1).toString().contains("+first"));
        repo.stage(file);
        QTRY_VERIFY(!repo.busy());
        QVERIFY(repo.status().changes.first().staged);
        QVERIFY(!repo.status().changes.last().staged);
        repo.unstage(repo.status().changes.first());
        QTRY_VERIFY(!repo.busy());
        QCOMPARE(repo.status().changes.first(), file);
        repo.stage(file);
        QTRY_VERIFY(!repo.busy());
        repo.commit("feat: save only one file");
        QTRY_VERIFY(!repo.busy());
        QCOMPARE(commits.size(), 1);
        QCOMPARE(repo.status().changes.size(), 1);
        QVERIFY(!repo.status().initial);
        QVERIFY(write(dir.path() + "/" + literal, "second\n"));
        repo.refresh();
        QTRY_VERIFY(!repo.busy());
        repo.stage(repo.status().changes.first());
        QTRY_VERIFY(!repo.busy());
        QVERIFY(write(dir.path() + "/" + literal, "third\n"));
        repo.refresh();
        QTRY_VERIFY(!repo.busy());
        QCOMPARE(repo.status().changes.size(), 3);
        repo.preview(repo.status().changes[0]);
        QTRY_VERIFY(!repo.busy());
        QCOMPARE(diffs.size(), 1);
        QVERIFY(diffs.takeFirst().at(1).toString().contains("+second"));
        repo.preview(repo.status().changes[1]);
        QTRY_VERIFY(!repo.busy());
        QCOMPARE(diffs.size(), 1);
        QVERIFY(diffs.takeFirst().at(1).toString().contains("+third"));
        repo.unstage(repo.status().changes[0]);
        QTRY_VERIFY(!repo.busy());
        QCOMPARE(repo.status().changes.size(), 2);
        QVERIFY(!repo.status().changes.first().staged);
        QCOMPARE(readFile(dir.path() + "/" + literal).file.text, "third\n");
        QVERIFY(errors.isEmpty());
        repo.refresh();
        repo.setFolder(settings_.path());
        QTRY_VERIFY(!repo.findChild<Job*>());
        QVERIFY(!repo.status().valid);
    }
    void gitPanelShowsPreviewAndCommitsOnlyStagedChanges() {
        QTemporaryDir dir;
        QVERIFY(initRepo(dir.path()));
        QVERIFY(write(dir.filePath("main.cpp"), "int main() {}\n"));
        MainWindow window;
        window.start({dir.path()}, false);
        window.show();
        window.runCommand("git");
        auto* changes = window.findChild<QTreeWidget*>("gitChanges");
        auto* staged = window.findChild<QTreeWidget*>("gitStaged");
        auto* diff = window.findChild<QPlainTextEdit*>("gitDiff");
        auto* stage = window.findChild<QToolButton*>("gitStage");
        auto* commit = window.findChild<QPushButton*>("gitCommit");
        auto* message = window.findChild<QLineEdit*>("gitMessage");
        QVERIFY(changes && staged && diff && stage && commit && message);
        QTRY_COMPARE(changes->topLevelItemCount(), 1);
        QVERIFY(!commit->isEnabled());
        QTest::mouseClick(changes->viewport(), Qt::LeftButton, Qt::NoModifier,
                          changes->visualItemRect(changes->topLevelItem(0)).center());
        QTRY_VERIFY(diff->toPlainText().contains("+int main()"));
        QVERIFY(stage->isEnabled());
        stage->click();
        QTRY_COMPARE(staged->topLevelItemCount(), 1);
        QCOMPARE(changes->topLevelItemCount(), 0);
        message->setText("feat: add main");
        QVERIFY(commit->isEnabled());
        commit->click();
        QTRY_COMPARE(staged->topLevelItemCount(), 0);
        QVERIFY(message->text().isEmpty());
        QVERIFY(run(dir.path(), {"rev-parse", "--verify", "HEAD"}));
    }
};
QTEST_MAIN(GitTest)
#include "git_test.moc"
