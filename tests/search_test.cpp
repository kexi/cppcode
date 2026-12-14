#include "app/main_window.hpp"
#include "ui_fixture.hpp"

#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QTest>
#include <QToolButton>
#include <QTreeWidget>

using namespace cppcode;

class SearchTest : public QObject {
    Q_OBJECT
    QTemporaryDir settings_;

    static bool create(const QString& path, const QString& text) {
        TextFile file{text};
        return writeFile(path, file, true).status == SaveStatus::Saved;
    }

private slots:
    void initTestCase() {
        QVERIFY(settings_.isValid());
        test::isolate("Search", settings_);
    }
    void localFindWrapsAndReplacesGroupsInOneUndo() {
        MainWindow window;
        window.show();
        auto* view = window.newFile();
        view->insertPlainText("🌙 foo1 Foo2 foo3 🥕");
        view->moveCursor(QTextCursor::Start);
        window.runCommand("replace");
        auto* query = window.findChild<QLineEdit*>("findQuery");
        auto* replacement = window.findChild<QLineEdit*>("findReplacement");
        auto* count = window.findChild<QLabel*>("findCount");
        QVERIFY(query && replacement && count);
        QVERIFY(replacement->isVisible());
        window.findChild<QToolButton*>("findRegex")->click();
        query->setText("(");
        QCOMPARE(count->text(), QString("式エラー"));
        query->setText("foo([0-9])");
        QCOMPARE(view->textCursor().selectedText(), QString("foo1"));
        window.runCommand("findPrevious");
        QCOMPARE(view->textCursor().selectedText(), QString("foo3"));
        window.runCommand("findNext");
        QCOMPARE(view->textCursor().selectionStart(), 3);
        window.findChild<QToolButton*>("findCase")->click();
        QCOMPARE(count->text(), QString("1 / 2"));
        replacement->setText("bar$1");
        window.findChild<QToolButton*>("findOne")->click();
        QCOMPARE(view->buffer()->text(), QString("🌙 bar1 Foo2 foo3 🥕"));
        QCOMPARE(view->textCursor().selectedText(), QString("foo3"));
        view->undo();
        window.findChild<QToolButton*>("findAll")->click();
        QCOMPARE(view->buffer()->text(), QString("🌙 bar1 Foo2 bar3 🥕"));
        view->undo();
        QCOMPARE(view->buffer()->text(), QString("🌙 foo1 Foo2 foo3 🥕"));
        QTest::keyClick(query, Qt::Key_Escape);
        QTRY_VERIFY(!query->isVisible());
    }

    void workspaceReplacePreviewsOpenAndClosedFilesWithoutSaving() {
        QTemporaryDir folder;
        const auto a = folder.filePath("a.cpp");
        const auto b = folder.filePath("two b.cpp");
        QVERIFY(create(a, "one"));
        QVERIFY(create(b, "🌟 cat2"));
        QVERIFY(create(folder.filePath("ignore.cpp.old"), "cat9"));
        MainWindow window;
        window.show();
        window.start({folder.path(), a}, false);
        auto* view = window.editor();
        QVERIFY(view);
        view->moveCursor(QTextCursor::End);
        view->insertPlainText("\ncat1");
        QTRY_COMPARE(window.indexedFiles().size(), 3);
        window.runCommand("replaceFiles");
        auto* tree = window.findChild<QTreeWidget*>("searchResults");
        auto* query = window.findChild<QLineEdit*>("workspaceQuery");
        auto* replacement = window.findChild<QLineEdit*>("workspaceReplacement");
        QVERIFY(tree && query && replacement);
        window.findChild<QToolButton*>("workspaceRegex")->click();
        window.findChild<QLineEdit*>("searchFilter")->setText("*.cpp");
        query->setText("cat([0-9])");
        replacement->setText("犬$1");
        QTRY_COMPARE(tree->topLevelItemCount(), 2);
        auto* second = tree->topLevelItem(1)->child(0);
        QVERIFY(second);
        emit tree->itemActivated(second, 0);
        QCOMPARE(window.editor()->textCursor().selectedText(), QString("cat2"));
        window.runCommand("close");
        QTRY_COMPARE(tree->topLevelItemCount(), 2);
        bool shown = false;
        QTimer::singleShot(0, &window, [&] {
            auto* preview = window.findChild<QDialog*>("editPreview");
            if (!preview)
                return;
            shown = preview->findChild<QTreeWidget*>()->topLevelItemCount() == 2;
            preview->accept();
        });
        window.findChild<QToolButton*>("workspaceAll")->click();
        QVERIFY(shown);
        QVERIFY(window.findBuffer(b));
        QCOMPARE(window.findBuffer(a)->text(), QString("one\n犬1"));
        QCOMPARE(window.findBuffer(b)->text(), QString("🌟 犬2"));
        QCOMPARE(readFile(a).file.text, QString("one"));
        QCOMPARE(readFile(b).file.text, QString("🌟 cat2"));
        window.findBuffer(a)->document.undo();
        QCOMPARE(window.findBuffer(a)->text(), QString("one\ncat1"));
    }

    void previewRejectsConcurrentUpdatesBeforeAnyEdits() {
        QTemporaryDir folder;
        QVERIFY(create(folder.filePath("a.txt"), "a"));
        QVERIFY(create(folder.filePath("b.txt"), "b"));
        const auto a = normalizedPath(folder.filePath("a.txt"));
        const auto b = normalizedPath(folder.filePath("b.txt"));
        MainWindow window;
        window.start({folder.path(), a, b}, false);
        const QMap<QString, FileEdit> edits{{a, {textDigest("a"), {{0, 1, "A"}}}},
                                            {b, {textDigest("b"), {{0, 1, "B"}}}}};
        QTimer::singleShot(0, &window, [&] {
            window.findBuffer(b)->replaceAll("new");
            window.findChild<QDialog*>("editPreview")->accept();
        });
        QVERIFY(!window.applyWorkspaceEdit("Rename", edits));
        QCOMPARE(window.findBuffer(a)->text(), QString("a"));
        QCOMPARE(window.findBuffer(b)->text(), QString("new"));
    }
    void rejectsUnsafeEditsAndCapsExpansion() {
        QVERIFY(!validEdits("a🌙b", {{2, 0, "a"}}));
        QVERIFY(!validEdits("a", {{0, 1, "a"}, {0, 0, "b"}}));
        QVERIFY(!validEdits("a", {{1, std::numeric_limits<int>::max(), "b"}}));
        QVERIFY(matches(QString(1200, 'x'), {"x"}, QString(30000, 'a')).isEmpty());
        QCOMPARE(replaced("A", matches("A", {"^", false, false, true}, "X")), QString("XA"));
    }
};
QTEST_MAIN(SearchTest)
#include "search_test.moc"
