// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/editor/styledtexteditor.h>

#include "decoration/styleddecorations.h"

#include <utility>

namespace igusado::igusa {

StyledTextEditor::StyledTextEditor(QWidget *parent)
    : TextEditorEngine(parent)
{
    initialize();
}

StyledTextEditor::StyledTextEditor(std::unique_ptr<ITextBuffer> buffer,
                                   std::unique_ptr<ITextRenderer> renderer, QWidget *parent)
    : TextEditorEngine(std::move(buffer), std::move(renderer), parent)
{
    initialize();
}

StyledTextEditor::StyledTextEditor(std::shared_ptr<TextDocument> document, QWidget *parent)
    : TextEditorEngine(std::move(document), parent)
{
    initialize();
}

StyledTextEditor::StyledTextEditor(std::shared_ptr<TextDocument> document,
                                   std::unique_ptr<ITextRenderer> renderer, QWidget *parent)
    : TextEditorEngine(std::move(document), std::move(renderer), parent)
{
    initialize();
}

void StyledTextEditor::initialize()
{
    if (!dynamic_cast<StyledDecorations *>(&document()->decorations()))
        setDecorations(std::make_unique<StyledDecorations>(buffer()));
    setDecorationUse(DecorationUse::Styles);
    // 編集した所の色は、すぐに反映する
    connect(this, &TextEditorEngine::textChanged, this,
            [this] { styledDecorations().advanceHighlight(4); });
}

// 文書の装飾は、このクラスのコンストラクタで StyledDecorations かその派生クラスにしている
StyledDecorations &StyledTextEditor::styledDecorations() const
{
    return static_cast<StyledDecorations &>(document()->decorations());
}

void StyledTextEditor::setHighlighter(std::shared_ptr<const ISyntaxHighlighter> highlighter)
{
    styledDecorations().setHighlighter(std::move(highlighter));
}

bool StyledTextEditor::isHighlightComplete() const
{
    return styledDecorations().syntax.isComplete();
}

void StyledTextEditor::setStyle(TextRange range, const TextStyle &style)
{
    styledDecorations().setStyle(
        {validPosition(buffer(), range.start), validPosition(buffer(), range.end)}, style);
}

void StyledTextEditor::addStyle(TextRange range, const TextStyle &style)
{
    styledDecorations().addStyle(
        {validPosition(buffer(), range.start), validPosition(buffer(), range.end)}, style);
}

void StyledTextEditor::clearStyles()
{
    styledDecorations().clearStyles();
}

} // namespace igusado::igusa
