// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/decoration/textstyle.h>

namespace igusado::igusa {

TextStyle TextStyle::mergedWith(const TextStyle &overlay) const
{
    TextStyle result = *this;
    if (overlay.color.isValid())
        result.color = overlay.color;
    if (overlay.background.isValid())
        result.background = overlay.background;
    result.bold = bold || overlay.bold;
    result.italic = italic || overlay.italic;
    result.underline = underline || overlay.underline;
    result.strikeOut = strikeOut || overlay.strikeOut;
    result.codeFont = codeFont || overlay.codeFont;
    if (overlay.waveUnderline.isValid())
        result.waveUnderline = overlay.waveUnderline;
    return result;
}

} // namespace igusado::igusa
