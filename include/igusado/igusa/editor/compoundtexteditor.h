// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/decoration/inlineobjects.h>
#include <igusado/igusa/editor/styledtexteditor.h>

#include <cstdint>
#include <memory>

namespace igusado::igusa {

class CompoundDecorations;
class RowHeights;

/// An editor for text mixed with objects. Each row can have a different height.
///
/// Any object that implements IInlineObject can be placed in a line; an image (ImageObject) is
/// one of them. Formatting as in a word processor, such as changing fonts or aligning text, is
/// not supported.
///
/// Each object has an objectCharacter (U+FFFC) at its position, so moving, selecting, removing
/// and undo work as for characters. Saving as text leaves only this character.
class CompoundTextEditor : public StyledTextEditor
{
    Q_OBJECT

public:
    explicit CompoundTextEditor(QWidget *parent = nullptr);
    CompoundTextEditor(std::unique_ptr<ITextBuffer> buffer, std::unique_ptr<ITextRenderer> renderer,
                       QWidget *parent = nullptr);
    explicit CompoundTextEditor(std::shared_ptr<TextDocument> document, QWidget *parent = nullptr);
    CompoundTextEditor(std::shared_ptr<TextDocument> document,
                       std::unique_ptr<ITextRenderer> renderer, QWidget *parent = nullptr);
    ~CompoundTextEditor() override;

    /// Replaces the selection with an object, or inserts it if nothing is selected.
    void insertObject(InlineObjectPtr object);
    const PlacedObjects &objects() const;

protected:
    double rowTop(std::int64_t row) const override;
    double rowHeight(std::int64_t row) const override;
    std::int64_t rowAtY(double y) const override;
    double contentHeight() const override;
    RowExtent rowExtent(TextRange range) const override;
    void rowsChanged(TextRange range) override;
    /// Can paste images too.
    bool insertMimeData(const QMimeData &mime) override;

private:
    void initialize();
    CompoundDecorations &compoundDecorations() const;

    std::unique_ptr<RowHeights> m_heights;
    std::int64_t m_rowCount = 0; // The number of rows when m_heights was updated
};

} // namespace igusado::igusa
