#include "app/theme.hpp"
#include "editor/code_editor.hpp"

#include <QScrollBar>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace cppcode;

class EditorTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        setTheme("Midnight");
    }

    void closingAnAnnotatedDocumentDoesNotEmitAnEdit() {
        auto file = std::make_unique<Buffer>("main.cpp");
        file->load("", TextFile{"int *p = 0;\n"});
        file->highlighter.rehighlight();
        file->setIssues("tidy", {{"", 1, 10, 1, Severity::Warning, "nullptr", "tidy"}});
        QSignalSpy edits(&file->document, &QTextDocument::contentsChange);
        QSignalSpy issues(file.get(), &Buffer::issuesChanged);
        file.reset();
        QCOMPARE(edits.size(), 0);
        QCOMPARE(issues.size(), 0);
    }

    void splitSharesDocumentAndUndoStack() {
        Buffer file("scratch.cpp");
        CodeEditor a(&file);
        CodeEditor b(&file);
        a.insertPlainText("二\u00a0つのビュー");
        QCOMPARE(file.text(), QString("二\u00a0つのビュー"));
        QCOMPARE(a.document(), b.document());
        b.undo();
        QVERIFY(file.text().isEmpty());
        a.redo();
        QCOMPARE(b.buffer()->text(), QString("二\u00a0つのビュー"));
    }

    void keepsAutoPairsAndNewlineIndentationUndoable() {
        Buffer file("main.cpp");
        CodeEditor editor(&file);
        QTest::keyClicks(&editor, "if (x) {");
        QCOMPARE(file.text(), QString("if (x) {}"));
        QTest::keyClick(&editor, Qt::Key_Return);
        QCOMPARE(file.text(), QString("if (x) {\n    \n}"));
        QCOMPARE(editor.textCursor().positionInBlock(), 4);
        editor.undo();
        QCOMPARE(file.text(), QString("if (x) {}"));
        editor.jump(1, 9);
        QTest::keyClick(&editor, Qt::Key_Backspace);
        QCOMPARE(file.text(), QString("if (x) "));
    }

    void appliesAndUndoesAllOccurrencesTogether() {
        Buffer file("main.cpp");
        file.load("", TextFile{"one + one + one"});
        CodeEditor editor(&file);
        editor.jump(1, 2);
        editor.addOccurrence(true);
        QCOMPARE(editor.caretCount(), 3);
        QTest::keyClicks(&editor, "two");
        QCOMPARE(file.text(), QString("two + two + two"));
        editor.resetCarets();
        file.replaceAll("z z z");
        editor.jump(1, 1);
        editor.addOccurrence(true);
        QTest::keyClicks(&editor, "x");
        QCOMPARE(file.text(), QString("x x x"));
        editor.undo();
        QCOMPARE(file.text(), QString("z z z"));
    }

    void foldsOnlyCodeAndExpandsForNavigation() {
        Buffer file("fold.cpp");
        CodeEditor editor(&file);
        file.load("", TextFile{"void f() {\n  // }\n  auto s = \"}\";\n  /* { */\n}\n"});
        QCOMPARE(Highlighter::foldEnd(file.document.firstBlock()), 4);
        editor.toggleFold(0);
        QVERIFY(!file.document.findBlockByNumber(3).isVisible());
        editor.jump(3, 3);
        QVERIFY(file.document.findBlockByNumber(3).isVisible());
        QCOMPARE(editor.textCursor().blockNumber(), 2);
    }

    void lineCommandsRespectSelectionBoundaryAndFinalNewline() {
        Buffer file("a.py");
        CodeEditor editor(&file);
        file.load("", TextFile{"aa\nbb\ncc"});
        editor.select(0, 6);
        editor.toggleComment();
        QCOMPARE(file.text(), QString("# aa\n# bb\ncc"));
        editor.toggleComment();
        QCOMPARE(file.text(), QString("aa\nbb\ncc"));
        editor.jump(2, 2);
        editor.duplicateLines();
        QCOMPARE(file.text(), QString("aa\nbb\nbb\ncc"));
        editor.moveLines(1);
        QCOMPARE(file.text(), QString("aa\nbb\ncc\nbb"));
        editor.deleteLines();
        QCOMPARE(file.text(), QString("aa\nbb\ncc"));
        editor.jump(1);
        editor.moveLines(-1);
        QCOMPARE(file.text(), QString("aa\nbb\ncc"));
    }

    void snippetsPreserveIndentationAndSelectFirstStop() {
        Buffer file("main.cpp");
        CodeEditor editor(&file);
        editor.insertPlainText("    ");
        editor.insertSnippet("if (" + QString("$") + "{1:condition}) {\n    $0\n}");
        QCOMPARE(file.text(), QString("    if (condition) {\n        \n    }"));
        QCOMPARE(editor.textCursor().selectedText(), QString("condition"));
    }

    void displaysSyntaxAndReusesUnaffectedRowImages() {
        Buffer file("a.cpp");
        EditorOptions options;
        options.gpu = false;
        CodeEditor editor(&file, options);
        editor.resize(900, 500);
        file.load("", TextFile{"int number = 12;\n// comment\nconst char* s = \"日本語\";"});
        editor.show();
        QCoreApplication::processEvents();
        const auto a = editor.compose();
        const auto b = editor.compose();
        QList<qint64> first;
        QList<qint64> second;
        for (const auto& layer : a.layers)
            if (!layer.image.isNull())
                first << layer.image.cacheKey();
        for (const auto& layer : b.layers)
            if (!layer.image.isNull())
                second << layer.image.cacheKey();
        QCOMPARE(first.size(), 3);
        QCOMPARE(first, second);
        const auto image = a.rasterize();
        QSet<QRgb> pixels;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                pixels.insert(image.pixel(x, y));
        QVERIFY(pixels.size() > 20);
        file.toggleBreakpoint(2);
        QCOMPARE(file.breakpoints(), QList<int>{2});
        editor.jump(1);
        editor.insertPlainText("\n");
        QCOMPARE(file.breakpoints(), QList<int>{3});
    }

    void nativeMetalViewport() {
        const bool required = qEnvironmentVariableIsSet("CPPCODE_REQUIRE_METAL");
        if (!required)
            QSKIP("Run just test-metal on an interactive Mac.");
        Buffer file("native.cpp");
        CodeEditor editor(&file);
        editor.setAttribute(Qt::WA_ShowWithoutActivating);
        editor.resize(760, 350);
        file.load("", TextFile{QString("int value = 42; // テスト\n").repeated(200)});
        editor.show();
        QVERIFY(QTest::qWaitForWindowExposed(&editor));
        QTRY_COMPARE(editor.renderer(), QString("Metal 4"));
        for (const auto line : {12, 40, 100, 20, 180}) {
            editor.jump(line);
            editor.resize(650 + line, 360);
            editor.viewport()->repaint();
            QCoreApplication::processEvents();
            QCOMPARE(editor.renderer(), QString("Metal 4"));
        }
        EditorOptions options;
        options.gpu = false;
        editor.configure(options);
        QCOMPARE(editor.renderer(), QString("CPU"));
        options.gpu = true;
        editor.configure(options);
        editor.viewport()->repaint();
        QCOMPARE(editor.renderer(), QString("Metal 4"));
        qInfo() << "Metal 4:" << editor.rendererDetail();
    }

    void savesAtomicEditsAndGuardsStaleBuffers() {
        QTemporaryDir dir;
        Buffer file("a.cpp");
        CodeEditor editor(&file);
        editor.insertPlainText("int a;\n");
        file.changeMetadata(Encoding::Utf16BE, Eol::CRLF);
        const auto path = dir.filePath("a.cpp");
        QCOMPARE(file.save(path).status, SaveStatus::Saved);
        QVERIFY(!file.document.isModified());
        const auto disk = readFile(path).file;
        QCOMPARE(disk.eol, Eol::CRLF);
        QCOMPARE(disk.encoding, Encoding::Utf16BE);
        editor.replaceText("int b;\n");
        editor.undo();
        QCOMPARE(file.text(), disk.text);
        TextFile newer{"newer"};
        QCOMPARE(writeFile(path, newer, true).status, SaveStatus::Saved);
        QCOMPARE(file.save(path).status, SaveStatus::Conflict);
    }
};
QTEST_MAIN(EditorTest)
#include "editor_test.moc"
