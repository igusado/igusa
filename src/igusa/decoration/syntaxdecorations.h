// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
// Internal header: not part of the public API. It may change without notice.
#pragma once

#include <igusado/igusa/decoration/isyntaxhighlighter.h>
#include <igusado/igusa/decoration/itextdecorations.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace igusado::igusa {

// シンタックスハイライトによる装飾。
//
// 保持するのは行ごとの状態だけで、装飾は必要なときに求める。
// 編集したときは、状態が変わらなくなる行までを調べ直す。
// 大きなテキストで待たせないように、advance() を繰り返し呼んで少しずつ進める
class SyntaxDecorations final : public ITextDecorations
{
public:
    // これより長い行は装飾しない
    static constexpr std::size_t maxLineLength = 20000;

    explicit SyntaxDecorations(const ITextReader &reader) : m_reader(reader) {}

    void setHighlighter(std::shared_ptr<const ISyntaxHighlighter> highlighter);
    const std::shared_ptr<const ISyntaxHighlighter> &highlighter() const { return m_highlighter; }

    void textChanged(const TextChange &change) override;
    // まだ調べていない行の装飾は含まない
    StyleSpans styles(TextRange range) const override;

    bool isComplete() const;
    // 最大で約 milliseconds の間、行を調べる。戻り値は調べた行の範囲 [start, end)
    TextRange advance(double milliseconds);

    // offset のある行の、文字の大きさの倍率。調べた結果が変わると changed() で知らせる
    double scaleAt(TextOffset offset) const;
    // 範囲のある行に、コード用のフォントの文字を含むことがあるかどうか。
    // false なら styles() にも含まれない。調べた結果が変わると changed() で知らせる
    bool mayHaveCode(TextRange range) const;
    std::vector<std::int64_t> codeLines(std::int64_t first, std::int64_t last) const;
    // offset に入力する文字が、コード用のフォントになるかどうか
    bool insertsCode(TextOffset offset) const;
    // [first, last) の行のうち、倍率が 1 でないもの
    std::vector<std::int64_t> scaledLines(std::int64_t first, std::int64_t last) const;

private:
    struct Line
    {
        std::int32_t state = 0; // 行末の状態
        float scale = 1;
        bool code = false; // LineInfo::code。編集した行は、調べ直すまで true にする
        // 前の行の状態が変わったので、コード用のフォントの範囲も変わったかもしれない
        bool isStale = false;
    };

    const ITextReader &m_reader;
    std::shared_ptr<const ISyntaxHighlighter> m_highlighter;

    // 行ごとの情報。m_known より前の行だけが有効。
    // そのうち [m_next, m_dirtyEnd) は、編集のため調べ直す必要がある
    std::vector<Line> m_lines;
    std::int64_t m_next = 0;
    std::int64_t m_dirtyEnd = 0;
    std::int64_t m_known = 0;
    std::int64_t m_scaledCount = 0; // 倍率が 1 でない行の数
};

} // namespace igusado::igusa
