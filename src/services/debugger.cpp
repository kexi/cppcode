#include "services/debugger.hpp"

#include "core/files.hpp"
#include "core/process.hpp"

#include <QFileInfo>

namespace cppcode {
namespace {
bool motion(const QString& command) {
    return command == "next" || command == "stepIn" || command == "stepOut" ||
           command == "continue";
}
bool inspection(const QString& command) {
    return command == "scopes" || command == "stackTrace" || command == "variables" ||
           command == "threads";
}
} // namespace

Debugger::Debugger(QObject* parent) : QObject(parent) {
    startup_.setSingleShot(true);
    connect(&startup_, &QTimer::timeout, this, [this] {
        fail("デバッガーの起動がタイムアウトしました。開発者ツールの実行権限と LLDB "
             "のパスを確認してください。");
    });
    connect(&channel_, &Protocol::received, this, &Debugger::receive);
    connect(&channel_, &Protocol::closed, this, &Debugger::closed);
    connect(&channel_, &Protocol::log, this, &Debugger::output);
}
Debugger::~Debugger() {
    channel_.disconnect(this);
    const bool connected = channel_.running();
    if (connected) {
        // The window may already have destroyed its panels. Avoid UI signals during teardown.
        channel_.send({{"type", "request"},
                       {"seq", ++serial_},
                       {"command", "disconnect"},
                       {"arguments", QJsonObject{{"terminateDebuggee", true}}}});
        channel_.stopAndWait();
    }
}
QString Debugger::stateName() const {
    switch (state_) {
    case State::Idle:
        return "idle";
    case State::Starting:
        return "starting";
    case State::Running:
        return "running";
    case State::Paused:
        return "paused";
    case State::Stopping:
        return "stopping";
    }
    return {};
}
void Debugger::setState(State state) {
    const bool same = state == state_;
    if (same)
        return;
    state_ = state;
    const bool loaded = state != State::Starting;
    if (loaded)
        startup_.stop();
    emit stateChanged();
}

void Debugger::start(const QString& executable, const QString& directory,
                     const Breakpoints& breakpoints, const QStringList& arguments) {
    const bool busy = active() || channel_.running();
    if (busy)
        return;
    auto program = findTool("lldb-dap");
    QStringList args;
#ifdef Q_OS_MACOS
    const bool viaXcode = program.isEmpty();
    if (viaXcode) {
        program = findTool("xcrun");
        args << "lldb-dap";
    }
#endif
    const bool missing = program.isEmpty();
    if (missing) {
        emit failure("lldb-dap が見つかりません。設定のツールで指定してください。");
        return;
    }
    session_ = std::make_unique<trace::Span>("debug");
    const trace::Scope scope(session_->context());
    failed_ = false;
    initialized_ = false;
    thread_ = 0;
    pendingBreakpoints_ = 0;
    breakpoints_ = breakpoints;
    launch_ = {{"program", executable},
               {"cwd", directory},
               {"args", QJsonArray::fromStringList(arguments)},
               {"stopOnEntry", false},
               {"disableASLR", false},
               {"console", "internalConsole"}};
    setState(State::Starting);
    startup_.start(30000);
    channel_.start(program, args, directory);
    send("initialize", {{"adapterID", "lldb"},
                        {"clientID", "cppcode"},
                        {"clientName", "CppCode"},
                        {"linesStartAt1", true},
                        {"columnsStartAt1", true},
                        {"pathFormat", "path"},
                        {"supportsRunInTerminalRequest", false},
                        {"supportsVariableType", true},
                        {"supportsVariablePaging", true}});
}

void Debugger::send(const QString& command, const QJsonObject& args) {
    const bool ready = channel_.running();
    if (!ready)
        return;
    const int seq = ++serial_;
    auto span = std::make_shared<trace::Span>("dap.request", QJsonObject{{"method", command}});
    pending_.insert(seq, {command, args, epoch_, span});
    channel_.send({{"type", "request"}, {"seq", seq}, {"command", command}, {"arguments", args}});
    const int timeout = command == "disconnect" ? 2000 : 30000;
    QTimer::singleShot(timeout, this, [this, seq] {
        const auto request = pending_.take(seq);
        if (!request.span)
            return;
        const trace::Scope scope(request.span->context());
        request.span->finish("timeout");
        const bool stopping = state_ == State::Stopping;
        if (stopping)
            channel_.stop();
        else
            fail("デバッガーから応答がありません。 " + request.command);
    });
}

void Debugger::receive(const QJsonObject& message) {
    if (!session_)
        return;
    const trace::Scope session(session_->context());
    const auto type = message["type"].toString();
    const auto body = message["body"].toObject();
    const bool event = type == "event";
    if (event) {
        notify(message["event"].toString(), body);
        return;
    }
    const bool reverse = type == "request";
    if (reverse) {
        channel_.send({{"type", "response"},
                       {"seq", ++serial_},
                       {"request_seq", message["seq"]},
                       {"command", message["command"]},
                       {"success", false},
                       {"message", "Unsupported request"}});
        return;
    }
    const bool response = type == "response";
    if (!response)
        return;
    const auto request = pending_.take(message["request_seq"].toInt());
    if (!request.span)
        return;
    const trace::Scope scope(request.span->context());
    const auto& command = request.command;
    const bool disconnect = command == "disconnect";
    const bool stale = (inspection(command) && request.epoch != epoch_) ||
                       (state_ == State::Stopping && !disconnect);
    const bool ok = message["success"].toBool() && message["command"].toString() == command;
    request.span->finish(stale ? "stale" : ok ? "ok" : "error");
    if (stale)
        return;
    if (disconnect) {
        channel_.stop();
        return;
    }
    if (!ok) {
        const auto reason = command + "  " + message["message"].toString("応答エラー");
        const bool fatal = state_ == State::Starting || command == "launch";
        if (fatal)
            fail(reason);
        else
            emit failure(reason);
        return;
    }
    respond(request, body);
}

void Debugger::respond(const Request& request, const QJsonObject& body) {
    const auto& command = request.command;
    if (const bool init = command == "initialize"; init)
        send("launch", launch_);
    else if (const bool points = command == "setBreakpoints"; points) {
        const auto result = body["breakpoints"].toArray();
        for (const auto& value : result) {
            const auto point = value.toObject();
            const bool unconfirmed = !point["verified"].toBool();
            if (unconfirmed)
                emit output("未確認のブレークポイント  " + point["message"].toString() + "\n");
        }
        const bool pending = pendingBreakpoints_ > 0;
        const bool complete = pending && --pendingBreakpoints_ == 0;
        if (complete)
            send("configurationDone");
    } else if (const bool configured = command == "configurationDone"; configured) {
        const bool ready = state_ == State::Starting;
        if (ready)
            setState(State::Running);
    } else if (const bool threads = command == "threads"; threads) {
        const auto rows = body["threads"].toArray();
        const bool found = !rows.isEmpty();
        if (!found)
            return;
        thread_ = rows.first().toObject()["id"].toInt();
        const bool paused = state_ == State::Paused;
        if (paused)
            send("stackTrace", {{"threadId", thread_}, {"levels", 100}});
        else
            pause();
    } else if (const bool stack = command == "stackTrace"; stack) {
        frames_ = body["stackFrames"].toArray();
        emit framesChanged();
        const bool located = !frames_.isEmpty();
        if (located)
            selectFrame(frames_.first().toObject()["id"].toInt());
    } else if (const bool scope = command == "scopes"; scope)
        emit scopes(body["scopes"].toArray());
    else if (const bool data = command == "variables"; data)
        emit variables(request.args["variablesReference"].toInt(), body["variables"].toArray());
    else if (const bool continued = motion(command) && request.epoch == epoch_; continued) {
        clearLocation();
        setState(State::Running);
    }
}

void Debugger::notify(const QString& name, const QJsonObject& body) {
    const bool stateEvent = name == "initialized" || name == "stopped" || name == "continued" ||
                            name == "exited" || name == "terminated";
    if (stateEvent)
        trace::event("dap.event", {{"method", name}});
    const bool outputEvent = name == "output";
    if (outputEvent) {
        emit output(body["output"].toString());
        return;
    }
    const bool stopping = state_ == State::Stopping;
    if (stopping)
        return;
    if (const bool init = name == "initialized" && !initialized_; init)
        configureBreakpoints();
    else if (const bool stopped = name == "stopped"; stopped) {
        clearLocation();
        thread_ = body["threadId"].toInt();
        setState(State::Paused);
        const bool known = thread_ > 0;
        if (known)
            send("stackTrace", {{"threadId", thread_}, {"levels", 100}});
        else
            send("threads");
    } else if (const bool continued = name == "continued"; continued) {
        clearLocation();
        setState(State::Running);
    } else if (const bool exit = name == "exited"; exit) {
        emit exited(body["exitCode"].toInt());
        shutdown(false);
    } else if (const bool done = name == "terminated"; done)
        shutdown(false);
}
void Debugger::configureBreakpoints() {
    initialized_ = true;
    pendingBreakpoints_ = breakpoints_.size();
    const bool empty = pendingBreakpoints_ == 0;
    if (empty)
        send("configurationDone");
    for (auto it = breakpoints_.cbegin(); it != breakpoints_.cend(); ++it)
        pushBreakpoints(it.key(), it.value());
}
void Debugger::updateBreakpoints(const QString& path, const QList<int>& lines) {
    const bool skip = path.isEmpty() || !active() || state_ == State::Stopping;
    if (skip)
        return;
    breakpoints_.insert(path, lines);
    if (initialized_) {
        const bool pending = pendingBreakpoints_ > 0;
        if (pending)
            ++pendingBreakpoints_;
        pushBreakpoints(path, lines);
    }
}
void Debugger::pushBreakpoints(const QString& path, const QList<int>& lines) {
    QJsonArray points;
    for (int line : lines)
        points.append(QJsonObject{{"line", line}});
    send("setBreakpoints", {{"source", QJsonObject{{"path", path}}},
                            {"breakpoints", points},
                            {"sourceModified", false}});
}
void Debugger::selectFrame(int frameId) {
    const bool paused = state_ == State::Paused;
    if (!paused)
        return;
    for (const auto& item : frames_) {
        const auto frame = item.toObject();
        const bool current = frame["id"].toInt(-1) == frameId;
        if (!current)
            continue;
        ++epoch_;
        const auto path = frame["source"].toObject()["path"].toString();
        const int line = frame["line"].toInt();
        const bool local = line > 0 && QFileInfo(path).isFile();
        if (local)
            emit stoppedAt(normalizedPath(path), line, std::max(1, frame["column"].toInt()));
        send("scopes", {{"frameId", frameId}});
        return;
    }
}
void Debugger::expand(int reference) {
    const bool valid = state_ == State::Paused && reference > 0;
    if (valid)
        send("variables", {{"variablesReference", reference}, {"start", 0}, {"count", 200}});
}
void Debugger::resume(Motion action) {
    const bool ready = state_ == State::Paused && thread_ > 0;
    if (!ready)
        return;
    const bool moving = std::any_of(pending_.cbegin(), pending_.cend(),
                                    [](const auto& item) { return motion(item.command); });
    if (moving)
        return;
    static const QStringList commands{"continue", "next", "stepIn", "stepOut"};
    send(commands.at(static_cast<int>(action)), {{"threadId", thread_}});
}
void Debugger::pause() {
    const bool running = state_ == State::Running;
    if (!running)
        return;
    const bool known = thread_ > 0;
    if (known)
        send("pause", {{"threadId", thread_}});
    else
        send("threads");
}
void Debugger::clearLocation() {
    ++epoch_;
    frames_ = {};
    emit framesChanged();
}
void Debugger::stop() {
    shutdown(true);
}
void Debugger::shutdown(bool terminate) {
    const bool done = !active() || state_ == State::Stopping;
    if (done)
        return;
    setState(State::Stopping);
    clearLocation();
    const bool connected = channel_.running();
    if (connected)
        send("disconnect", {{"terminateDebuggee", terminate}});
    else
        closed({});
}
void Debugger::fail(const QString& reason) {
    failed_ = true;
    emit failure(reason);
    shutdown(true);
}
void Debugger::closed(const QString& error) {
    if (!session_)
        return;
    const bool unexpected = state_ != State::Stopping;
    if (unexpected)
        emit failure(error.isEmpty() ? QString("デバッガーとの接続が終了しました。") : error);
    clearLocation();
    pending_.clear();
    session_->finish(failed_ || unexpected ? "error" : "ok");
    session_.reset();
    setState(State::Idle);
}
} // namespace cppcode
