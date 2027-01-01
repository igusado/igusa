// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
// Internal header: not part of the public API. It may change without notice.
#pragma once

#include <igusado/igusa/decoration/itextdecorations.h>

namespace igusado::igusa {

// 範囲を指定して付けた装飾を保持する。
// 編集すると範囲も動く。範囲の中に挿入したテキストには同じ装飾が付き、端に挿入したものには付かない
class RangeDecorations final : public ITextDecorations
{
public:
    void textChanged(const TextChange &change) override;
    StyleSpans styles(TextRange range) const override;

    // 範囲の装飾を style に置き換える。何もない装飾なら、範囲の装飾を消す
    void setStyle(TextRange range, const TextStyle &style);
    // 範囲の今の装飾に style を重ねる
    void addStyle(TextRange range, const TextStyle &style);
    void clear() { m_spans.clear(); }
    // 範囲の中に、コード用のフォントの装飾があるかどうか
    bool hasCodeFont(TextRange range) const;

private:
    void replaceRange(TextRange range, const StyleSpans &spans);

    StyleSpans m_spans;
};

} // namespace igusado::igusa
