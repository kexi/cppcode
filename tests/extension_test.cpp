#include "editor/code_editor.hpp"
#include "schema_check.hpp"
#include "services/extensions.hpp"

#include <QApplication>
#include <QDir>
#include <QJsonArray>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

using namespace cppcode;
namespace {
const auto plugin = QStringLiteral("dev.kexi.cppcode.text-tools");
const auto bundled = QStringLiteral(CPPCODE_TEST_EXTENSIONS);
} // namespace

class ExtensionTest : public QObject {
    Q_OBJECT
    QTemporaryDir temp_;
private slots:
    void initTestCase() {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName("CppCodeTests");
        QCoreApplication::setApplicationName("ExtensionHost");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, temp_.path());
    }
    void init() {
        QSettings().clear();
    }

    void validatesBundledManifestAndRealPluginMessages() {
        Extensions host;
        host.discover(bundled, {});
        QCOMPARE(host.installed().size(), 1);
        const auto& ext = host.installed().first();
        QFile file(QDir(ext.directory).filePath("plugin.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto manifest = QJsonDocument::fromJson(file.readAll()).object();
        const auto schema = QDir(ext.directory).filePath(manifest.value("$schema").toString());
        QVERIFY(QFileInfo::exists(schema));
        const auto manifestError = test::validateSchema("extension", {manifest});
        QVERIFY2(manifestError.isEmpty(), qPrintable(manifestError));
        Buffer editor("scratch.cpp");
        editor.load("", TextFile{"hello 🌕  \n"});
        QList<QJsonObject> requests;
        QList<QJsonObject> responses;
        for (const auto& command : QStringList{"upper", "trim", ""}) {
            const ExtensionRequest envelope{QUuid::createUuid().toString(QUuid::WithoutBraces),
                                            trace::root().traceId,
                                            temp_.path(),
                                            command,
                                            0,
                                            command.isEmpty() ? 0 : 5};
            const auto record = envelope.encode(editor);
            requests << record;
            QProcess child;
            child.start(ext.program, QStringList{});
            QVERIFY(child.waitForStarted());
            child.write(QJsonDocument(record).toJson(QJsonDocument::Compact));
            child.closeWriteChannel();
            QVERIFY(child.waitForFinished(8000));
            QCOMPARE(child.exitCode(), 0);
            auto response = QJsonDocument::fromJson(child.readAllStandardOutput()).object();
            responses << response;
            QVERIFY(envelope.accepts(response));
            QCOMPARE(response.value("traceId").toString(), envelope.traceId);
            response.remove("traceId");
            QVERIFY(envelope.accepts(response));
            response.insert("traceId", trace::root().traceId);
            QVERIFY(!envelope.accepts(response));
        }
        const auto requestError = test::validateSchema("extension-request", requests);
        QVERIFY2(requestError.isEmpty(), qPrintable(requestError));
        const auto responseError = test::validateSchema("extension-response", responses);
        QVERIFY2(responseError.isEmpty(), qPrintable(responseError));
    }

    void runsExternalCommandAndUndoesOnlyItsEdits() {
        Extensions host;
        host.discover(bundled, {});
        QCOMPARE(host.installed().size(), 1);
        QCOMPARE(host.installed().front().id, plugin);
        QVERIFY(host.installed().front().enabled);
        Buffer file("scratch.cpp");
        file.load("", TextFile{"a🌙 small text"});
        CodeEditor view(&file);
        view.select(4, 5);
        QSignalSpy done(&host, &Extensions::completed);
        host.invoke(plugin, "upper", &view, temp_.path());
        QTRY_COMPARE(done.size(), 1);
        QCOMPARE(file.text(), QString("a🌙 SMALL text"));
        view.undo();
        QCOMPARE(file.text(), QString("a🌙 small text"));
        QVERIFY(host.setEnabled(plugin, false));
        host.discover(bundled, {});
        QVERIFY(!host.installed().front().enabled);
        QSignalSpy error(&host, &Extensions::failure);
        host.invoke(plugin, "upper", &view, temp_.path());
        QCOMPARE(error.size(), 1);
    }

    void handlesSaveEventsReadOnlyAndContributesSnippets() {
        Extensions host;
        host.discover(bundled, {});
        Buffer file("scratch.cpp");
        file.load("", TextFile{"int i;   \nint j;\n"});
        CodeEditor view(&file);
        QSignalSpy done(&host, &Extensions::completed);
        host.saved(&file, temp_.path());
        QTRY_COMPARE(done.size(), 1);
        QCOMPARE(file.issues().size(), 1);
        QCOMPARE(file.issues().front().column, 7);
        QCOMPARE(file.text(), QString("int i;   \nint j;\n"));
        host.invoke(plugin, "trim", &view, temp_.path());
        QTRY_COMPARE(done.size(), 2);
        QCOMPARE(file.text(), QString("int i;\nint j;\n"));
        view.moveCursor(QTextCursor::End);
        host.invoke(plugin, "loop", &view, temp_.path());
        QCOMPARE(view.textCursor().selectedText(), QString("items"));
    }

    void rejectsStaleRepliesAndDisabledCommands() {
        Extensions host;
        host.discover(bundled, {});
        Buffer file("x.cpp");
        file.load("", TextFile{"abc"});
        CodeEditor view(&file);
        view.select(0, 3);
        QSignalSpy notices(&host, &Extensions::message);
        host.invoke(plugin, "upper", &view, temp_.path());
        view.insertPlainText("newer");
        QTRY_COMPARE(notices.size(), 1);
        QCOMPARE(file.text(), QString("newer"));
        QSignalSpy done(&host, &Extensions::completed);
        host.invoke(plugin, "stats", &view, temp_.path());
        QVERIFY(host.setEnabled(plugin, false));
        QCoreApplication::processEvents();
        QCOMPARE(done.size(), 0);
    }

    void externalPluginsRequireTrustAndLoseItWhenModified() {
        QTemporaryDir dir;
        const auto root = dir.path() + "/sample";
        QVERIFY(QDir().mkpath(root));
        for (const auto* name : {"plugin.json", "text-tools"}) {
            const auto src = QDir(bundled).filePath(QString("text-tools/") + name);
            QVERIFY(QFile::copy(src, QDir(root).filePath(name)));
        }
        Extensions host;
        host.discover("", {dir.path()});
        QCOMPARE(host.installed().size(), 1);
        QVERIFY(!host.installed().front().enabled);
        QVERIFY(host.setEnabled(plugin, true));
        host.discover("", {dir.path()});
        QVERIFY(host.installed().front().enabled);
        QTemporaryDir copy;
        for (const auto* name : {"plugin.json", "text-tools"})
            QVERIFY(QFile::copy(QDir(root).filePath(name), copy.filePath(name)));
        host.discover("", {copy.path()});
        QVERIFY(!host.installed().front().enabled);
        host.discover("", {dir.path()});
        QVERIFY(host.installed().front().enabled);
        QFile manifest(QDir(root).filePath("plugin.json"));
        QVERIFY(manifest.open(QIODevice::Append));
        QCOMPARE(manifest.write("\n"), 1);
        manifest.close();
        Buffer file("a.cpp");
        CodeEditor view(&file);
        QSignalSpy errors(&host, &Extensions::failure);
        host.invoke(plugin, "stats", &view, dir.path());
        QCOMPARE(errors.size(), 1);
        host.discover("", {dir.path()});
        QVERIFY(!host.installed().front().enabled);
    }

    void rejectsInvalidOrOverlappingEditsAsAUnit() {
        Buffer file("x.cpp");
        const QString initial = "a🌙bcd";
        file.load("", TextFile{initial});
        const QJsonObject valid{{"start", 0}, {"end", 1}, {"text", "A"}};
        for (const auto& invalid : {QJsonObject{{"start", -1}, {"end", 0}, {"text", "x"}},
                                    QJsonObject{{"start", 0}, {"end", 4}, {"text", "overlap"}},
                                    QJsonObject{{"start", 2}, {"end", 3}, {"text", "split"}},
                                    QJsonObject{{"start", 3}, {"end", 20}, {"text", "out"}}}) {
            const QJsonObject response{{"edits", QJsonArray{valid, invalid}}};
            QVERIFY(!Extensions::apply(&file, response, plugin, true).isEmpty());
            QCOMPARE(file.text(), initial);
        }
        const QJsonObject response{{"edits", QJsonArray{valid}}};
        QVERIFY(!Extensions::apply(&file, response, plugin, false).isEmpty());
        QCOMPARE(file.text(), initial);
    }

    void rejectsEscapingExecutablesAndUnknownApis() {
        QTemporaryDir dir;
        for (const int version : {1, 2}) {
            TextFile manifest{
                QString(
                    R"({"id":"sample","name":"Sample","version":"1","apiVersion":%1,"executable":"../outside","events":["didSave"]})")
                    .arg(version)};
            QCOMPARE(writeFile(dir.filePath("plugin.json"), manifest, true).status,
                     SaveStatus::Saved);
            QString message;
            const auto extension = Extensions::read(dir.path(), message);
            QVERIFY(!message.isEmpty());
            QVERIFY(extension.id.isEmpty());
        }
    }
};
QTEST_MAIN(ExtensionTest)
#include "extension_test.moc"
