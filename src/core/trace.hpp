#pragma once

#include <QElapsedTimer>
#include <QJsonObject>
#include <QString>

namespace cppcode::trace {
struct Context {
    QString traceId;
    QString spanId;
    QString parentSpanId;
    QString requestId;
};

bool start(const QString& path = {});
void stop();
Context current();
Context root(const QString& requestId = {}, const QString& traceId = {});
void event(const QString& name, const QJsonObject& fields = {}, const QString& level = "info");

class Scope final {
public:
    explicit Scope(Context context);
    ~Scope();
    Q_DISABLE_COPY_MOVE(Scope)
private:
    Context previous_;
};

class Span final {
public:
    explicit Span(QString name, const QJsonObject& fields = {}, const Context& parent = current());
    ~Span();
    Q_DISABLE_COPY_MOVE(Span)
    const Context& context() const {
        return context_;
    }
    void finish(const QString& outcome = "ok", const QJsonObject& fields = {});

private:
    Context context_;
    QString name_;
    QElapsedTimer elapsed_;
    bool finished_ = false;
};
} // namespace cppcode::trace
