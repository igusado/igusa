// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/layout/textmeasure.h>

#include "common/utf8.h"

#include <igusado/igusa/common/qtstring.h>

#include <QChar>
#include <QTextBoundaryFinder>

#include <algorithm>
#include <cmath>
#include <utility>

namespace igusado::igusa {

namespace {

struct Decoded
{
    char32_t codepoint = 0;
    std::size_t length = 0;
};

Decoded decode(std::string_view text, std::size_t at)
{
    const auto byte = [&](std::size_t i) {
        return static_cast<char32_t>(static_cast<unsigned char>(text[at + i]));
    };
    const char32_t lead = byte(0);
    if (lead < 0x80)
        return {lead, 1};
    if (lead < 0xE0)
        return {((lead & 0x1F) << 6) | (byte(1) & 0x3F), 2};
    if (lead < 0xF0)
        return {((lead & 0x0F) << 12) | ((byte(1) & 0x3F) << 6) | (byte(2) & 0x3F), 3};
    return {((lead & 0x07) << 18) | ((byte(1) & 0x3F) << 12) | ((byte(2) & 0x3F) << 6)
                | (byte(3) & 0x3F),
            4};
}

bool inRange(char32_t c, char32_t first, char32_t last)
{
    return c >= first && c <= last;
}

bool isRegionalIndicator(char32_t c)
{
    return inRange(c, 0x1F1E6, 0x1F1FF);
}

// 前の文字につながる可能性のある文字
bool mayExtend(char32_t c)
{
    if (c < 0x300 || inRange(c, 0x3400, 0x9FFF) || inRange(c, 0x309B, 0x30FF))
        return false;
    if (inRange(c, 0x1100, 0x11FF) || inRange(c, 0xA960, 0xA97F) || inRange(c, 0xD7B0, 0xD7FF))
        return true; // ハングルの字母
    if (c == 0x200C || c == 0x200D || inRange(c, 0x1F3FB, 0x1F3FF) || inRange(c, 0xE0020, 0xE007F))
        return true; // 接合子、絵文字の修飾
    switch (QChar::category(c)) {
    case QChar::Mark_NonSpacing:
    case QChar::Mark_SpacingCombining:
    case QChar::Mark_Enclosing:
        return true;
    default:
        return false;
    }
}

// クラスタの長さを Qt の書記素の判定で求める
std::size_t graphemeLength(std::string_view text)
{
    constexpr std::size_t window = 256; // これより長いクラスタは分ける
    std::size_t size = std::min(text.size(), window);
    while (size < text.size() && utf8::isContinuation(text[size]))
        --size;
    text = text.substr(0, size);
    const QString string = toQString(text);
    QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, string);
    const qsizetype boundary = finder.toNextBoundary();
    qsizetype units = 0;
    std::size_t length = 0;
    while (length < text.size() && (boundary < 0 || units < boundary)) {
        const Decoded c = decode(text, length);
        units += c.codepoint >= 0x10000 ? 2 : 1;
        length += c.length;
    }
    return length;
}

bool isSpace(char32_t c)
{
    return c == ' ' || c == '\t' || c == 0x3000;
}

// 単語の途中でも折り返してよい文字 (和文・中国語・全角など)
bool isIdeographic(char32_t c)
{
    return inRange(c, 0x2E80, 0xA4CF) || inRange(c, 0xF900, 0xFAFF) || inRange(c, 0xFE30, 0xFE4F)
        || inRange(c, 0xFF00, 0xFFEF) || inRange(c, 0x1F000, 0x1FAFF)
        || inRange(c, 0x20000, 0x3FFFF) || c == 0xFFFC; // 行の中のオブジェクト
}

bool contains(std::u32string_view set, char32_t c)
{
    return set.find(c) != std::u32string_view::npos;
}

} // namespace

