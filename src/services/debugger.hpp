#pragma once

#include "core/protocol.hpp"
#include "core/trace.hpp"

#include <QJsonArray>
#include <QMap>
#include <QTimer>
#include <memory>

namespace cppcode {
class Debugger final : public QObject {
    Q_OBJECT
public:
    enum class State { Idle, Starting, Running, Paused, Stopping };
    enum class Motion { Continue, Next, StepIn, StepOut };
    using Breakpoints = QMap<QString, QList<int>>;
    explicit Debugger(QObject* parent = nullptr);
    ~Debugger() override;
    void start(const QString& executable, const QString& directory, const Breakpoints& breakpoints,
               const QStringList& arguments = {});
    void updateBreakpoints(const QString& path, const QList<int>& lines);
    void resume(Motion action = Motion::Continue);
    void pause();
    void stop();
    void selectFrame(int frameId);
    void expand(int reference);
    State state() const {
        return state_;
    }
    QString stateName() const;
    bool active() const {
        return state_ != State::Idle;
    }
    const QJsonArray& frames() const {
        return frames_;
    }
signals:
    void stateChanged();
    void stoppedAt(const QString& path, int line, int column);
    void framesChanged();
    void scopes(const QJsonArray& values);
    void variables(int reference, const QJsonArray& list);
    void output(const QString& text);
    void failure(const QString& message);
    void exited(int code);

private:
    struct Request {
        QString command;
        QJsonObject args;
        int epoch = 0;
        std::shared_ptr<trace::Span> span;
    };
    void send(const QString& command, const QJsonObject& args = {});
    void receive(const QJsonObject& message);
    void respond(const Request& request, const QJsonObject& body);
    void notify(const QString& name, const QJsonObject& body);
    void configureBreakpoints();
    void pushBreakpoints(const QString& path, const QList<int>& lines);
    void setState(State state);
    void clearLocation();
    void shutdown(bool terminate);
    void fail(const QString& reason);
    void closed(const QString& error);
    Protocol channel_;
    QTimer startup_;
    State state_ = State::Idle;
    int serial_ = 0;
    int epoch_ = 0;
    int thread_ = 0;
    int pendingBreakpoints_ = 0;
    bool initialized_ = false;
    bool failed_ = false;
    QMap<int, Request> pending_;
    Breakpoints breakpoints_;
    QJsonObject launch_;
    QJsonArray frames_;
    std::unique_ptr<trace::Span> session_;
};
} // namespace cppcode
