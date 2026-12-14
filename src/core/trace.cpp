#include "core/trace.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QJsonDocument>
#include <QMutex>
#include <QScopedValueRollback>
#include <QUuid>
#include <cstdio>
#include <utility>

namespace cppcode::trace {
namespace {
thread_local Context active;
struct Sink {
    QMutex mutex;
    QFile file;
    QString session;
    qint64 sequence = 0;
    QtMessageHandler previous = nullptr;
};

Sink& output() {
    static Sink sink;
    return sink;
}

QString newId() {
    return QUuid::createUuid().toString(QUuid::Id128);
}

Context child(const Context& parent) {
    const bool nested = !parent.traceId.isEmpty();
    return nested ? Context{parent.traceId, newId().left(16), parent.spanId, parent.requestId}
                  : root();
}

void record(const Context& context, const QString& name, const QString& level, const QString& phase,
            const QJsonObject& fields, const QString& outcome = {}, qint64 duration = 0) {
    static thread_local bool writing = false;
    if (writing)
        return;
    const QScopedValueRollback<bool> guardWriting(writing, true);
    auto& sink = output();
    const QMutexLocker guard(&sink.mutex);
    const bool disabled = !sink.file.isOpen();
    if (disabled)
        return;
    QJsonObject entry{{"version", 1},
                      {"timestamp", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                      {"sequence", ++sink.sequence},
                      {"pid", QCoreApplication::applicationPid()},
                      {"sessionId", sink.session},
                      {"level", level},
                      {"event", name},
                      {"phase", phase},
                      {"traceId", context.traceId},
                      {"spanId", context.spanId},
                      {"attributes", fields}};
    const bool nested = !context.parentSpanId.isEmpty();
    if (nested)
        entry.insert("parentSpanId", context.parentSpanId);
    const bool requested = !context.requestId.isEmpty();
    if (requested)
        entry.insert("requestId", context.requestId);
    const bool finished = !outcome.isEmpty();
    if (finished) {
        entry.insert("outcome", outcome);
        entry.insert("durationMs", duration);
    }
    sink.file.write(QJsonDocument(entry).toJson(QJsonDocument::Compact) + '\n');
    sink.file.flush();
}

void qtMessage(QtMsgType type, const QMessageLogContext& context, const QString&) {
    // Qt messages can contain source text, file names and external tool output.
    const auto level = type == QtWarningMsg                          ? "warn"
                       : type == QtCriticalMsg || type == QtFatalMsg ? "error"
                                                                     : "info";
    const auto category =
        QString::fromLatin1(context.category ? context.category : "default").left(96);
    event("qt.message", {{"category", category}}, level);
}
} // namespace

bool start(const QString& path) {
    auto& sink = output();
    const bool running = sink.file.isOpen();
    if (running)
        return false;
    const bool standard = path.isEmpty() || path == "-";
    const auto mode = QIODevice::WriteOnly | QIODevice::Append;
    if (!standard)
        sink.file.setFileName(path);
    // Appending requires a seek, which fails when stderr is a pipe.
    const bool opened =
        standard ? sink.file.open(stderr, QIODevice::WriteOnly) : sink.file.open(mode);
    if (!opened)
        return false;
    sink.session = newId();
    sink.sequence = 0;
    sink.previous = qInstallMessageHandler(qtMessage);
    return true;
}

void stop() {
    auto& sink = output();
    const bool started = sink.file.isOpen();
    if (!started)
        return;
    qInstallMessageHandler(sink.previous);
    const QMutexLocker guard(&sink.mutex);
    sink.file.close();
}

Context current() {
    return active;
}

Context root(const QString& requestId, const QString& traceId) {
    return {traceId.isEmpty() ? newId() : traceId, newId().left(16), {}, requestId};
}

Scope::Scope(Context context) : previous_(std::exchange(active, std::move(context))) {}
Scope::~Scope() {
    active = std::move(previous_);
}

void event(const QString& name, const QJsonObject& fields, const QString& level) {
    record(active.traceId.isEmpty() ? root() : active, name, level, "event", fields);
}

Span::Span(QString name, const QJsonObject& fields, const Context& parent)
    : context_(child(parent)), name_(std::move(name)) {
    elapsed_.start();
    record(context_, name_, "info", "start", fields);
}

Span::~Span() {
    const bool pending = !finished_;
    if (pending)
        finish("cancelled");
}

void Span::finish(const QString& outcome, const QJsonObject& fields) {
    if (finished_)
        return;
    finished_ = true;
    record(context_, name_, outcome == "error" ? "error" : "info", "end", fields, outcome,
           elapsed_.elapsed());
}
} // namespace cppcode::trace
