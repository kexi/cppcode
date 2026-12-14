#include "app/icons.hpp"
#include "app/main_window.hpp"
#include "app/theme.hpp"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QInputDialog>
#include <QMenuBar>
#include <QMessageBox>
#include <QRegularExpression>
#include <QStackedWidget>
#include <QTabWidget>
#include <QToolButton>

namespace cppcode {
QAction* MainWindow::command(const QString& group, const QString& id, const QString& title,
                             const QString& shortcut, const std::function<void()>& callback,
                             const QString& symbol) {
    auto* action = new QAction(title, this);
    action->setObjectName("cmd-" + id);
    const auto key = settings_.value("shortcuts/" + id, shortcut).toString();
    const bool assigned = !key.isEmpty();
    if (assigned)
        action->setShortcut(QKeySequence(key));
    action->setProperty("defaultKey", shortcut);
    action->setShortcutVisibleInContextMenu(true);
    connect(action, &QAction::triggered, this, [id, callback] {
        trace::Span command("command", {{"command", id}});
        const trace::Scope scope(command.context());
        callback();
        command.finish();
    });
    addAction(action);
    auto* menu = menus_.value(group);
    if (menu)
        menu->addAction(action);
    actions_.insert(id, {action, group, symbol});
    return action;
}

void MainWindow::runCommand(const QString& id) {
    const auto action = actions_.value(id);
    const bool ready = action.action && action.action->isEnabled();
    if (ready)
        action.action->trigger();
    else
        tell("このコマンドは現在使用できません。");
}

void MainWindow::createCommands() {
    for (const auto* group :
         {"ファイル", "編集", "選択", "表示", "移動", "実行", "ターミナル", "拡張機能", "ヘルプ"})
        menus_[group] = menuBar()->addMenu(group);
    command("ファイル", "new", "新しいファイル", "Ctrl+N", [this] { newFile(); }, "new");
    command("ファイル", "open", "ファイルを開く…", "Ctrl+O", [this] { chooseFile(); }, "file");
    command(
        "ファイル", "folder", "フォルダーを開く…", "Ctrl+K, Ctrl+O", [this] { chooseFolder(); },
        "folder");
    recents_ = menus_.value("ファイル")->addMenu("最近開いた項目");
    menus_.value("ファイル")->addSeparator();
    command("ファイル", "save", "保存", "Ctrl+S", [this] { save(buffer()); }, "save");
    command(
        "ファイル", "saveAs", "名前を付けて保存…", "Ctrl+Shift+S", [this] { save(buffer(), true); },
        "save");
    command("ファイル", "saveAll", "すべて保存", "Ctrl+K, S", [this] { saveAll(); }, "save");
    command(
        "ファイル", "reload", "ディスクから再読み込み", {},
        [this] {
            auto* file = buffer();
            const bool valid = file && !file->path.isEmpty();
            if (!valid)
                return;
            const bool ok =
                !file->document.isModified() ||
                QMessageBox::question(this, "再読み込み", "未保存の変更を破棄して読み直しますか？",
                                      QMessageBox::Yes | QMessageBox::Cancel,
                                      QMessageBox::Cancel) == QMessageBox::Yes;
            if (ok)
                reload(file);
        },
        "refresh");
    command("ファイル", "encoding", "文字コードを変更…", {}, [this] {
        auto* f = buffer();
        if (!f)
            return;
        QStringList names;
        for (auto e : {Encoding::Utf8, Encoding::Utf8Bom, Encoding::Utf16LE, Encoding::Utf16BE})
            names << encodingName(e);
        const auto choice = QInputDialog::getItem(this, "文字コード", "次回保存時の文字コード",
                                                  names, static_cast<int>(f->encoding), false);
        const int index = static_cast<int>(names.indexOf(choice));
        const bool selected = index >= 0;
        if (selected)
            f->changeMetadata(static_cast<Encoding>(index), f->eol);
    });
    command("ファイル", "eol", "改行コードを変更…", {}, [this] {
        auto* f = buffer();
        if (!f)
            return;
        const QStringList names{"LF", "CRLF", "CR"};
        const auto choice = QInputDialog::getItem(this, "改行コード", "次回保存時の改行コード",
                                                  names, static_cast<int>(f->eol), false);
        const int index = static_cast<int>(names.indexOf(choice));
        const bool selected = index >= 0;
        if (selected)
            f->changeMetadata(f->encoding, static_cast<Eol>(index));
    });
    menus_.value("ファイル")->addSeparator();
    command("ファイル", "close", "エディタを閉じる", "Ctrl+W", [this] { closeCurrent(); }, "close");
    command(
        "ファイル", "closeAll", "すべて閉じる", "Ctrl+K, Ctrl+W", [this] { closeAll(); }, "close");
    auto* preferences =
        command("ファイル", "settings", "設定…", "Ctrl+,", [this] { settingsDialog(); }, "gear");
    preferences->setMenuRole(QAction::PreferencesRole);
    auto* quit = command("ファイル", "quit", "CppCode を終了", "Ctrl+Q", [this] { close(); });
    quit->setMenuRole(QAction::QuitRole);
    const auto addEdit = [this](const QString& id, const QString& title, const QString& keys,
                                auto fn) {
        command("編集", id, title, keys, [this, fn] {
            auto* current = editor();
            if (current)
                (current->*fn)();
        });
    };
    addEdit("undo", "元に戻す", "Ctrl+Z", &CodeEditor::undo);
    addEdit("redo", "やり直す", "Ctrl+Shift+Z", &CodeEditor::redo);
    addEdit("cut", "切り取り", "Ctrl+X", &CodeEditor::cut);
    addEdit("copy", "コピー", "Ctrl+C", &CodeEditor::copy);
    addEdit("paste", "貼り付け", "Ctrl+V", &CodeEditor::paste);
    addEdit("comment", "行コメントを切り替え", "Ctrl+/", &CodeEditor::toggleComment);
    addEdit("duplicate", "行を複製", "Alt+Shift+Down", &CodeEditor::duplicateLines);
    addEdit("deleteLine", "行を削除", "Ctrl+Shift+K", &CodeEditor::deleteLines);
    command(
        "編集", "up", "行を上へ移動", "Alt+Up",
        [this] {
            if (auto* view = editor())
                view->moveLines(-1);
        },
        "up");
    command(
        "編集", "down", "行を下へ移動", "Alt+Down",
        [this] {
            if (auto* view = editor())
                view->moveLines(1);
        },
        "down");
    command("選択", "selectAll", "すべて選択", "Ctrl+A", [this] {
        if (auto* view = editor())
            view->selectAll();
    });
    command("選択", "nextMatch", "次の一致を選択に追加", "Ctrl+D", [this] {
        if (auto* view = editor())
            view->addOccurrence();
    });
    command("選択", "allMatches", "一致するすべてを選択", "Ctrl+Shift+L", [this] {
        if (auto* view = editor())
            view->addOccurrence(true);
    });
    command(
        "表示", "palette", "コマンドパレット…", "Ctrl+Shift+P", [this] { palette(); }, "chevron");
    command(
        "表示", "explorer", "エクスプローラー", "Ctrl+Shift+E", [this] { activity("explorer"); },
        "files");
    command(
        "表示", "sidebar", "サイドバーを切り替え", "Ctrl+B",
        [this] {
            for (auto it = activities_.cbegin(); it != activities_.cend(); ++it) {
                const bool current = pages_->currentWidget() == it.value().view;
                if (current) {
                    activity(it.key(), true);
                    break;
                }
            }
        },
        "side");
    command("表示", "split", "エディタを分割", "Ctrl+\\", [this] { splitEditor(); }, "split");
    command("表示", "panel", "パネルを切り替え", "Ctrl+J", [this] { togglePanel(); }, "panel");
    command(
        "表示", "problems", "問題", "Ctrl+Shift+M", [this] { showPanel("problems"); }, "warning");
    command("表示", "output", "出力", "Ctrl+Shift+U", [this] { showPanel("output"); }, "terminal");
    command("表示", "clearOutput", "出力をクリア", {}, [this] { output_->clear(); });
    command("表示", "fold", "現在行を折りたたむ・展開する", "Ctrl+Alt+[", [this] {
        if (auto* view = editor())
            view->toggleFold(editor()->textCursor().blockNumber());
    });
    command("表示", "unfoldAll", "すべて展開", "Ctrl+K, Ctrl+J", [this] {
        if (auto* view = editor())
            view->unfoldAll();
    });
    const auto toggle = [this](QString id, QString title, QString key, bool EditorOptions::* flag) {
        command("表示", id, title, key, [this, flag] {
            options_.*flag = !(options_.*flag);
            applyOptions();
        });
    };
    toggle("wrap", "右端での折り返し", "Alt+Z", &EditorOptions::wrap);
    toggle("map", "ミニマップを切り替え", {}, &EditorOptions::miniMap);
    toggle("numbers", "行番号を切り替え", {}, &EditorOptions::lineNumbers);
    toggle("gpu", "Metal 4 の使用を切り替え", {}, &EditorOptions::gpu);
    command(
        "表示", "theme", "配色を切り替え", {},
        [this] {
            setTheme(colors().light ? "Midnight" : "Paper");
            applyOptions();
        },
        "settings");
    const auto zoom = [this](int delta) {
        options_.fontSize = std::clamp(delta == 0 ? 15 : options_.fontSize + delta, 9, 42);
        applyOptions();
    };
    command("表示", "zoomIn", "文字を拡大", "Ctrl+=", [zoom] { zoom(1); }, "add");
    command("表示", "zoomOut", "文字を縮小", "Ctrl+-", [zoom] { zoom(-1); }, "minus");
    command("表示", "zoomReset", "文字サイズを戻す", "Ctrl+0", [zoom] { zoom(0); });
    command("移動", "quick", "クイックオープン…", "Ctrl+P", [this] { quickOpen(); }, "search");
    command("移動", "line", "行と列に移動…", "Ctrl+G", [this] { goToLine(); });
    command("移動", "back", "戻る", "Alt+Left", [this] { navigate(-1); }, "back");
    command("移動", "forward", "進む", "Alt+Right", [this] { navigate(1); }, "forward");
    const auto cycle = [this](int step) {
        const int count = active_->count();
        const bool valid = count > 0;
        if (valid)
            active_->setCurrentIndex((active_->currentIndex() + step + count) % count);
    };
    command("移動", "nextTab", "次のタブ", "Ctrl+Tab", [cycle] { cycle(1); });
    command("移動", "previousTab", "前のタブ", "Ctrl+Shift+Tab", [cycle] { cycle(-1); });
    command(
        "移動", "fileInfo", "ファイル情報", {},
        [this] {
            const auto* file = buffer();
            if (!file)
                return;
            QMessageBox::information(this, file->name(),
                                     QString("%1\n%2  ·  %3  ·  %4\n%5 行")
                                         .arg(file->path, languageName(file->name()),
                                              encodingName(file->encoding), eolName(file->eol))
                                         .arg(file->document.blockCount()));
        },
        "info");
    auto* about = command(
        "ヘルプ", "about", "CppCode について", {},
        [this] {
            QMessageBox::about(this, "CppCode",
                               "CppCode  " + QCoreApplication::applicationVersion() +
                                   "\nC++20  ·  Qt " + qVersion());
        },
        "logo");
    about->setMenuRole(QAction::AboutRole);
    command("ヘルプ", "commands", "すべてのコマンドを表示", "F1", [this] { palette(); });
    for (const auto* group : {"実行", "ターミナル", "拡張機能"})
        menus_.value(group)->menuAction()->setVisible(false);
}

void MainWindow::palette() {
    QList<Choice> items;
    for (auto it = actions_.cbegin(); it != actions_.cend(); ++it) {
        auto* a = it->action;
        const bool active = a->isEnabled();
        if (!active)
            continue;
        items.push_back({it.key(), a->text(), it->group, it->icon,
                         a->shortcut().toString(QKeySequence::NativeText)});
    }
    auto* picker = new Picker(this, "コマンドを検索", std::move(items),
                              [this](const auto& id, const auto&) { runCommand(id); });
    picker->popup();
}

void MainWindow::quickOpen() {
    const bool empty = files_.isEmpty() && root_.isEmpty();
    if (empty) {
        chooseFile();
        return;
    }
    const bool loading = files_.isEmpty() && indexing_;
    if (loading) {
        tell("ファイルを検索しています…");
        connect(this, &MainWindow::indexChanged, this, &MainWindow::quickOpen,
                Qt::SingleShotConnection);
        return;
    }
    QList<Choice> items;
    const QDir root(root_);
    for (const auto& path : std::as_const(files_)) {
        const auto rel = root.relativeFilePath(path);
        const QFileInfo info(rel);
        items.push_back(
            {rel, info.fileName(), info.path() == "." ? QString{} : info.path(), {}, {}});
    }
    auto* picker = new Picker(
        this, "ファイル名を入力  ·  main.cpp:42:5", std::move(items),
        [this, root](const QString& id, const QString& query) {
            static const QRegularExpression location(R"(:(\d+)(?::(\d+))?$)");
            const auto match = location.match(query);
            openFile(root.absoluteFilePath(id), match.captured(1).toInt(),
                     std::max(1, match.captured(2).toInt()));
        },
        true);
    picker->popup();
}

void MainWindow::goToLine() {
    auto* view = editor();
    if (!view)
        return;
    const auto pos = QInputDialog::getText(
        this, "行と列に移動", QString("行番号 または 行:列  (1–%1)").arg(view->blockCount()));
    static const QRegularExpression location(R"(^(\d+)(?::(\d+))?$)");
    const auto match = location.match(pos.trimmed());
    const bool valid = match.hasMatch();
    if (valid) {
        pushLocation();
        view->jump(match.captured(1).toInt(), std::max(1, match.captured(2).toInt()));
        view->setFocus();
    }
}

void MainWindow::pushLocation() {
    const bool skip = navigating_ || restoring_ || !buffer() || buffer()->path.isEmpty();
    if (skip)
        return;
    const auto cursor = editor()->textCursor();
    Location point{buffer()->path, cursor.blockNumber() + 1, cursor.positionInBlock() + 1};
    const bool same = historyIndex_ >= 0 && history_[historyIndex_].path == point.path &&
                      history_[historyIndex_].line == point.line &&
                      history_[historyIndex_].column == point.column;
    if (same)
        return;
    history_.resize(historyIndex_ + 1);
    history_.append(point);
    const bool discard = history_.size() > 200;
    if (discard)
        history_.removeFirst();
    historyIndex_ = static_cast<int>(history_.size()) - 1;
}

void MainWindow::navigate(int delta) {
    const bool back = delta < 0;
    if (back)
        pushLocation();
    const int next = historyIndex_ + delta;
    const bool valid = next >= 0 && next < history_.size();
    if (!valid)
        return;
    historyIndex_ = next;
    openLocation(history_.at(next));
}

void MainWindow::openLocation(const Location& loc) {
    navigating_ = true;
    openFile(loc.path, loc.line, loc.column);
    navigating_ = false;
}
} // namespace cppcode
