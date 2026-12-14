#include "app/main_window.hpp"

#include "app/icons.hpp"
#include "app/theme.hpp"

#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QFileDialog>
#include <QLabel>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QScrollBar>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabBar>
#include <QToolButton>
#include <QTreeWidget>

namespace cppcode {
MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setObjectName("cppcode");
    setWindowTitle("CppCode");
    setMinimumSize(780, 480);
    resize(1340, 860);
    setAcceptDrops(true);
    loadOptions();
    createLayout();
    createCommands();
    setupSearch();
    setupGit();
    setupTerminal();
    setupBuild();
    setupDebug();
    createClangCommands();
    setupLanguage();
    setupRefactoring();
    setupExtensions();
    updateRecentMenu();
    connect(&indexWatcher_, &QFutureWatcher<QStringList>::finished, this, [this] {
        const bool complete = indexing_ && !indexing_->load() && indexWatcher_.isFinished();
        if (!complete)
            return;
        files_ = indexWatcher_.result();
        indexing_.reset();
        emit indexChanged();
    });
    messageTimer_.setSingleShot(true);
    connect(&messageTimer_, &QTimer::timeout, statusText_, &QLabel::clear);
    connect(&watcher_, &QFileSystemWatcher::fileChanged, this, [this](const QString& path) {
        QTimer::singleShot(100, this, [this, path] { checkDisk(path); });
    });
    qApp->installEventFilter(this);
    refreshProblems();
    status();
}

MainWindow::~MainWindow() {
    qApp->removeEventFilter(this);
    clangd_.stop();
    const bool busy = bool(indexing_);
    if (busy)
        indexing_->store(true);
    // Editors borrow their documents. Destroy all views before the document owners.
    delete takeCentralWidget();
}

bool MainWindow::eventFilter(QObject* object, QEvent* event) {
    const bool active = event->type() == QEvent::ApplicationActivate;
    if (active) {
        const auto list = documents_;
        for (auto* file : list) {
            const bool saved = !file->path.isEmpty() && !watcher_.files().contains(file->path) &&
                               !file->fingerprint.isEmpty();
            if (saved)
                checkDisk(file->path);
        }
    }
    return QMainWindow::eventFilter(object, event);
}

void MainWindow::start(const QStringList& paths, bool restore) {
    const bool resume = restore && paths.isEmpty() && settings_.value("ui/restore", true).toBool();
    if (resume)
        loadSession();
    for (const auto& item : paths) {
        const bool folder = QFileInfo(item).isDir();
        if (folder)
            setRoot(item);
    }
    for (const auto& item : paths) {
        const auto info = QFileInfo(item);
        const bool folder = info.isDir();
        if (folder)
            continue;
        const bool infer = root_.isEmpty() && info.absoluteDir().exists();
        if (infer)
            setRoot(info.absolutePath());
        const bool create = !info.exists() && info.absoluteDir().exists();
        if (create) {
            auto* file = new Buffer(info.fileName(), this);
            file->load(info.absoluteFilePath(), {});
            track(file);
            attach(file, active_);
        } else
            openFile(item);
    }
    const bool empty = documents_.isEmpty();
    if (empty)
        showHome();
    status();
}

CodeEditor* MainWindow::editor() const {
    return active_ ? qobject_cast<CodeEditor*>(active_->currentWidget()) : nullptr;
}

Buffer* MainWindow::buffer() const {
    return editor() ? editor()->buffer() : nullptr;
}

Buffer* MainWindow::findBuffer(const QString& path) const {
    const auto normalized = normalizedPath(path);
    const bool empty = normalized.isEmpty();
    if (empty)
        return nullptr;
    for (auto* file : documents_) {
        const bool same = file->path == normalized;
        if (same)
            return file;
    }
    return nullptr;
}

QList<CodeEditor*> MainWindow::views() const {
    QList<CodeEditor*> list;
    for (auto* group : {primary_, secondary_}) {
        for (int i = 0; i < group->count(); ++i) {
            auto* view = qobject_cast<CodeEditor*>(group->widget(i));
            if (view)
                list << view;
        }
    }
    return list;
}

void MainWindow::watch(Buffer* file) {
    const bool ready = !file->path.isEmpty() && QFileInfo::exists(file->path) &&
                       !watcher_.files().contains(file->path);
    if (ready)
        watcher_.addPath(file->path);
}

