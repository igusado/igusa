// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "decoration/styleddecorations.h"

#include <algorithm>
#include <utility>

namespace igusado::igusa {

StyledDecorations::StyledDecorations(const ITextReader &reader)
    : syntax(reader)
    , m_reader(reader)
{
    m_highlightTimer.setInterval(0);
    QObject::connect(&m_highlightTimer, &QTimer::timeout, &m_highlightTimer,
                     [this] { advanceHighlight(8); });
}

void StyledDecorations::setHighlighter(std::shared_ptr<const ISyntaxHighlighter> highlighter)
{
    syntax.setHighlighter(std::move(highlighter));
    advanceHighlight(8);
    changed({0, m_reader.size()}, DecorationChange::Appearance);
}

void StyledDecorations::advanceHighlight(double milliseconds)
{
    const TextRange lines = syntax.advance(milliseconds);
    if (syntax.isComplete())
        m_highlightTimer.stop();
    else if (!m_highlightTimer.isActive())
        m_highlightTimer.start();
    if (lines.start < lines.end) {
        changed({m_reader.lineStart(lines.start), m_reader.lineEnd(lines.end - 1)},
                DecorationChange::Appearance);
    }
}

void StyledDecorations::setStyle(TextRange range, const TextStyle &style)
{
    const bool code = style.codeFont || ranges.hasCodeFont(range);
    ranges.setStyle(range, style);
    changed(range, code ? DecorationChange::CodeFont : DecorationChange::Appearance);
}

void StyledDecorations::addStyle(TextRange range, const TextStyle &style)
{
    ranges.addStyle(range, style);
    changed(range, style.codeFont ? DecorationChange::CodeFont : DecorationChange::Appearance);
}

void StyledDecorations::clearStyles()
{
    const TextRange all{0, m_reader.size()};
    const bool code = ranges.hasCodeFont(all);
    ranges.clear();
    changed(all, code ? DecorationChange::CodeFont : DecorationChange::Appearance);
}

void StyledDecorations::textChanged(const TextChange &change)
{
    syntax.textChanged(change);
    ranges.textChanged(change);
}

StyleSpans StyledDecorations::styles(TextRange range) const
{
    return mergeStyles(syntax.styles(range), ranges.styles(range));
}

TextAttributes StyledDecorations::attributes(TextRange range) const
{
    // シンタックスハイライトはテキストから求められるので、含めない
    TextAttributes result;
    for (const StyleSpan &span : ranges.styles(range)) {
        const TextOffset start = std::max(span.offset, range.start);
        const TextOffset end = std::min(span.end(), range.end);
        if (start < end)
            result.styles.push_back({start - range.start, end - start, span.style});
    }
    return result;
}

void StyledDecorations::setAttributes(TextRange range, const TextAttributes &attributes)
{
    ranges.setStyle(range, {});
    for (const StyleSpan &span : attributes.styles)
        ranges.setStyle({range.start + span.offset, range.start + span.end()}, span.style);
    changed(range);
}

} // namespace igusado::igusa
