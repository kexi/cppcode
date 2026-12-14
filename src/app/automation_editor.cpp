#include "app/automation.hpp"
#include "app/main_window.hpp"
#include "editor/terminal.hpp"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QJsonArray>
#include <QSet>
#include <QTreeWidget>

namespace cppcode {
namespace {
QStringList visibleWidgets(MainWindow& window) {
    QSet<QString> visible;
    const auto widgets = window.findChildren<QWidget*>();
    for (const auto* widget : widgets) {
        const bool named = widget->isVisible() && !widget->objectName().isEmpty() &&
                           !widget->objectName().startsWith("qt_");
        if (named)
            visible.insert(widget->objectName());
    }
    auto names = visible.values();
    names.sort();
    return names;
}

QJsonArray currentIssues(Buffer* file) {
    QJsonArray issues;
    if (!file)
        return issues;
    const auto diagnostics = file->issues();
    for (const auto& item : diagnostics) {
        const auto severity = item.severity == Severity::Error     ? "error"
                              : item.severity == Severity::Warning ? "warning"
                                                                   : "info";
        issues.append(QJsonObject{{"line", item.line},
                                  {"column", item.column},
                                  {"severity", severity},
                                  {"message", item.message},
                                  {"source", item.source}});
    }
    return issues;
}

QJsonArray suggestions(CodeEditor* editor) {
    QJsonArray entries;
    if (!editor)
        return entries;
    const auto popups = editor->findChildren<QTreeWidget*>("suggestions");
    for (auto* widget : popups) {
        const bool shown = widget->isVisible();
        if (!shown)
            continue;
        for (int i = 0; i < widget->topLevelItemCount(); ++i)
            entries.append(widget->topLevelItem(i)->text(0));
    }
    return entries;
}

bool containsString(const QJsonArray& values, const QString& text, const QString& key = {}) {
    return std::any_of(values.begin(), values.end(), [&](const auto& item) {
        return (key.isEmpty() ? item.toString() : item.toObject().value(key).toString())
            .contains(text);
    });
}
} // namespace

QJsonObject Automation::state(bool includeText) const {
    auto* view = window_.editor();
    auto* file = window_.buffer();
    auto* focus = QApplication::focusWidget();
    const auto cursor = view ? view->textCursor() : QTextCursor{};
    QJsonArray points;
    if (file)
        for (const auto line : file->breakpoints())
            points.append(line);
    return {{"root", window_.root()},
            {"debugState", window_.debugState()},
            {"breakpoints", points},
            {"file", file ? file->path : QString{}},
            {"text", file && includeText ? file->text() : QString{}},
            {"language", file ? languageId(file->name()) : QString{}},
            {"renderer", view ? view->renderer() : QString{}},
            {"selection", cursor.selectedText().replace(QChar::ParagraphSeparator, '\n')},
            {"line", view ? cursor.blockNumber() + 1 : 0},
            {"column", view ? cursor.positionInBlock() + 1 : 0},
            {"offset", view ? cursor.position() : 0},
            {"revision", file ? file->revision() : 0},
            {"modified", file && file->document.isModified()},
            {"editors", window_.findChildren<CodeEditor*>().size()},
            {"indexed", window_.indexedFiles().size()},
            {"busy", window_.toolsBusy()},
            {"diagnostics", currentIssues(file)},
            {"suggestions", suggestions(view)},
            {"visible", QJsonArray::fromStringList(visibleWidgets(window_))},
            {"focused", focus ? focus->objectName() : QString{}}};
}

QString Automation::absolutePath(const QString& name) const {
    const bool invalid = name.isEmpty() || name.contains(QChar::Null);
    return invalid ? QString{} : normalizedPath(QDir(window_.root()).absoluteFilePath(name));
}

bool Automation::matches() const {
    const auto data = state(params_.contains("text") || params_.contains("contains"));
    for (auto it = params_.constBegin(); it != params_.constEnd(); ++it) {
        const auto& value = it.value();
        const auto key = it.key();
        const auto text = value.toString();
        bool match = false;
        if (const bool timeout = key == "timeoutMs"; timeout)
            continue;
        if (const bool visible = key == "visible" || key == "hidden"; visible)
            match = data["visible"].toArray().contains(text) == (key == "visible");
        else if (const bool message = key == "diagnostic"; message)
            match = containsString(data["diagnostics"].toArray(), text, "message");
        else if (const bool count = key == "diagnostics"; count)
            match = data["diagnostics"].toArray().size() == value.toInt();
        else if (const bool suggestion = key == "suggestion"; suggestion)
            match = containsString(data["suggestions"].toArray(), text);
        else if (const bool contains = key == "contains"; contains)
            match = data["text"].toString().contains(text);
        else if (const bool variable = key == "debugVariable"; variable) {
            auto* tree = window_.findChild<QTreeWidget*>("debugVariables");
            for (QTreeWidgetItemIterator row(tree); *row && !match; ++row)
                match = (*row)->text(0).contains(text);
        } else if (const bool output = key == "outputContains"; output) {
            auto* panel = window_.findChild<QPlainTextEdit*>("output");
            match = panel && panel->toPlainText().contains(text);
        } else if (const bool terminal = key == "terminalContains" || key == "terminalRunning";
                   terminal) {
            auto* view = qobject_cast<Terminal*>(target("terminalScreen"));
            match = view && (key == "terminalRunning" ? view->running() == value.toBool()
                                                      : view->text().contains(text));
        } else if (const bool file = key == "file"; file)
            match = data["file"].toString() == absolutePath(text);
        else
            match = data.value(key) == value;
        if (!match)
            return false;
    }
    return true;
}

Automation::Response Automation::dispatch() {
    const auto path = absolutePath(params_.value("path").toString());
    const bool query = method_ == "state";
    if (query)
        return {state(true), {}, {}};
    const bool quit = method_ == "quit";
    if (quit)
        return {};
    const bool list = method_ == "commands";
    if (list) {
        QJsonArray commands;
        const auto actions = window_.actions();
        for (const auto* action : actions) {
            const auto name = action->objectName();
            const bool registered = name.startsWith("cmd-");
            if (registered)
                commands.append(
                    QJsonObject{{"id", name.mid(4)},
                                {"title", action->text()},
                                {"key", action->shortcut().toString(QKeySequence::PortableText)},
                                {"enabled", action->isEnabled()}});
        }
        return {{{"commands", commands}}, {}, {}};
    }
    const bool command = method_ == "command";
    if (command) {
        const auto id = params_.value("id").toString();
        auto* action = window_.findChild<QAction*>("cmd-" + id);
        const bool registered = action && window_.actions().contains(action);
        if (!registered)
            return error("not_found", "コマンドがありません。");
        const bool available = action->isEnabled() && id != "quit";
        if (!available)
            return error("blocked", "利用できないコマンドです。");
        window_.runCommand(id);
        return {};
    }
    const bool workspace = method_ == "workspace";
    if (workspace) {
        const bool valid = QFileInfo(path).isDir();
        if (!valid)
            return error("not_found", "フォルダーがありません。");
        window_.setRoot(path);
        return {};
    }
    const bool create = method_ == "new";
    if (create) {
        const bool unnamed = !params_.contains("path");
        if (unnamed) {
            window_.newFile();
            return {};
        }
        const QFileInfo info(path);
        const bool available = !path.isEmpty() && !info.exists() && !info.isSymLink() &&
                               info.absoluteDir().exists() && !window_.findBuffer(path);
        if (!available)
            return error("blocked", "指定したパスには新規作成できません。");
        window_.start({path}, false);
        return {};
    }
    const bool screenshot = method_ == "screenshot";
    if (screenshot) {
        const auto image = window_.grab();
        QFile out(path);
        const bool saved = out.open(QIODevice::WriteOnly | QIODevice::NewOnly) &&
                           image.save(&out, "PNG") && out.flush();
        if (!saved)
            return error("io_error", "新規 PNG ファイルを保存できません。");
        return {{{"path", path}, {"width", image.width()}, {"height", image.height()}}, {}, {}};
    }
    const bool interactWithUi = method_ == "click" || method_ == "widget" || method_ == "focus" ||
                                method_ == "insert" || method_ == "key";
    if (interactWithUi)
        return interact();
    const bool open = method_ == "open";
    auto* view = open ? window_.openFile(path) : window_.editor();
    if (!view)
        return open ? error("not_found", "ファイルを開けません。")
                    : error("no_editor", "エディタがありません。");
    auto* buffer = view->buffer();
    const bool write = method_ == "save";
    if (write) {
        const bool named = !buffer->path.isEmpty();
        if (!named)
            return error("blocked", "保存先を指定して new を実行してください。");
        const bool saved = window_.save(buffer);
        if (!saved)
            return error("io_error", "ファイルを保存できません。");
        return {};
    }
    const bool replace = method_ == "setText";
    if (replace) {
        const auto text = params_.value("text").toString();
        const bool valid =
            !view->isReadOnly() && !text.contains(QChar::Null) && text.isValidUtf16();
        if (!valid)
            return error("blocked", "テキストを反映できません。");
        buffer->replaceAll(text);
        view->select(0, 0);
        return {};
    }
    const bool move = method_ == "cursor" || method_ == "select" || open;
    if (!move)
        return error("unknown_method", "未対応の操作です。");
    const bool reuse = open && params_.size() == 1;
    if (reuse)
        return {};
    const int offset =
        params_.contains("start")
            ? params_.value("start").toInt()
            : lsp::offset(buffer->document, {{"line", params_.value("line").toInt(1) - 1},
                                             {"character", params_.value("column").toInt(1) - 1}});
    const int length = params_.value("length").toInt();
    const bool valid = offset >= 0 && offset + length < buffer->document.characterCount() &&
                       !buffer->document.characterAt(offset).isLowSurrogate() &&
                       !buffer->document.characterAt(offset + length).isLowSurrogate();
    if (!valid)
        return error("invalid_range", "カーソル位置または選択範囲が不正です。");
    view->select(offset, length);
    return {};
}
} // namespace cppcode
