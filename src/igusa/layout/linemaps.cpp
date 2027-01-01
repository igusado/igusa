// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "layout/linemaps.h"

#include <algorithm>
#include <iterator>
#include <string>
#include <utility>

namespace igusado::igusa {

namespace {
constexpr std::size_t chunkLines = 512;
}

DisplayRow UnwrappedLineMap::rowAt(std::int64_t row) const
{
    row = std::clamp<std::int64_t>(row, 0, rowCount() - 1);
    return {row, m_reader.lineStart(row), m_reader.lineEnd(row), true, true};
}

// from の line 行目を加える。breakIndex はその行の最初の折り返し位置の番号で、次の行に進める
void WrappedLineMap::Chunk::append(const Chunk &from, std::size_t line, std::size_t &breakIndex)
{
    const std::int32_t count = from.rows[line];
    rows.push_back(count);
    rowCount += count;
    const auto begin = from.breaks.begin() + static_cast<std::ptrdiff_t>(breakIndex);
    breaks.insert(breaks.end(), begin, begin + (count - 1));
    breakIndex += static_cast<std::size_t>(count - 1);
}

WrappedLineMap::WrappedLineMap(const ITextReader &reader, bool wordWrap,
                               const IInlineMetrics *inlineMetrics)
    : m_reader(reader)
    , m_wordWrap(wordWrap)
    , m_inline(inlineMetrics)
{
}

void WrappedLineMap::wrapLine(std::string_view text, const RowMeasurer &measure, Chunk &out) const
{
    const double width = limit() + 0.01; // 小数の誤差で折り返さないようにする
    const auto isSpace = [](char32_t c) { return c == ' ' || c == '\t' || c == 0x3000; };
    std::int32_t rows = 1;
    std::size_t rowStart = 0;
    std::size_t wordBreak = 0;
    std::size_t at = 0;
    char32_t previous = 0;
    double x = 0;
    while (at < text.size()) {
        const TextCluster cluster = nextCluster(text, at);
        if (m_wordWrap && at > rowStart && canBreakBetween(previous, cluster.codepoint))
            wordBreak = at;
        const double advance = measure.advance(text, cluster, x);
        // 単語の直後の空白1つは、はみ出してもその行に残す (次の行の先頭に置かない)
        const bool hanging = m_wordWrap && isSpace(cluster.codepoint) && !isSpace(previous);
        if (x + advance > width && at > rowStart && !hanging) {
            rowStart = wordBreak > rowStart ? wordBreak : at;
            out.breaks.push_back(static_cast<std::int64_t>(rowStart));
            ++rows;
            at = rowStart;
            previous = 0;
            x = 0;
            continue;
        }
        x += advance;
        previous = cluster.codepoint;
        at += cluster.length;
    }
    out.rows.push_back(rows);
    out.rowCount += rows;
}

std::vector<std::int64_t> WrappedLineMap::wrapText(std::string_view text, TextOffset start,
                                                   const IInlineMetrics *inlineMetrics) const
{
    Chunk chunk;
    // 文字数で折り返すときは、オブジェクトも1文字と数える
    const RowMeasurer measure(measurer(), m_inline ? inlineMetrics : nullptr,
                              {start, start + static_cast<TextOffset>(text.size())});
    wrapLine(text, measure, chunk);
    return std::move(chunk.breaks);
}

// [first, last) の行を折り返す。行ごとに検索せず、テキストを順に読んで分ける
WrappedLineMap::Chunk WrappedLineMap::wrapLines(std::int64_t first, std::int64_t last) const
{
    Chunk out;
    const bool toEnd = last >= m_reader.lineCount();
    const TextOffset begin = m_reader.lineStart(first);
    const TextOffset end = toEnd ? m_reader.size() : m_reader.lineStart(last);
    std::string pending; // 断片をまたぐ行の前半
    bool afterCr = false;
    TextOffset lineStart = begin;
    TextOffset chunkStart = begin;
    const auto wrap = [&](std::string_view line) {
        wrapLine(line,
                 RowMeasurer(measurer(), m_inline,
                             {lineStart, lineStart + static_cast<TextOffset>(line.size())}),
                 out);
    };
    m_reader.visit(begin, end - begin, [&](std::string_view chunk) {
        std::size_t start = 0;
        if (afterCr && chunk.front() == '\n') {
            start = 1;
            ++lineStart;
        }
        afterCr = false;
        for (;;) {
            std::size_t at = start;
            while (at < chunk.size() && chunk[at] != '\n' && chunk[at] != '\r')
                ++at;
            const std::string_view part = chunk.substr(start, at - start);
            if (at == chunk.size()) {
                pending.append(part);
                chunkStart += static_cast<TextOffset>(chunk.size());
                return true;
            }
            if (pending.empty()) {
                wrap(part);
            } else {
                pending.append(part);
                wrap(pending);
                pending.clear();
            }
            start = at + 1;
            if (chunk[at] == '\r') {
                if (start == chunk.size())
                    afterCr = true;
                else if (chunk[start] == '\n')
                    ++start;
            }
            lineStart = chunkStart + static_cast<TextOffset>(start);
        }
    });
    if (toEnd)
        wrap(pending);
    return out;
}

// [first, last) の行を lines に置き換える
void WrappedLineMap::replaceLines(std::int64_t first, std::int64_t last, const Chunk &lines)
{
    std::size_t chunkBegin = 0;
    std::int64_t line = 0; // chunkBegin の最初の行
    while (chunkBegin < m_chunks.size()
           && line + static_cast<std::int64_t>(m_chunks[chunkBegin].rows.size()) <= first) {
        line += static_cast<std::int64_t>(m_chunks[chunkBegin++].rows.size());
    }

    std::vector<Chunk> packed;
    const auto add = [&packed](const Chunk &from, std::size_t index, std::size_t &breakIndex) {
        if (packed.empty() || packed.back().rows.size() >= chunkLines)
            packed.emplace_back();
        packed.back().append(from, index, breakIndex);
    };
    const auto addNewLines = [&] {
        std::size_t breakIndex = 0;
        for (std::size_t i = 0; i < lines.rows.size(); ++i)
            add(lines, i, breakIndex);
    };

    // 置き換える範囲にかかるかたまりを、残す行と新しい行で詰め直す
    std::size_t chunkEnd = chunkBegin;
    bool added = false;
    while (chunkEnd < m_chunks.size() && (line < last || !added)) {
        const Chunk &chunk = m_chunks[chunkEnd++];
        std::size_t breakIndex = 0;
        for (std::size_t i = 0; i < chunk.rows.size(); ++i, ++line) {
            if (line == first) {
                addNewLines();
                added = true;
            }
            if (line < first || line >= last)
                add(chunk, i, breakIndex);
            else
                breakIndex += static_cast<std::size_t>(chunk.rows[i] - 1);
        }
    }
    if (!added)
        addNewLines();

    const auto begin = m_chunks.begin() + static_cast<std::ptrdiff_t>(chunkBegin);
    const auto end = m_chunks.begin() + static_cast<std::ptrdiff_t>(chunkEnd);
    if (packed.size() == static_cast<std::size_t>(end - begin)) {
        std::move(packed.begin(), packed.end(), begin);
    } else {
        const auto at = m_chunks.erase(begin, end);
        m_chunks.insert(at, std::make_move_iterator(packed.begin()),
                        std::make_move_iterator(packed.end()));
    }
    m_lineCount = 0;
    m_rowCount = 0;
    for (Chunk &chunk : m_chunks) {
        chunk.firstLine = m_lineCount;
        chunk.firstRow = m_rowCount;
        m_lineCount += static_cast<std::int64_t>(chunk.rows.size());
        m_rowCount += chunk.rowCount;
    }
}

void WrappedLineMap::rebuild()
{
    m_chunks.clear();
    m_lineCount = 0;
    m_rowCount = 0;
    replaceLines(0, 0, wrapLines(0, m_reader.lineCount()));
}

void WrappedLineMap::textChanged(const TextChange &change)
{
    // 編集の前後で変わらない先頭側と末尾側の行を除き、間の行だけを計算し直す。
    // 直前の CR と LF のつながりが変わることがあるので、1つ前の位置の行から始める
    const std::int64_t first = m_reader.lineAt(change.offset - 1);
    const std::int64_t last = m_reader.lineAt(change.offset + change.insertedLength) + 1;
    const std::int64_t unchanged = m_reader.lineCount() - last;
    replaceLines(first, m_lineCount - unchanged, wrapLines(first, last));
}

DisplayRow WrappedLineMap::makeRow(const Chunk &chunk, std::int64_t line, std::size_t breakIndex,
                                   std::int32_t rows, std::int64_t rowInLine) const
{
    const TextOffset lineStart = m_reader.lineStart(line);
    const auto breakAt = [&](std::int64_t index) {
        return lineStart + chunk.breaks[breakIndex + static_cast<std::size_t>(index)];
    };
    DisplayRow row;
    row.line = line;
    row.isFirstOfLine = rowInLine == 0;
    row.isLastOfLine = rowInLine == rows - 1;
    row.start = row.isFirstOfLine ? lineStart : breakAt(rowInLine - 1);
    row.end = row.isLastOfLine ? m_reader.lineEnd(line) : breakAt(rowInLine);
    return row;
}

const WrappedLineMap::Chunk &WrappedLineMap::chunkAt(std::int64_t Chunk::*key,
                                                     std::int64_t value) const
{
    // 空のかたまりは作らないので、最初のかたまりは必ずある
    const auto next = std::partition_point(
        m_chunks.begin(), m_chunks.end(),
        [key, value](const Chunk &chunk) { return chunk.*key <= value; });
    return *std::prev(next);
}

DisplayRow WrappedLineMap::rowAt(std::int64_t row) const
{
    row = std::clamp<std::int64_t>(row, 0, m_rowCount - 1);
    const Chunk &chunk = chunkAt(&Chunk::firstRow, row);
    std::int64_t line = chunk.firstLine;
    std::int64_t rest = row - chunk.firstRow;
    std::size_t breakIndex = 0;
    for (const std::int32_t rows : chunk.rows) {
        if (rest < rows)
            return makeRow(chunk, line, breakIndex, rows, rest);
        rest -= rows;
        breakIndex += static_cast<std::size_t>(rows - 1);
        ++line;
    }
    return {};
}

std::int64_t WrappedLineMap::rowOf(TextOffset offset) const
{
    offset = std::clamp<TextOffset>(offset, 0, m_reader.size());
    const std::int64_t line = m_reader.lineAt(offset);
    const std::int64_t column = offset - m_reader.lineStart(line);
    const Chunk &chunk = chunkAt(&Chunk::firstLine, line);
    const std::int64_t rest = line - chunk.firstLine;
    std::int64_t before = 0;
    for (std::int64_t i = 0; i < rest; ++i)
        before += chunk.rows[static_cast<std::size_t>(i)];
    const auto begin = chunk.breaks.begin() + static_cast<std::ptrdiff_t>(before - rest);
    const auto end = begin + (chunk.rows[static_cast<std::size_t>(rest)] - 1);
    return chunk.firstRow + before + (std::upper_bound(begin, end, column) - begin);
}

CharacterLineMap::CharacterLineMap(const ITextReader &reader, int characters, int tabCharacters,
                                   bool wordWrap)
    : WrappedLineMap(reader, wordWrap)
    , m_measurer(std::max(1, tabCharacters))
    , m_characters(std::max(1, characters))
{
    rebuild();
}

PixelLineMap::PixelLineMap(const ITextReader &reader, const ITextMeasurer &measurer, double width,
                           bool wordWrap, const IInlineMetrics *inlineMetrics)
    : WrappedLineMap(reader, wordWrap, inlineMetrics)
    , m_measurer(measurer)
    , m_width(std::max(1.0, width))
{
    rebuild();
}

} // namespace igusado::igusa
