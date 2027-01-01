// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "decoration/syntaxdecorations.h"

#include <algorithm>
#include <chrono>
#include <string>
#include <utility>

namespace igusado::igusa {

namespace {

// 一度に読む長さ。編集の後は数行で済むことが多いので、小さく始めて倍にしていく
constexpr std::int64_t firstBlockSize = 1024;
constexpr std::int64_t maxBlockSize = 64 * 1024;

// text を行に分けて、改行を含まない行を順に渡す。false が返ったら終える
template <typename Function> void forEachLine(std::string_view text, Function function)
{
    std::size_t start = 0;
    for (;;) {
        std::size_t end = start;
        while (end < text.size() && text[end] != '\n' && text[end] != '\r')
            ++end;
        if (!function(text.substr(start, end - start), start) || end == text.size())
            return;
        const bool crLf = text[end] == '\r' && end + 1 < text.size() && text[end + 1] == '\n';
        start = end + (crLf ? 2 : 1);
    }
}

} // namespace

void SyntaxDecorations::setHighlighter(std::shared_ptr<const ISyntaxHighlighter> highlighter)
{
    const bool scaled = m_scaledCount > 0;
    const bool code = std::any_of(m_lines.begin(), m_lines.end(),
                                  [](const Line &l) { return l.code; });
    m_highlighter = std::move(highlighter);
    m_lines.assign(m_highlighter ? static_cast<std::size_t>(m_reader.lineCount()) : 0, {});
    m_next = m_dirtyEnd = m_known = m_scaledCount = 0;
    if (scaled)
        changed({0, m_reader.size()});
    else if (code)
        changed({0, m_reader.size()}, DecorationChange::CodeFont);
}

void SyntaxDecorations::textChanged(const TextChange &change)
{
    if (!m_highlighter)
        return;
    // 変わった行は、編集前の [first, oldLast) が編集後の [first, last) になる
    const std::int64_t first = m_reader.lineAt(change.offset - 1);
    const std::int64_t last = m_reader.lineAt(change.offset + change.insertedLength) + 1;
    const std::int64_t oldCount = static_cast<std::int64_t>(m_lines.size());
    const std::int64_t oldLast = oldCount - (m_reader.lineCount() - last);

    // 後ろの行は、変わる前の最後の行の状態を前提にしている。比べられるように残しておく
    const Line lastInfo = m_lines[static_cast<std::size_t>(oldLast - 1)];
    const auto at = [this](std::int64_t line) {
        return m_lines.begin() + static_cast<std::ptrdiff_t>(line);
    };
    const auto countScaled = [&](std::int64_t end) {
        return std::count_if(at(first), at(end), [](const Line &l) { return l.scale != 1; });
    };
    m_scaledCount -= countScaled(oldLast);
    const std::int64_t common = std::min(last, oldLast);
    if (last > oldLast)
        m_lines.insert(at(common), static_cast<std::size_t>(last - oldLast), Line());
    else
        m_lines.erase(at(common), at(oldLast));
    m_lines[static_cast<std::size_t>(last - 1)] = lastInfo;
    m_scaledCount += countScaled(last);
    // この後で折り返されるときに、今の前の行の状態で求めた範囲が使われるようにする
    std::for_each(at(first), at(last), [](Line &l) { l.code = true; });

    if (m_known <= first)
        return; // まだ調べていない所の編集
    const auto moved = [&](std::int64_t line) {
        return line >= oldLast ? line + last - oldLast : line > first ? last : line;
    };
    const bool pending = m_next < m_known;
    const std::int64_t next = m_next;
    m_dirtyEnd = std::max(last, pending ? moved(m_dirtyEnd) : last);
    m_known = std::max(moved(m_known), last);
    m_next = pending ? std::min(first, next) : first;
}

double SyntaxDecorations::scaleAt(TextOffset offset) const
{
    if (m_scaledCount == 0)
        return 1;
    return m_lines[static_cast<std::size_t>(m_reader.lineAt(offset))].scale;
}

std::vector<std::int64_t> SyntaxDecorations::scaledLines(std::int64_t first,
                                                         std::int64_t last) const
{
    std::vector<std::int64_t> result;
    for (std::int64_t line = first; m_scaledCount > 0 && line < last; ++line) {
        if (m_lines[static_cast<std::size_t>(line)].scale != 1)
            result.push_back(line);
    }
    return result;
}

bool SyntaxDecorations::mayHaveCode(TextRange range) const
{
    if (!m_highlighter)
        return false;
    std::int64_t line = m_reader.lineAt(range.start);
    if (line > m_known)
        return false;
    const std::int64_t last = std::min(m_reader.lineAt(range.end), m_known);
    for (; line <= last; ++line) {
        if (m_lines[static_cast<std::size_t>(line)].code)
            return true;
    }
    return false;
}

std::vector<std::int64_t> SyntaxDecorations::codeLines(std::int64_t first,
                                                       std::int64_t last) const
{
    std::vector<std::int64_t> result;
    last = std::min(last, m_known + 1);
    for (std::int64_t line = first; m_highlighter && line < last; ++line) {
        if (m_lines[static_cast<std::size_t>(line)].code)
            result.push_back(line);
    }
    return result;
}

bool SyntaxDecorations::insertsCode(TextOffset offset) const
{
    const std::int64_t line = m_reader.lineAt(offset);
    if (!m_highlighter || line > m_known)
        return false;
    const TextOffset start = m_reader.lineStart(line);
    if (m_reader.lineEnd(line) - start >= static_cast<TextOffset>(maxLineLength))
        return false;
    // 実際に1文字入れた行を調べる
    std::string text = m_reader.lineText(line);
    const auto at = static_cast<std::size_t>(offset - start);
    text.insert(at, 1, 'x');
    std::vector<ISyntaxHighlighter::Token> tokens;
    m_highlighter->highlight(
        text, line == 0 ? 0 : m_lines[static_cast<std::size_t>(line - 1)].state, tokens);
    return std::any_of(tokens.begin(), tokens.end(), [at](const ISyntaxHighlighter::Token &t) {
        return t.style.codeFont && t.begin <= at && at < t.begin + t.length;
    });
}

bool SyntaxDecorations::isComplete() const
{
    return !m_highlighter || m_next >= m_reader.lineCount();
}

TextRange SyntaxDecorations::advance(double milliseconds)
{
    if (isComplete())
        return {};
    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + std::chrono::duration<double, std::milli>(milliseconds);
    const std::int64_t begin = m_next;
    std::int64_t end = begin; // 最後に調べた行の次
    // 倍率の変わった行の範囲
    std::int64_t scaledBegin = -1;
    std::int64_t scaledEnd = -1;
    // コード用のフォントの範囲が変わったかもしれない行の範囲
    std::int64_t codeBegin = -1;
    std::int64_t codeEnd = -1;
    std::vector<ISyntaxHighlighter::Token> tokens;
    std::int64_t blockSize = firstBlockSize;
    do {
        const std::int64_t blockLine = m_next;
        const TextOffset start = m_reader.lineStart(blockLine);
        const std::int64_t blockEnd = m_reader.lineAt(start + blockSize) + 1;
        const TextOffset stop = blockEnd < m_reader.lineCount() ? m_reader.lineStart(blockEnd)
                                                                : m_reader.size();
        const std::string text = m_reader.text(start, stop - start);
        forEachLine(text, [&](std::string_view line, std::size_t) {
            const auto index = static_cast<std::size_t>(m_next);
            Line info{index == 0 ? 0 : m_lines[index - 1].state, 1, false, false};
            if (line.size() <= maxLineLength) {
                tokens.clear();
                const auto scanned = m_highlighter->scan(line, info.state, tokens);
                info = {scanned.state, static_cast<float>(scanned.scale), scanned.code,
                        false};
            }
            const Line old = std::exchange(m_lines[index], info);
            const bool same = m_next < m_known && old.state == info.state;
            if (old.scale != info.scale) {
                m_scaledCount += (info.scale != 1 ? 1 : 0) - (old.scale != 1 ? 1 : 0);
                if (scaledBegin < 0)
                    scaledBegin = m_next;
                scaledEnd = m_next;
            }
            if (old.state != info.state && index + 1 < m_lines.size())
                m_lines[index + 1].isStale = true;
            if ((old.code || info.code) && (old.isStale || m_next >= m_known)) {
                if (codeBegin < 0)
                    codeBegin = m_next;
                codeEnd = m_next;
            }
            end = ++m_next;
            if (m_next >= m_known) {
                m_known = m_next;
                m_dirtyEnd = m_next;
            } else if (!same) {
                m_dirtyEnd = std::max(m_dirtyEnd, m_next + 1); // 次の行にも影響する
            } else if (m_next >= m_dirtyEnd) {
                m_next = m_known; // 以降の行は変わらない
                return false;
            }
            return m_next < blockEnd;
        });
        blockSize = std::min(blockSize * 2, maxBlockSize);
    } while (!isComplete() && Clock::now() < deadline);
    if (scaledBegin >= 0)
        changed({m_reader.lineStart(scaledBegin), m_reader.lineEnd(scaledEnd)});
    if (codeBegin >= 0) {
        changed({m_reader.lineStart(codeBegin), m_reader.lineEnd(codeEnd)},
                DecorationChange::CodeFont);
    }
    return {begin, end};
}

StyleSpans SyntaxDecorations::styles(TextRange range) const
{
    StyleSpans spans;
    if (!m_highlighter)
        return spans;
    std::vector<ISyntaxHighlighter::Token> tokens;
    std::int64_t line = m_reader.lineAt(range.start);
    const std::int64_t last = m_reader.lineAt(range.end);
    // 行の先頭の状態が分かっている行まで
    for (; line <= last && line <= m_known; ++line) {
        const TextOffset start = m_reader.lineStart(line);
        if (m_reader.lineEnd(line) - start > static_cast<TextOffset>(maxLineLength))
            continue;
        tokens.clear();
        m_highlighter->highlight(m_reader.lineText(line),
                                 line == 0 ? 0 : m_lines[static_cast<std::size_t>(line - 1)].state,
                                 tokens);
        for (const ISyntaxHighlighter::Token &token : tokens) {
            spans.push_back({start + static_cast<TextOffset>(token.begin),
                             static_cast<std::int64_t>(token.length), token.style});
            // 折り返しと表示が食い違わないように、折り返し直すまでは使わない
            if (!m_lines[static_cast<std::size_t>(line)].code)
                spans.back().style.codeFont = false;
        }
    }
    return spans;
}

} // namespace igusado::igusa
