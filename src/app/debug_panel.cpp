#include "app/icons.hpp"
#include "app/main_window.hpp"
#include "app/theme.hpp"

#include <QBoxLayout>
#include <QFileInfo>
#include <QLabel>
#include <QPlainTextEdit>
#include <QToolButton>
#include <QTreeWidget>

namespace cppcode {
namespace {
QString statusLabel(Debugger::State state) {
    switch (state) {
    case Debugger::State::Idle:
        return "デバッグを開始";
    case Debugger::State::Starting:
        return "起動中";
    case Debugger::State::Running:
        return "実行中";
    case Debugger::State::Paused:
        return "一時停止中";
    case Debugger::State::Stopping:
        return "終了中";
    }
    return {};
}

QTreeWidget* tree(QVBoxLayout* box, const QString& name, const QString& title, bool expand,
                  int stretch) {
    box->addWidget(label(title, "heading"));
    auto* view = new QTreeWidget;
    view->setObjectName(name);
    view->setAccessibleName(title);
    view->setHeaderHidden(true);
    view->setRootIsDecorated(expand);
    view->setIndentation(14);
    view->setTextElideMode(Qt::ElideMiddle);
    view->setUniformRowHeights(true);
    box->addWidget(view, stretch);
    return view;
}

QTreeWidgetItem* variable(const QJsonObject& item) {
    auto* row = new QTreeWidgetItem;
    const auto name = item["name"].toString();
    const auto value = item["value"].toString();
    const int reference = item["variablesReference"].toInt();
    const bool nested = reference > 0;
    if (nested) {
        row->setData(0, Qt::UserRole, reference);
        row->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
    }
    const auto text = value.isEmpty() ? name : name + "  =  " + value;
    row->setText(0, text.left(1024));
    row->setToolTip(0, (item["type"].toString() + "  " + text.left(4096)).toHtmlEscaped());
    return row;
}

class DebugPanel final : public QWidget {
public:
    DebugPanel(MainWindow* window, Debugger* debugger) : window_(window), debugger_(debugger) {
        auto* layout = new QVBoxLayout(this);
        layout->setSpacing(4);
        layout->setContentsMargins(9, 0, 8, 6);
        status_ = label("", "muted");
        status_->setObjectName("debugStatus");
        layout->addWidget(status_);
        auto* row = new QHBoxLayout;
        row->setSpacing(2);
        for (const auto* name :
             {"debug", "debugPause", "stepOver", "stepIn", "stepOut", "debugStop"}) {
            auto* action = window->findChild<QAction*>("cmd-" + QString(name));
            auto* button = toolButton(action->property("debugIcon").toString(), action->text());
            button->setObjectName("debug-" + QString(name));
            connect(button, &QToolButton::clicked, action, &QAction::trigger);
            connect(action, &QAction::changed, button,
                    [button, action] { button->setEnabled(action->isEnabled()); });
            row->addWidget(button);
        }
        row->addStretch();
        layout->addLayout(row);
        vars_ = tree(layout, "debugVariables", "変数", true, 5);
        stack_ = tree(layout, "debugStack", "コールスタック", false, 4);
        points_ = tree(layout, "debugBreakpoints", "ブレークポイント", false, 3);
        connect(stack_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item) {
            vars_->clear();
            debugger_->selectFrame(item->data(0, Qt::UserRole).toInt());
        });
        connect(points_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item) {
            window_->openFile(item->data(0, Qt::UserRole).toString(),
                              item->data(0, Qt::UserRole + 1).toInt());
        });
        connect(vars_, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem* row) {
            const bool loaded = row->data(0, Qt::UserRole + 1).toBool();
            if (!loaded) {
                row->setData(0, Qt::UserRole + 1, true);
                debugger_->expand(row->data(0, Qt::UserRole).toInt());
            }
        });
        connect(debugger_, &Debugger::stateChanged, this, [this] { updateState(); });
        connect(debugger_, &Debugger::framesChanged, this, [this] { updateFrames(); });
        connect(debugger_, &Debugger::scopes, this, [this](const QJsonArray& scopes) {
            vars_->clear();
            for (const auto& entry : scopes)
                vars_->addTopLevelItem(variable(entry.toObject()));
            const bool locals = vars_->topLevelItemCount() > 0;
            if (locals)
                vars_->topLevelItem(0)->setExpanded(true);
        });
        connect(debugger_, &Debugger::variables, this,
                [this](int reference, const QJsonArray& variables) {
                    for (QTreeWidgetItemIterator it(vars_); *it; ++it) {
                        auto* row = *it;
                        const bool requested = row->data(0, Qt::UserRole).toInt() == reference &&
                                               row->data(0, Qt::UserRole + 1).toBool() &&
                                               row->childCount() == 0;
                        if (!requested)
                            continue;
                        for (const auto& value : variables)
                            row->addChild(variable(value.toObject()));
                        row->setChildIndicatorPolicy(
                            QTreeWidgetItem::DontShowIndicatorWhenChildless);
                    }
                });
        updateState();
    }

    void showPoints(const Debugger::Breakpoints& entries) {
        points_->clear();
        for (auto it = entries.cbegin(); it != entries.cend(); ++it) {
            for (int line : it.value()) {
                auto* item = new QTreeWidgetItem(points_);
                item->setText(0, QFileInfo(it.key()).fileName() + "  ·  " + QString::number(line));
                item->setIcon(0, icon("bug", colors().red));
                item->setToolTip(0, it.key().toHtmlEscaped());
                item->setData(0, Qt::UserRole, it.key());
                item->setData(0, Qt::UserRole + 1, line);
            }
        }
    }

