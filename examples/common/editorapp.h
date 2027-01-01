// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <functional>
#include <memory>

class EditorWindow;

// エディタの動作確認用アプリの main()。引数は --help で表示される
int runEditorApp(int argc, char *argv[],
                 const std::function<std::unique_ptr<EditorWindow>()> &createWindow);
