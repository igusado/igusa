// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include "compound_editor/compoundwindow.h"

#include <igusado/igusa/editor/markdowneditor.h>

// MarkdownEditor の動作確認用のウィンドウ
class MarkdownWindow : public CompoundWindow
{
    Q_OBJECT

public:
    using CompoundWindow::CompoundWindow;

protected:
    igusado::igusa::TextEditorEngine *createEditor(
        std::shared_ptr<igusado::igusa::TextDocument> document,
        std::unique_ptr<igusado::igusa::ITextRenderer> renderer) override;
    QString editorName() const override;
    void addHighlights(QMenu &menu) override;
    void applyHighlighter(
        std::shared_ptr<const igusado::igusa::ISyntaxHighlighter> highlighter) override;
    QAction *highlightFor(const QString &suffix) const override;

private:
    igusado::igusa::MarkdownEditor &markdownEditor()
    {
        return static_cast<igusado::igusa::MarkdownEditor &>(editor());
    }
    void setMarkdownEnabled(bool enabled);

    QAction *m_markdownHighlight = nullptr;
    QMenu *m_markupMenu = nullptr; // Markdown のときだけ使える
};
