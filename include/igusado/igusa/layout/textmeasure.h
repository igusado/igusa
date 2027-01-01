// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/common/textnavigation.h>

#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

namespace igusado::igusa {

/// A character on the screen (a grapheme cluster). Combining characters and joined emoji are one
/// cluster.
struct TextCluster
{
    std::size_t begin = 0;
    std::size_t length = 0;
    char32_t codepoint = 0; ///< The first code point
};

/// @internal
/// The cluster that starts at at. text must be valid UTF-8, and at must be on a cluster boundary.
TextCluster nextCluster(std::string_view text, std::size_t at);

/// The interface for measuring the width of characters. The unit depends on the implementation,
/// such as pixels or characters.
class ITextMeasurer
{
public:
    virtual ~ITextMeasurer() = default;
    virtual double advance(std::string_view cluster, char32_t codepoint) const = 0;
    virtual double tabWidth() const = 0;

    /// Whether there is a separate font for code. If false, code is as wide as other text.
    virtual bool hasCodeFont() const { return false; }
    virtual double codeAdvance(std::string_view cluster, char32_t codepoint) const
    {
        return advance(cluster, codepoint);
    }
    virtual double codeTabWidth() const { return tabWidth(); }
};

/// The interface for changing the width of characters by position, for objects in a line and for
/// lines with larger text.
class IInlineMetrics
{
public:
    virtual ~IInlineMetrics() = default;
    /// Whether a range has characters whose width changes. If not, advanceAt() is not called.
    virtual bool appliesTo(TextRange range) const = 0;
    /// The width of the character that starts at offset. nullopt if it does not change.
    virtual std::optional<double> advanceAt(TextOffset offset, char32_t codepoint) const = 0;
    /// The scale of the font size in a range. It is the same throughout a line.
    virtual double scale(TextRange) const { return 1; }
    /// The parts of a range shown in the font for code, in order of position and not extending
    /// beyond the range.
    virtual std::vector<TextRange> codeRanges(TextRange) const { return {}; }
    /// Whether text typed at offset would be in the font for code.
    virtual bool insertsCode(TextOffset) const { return false; }
};

/// @internal
/// Finds the positions of characters in a row.
class RowMeasurer
{
public:
    /// range is where text is in the buffer. It can be omitted without inlineMetrics.
    explicit RowMeasurer(const ITextMeasurer &measurer,
                         const IInlineMetrics *inlineMetrics = nullptr, TextRange range = {});
    /// codeRanges are the parts shown in the font for code, from the start of the row.
    RowMeasurer(const ITextMeasurer &measurer, double scale, std::vector<TextRange> codeRanges);

    /// The width of a cluster that starts at x. A tab extends to the next tab stop.
    double advance(std::string_view text, const TextCluster &cluster, double x) const;
    /// Whether the character at offset from the start of the row is shown in the font for code.
    bool isCode(std::size_t offset) const;
    /// The width from the start of the row to offset, or to the start of the cluster if offset is
    /// inside one.
    double widthBefore(std::string_view text, std::size_t offset) const;
    double width(std::string_view text) const { return widthBefore(text, text.size()); }
    /// The cluster boundary nearest to x.
    std::size_t offsetNearX(std::string_view text, double x) const;

private:
    const ITextMeasurer &m_measurer;
    const IInlineMetrics *m_inline;
    TextOffset m_start;
    double m_scale; // Not applied to tab stops
    std::vector<TextRange> m_codeRanges; // From the start of the row
};

/// @internal
/// Whether a line may be wrapped between two characters. Avoids breaking words, and follows
/// simple Japanese line breaking rules.
bool canBreakBetween(char32_t before, char32_t after);

} // namespace igusado::igusa
