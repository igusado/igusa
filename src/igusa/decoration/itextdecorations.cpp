// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/decoration/itextdecorations.h>

#include <algorithm>
#include <cstddef>

namespace igusado::igusa {

void TextAttributes::append(const TextAttributes &other, TextOffset offset)
{
    for (StyleSpan span : other.styles) {
        span.offset += offset;
        styles.push_back(span);
    }
    for (PlacedObject placed : other.objects) {
        placed.offset += offset;
        objects.push_back(std::move(placed));
    }
}

StyleSpans mergeStyles(const StyleSpans &base, const StyleSpans &overlay)
{
    if (overlay.empty())
        return base;
    if (base.empty())
        return overlay;
    StyleSpans result;
    std::size_t i = 0;
    std::size_t j = 0;
    TextOffset at = std::min(base.front().offset, overlay.front().offset);
    while (i < base.size() || j < overlay.size()) {
        const StyleSpan *a = i < base.size() ? &base[i] : nullptr;
        const StyleSpan *b = j < overlay.size() ? &overlay[j] : nullptr;
        const bool inA = a && a->offset <= at;
        const bool inB = b && b->offset <= at;
        // 次に装飾が変わる位置まで進む
        TextOffset next = -1;
        const auto consider = [&](TextOffset offset) {
            if (next < 0 || offset < next)
                next = offset;
        };
        if (a)
            consider(inA ? a->end() : a->offset);
        if (b)
            consider(inB ? b->end() : b->offset);
        if (next > at && (inA || inB)) {
            const TextStyle style = inA && inB ? a->style.mergedWith(b->style)
                : inA                          ? a->style
                                               : b->style;
            result.push_back({at, next - at, style});
        }
        at = next;
        if (a && a->end() <= at)
            ++i;
        if (b && b->end() <= at)
            ++j;
    }
    return result;
}

} // namespace igusado::igusa
