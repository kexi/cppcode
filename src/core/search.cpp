#include "core/search.hpp"

#include "core/files.hpp"

#include <QCryptographicHash>
#include <QDirIterator>
#include <QProcess>
#include <QSet>
#include <QStandardPaths>

namespace cppcode {
namespace {
QString expand(QStringView replacement, const QRegularExpressionMatch& match, qsizetype budget) {
    QString result;
    for (qsizetype i = 0; i < replacement.size(); ++i) {
        const auto ch = replacement.at(i);
        const bool escape = ch == '$' && i + 1 < replacement.size();
        if (!escape) {
            result += ch;
            continue;
        }
        const auto next = replacement.at(i + 1);
        const bool literal = next == '$';
        const bool group = next.isDigit();
        if (literal) {
            result += '$';
            ++i;
        } else if (group) {
            ++i;
            int index = next.digitValue();
            const bool twoDigits = i + 1 < replacement.size() && replacement.at(i + 1).isDigit();
            if (twoDigits)
                index = index * 10 + replacement.at(++i).digitValue();
            const bool tooLong = match.capturedLength(index) > budget - result.size();
            if (tooLong)
                return {};
            result += match.capturedView(index);
        } else {
            result += ch;
        }
    }
    return result.isNull() ? QStringLiteral("") : result;
}

bool includePath(QStringView name) {
    static const QSet<QString> skip{".git",    ".hg",    ".svn",       "node_modules",
                                    ".direnv", ".venv",  "build",      "target",
                                    "dist",    ".cache", "__pycache__"};
    return !skip.contains(name.toString()) && !name.startsWith(u"cmake-build-");
}
} // namespace

QRegularExpression SearchQuery::expression() const {
    auto expr = regex ? pattern : QRegularExpression::escape(pattern);
    if (wholeWord)
        expr = "(?<!\\w)(?:" + expr + ")(?!\\w)";
    auto flags =
        QRegularExpression::UseUnicodePropertiesOption | QRegularExpression::MultilineOption;
    if (!caseSensitive)
        flags |= QRegularExpression::CaseInsensitiveOption;
    return QRegularExpression(expr, flags);
}

QVector<Match> matches(const QString& text, const SearchQuery& query, const QString& replacement,
                       int limit) {
    QVector<Match> results;
    const auto re = query.expression();
    const bool empty = query.pattern.isEmpty() || !re.isValid();
    if (empty)
        return results;
    qsizetype remaining = maxDocumentBytes;
    auto it = re.globalMatch(text);
    while (it.hasNext() && results.size() < limit) {
        const auto match = it.next();
        const auto expanded = query.regex ? expand(replacement, match, remaining) : replacement;
        remaining -= expanded.size();
        const bool exceeded = remaining < 0 || (query.regex && expanded.isNull());
        if (exceeded)
            return {};
        results.push_back({static_cast<int>(match.capturedStart()),
                           static_cast<int>(match.capturedLength()), expanded});
    }
    return results;
}

QString replaced(QString text, const QVector<Match>& edits) {
    QString output;
    output.reserve(text.size());
    auto offset = 0;
    for (const auto& edit : edits) {
        output += QStringView(text).sliced(offset, edit.start - offset);
        output += edit.replacement;
        offset = edit.start + edit.length;
    }
    output += QStringView(text).sliced(offset);
    return output;
}

bool validEdits(const QString& text, const QVector<Match>& edits) {
    const auto boundary = [&](qsizetype pos) {
        return pos >= 0 && pos <= text.size() &&
               (pos == text.size() || !text.at(pos).isLowSurrogate());
    };
    qsizetype previousEnd = 0;
    qsizetype inserted = 0;
    int previousStart = -1;
    for (const auto& edit : edits) {
        const qsizetype end = qsizetype(edit.start) + edit.length;
        inserted += edit.replacement.size();
        const bool valid = edit.start >= previousEnd && edit.start != previousStart &&
                           edit.length >= 0 && boundary(edit.start) && boundary(end) &&
                           inserted <= maxDocumentBytes && edit.replacement.isValidUtf16() &&
                           !edit.replacement.contains(QChar::Null);
        if (!valid)
            return false;
        previousEnd = end;
        previousStart = edit.start;
    }
    return replaced(text, edits).toUtf8().size() <= maxDocumentBytes;
}

QByteArray textDigest(const QString& text) {
    return QCryptographicHash::hash(QByteArrayView(reinterpret_cast<const char*>(text.constData()),
                                                   text.size() * sizeof(QChar)),
                                    QCryptographicHash::Sha256);
}

int fuzzyScore(QStringView query, QStringView candidate) {
    int score = 0;
    int last = -2;
    int cursor = 0;
    for (const auto ch : query) {
        const auto found = candidate.indexOf(ch, cursor, Qt::CaseInsensitive);
        const bool missing = found < 0;
        if (missing)
            return -1;
        const bool boundary =
            found == 0 || QStringView(u"/. _-:").contains(candidate.at(found - 1));
        score += 10 + (found == last + 1 ? 12 : 0) + (boundary ? 16 : 0);
        last = static_cast<int>(found);
        cursor = last + 1;
    }
    return score + std::max(0, 80 - static_cast<int>(candidate.size()));
}

QStringList listFiles(const QString& root, const Stop& stop) {
    QStringList files;
    const auto rg = QStandardPaths::findExecutable("rg");
    const bool available = !rg.isEmpty();
    if (available) {
        QProcess process;
        process.setWorkingDirectory(root);
        process.start(rg, {"--no-config", "--files", "--hidden", "--null", "--glob", "!.git",
                           "--glob", "!node_modules", "--glob", "!build", "--glob", "!.direnv",
                           "--glob", "!target", "--glob", "!cmake-build-*"});
        while (process.state() != QProcess::NotRunning && !process.waitForFinished(100)) {
            const bool cancel = stop->load() || process.bytesAvailable() > 32 * 1024 * 1024;
            if (cancel) {
                process.kill();
                process.waitForFinished();
                return {};
            }
        }
        const bool success = process.exitStatus() == QProcess::NormalExit &&
                             process.exitCode() == 0 && process.error() != QProcess::FailedToStart;
        if (success) {
            const auto names = process.readAllStandardOutput().split('\0');
            const QDir dir(root);
            for (const auto& name : names) {
                const bool invalid = name.isEmpty() || files.size() >= 100000;
                if (!invalid)
                    files.push_back(dir.absoluteFilePath(QFile::decodeName(name)));
            }
            files.sort(Qt::CaseInsensitive);
            return files;
        }
    }
    QStringList pending{root};
    while (!pending.isEmpty() && !stop->load() && files.size() < 100000) {
        const QDir dir(pending.takeLast());
        const auto entries =
            dir.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot |
                              QDir::NoSymLinks | QDir::Readable);
        for (const auto& item : entries) {
            const bool excluded = !includePath(item.fileName());
            if (excluded)
                continue;
            const bool folder = item.isDir();
            if (folder)
                pending.push_back(item.absoluteFilePath());
            else
                files.push_back(item.absoluteFilePath());
        }
    }
    files.sort(Qt::CaseInsensitive);
    return files;
}

