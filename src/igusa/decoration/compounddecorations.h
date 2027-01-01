// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
// Internal header: not part of the public API. It may change without notice.
#pragma once

#include "decoration/styleddecorations.h"

#include <igusado/igusa/decoration/inlineobjects.h>
#include <igusado/igusa/layout/textmeasure.h>

#include <vector>

namespace igusado::igusa {

// 文字の装飾に、行の中のオブジェクトと、行ごとの文字の大きさを加える (CompoundTextEditor 用)
class CompoundDecorations : public StyledDecorations, public IInlineMetrics
{
public:
    explicit CompoundDecorations(const ITextReader &reader);

    void textChanged(const TextChange &change) override;
    TextAttributes attributes(TextRange range) const override;
    void setAttributes(TextRange range, const TextAttributes &attributes) override;
    PlacedObjects objectsIn(TextRange range) const override { return objects.inRange(range); }
    const IInlineMetrics *inlineMetrics() const override { return this; }

    // objectCharacter のある位置に置く
    void place(TextOffset offset, InlineObjectPtr object);

    bool appliesTo(TextRange range) const override { return objects.hasAny(range); }
    std::optional<double> advanceAt(TextOffset offset, char32_t codepoint) const override;
    double scale(TextRange range) const override { return syntax.scaleAt(range.start); }
    std::vector<TextRange> codeRanges(TextRange range) const override;
    bool insertsCode(TextOffset offset) const override { return syntax.insertsCode(offset); }

    InlineObjects objects;
};

} // namespace igusado::igusa
