#include "core/files.hpp"
#include "core/process.hpp"
#include "core/protocol.hpp"
#include "core/search.hpp"

#include <QTemporaryDir>
#include <QTest>

using namespace cppcode;
class CoreTest : public QObject {
    Q_OBJECT
private slots:
    void roundTripsUnicodeAndLineEndings() {
        for (const auto encoding :
             {Encoding::Utf8, Encoding::Utf8Bom, Encoding::Utf16LE, Encoding::Utf16BE}) {
            for (const auto eol : {Eol::LF, Eol::CRLF, Eol::CR}) {
                const TextFile file{"星 🌱\nabc\n", encoding, eol, {}};
                const auto bytes = encode(file);
                const auto result = decode(bytes);
                QVERIFY(result);
                QCOMPARE(result.file.encoding, encoding);
                QCOMPARE(result.file.eol, eol);
                QCOMPARE(result.file.text, file.text);
                QCOMPARE(encode(result.file), bytes);
            }
        }
    }
    void rejectsBinaryAndIncompleteUtf8() {
        QVERIFY(!decode(QByteArray("a\0b", 3)));
        QVERIFY(!decode(QByteArray::fromHex("e381")));
        QVERIFY(!decode(QByteArray::fromHex("fffe41")));
        QVERIFY(decode({}));
    }
    void saveConflictDoesNotOverwriteOrResurrectFiles() {
        QTemporaryDir dir;
        const auto path = dir.filePath("日本 語.cpp");
        TextFile mine;
        mine.text = "one";
        QCOMPARE(writeFile(path, mine).status, SaveStatus::Saved);
        auto other = readFile(path).file;
        other.text = "two";
        QCOMPARE(writeFile(path, other).status, SaveStatus::Saved);
        mine.text = "three";
        QCOMPARE(writeFile(path, mine).status, SaveStatus::Conflict);
        QCOMPARE(readFile(path).file.text, other.text);
        QCOMPARE(writeFile(path, mine, true).status, SaveStatus::Saved);
        QVERIFY(QFile::remove(path));
        QCOMPARE(writeFile(path, mine).status, SaveStatus::Conflict);
        QVERIFY(!QFile::exists(path));
    }
    void searchAndReplaceHonorsOptionsAndCaptures() {
        const QString text("aa A aa2\naa");
        QCOMPARE(matches(text, {"a", false, true}).size(), 1);
        QCOMPARE(matches(text, {"a", true, true}).size(), 0);
        QCOMPARE(matches(text, {"(", true, false, true}).size(), 0);
        const auto result = matches(text, {"(a+)(\\d)", true, false, true}, "$2:$1$$");
        QCOMPARE(replaced(text, result), QString("aa A 2:aa$\naa"));
        QVERIFY(fuzzyScore(u"fm", u"foo/main.cc") > fuzzyScore(u"fm", u"foo/other-misc.cc"));
        QCOMPARE(fuzzyScore(u"zz", u"foo"), -1);
    }
    void workspaceSearchUsesUnsavedTextAndUtf16Offsets() {
        QTemporaryDir dir;
        const auto path = dir.filePath("sample.cpp");
        TextFile saved;
        saved.text = "disk";
        QCOMPARE(writeFile(path, saved).status, SaveStatus::Saved);
        const auto stop = std::make_shared<std::atomic_bool>(false);
        const auto files = listFiles(dir.path(), stop);
        QCOMPARE(files, QStringList{path});
        const auto hits =
            searchFiles(files, {"star"}, stop, {{path, "new\n🌟 star star"}}, "*.cpp");
        QCOMPARE(hits.size(), 2);
        QCOMPARE(hits[0].line, 2);
        QCOMPARE(hits[0].column, 4);
        QCOMPARE(hits[1].column, 9);
        stop->store(true);
        QVERIFY(searchFiles(files, {"disk"}, stop, {}).isEmpty());
    }
    void resolvesNearestCompilationDatabaseAndClangArguments() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto source = dir.filePath("sub/src/hello world.cpp");
        QVERIFY(QDir().mkpath(dir.filePath("sub/src")));
        QCOMPARE(tidyArgs(source, dir.path()).last(), QString("-std=c++20"));
        QVERIFY(QDir().mkpath(dir.filePath("sub/build")));
        QFile db(dir.filePath("sub/build/compile_commands.json"));
        QVERIFY(db.open(QIODevice::WriteOnly));
        QCOMPARE(normalizedPath(tidyArgs(source, dir.path()).last()),
                 normalizedPath(dir.filePath("sub/build")));
        QVERIFY(formatArgs(source, 2, 5).contains("--lines=2:5"));
        QVERIFY(formatArgs(source).contains("--assume-filename=" + source));
    }
    void parsesClangLocationsIncludingColonsAndWhitespace() {
        const auto items = parseDiagnostics("src/foo: bar.cpp:12:9: warning: example [x]\n"
                                            "    a ^\nfile.h:4:1: fatal error: missing\n",
                                            "/tmp", "tidy");
        QCOMPARE(items.size(), 2);
        QCOMPARE(items[0].path, QString("/tmp/src/foo: bar.cpp"));
        QCOMPARE(items[0].line, 12);
        QCOMPARE(items[0].column, 9);
        QCOMPARE(items[0].severity, Severity::Warning);
        QCOMPARE(items[1].severity, Severity::Error);
    }
    void decodesFragmentedAndConcatenatedRpcFrames() {
        Frames stream;
        const QJsonObject message{{"text", "変数🌱"}, {"id", 5}};
        const auto bytes = Frames::encode(message);
        for (const auto b : bytes.first(bytes.size() - 1))
            QVERIFY(stream.feed(QByteArray(1, b)).isEmpty());
        const auto result = stream.feed(bytes.last(1) + bytes);
        QCOMPARE(result.size(), 2);
        QCOMPARE(result.at(0), message);
        QCOMPARE(result.at(1), message);
        for (const auto& invalid : {"Header: 3", "Content-Length: -3", "Content-Length: 999999999",
                                    "Content-Length: 2\r\nContent-Length: 2"}) {
            Frames bad;
            QVERIFY(bad.feed(QByteArray(invalid) + "\r\n\r\n{}").isEmpty());
            QVERIFY(!bad.error().isEmpty());
        }
    }
    void commandHandlesStdinCrashesAndCancellation() {
        int calls = 0;
        RunResult output;
        auto callback = [&](const RunResult& result) {
            ++calls;
            output = result;
        };
        Job::run(this, {"cat", {}, {}, "data\n"}, callback);
        QTRY_COMPARE(calls, 1);
        QVERIFY(output.ok());
        QCOMPARE(output.out, QByteArray("data\n"));
        Job::run(this, {"cppcode-no-such-executable", {}, {}}, callback);
        QTRY_COMPARE(calls, 2);
        QVERIFY(!output.ok());
        auto* job = Job::run(this, {"cat", {}, {}, "discard"}, callback);
        job->cancel();
        QTRY_COMPARE(calls, 3);
        QVERIFY(!output.ok());
        Job::run(this, {"cat", {}, {}, "excess", 3000, 2}, callback);
        QTRY_COMPARE(calls, 4);
        QVERIFY(!output.ok());
        Job::run(this, {"sleep", {"3"}, {}, {}, 20}, callback);
        QTRY_COMPARE(calls, 5);
        QVERIFY(output.error.contains("タイムアウト"));
    }
};
QTEST_GUILESS_MAIN(CoreTest)
#include "core_test.moc"
