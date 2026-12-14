#include "app/theme.hpp"
#include "editor/code_editor.hpp"

#include <QAbstractTextDocumentLayout>
#include <QCoreApplication>
#include <QPaintEvent>
#include <QPainter>
#include <QScrollBar>

namespace cppcode {
namespace {
QColor translucent(QColor color, int alpha) {
    color.setAlpha(alpha);
    return color;
}

QColor issueColor(Severity severity) {
    const auto& c = colors();
    return severity == Severity::Error ? c.red : severity == Severity::Warning ? c.yellow : c.blue;
}

QRect pixelRect(QRectF rect, qreal scale) {
    return {qRound(rect.x() * scale), qRound(rect.y() * scale), qRound(rect.width() * scale),
            qRound(rect.height() * scale)};
}
} // namespace

QRectF CodeEditor::bounds(const QTextBlock& block) const {
    return blockBoundingGeometry(block).translated(contentOffset());
}

void CodeEditor::updateMargins() {
    const int digits = std::max(2, static_cast<int>(QString::number(blockCount()).size()));
    const int left = options_.lineNumbers ? 48 + digits * fontMetrics().horizontalAdvance('9') : 38;
    const int right = options_.miniMap && width() >= 510 ? std::clamp(width() / 10, 68, 126) : 0;
    const QMargins margins(left, 0, right, 0);
    const bool changed = viewportMargins() != margins;
    if (changed)
        setViewportMargins(margins);
    const auto area = viewport()->geometry();
    gutter_->setGeometry(area.x() - left, area.y(), left, area.height());
    map_->setGeometry(area.right() + 1, area.y(), right, area.height());
    map_->setVisible(right > 0);
}

int CodeEditor::blockAtY(int y) const {
    return cursorForPosition({0, y}).blockNumber();
}

bool CodeEditor::eventFilter(QObject* watched, QEvent* event) {
    const bool isGutter = watched == gutter_;
    const bool isMap = watched == map_;
    const bool side = isGutter || isMap;
    if (!side)
        return QPlainTextEdit::eventFilter(watched, event);
    const bool paint = event->type() == QEvent::Paint;
    if (paint) {
        if (isGutter)
            drawGutter();
        else
            drawMap();
        return true;
    }
    const bool press = event->type() == QEvent::MouseButtonPress;
    const bool move = event->type() == QEvent::MouseMove;
    const bool mouse = press || move;
    if (mouse) {
        const auto* e = static_cast<QMouseEvent*>(event);
        const bool drag = e->buttons().testFlag(Qt::LeftButton);
        if (!drag)
            return false;
        const auto pt = e->position().toPoint();
        if (isMap) {
            setMapPosition(pt.y());
            return true;
        }
        const auto line = blockAtY(pt.y());
        const bool breakpoint = press && pt.x() < 18;
        const bool fold = press && pt.x() > gutter_->width() - 18;
        if (breakpoint)
            buffer_->toggleBreakpoint(line + 1);
        else if (fold)
            toggleFold(line);
        else if (press) {
            const auto block = document()->findBlockByNumber(line);
            select(block.position(), block.length());
        }
        setFocus();
        return true;
    }
    const bool wheel = event->type() == QEvent::Wheel;
    if (wheel)
        return QCoreApplication::sendEvent(verticalScrollBar(), event);
    return false;
}

void CodeEditor::drawGutter() {
    QPainter painter(gutter_);
    const auto& c = colors();
    painter.fillRect(gutter_->rect(), c.base);
    auto font = this->font();
    font.setPixelSize(std::max(10, font.pixelSize() - 2));
    painter.setFont(font);
    painter.setRenderHint(QPainter::Antialiasing);
    const int w = gutter_->width();
    const auto stops = buffer_->breakpoints();
    const int focus = textCursor().blockNumber();
    for (auto b = firstVisibleBlock(); b.isValid(); b = b.next()) {
        const bool hidden = !b.isVisible();
        if (hidden)
            continue;
        const auto rect = bounds(b);
        const bool done = rect.y() >= gutter_->height();
        if (done)
            break;
        const auto line = b.blockNumber() + 1;
        const int h = fontMetrics().height();
        const int y = qRound(rect.y());
        const int center = y + h / 2;
        const bool active = focus == b.blockNumber();
        const bool running = line == executionLine_;
        const bool stopped = stops.contains(line);
        const bool problem = issues_.contains(line);
        if (running) {
            painter.setBrush(c.yellow);
            painter.setPen(Qt::NoPen);
            painter.drawPolygon(QPolygon{{4, center - 6}, {15, center}, {4, center + 6}});
        } else if (stopped) {
            painter.setBrush(c.red);
            painter.setPen(Qt::NoPen);
            painter.drawEllipse(QPoint(10, center), 5, 5);
        } else if (problem) {
            painter.fillRect(7, center - 5, 3, 10,
                             issueColor(issues_.value(line).front().severity));
        }
        if (options_.lineNumbers) {
            painter.setPen(active ? c.text : c.faint);
            painter.drawText(QRect(18, y, w - 39, h), Qt::AlignRight | Qt::AlignVCenter,
                             QString::number(line));
        }
        const bool folded = b.next().isValid() && !b.next().isVisible();
        const auto* info = Highlighter::info(b);
        const bool expandable = folded || (info && info->foldStart >= 0);
        if (expandable) {
            const int x = w - 9;
            painter.setPen(
                QPen(folded ? c.accent : c.faint, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            const QPolygon chevron =
                folded ? QPolygon{{x - 2, center - 4}, {x + 2, center}, {x - 2, center + 4}}
                       : QPolygon{{x - 4, center - 2}, {x, center + 2}, {x + 4, center - 2}};
            painter.drawPolyline(chevron);
        }
    }
}

void CodeEditor::scheduleMap() {
    const bool needed = options_.miniMap && !mapTimer_.isActive();
    if (needed)
        mapTimer_.start();
}

void CodeEditor::drawMap() {
    QPainter painter(map_);
    const auto& c = colors();
    const int w = map_->width();
    const int h = map_->height();
    const bool valid = w > 5 && h > 0;
    if (!valid)
        return;
    const int count = std::max(1, blockCount());
    const qreal dy = std::min(3.0, static_cast<qreal>(h) / count);
    const bool rebuild = miniMap_.size() != QSize(w, h);
    if (rebuild) {
        miniMap_ = QImage(w, h, QImage::Format_ARGB32_Premultiplied);
        miniMap_.fill(c.base);
        QPainter mini(&miniMap_);
        const int stride = std::max(1, count / h);
        for (int i = 0; i < count; i += stride) {
            const auto block = document()->findBlockByNumber(i);
            const auto text = block.text().left(130);
            const int y = qFloor(i * dy);
            const int height = dy >= 3 ? 2 : 1;
            const auto ranges = block.layout()->formats();
            int index = 0;
            for (int j = 0; j < text.size() && j + 5 < w; ++j) {
                const bool space = text.at(j).isSpace();
                if (space)
                    continue;
                while (index < ranges.size() &&
                       ranges.at(index).start + ranges.at(index).length <= j)
                    ++index;
                const bool styled = index < ranges.size() && ranges.at(index).start <= j;
                const auto color = styled ? ranges.at(index).format.foreground().color() : c.muted;
                mini.fillRect(j + 5, y, 1, height, translucent(color, 145));
            }
        }
    }
    painter.drawImage(0, 0, miniMap_);
    const int first = firstVisibleBlock().blockNumber();
    const int last = blockAtY(viewport()->height() - 1);
    const int y = qFloor(first * dy);
    const int height = std::max(6, qCeil((last - first + 1) * dy));
    painter.fillRect(0, y, w, height, translucent(c.muted, 32));
    painter.fillRect(0, y, 2, height, translucent(c.muted, 95));
    for (auto i = issues_.cbegin(); i != issues_.cend(); ++i) {
        painter.fillRect(w - 4, qFloor((i.key() - 1) * dy), 4, 3,
                         issueColor(i.value().front().severity));
    }
    painter.fillRect(0, qFloor(textCursor().blockNumber() * dy), w, 1, translucent(c.accent, 150));
}

void CodeEditor::setMapPosition(int y) {
    const qreal dy = std::min(3.0, static_cast<qreal>(map_->height()) / std::max(1, blockCount()));
    const int line = std::clamp(qFloor(y / std::max(dy, 0.0001)), 0, blockCount() - 1);
    const int top =
        document()->findBlockByNumber(line).firstLineNumber() - verticalScrollBar()->pageStep() / 2;
    verticalScrollBar()->setValue(std::max(0, top));
}

void CodeEditor::updateMarks() {
    marks_.clear();
    const auto& c = colors();
    const auto mark = [this](int pos, int length, QTextCharFormat format) {
        auto block = document()->findBlock(pos);
        const auto end = pos + length;
        for (; block.isValid() && block.position() < end; block = block.next()) {
            const int start = std::max(0, pos - block.position());
            const int size = std::min(end - block.position(), block.length()) - start;
            marks_[block.blockNumber()].append({start, size, format});
        }
    };
    QTextCharFormat highlight;
    highlight.setBackground(translucent(c.yellow, 80));
    for (const auto& match : matches_)
        mark(match.start, match.length, highlight);
    for (auto it = issues_.cbegin(); it != issues_.cend(); ++it) {
        const auto block = document()->findBlockByNumber(it.key() - 1);
        const bool valid = block.isValid();
        if (!valid)
            continue;
        for (const auto& issue : it.value()) {
            const auto start = std::clamp(issue.column - 1, 0, block.length() - 1);
            QTextCharFormat squiggle;
            squiggle.setUnderlineStyle(QTextCharFormat::WaveUnderline);
            squiggle.setUnderlineColor(issueColor(issue.severity));
            mark(block.position() + start,
                 std::min(std::max(1, issue.length), block.length() - start), squiggle);
        }
    }
    const auto cursor = textCursor();
    const bool empty = !cursor.hasSelection();
    if (empty) {
        const auto block = cursor.block();
        for (int offset : {cursor.positionInBlock() - 1, cursor.positionInBlock()}) {
            const int target = Highlighter::partner(block, offset);
            const bool paired = target >= 0;
            if (!paired)
                continue;
            QTextCharFormat pair;
            pair.setBackground(translucent(c.accent, 65));
            pair.setForeground(c.accent);
            mark(block.position() + offset, 1, pair);
            mark(target, 1, pair);
            break;
        }
    }
    QTextCharFormat secondary;
    secondary.setBackground(c.selection);
    for (const auto& caret : carets_)
        mark(caret.selectionStart(), caret.selectionEnd() - caret.selectionStart(), secondary);
    viewport()->update();
}

CodeEditor::Formats CodeEditor::rowFormats(const QTextBlock& block) const {
    auto formats = marks_.value(block.blockNumber());
    const auto cursor = textCursor();
    const auto start = std::max(block.position(), cursor.selectionStart());
    const auto end = std::min(block.position() + block.length(), cursor.selectionEnd());
    const bool selected = start < end;
    if (selected) {
        QTextCharFormat highlight;
        highlight.setBackground(colors().selection);
        highlight.setForeground(colors().text);
        formats.push_back({start - block.position(), end - start, highlight});
    }
    return formats;
}

QImage CodeEditor::rowImage(const QTextBlock& block, QRectF location, qreal scale, int width) {
    const QSize size(width, qCeil(location.height() * scale));
    const auto* data = Highlighter::info(block);
    const auto generation = data ? data->generation : 0;
    const int key = block.blockNumber();
    const auto ranges = rowFormats(block);
    const auto* existing = rows_.object(key);
    const bool hit = existing && existing->generation == generation &&
                     existing->revision == block.revision() && existing->size == size &&
                     existing->x == location.x() && existing->scale == scale &&
                     existing->formats == ranges;
    if (hit)
        return existing->image;
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.scale(scale, scale);
    painter.setPen(colors().text);
    painter.setFont(font());
    const QRectF clip(0, 0, width / scale, location.height());
    block.layout()->draw(&painter, QPointF(location.x(), 0), ranges, clip);
    const bool folded = block.next().isValid() && !block.next().isVisible();
    if (folded) {
        painter.setPen(colors().accent);
        painter.drawText(
            QPointF(location.x() + block.layout()->maximumWidth() + 12, fontMetrics().ascent()),
            " … ");
    }
    painter.end();
    const int cost = static_cast<int>(image.sizeInBytes() / 1024 + 1);
    rows_.insert(
        key, new Row{generation, block.revision(), size, scale, location.x(), ranges, image}, cost);
    return image;
}

Scene CodeEditor::compose() {
    const qreal scale = viewport()->devicePixelRatioF();
    const auto& c = colors();
    Scene scene{viewport()->size() * scale, c.base, {}};
    const auto cursor = textCursor();
    const auto unit = QFontMetricsF(font()).horizontalAdvance(' ');
    const int width = scene.size.width();
    for (auto block = firstVisibleBlock(); block.isValid(); block = block.next()) {
        const bool hidden = !block.isVisible();
        if (hidden)
            continue;
        const auto rect = bounds(block);
        const auto top = qRound(rect.top() * scale);
        const int height = qCeil(rect.height() * scale);
        const bool finished = top >= scene.size.height();
        if (finished)
            break;
        const bool large = height > scene.size.height() * 3 || qint64(height) * width > 16000000;
        if (large)
            return {};
        const bool current = cursor.block() == block && !cursor.hasSelection();
        const bool running = block.blockNumber() + 1 == executionLine_;
        if (current || running)
            scene.fill({0, top, width, height},
                       translucent(running ? c.yellow : c.muted, running ? 45 : 15));
        const auto text = block.text();
        int indent = 0;
        for (const auto ch : text) {
            const bool tab = ch == '\t';
            const bool space = ch == ' ';
            if (tab)
                indent += options_.spaces - indent % options_.spaces;
            else if (space)
                ++indent;
            else
                break;
            const bool cap = indent >= 160;
            if (cap)
                break;
        }
        for (int i = 0; i + options_.spaces <= indent; i += options_.spaces) {
            const auto x = qRound((rect.x() + document()->documentMargin() + unit * i) * scale);
            scene.fill({x, top, 1, height}, translucent(c.faint, 62));
        }
        scene.tile({0, top}, rowImage(block, rect, scale, width));
    }
    const bool drawCarets = cursorOn_ && hasFocus() && !isReadOnly();
    if (drawCarets) {
        scene.fill(pixelRect(cursorRect(), scale), c.accent);
        for (const auto& caret : carets_)
            scene.fill(pixelRect(cursorRect(caret), scale), c.accent);
    }
    return scene;
}

void CodeEditor::paintEvent(QPaintEvent* event) {
    // Native preedit draws the platform IME's marked text, clause selection and caret.
    const auto scene = composing_ ? Scene{} : compose();
    const bool native = scene.size.isEmpty();
    if (native) {
        if (gpu_)
            gpu_->hide();
        QPlainTextEdit::paintEvent(event);
        return;
    }
    if (gpu_) {
        const bool shown = gpu_->present(scene, viewport()->devicePixelRatioF());
        if (shown)
            return;
        gpu_.reset();
        rendererDetail_ = "GPU の描画に失敗したため CPU 描画に切り替えました。";
        emit rendererChanged();
    }
    QPainter painter(viewport());
    const auto scale = viewport()->devicePixelRatioF();
    painter.scale(1.0 / scale, 1.0 / scale);
    painter.fillRect(QRect({}, scene.size), scene.background);
    for (const auto& layer : scene.layers) {
        const bool solid = layer.image.isNull();
        if (solid)
            painter.fillRect(layer.bounds, layer.color);
        else
            painter.drawImage(layer.bounds, layer.image);
    }
}
} // namespace cppcode
