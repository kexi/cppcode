#include "app/icons.hpp"
#include "app/main_window.hpp"
#include "app/theme.hpp"

#include <QApplication>
#include <QBoxLayout>
#include <QFileDialog>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QToolButton>
#include <QTreeWidget>

namespace cppcode {
void MainWindow::setupExtensions() {
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(10, 2, 10, 14);
    layout->setSpacing(9);
    auto* tools = new QHBoxLayout;
    auto* add = new QPushButton(icon("add"), "フォルダーから追加");
    add->setObjectName("secondary");
    auto* reload = toolButton("refresh", "再読み込み");
    tools->addWidget(add, 1);
    tools->addWidget(reload);
    layout->addLayout(tools);
    extensionList_ = new QTreeWidget;
    extensionList_->setObjectName("extensions");
    extensionList_->setHeaderHidden(true);
    extensionList_->setRootIsDecorated(false);
    extensionList_->setColumnCount(2);
    extensionList_->header()->setStretchLastSection(false);
    extensionList_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    extensionList_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    extensionList_->setMinimumHeight(45);
    layout->addWidget(extensionList_, 1);
    auto* description = label("", "muted");
    description->setWordWrap(true);
    description->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* toggle = new QPushButton;
    toggle->setObjectName("primary");
    auto* remove = new QPushButton("登録を解除");
    auto* contributed = new QTreeWidget;
    contributed->setHeaderHidden(true);
    contributed->setRootIsDecorated(false);
    contributed->setMinimumHeight(65);
    contributed->setWordWrap(true);
    layout->addWidget(rule());
    layout->addWidget(description);
    layout->addWidget(toggle);
    layout->addWidget(remove);
    layout->addWidget(label("コマンド", "heading"));
    layout->addWidget(contributed, 1);
    const auto current = [this] {
        const auto index = extensionList_->indexOfTopLevelItem(extensionList_->currentItem());
        return extensions_.installed().value(index);
    };
    const auto select = [=, this] {
        const auto ext = current();
        const bool valid = !ext.id.isEmpty();
        const bool disabled = qApp->property("noExtensions").toBool();
        toggle->setVisible(valid);
        remove->setVisible(
            valid && !ext.builtin &&
            settings_.value("extensions/registered").toStringList().contains(ext.directory));
        contributed->clear();
        if (!valid) {
            description->setText(disabled ? "起動オプションで無効にしています。"
                                          : "拡張機能がありません。");
            return;
        }
        const auto origin = ext.builtin ? "同梱" : "ローカル";
        description->setText(
            QString("%1   v%2   ·   %3\n\n%4").arg(ext.name, ext.version, origin, ext.description));
        description->setToolTip(ext.directory);
        toggle->setText(ext.enabled ? "無効にする" : "有効にする");
        for (const auto& item : ext.commands) {
            auto* row = new QTreeWidgetItem(contributed, {item.title});
            row->setIcon(0, icon(item.body.isEmpty() ? "play" : "code"));
            row->setData(0, Qt::UserRole, "extension." + ext.id + ":" + item.id);
            row->setDisabled(!ext.enabled);
        }
    };
    connect(extensionList_, &QTreeWidget::currentItemChanged, this, select);
    connect(contributed, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item, int) {
        runCommand(item->data(0, Qt::UserRole).toString());
    });
    connect(toggle, &QPushButton::clicked, this, [this, current] {
        const auto ext = current();
        const bool requireTrust = !ext.builtin && !ext.enabled;
        if (requireTrust) {
            QMessageBox dialog(QMessageBox::Warning, "拡張機能を信頼しますか？",
                               "この拡張機能はユーザーと同じ権限で実行されます。ファイルやネットワ"
                               "ークにもアクセスできます。",
                               QMessageBox::Yes | QMessageBox::Cancel, this);
            dialog.setInformativeText(ext.name + "\n" + ext.directory +
                                      (ext.onSave ? "\nファイルの保存時にも実行されます。" : ""));
            dialog.setTextFormat(Qt::PlainText);
            dialog.setDefaultButton(QMessageBox::Cancel);
            const bool approve = dialog.exec() == QMessageBox::Yes;
            if (!approve)
                return;
        }
        extensions_.setEnabled(ext.id, !ext.enabled);
    });
    connect(add, &QPushButton::clicked, this, [this] {
        const auto path =
            QFileDialog::getExistingDirectory(this, "plugin.json のあるフォルダーを選択");
        const bool cancelled = path.isEmpty();
        if (cancelled)
            return;
        QString error;
        const auto ext = Extensions::read(path, error);
        const bool failed = !error.isEmpty();
        if (failed) {
            QMessageBox::warning(this, "拡張機能を追加できません", error);
            return;
        }
        auto paths = settings_.value("extensions/registered").toStringList();
        paths.removeAll(ext.directory);
        paths.append(ext.directory);
        settings_.setValue("extensions/registered", paths);
        loadExtensions();
    });
    connect(remove, &QPushButton::clicked, this, [this, current] {
        const auto ext = current();
        auto paths = settings_.value("extensions/registered").toStringList();
        paths.removeAll(ext.directory);
        settings_.setValue("extensions/registered", paths);
        settings_.remove("extensions/" + ext.id + "/digest");
        loadExtensions();
    });
    connect(reload, &QToolButton::clicked, this, &MainWindow::loadExtensions);
    connect(&extensions_, &Extensions::message, this,
            [this](const QString& message) { tell(message); });
    connect(&extensions_, &Extensions::failure, this, [this](const QString& error) {
        tell(error, 7000);
        appendOutput("[拡張機能] " + error + "\n");
    });
    connect(&extensions_, &Extensions::changed, this, &MainWindow::refreshExtensions);
    connect(this, &MainWindow::documentSaved, this,
            [this](Buffer* file) { extensions_.saved(file, root_); });
    registerActivity("extensions", "拡張機能", "extensions", page);
    menus_.value("拡張機能")->menuAction()->setVisible(true);
    command(
        "表示", "extensions", "拡張機能を表示", "Ctrl+Shift+X", [this] { activity("extensions"); },
        "extensions");
    command(
        "拡張機能", "reloadExtensions", "拡張機能を再読み込み", {}, [this] { loadExtensions(); },
        "refresh");
    const bool disabled = qApp->property("noExtensions").toBool();
    add->setEnabled(!disabled);
    reload->setEnabled(!disabled);
    loadExtensions();
    select();
}

