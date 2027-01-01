// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/search/regextextsearch.h>

#include <igusado/igusa/common/qtstring.h>

#include <QRegularExpression>

#include <algorithm>
#include <functional>
#include <utility>

namespace igusado::igusa {

namespace {

constexpr std::int64_t blockSize = 64 * 1024;

bool isLineBreak(QChar c)
{
    return c == u'\n' || c == u'\r';
}

std::int64_t utf8Length(QStringView text)
{
    std::int64_t length = 0;
    for (const QChar c : text) {
        const char16_t unit = c.unicode();
        // サロゲートは2つで4バイト
        length += unit < 0x80 ? 1 : unit < 0x800 || QChar::isSurrogate(unit) ? 2 : 3;
    }
    return length;
}

// 1回の検索
class Scanner
{
public:
    // false を返すと検索を終える
    using Sink = std::function<bool(SearchMatch)>;

    Scanner(const ITextReader &reader, const SearchQuery &query, const CancelToken &cancel)
        : m_reader(reader)
        , m_query(query)
        , m_cancel(cancel)
    {
        const QString source = toQString(query.pattern);
        QString pattern;
        if (query.regex) {
            pattern = source;
            m_unit = query.multiline ? Unit::Whole : Unit::Line;
        } else {
            m_unit = Unit::Block; // 改行に一致しないので、数行まとめて調べられる
            QString literal;
            const auto flush = [&] {
                pattern += QRegularExpression::escape(literal);
                literal.clear();
            };
            for (qsizetype i = 0; i < source.size(); ++i) {
                if (!isLineBreak(source[i])) {
                    literal += source[i];
                    continue;
                }
                // 改行は、種類が違っても一致させる
                if (source[i] == u'\r' && i + 1 < source.size() && source[i + 1] == u'\n')
                    ++i;
                flush();
                pattern += QStringLiteral("(?:\\r\\n|\\n|\\r)");
                m_unit = Unit::Whole;
            }
            flush();
        }
        if (query.wholeWord)
            pattern = QStringLiteral("(?<!\\w)(?:%1)(?!\\w)").arg(pattern);

        auto options = QRegularExpression::UseUnicodePropertiesOption
            | QRegularExpression::MultilineOption;
        if (!query.caseSensitive)
            options |= QRegularExpression::CaseInsensitiveOption;
        // ^ と $ が、CRLF と CR 単独も行の区切りとみなすようにする
        m_regex = QRegularExpression(QStringLiteral("(*ANYCRLF)") + pattern, options);
        if (!m_regex.isValid()) {
            result.status = SearchStatus::InvalidPattern;
            result.error = m_regex.errorString().toStdString();
        } else if (query.replacement) {
            m_replacement = toQString(*query.replacement);
            m_groupNames = m_regex.namedCaptureGroups();
        }
    }

    bool usable() const { return result.status == SearchStatus::Ok && !m_query.pattern.empty(); }

    // range の中の一致を順に渡す
    void forward(TextRange range, const Sink &sink)
    {
        range.end = std::clamp<TextOffset>(range.end, 0, m_reader.size());
        range.start = std::clamp<TextOffset>(range.start, 0, range.end);
        if (m_unit == Unit::Whole) {
            scanBlock(0, range.end, range.start, sink);
            return;
        }
        std::int64_t line = m_reader.lineAt(range.start);
        for (;;) {
            const TextOffset begin = m_reader.lineStart(line);
            line = m_reader.lineAt(begin + blockSize) + 1;
            const bool last = line >= m_reader.lineCount() || m_reader.lineStart(line) >= range.end;
            const TextOffset end = last ? range.end : m_reader.lineStart(line);
            if (!scanBlock(begin, end, std::max(begin, range.start), sink) || last)
                return;
        }
    }

