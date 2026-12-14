#include "core/protocol.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <cstdio>
#include <unistd.h>

using namespace cppcode;
namespace {
int serial = 0;
void send(QJsonObject message) {
    message["seq"] = ++serial;
    const auto data = Frames::encode(message);
    std::fwrite(data.data(), 1, data.size(), stdout);
    std::fflush(stdout);
}

void event(const QString& name, const QJsonObject& body = {}) {
    send({{"type", "event"}, {"event", name}, {"body", body}});
}

void reply(const QJsonObject& command, const QJsonObject& body = {}, bool ok = true) {
    send({{"type", "response"},
          {"request_seq", command["seq"]},
          {"command", command["command"]},
          {"success", ok},
          {"message", ok ? "" : "invalid DAP request"},
          {"body", body}});
}

class Fixture {
public:
    bool handle(const QJsonObject& request) {
        const auto command = request["command"].toString();
        const auto args = request["arguments"].toObject();
        if (const bool start = command == "initialize"; start)
            reply(request, {{"supportsConfigurationDoneRequest", true}},
                  args["linesStartAt1"].toBool());
        else if (const bool launch = command == "launch"; launch) {
            launch_ = request;
            const bool bad = args["program"] == "bad";
            if (bad)
                reply(request, {}, false);
            else
                event("initialized");
        } else if (const bool points = command == "setBreakpoints"; points) {
            const auto entries = args["breakpoints"].toArray();
            source_ = args["source"].toObject();
            const bool empty = entries.isEmpty();
            line_ = empty ? 0 : entries.first().toObject()["line"].toInt();
            reply(request, {{"breakpoints", QJsonArray{QJsonObject{{"verified", true}}}}});
        } else if (const bool complete = command == "configurationDone"; complete) {
            reply(launch_);
            reply(request);
            const bool set = line_ > 0;
            if (set)
                stopped();
        } else if (const bool threads = command == "threads"; threads)
            reply(request, {{"threads", QJsonArray{QJsonObject{{"id", 7}}}}});
        else if (const bool pause = command == "pause"; pause) {
            reply(request);
            stopped();
        } else if (const bool stack = command == "stackTrace"; stack) {
            const QJsonObject frame{
                {"id", 100}, {"name", "main"}, {"line", line_}, {"column", 1}, {"source", source_}};
            reply(request, {{"stackFrames", QJsonArray{frame}}}, args["threadId"] == 7);
        } else if (const bool scope = command == "scopes"; scope) {
            const QJsonObject local{{"name", "Locals"}, {"variablesReference", 91}};
            reply(request, {{"scopes", QJsonArray{local}}}, args["frameId"] == 100);
        } else if (const bool inspect = command == "variables"; inspect) {
            const QJsonObject variable{
                {"name", "answer"}, {"value", "41"}, {"type", "int"}, {"variablesReference", 0}};
            reply(request, {{"variables", QJsonArray{variable}}}, args["variablesReference"] == 91);
        } else if (const bool step =
                       command == "next" || command == "stepIn" || command == "stepOut";
                   step) {
            event("continued");
            ++line_;
            stopped();
            reply(request);
        } else if (const bool resume = command == "continue"; resume) {
            reply(request);
            event("output", {{"output", "42\n"}});
            event("exited", {{"exitCode", 0}});
            event("terminated");
        } else if (const bool finish = command == "disconnect"; finish) {
            reply(request);
            return false;
        } else
            reply(request, {}, false);
        return true;
    }

private:
    static void stopped() {
        event("stopped", {{"threadId", 7}, {"reason", "breakpoint"}});
    }
    int line_ = 0;
    QJsonObject source_;
    QJsonObject launch_;
};
} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    Frames frames;
    Fixture fixture;
    char bytes[8192];
    while (true) {
        const auto count = ::read(STDIN_FILENO, bytes, sizeof(bytes));
        const bool end = count <= 0;
        if (end)
            return 0;
        const auto requests = frames.feed(QByteArray(bytes, count));
        for (const auto& request : requests) {
            const bool done = !fixture.handle(request);
            if (done)
                return 0;
        }
    }
}
