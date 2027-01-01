// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/buffer/itextbuffer.h>
#include <igusado/igusa/common/textnavigation.h>
#include <igusado/igusa/decoration/inlineobjects.h>
#include <igusado/igusa/decoration/textstyle.h>
#include <igusado/igusa/layout/textmeasure.h>

#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

namespace igusado::igusa {

/// A styled range. In a list, the ranges are in order of position and do not overlap.
struct StyleSpan
{
    TextOffset offset = 0;
    std::int64_t length = 0;
    TextStyle style;

    TextOffset end() const { return offset + length; }
};

using StyleSpans = std::vector<StyleSpan>;

/// @internal
/// Puts overlay on top of base.
StyleSpans mergeStyles(const StyleSpans &base, const StyleSpans &overlay);

/// What is attached to a part of the text. Used to restore removed text on undo, and to copy and
/// paste. Positions are from the start of the part.
struct TextAttributes
{
    StyleSpans styles;
    PlacedObjects objects;

    bool isEmpty() const { return styles.empty() && objects.empty(); }
    /// Appends other, moved by offset.
    void append(const TextAttributes &other, TextOffset offset);
};

/// How decorations changed.
enum class DecorationChange {
    Appearance, ///< Only the look
    CodeFont,   ///< TextStyle::codeFont. The same as Layout in an editor that uses a font for code
    Layout,     ///< The width of characters and the height of rows may have changed too
};

/// The interface for classes that hold decorations. Each kind of editor has its own.
class ITextDecorations
{
public:
    virtual ~ITextDecorations() = default;

    /// Must be called right after every edit of the buffer.
    virtual void textChanged(const TextChange &change) = 0;
    /// The styles that touch the range. They may extend beyond it.
    virtual StyleSpans styles(TextRange range) const = 0;

    /// What is attached to the text of a range. Styles that are derived from the text are not
    /// included.
    virtual TextAttributes attributes(TextRange) const { return {}; }
    /// Replaces what is attached to the text of a range.
    virtual void setAttributes(TextRange, const TextAttributes &) {}

    /// The objects in a range.
    virtual PlacedObjects objectsIn(TextRange) const { return {}; }
    /// Not nullptr if there are decorations that change the width of characters.
    virtual const IInlineMetrics *inlineMetrics() const { return nullptr; }

    /// Sets the function that is called when decorations change without an edit of the text.
    void setChangeCallback(std::function<void(TextRange, DecorationChange)> callback)
    {
        m_changed = std::move(callback);
    }

protected:
    void changed(TextRange range, DecorationChange kind = DecorationChange::Layout) const
    {
        if (m_changed)
            m_changed(range, kind);
    }

private:
    std::function<void(TextRange, DecorationChange)> m_changed;
};

/// No decorations, for the simplest editor.
class NoDecorations final : public ITextDecorations
{
public:
    void textChanged(const TextChange &) override {}
    StyleSpans styles(TextRange) const override { return {}; }
};

} // namespace igusado::igusa
