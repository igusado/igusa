// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
// Internal header: not part of the public API. It may change without notice.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace igusado::igusa {

// 文字コードから UTF-8 への変換。どの文字の境目からでも、そこでの「状態」が分かれば変換を始められる。
//
// 状態は、エスケープシーケンスで文字集合を切り替える文字コード (ISO-2022-JP) で、
// 今どの文字集合かを表す番号。0 はテキストの最初の状態 (ASCII)。ほかの文字コードでは常に 0。
// 作った後は変わらないので、どのスレッドからでも使える
class ICharacterCodec
{
public:
    virtual ~ICharacterCodec() = default;

    // bytes の先頭から、UTF-8 で maxSize バイトを超えない所まで変換して text に入れる
    // (元の内容は消える)。不正なバイトがあれば、その手前で終える。
    // 戻り値は変換した分の bytes の長さ。
    // state には先頭の状態を渡し、変換した分の直後の状態が返る。エスケープシーケンスは
    // 次の文字と一緒に変換したものとし、次の文字がなければ (bytes の終わりなら) そこまで含める
    virtual std::size_t decode(std::string_view bytes, std::size_t maxSize, std::string &text,
                               int &state) const = 0;
    std::size_t decode(std::string_view bytes, std::size_t maxSize, std::string &text) const
    {
        int state = 0;
        return decode(bytes, maxSize, text, state);
    }

    // 状態を持つ文字コードかどうか。以下はそのときだけ意味を持つ
    virtual bool isStateful() const { return false; }
    // bytes の先頭のエスケープシーケンス1つの長さ (なければ 0)。state は切り替えた後の状態になる
    virtual std::size_t escapeAt(std::string_view, int &) const { return 0; }
    // state に切り替えるエスケープシーケンス
    virtual std::string_view escape(int) const { return {}; }
    // 1文字が2バイトの状態かどうか
    virtual bool isWide(int) const { return false; }
    // 改行で 0 に戻る状態かどうか
    virtual bool resetsAtLineBreak(int) const { return false; }

    // UTF-8 のテキストをこの文字コードに変換できるか。変換表を OS の変換器から作ったときだけできる。
    // Qt の変換器を使えるときは、そちらで変換する
    virtual bool canEncode() const { return false; }
    // 全体を変換して bytes に入れる (元の内容は消える)。最後は 0 の状態に戻す。
    // 表せない文字があれば、その手前までを変換して false を返す
    virtual bool encode(std::string_view, std::string &) const { return false; }

    // characterCodec() に渡した名前
    virtual const std::string &name() const = 0;
};

// 対応するのは UTF-16LE/BE・UTF-32LE/BE と、1〜3バイトで1文字を表すもの
// (Shift_JIS・EUC-JP・GBK・Big5・EUC-KR・Windows-1252 など)。
// 状態を持つものでは ISO-2022-JP と ISO-2022-JP-1 だけに対応する。
// 対応しないもの (ISO-2022-JP-2・ISO-2022-KR・UTF-7 など) や、知らない名前では nullptr を返す。
// 戻り値は、プログラムの終了まで有効
const ICharacterCodec *characterCodec(const std::string &name);

} // namespace igusado::igusa