    // before より前に始まる最後の一致
    std::optional<SearchMatch> lastBefore(TextOffset before)
    {
        std::optional<SearchMatch> found;
        const Sink sink = [&](SearchMatch match) {
            if (match.offset >= before)
                return false;
            found = std::move(match);
            return true;
        };
        if (m_unit == Unit::Whole) {
            scanBlock(0, m_reader.size(), 0, sink);
            return found;
        }
        std::int64_t endLine = m_reader.lineAt(before) + 1;
        while (endLine > 0 && !found && result.status == SearchStatus::Ok) {
            const TextOffset end = endLine < m_reader.lineCount() ? m_reader.lineStart(endLine)
                                                                  : m_reader.size();
            const std::int64_t line = std::min(m_reader.lineAt(end - blockSize), endLine - 1);
            const TextOffset begin = m_reader.lineStart(line);
            scanBlock(begin, end, begin, sink);
            endLine = line;
        }
        return found;
    }

    SearchResult result;

private:
    enum class Unit {
        Line,  // 1行ずつ
        Block, // 数行まとめて
        Whole, // 全体を一度に
    };

    // [begin, end) を調べる。一致は from 以降に始まるもの。続けてよければ true
    bool scanBlock(TextOffset begin, TextOffset end, TextOffset from, const Sink &sink)
    {
        if (m_cancel.isCancelled()) {
            result.status = SearchStatus::Cancelled;
            return false;
        }
        const QString text = toQString(m_reader.text(begin, end - begin));
        const qsizetype first
            = from > begin ? toQString(m_reader.text(begin, from - begin)).size() : 0;
        if (m_unit != Unit::Line) {
            TextOffset offset = begin;
            return scanText(text, first, offset, sink);
        }

        const QStringView all(text);
        TextOffset offset = begin;
        qsizetype start = 0;
        for (;;) {
            qsizetype stop = start;
            while (stop < all.size() && !isLineBreak(all[stop]))
                ++stop;
            // 改行の直後で終わる範囲では、その次の行は含めない
            if (stop == all.size() && stop == start && start > 0 && end < m_reader.size())
                return true;
            const QStringView line = all.sliced(start, stop - start);
            if (stop >= first) {
                TextOffset at = offset;
                if (!scanText(line, std::max<qsizetype>(0, first - start), at, sink))
                    return false;
            }
            if (stop == all.size())
                return true;
            offset += utf8Length(line) + 1;
            if (all[stop] == u'\r' && stop + 1 < all.size() && all[stop + 1] == u'\n') {
                ++stop;
                ++offset;
            }
            start = stop + 1;
        }
    }

    // offset は text の先頭の位置
    bool scanText(QStringView text, qsizetype from, TextOffset offset, const Sink &sink)
    {
        qsizetype known = 0; // offset が指している位置
        const auto advanceTo = [&](qsizetype position) {
            offset += utf8Length(text.sliced(known, position - known));
            known = position;
            return offset;
        };
        while (from <= text.size()) {
            if (++m_steps % 256 == 0 && m_cancel.isCancelled()) {
                result.status = SearchStatus::Cancelled;
                return false;
            }
            // text は正しいことが分かっているので、照合のたびに全体を検査させない
            const QRegularExpressionMatch match
                = m_regex.matchView(text, from, QRegularExpression::NormalMatch,
                                    QRegularExpression::DontCheckSubjectStringMatchOption);
            if (!match.isValid()) {
                result.status = SearchStatus::MatchFailed;
                return false;
            }
            if (!match.hasMatch())
                return true;
            const qsizetype start = match.capturedStart();
            const qsizetype end = match.capturedEnd();
            SearchMatch found;
            found.offset = advanceTo(start);
            found.length = advanceTo(end) - found.offset;
            if (m_query.replacement)
                found.replacement = replacementFor(match);
            if (!sink(std::move(found)))
                return false;
            from = end;
            if (start == end) {
                // 空の一致の後は1文字進める
                const bool pair = end + 1 < text.size()
                    && (text[end].isHighSurrogate()
                        || (text[end] == u'\r' && text[end + 1] == u'\n'));
                from += pair ? 2 : 1;
            }
        }
        return true;
    }

