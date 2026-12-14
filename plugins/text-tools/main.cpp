#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <algorithm>
#include <cstdio>

namespace {
QJsonObject run(const QJsonObject& request) {
    const auto id = request.value("command").toString();
    const auto file = request.value("document").toObject();
    const auto text = file.value("text").toString();
    const auto range = request.value("selection").toObject();
    const auto from = range.value("start").toInt();
    const auto to = range.value("end").toInt();
    QJsonObject reply{{"apiVersion", 1}, {"requestId", request.value("requestId")}};
    const bool correlated = request.value("traceId").isString();
    if (correlated)
        reply.insert("traceId", request.value("traceId"));
    const bool checking = request.value("event").toString() == "didSave";
    const bool trim = id == "trim";
    if (checking || trim) {
        QJsonArray changes;
        QJsonArray diagnostics;
        static const QRegularExpression trailing("[ \\t]+$");
        qsizetype offset = 0;
        int line = 0;
        for (const auto& value : text.split('\n')) {
            ++line;
            const auto match = trailing.match(value);
            const bool hit = match.hasMatch();
            if (hit) {
                const int start = static_cast<int>(match.capturedStart());
                changes.append(QJsonObject{{"start", static_cast<int>(offset) + start},
                                           {"end", static_cast<int>(offset + value.size())},
                                           {"text", ""}});
                diagnostics.append(QJsonObject{{"line", line},
                                               {"column", start + 1},
                                               {"length", static_cast<int>(match.capturedLength())},
                                               {"severity", "info"},
                                               {"message", "行末の空白"}});
            }
            offset += value.size() + 1;
            const bool limit = changes.size() >= 2000;
            if (limit)
                break;
        }
        if (checking)
            reply["diagnostics"] = diagnostics;
        else {
            reply["edits"] = changes;
            reply["message"] = QString("%1 行の行末を整形しました。").arg(changes.size());
        }
        return reply;
    }
    const bool empty = from == to;
    const auto selection = empty ? text : text.mid(from, to - from);
    const bool stats = id == "stats";
    if (stats) {
        reply["message"] = QString("%1 行 / %2 文字 / %3 バイト")
                               .arg(selection.count('\n') + 1)
                               .arg(selection.toUcs4().size())
                               .arg(selection.toUtf8().size());
        return reply;
    }
    if (empty) {
        reply["message"] = "変換するテキストを選択してください。";
        return reply;
    }
    const bool sort = id == "sort";
    QString replacement;
    if (sort) {
        auto lines = selection.split('\n');
        const bool newline = selection.endsWith('\n');
        if (newline)
            lines.removeLast();
        std::stable_sort(lines.begin(), lines.end());
        replacement = lines.join('\n');
        if (newline)
            replacement += '\n';
    } else
        replacement = id == "upper" ? selection.toUpper() : selection.toLower();
    reply["edits"] = QJsonArray{QJsonObject{{"start", from}, {"end", to}, {"text", replacement}}};
    return reply;
}
} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QFile input;
    QFile output;
    const bool ready =
        input.open(stdin, QIODevice::ReadOnly) && output.open(stdout, QIODevice::WriteOnly);
    if (!ready)
        return 1;
    const auto request = QJsonDocument::fromJson(input.readAll()).object();
    const bool valid =
        request.value("apiVersion").toInt() == 1 && request.value("requestId").isString();
    if (!valid)
        return 2;
    const auto data = QJsonDocument(run(request)).toJson(QJsonDocument::Compact);
    return output.write(data) == data.size() && output.flush() ? 0 : 3;
}
