// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <string>

struct SelfTestResult
{
    int checks = 0;
    int failures = 0;
    std::string log; // まだ表示していない分。UTF-8
};

// name は、次のどれか。空ならすべて実行する。
//   buffer・linebreaks・edits・thread・io・encoded・mapped・history・wrap・view・input・search・
//   style・objects・markdown・document・hex・apps・speed
//   directwrite・rendererspeed (Windows だけ)、gpu (IGUSA_RHI_RENDERER が ON のときだけ)
// 結果は標準出力に表示する。QApplication を作ってから呼ぶこと
SelfTestResult runSelfTest(const std::string &name = {});
