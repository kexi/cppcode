#include "app/icons.hpp"
#include "app/main_window.hpp"
#include "editor/terminal.hpp"

#include <QBoxLayout>
#include <QComboBox>
#include <QDir>
#include <QMenu>
#include <QPushButton>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTabWidget>
#include <QToolButton>

namespace cppcode {
class TerminalPanel final : public QWidget {
public:
    explicit TerminalPanel(MainWindow* window) {
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(4, 0, 4, 2);
        layout->setSpacing(0);
        auto* row = new QHBoxLayout;
        list_ = new QComboBox;
        list_->setObjectName("terminalList");
        list_->setAccessibleName("ターミナル一覧");
        list_->setMinimumWidth(155);
        row->addWidget(list_);
        row->addStretch(1);
        const auto action = [&](const QString& iconName, const QString& name, const QString& id) {
            auto* button = toolButton(iconName, name);
            button->setObjectName(id);
            connect(button, &QToolButton::clicked, this, [window, id] { window->runCommand(id); });
            row->addWidget(button);
        };
        action("add", "新しいターミナル", "terminalNew");
        action("minus", "画面をクリア", "terminalClear");
        action("close", "現在のターミナルを終了", "terminalClose");
        layout->addLayout(row);
        views_ = new QStackedWidget;
        auto* empty = new QWidget;
        auto* box = new QVBoxLayout(empty);
        auto* start = new QPushButton(icon("terminal"), "新しいターミナル");
        box->addWidget(start, 0, Qt::AlignCenter);
        views_->addWidget(empty);
        layout->addWidget(views_, 1);
        connect(start, &QPushButton::clicked, this,
                [window] { window->runCommand("terminalNew"); });
        connect(list_, &QComboBox::currentIndexChanged, this, [this](int index) {
            views_->setCurrentIndex(index + 1);
            setFocusProxy(views_->currentWidget());
            const bool selected = index >= 0;
            if (selected)
                views_->currentWidget()->setFocus();
        });
    }
    Terminal* current() const {
        return qobject_cast<Terminal*>(views_->currentWidget());
    }
    Terminal* create(const QString& program) {
        auto* terminal = new Terminal;
        views_->addWidget(terminal);
        const auto name = QString("%1  ·  %2").arg(++serial_).arg(QFileInfo(program).fileName());
        list_->addItem(name);
        list_->setCurrentIndex(list_->count() - 1);
        connect(terminal, &Terminal::exited, this, [this, terminal, name](int code) {
            const int index = views_->indexOf(terminal) - 1;
            const bool retained = index >= 0;
            if (retained)
                list_->setItemText(index, name + QString("  終了 (%1)").arg(code));
        });
        return terminal;
    }
    void remove() {
        auto* terminal = current();
        if (!terminal)
            return;
        const int index = list_->currentIndex();
        views_->removeWidget(terminal);
        list_->removeItem(index);
        views_->setCurrentIndex(list_->currentIndex() + 1);
        setFocusProxy(views_->currentWidget());
        terminal->stop();
        terminal->deleteLater();
    }

private:
    QComboBox* list_;
    QStackedWidget* views_;
    int serial_ = 0;
};

Terminal* MainWindow::startTerminal(const QString& program, const QStringList& arguments,
                                    const QString& directory) {
    showPanel("terminal", false);
    auto* terminal = terminal_->create(program);
    connect(terminal, &Terminal::failed, this, [this](const QString& reason) {
        appendOutput(reason);
        tell(reason);
    });
    terminal->setFocus();
    terminal->start(program, arguments, directory);
    return terminal;
}

void MainWindow::setupTerminal() {
    terminal_ = new TerminalPanel(this);
    registerPanel("terminal", "ターミナル", terminal_);
    menus_.value("ターミナル")->menuAction()->setVisible(true);
    const auto create = [this] {
        auto shell = qEnvironmentVariable("SHELL");
        const bool valid = QFileInfo(shell).isAbsolute() && QFileInfo(shell).isExecutable();
        if (!valid)
            shell = QStandardPaths::findExecutable("sh");
        const auto folder = root_.isEmpty() ? QDir::homePath() : root_;
        startTerminal(shell, {"-i"}, folder);
    };
    command(
        "ターミナル", "terminal", "ターミナルの表示切り替え", "Ctrl+`",
        [this, create] {
            auto* current = terminal_->current();
            if (!current) {
                create();
                return;
            }
            const bool active = terminal_->isVisible() && current->hasFocus();
            if (active)
                togglePanel();
            else
                showPanel("terminal");
        },
        "terminal");
    command("ターミナル", "terminalNew", "新しいターミナル", "Ctrl+Shift+`", create, "add");
    command("ターミナル", "terminalClear", "ターミナルをクリア", {}, [this] {
        auto* current = terminal_->current();
        if (current)
            current->clear();
    });
    command(
        "ターミナル", "terminalClose", "現在のターミナルを終了", {},
        [this] { terminal_->remove(); }, "close");
}
} // namespace cppcode
