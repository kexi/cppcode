#include "schema_check.hpp"

#include <QImage>
#include <QJsonArray>
#include <QStandardPaths>
#include <QTest>
#include <unistd.h>

using namespace cppcode;

namespace {
QByteArray request(const QString& method, const QJsonObject& params = {}, const QString& id = {}) {
    QJsonObject data{{"method", method}, {"params", params}};
    const bool named = !id.isEmpty();
    if (named)
        data.insert("id", id);
    return QJsonDocument(data).toJson(QJsonDocument::Compact) + '\n';
}

QList<QJsonObject> lines(const QByteArray& data) {
    QList<QJsonObject> result;
    const auto records = data.trimmed().split('\n');
    for (const auto& bytes : records) {
        const auto record = QJsonDocument::fromJson(bytes);
        const bool valid = record.isObject();
        if (!valid)
            return {};
        result.append(record.object());
    }
    return result;
}

QByteArray contents(const QString& path) {
    QFile file(path);
    const bool ok = file.open(QIODevice::ReadOnly);
    return ok ? file.readAll() : QByteArray{};
}
} // namespace

class AutomationTest : public QObject {
    Q_OBJECT
    QTemporaryDir dir_;
    QList<QJsonObject> validRequests_;
    QList<QJsonObject> replies_;
    QList<QJsonObject> logs_;

    void validate(const QString& kind, const QList<QJsonObject>& objects) {
        const auto error = test::validateSchema(kind, objects);
        QVERIFY2(error.isEmpty(), qPrintable(error));
    }

    void execute(const QByteArray& input, int expected, const QStringList& options = {},
                 bool valid = true, const QString& tools = {}) {
        QProcess app;
        app.setWorkingDirectory(dir_.path());
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("SHELL", QStandardPaths::findExecutable("bash"));
        env.insert("HOME", dir_.path());
        const bool extraTools = !tools.isEmpty();
        if (extraTools)
            env.insert("PATH", tools + ":" + env.value("PATH"));
        env.remove("BASH_ENV");
        env.remove("ENV");
        app.setProcessEnvironment(env);
        app.start(CPPCODE_EXECUTABLE, QStringList{"--headless"} + options);
        QVERIFY(app.waitForStarted());
        QCOMPARE(app.write(input), input.size());
        app.closeWriteChannel();
        QVERIFY(app.waitForFinished(25000));
        const auto out = app.readAllStandardOutput();
        const auto err = app.readAllStandardError();
        QCOMPARE(app.exitStatus(), QProcess::NormalExit);
        const auto report =
            QByteArray::number(app.exitCode()) + " " + out.left(4000) + " " + err.right(1000);
        QVERIFY2(app.exitCode() == expected, report.constData());
        const auto replies = lines(out);
        QVERIFY2(!replies.isEmpty(), out.constData());
        replies_ += replies;
        const auto entries = lines(err);
        QVERIFY2(!entries.isEmpty(), err.constData());
        logs_ += entries;
        if (valid)
            validRequests_ += lines(input);
    }

private slots:
    void initTestCase() {
        QVERIFY(dir_.isValid());
    }

    void runsPublishedScenarioAndCorrelatesAsyncFormat() {
        const auto script = QString(CPPCODE_EXAMPLE);
        const auto source = contents(script);
        validRequests_ += lines(source);
        execute({}, 0, {"--script", script});
        QVERIFY(!replies_.isEmpty());
        QCOMPARE(replies_.size(), validRequests_.size());
        const auto result = replies_.constLast()["result"].toObject();
        QCOMPARE(result["editors"].toInt(), 2);
        QCOMPARE(result["selection"].toString(), QString("answer"));
        const auto traceId = replies_.at(2)["traceId"].toString();
        QString command;
        bool completed = false;
        for (const auto& entry : std::as_const(logs_)) {
            QVERIFY(!QJsonDocument(entry).toJson().contains("answer"));
            const bool related = entry["requestId"].toString() == "format";
            if (!related)
                continue;
            QCOMPARE(entry["traceId"].toString(), traceId);
            const auto event = entry["event"].toString();
            const bool action = event == "command";
            if (action)
                command = entry["spanId"].toString();
            const bool tool = event == "tool";
            if (tool) {
                QCOMPARE(entry["parentSpanId"].toString(), command);
                completed = entry["outcome"].toString() == "ok";
            }
        }
        QVERIFY(completed);
    }

