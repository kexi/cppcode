#include "core/files.hpp"
#include "services/build.hpp"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>

namespace cppcode {
namespace {
QJsonObject readReply(const QDir& dir, const QString& filename) {
    const bool valid =
        filename.endsWith(".json") && !filename.contains('/') && !filename.contains(QChar::Null);
    if (!valid)
        return {};
    QFile file(dir.filePath(filename));
    const QFileInfo info(file);
    const bool readable = info.isFile() && !info.isSymLink() && info.size() <= 16 * 1024 * 1024 &&
                          file.open(QIODevice::ReadOnly);
    return readable ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject{};
}
} // namespace

QList<Target> executableTargets(const QString& directory) {
    const QDir build(directory);
    const QDir reply(build.filePath(".cmake/api/v1/reply"));
    const auto index =
        reply.entryList({"index-*.json"}, QDir::Files, QDir::Name | QDir::Reversed).value(0);
    const auto data = readReply(reply, index)["reply"].toObject()["codemodel-v2"].toObject();
    const auto model = readReply(reply, data["jsonFile"].toString());
    const auto configurations = model["configurations"].toArray();
    const bool missing = configurations.isEmpty();
    if (missing)
        return {};
    auto config = configurations.first().toObject();
    for (const auto& value : configurations) {
        const auto item = value.toObject();
        const bool debug = item["name"].toString().compare("Debug", Qt::CaseInsensitive) == 0;
        if (debug)
            config = item;
    }
    QList<Target> targets;
    const auto entries = config["targets"].toArray();
    for (const auto& entry : entries) {
        const auto details = readReply(reply, entry.toObject()["jsonFile"].toString());
        const auto artifacts = details["artifacts"].toArray();
        const auto name = details["name"].toString();
        const bool runnable = details["type"] == "EXECUTABLE" && !name.isEmpty() &&
                              !name.startsWith('-') && !artifacts.isEmpty();
        if (!runnable)
            continue;
        const auto path = artifacts.first().toObject()["path"].toString();
        const bool valid = !path.isEmpty() && !path.contains(QChar::Null);
        if (valid)
            targets.append({name, normalizedPath(build.absoluteFilePath(path))});
    }
    return targets;
}
} // namespace cppcode
