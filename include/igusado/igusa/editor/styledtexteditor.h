// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/decoration/isyntaxhighlighter.h>
#include <igusado/igusa/editor/texteditorengine.h>

#include <memory>

namespace igusado::igusa {

class StyledDecorations;

/// An editor that can style characters. The font size and the line spacing are the same in the
/// whole text, while colors, backgrounds, bold and so on can vary. The styles and the syntax
/// highlighting belong to the document, so the editors that show it share them.
class StyledTextEditor : public TextEditorEngine
{
    Q_OBJECT

public:
    explicit StyledTextEditor(QWidget *parent = nullptr);
    StyledTextEditor(std::unique_ptr<ITextBuffer> buffer, std::unique_ptr<ITextRenderer> renderer,
                     QWidget *parent = nullptr);
    explicit StyledTextEditor(std::shared_ptr<TextDocument> document, QWidget *parent = nullptr);
    StyledTextEditor(std::shared_ptr<TextDocument> document,
                     std::unique_ptr<ITextRenderer> renderer, QWidget *parent = nullptr);

    /// Sets the rules of syntax highlighting. nullptr removes them.
    void setHighlighter(std::shared_ptr<const ISyntaxHighlighter> highlighter);
    /// Whether every line has been examined.
    bool isHighlightComplete() const;

    /// Sets the style of a range, on top of the syntax highlighting. The range moves with edits.
    /// The styles of removed text come back on undo, but changing a style cannot be undone.
    void setStyle(TextRange range, const TextStyle &style);
    /// Puts style on top of the current style of a range.
    void addStyle(TextRange range, const TextStyle &style);
    void clearStyles();

protected:
    /// @internal
    StyledDecorations &styledDecorations() const;

private:
    void initialize();
};

} // namespace igusado::igusa