QVector<SearchHit> searchFiles(const QStringList& files, const SearchQuery& query, const Stop& stop,
                               const QHash<QString, QString>& buffers, const QString& filter) {
    QVector<SearchHit> hits;
    const auto re = query.expression();
    const bool invalid = query.pattern.isEmpty() || !re.isValid();
    if (invalid)
        return hits;
    const auto glob = QRegularExpression::fromWildcard(filter, Qt::CaseInsensitive);
    for (const auto& path : files) {
        const bool done = stop->load() || hits.size() > 2000;
        if (done)
            break;
        const bool ignored =
            !filter.isEmpty() && !glob.match(QFileInfo(path).fileName()).hasMatch();
        if (ignored)
            continue;
        QString text;
        const bool open = buffers.contains(path);
        if (open) {
            text = buffers.value(path);
        } else {
            const bool large = QFileInfo(path).size() > 2 * 1024 * 1024;
            if (large)
                continue;
            const auto result = readFile(path);
            if (!result)
                continue;
            text = result.file.text;
        }
        QByteArray digest;
        int line = 1;
        qsizetype lineStart = 0;
        auto it = re.globalMatch(text);
        while (it.hasNext() && !stop->load() && hits.size() <= 2000) {
            const auto m = it.next();
            const bool first = digest.isEmpty();
            if (first)
                digest = textDigest(text);
            const auto start = m.capturedStart();
            const auto before = QStringView(text).sliced(lineStart, start - lineStart);
            const auto newline = before.lastIndexOf('\n');
            const bool advanced = newline >= 0;
            if (advanced) {
                line += static_cast<int>(before.count('\n'));
                lineStart += newline + 1;
            }
            const auto preview = text.mid(lineStart, 240).section('\n', 0, 0).trimmed();
            hits.push_back({path, line, static_cast<int>(start - lineStart + 1),
                            static_cast<int>(m.capturedLength()), preview, digest});
        }
    }
    return hits;
}
} // namespace cppcode
