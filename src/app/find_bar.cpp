#include "app/find_bar.hpp"

#include "app/icons.hpp"

#include <QApplication>
#include <QBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QToolButton>

namespace cppcode {
namespace {
constexpr int maxResults = 10000;

QToolButton* textButton(const QString& caption, const QString& title, const QString& id) {
    auto* b = new QToolButton;
    b->setObjectName(id);
    b->setText(caption);
    b->setToolTip(title);
    b->setAccessibleName(title);
    b->setCursor(Qt::PointingHandCursor);
    b->setFocusPolicy(Qt::NoFocus);
    b->setAutoRaise(true);
    return b;
}

int lowerBound(const QVector<Match>& hits, int offset) {
    const auto it = std::lower_bound(hits.cbegin(), hits.cend(), offset,
                                     [](const auto& hit, int pos) { return hit.start < pos; });
    return static_cast<int>(it - hits.cbegin());
}
} // namespace

SearchFields::SearchFields(const QString& prefix, bool sidebar) {
    auto* box = new QVBoxLayout(this);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(3);
    first = new QHBoxLayout;
    first->setSpacing(2);
    box->addLayout(first);
    auto* row = new QWidget;
    second = new QHBoxLayout(row);
    second->setSpacing(3);
    second->setContentsMargins(0, 0, 0, 0);
    box->addWidget(row);

    toggle_ = toolButton("forward", "置換欄を切り替え", this, 13);
    toggle_->setObjectName(prefix + "Toggle");
    toggle_->setCheckable(true);
    toggle_->setFixedWidth(21);
    pattern = new QLineEdit;
    pattern->setObjectName(prefix + "Query");
    pattern->setClearButtonEnabled(true);
    pattern->setPlaceholderText("検索");
    pattern->setAccessibleName("検索");
    pattern->setMinimumWidth(44);
    pattern->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    first->addWidget(toggle_);
    first->addWidget(pattern, 1);
    count = label("", "muted");
    count->setObjectName(prefix + "Count");
    count->setMinimumWidth(34);
    const auto add = [&](const QString& text, const QString& title, const QString& id) {
        auto* button = textButton(text, title, prefix + id);
        button->setCheckable(true);
        button->setFixedSize(27, 26);
        button->setStyleSheet("padding: 1px;");
        first->addWidget(button);
        connect(button, &QToolButton::toggled, this, &SearchFields::changed);
        return button;
    };
    caseSensitive_ = add("Aa", "大文字と小文字を区別", "Case");
    wholeWord_ = add("ab", "単語単位で検索", "Word");
    auto font = wholeWord_->font();
    font.setUnderline(true);
    wholeWord_->setFont(font);
    regex_ = add(".*", "正規表現を使用", "Regex");
    if (!sidebar)
        first->addWidget(count);
    else
        box->addWidget(count);
    replacement = new QLineEdit;
    replacement->setObjectName(prefix + "Replacement");
    replacement->setPlaceholderText("置換");
    replacement->setAccessibleName("置換後の文字列");
    replacement->setMinimumWidth(45);
    replacement->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    replacement->setToolTip("正規表現のキャプチャは $1、ドル記号は $$");
    second->addSpacing(20);
    second->addWidget(replacement, 1);
    if (!sidebar) {
        auto* one = textButton("置換", "選択中の一致を置換", prefix + "One");
        second->addWidget(one);
        connect(one, &QToolButton::clicked, this, &SearchFields::replace);
    }
    auto* all =
        textButton("すべて置換", sidebar ? "置換内容を確認" : "すべての一致を置換", prefix + "All");
    second->addWidget(all);
    connect(all, &QToolButton::clicked, this, &SearchFields::replaceAll);
    connect(pattern, &QLineEdit::textChanged, this, &SearchFields::changed);
    connect(pattern, &QLineEdit::returnPressed, this,
            [this] { emit submit(QApplication::keyboardModifiers().testFlag(Qt::ShiftModifier)); });
    connect(replacement, &QLineEdit::returnPressed, this,
            sidebar ? &SearchFields::replaceAll : &SearchFields::replace);
    connect(toggle_, &QToolButton::toggled, this, [this, row](bool checked) {
        toggle_->setIcon(icon(checked ? "down" : "forward"));
        row->setVisible(checked);
    });
    row->hide();
}

SearchQuery SearchFields::query() const {
    return {pattern->text(), caseSensitive_->isChecked(), wholeWord_->isChecked(),
            regex_->isChecked()};
}

void SearchFields::focus(CodeEditor* view, bool withReplacement) {
    toggle_->setChecked(withReplacement);
    const QString selected = view ? view->textCursor().selectedText() : QString{};
    const bool singleLine = !selected.isEmpty() && selected.size() <= 4096 &&
                            !selected.contains(QChar::ParagraphSeparator);
    if (singleLine)
        pattern->setText(regex_->isChecked() ? QRegularExpression::escape(selected) : selected);
    pattern->setFocus();
    pattern->selectAll();
}

FindBar::FindBar() {
    setObjectName("findBar");
    auto* box = new QHBoxLayout(this);
    box->setContentsMargins(8, 4, 8, 4);
    fields_ = new SearchFields("find", false);
    box->addWidget(fields_, 1);
    const auto add = [this](const QString& name, const QString& title, auto fn) {
        auto* b = toolButton(name, title, this, 14);
        fields_->first->addWidget(b);
        connect(b, &QToolButton::clicked, this, fn);
    };
    add("up", "前を検索", [this] { move(-1); });
    add("down", "次を検索", [this] { move(1); });
    add("close", "検索を閉じる", [this] { dismiss(); });
    debounce_.setSingleShot(true);
    debounce_.setInterval(90);
    connect(&debounce_, &QTimer::timeout, this, [this] { refresh(false); });
    connect(fields_, &SearchFields::changed, this, [this] { refresh(true); });
    connect(fields_, &SearchFields::submit, this, [this](bool back) { move(back ? -1 : 1); });
    connect(fields_, &SearchFields::replace, this, [this] { replace(false); });
    connect(fields_, &SearchFields::replaceAll, this, [this] { replace(true); });
    fields_->pattern->installEventFilter(this);
    fields_->replacement->installEventFilter(this);
    hide();
}

bool FindBar::eventFilter(QObject* object, QEvent* event) {
    const bool escape = !isHidden() && event->type() == QEvent::KeyPress &&
                        static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape;
    if (escape) {
        dismiss();
        return true;
    }
    return QFrame::eventFilter(object, event);
}

void FindBar::attach(CodeEditor* view) {
    const bool same = view_ == view;
    if (same)
        return;
    disconnect(changed_);
    disconnect(cursor_);
    if (view_) {
        view_->removeEventFilter(this);
        view_->setMatches({});
    }
    view_ = view;
    hits_.clear();
    debounce_.stop();
    if (!view_) {
        hide();
        return;
    }
    view_->installEventFilter(this);
    changed_ = connect(view_->document(), &QTextDocument::contentsChange, this,
                       [this](int, int removed, int added) {
                           const bool relevant = !isHidden() && (removed || added);
                           if (relevant)
                               debounce_.start();
                       });
    cursor_ = connect(view_, &CodeEditor::selectionChanged, this, &FindBar::updateCount);
    refresh(false);
}

void FindBar::open(bool withReplacement) {
    if (!view_)
        return;
    show();
    fields_->focus(view_, withReplacement);
    refresh(true);
}

void FindBar::dismiss() {
    hide();
    hits_.clear();
    debounce_.stop();
    if (view_) {
        view_->setMatches({});
        view_->setFocus();
    }
}

int FindBar::index() const {
    const bool empty = !view_ || hits_.isEmpty();
    if (empty)
        return -1;
    const auto cursor = view_->textCursor();
    const int i = lowerBound(hits_, cursor.selectionStart());
    const bool exact = i < hits_.size() && hits_.at(i).start == cursor.selectionStart() &&
                       hits_.at(i).length == cursor.selectionEnd() - cursor.selectionStart();
    return exact ? i : -1;
}

void FindBar::updateCount() {
    const bool skip = isHidden() || hits_.isEmpty();
    if (skip)
        return;
    const auto pos = index();
    fields_->count->setText(QString("%1 / %2%3")
                                .arg(pos + 1)
                                .arg(hits_.size())
                                .arg(hits_.size() > maxResults ? "+" : ""));
}

void FindBar::refresh(bool reveal, int anchor) {
    debounce_.stop();
    const bool skip = !view_ || isHidden();
    if (skip)
        return;
    const auto q = fields_->query();
    const auto re = q.expression();
    hits_ = matches(view_->buffer()->text(), q, {}, maxResults + 1);
    view_->setMatches(hits_);
    fields_->count->setToolTip(re.isValid() ? QString{} : re.errorString());
    const bool empty = hits_.isEmpty();
    if (empty) {
        fields_->count->setText(!re.isValid() ? "式エラー" : q.pattern.isEmpty() ? "" : "0 件");
        return;
    }
    if (reveal)
        select(lowerBound(hits_, anchor < 0 ? view_->textCursor().selectionStart() : anchor));
    updateCount();
}

void FindBar::select(int i) {
    const int size = static_cast<int>(hits_.size());
    const bool valid = size > 0 && view_;
    if (!valid)
        return;
    const auto& hit = hits_.at((i % size + size) % size);
    view_->select(hit.start, hit.length);
    updateCount();
}

void FindBar::move(int step) {
    if (!view_)
        return;
    const bool closed = isHidden();
    if (closed) {
        open(false);
        return;
    }
    const bool dirty = debounce_.isActive();
    if (dirty)
        refresh(false);
    const int pos = index();
    const int pivot = lowerBound(hits_, view_->textCursor().selectionStart());
    select(pos < 0 ? pivot - (step < 0 ? 1 : 0) : pos + step);
}

void FindBar::replace(bool all) {
    if (!view_)
        return;
    refresh(false);
    const bool empty = hits_.isEmpty();
    if (empty)
        return;
    const bool overLimit = all && hits_.size() > maxResults;
    if (overLimit) {
        fields_->count->setText("1 万件超");
        return;
    }
    const int i = index();
    const bool pick = !all && i < 0;
    if (pick) {
        move(1);
        return;
    }
    const auto edits = matches(view_->buffer()->text(), fields_->query(),
                               fields_->replacement->text(), maxResults + 1);
    const bool complete = edits.size() == hits_.size();
    if (!complete) {
        fields_->count->setText("置換不可");
        return;
    }
    const auto change = all ? edits : QVector<Match>{edits.at(i)};
    const bool applied = view_->buffer()->edit(change);
    if (!applied) {
        fields_->count->setText("置換不可");
        return;
    }
    const auto& first = change.front();
    refresh(!all,
            first.start + static_cast<int>(first.replacement.size()) + (first.length == 0 ? 1 : 0));
}
} // namespace cppcode