    void acceptsPartialInputBeforeEofAndFlushesEachResponse() {
        QProcess app;
        app.start(CPPCODE_EXECUTABLE, {"--headless", "--automation"});
        QVERIFY(app.waitForStarted());
        const auto line = request("new");
        app.write(line.left(5));
        QVERIFY(app.waitForBytesWritten());
        QVERIFY(!app.waitForReadyRead(150));
        app.write(line.mid(5));
        const bool ready = app.waitForReadyRead(10000);
        QVERIFY2(ready, app.readAllStandardError().constData());
        const auto response = QJsonDocument::fromJson(app.readLine()).object();
        QVERIFY(response["ok"].toBool());
        app.write(request("quit"));
        QVERIFY(app.waitForFinished(10000));
        QCOMPARE(app.exitCode(), 0);
        QCOMPARE(lines(app.readAllStandardOutput()).size(), 1);
    }

    void drivesRealWidgetsAndPersistsOnlyOnExplicitSave() {
        const auto png = dir_.filePath("editor.png");
        const auto file = dir_.filePath("編集.cpp");
        const auto input = request("new", {{"path", file}}) +
                           request("setText", {{"text", "// 🌟\nint value = 1;"}}) +
                           request("select", {{"start", 3}, {"length", 2}}) +
                           request("assert", {{"selection", "🌟"}}) +
                           request("insert", {{"text", "東京"}, {"target", "codeEditor"}}) +
                           request("command", {{"id", "find"}}) +
                           request("wait", {{"visible", "findQuery"}}) +
                           request("insert", {{"target", "findQuery"}, {"text", "value"}}) +
                           request("widget", {{"target", "findQuery"}}) +
                           request("key", {{"key", "Esc"}, {"target", "findQuery"}}) +
                           request("assert", {{"hidden", "findBar"}}) +
                           request("click", {{"target", "top-split"}}) + request("save") +
                           request("screenshot", {{"path", png}}) + request("state");
        const auto first = replies_.size();
        execute(input, 0, {"--disable-clangd"});
        QVERIFY(replies_.size() >= first + 15);
        QCOMPARE(replies_.at(first + 8)["result"].toObject()["text"].toString(), "value");
        const auto state = replies_.last()["result"].toObject();
        QCOMPARE(state["editors"].toInt(), 2);
        QVERIFY(!state["modified"].toBool());
        QCOMPARE(QString::fromUtf8(contents(file)), QString("// 東京\nint value = 1;"));
        QVERIFY(!QImage(png).isNull());
    }

    void drivesBreakpointsFramesVariablesAndDebugConsole() {
        QTemporaryDir tools;
        QVERIFY(QFile::link(CPPCODE_DAP_FIXTURE, tools.filePath("lldb-dap")));
        const auto file = dir_.filePath("debug.cpp");
        const auto input =
            request("new", {{"path", file}}) +
            request("setText",
                    {{"text", "int main(){\nint answer=41;\n++answer;\nreturn 0;\n}\n"}}) +
            request("save") + request("cursor", {{"line", 3}, {"column", 1}}) +
            request("command", {{"id", "breakpoint"}}) + request("state") +
            request("command", {{"id", "debug"}}, "debug-start") +
            request("wait", {{"debugState", "paused"},
                             {"line", 3},
                             {"debugVariable", "answer  =  41"},
                             {"timeoutMs", 15000}}) +
            request("widget", {{"target", "debugStack"}}) +
            request("command", {{"id", "stepOver"}}) +
            request("wait", {{"debugState", "paused"}, {"line", 4}}) +
            request("command", {{"id", "debug"}}) + request("wait", {{"debugState", "idle"}}) +
            request("widget", {{"target", "debugConsole"}});
        const auto first = replies_.size();
        execute(input, 0, {"--disable-clangd"}, true, tools.path());
        QCOMPARE(replies_.size(), first + 14);
        QCOMPARE(replies_[first + 5]["result"].toObject()["breakpoints"].toArray(), QJsonArray{3});
        QVERIFY(
            replies_[first + 8]["result"].toObject()["rows"].toArray().first().toString().contains(
                "main"));
        QVERIFY(replies_.last()["result"].toObject()["text"].toString().contains("42"));
        const auto trace = replies_[first + 6]["traceId"];
        const bool traced = std::any_of(logs_.cbegin(), logs_.cend(), [&](const auto& event) {
            return event["event"] == "dap.request" && event["traceId"] == trace &&
                   event["attributes"].toObject()["method"] == "setBreakpoints";
        });
        QVERIFY(traced);
    }

