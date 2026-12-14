#include "app/main_window.hpp"
#include "editor/snippet.hpp"
#include "services/completion.hpp"
#include "ui_fixture.hpp"

#include <QTest>
#include <QTreeWidget>

using namespace cppcode;

class CompletionTest : public QObject {
    Q_OBJECT
    QTemporaryDir settings_;
    QTemporaryDir root_;
private slots:
    void initTestCase() {
        test::isolate("Completion", settings_);
    }

    void snippetsTrackChangingFieldsInNumericOrder() {
        Buffer file("test.cpp");
        CodeEditor view(&file);
        view.insertSnippet("pair($"
                           "{2:b}, $"
                           "{1:a})$0");
        QCOMPARE(view.textCursor().selectedText(), "a");
        QTest::keyClicks(&view, "alpha");
        QTest::keyClick(&view, Qt::Key_Tab);
        QCOMPARE(view.textCursor().selectedText(), "b");
        QTest::keyClicks(&view, "beta");
        QTest::keyClick(&view, Qt::Key_Backtab);
        QCOMPARE(view.textCursor().selectedText(), "alpha");
        QTest::keyClick(&view, Qt::Key_Tab);
        QCOMPARE(view.textCursor().selectedText(), "beta");
        QTest::keyClick(&view, Qt::Key_Tab);
        QCOMPARE(file.text(), "pair(beta, alpha)");
        QCOMPARE(view.textCursor().position(), file.text().size());
        QTest::keyClick(&view, Qt::Key_Tab);
        QVERIFY(file.text().endsWith(" "));
    }

    void selectionIsLiteralAndExpansionIsBounded() {
        const auto parsed = expandSnippet("\\$1 $TM_SELECTED_TEXT $"
                                          "{1:a\\}b} $0",
                                          "", "$2");
        const bool valid = parsed.has_value();
        if (!valid)
            QFAIL("Snippet expansion failed");
        QCOMPARE(parsed->text, "$1 $2 a}b ");
        QCOMPARE(parsed->stops.size(), 2);
        QCOMPARE(parsed->stops.front().length, 3);
        QVERIFY(!expandSnippet("$TM_SELECTED_TEXT$TM_SELECTED_TEXT", "", QString(2200000, 'a')));
        QVERIFY(!expandSnippet(QString(5000, '\n'), QString(5000, ' '), {}));
    }

    void headerAndSnippetAreAppliedInOneUndoStep() {
        Buffer file("example.cpp");
        const QString text = "/*🌟*/\nvec";
        file.load("", TextFile{text});
        CodeEditor view(&file);
        view.select(text.size(), 0);
        const auto edit = [&](int from, int to, const QString& content) {
            const QJsonObject range{{"start", lsp::position(file.document, from)},
                                    {"end", lsp::position(file.document, to)}};
            return QJsonObject{{"range", range}, {"newText", content}};
        };
        const auto include = edit(0, 0, "#include <vector>\n");
        QJsonObject entry{{"label", "vector"},
                          {"insertTextFormat", 2},
                          {"textEdit", edit(text.size() - 3, text.size(),
                                            "std::vector<$"
                                            "{1:T}>$0")},
                          {"additionalTextEdits", QJsonArray{include}}};
        auto broken = entry;
        broken.insert("additionalTextEdits", QJsonArray{edit(3, 4, "")});
        const auto entries =
            lsp::completions(file.document, QJsonArray{broken, entry}, text.size(), "vec");
        QCOMPARE(entries.size(), 1);
        const auto& candidate = entries.constFirst();
        QVERIFY(
            view.insertCompletion(candidate.insertion, candidate.additional, candidate.snippet));
        QCOMPARE(file.text(), "#include <vector>\n/*🌟*/\nstd::vector<T>");
        QCOMPARE(view.textCursor().selectedText(), "T");
        view.undo();
        QCOMPARE(file.text(), text);
        QVERIFY(!view.insertCompletion({1, 3, "a"}, {{1, 0, "b"}}, false));
        QCOMPARE(file.text(), text);
    }

    void localWordsAndDismissalWorkWithoutClangd() {
        MainWindow window;
        window.start({}, false);
        auto* view = window.newFile();
        window.show();
        view->insertPlainText("alpine altitude al");
        window.runCommand("completion");
        auto* popup = view->findChild<QTreeWidget*>("suggestions");
        QVERIFY(popup && popup->isVisible());
        QCOMPARE(popup->topLevelItemCount(), 2);
        QTest::keyClick(view, Qt::Key_Down);
        QTest::keyClick(view, Qt::Key_Tab);
        QCOMPARE(view->toPlainText(), "alpine altitude altitude");
        view->undo();
        QCOMPARE(view->toPlainText(), "alpine altitude al");
        view->select(view->toPlainText().size(), 0);
        window.runCommand("completion");
        QTest::keyClick(view, Qt::Key_Escape);
        QTest::keyClick(view, Qt::Key_Return);
        QCOMPARE(view->toPlainText(), "alpine altitude al\n");
    }

    void offersMembersFromClangd() {
        const auto path = root_.filePath("main.cpp");
        const auto header = root_.filePath("point.hpp");
        const QString input = "#include \"point.hpp\"\nint main(){ Point p; return p.xc; }\n";
        TextFile headerFile{"struct Point { int xcoord; };\n"};
        TextFile sourceFile{input};
        QCOMPARE(writeFile(header, headerFile, true).status, SaveStatus::Saved);
        QCOMPARE(writeFile(path, sourceFile, true).status, SaveStatus::Saved);
        qApp->setProperty("noLanguageServer", false);
        MainWindow window;
        window.start({root_.path(), path}, false);
        window.show();
        auto* view = window.editor();
        QVERIFY(view);
        view->select(input.indexOf("p.xc") + 4, 0);
        window.runCommand("completion");
        QTRY_VERIFY_WITH_TIMEOUT(view->findChild<QTreeWidget*>("suggestions"), 15000);
        auto* popup = view->findChild<QTreeWidget*>("suggestions");
        QVERIFY(popup->isVisible());
        QVERIFY(popup->currentItem()->text(0).contains("xcoord"));
        QTest::keyClick(view, Qt::Key_Return);
        QVERIFY(view->toPlainText().contains("p.xcoord;"));
        view->undo();
        QCOMPARE(view->toPlainText(), input);
        qApp->setProperty("noLanguageServer", true);
    }
};
QTEST_MAIN(CompletionTest)
#include "completion_test.moc"