private:
    void updateState() {
        const auto state = debugger_->state();
        status_->setText(statusLabel(state));
        for (const auto* id :
             {"debug", "debugPause", "stepOver", "stepIn", "stepOut", "debugStop"}) {
            auto* action = window_->findChild<QAction*>("cmd-" + QString(id));
            const QString name(id);
            const bool enabled =
                name == "debug"
                    ? (state == Debugger::State::Idle || state == Debugger::State::Paused)
                : name == "debugPause" ? state == Debugger::State::Running
                : name == "debugStop"  ? debugger_->active() && state != Debugger::State::Stopping
                                       : state == Debugger::State::Paused;
            action->setEnabled(enabled);
        }
    }
    void updateFrames() {
        stack_->clear();
        vars_->clear();
        for (const auto& entry : debugger_->frames()) {
            const auto frame = entry.toObject();
            const auto path = frame["source"].toObject()["path"].toString();
            auto* row = new QTreeWidgetItem(stack_);
            const auto location = path.isEmpty() ? QString{}
                                                 : "  ·  " + QFileInfo(path).fileName() + ":" +
                                                       QString::number(frame["line"].toInt());
            const auto name = frame["name"].toString();
            row->setText(0, name + location);
            row->setToolTip(0, (name + "\n" + path).toHtmlEscaped());
            row->setData(0, Qt::UserRole, frame["id"].toInt());
        }
        const bool stopped = stack_->topLevelItemCount() > 0;
        if (stopped)
            stack_->setCurrentItem(stack_->topLevelItem(0));
    }
    MainWindow* window_;
    Debugger* debugger_;
    QLabel* status_;
    QTreeWidget* vars_;
    QTreeWidget* stack_;
    QTreeWidget* points_;
};
} // namespace

Debugger::Breakpoints MainWindow::breakpoints() const {
    Debugger::Breakpoints result;
    for (auto* file : documents_) {
        const auto lines = file->breakpoints();
        const bool installed = !file->path.isEmpty() && !lines.isEmpty();
        if (installed)
            result.insert(file->path, lines);
    }
    return result;
}

void MainWindow::launchDebug(const QString& program, const QString& directory) {
    activity("debugView");
    showPanel("debugConsole", false);
    debugger_.start(program, directory, breakpoints());
}

