#include "editor/code_editor.hpp"

#include "app/theme.hpp"

#include <QApplication>
#include <QClipboard>
#include <QInputMethodEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QScrollBar>
#include <QToolTip>

namespace cppcode {
CodeEditor::CodeEditor(Buffer* buffer, const EditorOptions& options, QWidget* parent)
    : QPlainTextEdit(parent), buffer_(buffer), gutter_(new QWidget(this)), map_(new QWidget(this)) {
    setObjectName("codeEditor");
    setAccessibleName("コードエディタ");
    setFrameStyle(QFrame::NoFrame);
    setDocument(&buffer_->document);
    setMouseTracking(true);
    setAcceptDrops(false);
    setTabChangesFocus(false);
    setCenterOnScroll(true);
    setCursorWidth(2);
    gutter_->setObjectName("gutter");
    gutter_->setCursor(Qt::PointingHandCursor);
    gutter_->installEventFilter(this);
    map_->setObjectName("minimap");
    map_->installEventFilter(this);
    map_->setCursor(Qt::PointingHandCursor);
    mapTimer_.setSingleShot(true);
    mapTimer_.setInterval(110);
    connect(&mapTimer_, &QTimer::timeout, this, [this] {
        miniMap_ = {};
        map_->update();
    });
    hoverTimer_.setInterval(480);
    hoverTimer_.setSingleShot(true);
    connect(&hoverTimer_, &QTimer::timeout, this, &CodeEditor::showHover);
    completionTimer_.setInterval(140);
    completionTimer_.setSingleShot(true);
    connect(&completionTimer_, &QTimer::timeout, this, [this] {
        const trace::Scope scope(completionOrigin_);
        const bool eligible =
            hasFocus() && !composing_ && carets_.isEmpty() && snippetStops_.isEmpty();
        if (eligible)
            emit assistRequested("completion", textCursor().position());
    });
    connect(&caretTimer_, &QTimer::timeout, this, [this] {
        cursorOn_ = !cursorOn_;
        viewport()->update();
    });
    connect(this, &QPlainTextEdit::blockCountChanged, this, &CodeEditor::updateMargins);
    connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect&, int) {
        gutter_->update();
        map_->update();
    });
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, [this] {
        restartBlink();
        updateMarks();
        hoverTimer_.stop();
        completionTimer_.stop();
        gutter_->update();
    });
    connect(this, &QPlainTextEdit::selectionChanged, this, &CodeEditor::updateMarks);
    connect(document(), &QTextDocument::contentsChange, this, [this](int, int removed, int added) {
        const bool changed = removed != 0 || added != 0;
        if (changed) {
            matches_.clear();
            scheduleMap();
        }
    });
    connect(buffer_, &Buffer::issuesChanged, this, &CodeEditor::updateIssues);
    connect(buffer_, &Buffer::breakpointsChanged, gutter_, qOverload<>(&QWidget::update));
    configure(options);
    updateIssues();
}

CodeEditor::~CodeEditor() = default;

void CodeEditor::configure(const EditorOptions& options) {
    const bool changedRenderer = options_.gpu != options.gpu;
    options_ = options;
    options_.spaces = std::clamp(options.spaces, 1, 16);
    const auto f = editorFont(std::clamp(options.fontSize, 9, 42));
    setFont(f);
    buffer_->applyFont(f, options_.spaces);
    setLineWrapMode(options.wrap ? WidgetWidth : NoWrap);
    buffer_->highlighter.rehighlight();
    rows_.clear();
    updateMargins();
    updateMarks();
    scheduleMap();
    const bool needsUpdate = isVisible() && changedRenderer;
    if (needsUpdate)
        configureRenderer();
    viewport()->update();
}

void CodeEditor::configureRenderer() {
    gpu_.reset();
    rendererDetail_ = "CPU 描画が選択されています。";
    if (options_.gpu)
        gpu_ = Canvas::create(viewport(), rendererDetail_);
    const bool enabled = gpu_ != nullptr;
    if (enabled)
        rendererDetail_ = gpu_->device();
    emit rendererChanged();
}

QString CodeEditor::renderer() const {
    return gpu_ ? "Metal 4" : "CPU";
}
QString CodeEditor::rendererDetail() const {
    return rendererDetail_;
}

