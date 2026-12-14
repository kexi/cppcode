#include "app/automation.hpp"

#include "app/main_window.hpp"

#include <QApplication>
#include <QDialog>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTimer>
#include <cerrno>
#include <cstdio>
#include <poll.h>
#include <unistd.h>

namespace cppcode {
namespace {
constexpr qsizetype lineLimit = 1024 * 1024;

QJsonObject readContract() {
    QFile resource(":/schemas/request.schema.json");
    const bool available = resource.open(QIODevice::ReadOnly);
    return available ? QJsonDocument::fromJson(resource.readAll()).object() : QJsonObject{};
}
const QJsonObject& contract() {
    static const auto schema = readContract();
    return schema;
}

bool accepts(const QJsonObject& property, const QJsonValue& value) {
    const auto type = property["type"].toString();
    const bool object = type == "object";
    if (object)
        return value.isObject();
    const bool boolean = type == "boolean";
    if (boolean)
        return value.isBool();
    const bool integer = type == "integer";
    if (integer) {
        const int number = value.toInt(-1);
        return number >= property["minimum"].toInt() && number <= property["maximum"].toInt();
    }
    const bool string = type == "string" && value.isString();
    if (!string)
        return false;
    const auto text = value.toString();
    const bool empty = text.isEmpty() && property["minLength"].toInt() > 0;
    const int max = property["maxLength"].toInt();
    const bool oversized = max > 0 && text.size() > max && text.toUcs4().size() > max;
    const auto pattern = property["pattern"].toString();
    const bool valid =
        pattern.isEmpty() ||
        QRegularExpression(QRegularExpression::anchoredPattern(pattern)).match(text).hasMatch();
    return !empty && !oversized && valid;
}

// The embedded contract owns the operation names, parameters and scalar bounds.
bool acceptedFields(const QJsonObject& definition, const QJsonObject& fields) {
    const auto properties = definition["properties"].toObject();
    const auto required = definition["required"].toArray();
    for (const auto& key : required) {
        const bool missing = !fields.contains(key.toString());
        if (missing)
            return false;
    }
    for (auto it = fields.constBegin(); it != fields.constEnd(); ++it) {
        const bool valid = accepts(properties.value(it.key()).toObject(), it.value());
        if (!valid)
            return false;
    }
    return true;
}

QString parameterSet(const QString& method) {
    const auto alternatives = contract()["oneOf"].toArray();
    for (const auto& option : alternatives) {
        const auto properties = option.toObject().value("properties").toObject();
        const bool match = properties["method"]["enum"].toArray().contains(method);
        if (match)
            return properties["params"]["$ref"].toString().section('/', -1);
    }
    return {};
}
} // namespace

Automation::Automation(MainWindow& window) : window_(window) {}

bool Automation::start(const QString& path) {
    const bool valid = !contract().isEmpty();
    if (!valid)
        return false;
    const bool interactive = path == "-";
    if (interactive) {
        input_ = new QSocketNotifier(STDIN_FILENO, QSocketNotifier::Read, this);
        input_->setEnabled(false);
        connect(input_, &QSocketNotifier::activated, this, [this] { next(); });
    } else {
        script_.setFileName(path);
        const bool opened = QFileInfo(path).isFile() && script_.open(QIODevice::ReadOnly);
        if (!opened)
            return false;
    }
    QTimer::singleShot(0, this, &Automation::next);
    return true;
}

Automation::Response Automation::error(const QString& code, const QString& message) {
    return {{}, code, message};
}

void Automation::next() {
    if (input_)
        input_->setEnabled(false);
    const auto newline = buffer_.indexOf('\n');
    const bool full = newline > lineLimit || (newline < 0 && buffer_.size() > lineLimit);
    if (full) {
        ++line_;
        method_ = "invalid";
        id_ = QString::number(line_);
        pending_ =
            std::make_unique<trace::Span>("automation.request", QJsonObject{}, trace::root(id_));
        send(error("too_large", "1 行の上限は 1 MiB です。"));
        return;
    }
    const bool complete = newline >= 0 || (eof_ && !buffer_.isEmpty());
    if (complete) {
        const auto size = newline >= 0 ? newline + 1 : buffer_.size();
        const auto line = buffer_.left(size).trimmed();
        buffer_.remove(0, size);
        ++line_;
        const bool blank = line.isEmpty();
        if (blank)
            QTimer::singleShot(0, this, &Automation::next);
        else
            process(line);
        return;
    }
    if (eof_) {
        QCoreApplication::exit(failed_ ? 1 : 0);
        return;
    }
    if (input_) {
        // Do not block Qt on the next request while a client is awaiting a response.
        pollfd descriptor{STDIN_FILENO, POLLIN, 0};
        const int ready = ::poll(&descriptor, 1, 0);
        const bool pending = ready == 0 || (ready < 0 && errno == EINTR);
        if (pending) {
            input_->setEnabled(true);
            return;
        }
    }
    char data[16384];
    const auto bytes =
        input_ ? ::read(STDIN_FILENO, data, sizeof(data)) : script_.read(data, sizeof(data));
    const bool retry = bytes < 0 && input_ && (errno == EINTR || errno == EAGAIN);
    if (retry) {
        input_->setEnabled(true);
        return;
    }
    const bool failed = bytes < 0;
    if (failed) {
        trace::event("automation.read", {{"reason", "io"}}, "error");
        QCoreApplication::exit(2);
        return;
    }
    eof_ = bytes == 0;
    buffer_.append(data, bytes);
    QTimer::singleShot(0, this, &Automation::next);
}

void Automation::process(const QByteArray& line) {
    const auto document = QJsonDocument::fromJson(line);
    const auto envelope = document.object();
    const auto fields = contract()["properties"].toObject();
    const bool validId = accepts(fields["id"].toObject(), envelope["id"]);
    id_ = validId ? envelope["id"].toString() : QString::number(line_);
    const bool validTrace = accepts(fields["traceId"].toObject(), envelope["traceId"]);
    const auto traceId = validTrace ? envelope["traceId"].toString() : QString{};
    const auto method = envelope["method"].toString();
    const auto kind = parameterSet(method);
    method_ = kind.isEmpty() ? "invalid" : method;
    params_ = envelope["params"].toObject();
    auto context = trace::root(id_, traceId);
    context.spanId.clear();
    pending_ = std::make_unique<trace::Span>("automation.request", QJsonObject{{"method", method_}},
                                             context);
    const trace::Scope active(pending_->context());
    const bool malformed = document.isNull();
    if (malformed) {
        send(error("invalid_json", "JSON を解析できません。"));
        return;
    }
    const bool envelopeOk = document.isObject() && acceptedFields(contract(), envelope);
    if (!envelopeOk) {
        send(error("invalid_request", "リクエストの形式が不正です。"));
        return;
    }
    const bool unknown = kind.isEmpty();
    if (unknown) {
        send(error("unknown_method", "操作が見つかりません。"));
        return;
    }
    const auto definition = contract()["$defs"][kind].toObject();
    const bool condition = method_ == "wait" || method_ == "assert";
    const bool noCondition = condition && params_.size() <= int(params_.contains("timeoutMs"));
    const bool invalid = noCondition || !acceptedFields(definition, params_);
    if (invalid) {
        send(error("invalid_params", "操作の引数が不正です。"));
        return;
    }
    if (condition) {
        timer_.start();
        wait();
        return;
    }
    // A synchronous modal dialog would otherwise leave the client blocked on stdin.
    QTimer guard;
    bool blocked = false;
    connect(&guard, &QTimer::timeout, this, [&blocked] {
        auto* modal = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (modal) {
            blocked = true;
            modal->reject();
        }
    });
    guard.start(50);
    const auto response = dispatch();
    guard.stop();
    send(blocked ? error("blocked", "対話が必要な操作をキャンセルしました。") : response);
}

void Automation::wait() {
    const trace::Scope active(pending_->context());
    const bool ready = matches();
    if (ready) {
        send({});
        return;
    }
    const bool immediate = method_ == "assert";
    if (immediate) {
        send(error("assertion_failed", "期待した状態と一致しません。"));
        return;
    }
    const bool expired = timer_.elapsed() >= params_.value("timeoutMs").toInt(5000);
    if (expired) {
        send(error("timeout", "指定時間内に条件を満たしませんでした。"));
        return;
    }
    QTimer::singleShot(20, this, &Automation::wait);
}

void Automation::send(const Response& response) {
    const bool success = response.code.isEmpty();
    QJsonObject reply{{"id", id_},
                      {"method", method_},
                      {"ok", success},
                      {"traceId", pending_->context().traceId}};
    if (success) {
        reply.insert("result", response.result);
        pending_->finish();
    } else {
        failed_ = true;
        reply.insert("error", QJsonObject{{"code", response.code}, {"message", response.message}});
        pending_->finish(response.code == "timeout" ? "timeout" : "error",
                         {{"reason", response.code}});
    }
    pending_.reset();
    const auto bytes = QJsonDocument(reply).toJson(QJsonDocument::Compact) + '\n';
    const auto size = static_cast<size_t>(bytes.size());
    const bool written =
        std::fwrite(bytes.constData(), 1, size, stdout) == size && std::fflush(stdout) == 0;
    const bool stop = !written || (success && method_ == "quit") || (!success && !input_) ||
                      response.code == "too_large";
    if (stop) {
        QCoreApplication::exit(failed_ || !written ? 1 : 0);
        return;
    }
    QTimer::singleShot(0, this, &Automation::next);
}
} // namespace cppcode
