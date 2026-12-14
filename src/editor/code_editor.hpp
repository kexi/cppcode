#pragma once
#include "core/search.hpp"
#include "editor/buffer.hpp"
#include "platform/canvas.hpp"

#include <QCache>
#include <QPlainTextEdit>
#include <QTimer>
#include <functional>

namespace cppcode {
struct EditorOptions {
    int fontSize = 15;
    int spaces = 4;
    bool wrap = false;
    bool miniMap = true;
    bool lineNumbers = true;
    bool autoPairs = true;
    bool gpu = true;
};

class CodeEditor final : public QPlainTextEdit {
    Q_OBJECT
public:
    explicit CodeEditor(Buffer* buffer, const EditorOptions& options = {},
                        QWidget* parent = nullptr);
    ~CodeEditor() override;
    Buffer* buffer() const {
        return buffer_;
    }
    void configure(const EditorOptions& options);
    void jump(int line, int column = 1, int length = 0, bool center = true);
    void select(int start, int length);
    void setMatches(const QVector<Match>& items);
    void setExecutionLine(int line);
    void toggleFold(int blockNumber);
    void unfoldAll();
    void toggleComment();
    void duplicateLines();
    void moveLines(int delta);
    void deleteLines();
    void addOccurrence(bool all = false);
    void resetCarets();
    int caretCount() const;
    void indent(bool outdent);
    void insertSnippet(const QString& body);
    bool insertCompletion(Match insertion, QVector<Match> additional, bool snippet);
    QString word() const;
    QString prefix() const;
    QString renderer() const;
    QString rendererDetail() const;
    Scene compose();
    void replaceText(const QString& text);
signals:
    void focused();
    void rendererChanged();
    void assistRequested(const QString& method, int position);
    void completionCancelled();
    void contextCommand(const QString& id);
    void multiCursorChanged();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void inputMethodEvent(QInputMethodEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    using Formats = QList<QTextLayout::FormatRange>;
    struct Row {
        quint64 generation;
        int revision;
        QSize size;
        qreal scale;
        qreal x;
        Formats formats;
        QImage image;
    };
    void updateMargins();
    void drawGutter();
    void drawMap();
    void setMapPosition(int y);
    void scheduleMap();
    void restartBlink();
    void configureRenderer();
    void updateMarks();
    void updateIssues();
    void setFold(QTextBlock start, int end, bool fold);
    void expandFor(int blockNumber);
    int blockAtY(int y) const;
    QRectF bounds(const QTextBlock& block) const;
    Formats rowFormats(const QTextBlock& block) const;
    QImage rowImage(const QTextBlock& block, QRectF location, qreal scale, int width);
    bool handlePairs(QKeyEvent* event);
    bool editCarets(QKeyEvent* event);
    void selectStop(int index);
    bool advanceSnippet(bool backward);
    void newline();
    void selectLines(QTextCursor& cursor) const;
    void changeLines(const std::function<void(QStringList&)>& edit);
    void showHover();
    Buffer* buffer_;
    EditorOptions options_;
    QWidget* gutter_;
    QWidget* map_;
    QImage miniMap_;
    QTimer mapTimer_;
    QTimer caretTimer_;
    QTimer hoverTimer_;
    QTimer completionTimer_;
    trace::Context completionOrigin_;
    QPoint hoverPoint_;
    bool composing_ = false;
    bool cursorOn_ = true;
    int executionLine_ = -1;
    QList<QTextCursor> carets_;
    QList<QPair<QTextCursor, QTextCursor>> snippetStops_;
    int snippetIndex_ = 0;
    QVector<Match> matches_;
    QHash<int, QVector<Diagnostic>> issues_;
    QHash<int, Formats> marks_;
    QCache<int, Row> rows_{32768};
    std::unique_ptr<Canvas> gpu_;
    QString rendererDetail_;
};
} // namespace cppcode