void CodeEditor::showEvent(QShowEvent* event) {
    QPlainTextEdit::showEvent(event);
    configureRenderer();
    updateMargins();
    restartBlink();
}

void CodeEditor::hideEvent(QHideEvent* event) {
    caretTimer_.stop();
    completionTimer_.stop();
    hoverTimer_.stop();
    rows_.clear();
    gpu_.reset();
    QPlainTextEdit::hideEvent(event);
}

void CodeEditor::resizeEvent(QResizeEvent* event) {
    QPlainTextEdit::resizeEvent(event);
    updateMargins();
    scheduleMap();
}

void CodeEditor::focusInEvent(QFocusEvent* event) {
    QPlainTextEdit::focusInEvent(event);
    restartBlink();
    emit focused();
}

void CodeEditor::focusOutEvent(QFocusEvent* event) {
    QPlainTextEdit::focusOutEvent(event);
    hoverTimer_.stop();
    completionTimer_.stop();
    caretTimer_.stop();
    cursorOn_ = false;
    viewport()->update();
}

void CodeEditor::restartBlink() {
    cursorOn_ = true;
    caretTimer_.stop();
    const auto blink = QApplication::cursorFlashTime();
    const bool animate = hasFocus() && isVisible() && blink > 0;
    if (animate)
        caretTimer_.start(std::max(100, blink / 2));
}

void CodeEditor::inputMethodEvent(QInputMethodEvent* event) {
    composing_ = !event->preeditString().isEmpty();
    const bool commitMany =
        !carets_.isEmpty() && !event->commitString().isEmpty() && event->replacementLength() == 0;
    if (commitMany) {
        QKeyEvent input(QEvent::KeyPress, 0, Qt::NoModifier, event->commitString());
        editCarets(&input);
        QInputMethodEvent clear;
        QPlainTextEdit::inputMethodEvent(&clear);
    } else
        QPlainTextEdit::inputMethodEvent(event);
    viewport()->update();
}

void CodeEditor::select(int start, int length) {
    resetCarets();
    const int last = document()->characterCount() - 1;
    auto cursor = textCursor();
    cursor.setPosition(std::clamp(start, 0, last));
    expandFor(cursor.blockNumber());
    cursor.setPosition(std::clamp(start + length, 0, last), QTextCursor::KeepAnchor);
    expandFor(cursor.blockNumber());
    setTextCursor(cursor);
    ensureCursorVisible();
}

void CodeEditor::jump(int line, int column, int length, bool center) {
    const auto block = document()->findBlockByNumber(std::clamp(line - 1, 0, blockCount() - 1));
    select(block.position() + std::clamp(column - 1, 0, block.length() - 1), length);
    if (center)
        centerCursor();
}

void CodeEditor::replaceText(const QString& text) {
    const auto cursor = textCursor();
    const int line = cursor.blockNumber() + 1;
    const int column = cursor.positionInBlock() + 1;
    const int scroll = verticalScrollBar()->value();
    unfoldAll();
    buffer_->replaceAll(text);
    jump(line, column, 0, false);
    verticalScrollBar()->setValue(scroll);
}

void CodeEditor::setMatches(const QVector<Match>& items) {
    matches_ = items;
    updateMarks();
    map_->update();
}

void CodeEditor::setExecutionLine(int line) {
    executionLine_ = line;
    viewport()->update();
    gutter_->update();
}

void CodeEditor::updateIssues() {
    issues_.clear();
    for (const auto& issue : buffer_->issues()) {
        const bool local = issue.path == buffer_->path;
        if (local)
            issues_[issue.line].push_back(issue);
    }
    updateMarks();
    gutter_->update();
    map_->update();
}

void CodeEditor::setFold(QTextBlock start, int end, bool fold) {
    rows_.clear();
    const int last = std::min(end, blockCount() - 1);
    for (auto block = start.next(); block.isValid() && block.blockNumber() <= last;
         block = block.next()) {
        block.setVisible(!fold);
        block.setLineCount(fold ? 0 : std::max(1, block.layout()->lineCount()));
    }
    const auto lastBlock = document()->findBlockByNumber(last);
    document()->markContentsDirty(start.position(),
                                  lastBlock.position() + lastBlock.length() - start.position());
    auto* layout = qobject_cast<QPlainTextDocumentLayout*>(document()->documentLayout());
    const bool plain = layout != nullptr;
    if (plain)
        layout->requestUpdate();
    viewport()->update();
    gutter_->update();
}