void MainWindow::track(Buffer* file) {
    documents_.append(file);
    watch(file);
    connect(file, &Buffer::metadataChanged, this, [this, file] { updateTabs(file); });
    connect(file, &Buffer::issuesChanged, this, &MainWindow::refreshProblems);
    emit documentOpened(file);
}

CodeEditor* MainWindow::attach(Buffer* file, QTabWidget* group) {
    const auto currentViews = views();
    for (auto* view : currentViews) {
        const bool reuse = view->buffer() == file && group->indexOf(view) >= 0;
        if (reuse) {
            group->setCurrentWidget(view);
            activated(group);
            view->setFocus();
            return view;
        }
    }
    auto* view = new CodeEditor(file, options_);
    connect(view, &CodeEditor::focused, this, [this, group] {
        const bool changed = active_ != group;
        if (changed)
            activated(group);
    });
    connect(view, &CodeEditor::cursorPositionChanged, this, &MainWindow::status);
    connect(view, &CodeEditor::multiCursorChanged, this, &MainWindow::status);
    connect(view, &CodeEditor::rendererChanged, this, &MainWindow::status);
    connect(view, &CodeEditor::assistRequested, this,
            [this, view](const QString& method, int p) { languageRequest(method, view, p, true); });
    connect(view, &CodeEditor::completionCancelled, this, [this] { ++completionGeneration_; });
    connect(view, &CodeEditor::contextCommand, this, &MainWindow::runCommand);
    active_ = group;
    group->show();
    deck_->setCurrentIndex(1);
    const int index = group->addTab(view, fileIcon(file->name()), file->title());
    auto* closeButton = toolButton("close", "閉じる", group->tabBar(), 13);
    closeButton->setFixedSize(21, 21);
    closeButton->setStyleSheet("padding: 2px;");
    group->tabBar()->setTabButton(index, QTabBar::RightSide, closeButton);
    connect(closeButton, &QToolButton::clicked, this,
            [this, group, view] { closeView(group, group->indexOf(view)); });
    group->setTabToolTip(index, file->path);
    group->setCurrentWidget(view);
    activated(group);
    view->setFocus();
    return view;
}

void MainWindow::activated(QTabWidget* group) {
    active_ = group;
    status();
    followFile();
    emit activeChanged(editor());
}

void MainWindow::updateTabs(Buffer* file) {
    for (auto* group : {primary_, secondary_}) {
        for (int i = 0; i < group->count(); ++i) {
            auto* view = qobject_cast<CodeEditor*>(group->widget(i));
            const bool same = view && view->buffer() == file;
            if (!same)
                continue;
            group->setTabText(i, file->title());
            group->setTabIcon(i, fileIcon(file->name()));
            group->setTabToolTip(i, file->path);
        }
    }
    status();
}

CodeEditor* MainWindow::newFile() {
    pushLocation();
    auto* file = new Buffer(QString("Untitled-%1.cpp").arg(++serial_), this);
    track(file);
    return attach(file, active_);
}

CodeEditor* MainWindow::openFile(const QString& path, int line, int column, int length) {
    trace::Span span("editor.open");
    const trace::Scope scope(span.context());
    auto* file = findBuffer(path);
    const bool load = !file;
    if (load) {
        const auto result = readFile(path);
        if (!result) {
            span.finish("error", {{"reason", "read"}});
            tell(QFileInfo(path).fileName() + "   " + result.error);
            return nullptr;
        }
        file = new Buffer(QFileInfo(path).fileName(), this);
        file->load(path, result.file);
        track(file);
    }
    pushLocation();
    const bool focusExisting = !restoring_ && !load;
    if (focusExisting) {
        const auto openViews = views();
        const bool here =
            std::any_of(openViews.cbegin(), openViews.cend(), [this, file](auto* view) {
                return view->buffer() == file && active_->indexOf(view) >= 0;
            });
        if (!here)
            active_ = active_ == primary_ ? secondary_ : primary_;
    }
    auto* view = attach(file, active_);
    const bool move = line > 0;
    if (move)
        view->jump(line, column, length);
    if (!restoring_)
        addRecent(file->path);
    span.finish("ok", {{"kind", load ? "load" : "reuse"}});
    return view;
}

void MainWindow::splitEditor() {
    auto* source = editor();
    const bool available = source != nullptr;
    if (!available)
        return;
    auto* other = active_ == primary_ ? secondary_ : primary_;
    auto* copy = attach(source->buffer(), other);
    groups_->setSizes({1, 1});
    copy->setTextCursor(source->textCursor());
    copy->verticalScrollBar()->setValue(source->verticalScrollBar()->value());
    copy->setFocus();
}

