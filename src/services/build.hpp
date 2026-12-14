#pragma once

#include "core/process.hpp"

#include <QPointer>
#include <QTemporaryDir>

namespace cppcode {
struct Target {
    QString name;
    QString executable;
};

QList<Target> executableTargets(const QString& directory);

class Build final : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    enum class Task { Configure, BuildProject, Test, RunProject, RunFile };
    struct Request {
        Task task;
        QString root;
        QString source{};
        QString target{};
        bool debug = false;
    };
    void start(const Request& request);
    void stop();
    bool busy() const {
        return bool(span_);
    }
signals:
    void output(const QString& text);
    void diagnostics(const QVector<Diagnostic>& issues);
    void finished(bool success, const QString& message);
    void launch(const QString& program, const QString& directory, bool debug);
    void chooseTarget(bool debug);

private:
    void configure();
    void compile();
    void run(Command command, const QString& event, auto next);
    void end(const QString& reason = {}, const QString& program = {});
    void executeProject();
    Request request_{};
    QString buildDir_;
    QTemporaryDir scratch_;
    int serial_ = 0;
    QPointer<Job> job_;
    bool cancelled_ = false;
    std::unique_ptr<trace::Span> span_;
};
} // namespace cppcode
