// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/decoration/markdownhighlighter.h>

#include <igusado/igusa/common/textnavigation.h>

#include <QChar>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace igusado::igusa {

namespace {

enum Flag : unsigned {
    Mark = 1,
    Code = 2,
    Url = 4,
    Quote = 8,
    Heading = 16,
    ListMarker = 32,
    Link = 64,
    Bold = 128,
    Italic = 256,
    StrikeOut = 512,
};

// 行の中の範囲に付けた印を集める
class Flags
{
public:
    void add(std::size_t begin, std::size_t end, unsigned flags)
    {
        if (begin < end) {
            m_events.push_back({begin, flags, 1});
            m_events.push_back({end, flags, -1});
        }
    }

    // 印の変わる所で分けて、位置の順に function(begin, end, flags) を呼ぶ
    template <typename Function> void forEach(Function function)
    {
        std::sort(m_events.begin(), m_events.end(),
                  [](const Event &a, const Event &b) { return a.at < b.at; });
        std::array<int, 10> counts{};
        unsigned current = 0;
        std::size_t begin = 0;
        for (std::size_t i = 0; i < m_events.size();) {
            const std::size_t at = m_events[i].at;
            for (; i < m_events.size() && m_events[i].at == at; ++i) {
                for (std::size_t bit = 0; bit < counts.size(); ++bit) {
                    if (m_events[i].flags & (1u << bit))
                        counts[bit] += m_events[i].change;
                }
            }
            unsigned next = 0;
            for (std::size_t bit = 0; bit < counts.size(); ++bit)
                next |= counts[bit] > 0 ? 1u << bit : 0;
            if (next == current)
                continue;
            if (current)
                function(begin, at, current);
            current = next;
            begin = at;
        }
    }

private:
    struct Event
    {
        std::size_t at;
        unsigned flags;
        int change;
    };
    std::vector<Event> m_events;
};

// 次の行に引き継ぐ状態
struct State
{
    int fence = 0;          // コードブロックの中なら 1 (```) か 2 (~~~)
    int fenceLength = 0;
    int quote = 0;          // 引用の深さ
    int list = 0;           // 箇条書きの項目の、内容の字下げ
    bool paragraph = false; // 前の行が段落の文

    static constexpr int maxLength = 127;
    static constexpr int maxQuote = 15;

