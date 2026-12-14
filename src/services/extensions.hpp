#pragma once
#include "core/process.hpp"

#include <QJsonObject>
#include <QPointer>

namespace cppcode {
class Buffer;
class CodeEditor;

struct ExtensionRequest {
    QString requestId;
    QString traceId;
    QString workspace;
    QString command;
    int start = 0;
    int end = 0;

    QJsonObject encode(const Buffer& file) const;
    bool accepts(const QJsonObject& response) const;
};

struct Contribution {
    QString id;
    QString title;
    QString shortcut;
    QString language;
    QString body;
    QString prefix;
};

struct Extension {
    QString id;
    QString name;
    QString version;
    QString description;
    QString directory;
    QString program;
    QString digest;
    QList<Contribution> commands;
    bool onSave = false;
    bool builtin = false;
    bool enabled = false;
};

class Extensions final : public QObject {
    Q_OBJECT
public:
    explicit Extensions(QObject* parent = nullptr);
    static QString bundledPath();
    static QString userPath();
    static Extension read(const QString& path, QString& error);
    static QString apply(Buffer* file, const QJsonObject& response, const QString& source,
                         bool allowChanges);
    void discover(const QString& bundled, const QStringList& userRoots);
    const QList<Extension>& installed() const {
        return installed_;
    }
    bool setEnabled(const QString& id, bool enabled);
    void invoke(const QString& id, const QString& command, CodeEditor* view,
                const QString& workspace);
    void saved(Buffer* file, const QString& workspace);
signals:
    void changed();
    void message(const QString& text);
    void failure(const QString& error);
    void completed(const QString& id);

private:
    void start(const Extension& extension, const QString& command, Buffer* file, int from, int to,
               const QString& workspace, bool onSave);
    void cancel();
    QList<Extension> installed_;
    QList<QPointer<Job>> jobs_;
    quint64 generation_ = 0;
};
} // namespace cppcode
