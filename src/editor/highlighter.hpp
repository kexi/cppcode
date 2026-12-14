#pragma once
#include <QSyntaxHighlighter>
#include <QTextBlock>

namespace cppcode {
struct Bracket {
    int offset;
    QChar character;
};
class LineInfo final : public QTextBlockUserData {
public:
    QVector<Bracket> brackets;
    int foldStart = -1;
    quint64 generation = 0;
};

class Highlighter final : public QSyntaxHighlighter {
public:
    explicit Highlighter(QTextDocument* document);
    void setLanguage(const QString& id);
    static const LineInfo* info(const QTextBlock& block);
    static int partner(const QTextBlock& block, int offset, int limit = 8000);
    static int foldEnd(const QTextBlock& block);

protected:
    void highlightBlock(const QString& text) override;

private:
    QString language_;
    quint64 generation_ = 0;
};
} // namespace cppcode
