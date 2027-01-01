// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/detail/textrendererbase.h>

#include <array>
#include <map>

namespace igusado::igusa {

/// A renderer that uses the text drawing of Qt (QPainter).
class QtTextRenderer : public TextRendererBase
{
public:
    QtTextRenderer();

protected:
    FontExtent prepareFont(const QFont &font, bool code) override;
    double measureCluster(std::string_view cluster, char32_t codepoint, bool code) const override;
    void drawText(QPainter &painter, const std::vector<TextLayer> &layers) const override;
    struct FontSet
    {
        /// The font for each combination of Face.
        std::array<QFont, faceCount> fonts;
        /// Whether characters are as wide as measured. If not, they are drawn one at a time at
        /// their positions.
        std::array<bool, faceCount> sameWidth{};
    };
    /// The fonts for a scale of the font size.
    const FontSet &fontSet(double scale) const;

private:
    // The usual font and the font for code, without kerning and ligatures so that the sum of the
    // widths matches what is drawn
    std::array<QFont, 2> m_fonts;
    mutable std::map<double, FontSet> m_fontSets;
};

} // namespace igusado::igusa