    std::string replacementFor(const QRegularExpressionMatch &match) const
    {
        if (!m_query.regex)
            return *m_query.replacement;
        const int groups = m_regex.captureCount();
        QString out;
        const QString &in = m_replacement;
        for (qsizetype i = 0; i < in.size(); ++i) {
            const QChar c = in[i];
            const QChar next = i + 1 < in.size() ? in[i + 1] : QChar();
            const bool dollar = c == u'$';
            if ((!dollar && c != u'\\') || next.isNull()) {
                out += c;
                continue;
            }
            if (next >= u'0' && next <= u'9') {
                int group = next.digitValue();
                qsizetype used = 1;
                // その番号のグループがあるときだけ、2桁として読む
                if (i + 2 < in.size() && in[i + 2] >= u'0' && in[i + 2] <= u'9'
                    && group * 10 + in[i + 2].digitValue() <= groups) {
                    group = group * 10 + in[i + 2].digitValue();
                    used = 2;
                }
                if (group <= groups) {
                    out += match.capturedView(group);
                    i += used;
                    continue;
                }
            } else if (dollar && next == u'&') {
                out += match.capturedView(0);
                ++i;
                continue;
            } else if (dollar && next == u'{') {
                const qsizetype close = in.indexOf(u'}', i);
                const QString name = close < 0 ? QString() : in.mid(i + 2, close - i - 2);
                bool isNumber = false;
                const int number = name.toInt(&isNumber);
                if (isNumber && number >= 0 && number <= groups) {
                    out += match.capturedView(number);
                    i = close;
                    continue;
                }
                if (!name.isEmpty() && m_groupNames.contains(name)) {
                    out += match.captured(name);
                    i = close;
                    continue;
                }
            } else if (dollar && next == u'$') {
                out += u'$';
                ++i;
                continue;
            } else if (!dollar) {
                const char16_t escaped = next == u'n' ? u'\n'
                    : next == u't'                    ? u'\t'
                    : next == u'r'                    ? u'\r'
                    : next == u'\\' || next == u'$'   ? next.unicode()
                                                      : u'\0';
                if (escaped) {
                    out += QChar(escaped);
                    ++i;
                    continue;
                }
            }
            out += c; // 解釈できない書き方は、そのまま残す
        }
        return out.toStdString();
    }

    const ITextReader &m_reader;
    const SearchQuery &m_query;
    const CancelToken &m_cancel;
    QRegularExpression m_regex;
    QString m_replacement;
    QStringList m_groupNames;
    Unit m_unit = Unit::Line;
    std::uint64_t m_steps = 0;
};

} // namespace

SearchResult RegexTextSearch::findAll(const ITextReader &reader, const SearchQuery &query,
                                      TextRange range, const CancelToken &cancel) const
{
    Scanner scanner(reader, query, cancel);
    SearchResult &result = scanner.result;
    if (scanner.usable()) {
        scanner.forward(range, [&](SearchMatch match) {
            if (query.maxMatches > 0
                && static_cast<std::int64_t>(result.matches.size()) >= query.maxMatches) {
                result.truncated = true;
                return false;
            }
            result.matches.push_back(std::move(match));
            return true;
        });
    }
    if (result.status != SearchStatus::Ok)
        result.matches.clear();
    return std::move(result);
}

SearchResult RegexTextSearch::findNext(const ITextReader &reader, const SearchQuery &query,
                                       TextOffset from, bool wrap, const CancelToken &cancel) const
{
    Scanner scanner(reader, query, cancel);
    SearchResult &result = scanner.result;
    const auto first = [&result](SearchMatch match) {
        result.matches.push_back(std::move(match));
        return false;
    };
    if (scanner.usable())
        scanner.forward({from, reader.size()}, first);
    if (scanner.usable() && result.matches.empty() && wrap && from > 0) {
        scanner.forward({0, reader.size()}, first);
        result.wrapped = !result.matches.empty();
    }
    return std::move(result);
}

SearchResult RegexTextSearch::findPrevious(const ITextReader &reader, const SearchQuery &query,
                                           TextOffset from, bool wrap,
                                           const CancelToken &cancel) const
{
    Scanner scanner(reader, query, cancel);
    SearchResult &result = scanner.result;
    if (!scanner.usable())
        return std::move(result);
    std::optional<SearchMatch> found = scanner.lastBefore(from);
    if (!found && wrap && result.status == SearchStatus::Ok) {
        found = scanner.lastBefore(reader.size() + 1);
        result.wrapped = found.has_value();
    }
    if (found && result.status == SearchStatus::Ok)
        result.matches.push_back(std::move(*found));
    return std::move(result);
}

} // namespace igusado::igusa
