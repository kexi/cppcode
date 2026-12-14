#include "app/icons.hpp"
#include "app/main_window.hpp"
#include "app/theme.hpp"

#include <QBoxLayout>
#include <QDialogButtonBox>
#include <QDir>
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>

namespace cppcode {
QHash<QString, QString> MainWindow::openTexts() const {
    QHash<QString, QString> result;
    for (const auto* file : documents_) {
        const bool named = !file->path.isEmpty();
        if (named)
            result.insert(file->path, file->text());
    }
    return result;
}

bool MainWindow::applyWorkspaceEdit(const QString& title, const QMap<QString, FileEdit>& changes) {
    const bool supported = !changes.isEmpty() && changes.size() <= 100;
    if (!supported) {
        tell("一度に変更できるのは 1〜100 ファイルです。");
        return false;
    }
    QDialog preview(this);
    preview.setObjectName("editPreview");
    preview.setWindowTitle(title);
    preview.resize(690, 470);
    auto* box = new QVBoxLayout(&preview);
    auto* summary = label({});
    box->addWidget(summary);
    auto* list = new QTreeWidget;
    list->setHeaderHidden(true);
    list->setIndentation(16);
    list->setTextElideMode(Qt::ElideMiddle);
    list->setFont(editorFont(13));
    box->addWidget(list, 1);
    int count = 0;
    qsizetype size = 0;
    for (auto it = changes.cbegin(); it != changes.cend(); ++it) {
        const auto& path = it.key();
        const auto& entry = it.value();
        const auto* file = findBuffer(path);
        const bool allowed = normalizedPath(path) == path && (file || insideDirectory(root_, path));
        if (!allowed) {
            tell("ワークスペース外のファイルは変更できません。");
            return false;
        }
        const auto disk = file ? FileResult{} : readFile(path);
        const auto text = file ? file->text() : disk.file.text;
        size += text.size();
        count += static_cast<int>(entry.edits.size());
        const bool valid = (file || disk) && entry.digest == textDigest(text) &&
                           !entry.edits.isEmpty() && size <= maxDocumentBytes && count <= 5000 &&
                           validEdits(text, entry.edits);
        if (!valid) {
            tell("ファイルの内容が変わったか、編集範囲またはサイズが不正です。");
            return false;
        }
        auto* group = new QTreeWidgetItem(list, {QDir(root_).relativeFilePath(path)});
        group->setIcon(0, fileIcon(path));
        group->setExpanded(true);
        group->setCheckState(0, Qt::Checked);
        group->setData(0, Qt::UserRole, path);
        int line = 1;
        int previous = 0;
        for (const auto& edit : entry.edits) {
            line += static_cast<int>(
                QStringView(text).sliced(previous, edit.start - previous).count('\n'));
            previous = edit.start;
            const auto row = [group, line](const QString& sign, QStringView value, QColor color) {
                auto trimmed = value.left(200).toString().replace('\n', QChar(0x21b5));
                const bool longer = value.size() > 200;
                if (longer)
                    trimmed += "…";
                auto* item = new QTreeWidgetItem(
                    group, {QString("%1  %2   %3").arg(line, 4).arg(sign, trimmed)});
                item->setForeground(0, color);
                item->setToolTip(0, value.left(1000).toString().toHtmlEscaped());
            };
            row("−", QStringView(text).sliced(edit.start, edit.length), colors().red);
            row("+", edit.replacement, colors().accent);
        }
    }
    summary->setText(
        QString("%1 ファイル・%2 件の変更   選択したファイルを未保存の状態で開きます。")
            .arg(changes.size())
            .arg(count));
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Apply | QDialogButtonBox::Cancel);
    auto* apply = buttons->button(QDialogButtonBox::Apply);
    apply->setText("変更を適用");
    apply->setObjectName("primary");
    connect(apply, &QPushButton::clicked, &preview, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &preview, &QDialog::reject);
    box->addWidget(buttons);
    const bool approved = preview.exec() == QDialog::Accepted;
    if (!approved)
        return false;

    QList<Buffer*> files;
    for (int i = 0; i < list->topLevelItemCount(); ++i) {
        auto* group = list->topLevelItem(i);
        const bool selected = group->checkState(0) == Qt::Checked;
        if (!selected)
            continue;
        const auto path = group->data(0, Qt::UserRole).toString();
        auto* view = openFile(path);
        const bool fresh = view && view->buffer()->path == path &&
                           textDigest(view->buffer()->text()) == changes.value(path).digest;
        if (!fresh) {
            tell("確認中にファイルが更新されたため、すべての変更を中止しました。");
            return false;
        }
        files.append(view->buffer());
    }
    // A file can change while the preview is open. Validate every selection before the first edit.
    for (auto* file : std::as_const(files))
        file->edit(changes.value(file->path).edits);
    tell(QString("%1 ファイルを編集しました。保存前に内容を確認できます。").arg(files.size()));
    return !files.isEmpty();
}
} // namespace cppcode
