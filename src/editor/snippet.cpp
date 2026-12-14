#include "editor/snippet.hpp"

#include <QMap>
#include <QRegularExpression>

namespace cppcode {
std::optional<Snippet> expandSnippet(const QString& body, const QString& indent,
                                     const QString& selection) {
    static const QRegularExpression variable(
        R"(\\([\\$}])|\$TM_SELECTED_TEXT|\$\{TM_SELECTED_TEXT\}|\$(?:\{(\d+)(?::((?:\\.|[^\\}])*))?\}|(\d+)))");
    // A short snippet can repeat a large selection or deep indentation many times.
    constexpr qsizetype limit = 4 * 1024 * 1024;
    const bool oversized =
        body.size() > limit || body.count('\n') * indent.size() > limit - body.size();
    if (oversized)
        return std::nullopt;
    auto source = body;
    source.replace('\n', "\n" + indent);
    auto it = variable.globalMatch(source);
    QMap<int, Placeholder> stops;
    Snippet result;
    int offset = 0;
    while (it.hasNext()) {
        const bool excessive = result.text.size() > limit || stops.size() > 256;
        if (excessive)
            return std::nullopt;
        const auto token = it.next();
        result.text += QStringView(source).sliced(offset, token.capturedStart() - offset);
        offset = static_cast<int>(token.capturedEnd());
        const bool escaped = token.hasCaptured(1);
        if (escaped) {
            result.text += token.captured(1);
            continue;
        }
        const bool selected = !token.hasCaptured(2) && !token.hasCaptured(4);
        if (selected) {
            const bool tooLong = selection.size() > limit - result.text.size();
            if (tooLong)
                return std::nullopt;
            result.text += selection;
            continue;
        }
        const int number = token.captured(token.hasCaptured(2) ? 2 : 4).toInt();
        const auto content = token.captured(3);
        const int start = static_cast<int>(result.text.size());
        for (int i = 0; i < content.size(); ++i) {
            const bool escape = content.at(i) == '\\' && i + 1 < content.size() &&
                                QStringView(u"\\$}").contains(content.at(i + 1));
            if (escape)
                ++i;
            result.text += content.at(i);
        }
        const bool first = !stops.contains(number);
        if (first)
            stops.insert(number, {start, static_cast<int>(result.text.size()) - start, number});
    }
    result.text += QStringView(source).sliced(offset);
    const bool tooLarge = result.text.size() > limit || stops.size() > 256;
    if (tooLarge)
        return std::nullopt;
    const auto last =
        stops.contains(0) ? stops.take(0) : Placeholder{static_cast<int>(result.text.size()), 0, 0};
    result.stops = stops.values();
    result.stops.append(last);
    return result;
}
} // namespace cppcode
