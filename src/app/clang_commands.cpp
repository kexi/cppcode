#include "app/icons.hpp"
#include "app/main_window.hpp"

#include <QBoxLayout>
#include <QMenu>
#include <QToolButton>
#include <QTreeWidget>

namespace cppcode {
void MainWindow::createClangCommands() {
    command(
        "編集", "format", "clang-format でドキュメントを整形", "Alt+Shift+F",
        [this] { clang_.format(editor(), root_); }, "code");
    command(
        "編集", "formatSelection", "clang-format で選択した行を整形", "Ctrl+K, Ctrl+F",
        [this] { clang_.format(editor(), root_, true); }, "code");
    menus_.value("実行")->menuAction()->setVisible(true);
    command(
        "実行", "tidy", "clang-tidy で検査", "Ctrl+Alt+T",
        [this] { clang_.inspect(buffer(), root_); }, "check");
    command("実行", "stopClang", "整形・検査を中止", {}, [this] { clang_.stop(); }, "stop");
    command("移動", "nextProblem", "次の問題", "F8", [this] { navigateProblem(1); }, "warning");
    command(
        "移動", "previousProblem", "前の問題", "Shift+F8", [this] { navigateProblem(-1); },
        "warning");
    for (const auto* id : {"format", "tidy"}) {
        const auto entry = actions_.value(id);
        auto* btn = toolButton(entry.icon, entry.action->text(), this);
        btn->setObjectName("top-" + QString(id));
        topActions_->addWidget(btn);
        connect(btn, &QToolButton::clicked, entry.action, &QAction::trigger);
        connect(this, &MainWindow::activeChanged, btn,
                [btn](CodeEditor* view) { btn->setEnabled(view != nullptr); });
    }
    connect(&clang_, &ClangTools::message, this, [this](const QString& text) { tell(text, 9000); });
    connect(&clang_, &ClangTools::output, this, [this](const QString& text) {
        appendOutput(text);
        showPanel("output", false);
    });
    connect(&clang_, &ClangTools::inspected, this, [this](Buffer* file) {
        const bool active = file == buffer();
        if (active)
            showPanel("problems", false);
    });
    connect(this, &MainWindow::documentSaved, this, [this](Buffer* file) {
        const bool enabled =
            settings_.value("tools/tidyOnSave", false).toBool() && isCpp(file->name());
        if (enabled)
            clang_.inspect(file, root_);
    });
}

void MainWindow::openProblem(int row) {
    auto* item = problems_->topLevelItem(row);
    const bool valid = item && item->data(1, Qt::UserRole).isValid();
    if (!valid)
        return;
    const auto path = item->data(0, Qt::UserRole).toString();
    const auto line = item->data(1, Qt::UserRole).toInt();
    const auto column = item->data(2, Qt::UserRole).toInt();
    auto* source = item->data(3, Qt::UserRole).value<Buffer*>();
    const bool named = !path.isEmpty();
    if (named)
        openFile(path, line, column);
    else if (source)
        attach(source, active_)->jump(line, column);
}

void MainWindow::navigateProblem(int delta) {
    const int count = problems_->topLevelItemCount();
    const bool none = !count || !problems_->topLevelItem(0)->data(1, Qt::UserRole).isValid();
    if (none) {
        tell("検出された問題はありません。");
        return;
    }
    const auto index = problems_->indexOfTopLevelItem(problems_->currentItem());
    const auto start = index < 0 && delta < 0 ? 0 : index;
    const int row = (start + count + delta) % count;
    problems_->setCurrentItem(problems_->topLevelItem(row));
    openProblem(row);
}
} // namespace cppcode
