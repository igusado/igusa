// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "decoration/compounddecorations.h"

#include <algorithm>
#include <utility>

namespace igusado::igusa {

CompoundDecorations::CompoundDecorations(const ITextReader &reader)
    : StyledDecorations(reader)
{
    // 行の文字の大きさが変わったら、折り返し直す
    syntax.setChangeCallback(
        [this](TextRange range, DecorationChange kind) { changed(range, kind); });
}

void CompoundDecorations::textChanged(const TextChange &change)
{
    StyledDecorations::textChanged(change);
    objects.textChanged(change);
}

TextAttributes CompoundDecorations::attributes(TextRange range) const
{
    TextAttributes result = StyledDecorations::attributes(range);
    result.objects = objects.inRange(range);
    for (PlacedObject &placed : result.objects)
        placed.offset -= range.start;
    return result;
}

void CompoundDecorations::setAttributes(TextRange range, const TextAttributes &attributes)
{
    PlacedObjects placed = attributes.objects;
    for (PlacedObject &object : placed)
        object.offset += range.start;
    objects.replace(range, placed);
    StyledDecorations::setAttributes(range, attributes); // 変更の通知もここで行う
}

void CompoundDecorations::place(TextOffset offset, InlineObjectPtr object)
{
    const TextRange range{offset, offset + static_cast<TextOffset>(objectCharacter.size())};
    objects.replace(range, {{offset, std::move(object)}});
    changed(range);
}

std::optional<double> CompoundDecorations::advanceAt(TextOffset offset, char32_t codepoint) const
{
    if (codepoint != objectCodepoint)
        return std::nullopt;
    const IInlineObject *object = objects.at(offset);
    return object ? std::optional<double>(object->size().width()) : std::nullopt;
}

std::vector<TextRange> CompoundDecorations::codeRanges(TextRange range) const
{
    std::vector<TextRange> result;
    if (!syntax.mayHaveCode(range) && !ranges.hasCodeFont(range))
        return result;
    for (const StyleSpan &span : styles(range)) {
        const TextOffset start = std::max(span.offset, range.start);
        const TextOffset end = std::min(span.end(), range.end);
        if (!span.style.codeFont || start >= end)
            continue;
        if (!result.empty() && result.back().end == start)
            result.back().end = end;
        else
            result.push_back({start, end});
    }
    return result;
}

} // namespace igusado::igusa
