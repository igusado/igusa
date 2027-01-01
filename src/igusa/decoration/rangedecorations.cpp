// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "decoration/rangedecorations.h"

#include <algorithm>

namespace igusado::igusa {

namespace {

// offset より後ろで終わる最初の装飾
template <typename Spans> auto firstEndingAfter(Spans &spans, TextOffset offset)
{
    return std::partition_point(spans.begin(), spans.end(),
                                [offset](const StyleSpan &s) { return s.end() <= offset; });
}

} // namespace

void RangeDecorations::textChanged(const TextChange &change)
{
    const TextOffset start = change.offset;
    const TextOffset end = start + change.removedLength;
    const std::int64_t delta = change.insertedLength - change.removedLength;
    auto out = firstEndingAfter(m_spans, start);
    for (auto it = out; it != m_spans.end(); ++it) {
        StyleSpan span = *it;
        TextOffset from = span.offset;
        TextOffset to = span.end();
        // 消した範囲を含む装飾は、挿入したテキストも含む。
        // 一部だけ重なる装飾は、残った部分だけにする
        if (from >= end) {
            from += delta;
            to += delta;
        } else if (from <= start && to >= end) {
            const bool whole = from == start && to == end && change.removedLength > 0;
            to = whole ? from : to + delta;
            if (from == start && !whole) // 先頭に挿入したテキストには付けない
                from += change.insertedLength;
        } else if (from < start) {
            to = start;
        } else {
            from = std::max(from, end) + delta;
            to = to > end ? to + delta : from;
        }
        if (to > from) {
            span.offset = from;
            span.length = to - from;
            *out++ = span;
        }
    }
    m_spans.erase(out, m_spans.end());
}

StyleSpans RangeDecorations::styles(TextRange range) const
{
    const auto first = firstEndingAfter(m_spans, range.start);
    auto last = first;
    while (last != m_spans.end() && last->offset < range.end)
        ++last;
    return StyleSpans(first, last);
}

bool RangeDecorations::hasCodeFont(TextRange range) const
{
    for (auto span = firstEndingAfter(m_spans, range.start);
         span != m_spans.end() && span->offset < range.end; ++span) {
        if (span->style.codeFont)
            return true;
    }
    return false;
}

void RangeDecorations::replaceRange(TextRange range, const StyleSpans &spans)
{
    const auto first = firstEndingAfter(m_spans, range.start);
    auto last = first;
    StyleSpans inserted;
    StyleSpans tail;
    for (; last != m_spans.end() && last->offset < range.end; ++last) {
        if (last->offset < range.start)
            inserted.push_back({last->offset, range.start - last->offset, last->style});
        if (last->end() > range.end)
            tail.push_back({range.end, last->end() - range.end, last->style});
    }
    inserted.insert(inserted.end(), spans.begin(), spans.end());
    inserted.insert(inserted.end(), tail.begin(), tail.end());
    const auto at = m_spans.erase(first, last);
    m_spans.insert(at, inserted.begin(), inserted.end());
}

void RangeDecorations::setStyle(TextRange range, const TextStyle &style)
{
    if (range.start >= range.end)
        return;
    StyleSpans spans;
    if (!style.isPlain())
        spans.push_back({range.start, range.end - range.start, style});
    replaceRange(range, spans);
}

void RangeDecorations::addStyle(TextRange range, const TextStyle &style)
{
    if (range.start >= range.end || style.isPlain())
        return;
    StyleSpans current;
    for (StyleSpan span : styles(range)) {
        const TextOffset end = std::min(span.end(), range.end);
        span.offset = std::max(span.offset, range.start);
        span.length = end - span.offset;
        current.push_back(span);
    }
    replaceRange(range, mergeStyles(current, {{range.start, range.end - range.start, style}}));
}

} // namespace igusado::igusa