    void operatesTerminalAndCorrelatesItsExit() {
        const bool sandbox = qEnvironmentVariableIsSet("CPPCODE_PACKAGE_TEST");
        if (sandbox)
            QSKIP("Native CI exercises interactive terminals outside the Nix sandbox.");
        const auto input =
            request("command", {{"id", "terminalNew"}}, "terminal-start") +
            request("wait", {{"visible", "terminalScreen"}, {"terminalRunning", true}}) +
            request("insert",
                    {{"target", "terminalScreen"}, {"text", "printf 'result=%d\\n' 742; exit 0"}}) +
            request("key", {{"target", "terminalScreen"}, {"key", "Return"}}) +
            request("wait", {{"terminalRunning", false}, {"terminalContains", "result=742"}}) +
            request("widget", {{"target", "terminalScreen"}});
        const auto first = replies_.size();
        execute(input, 0);
        QCOMPARE(replies_.size(), first + 6);
        QVERIFY(replies_.last()["result"].toObject()["text"].toString().contains("result=742"));
        const auto trace = replies_.at(first)["traceId"];
        bool ended = false;
        for (const auto& item : std::as_const(logs_)) {
            const bool terminal =
                item["event"] == "terminal" && item["phase"] == "end" && item["traceId"] == trace;
            if (!terminal)
                continue;
            QCOMPARE(item["requestId"].toString(), "terminal-start");
            QCOMPARE(item["outcome"].toString(), "ok");
            ended = true;
        }
        QVERIFY(ended);
    }

    void previewsARealRenameAndUndoesItWithoutSaving() {
        const auto file = dir_.filePath("rename.cpp");
        const QString original = "int main(){int before=41;return before+1;}\n";
        const auto input =
            request("new", {{"path", file}}) + request("setText", {{"text", original}}) +
            request("save") + request("cursor", {{"line", 1}, {"column", 17}}) +
            request("command", {{"id", "renameSymbol"}}, "rename") +
            request("wait", {{"visible", "renameName"}}) +
            request("insert", {{"target", "renameName"}, {"text", "after"}}) +
            request("click", {{"target", "renamePreview"}}) +
            request("wait", {{"visible", "editPreview"}, {"timeoutMs", 12000}}) +
            request("click", {{"target", "editApply"}}) +
            request("wait",
                    {{"text", "int main(){int after=41;return after+1;}\n"}, {"modified", true}}) +
            request("command", {{"id", "undo"}}) + request("assert", {{"text", original}});
        execute(input, 0);
        QCOMPARE(contents(file), original.toUtf8());
        const bool traced = std::any_of(logs_.cbegin(), logs_.cend(), [](const QJsonObject& event) {
            return event["requestId"].toString() == "rename" &&
                   event["event"].toString() == "workspace.edit" &&
                   event["outcome"].toString() == "ok";
        });
        QVERIFY(traced);
    }

    void waitsForClangdAndSelectsARealCompletion() {
        const auto file = dir_.filePath("point.cpp");
        const QString code = "struct Point { int xcoord; };\nint main(){Point p;return p.xc;}";
        const auto input =
            request("new", {{"path", file}}) + request("setText", {{"text", code}}) +
            request("select", {{"start", code.lastIndexOf(".xc") + 3}}) +
            request("wait", {{"diagnostic", "xc"}, {"timeoutMs", 12000}}) +
            request("command", {{"id", "completion"}}, "complete") +
            request("wait", {{"suggestion", "xcoord"}, {"timeoutMs", 10000}}) +
            request("key", {{"key", "Tab"}, {"target", "codeEditor"}}) +
            request("assert", {{"contains", "p.xcoord;"}}) +
            request("wait", {{"diagnostics", 0}, {"busy", false}, {"timeoutMs", 5000}});
        execute(input, 0);
        QVERIFY(!QFile::exists(file));
        const bool traced = std::any_of(logs_.cbegin(), logs_.cend(), [](const QJsonObject& e) {
            return e["requestId"].toString() == "complete" &&
                   e["event"].toString() == "clangd.request" && e["outcome"].toString() == "ok";
        });
        QVERIFY(traced);
    }

