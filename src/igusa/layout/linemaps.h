// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
// Internal header: not part of the public API. It may change without notice.
#pragma once

#include <igusado/igusa/layout/ilinemap.h>
#include <igusado/igusa/layout/textmeasure.h>

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace igusado::igusa {

// 改行文字だけで改行する (折り返さない)
class UnwrappedLineMap final : public ILineMap
{
public:
    explicit UnwrappedLineMap(const ITextReader &reader) : m_reader(reader) {}

    void rebuild() override {}
    void textChanged(const TextChange &) override {}
    std::int64_t rowCount() const override { return m_reader.lineCount(); }
    DisplayRow rowAt(std::int64_t row) const override;
    std::int64_t rowOf(TextOffset offset) const override { return m_reader.lineAt(offset); }
    std::vector<std::int64_t> wrapText(std::string_view, TextOffset,
                                       const IInlineMetrics *) const override
    {
        return {};
    }

private:
    const ITextReader &m_reader;
};

// 折り返しのある実装の共通部分。
// 行ごとの表示行の数と折り返し位置を、数百行ずつのかたまりに分けて保持する。
// 編集のときは、変わった行だけを計算し直す
class WrappedLineMap : public ILineMap
{
public:
    void rebuild() override;
    void textChanged(const TextChange &change) override;
    std::int64_t rowCount() const override { return m_rowCount; }
    DisplayRow rowAt(std::int64_t row) const override;
    std::int64_t rowOf(TextOffset offset) const override;
    std::vector<std::int64_t> wrapText(std::string_view text, TextOffset start,
                                       const IInlineMetrics *inlineMetrics) const override;

protected:
    // wordWrap が false なら、単語の途中や禁則を考えずに折り返す
    // inlineMetrics は、位置によって文字の幅が変わるときに使う (nullptr でもよい)
    WrappedLineMap(const ITextReader &reader, bool wordWrap,
                   const IInlineMetrics *inlineMetrics = nullptr);

    virtual const ITextMeasurer &measurer() const = 0;
    virtual double limit() const = 0;

private:
    struct Chunk
    {
        std::vector<std::int32_t> rows;   // 行ごとの表示行の数
        std::vector<std::int64_t> breaks; // 全行の折り返し位置 (それぞれの行頭から) をつなげたもの
        std::int64_t rowCount = 0;
        std::int64_t firstLine = 0; // 最初の行と表示行の番号
        std::int64_t firstRow = 0;

        void append(const Chunk &from, std::size_t line, std::size_t &breakIndex);
    };

    void wrapLine(std::string_view text, const RowMeasurer &measure, Chunk &out) const;
    Chunk wrapLines(std::int64_t first, std::int64_t last) const;
    void replaceLines(std::int64_t first, std::int64_t last, const Chunk &lines);
    // key (firstLine か firstRow) が value 以下の、最後のかたまり
    const Chunk &chunkAt(std::int64_t Chunk::*key, std::int64_t value) const;
    DisplayRow makeRow(const Chunk &chunk, std::int64_t line, std::size_t breakIndex,
                       std::int32_t rows, std::int64_t rowInLine) const;

    const ITextReader &m_reader;
    bool m_wordWrap;
    const IInlineMetrics *m_inline;
    std::vector<Chunk> m_chunks;
    std::int64_t m_lineCount = 0;
    std::int64_t m_rowCount = 0;
};

// 文字数で折り返す。全角・半角とも1文字と数え、タブは次のタブ位置まで進める
class CharacterLineMap final : public WrappedLineMap
{
public:
    CharacterLineMap(const ITextReader &reader, int characters, int tabCharacters, bool wordWrap);

private:
    class Measurer final : public ITextMeasurer
    {
    public:
        explicit Measurer(int tab) : m_tab(tab) {}
        double advance(std::string_view, char32_t) const override { return 1; }
        double tabWidth() const override { return m_tab; }

    private:
        double m_tab;
    };

    const ITextMeasurer &measurer() const override { return m_measurer; }
    double limit() const override { return m_characters; }

    Measurer m_measurer;
    double m_characters;
};

// ピクセル幅で折り返す。measurer は描画クラスのものを使う
class PixelLineMap final : public WrappedLineMap
{
public:
    PixelLineMap(const ITextReader &reader, const ITextMeasurer &measurer, double width,
                 bool wordWrap, const IInlineMetrics *inlineMetrics = nullptr);

private:
    const ITextMeasurer &measurer() const override { return m_measurer; }
    double limit() const override { return m_width; }

    const ITextMeasurer &m_measurer;
    double m_width;
};

} // namespace igusado::igusa
