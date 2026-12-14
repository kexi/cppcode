#pragma once

#include "core/trace.hpp"

#include <QFile>
#include <QSocketNotifier>
#include <memory>

class QWidget;

namespace cppcode {
class MainWindow;

class Automation final : public QObject {
public:
    explicit Automation(MainWindow& window);
    bool start(const QString& path);

private:
    struct Response {
        QJsonObject result;
        QString code;
        QString message;
    };
    static Response error(const QString& code, const QString& message);
    void next();
    void process(const QByteArray& line);
    void wait();
    void send(const Response& response);
    Response dispatch();
    Response interact();
    QJsonObject state(bool includeText) const;
    bool matches() const;
    QWidget* target(const QString& name) const;
    QString absolutePath(const QString& name) const;

    MainWindow& window_;
    QFile script_;
    QSocketNotifier* input_ = nullptr;
    QByteArray buffer_;
    bool eof_ = false;
    bool failed_ = false;
    qint64 line_ = 0;
    QString id_;
    QString method_;
    QJsonObject params_;
    QElapsedTimer timer_;
    std::unique_ptr<trace::Span> pending_;
};
} // namespace cppcode
