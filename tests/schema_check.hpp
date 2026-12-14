#pragma once

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>

namespace cppcode::test {
inline QString validateSchema(const QString& kind, const QList<QJsonObject>& records) {
    const auto program = QStandardPaths::findExecutable("check-jsonschema");
    const auto file = QDir(CPPCODE_SCHEMA_DIR).absoluteFilePath(kind + ".schema.json");
    const bool missing = program.isEmpty() || !QFile::exists(file) || records.isEmpty();
    if (missing)
        return "Missing schema, records or check-jsonschema: " + kind;
    QTemporaryDir directory;
    QStringList files;
    for (const auto& record : records) {
        QFile instance(directory.filePath(QString::number(files.size()) + ".json"));
        const auto bytes = QJsonDocument(record).toJson(QJsonDocument::Compact);
        const bool ready =
            instance.open(QIODevice::WriteOnly) && instance.write(bytes) == bytes.size();
        if (!ready)
            return "Cannot write JSON fixture";
        files << instance.fileName();
    }
    QProcess check;
    check.setProcessChannelMode(QProcess::MergedChannels);
    check.start(program, QStringList{"--schemafile", file} + files);
    const bool passed = check.waitForFinished(15000) &&
                        check.exitStatus() == QProcess::NormalExit && check.exitCode() == 0;
    return passed ? QString{} : "Schema validation failed: " + QString::fromUtf8(check.readAll());
}
} // namespace cppcode::test