    static State unpack(int value)
    {
        return {value & 3, (value >> 2) & 127, (value >> 9) & 15, (value >> 13) & 127,
                ((value >> 20) & 1) != 0};
    }
    int pack() const
    {
        return fence | fenceLength << 2 | quote << 9 | std::min(list, maxLength) << 13
            | (paragraph ? 1 << 20 : 0);
    }
};

bool isBlank(char c)
{
    return c == ' ' || c == '\t';
}

bool isDigit(char c)
{
    return c >= '0' && c <= '9';
}

bool isLetter(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool isAsciiPunctuation(char c)
{
    return c > ' ' && c < 0x7F && !isDigit(c) && !isLetter(c);
}

// 行の中の位置。字下げを数えるために桁も持つ
struct Cursor
{
    std::string_view text;
    std::size_t at = 0;
    int column = 0;

    bool atEnd() const { return at >= text.size(); }
    char current() const { return atEnd() ? '\0' : text[at]; }
    void skip(std::size_t count)
    {
        at += count;
        column += static_cast<int>(count);
    }
    void skipBlanks()
    {
        for (; !atEnd() && isBlank(text[at]); ++at)
            column += text[at] == '\t' ? 4 - column % 4 : 1;
    }
    // 今の位置から続く、同じ文字の数
    std::size_t run() const
    {
        std::size_t end = at;
        while (end < text.size() && text[end] == text[at])
            ++end;
        return end - at;
    }
    bool restIsBlank(std::size_t from) const
    {
        return std::all_of(text.begin() + static_cast<std::ptrdiff_t>(std::min(from, text.size())),
                           text.end(), isBlank);
    }
};

struct Block
{
    int state = 0;
    int heading = 0; // 見出しのレベル
    // 強調などを調べる範囲
    std::size_t begin = 0;
    std::size_t end = 0;
};

// 引用の記号を最大 limit 個まで読み飛ばし、その数を返す
int skipQuotes(Cursor &cursor, int limit, Flags *flags)
{
    int depth = 0;
    while (depth < limit) {
        Cursor next = cursor;
        next.skipBlanks();
        if (next.column - cursor.column > 3 || next.current() != '>')
            break;
        if (flags)
            flags->add(next.at, next.at + 1, Mark);
        next.skip(1);
        if (next.current() == ' ')
            next.skip(1);
        cursor = next;
        ++depth;
    }
    return depth;
}

// 水平線 (*** や - - - など)
bool isRule(std::string_view text)
{
    const char c = text.empty() ? '\0' : text.front();
    if (c != '*' && c != '-' && c != '_')
        return false;
    return std::all_of(text.begin(), text.end(), [c](char x) { return x == c || isBlank(x); })
        && std::count(text.begin(), text.end(), c) >= 3;
}

// 箇条書きの記号の長さ。記号でなければ 0
std::size_t listMarkerLength(const Cursor &cursor)
{
    const std::string_view text = cursor.text.substr(cursor.at);
    std::size_t length = 0;
    while (length < text.size() && length < 10 && isDigit(text[length]))
        ++length;
    if (length == 10 || length == text.size())
        return 0;
    const char c = text[length];
    if (length > 0 ? c != '.' && c != ')' : c != '-' && c != '+' && c != '*')
        return 0;
    ++length;
    return length == text.size() || isBlank(text[length]) ? length : 0;
}

// 行の種類を調べる。flags があれば、記号などの印を加える
Block parseBlock(std::string_view line, int before, Flags *flags)
{
    State state = State::unpack(before);
    const auto mark = [&](std::size_t begin, std::size_t end, unsigned flag) {
        if (flags)
            flags->add(begin, end, flag);
    };
    const auto finish = [&] { return Block{state.pack(), 0, 0, 0}; };

    if (state.fence) {
        Cursor cursor{line};
        const int depth = skipQuotes(cursor, state.quote, nullptr);
        const int base = cursor.column;
        const std::size_t content = cursor.at;
        cursor.skipBlanks();
        const int indent = cursor.column - base;
        if (depth == state.quote && (cursor.atEnd() || indent >= state.list)) {
            Cursor again{line};
            skipQuotes(again, state.quote, flags);
            const std::size_t length = cursor.atEnd() ? 0 : cursor.run();
            if (cursor.current() == (state.fence == 1 ? '`' : '~') && indent - state.list <= 3
                && length >= static_cast<std::size_t>(state.fenceLength)
                && cursor.restIsBlank(cursor.at + length)) {
                mark(cursor.at, cursor.at + length, Mark);
                state.fence = state.fenceLength = 0;
            } else {
                mark(content, line.size(), Code);
            }
            return finish();
        }
        // 引用や箇条書きが終わると、コードブロックも終わる
        state.fence = state.fenceLength = 0;
    }

    Cursor cursor{line};
    const int depth = skipQuotes(cursor, State::maxQuote, flags);
    if (depth != state.quote) {
        state.list = 0;
        if (depth > state.quote)
            state.paragraph = false;
        state.quote = depth;
    }
    if (depth > 0)
        mark(cursor.at, line.size(), Quote);

    const int base = cursor.column;
    int blockColumn = cursor.column;
    bool first = true; // 行の最初のブロック (箇条書きの記号の後ろではない)
    for (;;) {
        cursor.skipBlanks();
        if (cursor.atEnd()) {
            state.paragraph = false;
            return finish();
        }
        const int indent = cursor.column - blockColumn;
        const int outer = first ? std::min(indent, state.list) : 0;
        const int relative = indent - outer;
        const std::string_view rest = line.substr(cursor.at);
        const char c = rest.front();
        const auto startBlock = [&] {
            if (first)
                state.list = outer;
        };

        if (relative >= 4) {
            if (state.paragraph)
                break;
            startBlock();
            mark(cursor.at, line.size(), Code);
            return finish();
        }
        const std::size_t run = cursor.run();
        if (c == '#' && run <= 6 && (run == rest.size() || isBlank(rest[run]))) {
            startBlock();
            state.paragraph = false;
            std::size_t begin = cursor.at + run;
            mark(cursor.at, begin, Mark);
            while (begin < line.size() && isBlank(line[begin]))
                ++begin;
            // 後ろの # も記号
            std::size_t end = line.size();
            while (end > begin && isBlank(line[end - 1]))
                --end;
            std::size_t closing = end;
            while (closing > begin && line[closing - 1] == '#')
                --closing;
            if (closing < end && (closing == begin || isBlank(line[closing - 1]))) {
                mark(closing, end, Mark);
                end = closing;
            }
            mark(begin, end, Heading);
            return {state.pack(), static_cast<int>(run), begin, end};
        }
        if ((c == '`' || c == '~') && run >= 3
            && (c == '~' || rest.find('`', run) == std::string_view::npos)) {
            startBlock();
            state.paragraph = false;
            state.fence = c == '`' ? 1 : 2;
            state.fenceLength = static_cast<int>(std::min<std::size_t>(run, State::maxLength));
            mark(cursor.at, line.size(), Mark);
            return finish();
        }
        const bool underline = c == '=' && state.paragraph && first
            && cursor.restIsBlank(cursor.at + run);
        if (underline || isRule(rest)) {
            startBlock();
            state.paragraph = false;
            mark(cursor.at, line.size(), Mark);
            return finish();
        }
        if (c == '>') { // 箇条書きの中の引用
            startBlock();
            state.paragraph = false;
            mark(cursor.at, cursor.at + 1, Mark);
            cursor.skip(1);
            if (cursor.current() == ' ')
                cursor.skip(1);
            mark(cursor.at, line.size(), Quote);
            blockColumn = cursor.column;
            first = false;
            continue;
        }
        if (const std::size_t length = listMarkerLength(cursor)) {
            // 段落の途中では、内容があって 1 から始まるものだけが箇条書きになる
            const bool interrupts = !cursor.restIsBlank(cursor.at + length)
                && (!isDigit(c) || (c == '1' && length == 2));
            if (!state.paragraph || state.list > 0 || interrupts) {
                state.paragraph = false;
                mark(cursor.at, cursor.at + length, ListMarker);
                cursor.skip(length);
                Cursor content = cursor;
                content.skipBlanks();
                const int spaces = content.column - cursor.column;
                if (content.atEnd() || spaces > 4) {
                    blockColumn = cursor.column + 1;
                    state.list = blockColumn - base;
                    if (!content.atEnd())
                        cursor.skip(1);
                } else {
                    cursor = content;
                    blockColumn = cursor.column;
                    state.list = blockColumn - base;
                    const std::string_view item = line.substr(cursor.at);
                    if (item.size() > 3 && item[0] == '[' && item[2] == ']' && isBlank(item[3])
                        && (item[1] == ' ' || item[1] == 'x' || item[1] == 'X')) {
                        mark(cursor.at, cursor.at + 3, ListMarker);
                        cursor.skip(3);
                        break;
                    }
                }
                state.list = std::min(state.list, State::maxLength);
                first = false;
                continue;
            }
        }
        if (!state.paragraph)
            startBlock();
        break;
    }
    state.paragraph = true;
    return {state.pack(), 0, cursor.at, line.size()};
}

// 前後の文字の種類。強調の記号の判定に使う
struct Neighbor
{
    bool space = true;
    bool punctuation = false;
};

Neighbor classify(char32_t c)
{
    if (c == 0 || QChar::isSpace(c))
        return {};
    return {false, QChar::isPunct(c) || QChar::isSymbol(c)};
}

char32_t decodeAt(std::string_view text, std::size_t at)
{
    const auto lead = static_cast<unsigned char>(text[at]);
    if (lead < 0x80)
        return lead;
    const std::size_t length = lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
    char32_t c = lead & (0xFFu >> (length + 1));
    for (std::size_t i = 1; i < length && at + i < text.size(); ++i)
        c = c << 6 | (static_cast<unsigned char>(text[at + i]) & 0x3F);
    return c;
}

// 強調・コード・リンクなど、行の中の記法を調べる
class InlineParser
{
public:
    // text の中だけを調べる。印の位置には offset を加える
    InlineParser(std::string_view text, std::size_t offset, Flags &flags)
        : m_text(text)
        , m_offset(offset)
        , m_flags(flags)
    {
    }

    void parse()
    {
        findBackticks();
        std::size_t at = 0;
        while (at < m_text.size())
            at = step(at);
        matchDelimiters(0);
    }

private:
    static constexpr std::size_t none = static_cast<std::size_t>(-1);

    // 強調の記号の並び
    struct Delimiter
    {
        char c;
        std::size_t begin; // まだ使っていない部分
        std::size_t count;
        std::size_t length; // 元の長さ
        bool opens;
        bool closes;
        std::size_t previous = none;
        std::size_t next = none;
    };
    struct Bracket
    {
        std::size_t at;
        bool image;
        std::size_t delimiters; // この前にある Delimiter の数
    };
    struct Backticks
    {
        std::size_t begin;
        std::size_t length;
        std::size_t closer = none; // 同じ長さの、次の並びの番号
    };

    void mark(std::size_t begin, std::size_t end, unsigned flags)
    {
        m_flags.add(m_offset + begin, m_offset + end, flags);
    }

    char at(std::size_t i) const { return i < m_text.size() ? m_text[i] : '\0'; }

    std::size_t runEnd(std::size_t begin) const
    {
        std::size_t end = begin;
        while (end < m_text.size() && m_text[end] == m_text[begin])
            ++end;
        return end;
    }

    void findBackticks()
    {
        for (std::size_t i = m_text.find('`'); i != std::string_view::npos;) {
            const std::size_t end = runEnd(i);
            m_backticks.push_back({i, end - i});
            i = m_text.find('`', end);
        }
        std::vector<std::pair<std::size_t, std::size_t>> lengths; // 長さと、最も近い並び
        for (std::size_t i = m_backticks.size(); i-- > 0;) {
            const std::size_t length = m_backticks[i].length;
            const auto found = std::find_if(lengths.begin(), lengths.end(),
                                            [length](const auto &l) { return l.first == length; });
            if (found == lengths.end()) {
                lengths.push_back({length, i});
            } else {
                m_backticks[i].closer = found->second;
                found->second = i;
            }
        }
    }

    // i の文字を調べて、次に調べる位置を返す
    std::size_t step(std::size_t i)
    {
        switch (m_text[i]) {
        case '\\':
            if (isAsciiPunctuation(at(i + 1))) {
                mark(i, i + 1, Mark);
                return m_text[i + 1] == '`' ? runEnd(i + 1) : i + 2; // 残りの ` もコードにしない
            }
            return i + 1;
        case '`':
            return codeSpan(i);
        case '<':
            return angle(i);
        case '!':
            if (at(i + 1) != '[')
                return i + 1;
            m_brackets.push_back({i, true, m_delimiters.size()});
            return i + 2;
        case '[':
            m_brackets.push_back({i, false, m_delimiters.size()});
            return i + 1;
        case ']':
            return closeBracket(i);
        case '*':
        case '_':
        case '~':
            return delimiter(i);
        case 'h':
        case 'w':
            return bareUrl(i);
        default:
            return i + 1;
        }
    }

    std::size_t codeSpan(std::size_t i)
    {
        while (m_backticks[m_nextBackticks].begin < i)
            ++m_nextBackticks;
        const Backticks &open = m_backticks[m_nextBackticks];
        const std::size_t begin = open.begin + open.length;
        if (open.closer == none)
            return begin;
        const Backticks &close = m_backticks[open.closer];
        const std::size_t end = close.begin + close.length;
        mark(i, end, Code);
        mark(i, begin, Mark);
        mark(close.begin, end, Mark);
        return end;
    }

    // <https://...> や HTML のタグ
    std::size_t angle(std::size_t i)
    {
        std::size_t end = i + 1;
        bool url = false;
        bool blank = false;
        while (end < m_text.size() && m_text[end] != '>' && m_text[end] != '<') {
            blank = blank || isBlank(m_text[end]);
            url = url || m_text[end] == ':' || m_text[end] == '@';
            ++end;
        }
        if (at(end) != '>')
            return i + 1;
        const char first = at(i + 1);
        if (url && !blank && (isLetter(first) || isDigit(first))) {
            mark(i, i + 1, Mark);
            mark(i + 1, end, Url);
            mark(end, end + 1, Mark);
            return end + 1;
        }
        const bool tag = isLetter(first) || first == '!' || (first == '/' && isLetter(at(i + 2)));
        if (!tag)
            return i + 1;
        mark(i, end + 1, Mark);
        return end + 1;
    }

    std::size_t bareUrl(std::size_t i)
    {
        const std::string_view rest = m_text.substr(i);
        const auto startsWith = [&](std::string_view s) { return rest.substr(0, s.size()) == s; };
        const std::size_t scheme = startsWith("https://") ? 8
            : startsWith("http://")                       ? 7
            : startsWith("www.")                          ? 4
                                                          : 0;
        if (scheme == 0 || (i > 0 && (isLetter(m_text[i - 1]) || isDigit(m_text[i - 1]))))
            return i + 1;
        std::size_t end = i + scheme;
        int open = 0; // 閉じていない ( の数
        while (end < m_text.size() && !isBlank(m_text[end]) && m_text[end] != '<'
               && m_text[end] != '`' && !(m_text[end] == ']' && !m_brackets.empty())) {
            open += m_text[end] == '(' ? 1 : m_text[end] == ')' ? -1 : 0;
            ++end;
        }
        // 文末の記号は URL に含めない
        while (end > i + scheme) {
            const char c = m_text[end - 1];
            if (c == ')' && open < 0)
                ++open;
            else if (std::string_view("?!.,:;*_~'\"").find(c) == std::string_view::npos)
                break;
            --end;
        }
        if (end == i + scheme)
            return i + 1;
        mark(i, end, Url);
        return end;
    }

    std::size_t delimiter(std::size_t i)
    {
        const char c = m_text[i];
        const std::size_t end = runEnd(i);
        if (c == '~' && end - i > 2)
            return end;
        std::size_t last = i; // 前の文字の先頭
        while (last > 0 && (static_cast<unsigned char>(m_text[--last]) & 0xC0) == 0x80) {
        }
        const Neighbor before = i > 0 ? classify(decodeAt(m_text, last)) : Neighbor();
        const Neighbor after = end < m_text.size() ? classify(decodeAt(m_text, end)) : Neighbor();
        const bool left = !after.space
            && (!after.punctuation || before.space || before.punctuation);
        const bool right = !before.space
            && (!before.punctuation || after.space || after.punctuation);
        const bool opens = left && (c != '_' || !right || before.punctuation);
        const bool closes = right && (c != '_' || !left || after.punctuation);
        if (opens || closes)
            m_delimiters.push_back({c, i, end - i, end - i, opens, closes});
        return end;
    }

    // first 以降の記号の対応を調べて、取り除く
    void matchDelimiters(std::size_t first)
    {
        const std::size_t count = m_delimiters.size();
        for (std::size_t i = first; i < count; ++i) {
            m_delimiters[i].previous = i > first ? i - 1 : none;
            m_delimiters[i].next = i + 1 < count ? i + 1 : none;
        }
        const auto unlink = [this](std::size_t i) {
            const Delimiter &d = m_delimiters[i];
            if (d.previous != none)
                m_delimiters[d.previous].next = d.next;
            if (d.next != none)
                m_delimiters[d.next].previous = d.previous;
        };
        // 対応する記号がないと分かっている所。同じ範囲を何度も調べないようにする
        std::array<std::size_t, 18> bottoms;
        bottoms.fill(none);

        std::size_t i = first < count ? first : none;
        while (i != none) {
            Delimiter &closer = m_delimiters[i];
            if (!closer.closes) {
                i = closer.next;
                continue;
            }
            const std::size_t kind = closer.c == '*' ? 0 : closer.c == '_' ? 1 : 2;
            std::size_t &bottom
                = bottoms[kind * 6 + (closer.opens ? 3 : 0) + closer.length % 3];
            std::size_t found = closer.previous;
            while (found != none && (bottom == none || found > bottom)
                   && !matches(m_delimiters[found], closer)) {
                found = m_delimiters[found].previous;
            }
            if (found == none || (bottom != none && found <= bottom)) {
                bottom = closer.previous;
                const std::size_t next = closer.next;
                if (!closer.opens)
                    unlink(i);
                i = next;
                continue;
            }
            Delimiter &opener = m_delimiters[found];
            const bool strike = closer.c == '~';
            const std::size_t used = strike ? closer.count
                : opener.count >= 2 && closer.count >= 2 ? 2
                                                         : 1;
            const std::size_t openerEnd = opener.begin + opener.count;
            mark(openerEnd - used, openerEnd, Mark);
            mark(closer.begin, closer.begin + used, Mark);
            mark(openerEnd, closer.begin, strike ? StrikeOut : used == 2 ? Bold : Italic);
            opener.next = i; // 間にある記号は使わない
            closer.previous = found;
            opener.count -= used;
            closer.count -= used;
            closer.begin += used;
            if (opener.count == 0)
                unlink(found);
            if (closer.count == 0) {
                const std::size_t next = closer.next;
                unlink(i);
                i = next;
            }
        }
        m_delimiters.erase(m_delimiters.begin() + static_cast<std::ptrdiff_t>(first),
                           m_delimiters.end());
    }

    static bool matches(const Delimiter &opener, const Delimiter &closer)
    {
        if (opener.c != closer.c || !opener.opens)
            return false;
        if (closer.c == '~')
            return opener.length == closer.length;
        return !((opener.closes || closer.opens) && (opener.length + closer.length) % 3 == 0
                 && (opener.length % 3 != 0 || closer.length % 3 != 0));
    }

    std::size_t skipSpaces(std::size_t i) const
    {
        while (isBlank(at(i)))
            ++i;
        return i;
    }

    // ( から始まるリンク先。戻り値は ) の次で、正しくなければ none。リンク先の範囲を url に入れる
    std::size_t linkTarget(std::size_t i, TextRange &url) const
    {
        i = skipSpaces(i + 1);
        std::size_t begin = i;
        std::size_t end;
        if (at(i) == '<') {
            begin = ++i;
            while (i < m_text.size() && m_text[i] != '>' && m_text[i] != '<')
                i += m_text[i] == '\\' && isAsciiPunctuation(at(i + 1)) ? 2 : 1;
            if (at(i) != '>')
                return none;
            end = i++;
        } else {
            int depth = 0;
            for (; i < m_text.size() && !isBlank(m_text[i]); ++i) {
                if (m_text[i] == '\\' && isAsciiPunctuation(at(i + 1)))
                    ++i;
                else if (m_text[i] == '(' && ++depth > 32)
                    return none;
                else if (m_text[i] == ')' && depth-- == 0)
                    break;
            }
            end = i;
        }
        url = {static_cast<TextOffset>(begin), static_cast<TextOffset>(end)};
        const std::size_t next = skipSpaces(i);
        const char quote = at(next);
        if (next > i && (quote == '"' || quote == '\'' || quote == '(')) {
            const char close = quote == '(' ? ')' : quote;
            i = next + 1;
            while (i < m_text.size() && m_text[i] != close) {
                if (m_text[i] == '(' && close == ')')
                    return none;
                i += m_text[i] == '\\' ? 2 : 1;
            }
            i = skipSpaces(i + 1);
        } else {
            i = next;
        }
        return at(i) == ')' ? i + 1 : none;
    }

    std::size_t closeBracket(std::size_t i)
    {
        if (m_brackets.empty())
            return i + 1;
        const Bracket open = m_brackets.back();
        m_brackets.pop_back();
        // リンクの外側をリンクにすることはできない
        const bool inactive = !open.image && m_brackets.size() < m_inactive;
        m_inactive = std::min(m_inactive, m_brackets.size());
        if (inactive || at(i + 1) != '(')
            return i + 1;
        TextRange url;
        const std::size_t end = linkTarget(i + 1, url);
        if (end == none)
            return i + 1;
        const auto urlBegin = static_cast<std::size_t>(url.start);
        const auto urlEnd = static_cast<std::size_t>(url.end);
        const std::size_t textBegin = open.at + (open.image ? 2 : 1);
        mark(open.at, textBegin, Mark);
        mark(textBegin, i, Link);
        mark(i, urlBegin, Mark);
        mark(urlBegin, urlEnd, Url);
        mark(urlEnd, end, Mark);
        matchDelimiters(open.delimiters);
        if (!open.image)
            m_inactive = m_brackets.size();
        return end;
    }

    std::string_view m_text;
    std::size_t m_offset;
    Flags &m_flags;
    std::vector<Delimiter> m_delimiters;
    std::vector<Bracket> m_brackets;
    std::size_t m_inactive = 0; // これより前の [ は、リンクにならない
    std::vector<Backticks> m_backticks;
    std::size_t m_nextBackticks = 0;
};

TextStyle colored(QRgb color)
{
    TextStyle style;
    style.color = QColor(color);
    return style;
}

MarkdownTheme makeTheme(QRgb mark, QRgb heading, QRgb codeBackground, QRgb link, QRgb url,
                        QRgb quote, QRgb list)
{
    MarkdownTheme theme;
    theme.mark = colored(mark);
    theme.heading = colored(heading);
    theme.heading.bold = true;
    theme.code.background = QColor(codeBackground);
    theme.link = colored(link);
    theme.link.underline = true;
    theme.url = colored(url);
    theme.quote = colored(quote);
    theme.listMarker = colored(list);
    return theme;
}

} // namespace

MarkdownTheme MarkdownTheme::light()
{
    return makeTheme(0xB0B0B0, 0x1F3A5F, 0xEFEFEF, 0x0B62C4, 0x7A93B0, 0x5F6B66, 0xB05A00);
}

MarkdownTheme MarkdownTheme::dark()
{
    return makeTheme(0x6A6A6A, 0x9CC7F0, 0x363636, 0x6CB0F5, 0x7F95AD, 0xA3B0AA, 0xE0A060);
}

bool MarkdownTheme::operator==(const MarkdownTheme &other) const
{
    return mark == other.mark && heading == other.heading && code == other.code
        && link == other.link && url == other.url && quote == other.quote
        && listMarker == other.listMarker && headingScales == other.headingScales;
}

MarkdownHighlighter::MarkdownHighlighter(MarkdownTheme theme)
    : m_theme(std::move(theme))
{
}

TextStyle MarkdownHighlighter::styleOf(unsigned flags) const
{
    TextStyle style;
    const auto add = [&](unsigned flag, const TextStyle &overlay) {
        if (flags & flag)
            style = style.mergedWith(overlay);
    };
    add(Quote, m_theme.quote);
    add(Heading, m_theme.heading);
    add(ListMarker, m_theme.listMarker);
    add(Link, m_theme.link);
    add(Code, m_theme.code);
    add(Url, m_theme.url);
    add(Mark, m_theme.mark);
    style.bold = style.bold || (flags & Bold);
    style.italic = style.italic || (flags & Italic);
    style.strikeOut = style.strikeOut || (flags & StrikeOut);
    style.codeFont = style.codeFont || (flags & Code);
    return style;
}

int MarkdownHighlighter::highlight(std::string_view line, int state,
                                   std::vector<Token> &tokens) const
{
    Flags flags;
    const Block block = parseBlock(line, state, &flags);
    if (block.begin < block.end)
        InlineParser(line.substr(block.begin, block.end - block.begin), block.begin, flags).parse();
    flags.forEach([&](std::size_t begin, std::size_t end, unsigned current) {
        const TextStyle style = styleOf(current);
        if (!style.isPlain())
            tokens.push_back({begin, end - begin, style});
    });
    return block.state;
}

ISyntaxHighlighter::LineInfo MarkdownHighlighter::scan(std::string_view line, int state,
                                                       std::vector<Token> &) const
{
    const Block block = parseBlock(line, state, nullptr);
    // 中を調べる行なら文中のコード、そうでなければコードブロックを含むことがある
    const bool code = block.begin >= block.end
        ? !line.empty()
        : line.find('`', block.begin) != std::string_view::npos;
    const double scale = block.heading > 0
        ? m_theme.headingScales[static_cast<std::size_t>(block.heading - 1)]
        : 1;
    return {block.state, scale, code};
}

} // namespace igusado::igusa
