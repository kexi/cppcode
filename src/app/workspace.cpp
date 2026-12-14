#include "app/icons.hpp"
#include "app/main_window.hpp"
#include "app/theme.hpp"

#include <QApplication>
#include <QBoxLayout>
#include <QClipboard>
#include <QFileDialog>
#include <QFileSystemModel>
#include <QFutureWatcher>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QStackedWidget>
#include <QToolButton>
#include <QTreeView>
#include <QtConcurrentRun>

namespace cppcode {
namespace {
class ExplorerModel final : public QFileSystemModel {
public:
    using QFileSystemModel::QFileSystemModel;
    QVariant data(const QModelIndex& index, int role) const override {
        const bool symbol = role == Qt::DecorationRole && index.column() == 0;
        if (symbol)
            return isDir(index) ? icon("folder", colors().muted)
                                : cppcode::fileIcon(fileName(index));
        return QFileSystemModel::data(index, role);
    }
};

bool isSimpleName(const QString& name) {
    return !name.isEmpty() && name != "." && name != ".." && !name.contains('/') &&
           !name.contains(QChar::Null);
}
} // namespace

QWidget* MainWindow::makeExplorer() {
    auto* view = new QWidget;
    auto* box = new QVBoxLayout(view);
    box->setContentsMargins(6, 0, 6, 3);
    box->setSpacing(4);
    auto* row = new QHBoxLayout;
    row->setSpacing(1);
    folder_ = label("フォルダーなし");
    folder_->setStyleSheet("font-weight: 600; padding-left: 7px;");
    folder_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    row->addWidget(folder_, 1);
    const auto add = [&](const QString& name, const QString& hint,
                         const std::function<void()>& fn) {
        auto* b = toolButton(name, hint, view, 15);
        b->setFixedSize(25, 25);
        connect(b, &QToolButton::clicked, this, fn);
        row->addWidget(b);
    };
    add("new", "新しいファイル", [this] { createEntry(false); });
    add("folder", "新しいフォルダー", [this] { createEntry(true); });
    add("refresh", "ファイル一覧を更新", [this] { refreshIndex(); });
    box->addLayout(row);
    tree_ = new QTreeView;
    tree_->setObjectName("explorer");
    tree_->setAccessibleName("ワークスペースのファイル");
    model_ = new ExplorerModel(this);
    model_->setFilter(QDir::AllDirs | QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot);
    model_->setOption(QFileSystemModel::DontUseCustomDirectoryIcons);
    tree_->setModel(model_);
    tree_->setHeaderHidden(true);
    for (int i = 1; i < model_->columnCount(); ++i)
        tree_->hideColumn(i);
    tree_->setSortingEnabled(true);
    tree_->sortByColumn(0, Qt::AscendingOrder);
    tree_->setIndentation(14);
    tree_->setUniformRowHeights(true);
    tree_->setAnimated(false);
    tree_->setIconSize({17, 17});
    tree_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tree_, &QTreeView::customContextMenuRequested, this, &MainWindow::explorerMenu);
    connect(tree_, &QTreeView::clicked, this, [this](const QModelIndex& idx) {
        const bool folder = model_->isDir(idx);
        if (folder)
            tree_->setExpanded(idx, !tree_->isExpanded(idx));
        else
            openFile(model_->filePath(idx));
    });
    tree_->setExpandsOnDoubleClick(false);
    connect(tree_, &QTreeView::activated, this, [this](const QModelIndex& idx) {
        const bool file = !model_->isDir(idx);
        if (file)
            openFile(model_->filePath(idx));
    });
    tree_->hide();
    box->addWidget(tree_, 1);
    emptyExplorer_ = new QWidget;
    auto* empty = new QVBoxLayout(emptyExplorer_);
    empty->addSpacing(12);
    auto* hint = label("フォルダーを開くと、ファイルをまとめて検索・編集できます。", "muted");
    hint->setWordWrap(true);
    empty->addWidget(hint);
    empty->addSpacing(7);
    auto* open = new QPushButton("フォルダーを開く");
    open->setObjectName("primary");
    connect(open, &QPushButton::clicked, this, &MainWindow::chooseFolder);
    empty->addWidget(open);
    empty->addStretch();
    box->addWidget(emptyExplorer_, 1);
    return view;
}

