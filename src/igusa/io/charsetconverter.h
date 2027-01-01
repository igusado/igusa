// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
// Internal header: not part of the public API. It may change without notice.
#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QString>
#include <QStringConverter>

#include <cstdint>
#include <optional>
#include <string>

namespace igusado::igusa {

class ICharacterCodec;

// 変換器の使い道
enum class CharsetUse {
    Text,  // テキストの変換
    Table, // 1文字ずつの変換。characterCodec() が変換表を作るときに使う
};

// 文字コードの変換器。どれも入力の終わりまで一度に変換し、BOM は通常の文字として扱う。
//
// Qt の変換器が対応していれば、それを使う。Unicode と Latin-1 以外は Qt の ICU 対応に依存し、
// macOS 用の公式の Qt には ICU がない。そのときは、OS の変換 (CoreFoundation) を使う。
// OS の変換は、エスケープシーケンスや、両方向の変換の対応に癖があるので、1文字ずつの変換表を作る
// のにだけ使い、テキストは characterCodec() で変換する (対応しない文字コードだけは OS に任せる)。
// どちらも使えなければ isValid() が false になる

class CharsetDecoder
{
public:
    explicit CharsetDecoder(const std::string &encoding, CharsetUse use = CharsetUse::Text);

    bool isValid() const { return m_native || m_decoder.isValid(); }
    bool usesSystem() const { return m_native.has_value(); }
    void resetState() { m_decoder.resetState(); }
    // 不正なバイトがあると、結果には U+FFFD が入る。replaceInvalid を指定したときだけ、
    // 残りの部分も変換されていることを保証する
    QString decode(QByteArrayView bytes, bool replaceInvalid = false);
    // 不正なバイトがあったか。Qt の変換器では、resetState() の後も true のまま残る
    bool hasError() const { return m_native ? m_failed : m_decoder.hasError(); }

private:
    QStringDecoder m_decoder;
    std::optional<std::uint32_t> m_native; // OS の変換を使うときの、文字コードの番号
    const ICharacterCodec *m_codec = nullptr; // OS の代わりに使うもの
    bool m_failed = false;
};

class CharsetEncoder
{
public:
    explicit CharsetEncoder(const std::string &encoding, CharsetUse use = CharsetUse::Text);

    bool isValid() const { return m_native || m_encoder.isValid(); }
    void resetState() { m_encoder.resetState(); }
    // 表せない文字があると、ほかの文字に置き換わるか、その手前で終わる。
    // どちらになるかは決まっていないので、元に戻して比べるか、hasError() で確かめる
    QByteArray encode(const QString &text);
    bool hasError() const { return m_native ? m_failed : m_encoder.hasError(); }

private:
    QStringEncoder m_encoder;
    std::optional<std::uint32_t> m_native;
    const ICharacterCodec *m_codec = nullptr;
    bool m_failed = false;
};

} // namespace igusado::igusa
