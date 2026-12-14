#include "app/icons.hpp"
#include "app/main_window.hpp"
#include "app/theme.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

namespace cppcode {
void MainWindow::loadOptions() {
    options_.fontSize = std::clamp(settings_.value("editor/fontSize", 15).toInt(), 9, 42);
    options_.spaces = std::clamp(settings_.value("editor/spaces", 4).toInt(), 1, 16);
    options_.wrap = settings_.value("editor/wrap", false).toBool();
    options_.miniMap = settings_.value("editor/map", true).toBool();
    options_.autoPairs = settings_.value("editor/autoPairs", true).toBool();
    options_.lineNumbers = settings_.value("editor/lineNumbers", true).toBool();
    options_.gpu =
        !qApp->property("noGpu").toBool() && settings_.value("editor/gpu", true).toBool();
}

void MainWindow::applyOptions() {
    settings_.setValue("editor/fontSize", options_.fontSize);
    settings_.setValue("editor/spaces", options_.spaces);
    settings_.setValue("editor/wrap", options_.wrap);
    settings_.setValue("editor/map", options_.miniMap);
    settings_.setValue("editor/autoPairs", options_.autoPairs);
    settings_.setValue("editor/lineNumbers", options_.lineNumbers);
    const bool temporary = qApp->property("noGpu").toBool();
    if (!temporary)
        settings_.setValue("editor/gpu", options_.gpu);
    else
        options_.gpu = false;
    settings_.setValue("ui/theme", themeName());
    for (auto* view : views()) {
        view->configure(options_);
        updateTabs(view->buffer());
    }
    const auto buttons = findChildren<QToolButton*>();
    for (auto* b : buttons) {
        const auto name = b->property("iconId").toString();
        const bool supplied = !name.isEmpty();
        if (supplied)
            b->setIcon(icon(name));
    }
    tree_->viewport()->update();
    refreshProblems();
    const bool home = documents_.isEmpty();
    if (home)
        showHome();
    status();
}

void MainWindow::settingsDialog() {
    QDialog dialog(this);
    dialog.setWindowTitle("設定");
    dialog.setObjectName("settingsDialog");
    dialog.resize(630, 520);
    auto* layout = new QVBoxLayout(&dialog);
    auto* tabs = new QTabWidget;
    layout->addWidget(tabs);
    auto* general = new QWidget;
    auto* form = new QFormLayout(general);
    form->setContentsMargins(21, 20, 21, 20);
    auto* theme = new QComboBox;
    theme->addItems({"Midnight", "Paper"});
    theme->setCurrentText(themeName());
    form->addRow("カラーテーマ", theme);
    auto* size = new QSpinBox;
    size->setRange(9, 42);
    size->setValue(options_.fontSize);
    size->setSuffix(" px");
    form->addRow("文字サイズ", size);
    auto* spaces = new QSpinBox;
    spaces->setRange(1, 16);
    spaces->setValue(options_.spaces);
    form->addRow("インデント幅", spaces);
    const auto flag = [&](const QString& title, bool current) {
        auto* box = new QCheckBox(title);
        box->setChecked(current);
        form->addRow(box);
        return box;
    };
    auto* wrap = flag("右端で折り返す", options_.wrap);
    auto* numbers = flag("行番号を表示", options_.lineNumbers);
    auto* map = flag("ミニマップを表示", options_.miniMap);
    auto* pairs = flag("対応する括弧と引用符を自動挿入", options_.autoPairs);
    auto* gpu = flag("利用可能なとき Metal 4 で描画", options_.gpu);
    gpu->setEnabled(!qApp->property("noGpu").toBool());
    auto* restore =
        flag("起動時にフォルダーとタブを復元", settings_.value("ui/restore", true).toBool());
    tabs->addTab(general, "エディタ");
    auto* tools = new QWidget;
    auto* programs = new QFormLayout(tools);
    programs->setContentsMargins(19, 18, 19, 18);
    auto* formatOnSave = new QCheckBox("保存前に clang-format で整形");
    auto* tidyOnSave = new QCheckBox("保存後に clang-tidy で検査");
    formatOnSave->setChecked(settings_.value("tools/formatOnSave", false).toBool());
    tidyOnSave->setChecked(settings_.value("tools/tidyOnSave", false).toBool());
    auto* language = new QCheckBox("clangd で C / C++ の入力を支援");
    language->setChecked(settings_.value("tools/language", true).toBool());
    programs->addRow(language);
    programs->addRow(formatOnSave);
    programs->addRow(tidyOnSave);
    programs->addRow(
        label("実行ファイルのパスを指定できます。空欄なら自動で検索します。", "muted"));
    QMap<QString, QLineEdit*> paths;
    for (const auto* name :
         {"clang-format", "clang-tidy", "clangd", "clang++", "cmake", "ctest", "lldb-dap", "git"}) {
        auto* path = new QLineEdit(settings_.value(QString("tools/") + name).toString());
        path->setPlaceholderText(findTool(name));
        path->setClearButtonEnabled(true);
        paths.insert(name, path);
        programs->addRow(name, path);
    }
    tabs->addTab(tools, "ツール");
    auto* keys = new QTableWidget(static_cast<int>(actions_.size()), 2);
    keys->setHorizontalHeaderLabels({"コマンド", "キー"});
    keys->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    keys->verticalHeader()->hide();
    keys->verticalHeader()->setDefaultSectionSize(38);
    keys->setEditTriggers(QAbstractItemView::NoEditTriggers);
    QList<QKeySequenceEdit*> edits;
    for (auto it = actions_.cbegin(); it != actions_.cend(); ++it) {
        const auto row = static_cast<int>(edits.size());
        auto* title = new QTableWidgetItem(it->action->text());
        title->setToolTip(it.key());
        keys->setItem(row, 0, title);
        auto* edit = new QKeySequenceEdit(it->action->shortcut());
        edit->setClearButtonEnabled(true);
        edit->setMaximumSequenceLength(2);
        edits.append(edit);
        keys->setCellWidget(row, 1, edit);
    }
    tabs->addTab(keys, "キーボード");
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        QSet<QString> used;
        for (auto* edit : std::as_const(edits)) {
            const auto key = edit->keySequence().toString();
            const bool duplicate = !key.isEmpty() && used.contains(key);
            if (duplicate) {
                QMessageBox::warning(&dialog, "キーの重複",
                                     key + " はほかのコマンドに割り当て済みです。");
                return;
            }
            used.insert(key);
        }
        dialog.accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const bool accepted = dialog.exec() == QDialog::Accepted;
    if (!accepted)
        return;
    int row = 0;
    for (auto it = actions_.cbegin(); it != actions_.cend(); ++it) {
        const auto sequence = edits.at(row++)->keySequence();
        const bool changed = sequence != it->action->shortcut();
        if (changed) {
            settings_.setValue("shortcuts/" + it.key(), sequence.toString());
            it->action->setShortcut(sequence);
        }
    }
    bool changed = language->isChecked() != settings_.value("tools/language", true).toBool();
    settings_.setValue("tools/language", language->isChecked());
    for (auto it = paths.cbegin(); it != paths.cend(); ++it) {
        const auto key = "tools/" + it.key();
        const auto path = it.value()->text().trimmed();
        changed |= settings_.value(key).toString() != path;
        settings_.setValue(key, path);
    }
    options_ = {size->value(),        spaces->value(),    wrap->isChecked(), map->isChecked(),
                numbers->isChecked(), pairs->isChecked(), gpu->isChecked()};
    settings_.setValue("ui/restore", restore->isChecked());
    settings_.setValue("tools/formatOnSave", formatOnSave->isChecked());
    settings_.setValue("tools/tidyOnSave", tidyOnSave->isChecked());
    setTheme(theme->currentText());
    applyOptions();
    if (changed)
        emit toolsChanged();
}
} // namespace cppcode
