// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "common/editorapp.h"
#include "markdown_editor/markdownwindow.h"

// MarkdownEditor の動作確認用アプリ
int main(int argc, char *argv[])
{
    return runEditorApp(argc, argv, [] { return std::make_unique<MarkdownWindow>(); });
}
