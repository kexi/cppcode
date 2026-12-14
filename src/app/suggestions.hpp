#pragma once

#include "services/completion.hpp"

#include <QPointer>
#include <QTreeWidget>

namespace cppcode {
class CodeEditor;
class Suggestions final : public QTreeWidget {
public:
    Suggestions(CodeEditor* editor, QList<Candidate> items);
    void showNearCursor();
    void dismiss();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void acceptCurrent();
    QPointer<CodeEditor> editor_;
    QList<Candidate> items_;
    int position_;
    int revision_;
};
} // namespace cppcode
