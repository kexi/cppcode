#include "app/picker.hpp"

#include "app/icons.hpp"
#include "app/theme.hpp"
#include "core/search.hpp"

#include <QApplication>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QRegularExpression>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

namespace cppcode {
namespace {
class Rows : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override {
        return {40, 38};
    }
    void paint(QPainter* p, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override {
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const auto& c = colors();
        const auto rect = option.rect.adjusted(3, 1, -3, -1);
        const bool selected = option.state.testFlag(QStyle::State_Selected);
        const bool hover = option.state.testFlag(QStyle::State_MouseOver);
        if (selected || hover) {
            p->setBrush(selected ? c.selection : c.hover);
            p->setPen(Qt::NoPen);
            p->drawRoundedRect(rect, 5, 5);
        }
        const auto title = index.data().toString();
        const auto detail = index.data(Qt::UserRole + 1).toString();
        const auto keys = index.data(Qt::UserRole + 2).toString();
        const auto symbol = qvariant_cast<QIcon>(index.data(Qt::DecorationRole));
        symbol.paint(p, {rect.x() + 9, rect.center().y() - 9, 19, 19});
        auto font = option.font;
        font.setPixelSize(13);
        p->setFont(font);
        const QFontMetrics fm(font);
        auto area = rect.adjusted(38, 0, -10, 0);
        p->setPen(c.muted);
        p->drawText(area, Qt::AlignRight | Qt::AlignVCenter, keys);
        area.adjust(0, 0, -fm.horizontalAdvance(keys) - 12, 0);
        p->setPen(c.text);
        p->drawText(area, Qt::AlignLeft | Qt::AlignVCenter,
                    fm.elidedText(title, Qt::ElideRight, area.width()));
        area.adjust(fm.horizontalAdvance(title) + 12, 0, 0, 0);
        const bool space = area.width() > 30;
        if (space) {
            font.setPixelSize(12);
            p->setPen(c.muted);
            p->setFont(font);
            p->drawText(area, Qt::AlignLeft | Qt::AlignVCenter,
                        QFontMetrics(font).elidedText(detail, Qt::ElideMiddle, area.width()));
        }
        p->restore();
    }
};
} // namespace

Picker::Picker(QWidget* parent, QString prompt, QList<Choice> choices, Accept accept, bool paths)
    : QDialog(parent, Qt::Popup | Qt::FramelessWindowHint), input_(new QLineEdit),
      list_(new QListWidget), items_(std::move(choices)), accept_(std::move(accept)),
      paths_(paths) {
    setAttribute(Qt::WA_DeleteOnClose);
    setAttribute(Qt::WA_TranslucentBackground);
    setObjectName("picker");
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* surface = new QFrame;
    surface->setObjectName("popup");
    layout->addWidget(surface);
    auto* box = new QVBoxLayout(surface);
    box->setContentsMargins(7, 7, 7, 7);
    box->setSpacing(6);
    input_->setObjectName("pickerInput");
    input_->setPlaceholderText(prompt);
    input_->setAccessibleName(prompt);
    input_->setMinimumHeight(30);
    input_->setClearButtonEnabled(true);
    input_->installEventFilter(this);
    list_->setObjectName("pickerRows");
    list_->setMouseTracking(true);
    list_->setUniformItemSizes(true);
    list_->setItemDelegate(new Rows(list_));
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setFocusPolicy(Qt::NoFocus);
    box->addWidget(input_);
    box->addWidget(list_);
    connect(input_, &QLineEdit::textChanged, this, &Picker::filter);
    connect(input_, &QLineEdit::returnPressed, this, &Picker::choose);
    connect(list_, &QListWidget::itemClicked, this, &Picker::choose);
}

void Picker::popup() {
    filter();
    auto* window = parentWidget();
    move(window->mapToGlobal(QPoint((window->width() - width()) / 2, 44)));
    show();
    input_->setFocus();
}

void Picker::filter() {
    auto query = input_->text().trimmed();
    if (paths_)
        query.remove(QRegularExpression(R"(:\d+(?::\d*)?$)"));
    struct Hit {
        int score;
        int index;
    };
    QList<Hit> hits;
    const bool empty = query.isEmpty();
    for (int i = 0; i < items_.size(); ++i) {
        const auto& item = items_.at(i);
        const auto candidate = paths_ ? item.id : item.title + " " + item.detail + " " + item.id;
        const int score = empty ? 0 : fuzzyScore(query, candidate);
        const bool matches = score >= 0;
        if (matches)
            hits.push_back({score, i});
        const bool enough = empty && hits.size() == 80;
        if (enough)
            break;
    }
    const auto count = std::min<qsizetype>(80, hits.size());
    std::partial_sort(hits.begin(), hits.begin() + count, hits.end(), [](auto a, auto b) {
        return a.score == b.score ? a.index < b.index : a.score > b.score;
    });
    list_->clear();
    for (qsizetype i = 0; i < count; ++i) {
        const auto& choice = items_.at(hits.at(i).index);
        auto* row = new QListWidgetItem(paths_ ? fileIcon(choice.title) : icon(choice.icon),
                                        choice.title, list_);
        row->setData(Qt::UserRole, choice.id);
        row->setData(Qt::UserRole + 1, choice.detail);
        row->setData(Qt::UserRole + 2, choice.shortcut);
    }
    const bool available = count > 0;
    if (available)
        list_->setCurrentRow(0);
    else {
        auto* none = new QListWidgetItem("一致する項目はありません", list_);
        none->setFlags(Qt::NoItemFlags);
    }
    const int maxRows = std::clamp((parentWidget()->height() - 145) / 38, 2, 11);
    const int visible = std::clamp(list_->count(), 1, maxRows);
    list_->setFixedHeight(visible * 38 + 2);
    setFixedSize(std::min(660, parentWidget()->width() - 50), list_->height() + 60);
}

QString Picker::current() const {
    const auto* item = list_->currentItem();
    return item ? item->data(Qt::UserRole).toString() : QString{};
}

void Picker::choose() {
    const auto id = current();
    const bool none = id.isEmpty();
    if (none)
        return;
    const auto text = input_->text();
    const auto callback = accept_;
    close();
    callback(id, text);
}

bool Picker::eventFilter(QObject* watched, QEvent* event) {
    const bool keyEvent = watched == input_ && event->type() == QEvent::KeyPress;
    if (keyEvent) {
        const auto key = static_cast<QKeyEvent*>(event)->key();
        const bool up = key == Qt::Key_Up;
        const bool down = key == Qt::Key_Down;
        const int count = list_->count();
        const bool move = count > 0 && (up || down);
        if (move) {
            list_->setCurrentRow((list_->currentRow() + (up ? -1 : 1) + count) % count);
            return true;
        }
        const bool cancel = key == Qt::Key_Escape;
        if (cancel) {
            reject();
            return true;
        }
    }
    return QDialog::eventFilter(watched, event);
}
} // namespace cppcode
