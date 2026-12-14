#include "core/files.hpp"
#include "services/language_server.hpp"
#include "services/refactor.hpp"
#include "ui_fixture.hpp"

#include <QJsonDocument>
#include <QTest>

using namespace cppcode;
namespace {
QJsonObject change(int start, int end, const QString& text) {
    return {{"range", QJsonObject{{"start", QJsonObject{{"line", 0}, {"character", start}}},
                                  {"end", QJsonObject{{"line", 0}, {"character", end}}}}},
            {"newText", text}};
}
} // namespace

class RefactorTest final : public QObject {
    Q_OBJECT
    QTemporaryDir root_;
    QString name_;
    QString uri_;
    QString text_ = "int x = 7; // 🌟 x\n";
    lsp::ResolveDocument resolve_ = [this](const QString& path) -> std::optional<lsp::EditSource> {
        if (const bool known = path == name_; known)
            return lsp::EditSource{text_, 7};
        return std::nullopt;
    };
private slots:
    void initTestCase() {
        test::isolate("Refactor", root_);
        auto contents = TextFile{text_};
        QCOMPARE(writeFile(root_.filePath("青 空.cpp"), contents, true).status, SaveStatus::Saved);
        name_ = normalizedPath(root_.filePath("青 空.cpp"));
        uri_ = lsp::uri(name_);
    }
    void handlesSortedUpdatesAndUtf16Boundaries() {
        const auto update = [this](const QJsonArray& edits) {
            return lsp::workspaceEdits({{"changes", QJsonObject{{uri_, edits}}}}, root_.path(),
                                       resolve_);
        };
        const int second = text_.lastIndexOf("x");
        const auto edits = update({change(second, second + 1, "y"), change(4, 5, "y")});
        QCOMPARE(edits.size(), 1);
        QCOMPARE(edits.value(name_).digest, textDigest(text_));
        QCOMPARE(replaced(text_, edits.value(name_).edits), "int y = 7; // 🌟 y\n");
        const int split = text_.indexOf("🌟") + 1;
        QVERIFY(update({change(split, split, "!")}).isEmpty());
        QVERIFY(update({change(4, 6, "A"), change(5, 6, "B")}).isEmpty());
        QVERIFY(update({change(0, 1, ""), change(100, 101, "")}).isEmpty());
    }
    void refusesStaleVersionsAndMixedResourceOperations() {
        const auto entry = [this](int version) {
            return QJsonObject{{"textDocument", QJsonObject{{"uri", uri_}, {"version", version}}},
                               {"edits", QJsonArray{change(4, 5, "z")}}};
        };
        const auto apply = [this](const QJsonArray& documents) {
            return lsp::workspaceEdits({{"documentChanges", documents}}, root_.path(), resolve_);
        };
        QCOMPARE(apply({entry(7)}).size(), 1);
        QVERIFY(apply({entry(6)}).isEmpty());
        QVERIFY(apply({entry(7), entry(7)}).isEmpty());
        QVERIFY(apply({entry(7), QJsonObject{{"kind", "delete"}, {"uri", uri_}}}).isEmpty());
        const auto outside = lsp::uri(root_.path() + "/../other.cpp");
        const QJsonObject remote{
            {"changes", QJsonObject{{outside, QJsonArray{change(4, 5, "y")}}}}};
        bool read = false;
        const auto edits = lsp::workspaceEdits(remote, root_.path(), [this, &read](const auto&) {
            read = true;
            return lsp::EditSource{text_, 7};
        });
        QVERIFY(edits.isEmpty());
        QVERIFY(!read);
    }
    void requiresPureTextActions() {
        const QJsonObject payload{
            {"changes", QJsonObject{{uri_, QJsonArray{change(4, 5, "result")}}}}};
        QJsonObject action{{"title", "Rename"}, {"edit", payload}};
        QJsonArray items{action};
        action["command"] = QJsonObject{{"command", "unknown"}};
        items.append(action);
        const auto proposals = lsp::codeActions(items, root_.path(), resolve_);
        QCOMPARE(proposals.size(), 1);
        QCOMPARE(proposals.first().title, "Rename");
    }
    void clangdOffersAWorkingFixAtADiagnostic() {
        const auto source = root_.filePath("missing.cpp");
        const QString text = "int main() { int values = 2; return value; }\n";
        auto disk = TextFile{text};
        QCOMPARE(writeFile(source, disk, true).status, SaveStatus::Saved);
        const auto path = normalizedPath(source);
        Buffer file("missing.cpp");
        file.load(path, disk);
        LanguageServer server;
        server.configure(root_.path(), true);
        server.open(&file);
        QTRY_VERIFY_WITH_TIMEOUT(!file.issues().isEmpty(), 15000);
        const auto point = lsp::position(file.document, text.indexOf("value;") + 1);
        const QJsonObject range{{"start", point}, {"end", point}};
        QJsonValue result;
        QString failure;
        bool done = false;
        server.request(&file, "codeAction", -1, {{"range", range}},
                       [&](const QJsonValue& data, const QString& error) {
                           result = data;
                           failure = error;
                           done = true;
                       });
        QTRY_VERIFY_WITH_TIMEOUT(done, 15000);
        QVERIFY2(failure.isEmpty(), qPrintable(failure));
        const auto actions =
            lsp::codeActions(result.toArray(), root_.path(), [&](const QString& name) {
                return lsp::EditSource{text, server.version(name)};
            });
        QVERIFY2(!actions.isEmpty(), QJsonDocument(result.toArray()).toJson().constData());
        const bool fixesTypo = std::any_of(actions.cbegin(), actions.cend(), [&](const auto& item) {
            return replaced(text, item.files.value(path).edits).contains("return values;");
        });
        QVERIFY2(fixesTypo, QJsonDocument(result.toArray()).toJson().constData());
    }
};
QTEST_MAIN(RefactorTest)
#include "refactor_test.moc"