void MainWindow::loadExtensions() {
    const bool disabled = qApp->property("noExtensions").toBool();
    if (disabled)
        return;
    auto paths = settings_.value("extensions/registered").toStringList();
    paths.prepend(Extensions::userPath());
    extensions_.discover(Extensions::bundledPath(), paths);
}

void MainWindow::refreshExtensions() {
    const auto old = extensionList_->currentItem()
                         ? extensionList_->currentItem()->data(0, Qt::UserRole).toString()
                         : QString{};
    extensionList_->clear();
    auto* menu = menus_.value("拡張機能");
    for (const auto& id : std::as_const(extensionActions_)) {
        auto* action = actions_.take(id).action;
        removeAction(action);
        menu->removeAction(action);
        action->deleteLater();
    }
    extensionActions_.clear();
    QSet<QString> enabled;
    int selected = 0;
    for (const auto& ext : extensions_.installed()) {
        auto* item = new QTreeWidgetItem(extensionList_, {ext.name, ext.enabled ? "有効" : "無効"});
        item->setIcon(0, icon("extensions", ext.enabled ? colors().accent : colors().faint));
        item->setForeground(1, ext.enabled ? colors().accent : colors().faint);
        item->setToolTip(0, ext.directory);
        item->setData(0, Qt::UserRole, ext.id);
        const bool restore = old == ext.id;
        if (restore)
            selected = extensionList_->indexOfTopLevelItem(item);
        if (!ext.enabled)
            continue;
        enabled.insert(ext.id);
        for (const auto& action : ext.commands) {
            const auto id = "extension." + ext.id + ":" + action.id;
            const auto extId = ext.id;
            const auto commandId = action.id;
            auto keys = action.shortcut;
            for (const auto& used : std::as_const(actions_)) {
                const bool conflict =
                    !keys.isEmpty() && used.action->shortcut() == QKeySequence(keys);
                if (conflict)
                    keys.clear();
            }
            command(
                "拡張機能", id, ext.name + "   ›   " + action.title, keys,
                [this, extId, commandId] { extensions_.invoke(extId, commandId, editor(), root_); },
                "extensions");
            extensionActions_.append(id);
        }
    }
    for (auto* file : std::as_const(documents_))
        file->clearExtensionIssues(enabled);
    extensionList_->setCurrentItem(extensionList_->topLevelItem(selected));
}
} // namespace cppcode
