#include "core/files.hpp"
#include "services/build.hpp"
#include "services/debugger.hpp"

#include <QSettings>
#include <QSignalSpy>
#include <QTest>

using namespace cppcode;
class DebuggerTest final : public QObject {
    Q_OBJECT
    QTemporaryDir dir_;
    QString source_;
    QString errors_;
    QString output_;
    void monitor(Debugger& debugger) {
        connect(&debugger, &Debugger::failure, this,
                [this](const QString& reason) { errors_ += reason + "\n"; });
        connect(&debugger, &Debugger::output, this,
                [this](const QString& text) { output_ += text; });
    }
private slots:
    void initTestCase() {
        QVERIFY(dir_.isValid());
        QCoreApplication::setOrganizationName("CppCodeTests");
        QCoreApplication::setApplicationName("Dap");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir_.path());
        source_ = dir_.filePath("example.cpp");
        TextFile code{"#include <cstdio>\nint main(){\n    int answer=41;\n    ++answer;\n    "
                      "std::printf(\"%d\\n\",answer);\n    return 0;\n}\n"};
        QCOMPARE(writeFile(source_, code, true).status, SaveStatus::Saved);
        source_ = normalizedPath(source_);
    }
    void init() {
        errors_.clear();
        output_.clear();
        QSettings().setValue("tools/lldb-dap", CPPCODE_DAP_FIXTURE);
    }
    void handlesStoppedEventBeforeStepReply() {
        Debugger debugger;
        monitor(debugger);
        QSignalSpy stopped(&debugger, &Debugger::stoppedAt);
        QSignalSpy scopes(&debugger, &Debugger::scopes);
        QSignalSpy variables(&debugger, &Debugger::variables);
        QSignalSpy exited(&debugger, &Debugger::exited);
        debugger.start("program", dir_.path(), {{source_, {4}}});
        QTRY_COMPARE(scopes.count(), 1);
        QCOMPARE(debugger.state(), Debugger::State::Paused);
        QCOMPARE(stopped.size(), 1);
        QCOMPARE(stopped.first()[0].toString(), source_);
        QCOMPARE(stopped.first()[1].toInt(), 4);
        debugger.expand(91);
        QTRY_COMPARE(variables.size(), 1);
        QCOMPARE(variables.first()[1].toJsonArray().first().toObject()["value"].toString(), "41");
        debugger.resume(Debugger::Motion::Next);
        QTRY_COMPARE(stopped.count(), 2);
        QCOMPARE(stopped.last()[1].toInt(), 5);
        QCOMPARE(debugger.state(), Debugger::State::Paused);
        debugger.resume();
        QTRY_VERIFY(!debugger.active());
        QCOMPARE(exited.size(), 1);
        QVERIFY(output_.contains("42"));
        QVERIFY2(errors_.isEmpty(), qPrintable(errors_));
    }
    void supportsPauseAndRecoveryFromLaunchError() {
        Debugger debugger;
        monitor(debugger);
        QSignalSpy stopped(&debugger, &Debugger::stoppedAt);
        debugger.start("bad", dir_.path(), {});
        QTRY_VERIFY(!debugger.active());
        QVERIFY(errors_.contains("launch"));
        errors_.clear();
        debugger.start("program", dir_.path(), {});
        QTRY_COMPARE(debugger.state(), Debugger::State::Running);
        debugger.updateBreakpoints(source_, {3});
        debugger.pause();
        QTRY_COMPARE(stopped.count(), 1);
        QCOMPARE(stopped.first()[1].toInt(), 3);
        debugger.stop();
        QTRY_VERIFY(!debugger.active());
        QVERIFY2(errors_.isEmpty(), qPrintable(errors_));
    }
    void realLldbBreaksInspectsStepsAndExits() {
        const bool native = qEnvironmentVariableIsSet("CPPCODE_REAL_DAP");
        if (!native)
            QSKIP("Run just test-debugger on a host with LLDB launch support.");
        QSettings().remove("tools/lldb-dap");
        Build build;
        QSignalSpy artifact(&build, &Build::launch);
        connect(&build, &Build::output, this, [this](const QString& line) { output_ += line; });
        build.start({Build::Task::RunFile, dir_.path(), source_, {}, true});
        QTRY_VERIFY_WITH_TIMEOUT(!build.busy(), 20000);
        QVERIFY2(artifact.count() == 1, qPrintable(output_));
        output_.clear();
        Debugger debugger;
        monitor(debugger);
        QSignalSpy stopped(&debugger, &Debugger::stoppedAt);
        QSignalSpy scopes(&debugger, &Debugger::scopes);
        QSignalSpy locals(&debugger, &Debugger::variables);
        QSignalSpy exited(&debugger, &Debugger::exited);
        debugger.start(artifact.first()[0].toString(), dir_.path(), {{source_, {4}}});
        QTRY_VERIFY_WITH_TIMEOUT(!scopes.isEmpty() || !debugger.active() || !errors_.isEmpty(),
                                 35000);
        QVERIFY2(!stopped.isEmpty(), qPrintable(errors_ + output_));
        QCOMPARE(stopped.first()[0].toString(), source_);
        QCOMPARE(stopped.first()[1].toInt(), 4);
        QVERIFY(!scopes.isEmpty());
        const auto entries = scopes.first()[0].toJsonArray();
        QVERIFY(!entries.isEmpty());
        debugger.expand(entries.first().toObject()["variablesReference"].toInt());
        QTRY_VERIFY(!locals.isEmpty());
        const auto values = locals.first()[1].toJsonArray();
        QVERIFY(std::any_of(values.cbegin(), values.cend(), [](const auto& item) {
            const auto var = item.toObject();
            return var["name"] == "answer" && var["value"] == "41";
        }));
        debugger.resume(Debugger::Motion::Next);
        QTRY_COMPARE_WITH_TIMEOUT(stopped.count(), 2, 10000);
        QCOMPARE(stopped.last()[1].toInt(), 5);
        debugger.resume();
        QTRY_VERIFY_WITH_TIMEOUT(!debugger.active(), 10000);
        QVERIFY2(errors_.isEmpty(), qPrintable(errors_));
        QCOMPARE(exited.size(), 1);
        QCOMPARE(exited.first().first().toInt(), 0);
        QVERIFY2(output_.contains("42"), qPrintable(output_));
    }
};
QTEST_GUILESS_MAIN(DebuggerTest)
#include "debugger_test.moc"
