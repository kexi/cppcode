#include "platform/pty.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <utility>
#ifdef Q_OS_MACOS
#include <util.h>
#else
#include <pty.h>
#endif

namespace cppcode {
namespace {
winsize dimensions(int rows, int columns) {
    return {static_cast<unsigned short>(std::clamp(rows, 1, 1000)),
            static_cast<unsigned short>(std::clamp(columns, 1, 2000)), 0, 0};
}
} // namespace

Pty::Pty(QObject* parent) : QObject(parent) {
    child_.setProcessChannelMode(QProcess::ForwardedChannels);
    child_.setInputChannelMode(QProcess::ForwardedInputChannel);
    connect(&child_, &QProcess::started, this, &Pty::closeSlave);
    connect(&child_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus state) {
        const bool crashed = state == QProcess::CrashExit;
        finish(crashed ? -1 : code);
    });
    connect(&child_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError reason) {
        const bool failedToStart = reason == QProcess::FailedToStart;
        if (!failedToStart)
            return;
        emit failed(child_.errorString());
        finish(-1);
    });
}

Pty::~Pty() {
    child_.disconnect(this);
    release();
    const bool active = running() && !child_.waitForFinished(100);
    if (active) {
        child_.kill();
        child_.waitForFinished(1000);
    }
}

void Pty::start(const QString& program, const QStringList& arguments, const QString& directory,
                int rows, int columns) {
    const bool busy = running() || span_;
    if (busy)
        return;
    stopping_ = false;
    span_ = std::make_unique<trace::Span>("terminal");
    auto size = dimensions(rows, columns);
    const bool opened = ::openpty(&master_, &slave_, nullptr, nullptr, &size) == 0;
    const bool ready = opened && master_ > STDERR_FILENO && slave_ > STDERR_FILENO &&
                       ::fcntl(master_, F_SETFD, FD_CLOEXEC) != -1 &&
                       ::fcntl(slave_, F_SETFD, FD_CLOEXEC) != -1 &&
                       ::fcntl(master_, F_SETFL, O_NONBLOCK) != -1;
    if (!ready) {
        const auto reason = QString::fromLocal8Bit(std::strerror(errno));
        release();
        emit failed(QString("擬似端末を開けません。 %1").arg(reason));
        finish(-1);
        return;
    }
    readable_ = new QSocketNotifier(master_, QSocketNotifier::Read, this);
    writable_ = new QSocketNotifier(master_, QSocketNotifier::Write, this);
    writable_->setEnabled(false);
    connect(readable_, &QSocketNotifier::activated, this, &Pty::drain);
    connect(writable_, &QSocketNotifier::activated, this, &Pty::flush);
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("TERM", "xterm-256color");
    env.insert("COLORTERM", "truecolor");
    env.insert("TERM_PROGRAM", "CppCode");
    env.remove("COLUMNS");
    env.remove("LINES");
    env.remove("NO_COLOR");
    env.insert("PWD", directory);
    child_.setWorkingDirectory(directory);
    child_.setProcessEnvironment(env);
    // After fork, avoid heap allocation and Qt locks in the multi-threaded parent.
    child_.setChildProcessModifier([master = master_, slave = slave_] {
        ::close(master);
        const bool attached = ::setsid() != -1 && ::ioctl(slave, TIOCSCTTY, 0) != -1 &&
                              ::dup2(slave, STDIN_FILENO) != -1 &&
                              ::dup2(slave, STDOUT_FILENO) != -1 &&
                              ::dup2(slave, STDERR_FILENO) != -1;
        if (!attached)
            ::_exit(126);
        ::close(slave);
    });
    child_.start(program, arguments);
}

void Pty::closeSlave() {
    const bool open = slave_ >= 0;
    if (open)
        ::close(std::exchange(slave_, -1));
}

void Pty::release() {
    closeSlave();
    for (auto* notifier : {readable_, writable_}) {
        if (!notifier)
            continue;
        notifier->setEnabled(false);
        notifier->deleteLater();
    }
    readable_ = nullptr;
    writable_ = nullptr;
    queue_.clear();
    const bool open = master_ >= 0;
    if (open)
        ::close(std::exchange(master_, -1));
}

void Pty::stop() {
    const bool active = running();
    if (!active)
        return;
    stopping_ = true;
    // Closing the master hangs up the foreground job as well as its shell.
    release();
    child_.kill();
}

void Pty::resize(int rows, int columns) {
    const bool open = master_ >= 0;
    if (open) {
        auto size = dimensions(rows, columns);
        ::ioctl(master_, TIOCSWINSZ, &size);
    }
}

void Pty::drain() {
    const bool open = master_ >= 0;
    if (!open)
        return;
    QByteArray bytes;
    char block[16384];
    while (bytes.size() < 256 * 1024) {
        const auto count = ::read(master_, block, sizeof(block));
        const bool data = count > 0;
        if (data) {
            bytes.append(block, count);
            continue;
        }
        const bool interrupted = count < 0 && errno == EINTR;
        if (interrupted)
            continue;
        const bool closed = count == 0 || (errno != EAGAIN && errno != EWOULDBLOCK);
        if (closed)
            readable_->setEnabled(false);
        break;
    }
    const bool gotData = !bytes.isEmpty();
    if (gotData)
        emit output(bytes);
}

void Pty::send(const QByteArray& bytes) {
    const bool open = master_ >= 0;
    if (!open)
        return;
    const bool overflow = queue_.size() + bytes.size() > 4 * 1024 * 1024;
    if (overflow) {
        emit failed("端末への入力が上限を超えました。");
        return;
    }
    queue_.append(bytes);
    flush();
}

void Pty::flush() {
    while (!queue_.isEmpty()) {
        const auto count = ::write(master_, queue_.constData(), queue_.size());
        const bool written = count > 0;
        if (written) {
            queue_.remove(0, count);
            continue;
        }
        const bool interrupted = count == -1 && errno == EINTR;
        if (interrupted)
            continue;
        const bool retry = count == -1 && (errno == EAGAIN || errno == EWOULDBLOCK);
        if (!retry)
            queue_.clear();
        break;
    }
    if (writable_)
        writable_->setEnabled(!queue_.isEmpty());
}

void Pty::finish(int code) {
    if (!span_)
        return;
    drain();
    release();
    const trace::Scope scope(span_->context());
    span_->finish(stopping_ ? "cancelled" : code == 0 ? "ok" : "error", {{"exitCode", code}});
    span_.reset();
    emit exited(code);
}
} // namespace cppcode
