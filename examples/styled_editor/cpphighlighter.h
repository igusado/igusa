// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/decoration/isyntaxhighlighter.h>

// 動作確認用の、C++ の簡単なシンタックスハイライト。
// 複数行にわたる生文字列リテラルには対応しない
class CppHighlighter final : public igusado::igusa::ISyntaxHighlighter
{
public:
    explicit CppHighlighter(bool dark = false);

    int highlight(std::string_view line, int state, std::vector<Token> &tokens) const override;

private:
    igusado::igusa::TextStyle m_keyword;
    igusado::igusa::TextStyle m_comment;
    igusado::igusa::TextStyle m_string;
    igusado::igusa::TextStyle m_number;
    igusado::igusa::TextStyle m_preprocessor;
};
