// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <QColor>

namespace igusado::igusa {

/// The style of characters. It does not change their size or width, except for codeFont.
struct TextStyle
{
    QColor color;      ///< The usual color if invalid
    QColor background; ///< Not filled if invalid
    bool bold = false;
    bool italic = false;
    bool underline = false;
    bool strikeOut = false;
    QColor waveUnderline; ///< The color of a wavy line below the text. None if invalid
    /// Shows the text in the font for code (RenderOptions::codeFont). This changes the width of
    /// the characters, so only CompoundTextEditor and the classes derived from it use it.
    bool codeFont = false;

    bool isPlain() const { return *this == TextStyle(); }
    /// This style with overlay on top of it.
    TextStyle mergedWith(const TextStyle &overlay) const;

    bool operator==(const TextStyle &other) const
    {
        return color == other.color && background == other.background && bold == other.bold
            && italic == other.italic && underline == other.underline
            && strikeOut == other.strikeOut && waveUnderline == other.waveUnderline
            && codeFont == other.codeFont;
    }
    bool operator!=(const TextStyle &other) const { return !(*this == other); }
};

} // namespace igusado::igusa
