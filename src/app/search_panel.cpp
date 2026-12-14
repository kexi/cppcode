#include "app/find_bar.hpp"
#include "app/icons.hpp"
#include "app/main_window.hpp"
#include "app/theme.hpp"

#include <QBoxLayout>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QToolButton>
#include <QTreeWidget>
#include <QtConcurrentRun>

namespace cppcode {
namespace {
class WorkspaceSearch final : public QWidget {
public:
    WorkspaceSearch(MainWindow* window, const std::function<void()>& reindex) : window_(window) {
        auto* box = new QVBoxLayout(this);
        box->setContentsMargins(8, 2, 8, 5);
        box->setSpacing(7);
        fields_ = new SearchFields("workspace", true);
        box->addWidget(fields_);
        auto* filter = new QHBoxLayout;
        glob_ = new QLineEdit;
        glob_->setObjectName("searchFilter");
        glob_->setPlaceholderText("ファイル名で絞る  *.cpp");
        glob_->setAccessibleName("検索対象のファイル名パターン");
        auto* refresh = toolButton("refresh", "検索を更新");
        filter->addWidget(glob_, 1);
        filter->addWidget(refresh);
        box->addLayout(filter);
        tree_ = new QTreeWidget;
        tree_->setObjectName("searchResults");
        tree_->setHeaderHidden(true);
        tree_->setIndentation(12);
        tree_->setUniformRowHeights(true);
        tree_->setExpandsOnDoubleClick(false);
        box->addWidget(tree_, 1);
        debounce_.setSingleShot(true);
        debounce_.setInterval(220);
        connect(&debounce_, &QTimer::timeout, this, [this] {
            const trace::Scope scope(origin_);
            search();
        });
        connect(fields_, &SearchFields::changed, this, [this] { schedule(); });
        connect(glob_, &QLineEdit::textChanged, this, [this] { schedule(); });
        connect(fields_, &SearchFields::submit, this, [this] { search(); });
        connect(glob_, &QLineEdit::returnPressed, this, [this] { search(); });
        connect(refresh, &QToolButton::clicked, window_, reindex);
        connect(fields_, &SearchFields::replaceAll, this, [this] { replace(); });
        connect(window_, &MainWindow::indexChanged, this, [this] { schedule(); });
        connect(window_, &MainWindow::workspaceChanged, this, [this] { schedule(); });
        connect(window_, &MainWindow::workspaceEditApplied, this, [this] { schedule(); });
        connect(window_, &MainWindow::documentClosed, this, [this] { schedule(); });
        connect(window_, &MainWindow::documentOpened, this, [this](Buffer* file) {
            connect(&file->document, &QTextDocument::contentsChange, this,
                    [this](int, int removed, int added) {
                        const bool relevant =
                            (removed || added) && !fields_->pattern->text().isEmpty();
                        if (relevant)
                            schedule();
                    });
        });
        const auto reveal = [this](QTreeWidgetItem* item, int) {
            const bool group = !item->parent();
            if (group)
                return;
            const auto hit = hits_.value(item->data(0, Qt::UserRole).toInt());
            auto* view = window_->openFile(hit.path);
            if (!view)
                return;
            const bool current = textDigest(view->buffer()->text()) == hit.digest;
            if (current)
                view->jump(hit.line, hit.column, hit.length);
            else
                schedule();
        };
        connect(tree_, &QTreeWidget::itemClicked, this, reveal);
        connect(tree_, &QTreeWidget::itemActivated, this, reveal);
        schedule();
    }

    ~WorkspaceSearch() override {
        if (stop_)
            stop_->store(true);
    }

    void focus(bool replace) {
        fields_->focus(window_->editor(), replace);
        schedule();
    }

private:
    void showEvent(QShowEvent* event) override {
        QWidget::showEvent(event);
        schedule();
    }

    void schedule() {
        if (stop_)
            stop_->store(true);
        debounce_.stop();
        hits_.clear();
        tree_->clear();
        const auto query = fields_->query();
        const bool missing = window_->root().isEmpty();
        const bool blank = query.pattern.isEmpty();
        const bool valid = query.expression().isValid();
        const bool ready = !missing && !blank && valid;
        fields_->count->setText(missing  ? "フォルダーを開いてください"
                                : blank  ? "フォルダー内を検索"
                                : !valid ? "正規表現が不正です"
                                         : "検索中…");
        fields_->count->setToolTip(valid ? QString{} : query.expression().errorString());
        const bool run = ready && isVisible();
        if (run) {
            origin_ = trace::current();
            debounce_.start();
        }
    }

