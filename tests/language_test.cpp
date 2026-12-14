#include "app/main_window.hpp"
#include "ui_fixture.hpp"

#include <QSignalSpy>
#include <QTest>

using namespace cppcode;

class LanguageTest : public QObject {
    Q_OBJECT
    QTemporaryDir settings_;
    QTemporaryDir root_;
    QString path_;
    const QString text_ =
        "int twice(int n) { return n * 2; }\nint main() { /*🌟*/ return twice(2); }\n";

private slots:
    void initTestCase() {
        test::isolate("Language", settings_);
        QVERIFY(!findTool("clangd").isEmpty());
        TextFile disk{text_};
        const auto path = root_.filePath("日本語 #1.cpp");
        QCOMPARE(writeFile(path, disk, true).status, SaveStatus::Saved);
        path_ = normalizedPath(path);
    }

    void positionsAndFileUrisRoundTrip() {
        QCOMPARE(lsp::path(lsp::uri(path_)), path_);
        QVERIFY(lsp::path("https://example.org/test").isEmpty());
        QVERIFY(lsp::path("file://other/main.cpp").isEmpty());
        Buffer file("test.cpp");
        file.load(path_, TextFile{text_});
        const auto offset = static_cast<int>(text_.lastIndexOf("twice"));
        const auto point = lsp::position(file.document, offset);
        QCOMPARE(point.value("line").toInt(), 1);
        QCOMPARE(lsp::offset(file.document, point), offset);
        const auto broken = lsp::position(file.document, static_cast<int>(text_.indexOf("🌟") + 1));
        QCOMPARE(lsp::offset(file.document, broken), -1);
        QCOMPARE(lsp::offset(file.document, {{"line", 9}, {"character", 0}}), -1);
        QCOMPARE(lsp::offset(file.document, {{"line", 0}, {"character", 100}}), -1);
    }

    void followsChangesAndDropsObsoleteRequests() {
        LanguageServer server;
        server.configure(root_.path(), true);
        QSignalSpy errors(&server, &LanguageServer::failure);
        Buffer file("test.cpp");
        file.load(path_, TextFile{text_});
        server.open(&file);
        QJsonValue definitions;
        QString error;
        bool done = false;
        const int at = static_cast<int>(text_.lastIndexOf("twice")) + 2;
        server.request(&file, "definition", at, {},
                       [&](const QJsonValue& data, const QString& failure) {
                           definitions = data;
                           error = failure;
                           done = true;
                       });
        QTRY_VERIFY_WITH_TIMEOUT(done || !errors.isEmpty(), 20000);
        QVERIFY2(errors.isEmpty(), qPrintable(errors.value(0).value(0).toString()));
        QVERIFY2(error.isEmpty(), qPrintable(error));
        const auto target = definitions.toArray().at(0).toObject();
        QCOMPARE(lsp::path(target.value("uri")), path_);
        QCOMPARE(target.value("range").toObject().value("start").toObject().value("line").toInt(-1),
                 0);
        const auto initial = server.version(path_);
        QVERIFY(initial > 0);
        bool stale = false;
        server.request(&file, "references", at,
                       {{"context", QJsonObject{{"includeDeclaration", true}}}},
                       [&](const QJsonValue&, const QString&) { stale = true; });
        file.replaceAll("int main() { return no_such_name; }\n");
        QCOMPARE(server.version(path_), -1);
        QTRY_VERIFY_WITH_TIMEOUT(!file.issues().isEmpty(), 10000);
        QVERIFY(!stale);
        QVERIFY(server.version(path_) > initial);
        const auto issue = file.issues().front();
        QCOMPARE(issue.source, QString("clangd"));
        QCOMPARE(issue.line, 1);
        QCOMPARE(issue.severity, Severity::Error);
        QVERIFY(issue.message.contains("no_such_name"));
        file.replaceAll(text_);
        server.save(&file);
        QSignalSpy published(&file, &Buffer::issuesChanged);
        QTRY_VERIFY_WITH_TIMEOUT(!published.isEmpty(), 10000);
        QVERIFY(file.issues().isEmpty());
        server.close(path_);
        QCOMPARE(server.version(path_), -1);
        server.stop();
        QVERIFY(!server.ready());
    }

    void navigatesFromTheEditorBeforeInitializationCompletes() {
        qApp->setProperty("noLanguageServer", false);
        MainWindow window;
        window.start({root_.path(), path_}, false);
        auto* view = window.editor();
        QVERIFY(view);
        view->select(static_cast<int>(text_.lastIndexOf("twice")) + 2, 0);
        window.runCommand("definition");
        QTRY_COMPARE_WITH_TIMEOUT(window.editor()->textCursor().blockNumber(), 0, 15000);
        QCOMPARE(window.editor()->textCursor().positionInBlock(), 4);
        window.runCommand("documentSymbol");
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QDialog*>("picker"), 10000);
        qApp->setProperty("noLanguageServer", true);
    }
};
QTEST_MAIN(LanguageTest)
#include "language_test.moc"
