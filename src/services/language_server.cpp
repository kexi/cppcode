#include "services/language_server.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QUrl>
#include <utility>

namespace cppcode {
namespace lsp {
QString uri(const QString& file) {
    return QUrl::fromLocalFile(file).toString(QUrl::FullyEncoded);
}

QString path(const QJsonValue& value) {
    const QUrl url(value.toString(), QUrl::StrictMode);
    const auto local = url.toLocalFile();
    const bool valid = url.isLocalFile() && url.host().isEmpty() && !url.hasQuery() &&
                       !url.hasFragment() && !local.contains(QChar::Null) &&
                       QDir::isAbsolutePath(local);
    return valid ? normalizedPath(local) : QString{};
}

QJsonObject position(const QTextDocument& doc, int offset) {
    const auto block = doc.findBlock(offset);
    const bool valid = block.isValid();
    if (!valid)
        return {};
    return {{"line", block.blockNumber()}, {"character", offset - block.position()}};
}

int offset(const QTextDocument& doc, const QJsonObject& point) {
    const auto block = doc.findBlockByNumber(point.value("line").toInt(-1));
    const auto character = point.value("character").toInt(-1);
    const bool valid = block.isValid() && character >= 0 && character < block.length();
    if (!valid)
        return -1;
    const auto index = block.position() + character;
    return doc.characterAt(index).isLowSurrogate() ? -1 : index;
}

QVector<Diagnostic> diagnostics(const QString& file, const QJsonArray& items) {
    QVector<Diagnostic> result;
    for (const auto& value : items) {
        const auto item = value.toObject();
        const auto range = item.value("range").toObject();
        const auto start = range.value("start").toObject();
        const auto end = range.value("end").toObject();
        const auto line = start.value("line").toInt(-1);
        const auto col = start.value("character").toInt(-1);
        const auto message = item.value("message").toString();
        const bool valid = line >= 0 && line < maxDocumentBytes && col >= 0 &&
                           col < maxDocumentBytes && !message.isEmpty();
        if (!valid)
            continue;
        const bool single = end.value("line").toInt(-1) == line;
        const int length = single ? std::max(1, end.value("character").toInt(col) - col) : 1;
        const int kind = item.value("severity").toInt(1);
        const auto severity = kind == 1   ? Severity::Error
                              : kind == 2 ? Severity::Warning
                                          : Severity::Info;
        result.append({file, line + 1, col + 1, length, severity, message.left(8192), "clangd"});
        const bool full = result.size() >= 4000;
        if (full)
            break;
    }
    return result;
}
} // namespace lsp

namespace {
QJsonObject identifier(const QString& path) {
    return {{"uri", lsp::uri(path)}};
}
QJsonObject capabilities() {
    const QJsonObject completion{{"snippetSupport", true},
                                 {"documentationFormat", QJsonArray{"plaintext"}}};
    const QJsonObject kinds{{"valueSet", QJsonArray{"quickfix", "refactor"}}};
    const QJsonObject literal{{"codeActionKind", kinds}};
    const QJsonObject text{
        {"completion", QJsonObject{{"completionItem", completion}}},
        {"hover", QJsonObject{{"contentFormat", QJsonArray{"plaintext"}}}},
        {"documentSymbol", QJsonObject{{"hierarchicalDocumentSymbolSupport", true}}},
        {"publishDiagnostics", QJsonObject{{"versionSupport", true}}},
        {"codeAction", QJsonObject{{"codeActionLiteralSupport", literal}}}};
    return {{"general", QJsonObject{{"positionEncodings", QJsonArray{"utf-16"}}}},
            {"textDocument", text},
            {"workspace", QJsonObject{{"workspaceEdit", QJsonObject{{"documentChanges", true}}}}}};
}
} // namespace

LanguageServer::LanguageServer(QObject* parent) : QObject(parent) {
    debounce_.setInterval(100);
    debounce_.setSingleShot(true);
    connect(&debounce_, &QTimer::timeout, this, [this] {
        const auto paths = documents_.keys();
        for (const auto& path : paths)
            sync(path);
    });
}

void LanguageServer::configure(const QString& root, bool enabled) {
    stop();
    root_ = normalizedPath(root);
    enabled_ = enabled;
}

void LanguageServer::open(Buffer* file) {
    const auto path = file->path;
    const bool eligible = enabled_ && !path.isEmpty() && isCpp(path) &&
                          !documents_.contains(path) &&
                          file->document.characterCount() <= 4 * 1024 * 1024;
    if (!eligible)
        return;
    auto& doc = documents_[path];
    doc.file = file;
    doc.context = trace::current();
    doc.change = connect(&file->document, &QTextDocument::contentsChange, this,
                         [this, path](int, int removed, int added) {
                             const bool changed = added || removed;
                             if (changed) {
                                 documents_[path].context = trace::current();
                                 debounce_.start();
                             }
                         });
    const bool first = !channel_;
    if (first)
        start(file);
    else
        sync(path);
}

void LanguageServer::close(const QString& path) {
    auto doc = documents_.take(path);
    disconnect(doc.change);
    const bool opened = initialized_ && doc.version > 0;
    if (opened)
        notify("textDocument/didClose", {{"textDocument", identifier(path)}});
    if (doc.file)
        doc.file->setIssues("clangd", {});
}

void LanguageServer::save(Buffer* file) {
    const bool active = initialized_ && documents_.contains(file->path);
    if (!active)
        return;
    sync(file->path);
    notify("textDocument/didSave", {{"textDocument", identifier(file->path)}});
}

void LanguageServer::start(Buffer* file) {
    const auto program = findTool("clangd");
    const bool missing = program.isEmpty();
    if (missing) {
        finish("clangd が見つかりません。設定で実行ファイルを指定してください。");
        return;
    }
    const auto root = root_.isEmpty() ? QFileInfo(file->path).absolutePath() : root_;
    QStringList args{"--log=error", "--background-index", "--enable-config=false",
                     "--limit-results=100", "-j=4"};
    const auto dir = compileDirectory(file->path, root);
    const bool database = !dir.isEmpty();
    if (database)
        args << "--compile-commands-dir=" + dir;
    auto* connection = new Protocol(this);
    channel_ = connection;
    connect(connection, &Protocol::log, this, &LanguageServer::log);
    connect(connection, &Protocol::received, this, &LanguageServer::receive);
    connect(connection, &Protocol::closed, this, [this](const QString& error) {
        finish(error.isEmpty() ? "clangd が終了しました。" : error);
    });
    connection->start(program, args, root);
    const QJsonObject params{{"processId", QCoreApplication::applicationPid()},
                             {"clientInfo", QJsonObject{{"name", "CppCode"}}},
                             {"rootUri", lsp::uri(root)},
                             {"capabilities", capabilities()}};
    call("initialize", params, [this](const QJsonValue& result, const QString& error) {
        const auto server = result.toObject().value("capabilities").toObject();
        const auto encoding = server.value("positionEncoding").toString("utf-16");
        const bool valid = error.isEmpty() && !server.isEmpty() && encoding == "utf-16";
        if (!valid) {
            finish(error.isEmpty() ? "clangd の初期化に失敗しました。" : error);
            return;
        }
        initialized_ = true;
        notify("initialized", {});
        const auto paths = documents_.keys();
        for (const auto& path : paths)
            sync(path);
        emit started();
        const auto pending = std::exchange(deferred_, {});
        for (const auto& send : pending)
            send();
    });
}

void LanguageServer::notify(const QString& method, const QJsonObject& params) {
    if (channel_)
        channel_->send({{"jsonrpc", "2.0"}, {"method", method}, {"params", params}});
}

void LanguageServer::call(const QString& method, const QJsonObject& params, Reply reply) {
    const int id = ++sequence_;
    auto span = std::make_shared<trace::Span>("clangd.request",
                                              QJsonObject{{"method", method}, {"protocolId", id}});
    requests_.insert(id, {std::move(reply), std::move(span)});
    channel_->send({{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", params}});
    QTimer::singleShot(15000, this, [this, id] {
        auto expired = requests_.take(id);
        const bool pending = bool(expired.callback);
        if (!pending)
            return;
        const trace::Scope scope(expired.span->context());
        expired.span->finish("timeout");
        notify("$/cancelRequest", {{"id", id}});
        expired.callback({}, "clangd の応答がタイムアウトしました。");
    });
}

void LanguageServer::sync(const QString& path) {
    const bool ready = initialized_ && documents_.contains(path);
    if (!ready)
        return;
    auto& doc = documents_[path];
    const auto* file = doc.file.data();
    const bool changed = file && file->path == path && file->revision() != doc.sent;
    if (!changed)
        return;
    const bool large = file->document.characterCount() > 4 * 1024 * 1024;
    if (large) {
        close(path);
        return;
    }
    const bool opening = !doc.version;
    doc.diagnostics = {};
    doc.sent = file->revision();
    doc.version = ++version_;
    const bool outsideRequest = doc.context.traceId.isEmpty();
    if (outsideRequest)
        doc.context = trace::root();
    const trace::Scope scope(doc.context);
    trace::event("clangd.sync",
                 {{"documentVersion", doc.version}, {"kind", opening ? "open" : "change"}});
    auto info = identifier(path);
    info.insert("version", doc.version);
    const auto text = file->text();
    if (opening) {
        info.insert("text", text);
        info.insert("languageId", languageId(path));
        notify("textDocument/didOpen", {{"textDocument", info}});
        return;
    }
    notify("textDocument/didChange",
           {{"textDocument", info}, {"contentChanges", QJsonArray{QJsonObject{{"text", text}}}}});
}

int LanguageServer::version(const QString& path) const {
    const auto doc = documents_.value(path);
    const bool current = doc.file && doc.file->revision() == doc.sent;
    return current ? doc.version : -1;
}

void LanguageServer::request(Buffer* file, const QString& method, int offset,
                             QJsonObject parameters, Reply reply) {
    const bool available = file && channel_ && documents_.contains(file->path);
    if (!available) {
        reply({}, "clangd を有効にして C / C++ のファイルを開いてください。");
        return;
    }
    const auto path = file->path;
    const auto revision = file->revision();
    const auto current = [this, file = QPointer(file), path, revision] {
        return file && file->path == path && file->revision() == revision &&
               documents_.value(path).file == file;
    };
    const bool pending = !initialized_;
    if (pending) {
        const bool full = deferred_.size() >= 64;
        if (full) {
            reply({}, "clangd を起動しています。");
            return;
        }
        deferred_.append(
            [this, current, file, method, offset, parameters, reply, context = trace::current()] {
                const trace::Scope scope(context);
                const bool live = current();
                if (live)
                    request(file, method, offset, parameters, reply);
            });
        return;
    }
    const bool workspaceRequest = method == "rename" || method == "codeAction";
    if (workspaceRequest) {
        const auto open = documents_.keys();
        for (const auto& other : open)
            sync(other);
    } else
        sync(path);
    const bool ready = version(path) > 0;
    if (!ready)
        return;
    const bool actions = method == "codeAction";
    if (actions) {
        const auto range = parameters["range"].toObject();
        const int first = range["start"].toObject()["line"].toInt();
        const int last = range["end"].toObject()["line"].toInt();
        QJsonArray relevant;
        const auto items = documents_.value(path).diagnostics;
        for (const auto& item : items) {
            const auto issue = item.toObject()["range"].toObject();
            const bool selected = issue["start"].toObject()["line"].toInt() <= last &&
                                  issue["end"].toObject()["line"].toInt() >= first;
            if (selected)
                relevant.append(item);
        }
        parameters["context"] = QJsonObject{{"diagnostics", relevant}};
    }
    const bool header = method == "switchSourceHeader";
    if (header)
        parameters = identifier(path);
    else
        parameters.insert("textDocument", identifier(path));
    const bool atCursor = offset >= 0;
    if (atCursor)
        parameters.insert("position", lsp::position(file->document, offset));
    const auto send = [this, method, parameters, current, reply, context = trace::current()] {
        const trace::Scope scope(context);
        const bool live = current();
        if (!live)
            return;
        call("textDocument/" + method, parameters,
             [current, reply](const QJsonValue& data, const QString& error) {
                 const bool valid = current();
                 if (valid)
                     reply(data, error);
             });
    };
    auto& document = documents_[path];
    // Before the first parse clangd can give a lexical fallback without header members.
    const bool first = method == "completion" && !document.parsed;
    if (!first) {
        send();
        return;
    }
    document.firstCompletion = send;
    QTimer::singleShot(
        1500, this, [this, path, version = document.version] { releaseCompletion(path, version); });
}

void LanguageServer::releaseCompletion(const QString& path, int version) {
    const auto it = documents_.find(path);
    const bool pending = it != documents_.end() && it->version == version && it->firstCompletion;
    if (!pending)
        return;
    auto send = std::exchange(it->firstCompletion, {});
    send();
}

void LanguageServer::publish(const QJsonObject& params) {
    const auto path = lsp::path(params.value("uri"));
    const auto doc = documents_.value(path);
    const auto version = params.value("version").toInt(doc.version);
    const bool current = doc.file && version == doc.version && doc.file->revision() == doc.sent;
    if (!current)
        return;
    const trace::Scope scope(doc.context);
    trace::event("clangd.diagnostics", {{"documentVersion", version},
                                        {"count", params.value("diagnostics").toArray().size()}});
    documents_[path].parsed = true;
    documents_[path].diagnostics = params.value("diagnostics").toArray();
    doc.file->setIssues("clangd", lsp::diagnostics(path, params.value("diagnostics").toArray()));
    releaseCompletion(path, version);
}

void LanguageServer::receive(const QJsonObject& message) {
    const auto id = message.value("id");
    const auto method = message.value("method").toString();
    const auto params = message.value("params").toObject();
    const bool response = method.isEmpty() && id.isDouble();
    if (response) {
        auto pending = requests_.take(id.toInt());
        const bool expected = bool(pending.callback);
        if (!expected)
            return;
        const trace::Scope scope(pending.span->context());
        const auto error = message.value("error").toObject().value("message").toString();
        pending.span->finish(error.isEmpty() ? "ok" : "error");
        pending.callback(message.value("result"), error);
        return;
    }
    const bool request = !id.isUndefined() && channel_;
    if (request) {
        // Never accept server-initiated edits or execution commands.
        channel_->send(
            {{"jsonrpc", "2.0"},
             {"id", id},
             {"error", QJsonObject{{"code", -32601}, {"message", "Unsupported request"}}}});
        return;
    }
    const bool issues = method == "textDocument/publishDiagnostics";
    const bool notice = method == "window/showMessage" || method == "window/logMessage";
    if (issues)
        publish(params);
    else if (notice)
        emit log(params.value("message").toString());
}

void LanguageServer::finish(const QString& error) {
    stop();
    emit failure(error);
}

void LanguageServer::stop() {
    debounce_.stop();
    const auto paths = documents_.keys();
    for (const auto& path : paths)
        close(path);
    requests_.clear();
    deferred_.clear();
    auto* old = channel_.data();
    channel_.clear();
    const bool ready = std::exchange(initialized_, false);
    if (!old)
        return;
    old->disconnect(this);
    const bool live = old->running();
    if (!live) {
        old->deleteLater();
        return;
    }
    connect(old, &Protocol::closed, old, &QObject::deleteLater);
    if (!ready) {
        old->stop();
        return;
    }
    const int id = ++sequence_;
    connect(old, &Protocol::received, old, [old, id](const QJsonObject& message) {
        const bool done = message.value("id").toInt() == id;
        if (done) {
            old->send({{"jsonrpc", "2.0"}, {"method", "exit"}});
            old->stop();
        }
    });
    old->send({{"jsonrpc", "2.0"}, {"id", id}, {"method", "shutdown"}});
    QTimer::singleShot(1000, old, &Protocol::stop);
}
} // namespace cppcode
