#include "core/protocol.hpp"

#include <QJsonDocument>
#include <QTimer>

namespace cppcode {
QByteArray Frames::encode(const QJsonObject& message) {
    const auto data = QJsonDocument(message).toJson(QJsonDocument::Compact);
    return "Content-Length: " + QByteArray::number(data.size()) + "\r\n\r\n" + data;
}

QList<QJsonObject> Frames::feed(const QByteArray& bytes) {
    constexpr int maxFrame = 32 * 1024 * 1024;
    QList<QJsonObject> messages;
    buffer_ += bytes;
    while (error_.isEmpty()) {
        const bool needHeader = length_ < 0;
        if (needHeader) {
            const auto end = buffer_.indexOf("\r\n\r\n");
            const bool tooLong = end > 8192 || (end < 0 && buffer_.size() > 8192);
            if (tooLong)
                error_ = "ヘッダーが長すぎます。";
            const bool incomplete = end < 0 || tooLong;
            if (incomplete)
                break;
            const auto headers = buffer_.left(end).split('\n');
            for (const auto& line : headers) {
                const auto colon = line.indexOf(':');
                const bool sizeHeader =
                    colon > 0 && line.left(colon).trimmed().toLower() == "content-length";
                if (!sizeHeader)
                    continue;
                bool valid = false;
                const auto size = line.mid(colon + 1).trimmed().toInt(&valid);
                const bool badSize = !valid || size < 2 || size > maxFrame || length_ != -1;
                if (badSize) {
                    error_ = "Content-Length が不正です。";
                    break;
                }
                length_ = size;
            }
            const bool invalid = length_ < 0 || !error_.isEmpty();
            if (invalid) {
                error_ = "Content-Length が不正です。";
                break;
            }
            buffer_.remove(0, end + 4);
        }
        const bool pending = buffer_.size() < length_;
        if (pending)
            break;
        const auto json = QJsonDocument::fromJson(buffer_.left(length_));
        const bool valid = json.isObject();
        if (!valid) {
            error_ = "プロトコルの JSON が不正です。";
            break;
        }
        messages.push_back(json.object());
        buffer_.remove(0, length_);
        length_ = -1;
    }
    return messages;
}

Protocol::Protocol(QObject* parent) : QObject(parent) {
    connect(&process_, &QProcess::readyReadStandardOutput, this, &Protocol::drain);
    connect(&process_, &QProcess::readyReadStandardError, this,
            [this] { emit log(QString::fromUtf8(process_.readAllStandardError())); });
    connect(&process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        const bool failed = error == QProcess::FailedToStart;
        if (failed)
            emit closed(process_.errorString());
    });
    connect(&process_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        drain();
        const bool clean = stopping_ || (code == 0 && status == QProcess::NormalExit);
        emit closed(clean ? QString{}
                          : QString("%1 が終了しました (%2)").arg(process_.program()).arg(code));
    });
}

Protocol::~Protocol() {
    process_.disconnect(this);
    const bool active = running();
    if (active) {
        process_.kill();
        process_.waitForFinished(1000);
    }
}

void Protocol::start(const QString& executable, const QStringList& arguments,
                     const QString& directory) {
    const bool busy = running();
    if (busy)
        return;
    frames_ = {};
    stopping_ = false;
    process_.setWorkingDirectory(directory);
    process_.start(executable, arguments);
}

void Protocol::send(const QJsonObject& message) {
    const bool writable = running() && !stopping_;
    if (writable)
        process_.write(Frames::encode(message));
}

bool Protocol::running() const {
    return process_.state() != QProcess::NotRunning;
}

void Protocol::drain() {
    const auto messages = frames_.feed(process_.readAllStandardOutput());
    for (const auto& message : messages)
        emit received(message);
    const bool bad = !frames_.error().isEmpty() && !stopping_;
    if (bad) {
        emit log(frames_.error());
        stop();
    }
}

void Protocol::stopAndWait() {
    stopping_ = true;
    process_.closeWriteChannel();
    process_.waitForFinished(1000);
}

void Protocol::stop() {
    stopping_ = true;
    process_.closeWriteChannel();
    QTimer::singleShot(400, this, [this] {
        const bool needsKill = stopping_ && running();
        if (needsKill)
            process_.kill();
    });
}
} // namespace cppcode