void MainWindow::setupDebug() {
    command(
        "表示", "debugView", "実行とデバッグ", "Ctrl+Shift+D",
        [this] { activity("debugView", true); }, "bug");
    const auto add = [this](const QString& id, const QString& title, const QString& key,
                            const QString& icon, const auto& handler) {
        auto* action = command("実行", id, title, key, handler, icon);
        action->setProperty("debugIcon", icon);
    };
    add("debug", "デバッグ開始 / 続行", "F5", "play", [this] {
        const bool paused = debugger_.state() == Debugger::State::Paused;
        if (paused)
            debugger_.resume();
        else
            startBuild(defaultTask(), true);
    });
    add("debugPause", "一時停止", "F6", "pause", [this] { debugger_.pause(); });
    add("stepOver", "ステップオーバー", "F10", "forward",
        [this] { debugger_.resume(Debugger::Motion::Next); });
    add("stepIn", "ステップイン", "F11", "down",
        [this] { debugger_.resume(Debugger::Motion::StepIn); });
    add("stepOut", "ステップアウト", "Shift+F11", "up",
        [this] { debugger_.resume(Debugger::Motion::StepOut); });
    add("debugStop", "デバッグを停止", "Shift+F5", "stop", [this] { debugger_.stop(); });
    command(
        "実行", "breakpoint", "ブレークポイントの切り替え", "F9",
        [this] {
            auto* view = editor();
            if (view)
                view->buffer()->toggleBreakpoint(view->textCursor().blockNumber() + 1);
        },
        "bug");

    auto* panel = new DebugPanel(this, &debugger_);
    registerActivity("debugView", "実行とデバッグ", "bug", panel);
    auto* console = new QPlainTextEdit;
    console->setObjectName("debugConsole");
    console->setFont(editorFont(13));
    console->setReadOnly(true);
    console->setMaximumBlockCount(10000);
    registerPanel("debugConsole", "デバッグ コンソール", console);
    const auto print = [console](const QString& text) {
        auto cursor = console->textCursor();
        cursor.movePosition(QTextCursor::End);
        cursor.insertText(text);
        console->setTextCursor(cursor);
    };
    connect(&debugger_, &Debugger::output, console, print);
    connect(&debugger_, &Debugger::failure, this, [this, print](const QString& error) {
        tell(error);
        print(error + "\n");
        showPanel("debugConsole", false);
    });
    connect(&debugger_, &Debugger::exited, this, [this, print](int code) {
        const auto text = QString("デバッグ終了（コード %1）").arg(code);
        print("\n" + text + "\n");
        tell(text);
    });
    connect(&debugger_, &Debugger::stoppedAt, this,
            [this](const QString& file, int line, int column) {
                auto* opened = openFile(file, line, column);
                for (auto* view : views())
                    view->setExecutionLine(opened && view->buffer() == opened->buffer() ? line : 0);
            });
    connect(&debugger_, &Debugger::framesChanged, this, [this] {
        const bool cleared = debugger_.frames().isEmpty();
        if (cleared)
            for (auto* view : views())
                view->setExecutionLine(0);
    });
    connect(this, &MainWindow::documentOpened, panel, [this, panel](Buffer* file) {
        const auto update = [this, panel, file] {
            panel->showPoints(breakpoints());
            debugger_.updateBreakpoints(file->path, file->breakpoints());
        };
        const bool connected = file->property("breakpointsConnected").toBool();
        if (!connected) {
            file->setProperty("breakpointsConnected", true);
            connect(file, &Buffer::breakpointsChanged, panel, update);
        }
        const bool hasPoints = !file->breakpoints().isEmpty();
        if (hasPoints)
            update();
    });
    connect(this, &MainWindow::documentClosed, panel, [this, panel](const QString& path) {
        panel->showPoints(breakpoints());
        debugger_.updateBreakpoints(path, {});
    });
    connect(this, &MainWindow::workspaceChanged, &debugger_, &Debugger::stop);
}
} // namespace cppcode
