#pragma once
#include "core/trace.hpp"

#include <QMap>
#include <QProcess>
#include <QTimer>
#include <functional>

namespace cppcode {
struct RunResult {
    QByteArray out;
    QByteArray err;
    QString error;
    int code = -1;
    QList<int> successCodes{0};
    bool ok() const {
        return successCodes.contains(code) && error.isEmpty();
    }
    QString message() const;
};

struct Command {
    QString program;
    QStringList args;
    QString directory;
    QByteArray input{};
    int timeoutMs = 30000;
    qsizetype byteLimit = 16 * 1024 * 1024;
    QMap<QString, QString> environment{};
    QList<int> successCodes{0};
    QString event = "tool";
};

class Job final : public QObject {
    Q_OBJECT
public:
    using Completion = std::function<void(const RunResult&)>;
    static Job* run(QObject* owner, Command command, Completion callback);
    ~Job() override;
    void cancel();
signals:
    void output(const QByteArray& bytes, bool errorStream);

private:
    Job(QObject* owner, const Command& command, Completion callback);
    void collect(bool errorStream);
    void finish(int code);
    void abort(const QString& error);
    QProcess process_;
    QTimer timer_;
    RunResult result_;
    Completion callback_;
    qsizetype limit_;
    trace::Span span_;
    QString outcome_;
};

enum class Severity { Error, Warning, Info };
struct Diagnostic {
    QString path;
    int line = 1;
    int column = 1;
    int length = 1;
    Severity severity = Severity::Error;
    QString message;
    QString source;
};

QVector<Diagnostic> parseDiagnostics(const QString& output, const QString& directory,
                                     const QString& source);
QStringList formatArgs(const QString& path, int firstLine = 0, int lastLine = 0);
QStringList tidyArgs(const QString& path, const QString& root);
QString findTool(const QString& name);
} // namespace cppcode
