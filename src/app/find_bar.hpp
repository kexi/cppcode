#pragma once
#include "editor/code_editor.hpp"

#include <QFrame>
#include <QPointer>

class QHBoxLayout;
class QLabel;
class QLineEdit;
class QToolButton;
namespace cppcode {

class SearchFields final : public QWidget {
    Q_OBJECT
public:
    explicit SearchFields(const QString& prefix, bool sidebar);
    SearchQuery query() const;
    void focus(CodeEditor* view, bool withReplacement);
    QLineEdit* pattern;
    QLineEdit* replacement;
    QLabel* count;
    QHBoxLayout* first;
    QHBoxLayout* second;
signals:
    void changed();
    void submit(bool previous);
    void replace();
    void replaceAll();

private:
    QToolButton* caseSensitive_;
    QToolButton* wholeWord_;
    QToolButton* regex_;
    QToolButton* toggle_;
};

class FindBar final : public QFrame {
public:
    FindBar();
    void attach(CodeEditor* view);
    void open(bool withReplacement);
    void move(int step);
    void dismiss();

protected:
    bool eventFilter(QObject* object, QEvent* event) override;

private:
    void refresh(bool select, int anchor = -1);
    void replace(bool all);
    void select(int index);
    int index() const;
    void updateCount();
    QPointer<CodeEditor> view_;
    SearchFields* fields_;
    QVector<Match> hits_;
    QTimer debounce_;
    QMetaObject::Connection changed_;
    QMetaObject::Connection cursor_;
};
} // namespace cppcode
