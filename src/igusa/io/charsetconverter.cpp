// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "io/charsetconverter.h"

#include "io/charactercodec.h"

#ifdef Q_OS_DARWIN
#include <CoreFoundation/CoreFoundation.h>
#endif

#include <algorithm>
#include <memory>
#include <string_view>
#include <type_traits>

namespace igusado::igusa {

namespace {

const QStringConverter::Flags converterFlags
    = QStringConverter::Flag::Stateless | QStringConverter::Flag::ConvertInitialBom;

#ifdef Q_OS_DARWIN

struct Releaser
{
    void operator()(CFStringRef string) const { CFRelease(string); }
};
using StringPointer = std::unique_ptr<std::remove_pointer_t<CFStringRef>, Releaser>;

std::optional<std::uint32_t> nativeEncoding(const std::string &name)
{
    const QString upper = QString::fromStdString(name).toUpper();
    CFStringEncoding encoding = kCFStringEncodingInvalidId;
    // CoreFoundation の Shift_JIS には機種依存文字がないので、Windows のものを使う
    for (const char *alias : {"SHIFT_JIS", "SHIFT-JIS", "SJIS", "CSSHIFTJIS", "MS_KANJI",
                              "WINDOWS-31J", "CSWINDOWS31J", "CP932", "MS932"}) {
        if (upper == QLatin1String(alias))
            encoding = kCFStringEncodingDOSJapanese;
    }
    if (upper == QLatin1String("CSISO2022JP"))
        encoding = kCFStringEncodingISO_2022_JP;
    if (encoding == kCFStringEncodingInvalidId) {
        const StringPointer string(QString::fromStdString(name).toCFString());
        encoding = CFStringConvertIANACharSetNameToEncoding(string.get());
    }
    if (encoding == kCFStringEncodingInvalidId || !CFStringIsEncodingAvailable(encoding))
        return std::nullopt;
    return encoding;
}

// 不正なバイトがあれば nullopt
std::optional<QString> decodeNative(QByteArrayView bytes, std::uint32_t encoding)
{
    if (bytes.isEmpty())
        return QString();
    const StringPointer string(CFStringCreateWithBytes(
        kCFAllocatorDefault, reinterpret_cast<const UInt8 *>(bytes.data()),
        static_cast<CFIndex>(bytes.size()), encoding, false));
    if (!string)
        return std::nullopt;
    const QString text = QString::fromCFString(string.get());
    // U+F850 から U+F8FF は、Unicode に対応する文字がないことを表すために Apple が使っている
    const bool vendor = std::any_of(text.begin(), text.end(), [](QChar c) {
        return c.unicode() >= 0xF850 && c.unicode() <= 0xF8FF;
    });
    return vendor ? std::nullopt : std::optional<QString>(text);
}

// 表せない文字があれば、その手前までを変換して false
bool encodeNative(const QString &text, std::uint32_t encoding, QByteArray &bytes)
{
    bytes.clear();
    if (text.isEmpty())
        return true;
    const StringPointer string(text.toCFString());
    const CFRange all = CFRangeMake(0, CFStringGetLength(string.get()));
    CFIndex size = 0;
    const CFIndex converted
        = CFStringGetBytes(string.get(), all, encoding, 0, false, nullptr, 0, &size);
    bytes.resize(static_cast<qsizetype>(size));
    CFStringGetBytes(string.get(), CFRangeMake(0, converted), encoding, 0, false,
                     reinterpret_cast<UInt8 *>(bytes.data()), size, &size);
    bytes.truncate(static_cast<qsizetype>(size));
    return converted == all.length;
}

#else

std::optional<std::uint32_t> nativeEncoding(const std::string &)
{
    return std::nullopt;
}

std::optional<QString> decodeNative(QByteArrayView, std::uint32_t)
{
    return std::nullopt;
}

bool encodeNative(const QString &, std::uint32_t, QByteArray &)
{
    return false;
}

#endif

// bytes の先頭のエスケープシーケンス (ISO 2022) の長さ。なければ 0
qsizetype escapeLength(QByteArrayView bytes)
{
    if (bytes.isEmpty() || bytes.front() != '\x1B')
        return 0;
    qsizetype length = 1;
    while (length < bytes.size() && bytes[length] >= 0x20 && bytes[length] < 0x30)
        ++length;
    return length > 1 && length < bytes.size() ? length + 1 : 0;
}

// OS の変換は、不正なバイトがあると何も返さない。1文字ずつ変換して、不正なバイトだけを置き換える
QString decodeReplacing(QByteArrayView bytes, std::uint32_t encoding)
{
    constexpr qsizetype longest = 4; // 1文字のバイト数
    QString result;
    QByteArray escape; // 今の文字集合に切り替えるエスケープシーケンス
    for (qsizetype at = 0; at < bytes.size();) {
        if (const qsizetype length = escapeLength(bytes.sliced(at))) {
            const QByteArray next = bytes.sliced(at, length).toByteArray();
            if (decodeNative(next + "\n", encoding)) {
                escape = next;
                at += length;
                continue;
            }
        }
        qsizetype used = 0;
        const qsizetype limit = std::min(longest, bytes.size() - at);
        for (qsizetype length = 1; length <= limit && !used; ++length) {
            const auto text = decodeNative(escape + bytes.sliced(at, length).toByteArray(),
                                           encoding);
            if (text && !text->isEmpty()) {
                result += *text;
                used = length;
            }
        }
        if (!used)
            result += QChar(QChar::ReplacementCharacter);
        at += std::max<qsizetype>(used, 1);
    }
    return result;
}

// 変換表で変換する。不正なバイトがあると failed を true にする
QString decodeByCodec(const ICharacterCodec &codec, std::string_view bytes, bool replaceInvalid,
                      bool &failed)
{
    constexpr std::size_t blockSize = 4096;
    std::string result;
    std::string text;
    int state = 0;
    failed = false;
    while (!bytes.empty()) {
        const std::string_view block = bytes.substr(0, blockSize);
        std::size_t used = codec.decode(block, block.size() * 3, text, state);
        result += text;
        // 途中まで変換できたときは、続きから始める (区切りで文字が分かれただけかもしれない)
        if (used == 0) {
            failed = true;
            if (!replaceInvalid)
                return QString(QChar(QChar::ReplacementCharacter));
            result += "\uFFFD";
            used = 1;
        }
        bytes.remove_prefix(used);
    }
    return QString::fromStdString(result);
}

} // namespace

CharsetDecoder::CharsetDecoder(const std::string &encoding, CharsetUse use)
    : m_decoder(QAnyStringView(encoding.c_str()), converterFlags)
{
    if (!m_decoder.isValid())
        m_native = nativeEncoding(encoding);
    if (m_native && use == CharsetUse::Text)
        m_codec = characterCodec(encoding);
}

QString CharsetDecoder::decode(QByteArrayView bytes, bool replaceInvalid)
{
    if (!m_native)
        return m_decoder.decode(bytes);
    if (m_codec) {
        const QString text = decodeByCodec(
            *m_codec, {bytes.data(), static_cast<std::size_t>(bytes.size())}, replaceInvalid,
            m_failed);
        if (!m_failed || m_codec->isStateful())
            return text;
        // 変換表には、4バイトの文字 (GB18030 など) がない
        const std::optional<QString> whole = decodeNative(bytes, *m_native);
        m_failed = !whole;
        return whole.value_or(text);
    }
    const std::optional<QString> text = decodeNative(bytes, *m_native);
    m_failed = !text;
    if (text)
        return *text;
    return replaceInvalid ? decodeReplacing(bytes, *m_native)
                          : QString(QChar(QChar::ReplacementCharacter));
}

CharsetEncoder::CharsetEncoder(const std::string &encoding, CharsetUse use)
    : m_encoder(QAnyStringView(encoding.c_str()), converterFlags)
{
    if (!m_encoder.isValid())
        m_native = nativeEncoding(encoding);
    if (m_native && use == CharsetUse::Text)
        m_codec = characterCodec(encoding);
}

QByteArray CharsetEncoder::encode(const QString &text)
{
    if (!m_native)
        return m_encoder.encode(text);
    if (m_codec && m_codec->canEncode()) {
        std::string encoded;
        m_failed = !m_codec->encode(text.toStdString(), encoded);
        if (!m_failed || m_codec->isStateful())
            return QByteArray::fromStdString(encoded);
    }
    QByteArray bytes;
    m_failed = !encodeNative(text, *m_native, bytes);
    return bytes;
}

} // namespace igusado::igusa