    void acceptsExtensionSnippetByClickAndSharesACallerTrace() {
        const QString traceId = "47ee50fac9fe49dfad0b3aa4c93caf63";
        const auto first = replies_.size();
        const auto input =
            request("new") + request("commands") + request("insert", {{"text", "forr"}}) +
            request("command", {{"id", "completion"}}) + request("wait", {{"suggestion", "forr"}}) +
            request("click", {{"target", "suggestions"}, {"row", 0}}) +
            request("assert", {{"selection", "items"}}) + request("insert", {{"text", "values"}}) +
            request("key", {{"key", "Tab"}}) +
            request("assert", {{"line", 2}, {"column", 5}, {"contains", "item : values"}}) +
            QJsonDocument(
                QJsonObject{{"method", "state"}, {"traceId", traceId}, {"id", "published.trace"}})
                .toJson(QJsonDocument::Compact) +
            '\n';
        execute(input, 0);
        QCOMPARE(replies_.size() - first, 11);
        QCOMPARE(replies_.constLast()["traceId"].toString(), traceId);
        const bool related =
            std::any_of(logs_.cbegin(), logs_.cend(), [&](const QJsonObject& entry) {
                return entry["requestId"].toString() == "published.trace" &&
                       entry["traceId"].toString() == traceId;
            });
        QVERIFY(related);
    }

    void correlatesThePluginProtocolWithTheCaller() {
        const auto input =
            request("new") + request("setText", {{"text", "change me"}}) +
            request("select", {{"start", 0}, {"length", 6}}) +
            request("command", {{"id", "extension.dev.kexi.cppcode.text-tools:upper"}},
                    "extension-test") +
            request("wait", {{"text", "CHANGE me"}, {"busy", false}});
        const auto first = replies_.size();
        execute(input, 0);
        QCOMPARE(replies_.size() - first, 5);
        const auto traceId = replies_.at(first + 3).value("traceId").toString();
        bool started = false;
        bool finished = false;
        for (const auto& record : std::as_const(logs_)) {
            const bool match = record.value("event").toString() == "extension.request" &&
                               record.value("requestId").toString() == "extension-test";
            if (!match)
                continue;
            QCOMPARE(record.value("traceId").toString(), traceId);
            const auto attrs = record.value("attributes").toObject();
            started |= !attrs.value("extensionRequestId").toString().isEmpty();
            finished |= record.value("outcome").toString() == "ok";
        }
        QVERIFY(started && finished);
    }

    void cliSchemasMatchThePublishedContracts() {
        for (const QString& name : QStringList{"request", "response", "log", "extension",
                                               "extension-request", "extension-response"}) {
            QProcess app;
            app.start(CPPCODE_EXECUTABLE, {"--schema", name});
            QVERIFY(app.waitForFinished(10000));
            QCOMPARE(app.exitCode(), 0);
            const auto expected =
                contents(QDir(CPPCODE_SCHEMA_DIR).absoluteFilePath(name + ".schema.json"));
            QVERIFY(!expected.isEmpty());
            QCOMPARE(app.readAllStandardOutput(), expected);
        }
    }

    void abortsScriptAfterFailureAndDoesNotOverwriteExistingFiles() {
        const auto existing = dir_.filePath("original.png");
        QFile image(existing);
        QVERIFY(image.open(QIODevice::NewOnly | QIODevice::WriteOnly));
        QCOMPARE(image.write("original"), 8);
        image.close();
        const auto scenario = request("screenshot", {{"path", existing}}) + request("state");
        QFile script(dir_.filePath("test.jsonl"));
        QVERIFY(script.open(QIODevice::NewOnly | QIODevice::WriteOnly));
        QCOMPARE(script.write(scenario), scenario.size());
        script.close();
        const auto first = replies_.size();
        execute({}, 1, {"--script", script.fileName()});
        QCOMPARE(replies_.size() - first, 1);
        QCOMPARE(replies_.last()["error"].toObject()["code"].toString(), "io_error");
        QCOMPARE(contents(existing), QByteArray("original"));
    }