    void search() {
        debounce_.stop();
        if (stop_)
            stop_->store(true);
        const auto query = fields_->query();
        const bool ready =
            !query.pattern.isEmpty() && query.expression().isValid() && !window_->root().isEmpty();
        if (!ready)
            return;
        stop_ = std::make_shared<std::atomic_bool>(false);
        using Watcher = QFutureWatcher<QVector<SearchHit>>;
        auto* watcher = new Watcher(this);
        connect(watcher, &Watcher::finished, this, [this, watcher, token = stop_] {
            watcher->deleteLater();
            const bool current = !token->load() && token == stop_;
            if (!current)
                return;
            hits_ = watcher->result();
            display();
        });
        auto texts = window_->openTexts();
        auto files = window_->indexedFiles();
        QSet<QString> known(files.cbegin(), files.cend());
        for (auto it = texts.cbegin(); it != texts.cend(); ++it) {
            const bool extra =
                !known.contains(it.key()) && insideDirectory(window_->root(), it.key());
            if (extra)
                files << it.key();
        }
        watcher->setFuture(
            QtConcurrent::run([files, query, stop = stop_, texts, glob = glob_->text().trimmed(),
                               context = trace::current()] {
                trace::Span job("workspace.search", {}, context);
                const trace::Scope scope(job.context());
                auto hits = searchFiles(files, query, stop, texts, glob);
                job.finish(stop->load() ? "cancelled" : "ok", {{"count", hits.size()}});
                return hits;
            }));
    }

    void display() {
        tree_->clear();
        QTreeWidgetItem* group = nullptr;
        QString previous;
        const QDir root(window_->root());
        for (int i = 0; i < hits_.size() && i < 2000; ++i) {
            const auto& hit = hits_.at(i);
            const bool next = previous != hit.path;
            if (next) {
                previous = hit.path;
                group = new QTreeWidgetItem(tree_, {root.relativeFilePath(hit.path)});
                group->setIcon(0, fileIcon(hit.path));
                group->setToolTip(0, hit.path.toHtmlEscaped());
                group->setExpanded(true);
            }
            auto* row =
                new QTreeWidgetItem(group, {QString("%1    %2").arg(hit.line).arg(hit.preview)});
            row->setData(0, Qt::UserRole, i);
            row->setToolTip(0, hit.preview.toHtmlEscaped());
            row->setForeground(0, colors().muted);
        }
        fields_->count->setText(
            hits_.size() > 2000
                ? "2,000 件超・絞り込んでください"
                : QString("%1 ファイル   %2 件").arg(tree_->topLevelItemCount()).arg(hits_.size()));
    }

    void replace() {
        const bool complete = !hits_.isEmpty() && hits_.size() <= 2000;
        if (!complete)
            return;
        QMap<QString, FileEdit> changes;
        auto snapshots = window_->openTexts();
        int count = 0;
        qsizetype total = 0;
        for (const auto& hit : std::as_const(hits_)) {
            const bool included = changes.contains(hit.path);
            if (included)
                continue;
            const auto text = snapshots.contains(hit.path) ? snapshots.value(hit.path)
                                                           : readFile(hit.path).file.text;
            const bool stale = textDigest(text) != hit.digest;
            if (stale) {
                schedule();
                return;
            }
            const auto edits = matches(text, fields_->query(), fields_->replacement->text(), 2001);
            for (const auto& edit : edits)
                total += edit.replacement.size();
            const bool large = total > maxDocumentBytes || changes.size() >= 100;
            if (large) {
                fields_->count->setText("対象ファイルを絞り込んでください");
                return;
            }
            changes.insert(hit.path, {hit.digest, edits});
            count += static_cast<int>(edits.size());
        }
        const bool consistent = count == hits_.size();
        if (!consistent) {
            fields_->count->setText("置換後のサイズが大きすぎます");
            return;
        }
        window_->applyWorkspaceEdit("フォルダー内を置換", changes);
    }

    MainWindow* window_;
    SearchFields* fields_{};
    QLineEdit* glob_{};
    QTreeWidget* tree_{};
    QTimer debounce_;
    trace::Context origin_;
    Stop stop_;
    QVector<SearchHit> hits_;
};
} // namespace

void MainWindow::setupSearch() {
    connect(this, &MainWindow::activeChanged, findBar_, &FindBar::attach);
    auto* page = new WorkspaceSearch(this, [this] { refreshIndex(); });
    registerActivity("search", "検索", "search", page);
    command("編集", "find", "検索", "Ctrl+F", [this] { findBar_->open(false); }, "search");
#ifdef Q_OS_MACOS
    const auto replaceKey = "Ctrl+Alt+F";
#else
    const auto replaceKey = "Ctrl+H";
#endif
    command("編集", "replace", "置換", replaceKey, [this] { findBar_->open(true); }, "search");
    command("編集", "findNext", "次を検索", "F3", [this] { findBar_->move(1); }, "down");
    command("編集", "findPrevious", "前を検索", "Shift+F3", [this] { findBar_->move(-1); }, "up");
    const auto show = [this, page](bool replace) {
        activity("search");
        page->focus(replace);
    };
    command(
        "編集", "search", "フォルダー内を検索", "Ctrl+Shift+F", [show] { show(false); }, "search");
    command(
        "編集", "replaceFiles", "フォルダー内を置換", "Ctrl+Shift+H", [show] { show(true); },
        "search");
}
} // namespace cppcode
