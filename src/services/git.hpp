#pragma once

#include "core/process.hpp"

#include <QPointer>

namespace cppcode {
struct GitChange {
    QString path;
    QString original;
    QChar code;
    bool staged = false;
    bool conflicted = false;
    bool operator==(const GitChange&) const = default;
};

struct GitStatus {
    QString branch;
    QString head;
    QString upstream;
    QString divergence;
    QList<GitChange> changes;
    bool initial = false;
    bool valid = false;
};

GitStatus parseGitStatus(const QByteArray& data);

class GitRepository final : public QObject {
    Q_OBJECT
public:
    explicit GitRepository(QObject* parent = nullptr);
    void setFolder(const QString& folder);
    void refresh();
    void preview(const GitChange& file);
    void stage(const GitChange& file);
    void unstage(const GitChange& file);
    void commit(const QString& message);
    const GitStatus& status() const {
        return status_;
    }
    const QString& root() const {
        return root_;
    }
    bool updating() const {
        return busy_;
    }
    bool busy() const {
        return busy_ || !preview_.isNull();
    }

signals:
    void changed();
    void busyChanged();
    void failure(const QString& reason);
    void diffReady(const QString& file, const QString& patch);
    void committed(const QString& result);

private:
    void readStatus(quint64 generation);
    void write(const QStringList& args, const QString& message = {});
    void finish(const QString& problem = {});
    void stopPreview();
    void begin();

    QString root_;
    GitStatus status_;
    quint64 generation_ = 0;
    quint64 diffSequence_ = 0;
    bool busy_ = false;
    bool pending_ = false;
    QPointer<Job> preview_;
};
} // namespace cppcode
