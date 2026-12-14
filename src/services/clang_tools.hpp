#pragma once
#include "core/process.hpp"

#include <QPointer>

namespace cppcode {
class Buffer;
class CodeEditor;

class ClangTools final : public QObject {
    Q_OBJECT
public:
    explicit ClangTools(QObject* parent = nullptr);
    void format(CodeEditor* view, const QString& root, bool selectionOnly = false);
    bool beforeSave(Buffer* file, const QString& path, CodeEditor* view);
    void inspect(Buffer* file, const QString& root);
    void stop();
    bool busy() const {
        return formatter_ || analyzer_;
    }

signals:
    void message(const QString& text);
    void output(const QString& text);
    void inspected(Buffer* file);
    void formatted(bool success);

private:
    Job* launchFormat(Buffer* file, CodeEditor* view, const QString& path, int firstLine,
                      int lastLine);
    QPointer<Job> formatter_;
    QPointer<Job> analyzer_;
    quint64 formatSerial_ = 0;
    quint64 inspectSerial_ = 0;
};
} // namespace cppcode