void CodeEditor::toggleFold(int blockNumber) {
    const auto start = document()->findBlockByNumber(blockNumber);
    const bool valid = start.isValid() && start.next().isValid();
    if (!valid)
        return;
    const bool folded = !start.next().isVisible();
    int end = blockNumber + 1;
    if (folded) {
        auto next = start.next();
        while (next.isValid() && !next.isVisible()) {
            end = next.blockNumber();
            next = next.next();
        }
    } else {
        end = Highlighter::foldEnd(start);
        const bool empty = end <= blockNumber;
        if (empty)
            return;
        const auto line = textCursor().blockNumber();
        const bool wouldHideCursor = line > blockNumber && line <= end;
        if (wouldHideCursor)
            jump(blockNumber + 1, start.length(), 0, false);
    }
    setFold(start, end, !folded);
}

void CodeEditor::expandFor(int blockNumber) {
    auto block = document()->findBlockByNumber(blockNumber);
    const bool visible = !block.isValid() || block.isVisible();
    if (visible)
        return;
    while (block.isValid() && !block.isVisible())
        block = block.previous();
    const bool found = block.isValid();
    if (found)
        toggleFold(block.blockNumber());
}

void CodeEditor::unfoldAll() {
    for (auto block = document()->firstBlock(); block.isValid(); block = block.next()) {
        const bool hidden = !block.isVisible();
        if (hidden) {
            setFold(document()->firstBlock(), blockCount() - 1, false);
            return;
        }
    }
}

void CodeEditor::mousePressEvent(QMouseEvent* event) {
    snippetStops_.clear();
    const bool left = event->button() == Qt::LeftButton;
    const bool multi = left && event->modifiers().testFlag(Qt::AltModifier);
    const bool definition = left && event->modifiers().testFlag(Qt::ControlModifier);
    const auto at = cursorForPosition(event->pos());
    if (multi) {
        const auto found = std::find_if(carets_.begin(), carets_.end(), [&](const auto& c) {
            return c.position() == at.position();
        });
        const bool existing = found != carets_.end();
        const bool different = at.position() != textCursor().position();
        if (existing)
            carets_.erase(found);
        else if (different)
            carets_.append(at);
        emit multiCursorChanged();
        updateMarks();
        return;
    }
    resetCarets();
    if (definition) {
        setTextCursor(at);
        emit assistRequested("definition", at.position());
        return;
    }
    QPlainTextEdit::mousePressEvent(event);
}

void CodeEditor::mouseMoveEvent(QMouseEvent* event) {
    hoverPoint_ = event->pos();
    const bool idle = event->buttons() == Qt::NoButton;
    if (idle)
        hoverTimer_.start();
    QPlainTextEdit::mouseMoveEvent(event);
}

void CodeEditor::showHover() {
    const bool active = viewport()->underMouse() && isVisible();
    if (!active)
        return;
    const auto cursor = cursorForPosition(hoverPoint_);
    const auto issues = issues_.value(cursor.blockNumber() + 1);
    const bool hasIssues = !issues.isEmpty();
    if (hasIssues) {
        QStringList messages;
        for (const auto& issue : issues)
            messages << issue.message.toHtmlEscaped();
        QToolTip::showText(viewport()->mapToGlobal(hoverPoint_),
                           "<p>" + messages.join("<br>") + "</p>", this);
        return;
    }
    const bool near =
        (cursorRect(cursor).center() - hoverPoint_).manhattanLength() < fontMetrics().height();
    if (near)
        emit assistRequested("hover", cursor.position());
}

void CodeEditor::contextMenuEvent(QContextMenuEvent* event) {
    std::unique_ptr<QMenu> menu(createStandardContextMenu());
    menu->addSeparator();
    const auto add = [&](const QString& title, const QString& action) {
        menu->addAction(title, this, [this, action] { emit contextCommand(action); });
    };
    add("定義へ移動", "definition");
    add("すべての参照を検索", "references");
    add("シンボルの名前を変更", "rename");
    menu->addSeparator();
    add("ドキュメントのフォーマット", "format");
    add("clang-tidy で検査", "tidy");
    menu->exec(event->globalPos());
}
} // namespace cppcode
