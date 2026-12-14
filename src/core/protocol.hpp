#pragma once
#include <QJsonObject>
#include <QProcess>

namespace cppcode {
class Frames {
public:
    static QByteArray encode(const QJsonObject& message);
    QList<QJsonObject> feed(const QByteArray& bytes);
    QString error() const {
        return error_;
    }

private:
    QByteArray buffer_;
    QString error_;
    int length_ = -1;
};

class Protocol : public QObject {
    Q_OBJECT
public:
    explicit Protocol(QObject* parent = nullptr);
    ~Protocol() override;
    void start(const QString& executable, const QStringList& arguments, const QString& directory);
    void send(const QJsonObject& message);
    bool running() const;
    void stop();
    void stopAndWait();
signals:
    void received(const QJsonObject& message);
    void log(const QString& text);
    void closed(const QString& error);

private:
    void drain();
    QProcess process_;
    Frames frames_;
    bool stopping_ = false;
};
} // namespace cppcode
