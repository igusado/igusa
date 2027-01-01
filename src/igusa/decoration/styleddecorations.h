// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
// Internal header: not part of the public API. It may change without notice.
#pragma once

#include "decoration/rangedecorations.h"
#include "decoration/syntaxdecorations.h"

#include <QTimer>

#include <memory>

namespace igusado::igusa {

// シンタックスハイライトに、範囲を指定した装飾を重ねる (StyledTextEditor 用)
class StyledDecorations : public ITextDecorations
{
public:
    explicit StyledDecorations(const ITextReader &reader);

    void textChanged(const TextChange &change) override;
    StyleSpans styles(TextRange range) const override;
    TextAttributes attributes(TextRange range) const override;
    void setAttributes(TextRange range, const TextAttributes &attributes) override;

    // シンタックスハイライトの規則を変える。残りの行は、入力や描画の合間に少しずつ調べる
    void setHighlighter(std::shared_ptr<const ISyntaxHighlighter> highlighter);
    // 最大で約 milliseconds の間、続きの行を調べる
    void advanceHighlight(double milliseconds);

    // 範囲を指定した装飾を変えて、知らせる
    void setStyle(TextRange range, const TextStyle &style);
    void addStyle(TextRange range, const TextStyle &style);
    void clearStyles();

    SyntaxDecorations syntax;
    RangeDecorations ranges;

private:
    const ITextReader &m_reader;
    QTimer m_highlightTimer;
};

} // namespace igusado::igusa
