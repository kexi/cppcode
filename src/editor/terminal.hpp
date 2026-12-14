#pragma once

#include "platform/pty.hpp"

#include <QAbstractScrollArea>
#include <deque>
#include <vterm.h>

namespace cppcode {
class Terminal final : public QAbstractScrollArea {
    Q_OBJECT
public:
    explicit Terminal(QWidget* parent = nullptr);
    ~Terminal() override;
    void start(const QString& program, const QStringList& args, const QString& directory);
    void consume(const QByteArray& output);
    void stop();
    void clear();
    bool running() const {
        return pty_.running();
    }
    QString text() const;
    QString selectedText() const;
    QSize gridSize() const {
        return {columns_, rows_};
    }
signals:
    void exited(int code);
    void failed(const QString& message);

protected:
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void inputMethodEvent(QInputMethodEvent*) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void contextMenuEvent(QContextMenuEvent*) override;
    void focusInEvent(QFocusEvent*) override;
    void focusOutEvent(QFocusEvent*) override;
    void scrollContentsBy(int, int) override;

private:
    static int pushLine(int columns, const VTermScreenCell* cells, void* user);
    static int popLine(int columns, VTermScreenCell* cells, void* user);
    static int clearLines(void* user);
    static int propertyChanged(VTermProp property, VTermValue* value, void* user);
    void updateScroll(int previous, bool atBottom);
    int historySize() const;
    int indexAt(QPoint point) const;
    QRect cursorRect() const;
    VTermScreenCell cell(int row, int column) const;
    QString range(int first, int end) const;
    void sendText(const QString& text, bool paste);
    void paste();
    void copy() const;
    void follow();
    void resizeGrid();

    Pty pty_;
    int rows_ = 24;
    int columns_ = 80;
    VTerm* vt_;
    VTermScreen* screen_;
    VTermState* state_;
    int cellWidth_{};
    int cellHeight_{};
    bool cursor_ = true;
    bool alternate_ = false;
    int anchor_ = -1;
    int end_ = -1;
    int historyCells_ = 0;
    std::deque<QVector<VTermScreenCell>> history_;
    QString preedit_;
};
} // namespace cppcode
