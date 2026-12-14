#include "editor/highlighter.hpp"

#include "app/theme.hpp"

#include <QRegularExpression>
#include <QSet>
#include <QTextDocument>

namespace cppcode {
namespace {
const QString opening = "([{";
const QString closing = ")]}";
const QSet<QString> keywords = [] {
    const auto words = QString("alignas alignof and as asm async auto await break case catch class "
                               "co_await co_return co_yield "
                               "concept const consteval constexpr constinit continue crate "
                               "decltype def default delete do elif "
                               "else enum except explicit export extends extern false final "
                               "finally fn for friend from func function "
                               "goto if impl implements import in inline instanceof interface "
                               "lambda let match mod move mutable "
                               "namespace new noexcept not nullptr null nil of operator or "
                               "override package pass private protected "
                               "pub public raise register require requires return self sizeof "
                               "static struct super switch template "
                               "this throw throws true try type typedef typename union unsafe use "
                               "using var virtual volatile while "
                               "with yield True False None signals slots emit")
                           .split(' ');
    return QSet<QString>(words.cbegin(), words.cend());
}();
const QSet<QString> types{"void",     "bool",    "int",      "char",     "long",       "short",
                          "float",    "double",  "unsigned", "signed",   "size_t",     "string",
                          "vector",   "array",   "tuple",    "map",      "unique_ptr", "shared_ptr",
                          "optional", "int32_t", "int64_t",  "uint32_t", "uint64_t",   "std",
                          "auto_ptr", "wchar_t", "char16_t", "char32_t", "u32",        "u64",
                          "i32",      "i64",     "str",      "number",   "boolean"};
} // namespace

Highlighter::Highlighter(QTextDocument* document) : QSyntaxHighlighter(document) {}

void Highlighter::setLanguage(const QString& id) {
    language_ = id;
    rehighlight();
}

const LineInfo* Highlighter::info(const QTextBlock& block) {
    return dynamic_cast<const LineInfo*>(block.userData());
}

int Highlighter::partner(const QTextBlock& origin, int offset, int limit) {
    const bool inBounds = origin.isValid() && offset >= 0 && offset < origin.length() - 1;
    if (!inBounds)
        return -1;
    const auto* data = info(origin);
    const bool found = data && std::any_of(data->brackets.cbegin(), data->brackets.cend(),
                                           [offset](const auto& b) { return b.offset == offset; });
    if (!found)
        return -1;
    const auto current = origin.text().at(offset);
    const bool forward = opening.contains(current);
    const auto other =
        forward ? closing.at(opening.indexOf(current)) : opening.at(closing.indexOf(current));
    int depth = 0;
    for (auto block = origin; block.isValid() && limit-- > 0;
         block = forward ? block.next() : block.previous()) {
        const auto* line = info(block);
        const bool empty = !line;
        if (empty)
            continue;
        const auto& chars = line->brackets;
        for (qsizetype i = 0; i < chars.size(); ++i) {
            const auto b = chars.at(forward ? i : chars.size() - i - 1);
            const bool before =
                block == origin && (forward ? b.offset < offset : b.offset > offset);
            if (before)
                continue;
            const bool starts = b.character == current;
            const bool ends = b.character == other;
            if (starts)
                ++depth;
            if (ends)
                --depth;
            const bool paired = depth == 0;
            if (paired)
                return block.position() + b.offset;
        }
    }
    return -1;
}

int Highlighter::foldEnd(const QTextBlock& block) {
    const auto* data = info(block);
    const bool foldable = data && data->foldStart >= 0;
    if (!foldable)
        return -1;
    const auto end = partner(block, data->foldStart, 50000);
    return end < 0 ? -1 : block.document()->findBlock(end).blockNumber();
}

void Highlighter::highlightBlock(const QString& text) {
    const auto& c = colors();
    auto* info = new LineInfo;
    info->generation = ++generation_;
    setCurrentBlockUserData(info);
    setCurrentBlockState(0);
    const bool skip = text.size() > 65536 || text.isEmpty();
    if (skip) {
        setCurrentBlockState(previousBlockState());
        return;
    }
    const bool diff = language_ == "diff";
    if (diff) {
        const auto color = text.startsWith('+')    ? c.accent
                           : text.startsWith('-')  ? c.red
                           : text.startsWith("@@") ? c.keyword
                                                   : c.muted;
        setFormat(0, text.size(), color);
        return;
    }
    const bool markdown = language_ == "markdown";
    if (markdown) {
        const bool title = text.startsWith('#');
        if (title) {
            setFormat(0, text.size(), c.blue);
            return;
        }
    }
    const bool hashComment = language_ == "python" || language_ == "yaml" || language_ == "toml" ||
                             language_ == "shellscript" || language_ == "cmake" ||
                             language_ == "nix";
    const bool plain = language_ == "plaintext" || markdown;
    static const QRegularExpression token(
        R"token(//|/\*|#|"(?:\\.|[^"\\])*"?|'(?:\\.|[^'\\])*'?|\x60(?:\\.|[^\x60\\])*\x60?|[a-zA-Z_]\w*|(?:0[xX][\da-fA-F']+|0[bB][01']+|\d[\d']*(?:\.\d+)?(?:e[+-]?\d+)?)[uUlLfF]*|[{}()\[\]])token");
    int pos = 0;
    bool comment = previousBlockState() == 1;
    QVector<int> foldStack;
    while (pos < text.size()) {
        if (comment) {
            const auto end = text.indexOf("*/", pos);
            const bool unfinished = end < 0;
            if (unfinished) {
                setFormat(pos, text.size() - pos, c.comment);
                setCurrentBlockState(1);
                break;
            }
            setFormat(pos, end + 2 - pos, c.comment);
            pos = static_cast<int>(end + 2);
            comment = false;
            continue;
        }
        const auto match = token.match(text, pos);
        const bool done = !match.hasMatch();
        if (done)
            break;
        const auto word = match.captured();
        const auto start = static_cast<int>(match.capturedStart());
        pos = static_cast<int>(match.capturedEnd());
        const auto first = word.front();
        const bool lineComment = (hashComment && word == "#") || (!hashComment && word == "//");
        if (lineComment) {
            setFormat(start, text.size() - start, c.comment);
            break;
        }
        const bool blockComment = word == "/*" && !hashComment;
        if (blockComment) {
            setFormat(start, 2, c.comment);
            comment = true;
            setCurrentBlockState(1);
            const bool continues = pos < text.size();
            if (continues)
                setCurrentBlockState(0);
            continue;
        }
        const bool brace = opening.contains(first) || closing.contains(first);
        if (brace) {
            info->brackets.push_back({start, first});
            const bool starts = first == '{' || first == '[';
            const bool ends = (first == '}' || first == ']') && !foldStack.isEmpty();
            if (starts)
                foldStack.push_back(start);
            if (ends)
                foldStack.pop_back();
            continue;
        }
        const bool quoted = first == '"' || first == '\'' || first == QChar(96);
        const bool numeric = first.isDigit();
        const bool directive = first == '#' || (start > 0 && text.at(start - 1) == '#');
        const bool keyword = keywords.contains(word);
        const bool function = pos < text.size() && text.at(pos) == '(';
        const bool type = types.contains(word) || first.isUpper();
        QColor color;
        const bool unstyled = plain && !quoted;
        if (unstyled)
            continue;
        if (quoted)
            color = c.string;
        else if (numeric)
            color = c.number;
        else if (directive || keyword)
            color = c.keyword;
        else if (function)
            color = c.function;
        else if (type)
            color = c.type;
        else
            continue;
        setFormat(start, pos - start, color);
    }
    info->foldStart = foldStack.isEmpty() ? -1 : foldStack.front();
}
} // namespace cppcode
