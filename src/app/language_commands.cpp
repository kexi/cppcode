#include "app/main_window.hpp"

#include <QApplication>
#include <QDir>
#include <QToolTip>

namespace cppcode {
namespace {
QString hoverText(const QJsonValue& contents) {
    const auto values = contents.isArray() ? contents.toArray() : QJsonArray{contents};
    QStringList parts;
    for (const auto& item : values)
        parts << (item.isString() ? item.toString() : item.toObject().value("value").toString());
    return parts.join("\n").trimmed().left(2500);
}

void flattenSymbols(const QJsonArray& entries, QJsonArray& out, const QString& container = {},
                    int depth = 0) {
    const bool tooDeep = depth > 32;
    if (tooDeep)
        return;
    for (const auto& item : entries) {
        const bool full = out.size() >= 5000;
        if (full)
            return;
        auto symbol = item.toObject();
        const auto name = symbol.value("name").toString();
        symbol.insert("containerName", symbol.value("containerName").toString(container));
        out.append(symbol);
        flattenSymbols(symbol.value("children").toArray(), out,
                       container.isEmpty() ? name : container + "::" + name, depth + 1);
    }
}
} // namespace

void MainWindow::setupLanguage() {
    connect(this, &MainWindow::workspaceChanged, this, &MainWindow::restartLanguage);
    connect(this, &MainWindow::toolsChanged, this, &MainWindow::restartLanguage);
    connect(this, &MainWindow::documentOpened, &clangd_, &LanguageServer::open);
    connect(this, &MainWindow::documentClosed, &clangd_, &LanguageServer::close);
    connect(this, &MainWindow::documentSaved, &clangd_, &LanguageServer::save);
    connect(&clangd_, &LanguageServer::log, this,
            [this](const QString& line) { appendOutput("[clangd] " + line.trimmed() + "\n"); });
    connect(&clangd_, &LanguageServer::failure, this, [this](const QString& message) {
        appendOutput("[clangd] " + message + "\n");
        tell(message);
    });
    restartLanguage();
    command(
        "実行", "restartClangd", "clangd を再起動", {}, [this] { restartLanguage(); }, "refresh");
    const auto add = [this](const QString& id, const QString& title, const QString& key) {
        command(
            "移動", id, title, key,
            [this, id] {
                auto* view = editor();
                if (view)
                    languageRequest(id, view, view->textCursor().position(), false);
            },
            "outline");
    };
#ifdef Q_OS_MACOS
    add("completion", "補完候補を表示", "Meta+Space");
#else
    add("completion", "補完候補を表示", "Ctrl+Space");
#endif
    add("definition", "定義へ移動", "F12");
    add("declaration", "宣言へ移動", {});
    add("typeDefinition", "型定義へ移動", {});
    add("implementation", "実装へ移動", "Ctrl+F12");
    add("references", "すべての参照を検索", "Shift+F12");
    add("documentSymbol", "ファイル内のシンボルへ移動", "Ctrl+Shift+O");
    add("switchSourceHeader", "ヘッダーとソースを切り替え", "Alt+O");
    add("hover", "カーソル位置の情報を表示", "Ctrl+K, Ctrl+I");
}

void MainWindow::restartLanguage() {
    const bool enabled = !qApp->property("noLanguageServer").toBool() &&
                         settings_.value("tools/language", true).toBool();
    clangd_.configure(root_, enabled);
    for (auto* file : std::as_const(documents_))
        clangd_.open(file);
}

void MainWindow::languageRequest(const QString& method, CodeEditor* view, int position,
                                 bool automatic) {
    const bool completion = method == "completion";
    if (completion) {
        complete(view, position, automatic);
        return;
    }
    const bool active = view && view == editor() && !view->buffer()->path.isEmpty();
    const bool silent = automatic && method != "definition";
    if (!active) {
        if (!silent)
            tell("ファイルを保存してから実行してください。");
        return;
    }
    QJsonObject params;
    const bool references = method == "references";
    if (references)
        params.insert("context", QJsonObject{{"includeDeclaration", true}});
    const bool global = method == "documentSymbol" || method == "switchSourceHeader";
    clangd_.request(
        view->buffer(), method, global ? -1 : position, params,
        [this, method, view = QPointer(view), position, silent](const QJsonValue& result,
                                                                const QString& error) {
            const bool current = view && view == editor();
            if (!current)
                return;
            const bool failed = !error.isEmpty();
            if (failed) {
                if (!silent)
                    tell(error);
                return;
            }
            const bool hover = method == "hover";
            if (hover) {
                const auto text = hoverText(result.toObject().value("contents"));
                const auto mouse = view->viewport()->mapFromGlobal(QCursor::pos());
                const bool here =
                    !silent || (view->viewport()->underMouse() &&
                                view->cursorForPosition(mouse).position() == position);
                const bool show = here && !text.isEmpty();
                if (show) {
                    const auto anchor =
                        silent ? QCursor::pos()
                               : view->viewport()->mapToGlobal(view->cursorRect().bottomLeft());
                    QToolTip::showText(anchor, "<pre>" + text.toHtmlEscaped() + "</pre>", view);
                }
                return;
            }
            showLocations(method, result, view->buffer()->path);
        });
}

void MainWindow::showLocations(const QString& method, const QJsonValue& result,
                               const QString& path) {
    const bool switchHeader = method == "switchSourceHeader";
    if (switchHeader) {
        const auto target = lsp::path(result);
        const bool found = !target.isEmpty();
        if (found)
            openFile(target);
        else
            tell("対応するファイルが見つかりません。");
        return;
    }
    const bool symbols = method == "documentSymbol";
    QJsonArray entries;
    if (symbols)
        flattenSymbols(result.toArray(), entries);
    else
        entries = result.isArray() ? result.toArray() : QJsonArray{result};
    QList<Choice> choices;
    QList<Location> locations;
    for (const auto& entry : std::as_const(entries)) {
        const auto item = entry.toObject();
        const auto loc = item.value("location").toObject(item);
        const auto uri = loc.value("uri").toString(loc.value("targetUri").toString());
        const auto target = symbols && uri.isEmpty() ? path : lsp::path(uri);
        const auto range =
            loc.value("targetSelectionRange")
                .toObject(loc.value("selectionRange").toObject(loc.value("range").toObject()));
        const auto point = range.value("start").toObject();
        const int line = point.value("line").toInt(-1);
        const int column = point.value("character").toInt(-1);
        const bool valid = !target.isEmpty() && line >= 0 && column >= 0 &&
                           line < maxDocumentBytes && column < maxDocumentBytes;
        if (!valid)
            continue;
        const auto title = symbols ? item.value("name").toString() : QFileInfo(target).fileName();
        const auto detail = symbols ? item.value("containerName").toString() + "  " +
                                          item.value("detail").toString()
                                    : QDir(root_).relativeFilePath(target);
        choices.append({QString::number(locations.size()), title, detail.trimmed(),
                        symbols ? "outline" : "file",
                        QString("%1:%2").arg(line + 1).arg(column + 1)});
        locations.append({target, line + 1, column + 1});
    }
    const bool empty = locations.isEmpty();
    if (empty) {
        tell("一致するシンボルがありません。");
        return;
    }
    const auto jump = [this, locations](const QString& id, const QString&) {
        const auto target = locations.value(id.toInt());
        openFile(target.path, target.line, target.column);
    };
    const bool direct = !symbols && method != "references" && locations.size() == 1;
    if (direct) {
        jump("0", {});
        return;
    }
    auto* picker =
        new Picker(this, symbols ? "シンボル名で絞り込む" : "移動先を選択", choices, jump);
    picker->popup();
}
} // namespace cppcode
