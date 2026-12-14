#include "editor/terminal.hpp"

#include "app/theme.hpp"

#include <QPainter>
#include <QScrollBar>
#include <cmath>

namespace cppcode {
namespace {
QString glyph(const VTermScreenCell& cell) {
    const bool continuation = cell.chars[0] == UINT32_MAX;
    if (continuation)
        return {};
    QString result;
    for (const auto code : cell.chars) {
        const bool end = code == 0;
        if (end)
            break;
        result += QChar::fromUcs4(code);
    }
    return result.isEmpty() || cell.attrs.conceal ? QString(" ") : result;
}
QColor color(VTermScreen* screen, VTermColor value) {
    const bool foreground = VTERM_COLOR_IS_DEFAULT_FG(&value);
    const bool background = VTERM_COLOR_IS_DEFAULT_BG(&value);
    if (foreground)
        return colors().text;
    if (background)
        return colors().base;
    vterm_screen_convert_color_to_rgb(screen, &value);
    return {value.rgb.red, value.rgb.green, value.rgb.blue};
}
} // namespace

Terminal::Terminal(QWidget* parent)
    : QAbstractScrollArea(parent), vt_(vterm_new(rows_, columns_)),
      screen_(vterm_obtain_screen(vt_)), state_(vterm_obtain_state(vt_)) {
    setObjectName("terminalScreen");
    setAccessibleName("統合ターミナル");
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_InputMethodEnabled);
    setFrameShape(QFrame::NoFrame);
    setFont(editorFont(14));
    viewport()->setCursor(Qt::IBeamCursor);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    cellWidth_ = std::max(1, qCeil(QFontMetricsF(font()).horizontalAdvance('M')));
    cellHeight_ = std::max(1, qCeil(QFontMetricsF(font()).height()) + 2);
    vterm_set_utf8(vt_, 1);
    vterm_output_set_callback(
        vt_,
        [](const char* bytes, size_t count, void* user) {
            static_cast<Terminal*>(user)->pty_.send(QByteArray(bytes, count));
        },
        this);
    static const VTermScreenCallbacks callbacks = [] {
        VTermScreenCallbacks table{};
        table.settermprop = propertyChanged;
        table.sb_pushline = pushLine;
        table.sb_popline = popLine;
        table.sb_clear = clearLines;
        return table;
    }();
    vterm_screen_set_callbacks(screen_, &callbacks, this);
    vterm_screen_enable_altscreen(screen_, 1);
    vterm_state_set_bold_highbright(state_, 1);
    vterm_screen_reset(screen_, 1);
    connect(&pty_, &Pty::output, this, &Terminal::consume);
    connect(&pty_, &Pty::failed, this, &Terminal::failed);
    connect(&pty_, &Pty::exited, this, [this](int code) {
        cursor_ = false;
        viewport()->update();
        emit exited(code);
    });
}
Terminal::~Terminal() {
    pty_.disconnect(this);
    vterm_free(vt_);
}
void Terminal::start(const QString& program, const QStringList& args, const QString& directory) {
    const bool active = running();
    if (active)
        return;
    resizeGrid();
    clear();
    pty_.start(program, args, directory, rows_, columns_);
}
void Terminal::stop() {
    pty_.stop();
}
void Terminal::clear() {
    anchor_ = end_ = -1;
    clearLines(this);
    vterm_screen_reset(screen_, 1);
    updateScroll(0, true);
}
int Terminal::pushLine(int columns, const VTermScreenCell* cells, void* user) {
    auto& self = *static_cast<Terminal*>(user);
    self.history_.emplace_back(cells, cells + columns);
    self.historyCells_ += columns;
    while (self.history_.size() > 4000 || self.historyCells_ > 400000) {
        self.historyCells_ -= self.history_.front().size();
        self.history_.pop_front();
        self.anchor_ = self.end_ = -1;
    }
    return 1;
}
int Terminal::popLine(int columns, VTermScreenCell* cells, void* user) {
    auto& self = *static_cast<Terminal*>(user);
    const bool empty = self.history_.empty();
    if (empty)
        return 0;
    const auto& row = self.history_.back();
    const auto count = std::min<int>(columns, row.size());
    std::copy_n(row.cbegin(), count, cells);
    for (int col = count; col < columns; ++col) {
        cells[col] = {};
        cells[col].width = 1;
        vterm_state_get_default_colors(self.state_, &cells[col].fg, &cells[col].bg);
    }
    self.historyCells_ -= row.size();
    self.history_.pop_back();
    return 1;
}
int Terminal::clearLines(void* user) {
    auto& self = *static_cast<Terminal*>(user);
    self.history_.clear();
    self.historyCells_ = 0;
    self.anchor_ = self.end_ = -1;
    return 1;
}
int Terminal::propertyChanged(VTermProp prop, VTermValue* value, void* user) {
    auto& self = *static_cast<Terminal*>(user);
    const bool cursor = prop == VTERM_PROP_CURSORVISIBLE;
    const bool alternate = prop == VTERM_PROP_ALTSCREEN;
    if (cursor)
        self.cursor_ = value->boolean;
    if (alternate) {
        self.alternate_ = value->boolean;
        self.anchor_ = self.end_ = -1;
    }
    return 1;
}
int Terminal::historySize() const {
    return alternate_ ? 0 : static_cast<int>(history_.size());
}
void Terminal::updateScroll(int previous, bool atBottom) {
    auto* scroll = verticalScrollBar();
    scroll->setRange(0, historySize());
    scroll->setPageStep(rows_);
    scroll->setValue(atBottom ? scroll->maximum() : previous);
    viewport()->update();
}
void Terminal::consume(const QByteArray& bytes) {
    auto* scroll = verticalScrollBar();
    const int previous = scroll->value();
    const bool atBottom = previous == scroll->maximum();
    qsizetype pos = 0;
    while (pos < bytes.size()) {
        const auto count = vterm_input_write(vt_, bytes.constData() + pos, bytes.size() - pos);
        const bool stalled = count == 0;
        if (stalled)
            break;
        pos += count;
    }
    vterm_screen_flush_damage(screen_);
    updateScroll(previous, atBottom);
}
void Terminal::resizeGrid() {
    const int rows = std::clamp((viewport()->height() - 8) / cellHeight_, 2, 500);
    const int columns = std::clamp((viewport()->width() - 16) / cellWidth_, 4, 1000);
    const bool same = columns == columns_ && rows == rows_;
    if (same)
        return;
    anchor_ = end_ = -1;
    rows_ = rows;
    columns_ = columns;
    vterm_set_size(vt_, rows_, columns_);
    pty_.resize(rows_, columns_);
    updateScroll(0, true);
}
void Terminal::resizeEvent(QResizeEvent* event) {
    QAbstractScrollArea::resizeEvent(event);
    resizeGrid();
}
void Terminal::scrollContentsBy(int, int) {
    viewport()->update();
}
VTermScreenCell Terminal::cell(int row, int col) const {
    const int offset = row - historySize();
    const bool inHistory = offset < 0;
    if (inHistory)
        return history_[row].value(col);
    VTermScreenCell result{};
    vterm_screen_get_cell(screen_, {offset, col}, &result);
    return result;
}
QString Terminal::range(int first, int end) const {
    QString result;
    const int limit = std::min(end, (historySize() + rows_) * columns_);
    for (int start = std::max(0, first); start < limit;) {
        const int row = start / columns_;
        const int until = std::min(limit, (row + 1) * columns_);
        QString line;
        while (start < until) {
            line += glyph(cell(row, start % columns_));
            ++start;
        }
        while (line.endsWith(' '))
            line.chop(1);
        result += line;
        const bool more = start < limit;
        if (more)
            result += '\n';
    }
    return result;
}
QString Terminal::text() const {
    return range(0, (historySize() + rows_) * columns_);
}
QString Terminal::selectedText() const {
    const bool selected = anchor_ >= 0 && end_ >= 0;
    if (!selected)
        return {};
    return range(std::min(anchor_, end_), std::max(anchor_, end_) + 1);
}
QRect Terminal::cursorRect() const {
    VTermPos cursor;
    vterm_state_get_cursorpos(state_, &cursor);
    const int line = cursor.row + historySize() - verticalScrollBar()->value();
    return {8 + cursor.col * cellWidth_, 4 + line * cellHeight_, cellWidth_, cellHeight_};
}
void Terminal::paintEvent(QPaintEvent*) {
    QPainter painter(viewport());
    painter.fillRect(viewport()->rect(), colors().base);
    const int first = verticalScrollBar()->value();
    const int baseline = (cellHeight_ - fontMetrics().height()) / 2 + fontMetrics().ascent();
    for (int y = 0; y < rows_; ++y) {
        const int row = first + y;
        for (int x = 0; x < columns_; ++x) {
            const auto c = cell(row, x);
            const bool skip = c.chars[0] == UINT32_MAX || c.width == 0;
            if (skip)
                continue;
            auto bg = color(screen_, c.bg);
            auto fg = color(screen_, c.fg);
            if (c.attrs.reverse)
                std::swap(bg, fg);
            const int at = row * columns_ + x;
            const bool selected =
                at <= std::max(anchor_, end_) && at + c.width > std::min(anchor_, end_);
            const QRect rect(8 + x * cellWidth_, 4 + y * cellHeight_, c.width * cellWidth_,
                             cellHeight_);
            const bool paintBackground = selected || bg != colors().base;
            if (paintBackground)
                painter.fillRect(rect, selected ? colors().selection : bg);
            const bool empty = c.chars[0] == 0 || c.attrs.conceal;
            if (empty)
                continue;
            auto style = font();
            style.setBold(c.attrs.bold);
            style.setItalic(c.attrs.italic);
            style.setUnderline(c.attrs.underline);
            style.setStrikeOut(c.attrs.strike);
            painter.setFont(style);
            painter.setPen(selected ? colors().text : fg);
            painter.drawText(rect.left(), rect.top() + baseline, glyph(c));
        }
    }
    const bool showCursor = cursor_ && hasFocus() && anchor_ < 0;
    if (showCursor) {
        const auto rect = cursorRect();
        painter.fillRect(rect.left(), rect.top(), 2, rect.height(), colors().accent);
        painter.setFont(font());
        painter.setPen(colors().accent);
        painter.drawText(rect.left() + 2, rect.top() + baseline, preedit_);
    }
}
} // namespace cppcode
