// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/editor/compoundtexteditor.h>

#include "decoration/compounddecorations.h"
#include "layout/rowheights.h"

#include <QImage>
#include <QMimeData>

#include <algorithm>
#include <utility>

namespace igusado::igusa {

CompoundTextEditor::CompoundTextEditor(QWidget *parent)
    : StyledTextEditor(parent)
{
    initialize();
}

CompoundTextEditor::CompoundTextEditor(std::unique_ptr<ITextBuffer> buffer,
                                       std::unique_ptr<ITextRenderer> renderer, QWidget *parent)
    : StyledTextEditor(std::move(buffer), std::move(renderer), parent)
{
    initialize();
}

CompoundTextEditor::CompoundTextEditor(std::shared_ptr<TextDocument> document, QWidget *parent)
    : StyledTextEditor(std::move(document), parent)
{
    initialize();
}

CompoundTextEditor::CompoundTextEditor(std::shared_ptr<TextDocument> document,
                                       std::unique_ptr<ITextRenderer> renderer, QWidget *parent)
    : StyledTextEditor(std::move(document), std::move(renderer), parent)
{
    initialize();
}

CompoundTextEditor::~CompoundTextEditor()
    = default;

void CompoundTextEditor::initialize()
{
    m_heights = std::make_unique<RowHeights>();
    if (!dynamic_cast<CompoundDecorations *>(&document()->decorations())) {
        // StyledTextEditor の文書のときは、装飾を引き継ぐ
        auto decorations = std::make_unique<CompoundDecorations>(buffer());
        decorations->ranges = styledDecorations().ranges;
        decorations->setHighlighter(styledDecorations().syntax.highlighter());
        setDecorations(std::move(decorations));
    }
    setDecorationUse(DecorationUse::All);
}

// 文書の装飾は、このクラスのコンストラクタで CompoundDecorations にしている
CompoundDecorations &CompoundTextEditor::compoundDecorations() const
{
    return static_cast<CompoundDecorations &>(document()->decorations());
}

const PlacedObjects &CompoundTextEditor::objects() const
{
    return compoundDecorations().objects.all();
}

void CompoundTextEditor::insertObject(InlineObjectPtr object)
{
    if (isReadOnly() || !object)
        return;
    makeCurrent();
    const EditGroup group(history());
    insertText(objectCharacter);
    compoundDecorations().place(
        selection().caret - static_cast<TextOffset>(objectCharacter.size()), std::move(object));
    ensureCaretVisible();
}

bool CompoundTextEditor::insertMimeData(const QMimeData &mime)
{
    if (StyledTextEditor::insertMimeData(mime))
        return true;
    if (!mime.hasImage())
        return false;
    const QImage image = qvariant_cast<QImage>(mime.imageData());
    if (image.isNull())
        return false;
    insertObject(std::make_shared<ImageObject>(image));
    return true;
}

RowExtent CompoundTextEditor::rowExtent(TextRange range) const
{
    RowExtent extent = StyledTextEditor::rowExtent(range);
    for (const PlacedObject &placed : compoundDecorations().objects.inRange(range)) {
        const double ascent = placed.object->ascent();
        extent.ascent = std::max(extent.ascent, ascent);
        extent.descent = std::max(extent.descent, placed.object->size().height() - ascent);
    }
    return extent;
}

void CompoundTextEditor::rowsChanged(TextRange range)
{
    const ITextReader &text = buffer();
    const ILineMap &map = lineMap();
    const std::int64_t rowCount = map.rowCount();
    // 折り返し直した行の範囲。ILineMap::textChanged() と同じ
    std::int64_t firstLine = text.lineAt(range.start - 1);
    std::int64_t lastLine = text.lineAt(range.end) + 1;
    if (m_heights->standardHeight() != renderer().rowHeight()) {
        firstLine = 0;
        lastLine = text.lineCount();
    }
    const bool toEnd = lastLine >= text.lineCount();
    if (firstLine == 0 && toEnd) {
        m_heights->reset(renderer().rowHeight());
        m_rowCount = rowCount;
    }
    const TextOffset start = text.lineStart(firstLine);
    const TextOffset end = toEnd ? text.size() : text.lineStart(lastLine);

    std::vector<std::int64_t> special; // 高さが標準と違うかもしれない表示行
    for (const std::int64_t line : compoundDecorations().syntax.scaledLines(firstLine, lastLine)) {
        const std::int64_t last = map.rowOf(text.lineEnd(line));
        for (std::int64_t row = map.rowOf(text.lineStart(line)); row <= last; ++row)
            special.push_back(row);
    }
    if (isCodeTaller()) {
        const auto add = [&](TextOffset from, TextOffset to) {
            const std::int64_t last = map.rowOf(to);
            for (std::int64_t row = map.rowOf(from); row <= last; ++row)
                special.push_back(row);
        };
        for (const std::int64_t line : compoundDecorations().syntax.codeLines(firstLine, lastLine))
            add(text.lineStart(line), text.lineEnd(line));
        for (const StyleSpan &span : compoundDecorations().ranges.styles({start, end})) {
            if (span.style.codeFont)
                add(std::max(span.offset, start), std::min(span.end(), end));
        }
    }
    for (const PlacedObject &placed : compoundDecorations().objects.inRange({start, end}))
        special.push_back(map.rowOf(placed.offset));
    std::sort(special.begin(), special.end());
    special.erase(std::unique(special.begin(), special.end()), special.end());

    std::vector<RowHeights::Row> rows;
    rows.reserve(special.size());
    for (const std::int64_t row : special) {
        const DisplayRow display = map.rowAt(row);
        const RowExtent extent = rowExtent({display.start, display.end});
        rows.emplace_back(row, extent.ascent + extent.descent);
    }
    const std::int64_t newEnd = toEnd ? rowCount : map.rowOf(end);
    m_heights->replaceRows(map.rowOf(start), newEnd - (rowCount - m_rowCount), newEnd, rows);
    m_rowCount = rowCount;
}

double CompoundTextEditor::rowTop(std::int64_t row) const
{
    return m_heights->top(row);
}

double CompoundTextEditor::rowHeight(std::int64_t row) const
{
    return m_heights->height(row);
}

std::int64_t CompoundTextEditor::rowAtY(double y) const
{
    return std::clamp<std::int64_t>(m_heights->rowAt(y), 0, lineMap().rowCount() - 1);
}

double CompoundTextEditor::contentHeight() const
{
    return m_heights->top(lineMap().rowCount());
}

} // namespace igusado::igusa
