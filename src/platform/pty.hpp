#pragma once

#include "core/trace.hpp"

#include <QProcess>
#include <QSocketNotifier>
#include <memory>

namespace cppcode {
class Pty final : public QObject {
    Q_OBJECT
public:
    explicit Pty(QObject* parent = nullptr);
    ~Pty() override;
    void start(const QString& program, const QStringList& arguments, const QString& directory,
               int rows, int columns);
    void resize(int rows, int columns);
    void send(const QByteArray& bytes);
    bool running() const {
        return child_.state() != QProcess::NotRunning;
    }
    void stop();
signals:
    void output(const QByteArray& bytes);
    void failed(const QString& error);
    void exited(int code);

private:
    void drain();
    void flush();
    void release();
    void closeSlave();
    void finish(int code);
    int master_ = -1;
    int slave_ = -1;
    QProcess child_;
    QSocketNotifier* readable_{};
    QSocketNotifier* writable_{};
    QByteArray queue_;
    std::unique_ptr<trace::Span> span_;
    bool stopping_ = false;
};
} // namespace cppcode