    void refusesToAppendLogsToInputAndReportsStartupFailures() {
        const auto source = dir_.filePath("private-input.jsonl");
        const auto alias = dir_.filePath("alias.log");
        const auto link = dir_.filePath("linked.log");
        const auto input = request("new");
        QFile scenario(source);
        QVERIFY(scenario.open(QIODevice::NewOnly | QIODevice::WriteOnly));
        QCOMPARE(scenario.write(input), input.size());
        scenario.close();
        QVERIFY(QFile::link(source, alias));
        QCOMPARE(::link(QFile::encodeName(source).constData(), QFile::encodeName(link).constData()),
                 0);
        const auto check = [&](const QStringList& options, const QString& reason,
                               const QString& from = {}) {
            QProcess app;
            const bool redirected = !from.isEmpty();
            if (redirected)
                app.setStandardInputFile(from);
            app.start(CPPCODE_EXECUTABLE, QStringList{"--headless"} + options);
            app.closeWriteChannel();
            QVERIFY(app.waitForFinished(10000));
            QCOMPARE(app.exitCode(), 2);
            QVERIFY(app.readAllStandardOutput().isEmpty());
            const auto err = app.readAllStandardError();
            const auto events = lines(err);
            QVERIFY2(!events.isEmpty(), err.constData());
            QVERIFY(!err.contains("private-input"));
            const auto& last = events.constLast();
            QCOMPARE(last["event"].toString(), "cli.error");
            QCOMPARE(last["level"].toString(), "error");
            QCOMPARE(last["attributes"].toObject()["reason"].toString(), reason);
            QCOMPARE(contents(source), input);
            logs_ += events;
        };
        for (const auto& path : {source, alias, link})
            check({"--script", source, "--log-file", path}, "log_input_conflict");
        check({"--log-file", link}, "log_input_conflict", source);
        check({"--log-file", alias, source}, "log_input_conflict");
        const auto missing = dir_.filePath("missing.jsonl");
        check({"--log-file", missing, "--script", missing}, "log_input_conflict");
        QVERIFY(!QFileInfo::exists(missing));
        check({"--log-file", dir_.path()}, "log_open_failed");
        check({"--schema", "private-input"}, "unknown_schema");
        check({"--private-input"}, "invalid_arguments");
    }

    void rejectsBadRequestsWithoutLosingTheStream() {
        const auto input = QByteArray("bad json\n") + request("unknown") +
                           request("cursor", {{"line", 0}}) + request("new") +
                           request("insert", {{"text", "🌟"}}) + request("select", {{"start", 1}}) +
                           request("command", {{"id", "doesNotExist"}}) +
                           request("wait", {{"text", "never"}, {"timeoutMs", 20}}) +
                           request("assert", {{"text", "no"}}) + request("state", {{"extra", 1}}) +
                           request("state").trimmed();
        const auto first = replies_.size();
        execute(input, 1, {}, false);
        const QStringList codes{"invalid_json",
                                "unknown_method",
                                "invalid_params",
                                "",
                                "",
                                "invalid_range",
                                "not_found",
                                "timeout",
                                "assertion_failed",
                                "invalid_params",
                                ""};
        QCOMPARE(replies_.size() - first, codes.size());
        for (int i = 0; i < codes.size(); ++i)
            QCOMPARE(replies_.at(first + i)["error"].toObject()["code"].toString(), codes.at(i));
        QCOMPARE(replies_.last()["result"].toObject()["text"].toString(), "🌟");
    }

    void cleanupTestCase() {
        const bool hasInput = !validRequests_.isEmpty();
        if (hasInput)
            validate("request", validRequests_);
        const bool executed = !replies_.isEmpty();
        if (executed)
            validate("response", replies_);
        const bool logged = !logs_.isEmpty();
        if (logged)
            validate("log", logs_);
    }
};
QTEST_GUILESS_MAIN(AutomationTest)
#include "automation_test.moc"
