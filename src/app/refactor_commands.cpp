#include "app/main_window.hpp"
#include "services/refactor.hpp"

#include <QBoxLayout>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>

namespace cppcode {
void MainWindow::setupRefactoring() {
    command(
        "編集", "renameSymbol", "シンボルの名前を変更…", "F2",
        [this] {
            auto* view = editor();
            const bool ready =
                view && isCpp(view->buffer()->name()) && !view->buffer()->path.isEmpty();
            if (!ready) {
                tell("C / C++ のファイルを開いてください。");
                return;
            }
            auto cursor = view->textCursor();
            cursor.select(QTextCursor::WordUnderCursor);
            auto* prompt = new QDialog(this);
            prompt->setObjectName("renameDialog");
            prompt->setWindowTitle("シンボルの名前を変更");
            prompt->setAttribute(Qt::WA_DeleteOnClose);
            prompt->setMinimumWidth(340);
            auto* layout = new QVBoxLayout(prompt);
            layout->addWidget(new QLabel("新しい名前"));
            auto* name = new QLineEdit(cursor.selectedText());
            name->setObjectName("renameName");
            name->setMaxLength(512);
            name->setAccessibleName("新しい名前");
            name->selectAll();
            layout->addWidget(name);
            auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
            auto* ok = buttons->button(QDialogButtonBox::Ok);
            ok->setText("変更を確認");
            ok->setObjectName("renamePreview");
            ok->setDefault(true);
            layout->addWidget(buttons);
            connect(buttons, &QDialogButtonBox::accepted, prompt, &QDialog::accept);
            connect(buttons, &QDialogButtonBox::rejected, prompt, &QDialog::reject);
            connect(prompt, &QDialog::accepted, this,
                    [this, name, view = QPointer(view), position = cursor.selectionStart(),
                     revision = view->buffer()->revision(), context = trace::current()] {
                        const trace::Scope scope(context);
                        const auto value = name->text().trimmed();
                        const bool current = view && view == editor() &&
                                             view->buffer()->revision() == revision &&
                                             !value.isEmpty();
                        if (current)
                            requestEdit("rename", position, {{"newName", value}});
                    });
            prompt->open();
            name->setFocus();
        },
        "code");
    command(
        "編集", "codeAction", "クイックフィックス…", "Ctrl+.",
        [this] {
            auto* view = editor();
            if (!view)
                return;
            const auto cursor = view->textCursor();
            const auto& doc = view->buffer()->document;
            const QJsonObject range{{"start", lsp::position(doc, cursor.selectionStart())},
                                    {"end", lsp::position(doc, cursor.selectionEnd())}};
            requestEdit("codeAction", -1, {{"range", range}});
        },
        "check");
}

void MainWindow::requestEdit(const QString& method, int position, const QJsonObject& params) {
    auto* file = buffer();
    if (!file)
        return;
    struct Snapshot {
        QPointer<Buffer> file;
        int revision = -1;
    };
    QHash<QString, Snapshot> snapshot;
    for (auto* doc : std::as_const(documents_))
        snapshot.insert(doc->path, {doc, doc->revision()});
    clangd_.request(
        file, method, position, params,
        [this, method, snapshot, root = root_, file = QPointer(file)](const QJsonValue& value,
                                                                      const QString& error) {
            const bool current = file && file == buffer() && root == root_;
            if (!current)
                return;
            const bool failed = !error.isEmpty();
            if (failed) {
                tell(error);
                return;
            }
            const auto resolve =
                [this, &snapshot](const QString& path) -> std::optional<lsp::EditSource> {
                const auto saved = snapshot.value(path);
                auto* doc = findBuffer(path);
                const bool wasOpen = snapshot.contains(path);
                if (wasOpen) {
                    const auto version = clangd_.version(path);
                    const bool fresh = doc && doc == saved.file &&
                                       doc->revision() == saved.revision && version > 0;
                    if (!fresh)
                        return std::nullopt;
                    return lsp::EditSource{doc->text(), version};
                }
                if (doc)
                    return std::nullopt;
                const auto result = readFile(path);
                if (!result)
                    return std::nullopt;
                return lsp::EditSource{result.file.text};
            };
            const bool rename = method == "rename";
            if (rename) {
                const auto changes = lsp::workspaceEdits(value.toObject(), root_, resolve);
                const bool ready = !changes.isEmpty();
                if (ready)
                    applyWorkspaceEdit("シンボル名の変更", changes);
                else
                    tell("適用できる変更がありません。内容とワークスペースを確認してください。");
                return;
            }
            const auto proposals = lsp::codeActions(value.toArray(), root_, resolve);
            const bool empty = proposals.isEmpty();
            if (empty) {
                tell("この位置に適用できる修正候補はありません。");
                return;
            }
            const bool single = proposals.size() == 1;
            if (single) {
                applyWorkspaceEdit(proposals.first().title, proposals.first().files);
                return;
            }
            QList<Choice> choices;
            for (const auto& action : proposals)
                choices.append(
                    {QString::number(choices.size()), action.title, "clangd", "check", {}});
            auto* picker = new Picker(
                this, "修正候補を選択", choices,
                [this, root, proposals, context = trace::current()](const auto& id, const auto&) {
                    const trace::Scope scope(context);
                    const auto item = proposals.value(id.toInt());
                    const bool current = root == root_ && !item.files.isEmpty();
                    if (current)
                        applyWorkspaceEdit(item.title, item.files);
                });
            picker->popup();
        });
}
} // namespace cppcode
