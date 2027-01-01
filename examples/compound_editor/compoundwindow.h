// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include "styled_editor/styledwindow.h"

#include <igusado/igusa/editor/compoundtexteditor.h>

// CompoundTextEditor の動作確認用のウィンドウ
class CompoundWindow : public StyledWindow
{
    Q_OBJECT

public:
    using StyledWindow::StyledWindow;

protected:
    igusado::igusa::TextEditorEngine *createEditor(
        std::shared_ptr<igusado::igusa::TextDocument> document,
        std::unique_ptr<igusado::igusa::ITextRenderer> renderer) override;
    QString editorName() const override;
    void addEditorMenus() override;
    QString savedMessage() const override;

private:
    igusado::igusa::CompoundTextEditor &compoundEditor() const;
    void insertImage();
};