void MainWindow::checkDisk(const QString& path) {
    auto* file = findBuffer(path);
    const bool missing = file == nullptr;
    if (missing)
        return;
    watch(file);
    const auto disk = readFile(path);
    const bool current = disk && disk.file.fingerprint == file->fingerprint;
    if (current) {
        if (file->externalChange) {
            file->externalChange = false;
            updateTabs(file);
        }
        return;
    }
    const bool clean = disk && !file->document.isModified();
    if (clean) {
        reload(file);
        tell(file->name() + " をディスクから再読み込みしました。");
        return;
    }
    file->externalChange = true;
    updateTabs(file);
    tell(file->name() + " が外部で変更または削除されました。保存時に確認します。", 8000);
}

void MainWindow::reload(Buffer* file) {
    const auto disk = readFile(file->path);
    if (!disk) {
        tell(disk.error);
        return;
    }
    QMap<CodeEditor*, int> positions;
    for (auto* v : views()) {
        const bool same = v->buffer() == file;
        if (same)
            positions[v] = v->textCursor().position();
    }
    file->load(file->path, disk.file);
    for (auto it = positions.cbegin(); it != positions.cend(); ++it)
        it.key()->select(it.value(), 0);
    watch(file);
}

bool MainWindow::save(Buffer* file, bool saveAs) {
    const bool missing = !file;
    if (missing)
        return false;
    const bool prompt = saveAs || file->path.isEmpty();
    auto target = file->path;
    if (prompt) {
        const auto suggested =
            file->path.isEmpty() ? QDir(root_).filePath(file->name()) : file->path;
        target = QFileDialog::getSaveFileName(this, "名前を付けて保存", suggested);
        const bool cancel = target.isEmpty();
        if (cancel)
            return false;
        auto* other = findBuffer(target);
        const bool blocked = other && other != file;
        if (blocked) {
            tell("保存先は別のタブで開いています。");
            return false;
        }
    }
    const bool autoFormat = settings_.value("tools/formatOnSave", false).toBool() && isCpp(target);
    if (autoFormat) {
        auto* current = file == buffer() ? editor() : nullptr;
        const bool formatted = clang_.beforeSave(file, target, current);
        if (!formatted) {
            const auto result = QMessageBox::question(
                this, "フォーマット失敗", "整形できませんでした。元の内容で保存しますか？",
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
            const bool cancelled = result != QMessageBox::Yes;
            if (cancelled)
                return false;
        }
    }
    const auto previous = file->path;
    const bool confirmedDifferent = prompt && normalizedPath(target) != previous;
    auto result = file->save(target, confirmedDifferent);
    const bool conflict = result.status == SaveStatus::Conflict;
    if (conflict) {
        QMessageBox warning(QMessageBox::Warning, "外部での変更",
                            file->name() + "\n" + result.error, QMessageBox::Cancel, this);
        auto* replace = warning.addButton("ディスクを上書き", QMessageBox::DestructiveRole);
        auto* copy = warning.addButton("別名で保存…", QMessageBox::ActionRole);
        warning.setDefaultButton(QMessageBox::Cancel);
        warning.exec();
        const bool saveCopy = warning.clickedButton() == copy;
        if (saveCopy)
            return save(file, true);
        const bool approved = warning.clickedButton() == replace;
        if (!approved)
            return false;
        result = file->save(target, true);
    }
    const bool success = result.status == SaveStatus::Saved;
    if (!success) {
        QMessageBox::warning(this, "保存できません", result.error);
        return false;
    }
    const bool renamed = previous != file->path;
    if (renamed) {
        const bool watched = watcher_.files().contains(previous);
        if (watched)
            watcher_.removePath(previous);
        emit documentClosed(previous);
        emit documentOpened(file);
        refreshIndex();
    }
    watch(file);
    addRecent(file->path);
    emit documentSaved(file);
    tell(file->name() + " を保存しました。");
    return true;
}

bool MainWindow::saveAll() {
    const auto files = documents_;
    for (auto* file : files) {
        const bool failed = file->document.isModified() && !save(file);
        if (failed)
            return false;
    }
    return true;
}

bool MainWindow::mayClose(Buffer* file) {
    const bool dirty = file->document.isModified();
    if (!dirty)
        return true;
    const auto answer = QMessageBox::question(
        this, "保存の確認", file->name() + " の変更を保存しますか？",
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    return answer == QMessageBox::Discard || (answer == QMessageBox::Save && save(file));
}

bool MainWindow::closeView(QTabWidget* group, int index) {
    auto* view = qobject_cast<CodeEditor*>(group->widget(index));
    const bool missing = !view;
    if (missing)
        return true;
    auto* file = view->buffer();
    const auto list = views();
    const bool last = std::count_if(list.cbegin(), list.cend(),
                                    [file](auto* v) { return v->buffer() == file; }) == 1;
    const bool cancelled = last && !mayClose(file);
    if (cancelled)
        return false;
    group->removeTab(index);
    view->deleteLater();
    if (last) {
        const bool watched = watcher_.files().contains(file->path);
        if (watched)
            watcher_.removePath(file->path);
        documents_.removeOne(file);
        emit documentClosed(file->path);
        file->deleteLater();
        refreshProblems();
    }
    const bool empty = group->count() == 0;
    if (empty) {
        group->hide();
        active_ = group == primary_ ? secondary_ : primary_;
    }
    const bool home = documents_.isEmpty();
    if (home)
        showHome();
    else
        activated(active_);
    return true;
}

void MainWindow::closeCurrent() {
    const bool noTabs = !editor();
    if (noTabs)
        close();
    else
        closeView(active_, active_->currentIndex());
}

void MainWindow::closeAll() {
    for (auto* group : {secondary_, primary_}) {
        while (group->count() > 0) {
            const bool proceed = closeView(group, group->currentIndex());
            if (!proceed)
                return;
        }
    }
}

void MainWindow::showHome() {
    active_ = primary_;
    deck_->removeWidget(welcome_);
    welcome_->deleteLater();
    welcome_ = makeHome();
    deck_->insertWidget(0, welcome_);
    deck_->setCurrentWidget(welcome_);
    status();
    emit activeChanged(nullptr);
}

void MainWindow::saveSession() {
    settings_.setValue("window/geometry", saveGeometry());
    settings_.setValue("window/split", mainSplit_->saveState());
    settings_.setValue("window/groups", groups_->saveState());
    settings_.setValue("window/vertical", vertical_->saveState());
    settings_.setValue("window/sidebar", !sidebar_->isHidden());
    settings_.setValue("session/root", root_);
    QVariantList tabs;
    for (auto* view : views()) {
        const auto path = view->buffer()->path;
        const bool saved = !path.isEmpty();
        if (!saved)
            continue;
        tabs.append(QVariantMap{{"path", path},
                                {"right", secondary_->indexOf(view) >= 0},
                                {"position", view->textCursor().position()},
                                {"active", view == editor()}});
    }
    settings_.setValue("session/tabs", tabs);
    settings_.sync();
}

void MainWindow::loadSession() {
    restoring_ = true;
    restoreGeometry(settings_.value("window/geometry").toByteArray());
    mainSplit_->restoreState(settings_.value("window/split").toByteArray());
    vertical_->restoreState(settings_.value("window/vertical").toByteArray());
    const auto root = settings_.value("session/root").toString();
    const bool exists = !root.isEmpty() && QDir(root).exists();
    if (exists)
        setRoot(root);
    const auto tabs = settings_.value("session/tabs").toList();
    CodeEditor* current = nullptr;
    for (const auto& item : tabs) {
        const auto tab = item.toMap();
        const auto path = tab.value("path").toString();
        const bool valid = QFileInfo(path).isFile();
        if (!valid)
            continue;
        active_ = tab.value("right").toBool() ? secondary_ : primary_;
        auto* view = openFile(path);
        const bool loaded = view != nullptr;
        if (!loaded)
            continue;
        view->select(tab.value("position").toInt(), 0);
        const bool focused = tab.value("active").toBool();
        if (focused)
            current = view;
    }
    groups_->restoreState(settings_.value("window/groups").toByteArray());
    primary_->setVisible(primary_->count() > 0);
    secondary_->setVisible(secondary_->count() > 0);
    if (current) {
        active_ = primary_->indexOf(current) >= 0 ? primary_ : secondary_;
        active_->setCurrentWidget(current);
        current->setFocus();
    }
    const bool hide = !settings_.value("window/sidebar", true).toBool();
    if (hide)
        sidebar_->hide();
    restoring_ = false;
}

void MainWindow::closeEvent(QCloseEvent* event) {
    const auto files = documents_;
    for (auto* file : files) {
        const bool allowed = mayClose(file);
        if (!allowed) {
            event->ignore();
            return;
        }
    }
    saveSession();
    event->accept();
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    const bool files = event->mimeData()->hasUrls();
    if (files)
        event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent* event) {
    const auto urls = event->mimeData()->urls();
    for (const auto& url : urls) {
        const bool local = url.isLocalFile();
        if (local)
            openPath(url.toLocalFile());
    }
    event->acceptProposedAction();
}

void MainWindow::tell(const QString& message, int timeout) {
    statusText_->setText(message);
    statusText_->setToolTip(message);
    messageTimer_.start(timeout);
}

void MainWindow::status() {
    auto* view = editor();
    const bool present = view != nullptr;
    for (auto* b : {position_, spacing_, encoding_, lineEnding_, language_, renderer_})
        b->setVisible(present);
    const auto folder = QFileInfo(root_).fileName();
    const auto suffix = root_.isEmpty() ? QString{} : "  —  " + folder;
    if (!present) {
        setWindowTitle("CppCode" + suffix);
        return;
    }
    const auto* file = view->buffer();
    setWindowTitle(file->title() + suffix + "  —  CppCode");
    const auto cursor = view->textCursor();
    const int count = view->caretCount();
    auto location =
        QString("行 %1、列 %2").arg(cursor.blockNumber() + 1).arg(cursor.positionInBlock() + 1);
    const bool multi = count > 1;
    if (multi)
        location += QString("  ×%1").arg(count);
    position_->setText(location);
    spacing_->setText(QString("スペース %1").arg(options_.spaces));
    encoding_->setText(encodingName(file->encoding));
    lineEnding_->setText(eolName(file->eol));
    language_->setText(languageName(file->name()));
    renderer_->setText(view->renderer());
    renderer_->setToolTip(view->rendererDetail());
    const auto relative =
        file->path.isEmpty() ? file->name() : QDir(root_).relativeFilePath(file->path);
    auto path = relative;
    path.replace("/", "   ›   ");
    breadcrumb_->setText(root_.isEmpty() ? path : folder + "   ›   " + path);
    breadcrumb_->setToolTip(file->path);
}

void MainWindow::appendOutput(const QString& text) {
    auto cursor = output_->textCursor();
    cursor.movePosition(QTextCursor::End);
    cursor.insertText(text);
    output_->setTextCursor(cursor);
    output_->ensureCursorVisible();
}

void MainWindow::refreshProblems() {
    problems_->clear();
    int errors = 0;
    int warnings = 0;
    const auto addIssue = [&](const Diagnostic& d, Buffer* file) {
        const bool error = d.severity == Severity::Error;
        const bool warning = d.severity == Severity::Warning;
        errors += error;
        warnings += warning;
        auto* item = new QTreeWidgetItem(
            problems_,
            {d.message, d.path.isEmpty() && file ? file->name() : QFileInfo(d.path).fileName(),
             QString("%1:%2").arg(d.line).arg(d.column), d.source});
        item->setIcon(0, icon(error     ? "error"
                              : warning ? "warning"
                                        : "info",
                              error     ? colors().red
                              : warning ? colors().yellow
                                        : colors().blue));
        item->setData(0, Qt::UserRole, d.path);
        item->setData(1, Qt::UserRole, d.line);
        item->setData(2, Qt::UserRole, d.column);
        item->setData(3, Qt::UserRole, QVariant::fromValue(file));
        item->setToolTip(0, d.message);
        item->setToolTip(1, d.path);
    };
    for (auto* file : std::as_const(documents_))
        for (const auto& issue : file->issues())
            addIssue(issue, file);
    for (const auto& entries : std::as_const(buildIssues_))
        for (const auto& issue : entries)
            addIssue(issue, nullptr);
    const int count = problems_->topLevelItemCount();
    const bool empty = count == 0;
    if (empty) {
        auto* row = new QTreeWidgetItem(problems_, {"検出された問題はありません"});
        row->setIcon(0, icon("check", colors().accent));
    }
    bottom_->setTabText(bottom_->indexOf(problems_),
                        empty ? "問題" : QString("問題  %1").arg(count));
    issues_->setText(QString("%1    △ %2").arg(errors).arg(warnings));
}
} // namespace cppcode