void MainWindow::setRoot(const QString& path) {
    const bool valid = !path.isEmpty() && QFileInfo(path).isDir();
    if (!valid)
        return;
    root_ = normalizedPath(path);
    auto name = QFileInfo(root_).fileName();
    const bool filesystem = name.isEmpty();
    if (filesystem)
        name = root_;
    tree_->setRootIndex(model_->setRootPath(root_));
    tree_->show();
    emptyExplorer_->hide();
    folder_->setText(name);
    folder_->setToolTip(root_);
    quick_->setText("  " + name + "     " +
                    QKeySequence("Ctrl+P").toString(QKeySequence::NativeText));
    const bool remember = !restoring_;
    if (remember)
        addRecent(root_);
    files_.clear();
    refreshIndex();
    status();
    emit workspaceChanged(root_);
}

void MainWindow::refreshIndex() {
    const bool valid = !root_.isEmpty();
    if (!valid)
        return;
    if (indexing_)
        indexing_->store(true);
    indexing_ = std::make_shared<std::atomic_bool>(false);
    indexWatcher_.setFuture(
        QtConcurrent::run([root = root_, stop = indexing_, context = trace::current()] {
            trace::Span job("workspace.index", {}, context);
            const trace::Scope scope(job.context());
            auto files = listFiles(root, stop);
            job.finish(stop->load() ? "cancelled" : "ok", {{"count", files.size()}});
            return files;
        }));
}

void MainWindow::followFile() {
    auto* file = buffer();
    const bool show = file && insideDirectory(root_, file->path);
    if (!show)
        return;
    const auto index = model_->index(file->path);
    const bool valid = index.isValid();
    if (!valid)
        return;
    tree_->setCurrentIndex(index);
    tree_->scrollTo(index);
}

void MainWindow::openPath(const QString& path) {
    const bool dir = QFileInfo(path).isDir();
    if (dir) {
        setRoot(path);
        activity("explorer");
        const bool home = documents_.isEmpty();
        if (home)
            showHome();
        return;
    }
    const bool infer = root_.isEmpty();
    if (infer)
        setRoot(QFileInfo(path).absolutePath());
    openFile(path);
}

void MainWindow::chooseFile() {
    const auto paths = QFileDialog::getOpenFileNames(this, "ファイルを開く", root_);
    for (const auto& path : paths)
        openPath(path);
}

void MainWindow::chooseFolder() {
    const auto folder = QFileDialog::getExistingDirectory(this, "フォルダーを開く", root_);
    const bool chosen = !folder.isEmpty();
    if (chosen)
        openPath(folder);
}

void MainWindow::addRecent(const QString& path) {
    auto paths = settings_.value("recent").toStringList();
    paths.removeAll(path);
    paths.prepend(path);
    settings_.setValue("recent", paths.mid(0, 20));
    updateRecentMenu();
}

void MainWindow::updateRecentMenu() {
    recents_->clear();
    const auto paths = settings_.value("recent").toStringList();
    for (const auto& path : paths) {
        const QFileInfo info(path);
        const bool missing = !info.exists();
        if (missing)
            continue;
        recents_->addAction(info.isDir() ? icon("folder") : fileIcon(path), path, this,
                            [this, path] { openPath(path); });
    }
    const bool hasRecent = !recents_->isEmpty();
    recents_->setEnabled(hasRecent);
    if (hasRecent) {
        recents_->addSeparator();
        recents_->addAction("履歴をクリア", this, [this] {
            settings_.remove("recent");
            updateRecentMenu();
            const bool home = documents_.isEmpty();
            if (home)
                showHome();
        });
    }
}

QString MainWindow::explorerPath() const {
    const auto index = tree_->currentIndex();
    const auto path = model_->filePath(index);
    return index.isValid() && insideDirectory(root_, path) ? path : root_;
}

