// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
// Internal header: not part of the public API. It may change without notice.
#pragma once

#include "io/charactercodec.h"
#include "io/charsetconverter.h"

#include <igusado/igusa/buffer/itextbuffer.h>
#include <igusado/igusa/io/itextio.h>

#include <QByteArray>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace igusado::igusa {

struct EncodingChoice
{
    std::string name;
    std::int64_t bomSize = 0; // 先頭の BOM の長さ。なければ 0
};
// options と BOM から文字コードを決める。BOM も指定もないときだけ isValidUtf8 を呼ぶ
EncodingChoice chooseEncoding(std::string_view bytes, const TextLoadOptions &options,
                              const std::function<bool()> &isValidUtf8);

// 改行の種類ごとの数から、新しく入力する改行の種類を決めて result に入れる
void setLineEnding(std::int64_t lf, std::int64_t crLf, std::int64_t cr, TextIoResult &result);

// バイト列を buffer に読み込む。文字コードと改行の種類も判定して result に入れる。
// 失敗したとき buffer は変わらない
TextIoResult decodeText(std::string bytes, const TextLoadOptions &options, ITextBuffer &buffer);

// UTF-8 かどうか (変換なしで書き出せるか)
bool isUtf8Encoding(const std::string &encoding);

// テキスト全体を UTF-8 以外の形式に変換する。同じ文字コードのまま保持されている部分は変換しない。
// 表せない文字があれば失敗する
TextIoResult encodeText(const ITextReader &reader, const TextFormat &format, QByteArray &bytes);

// 1つのテキストを何回かに分けて変換する。
// 分けて変換してもつなげられるように、characterCodec() が対応する文字コードか UTF-8 で使う
class TextEncoder
{
public:
    explicit TextEncoder(const std::string &encoding);

    QByteArray bom();
    // 表せない文字があるときの結果は決まっていない (CharsetEncoder::encode() を参照)
    QByteArray convert(std::string_view text);
    // 表せない文字があれば false
    bool encode(std::string_view text, QByteArray &bytes);
    // 状態を持つ文字コードでは、両端のエスケープシーケンスを除き、そこでの状態を合わせて返す。
    // 変換の結果は、テキストをどこで分けても変わらない。
    // verifies が false なら、表せない文字があっても true を返すことがある
    bool encode(std::string_view text, EncodedPart &part, bool verifies = true);

private:
    CharsetEncoder m_encoder;
    CharsetDecoder m_decoder; // 変換した結果を確かめるため
    bool m_unicode;
    const ICharacterCodec *m_codec;
};

// ITextReader::visitEncoded() で得た断片を、1つのバイト列につなげる。
//
// 元の文字コードのままの断片は、そのまま書き出す。UTF-8 の断片は、続く分をまとめて変換する。
// 状態を持つ文字コードでは、編集で離れたり並んだりした断片の継ぎ目で状態が合わないときに、
// エスケープシーケンスを補う (要らなくなったものは省く)。
// 元のファイルで続いていた断片の間では、何も変えない
class EncodedWriter
{
public:
    using Sink = std::function<void(std::string_view)>;
    // 渡した断片を、どこにどう書いたか
    struct Placement
    {
        std::int64_t offset = -1; // 元の文字コードのままの断片の位置
        std::size_t skipped = 0;  // 断片の先頭の、省いたエスケープシーケンスの長さ
        int startState = 0;       // その後ろの状態
        // それより前に渡した、元の文字コードのままの最後の断片の末尾の、省いたエスケープシーケンスの
        // 長さと、その手前の状態
        std::size_t trimmed = 0;
        int trimmedState = 0;
    };

    // UTF-8 の断片は、limit バイトを超えるまでまとめてから変換する。
    // verifies なら、変換した結果を確かめる (そうでなければ、呼び出し側で全体を確かめる)
    EncodedWriter(const std::string &encoding, Sink sink, bool verifies = true,
                  std::size_t limit = 64 * 1024);

    Placement add(const EncodedChunk &chunk);
    // ためている UTF-8 の断片を変換する
    void convertPending();
    // 途中で区切る。末尾のエスケープシーケンスも書き出す
    bool flush();
    // テキストの終わりまで渡した後に呼ぶ。必要なら 0 の状態に戻す
    Placement finish();
    // 変換できない文字がなかったか
    bool ok() const { return m_ok; }

    // ここまでに書き出した部分の直後の状態。末尾のエスケープシーケンスは、まだ書き出していないとみなす
    int state() const { return m_tail.empty() ? m_state : m_stateBeforeTail; }

private:
    void put(EncodedChunk chunk, Placement &placement);
    void write(std::string_view bytes);
    void writeTail();
    void switchTo(int state);

    const ICharacterCodec *m_codec;
    std::string m_encoding;
    std::unique_ptr<TextEncoder> m_encoder;
    Sink m_sink;
    bool m_verifies;
    std::size_t m_limit;
    std::string m_pending; // 変換を待っている UTF-8 のテキスト
    std::int64_t m_written = 0;
    // 状態を持つ文字コードで使う
    int m_state = 0;
    std::string m_tail; // 書き出しを待っている、断片の末尾のエスケープシーケンス
    int m_stateBeforeTail = 0;
    int m_finalState = 0;
    std::size_t m_trimmed = 0;
    int m_trimmedState = 0;
    bool m_ok = true;
};

} // namespace igusado::igusa
