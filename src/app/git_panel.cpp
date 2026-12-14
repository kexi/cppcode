#include "app/icons.hpp"
#include "app/main_window.hpp"
#include "app/theme.hpp"

#include <QBoxLayout>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSyntaxHighlighter>
#include <QToolButton>
#include <QTreeWidget>

namespace cppcode {
namespace {
class PatchHighlighter final : public QSyntaxHighlighter {
public:
    using QSyntaxHighlighter::QSyntaxHighlighter;

private:
    void highlightBlock(const QString& line) override {
        const bool header = line.startsWith("@@") || line.startsWith("diff ");
        const bool added = line.startsWith('+');
        const bool removed = line.startsWith('-');
        const auto& c = colors();
        const bool decorated = header || added || removed;
        if (decorated)
            setFormat(0, line.size(), header ? c.blue : added ? c.string : c.red);
    }
};

class GitPanel final : public QWidget {
public:
    GitPanel(MainWindow* window, GitRepository* repo) : repo_(repo), window_(window) {
        auto* box = new QVBoxLayout(this);
        box->setContentsMargins(9, 0, 9, 8);
        box->setSpacing(6);
        auto* row = new QHBoxLayout;
        summary_ = label("");
        summary_->setTextFormat(Qt::PlainText);
        summary_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        row->addWidget(summary_, 1);
        refresh_ = toolButton("refresh", "Git の状態を更新");
        refresh_->setObjectName("gitRefresh");
        row->addWidget(refresh_);
        box->addLayout(row);
        message_ = new QLineEdit;
        message_->setObjectName("gitMessage");
        message_->setPlaceholderText("コミットメッセージ");
        message_->setAccessibleName(message_->placeholderText());
        box->addWidget(message_);
        commit_ = new QPushButton(icon("check"), "ステージ済みをコミット");
        commit_->setObjectName("gitCommit");
        box->addWidget(commit_);
        staged_ = makeList(box, true);
        changes_ = makeList(box, false);
        connect(refresh_, &QToolButton::clicked, this, [this] {
            const bool missing = repo_->root().isEmpty();
            if (missing)
                repo_->setFolder(window_->root());
            repo_->refresh();
        });
        connect(commit_, &QPushButton::clicked, this, [this] { repo_->commit(message_->text()); });
        connect(message_, &QLineEdit::textChanged, this, [this] { buttons(); });
        connect(repo_, &GitRepository::committed, message_, &QLineEdit::clear);
        connect(repo_, &GitRepository::changed, this, [this] { populate(); });
        connect(repo_, &GitRepository::busyChanged, this, [this] { buttons(); });
        connect(window, &MainWindow::workspaceChanged, this, [this](const QString& folder) {
            repo_->setFolder(folder);
            message_->clear();
            const bool visible = isVisible();
            if (visible)
                repo_->refresh();
        });
        connect(window, &MainWindow::documentSaved, this, [this] {
            const bool visible = isVisible();
            if (visible)
                repo_->refresh();
        });
        populate();
    }

private:
    struct FileList {
        QLabel* title{};
        QTreeWidget* files{};
        QToolButton* button{};
    };
    void showEvent(QShowEvent* event) override {
        QWidget::showEvent(event);
        repo_->refresh();
    }

