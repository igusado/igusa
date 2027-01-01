// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/buffer/itextbuffer.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace igusado::igusa {
class ICharacterCodec;
}

// 16進エディタで編集するバイト列。
//
// テキストバッファは文字として不正な内容を受け付けないので、バイト列の写しを編集し、
// 終わったら textEdits() でテキストの編集に直して書き戻す。
// 文字コードは、UTF-8 か characterCodec() が対応するもの
class HexDocument
{
public:
    // 先頭のバイトから始まる1文字
    struct Character
    {
        std::size_t length = 1; // バイト数。不正なら読み飛ばす長さ
        std::string text;       // UTF-8。不正なら空
        bool escape = false;    // 文字集合を切り替えるエスケープシーケンス。text は空
    };
    // 取り込んだテキストの offset から length バイトを text に置き換える (UTF-8)
    struct TextEdit
    {
        igusado::igusa::TextOffset offset = 0;
        std::int64_t length = 0;
        std::string text;
        igusado::igusa::EncodedPart bytes; // text の、encoding() のバイト列
    };
    // バイト列の [begin, end) を bytes に置き換える
    struct Replacement
    {
        std::size_t begin = 0;
        std::size_t end = 0;
        std::string bytes;
    };
    // 元のバイト列の [oldBegin, oldEnd) が [newBegin, newEnd) に変わった
    struct Change
    {
        std::size_t oldBegin = 0;
        std::size_t oldEnd = 0;
        std::size_t newBegin = 0;
        std::size_t newEnd = 0;
    };

    // reader の全体を encoding のバイト列にする。表せない文字があれば nullopt
    static std::optional<HexDocument> fromText(const igusado::igusa::ITextReader &reader,
                                               const std::string &encoding)
    {
        return fromText(reader, encoding, 0, reader.size());
    }
    // offset から length バイトのテキストだけを取り込む。両端は文字の境界にすること
    static std::optional<HexDocument> fromText(const igusado::igusa::ITextReader &reader,
                                               const std::string &encoding,
                                               igusado::igusa::TextOffset offset,
                                               std::int64_t length);

    const std::string &bytes() const { return m_bytes; }
    std::size_t size() const { return m_bytes.size(); }
    const std::string &encoding() const { return m_encoding; }
    // 先頭のバイトの、reader 全体の中での位置
    std::uint64_t address() const { return m_address; }

    // merge が true なら、直前の編集と合わせて1回の Undo にする
    void replace(std::size_t offset, std::size_t length, std::string_view bytes,
                 bool merge = false);
    bool canUndo() const { return m_position > 0; }
    bool canRedo() const { return m_position < m_steps.size(); }
    // 戻り値は、変わった部分の先頭
    std::size_t undo();
    std::size_t redo();
    bool isModified() const { return m_position > 0; }
    // 元のバイト列から変わった部分。位置の順
    const std::vector<Change> &changes() const { return m_changes; }

    // position を含む文字の先頭 (position 以前)
    std::size_t characterStart(std::size_t position) const;
    Character characterAt(std::size_t position) const;
    // [begin, end) を text に置き換える方法。前後の文字の意味が変わらないように、必要なら
    // エスケープシーケンスも補う。表せない文字があれば nullopt
    std::optional<Replacement> replacement(std::size_t begin, std::size_t end,
                                           std::string_view text) const;
    // 前の文字によって意味の変わる文字コードかどうか
    bool isStateful() const;

    // 編集した部分を、元のテキストの編集に直す。位置の順。変わっていない文字は含まない。
    // 文字として不正なバイトがあれば nullopt を返し、invalidAt にその位置を入れる
    std::optional<std::vector<TextEdit>> textEdits(std::size_t &invalidAt) const;

    // バイト位置とテキスト (UTF-8) の位置の対応。不正なバイトがあれば、その手前まで
    igusado::igusa::TextOffset textOffset(std::size_t position) const;
    std::size_t byteOffset(igusado::igusa::TextOffset offset) const;
    // 選択範囲の端に使う位置。文字の途中なら、その文字の先頭か、roundUp なら末尾にする
    igusado::igusa::TextOffset boundaryOffset(std::size_t position, bool roundUp) const;

private:
    struct Edit
    {
        std::size_t offset = 0;
        std::string removed;
        std::string inserted;
    };
    using Step = std::vector<Edit>;

    // 文字の先頭の位置と、そこでの文字コードの状態 (ICharacterCodec を参照)
    struct Place
    {
        std::size_t position = 0;
        int state = 0;
    };

    HexDocument(std::string bytes, const std::string &encoding, int startState);

    // state は position での状態で、その文字の直後の状態になる
    Character characterIn(std::string_view bytes, std::size_t position, int &state) const;
    // 先頭から、UTF-8 で maxSize バイトを超えない所まで変換する。戻り値は変換したバイト数
    std::size_t decode(std::string_view bytes, std::size_t maxSize, std::string &text,
                       int &state) const;
    // position を含む文字を探す。状態を持つ文字コードのときだけ使う
    Place locate(std::size_t position) const;
    void updateChanges();

    std::uint64_t m_address = 0;
    std::string m_original;
    std::string m_bytes;
    std::string m_encoding;
    const igusado::igusa::ICharacterCodec *m_codec = nullptr; // UTF-8 なら nullptr
    int m_startState = 0;                          // 先頭のバイトでの状態
    // 状態を持つ文字コードで、位置を探し始める所。一定の間隔で、必要になった所まで調べる
    mutable std::vector<Place> m_places;
    std::size_t m_unit = 1;                        // UTF-16 は 2、UTF-32 は 4
    std::vector<Step> m_steps;
    std::size_t m_position = 0;
    std::vector<Change> m_changes;
};
