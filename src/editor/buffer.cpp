#include "editor/buffer.hpp"

#include <QFileInfo>
#include <QFontMetricsF>
#include <QPlainTextDocumentLayout>
#include <QTextCursor>

namespace cppcode {
Buffer::Buffer(QString name, QObject* parent)
    : QObject(parent), highlighter(&document), untitled_(std::move(name)) {
    document.setDocumentLayout(new QPlainTextDocumentLayout(&document));
    document.setDocumentMargin(8);
    highlighter.setLanguage(languageId(untitled_));
    connect(&document, &QTextDocument::modificationChanged, this, &Buffer::metadataChanged);
    connect(&document, &QTextDocument::contentsChange, this, [this](int, int removed, int added) {
        const bool changed = removed != 0 || added != 0;
        if (!changed)
            return;
        const bool stale = !issues_.isEmpty();
        if (stale) {
            issues_.clear();
            emit issuesChanged();
        }
    });
}

Buffer::~Buffer() {
    // QSyntaxHighlighter removes formats during destruction and can emit contentsChange
    // after the diagnostic map has already been destroyed.
    document.blockSignals(true);
    highlighter.setDocument(nullptr);
}

QString Buffer::text() const {
    // toPlainText also converts non-breaking spaces to ASCII spaces, corrupting unedited source.
    return document.toRawText().replace(QChar::ParagraphSeparator, QChar('\n'));
}

QString Buffer::name() const {
    return path.isEmpty() ? untitled_ : QFileInfo(path).fileName();
}

QString Buffer::title() const {
    return name() + (document.isModified() ? "  ●" : "") + (externalChange ? "  !" : "");
}

int Buffer::revision() const {
    return document.revision();
}

void Buffer::load(QString fileName, TextFile file) {
    path = normalizedPath(fileName);
    externalChange = false;
    encoding = file.encoding;
    eol = file.eol;
    fingerprint = file.fingerprint;
    breakpoints_.clear();
    document.setPlainText(file.text);
    highlighter.setLanguage(languageId(name()));
    document.setModified(false);
    emit metadataChanged();
}

SaveResult Buffer::save(const QString& fileName, bool overwrite) {
    trace::Span span("editor.save");
    const trace::Scope scope(span.context());
    const auto target = normalizedPath(fileName);
    const bool rename = target != path;
    TextFile file{text(), encoding, eol, rename ? QByteArray{} : fingerprint};
    const auto result = writeFile(target, file, overwrite);
    const bool saved = result.status == SaveStatus::Saved;
    if (!saved) {
        span.finish("error",
                    {{"reason", result.status == SaveStatus::Conflict ? "conflict" : "write"}});
        return result;
    }
    fingerprint = file.fingerprint;
    path = normalizedPath(target);
    externalChange = false;
    if (rename)
        highlighter.setLanguage(languageId(name()));
    document.setModified(false);
    emit metadataChanged();
    span.finish();
    return result;
}

void Buffer::changeMetadata(Encoding nextEncoding, Eol nextEol) {
    const bool unchanged = encoding == nextEncoding && eol == nextEol;
    if (unchanged)
        return;
    encoding = nextEncoding;
    eol = nextEol;
    document.setModified(true);
    emit metadataChanged();
}

bool Buffer::edit(const QVector<Match>& edits) {
    const bool valid = !edits.isEmpty() && validEdits(text(), edits);
    if (!valid)
        return false;
    QTextCursor cursor(&document);
    cursor.beginEditBlock();
    for (auto it = edits.crbegin(); it != edits.crend(); ++it) {
        cursor.setPosition(it->start);
        cursor.setPosition(it->start + it->length, QTextCursor::KeepAnchor);
        cursor.insertText(it->replacement);
    }
    cursor.endEditBlock();
    return true;
}

void Buffer::replaceAll(const QString& replacement) {
    const bool same = text() == replacement;
    if (same)
        return;
    QTextCursor cursor(&document);
    cursor.beginEditBlock();
    cursor.select(QTextCursor::Document);
    cursor.insertText(replacement);
    cursor.endEditBlock();
}

void Buffer::setIssues(const QString& source, const QVector<Diagnostic>& issues) {
    const bool clear = issues.isEmpty();
    if (clear)
        issues_.remove(source);
    else
        issues_.insert(source, issues);
    emit issuesChanged();
}

void Buffer::clearExtensionIssues(const QSet<QString>& enabled) {
    const auto removed = issues_.removeIf([&](auto it) {
        return it.key().startsWith("extension:") && !enabled.contains(it.key().mid(10));
    });
    const bool changed = removed > 0;
    if (changed)
        emit issuesChanged();
}

QVector<Diagnostic> Buffer::issues() const {
    QVector<Diagnostic> result;
    for (const auto& group : issues_)
        result += group;
    return result;
}

void Buffer::toggleBreakpoint(int line) {
    const auto block = document.findBlockByNumber(line - 1);
    const bool valid = block.isValid();
    if (!valid)
        return;
    const bool removed = breakpoints_.removeOne(block);
    if (!removed)
        breakpoints_.append(block);
    emit breakpointsChanged();
}

QList<int> Buffer::breakpoints() const {
    QList<int> result;
    for (const auto& block : breakpoints_) {
        const bool valid = block.isValid();
        if (valid)
            result.append(block.blockNumber() + 1);
    }
    std::sort(result.begin(), result.end());
    return result;
}

void Buffer::applyFont(const QFont& font, int spaces) {
    document.setDefaultFont(font);
    auto option = document.defaultTextOption();
    option.setTabStopDistance(QFontMetricsF(font).horizontalAdvance(' ') * spaces);
    document.setDefaultTextOption(option);
}
} // namespace cppcode
