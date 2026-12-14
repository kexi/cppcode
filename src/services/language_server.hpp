#pragma once

#include "core/protocol.hpp"
#include "editor/buffer.hpp"

#include <QJsonArray>
#include <QPointer>
#include <QTimer>
#include <functional>

namespace cppcode {
namespace lsp {
QString uri(const QString& path);
QString path(const QJsonValue& uri);
QJsonObject position(const QTextDocument& doc, int offset);
int offset(const QTextDocument& doc, const QJsonObject& point);
QVector<Diagnostic> diagnostics(const QString& file, const QJsonArray& items);
} // namespace lsp

class LanguageServer final : public QObject {
    Q_OBJECT
public:
    using Reply = std::function<void(const QJsonValue&, const QString&)>;
    explicit LanguageServer(QObject* parent = nullptr);
    void configure(const QString& root, bool enabled);
    void open(Buffer* file);
    void close(const QString& path);
    void save(Buffer* file);
    void stop();
    void request(Buffer* file, const QString& method, int offset, QJsonObject parameters,
                 Reply reply);
    bool ready() const {
        return initialized_;
    }
    int version(const QString& path) const;
    bool busy() const {
        return (channel_ && !initialized_) || debounce_.isActive() || !requests_.isEmpty() ||
               std::any_of(documents_.cbegin(), documents_.cend(),
                           [](const auto& doc) { return bool(doc.firstCompletion); });
    }

signals:
    void started();
    void log(const QString& message);
    void failure(const QString& message);

private:
    struct Document {
        QPointer<Buffer> file;
        QMetaObject::Connection change;
        int sent = -1;
        int version = 0;
        bool parsed = false;
        QJsonArray diagnostics;
        trace::Context context;
        std::function<void()> firstCompletion;
    };
    void start(Buffer* file);
    void receive(const QJsonObject& message);
    void notify(const QString& method, const QJsonObject& params);
    void call(const QString& method, const QJsonObject& params, Reply reply);
    void sync(const QString& path);
    void publish(const QJsonObject& params);
    void releaseCompletion(const QString& path, int version);
    void finish(const QString& error);
    QString root_;
    QHash<QString, Document> documents_;
    struct Request {
        Reply callback;
        std::shared_ptr<trace::Span> span;
    };
    QHash<int, Request> requests_;
    QList<std::function<void()>> deferred_;
    QPointer<Protocol> channel_;
    QTimer debounce_;
    int sequence_ = 0;
    int version_ = 0;
    bool initialized_ = false;
    bool enabled_ = true;
};
} // namespace cppcode