    FileList makeList(QVBoxLayout* layout, bool staged) {
        auto* row = new QHBoxLayout;
        auto* title = label("", "heading");
        auto* action = staged ? toolButton("minus", "選択したファイルをステージから外す")
                              : toolButton("add", "選択したファイルをステージ");
        action->setObjectName(staged ? "gitUnstage" : "gitStage");
        row->addWidget(title, 1);
        row->addWidget(action);
        layout->addLayout(row);
        auto* files = new QTreeWidget;
        files->setObjectName(staged ? "gitStaged" : "gitChanges");
        files->setAccessibleName(staged ? "ステージ済み" : "変更");
        files->setHeaderHidden(true);
        files->setRootIsDecorated(false);
        files->setUniformRowHeights(true);
        files->setTextElideMode(Qt::ElideMiddle);
        layout->addWidget(files, 1);
        connect(files, &QTreeWidget::itemSelectionChanged, this, [this] { buttons(); });
        connect(files, &QTreeWidget::itemClicked, this,
                [this](QTreeWidgetItem* item) { repo_->preview(change(item)); });
        connect(files, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
            const auto file = repo_->root() + "/" + change(item).path;
            const bool exists = QFileInfo(file).isFile();
            if (exists)
                window_->openFile(file);
        });
        connect(action, &QToolButton::clicked, this, [this, files, staged] {
            const auto file = change(files->currentItem());
            if (staged)
                repo_->unstage(file);
            else
                repo_->stage(file);
        });
        return {title, files, action};
    }
    GitChange change(QTreeWidgetItem* item) const {
        return item ? repo_->status().changes.value(item->data(0, Qt::UserRole).toInt())
                    : GitChange{};
    }
    void buttons() {
        const bool ready = !repo_->updating() && repo_->status().valid;
        refresh_->setEnabled(!repo_->updating());
        message_->setEnabled(ready);
        staged_.button->setEnabled(ready && staged_.files->currentItem() &&
                                   staged_.files->currentItem()->isSelected());
        changes_.button->setEnabled(ready && changes_.files->currentItem() &&
                                    changes_.files->currentItem()->isSelected());
        commit_->setEnabled(ready && !conflict_ && staged_.files->topLevelItemCount() &&
                            !message_->text().trimmed().isEmpty());
    }
    void populate() {
        changes_.files->clear();
        staged_.files->clear();
        const auto& status = repo_->status();
        const auto empty =
            repo_->root().isEmpty() ? QString("リポジトリがありません") : QString("Git");
        summary_->setText(status.valid ? status.branch + "  " + status.divergence : empty);
        summary_->setToolTip(repo_->root() + "\n" + status.upstream);
        conflict_ = false;
        int index = 0;
        for (const auto& file : status.changes) {
            conflict_ |= file.conflicted;
            auto* target = file.staged ? staged_.files : changes_.files;
            auto* item = new QTreeWidgetItem(target);
            const auto name =
                file.original.isEmpty() ? file.path : file.original + " → " + file.path;
            item->setText(0, QString(file.code) + "   " +
                                 QString(name).replace('\n', "↵").replace('\r', "␍"));
            item->setIcon(0, fileIcon(file.path));
            item->setToolTip(0, name.toHtmlEscaped());
            item->setData(0, Qt::UserRole, index++);
            if (file.conflicted)
                item->setForeground(0, colors().red);
        }
        changes_.title->setText(QString("変更   %1").arg(changes_.files->topLevelItemCount()));
        staged_.title->setText(
            QString("ステージ済み   %1").arg(staged_.files->topLevelItemCount()));
        buttons();
    }

    GitRepository* repo_;
    MainWindow* window_;
    QLabel* summary_;
    QLineEdit* message_;
    QPushButton* commit_;
    QToolButton* refresh_;
    FileList staged_, changes_;
    bool conflict_ = false;
};
} // namespace

void MainWindow::setupGit() {
    auto* panel = new GitPanel(this, &git_);
    registerActivity("git", "ソース管理", "branch", panel);
    command(
        "表示", "git", "ソース管理", "Ctrl+Shift+G", [this] { activity("git", true); }, "branch");
    auto* diff = new QPlainTextEdit;
    diff->setObjectName("gitDiff");
    diff->setReadOnly(true);
    diff->setFont(editorFont(13));
    diff->setLineWrapMode(QPlainTextEdit::NoWrap);
    new PatchHighlighter(diff->document());
    registerPanel("diff", "差分", diff);
    connect(&git_, &GitRepository::changed, this, [this, diff] {
        diff->clear();
        const auto& status = git_.status();
        branch_->setVisible(!git_.root().isEmpty());
        const auto branch = status.branch == "(detached)" ? status.head.left(8) : status.branch;
        branch_->setText(status.valid ? branch.left(32) + (status.changes.isEmpty() ? "" : " *")
                                      : QString("Git"));
        branch_->setToolTip(status.valid ? branch + "  " + status.divergence : "ソース管理");
    });
    connect(&git_, &GitRepository::diffReady, this,
            [this, diff](const QString& path, const QString& patch) {
                diff->setPlainText(patch.isEmpty() ? path + "\n差分はありません。" : patch);
                showPanel("diff", false);
            });
    connect(&git_, &GitRepository::failure, this, [this](const QString& error) {
        appendOutput("Git  " + error);
        tell(error.section('\n', 0, 0));
    });
    connect(&git_, &GitRepository::committed, this, [this](const QString& result) {
        appendOutput(result);
        tell("ステージ済みの変更をコミットしました。");
    });
}
} // namespace cppcode
