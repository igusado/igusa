// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include "common/editorwindow.h"

#include <igusado/igusa/editor/styledtexteditor.h>

// StyledTextEditor の動作確認用のウィンドウ
class StyledWindow : public EditorWindow
{
    Q_OBJECT

public:
    using EditorWindow::EditorWindow;

protected:
    igusado::igusa::TextEditorEngine *createEditor(
        std::shared_ptr<igusado::igusa::TextDocument> document,
        std::unique_ptr<igusado::igusa::ITextRenderer> renderer) override;
    QString editorName() const override;
    void addEditorMenus() override;
    void documentOpened(const QString &suffix) override;
    void backgroundChanged() override;

    // 「装飾」メニューに、選べる規則を加える
    virtual void addHighlights(QMenu &menu);
    // 規則を切り替える。nullptr で解除する
    virtual void applyHighlighter(
        std::shared_ptr<const igusado::igusa::ISyntaxHighlighter> highlighter);
    // 開いたファイルに合う規則
    virtual QAction *highlightFor(const QString &suffix) const;

    QAction *addHighlight(QMenu &menu, const QString &text, std::function<void()> apply);

private:
    igusado::igusa::StyledTextEditor &styledEditor()
    {
        return static_cast<igusado::igusa::StyledTextEditor &>(editor());
    }
    void addStyle(const igusado::igusa::TextStyle &style);

    QActionGroup *m_highlights = nullptr;
    QAction *m_noHighlight = nullptr;
    QAction *m_cppHighlight = nullptr;
};