void MainWindow::explorerMenu(const QPoint& position) {
    tree_->setCurrentIndex(tree_->indexAt(position));
    QMenu menu(this);
    menu.addAction(icon("new"), "新しいファイル…", this, [this] { createEntry(false); });
    menu.addAction(icon("folder"), "新しいフォルダー…", this, [this] { createEntry(true); });
    const auto path = explorerPath();
    const bool item = path != root_;
    if (item) {
        menu.addSeparator();
        menu.addAction("相対パスをコピー", this, [this, path] {
            QApplication::clipboard()->setText(QDir(root_).relativeFilePath(path));
        });
        menu.addAction("名前を変更…", this, &MainWindow::renameEntry);
        menu.addAction("ゴミ箱に移動…", this, &MainWindow::trashEntry);
    }
    menu.exec(tree_->viewport()->mapToGlobal(position));
}

void MainWindow::createEntry(bool folder) {
    const bool standalone = root_.isEmpty();
    if (standalone) {
        if (folder)
            chooseFolder();
        else
            newFile();
        return;
    }
    const QFileInfo target(explorerPath());
    const QDir dir = target.isDir() ? QDir(target.filePath()) : target.absoluteDir();
    const auto name = QInputDialog::getText(this, folder ? "新しいフォルダー" : "新しいファイル",
                                            dir.absolutePath());
    const bool valid = isSimpleName(name);
    if (!valid)
        return;
    const auto path = dir.filePath(name);
    QFile file(path);
    const bool created =
        folder ? dir.mkdir(name) : file.open(QIODevice::WriteOnly | QIODevice::NewOnly);
    if (!created) {
        tell("作成できませんでした。名前やアクセス権を確認してください。");
        return;
    }
    file.close();
    refreshIndex();
    if (folder)
        tree_->setExpanded(model_->index(path), true);
    else
        openFile(path);
}

void MainWindow::renameEntry() {
    const auto source = explorerPath();
    const QFileInfo info(source);
    const bool allow = source != root_ && !info.isSymLink();
    if (!allow)
        return;
    const auto name =
        QInputDialog::getText(this, "名前を変更", "新しい名前", QLineEdit::Normal, info.fileName());
    const bool valid = isSimpleName(name) && name != info.fileName();
    if (!valid)
        return;
    const auto path = info.dir().filePath(name);
    QMap<Buffer*, QString> paths;
    for (auto* file : std::as_const(documents_)) {
        const bool same = file->path == source;
        const bool child = info.isDir() && insideDirectory(source, file->path);
        if (same || child)
            paths[file] =
                same ? path : QDir(path).filePath(QDir(source).relativeFilePath(file->path));
    }
    const bool ok = !QFileInfo::exists(path) && QDir().rename(source, path);
    if (!ok) {
        tell("名前を変更できません。");
        return;
    }
    for (auto it = paths.cbegin(); it != paths.cend(); ++it) {
        auto* file = it.key();
        emit documentClosed(file->path);
        const bool watched = watcher_.files().contains(file->path);
        if (watched)
            watcher_.removePath(file->path);
        file->path = normalizedPath(it.value());
        file->highlighter.setLanguage(languageId(file->name()));
        updateTabs(file);
        watch(file);
        emit documentOpened(file);
    }
    refreshIndex();
}

void MainWindow::trashEntry() {
    const auto path = explorerPath();
    const bool protectedPath = path == root_ || !insideDirectory(root_, path);
    if (protectedPath)
        return;
    for (auto* file : std::as_const(documents_)) {
        const bool open = path == file->path || insideDirectory(path, file->path);
        if (open) {
            tell("この項目はエディタで開いています。先にタブを閉じてください。");
            return;
        }
    }
    const auto answer =
        QMessageBox::question(this, "ゴミ箱に移動", path + "\nをゴミ箱に移動しますか？",
                              QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
    const bool confirmed = answer == QMessageBox::Yes;
    if (!confirmed)
        return;
    const bool moved = QFile::moveToTrash(path);
    if (!moved)
        tell("ゴミ箱へ移動できませんでした。");
    refreshIndex();
}
} // namespace cppcode
