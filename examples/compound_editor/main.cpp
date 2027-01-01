// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "common/editorapp.h"
#include "compound_editor/compoundwindow.h"

// CompoundTextEditor の動作確認用アプリ
int main(int argc, char *argv[])
{
    return runEditorApp(argc, argv, [] { return std::make_unique<CompoundWindow>(); });
}