TextCluster nextCluster(std::string_view text, std::size_t at)
{
    const Decoded first = decode(text, at);
    TextCluster cluster{at, first.length, first.codepoint};
    const std::size_t next = at + first.length;
    if (next >= text.size() || static_cast<unsigned char>(text[next]) < 0x80)
        return cluster;
    const char32_t following = decode(text, next).codepoint;
    if (mayExtend(following)
        || (isRegionalIndicator(first.codepoint) && isRegionalIndicator(following))) {
        cluster.length = graphemeLength(text.substr(at));
    }
    return cluster;
}

RowMeasurer::RowMeasurer(const ITextMeasurer &measurer, const IInlineMetrics *inlineMetrics,
                         TextRange range)
    : m_measurer(measurer)
    , m_inline(inlineMetrics && inlineMetrics->appliesTo(range) ? inlineMetrics : nullptr)
    , m_start(range.start)
    , m_scale(inlineMetrics ? inlineMetrics->scale(range) : 1)
{
    if (!inlineMetrics || !measurer.hasCodeFont())
        return;
    m_codeRanges = inlineMetrics->codeRanges(range);
    for (TextRange &code : m_codeRanges)
        code = {code.start - range.start, code.end - range.start};
}

RowMeasurer::RowMeasurer(const ITextMeasurer &measurer, double scale,
                         std::vector<TextRange> codeRanges)
    : m_measurer(measurer)
    , m_inline(nullptr)
    , m_start(0)
    , m_scale(scale)
    , m_codeRanges(std::move(codeRanges))
{
}

bool RowMeasurer::isCode(std::size_t offset) const
{
    const auto at = static_cast<TextOffset>(offset);
    const auto found = std::partition_point(m_codeRanges.begin(), m_codeRanges.end(),
                                            [at](const TextRange &r) { return r.end <= at; });
    return found != m_codeRanges.end() && found->start <= at;
}

double RowMeasurer::advance(std::string_view text, const TextCluster &cluster, double x) const
{
    if (m_inline) {
        if (const auto special = m_inline->advanceAt(
                m_start + static_cast<TextOffset>(cluster.begin), cluster.codepoint)) {
            return *special;
        }
    }
    const bool code = isCode(cluster.begin);
    if (cluster.codepoint == '\t') {
        const double tab = code ? m_measurer.codeTabWidth() : m_measurer.tabWidth();
        // 誤差で幅がほぼ 0 のタブにならないようにする
        return (std::floor(x / tab + 1e-6) + 1) * tab - x;
    }
    const std::string_view character = text.substr(cluster.begin, cluster.length);
    return m_scale
        * (code ? m_measurer.codeAdvance(character, cluster.codepoint)
                : m_measurer.advance(character, cluster.codepoint));
}

double RowMeasurer::widthBefore(std::string_view text, std::size_t offset) const
{
    double x = 0;
    for (std::size_t at = 0; at < text.size();) {
        const TextCluster cluster = nextCluster(text, at);
        at += cluster.length;
        if (offset < at)
            break;
        x += advance(text, cluster, x);
    }
    return x;
}

std::size_t RowMeasurer::offsetNearX(std::string_view text, double x) const
{
    double left = 0;
    for (std::size_t at = 0; at < text.size();) {
        const TextCluster cluster = nextCluster(text, at);
        const double width = advance(text, cluster, left);
        if (x < left + width / 2)
            return at;
        left += width;
        at += cluster.length;
    }
    return text.size();
}

bool canBreakBetween(char32_t before, char32_t after)
{
    if (isSpace(after))
        return false;
    if (isSpace(before))
        return true;
    if (!isIdeographic(before) && !isIdeographic(after))
        return before == '-';
    // 行頭・行末に置かない文字
    if (contains(U"、。，．,.・：；:;？！?!ー゛゜ヽヾゝゞ々’”)）]］}｝〕〉》」』】ぁぃぅぇぉっゃゅょゎァィゥェォッャュョヮヵヶ",
                 after)) {
        return false;
    }
    return !contains(U"‘“(（[［{｛〔〈《「『【", before);
}

} // namespace igusado::igusa
