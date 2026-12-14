#include "core/process.hpp"
#include "core/trace.hpp"
#include "schema_check.hpp"

#include <QTest>
#include <QtConcurrentRun>

using namespace cppcode;

class TraceTest : public QObject {
    Q_OBJECT
    QTemporaryDir root_;
    QString log_;
    QList<QJsonObject> records() const {
        QFile file(log_);
        const bool ready = file.open(QIODevice::ReadOnly);
        if (!ready)
            return {};
        QList<QJsonObject> events;
        while (!file.atEnd()) {
            const auto doc = QJsonDocument::fromJson(file.readLine());
            const bool valid = doc.isObject();
            if (!valid)
                return {};
            events << doc.object();
        }
        return events;
    }

private slots:
    void init() {
        log_ = root_.filePath(QString(QTest::currentTestFunction()) + ".jsonl");
        QVERIFY(trace::start(log_));
    }
    void cleanup() {
        trace::stop();
    }

    void acceptsStandardErrorPipedToATestRunner() {
        QProcess child;
        child.start(QCoreApplication::applicationFilePath(), {"--pipe-probe"});
        QVERIFY(child.waitForFinished(10000));
        QCOMPARE(child.exitStatus(), QProcess::NormalExit);
        QCOMPARE(child.exitCode(), 0);
        QVERIFY(child.readAllStandardOutput().isEmpty());
        const auto record = QJsonDocument::fromJson(child.readAllStandardError()).object();
        QCOMPARE(record["event"].toString(), "probe");
    }

    void tracesToolInputToCallbackWithoutRecordingItsContents() {
        const QString key = "test.never.log.body";
        const auto root = trace::root("format-42");
        bool done = false;
        bool passed = false;
        QString parent;
        {
            const trace::Scope request(root);
            trace::Span action("command", {{"command", "format"}});
            const trace::Scope child(action.context());
            parent = action.context().spanId;
            Job::run(
                this,
                {findTool("clang-format"), {}, root_.path(), ("// " + key + "\nint n=1;").toUtf8()},
                [&](const RunResult& result) {
                    trace::event("callback");
                    passed = result.ok() && result.out.contains(key.toUtf8());
                    done = true;
                });
            action.finish();
        }
        QVERIFY(trace::current().traceId.isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        QVERIFY(passed);
        const auto entries = records();
        QVERIFY(entries.size() >= 5);
        int count = 0;
        QString job;
        bool completed = false;
        bool callback = false;
        for (const auto& entry : entries) {
            QCOMPARE(entry["traceId"].toString(), root.traceId);
            QCOMPARE(entry["requestId"].toString(), QString("format-42"));
            QCOMPARE(entry["sequence"].toInt(), ++count);
            QVERIFY(!QJsonDocument(entry).toJson().contains(key.toUtf8()));
            const bool tool = entry["event"].toString() == "tool";
            if (tool) {
                QCOMPARE(entry["parentSpanId"].toString(), parent);
                job = entry["spanId"].toString();
                completed = entry["outcome"].toString() == "ok";
            }
            const bool response = entry["event"].toString() == "callback";
            if (response) {
                callback = true;
                QCOMPARE(entry["spanId"].toString(), job);
            }
        }
        QVERIFY(completed && callback);
        const auto error = test::validateSchema("log", entries);
        QVERIFY2(error.isEmpty(), qPrintable(error));
    }

    void scopesAreIsolatedAcrossWorkerThreadsAndCancellation() {
        const trace::Scope request(trace::root("fetch"));
        const auto context = trace::current();
        auto worker = QtConcurrent::run([context] {
            const trace::Scope active(context);
            trace::Span resource("worker");
            const trace::Scope scope(resource.context());
            trace::event("worker.update", {{"count", 1}});
        });
        trace::event("ui.update");
        worker.waitForFinished();
        const auto entries = records();
        QCOMPARE(entries.size(), 4);
        int sequence = 0;
        bool cancelled = false;
        for (const auto& entry : entries) {
            QCOMPARE(entry["traceId"].toString(), context.traceId);
            QCOMPARE(entry["sequence"].toInt(), ++sequence);
            cancelled |= entry["outcome"].toString() == "cancelled";
        }
        QVERIFY(cancelled);
        const auto error = test::validateSchema("log", entries);
        QVERIFY2(error.isEmpty(), qPrintable(error));
    }
};
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    const bool probe = app.arguments().contains("--pipe-probe");
    if (probe) {
        const bool opened = trace::start();
        if (!opened)
            return 1;
        trace::event("probe");
        trace::stop();
        return 0;
    }
    TraceTest suite;
    return QTest::qExec(&suite, argc, argv);
}
#include "trace_test.moc"
