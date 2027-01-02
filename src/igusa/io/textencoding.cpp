// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/io/textencoding.h>

#include "common/utf8.h"
#include "io/charactercodec.h"
#include "io/textcodec.h"

#include <QStringConverter>

#include <algorithm>
#include <utility>

namespace igusado::igusa {

TextEncoding::TextEncoding(const std::string &name)
    : m_name(name)
    , m_codec(isUtf8Encoding(name) ? nullptr : characterCodec(name))
{
    using Encoding = QStringConverter::Encoding;
    const auto unicode = QStringConverter::encodingForName(QAnyStringView(name.c_str()));
    if (unicode == Encoding::Utf16LE || unicode == Encoding::Utf16BE)
        m_unit = 2;
    else if (unicode == Encoding::Utf32LE || unicode == Encoding::Utf32BE)
        m_unit = 4;
}

std::optional<TextEncoding> TextEncoding::find(const std::string &name)
{
    TextEncoding encoding(name);
    if (!encoding.m_codec && !isUtf8Encoding(name))
        return std::nullopt;
    return encoding;
}

bool TextEncoding::isStateful() const
{
    return m_codec && m_codec->isStateful();
}

std::optional<TextEncoding::Range> TextEncoding::encode(const ITextReader &reader,
                                                        TextOffset offset,
                                                        std::int64_t length) const
{
    Range range;
    if (!m_codec) {
        range.bytes = reader.text(offset, length);
        range.address = static_cast<std::uint64_t>(offset);
        return range;
    }
    // 元の文字コードのまま保持している部分は、変換せずに大きさが分かる
    bool inside = false;
    EncodedWriter writer(m_name, [&](std::string_view chunk) {
        if (inside)
            range.bytes += chunk;
        else
            range.address += chunk.size();
    });
    const auto add = [&writer](const EncodedChunk &chunk) { writer.add(chunk); };
    reader.visitEncoded(0, offset, m_name, add);
    if (offset > 0)
        writer.convertPending();
    range.startState = writer.state();
    inside = true;
    reader.visitEncoded(offset, length, m_name, add);
    if (offset + length >= reader.size())
        writer.finish();
    else
        writer.flush();
    if (!writer.ok())
        return std::nullopt;
    return range;
}

std::optional<EncodedPart> TextEncoding::encode(std::string_view text) const
{
    EncodedPart part;
    if (!m_codec)
        part.bytes = text;
    else if (!TextEncoder(m_name).encode(text, part))
        return std::nullopt;
    return part;
}

std::string_view TextEncoding::switchState(int from, int to) const
{
    return from == to || !isStateful() ? std::string_view() : m_codec->escape(to);
}

std::size_t TextEncoding::decode(std::string_view bytes, std::size_t maxSize, std::string &text,
                                 int &state) const
{
    if (m_codec)
        return m_codec->decode(bytes, maxSize, text, state);
    std::size_t size = std::min(bytes.size(), maxSize);
    // 途中で切れる文字は含めない
    std::size_t start = size;
    while (start > 0 && size - start < 4 && utf8::isContinuation(bytes[start - 1]))
        --start;
    if (start > 0)
        --start;
    if (!utf8::isValid(bytes.substr(start, size - start)))
        size = start;
    if (utf8::isValid(bytes.substr(0, size))) {
        text = bytes.substr(0, size);
        return size;
    }
    // 不正なバイトの手前まで
    std::size_t at = 0;
    for (;;) {
        const Character c = characterAt(bytes, at, state);
        if (c.text.empty() || at + c.length > size)
            break;
        at += c.length;
    }
    text = bytes.substr(0, at);
    return at;
}

TextEncoding::Character TextEncoding::characterAt(std::string_view bytes, std::size_t position,
                                                  int &state) const
{
    const std::string_view rest = bytes.substr(std::min(position, bytes.size()), 4);
    Character c;
    if (isStateful()) {
        c.length = m_codec->escapeAt(rest, state);
        c.escape = c.length > 0;
        if (c.escape)
            return c;
        const auto isPart = [&rest](std::size_t i) {
            return i < rest.size() && rest[i] >= 0x21 && rest[i] < 0x7F;
        };
        c.length = m_codec->isWide(state) && isPart(0) && isPart(1) ? 2 : 1;
        if (m_codec->decode(rest.substr(0, c.length), 4, c.text, state) != c.length)
            c.text.clear();
        return c;
    }
    for (std::size_t length = m_unit; length <= rest.size(); ++length) {
        const std::string_view part = rest.substr(0, length);
        if (m_codec ? m_codec->decode(part, 4, c.text) == length : utf8::isValid(part)) {
            if (!m_codec)
                c.text = part;
            c.length = length;
            return c;
        }
    }
    c.text.clear();
    c.length = std::clamp<std::size_t>(rest.size(), 1, m_unit);
    return c;
}

std::size_t TextEncoding::characterStart(std::string_view bytes, std::size_t position,
                                         std::size_t from, int &state) const
{
    position = std::min(position, bytes.size());
    if (isStateful()) {
        std::size_t start = std::min(from, position);
        // 状態の変わる所だけを順に見て、position 以前の最後の所まで進む
        while (start < position) {
            const bool breaks = m_codec->isWide(state) || m_codec->resetsAtLineBreak(state);
            const std::size_t next = breaks ? bytes.find_first_of("\x1B\r\n", start)
                                            : bytes.find('\x1B', start);
            if (next >= position)
                break;
            int nextState = state;
            std::size_t length = m_codec->escapeAt(bytes.substr(next), nextState);
            if (length == 0) {
                length = 1;
                if (bytes[next] != '\x1B' && m_codec->resetsAtLineBreak(nextState))
                    nextState = 0;
            }
            if (next + length > position) // エスケープシーケンスの途中
                return next;
            start = next + length;
            state = nextState;
        }
        // 残りは同じ状態の文字が続く
        if (!m_codec->isWide(state))
            return position;
        for (;;) {
            int nextState = state;
            const std::size_t next = start + characterAt(bytes, start, nextState).length;
            if (next > position || start >= bytes.size())
                return start;
            start = next;
            state = nextState;
        }
    }

    if (position == bytes.size())
        return position;
    const auto lengthAt = [&](std::size_t at) {
        int ignored = 0;
        return characterAt(bytes, at, ignored).length;
    };
    // 確実に文字の先頭といえる位置を探し、そこから数える
    std::size_t start = position;
    if (m_unit > 1) {
        start -= start % m_unit;
        if (m_unit == 2 && start >= 2)
            start -= 2; // サロゲートの組の前半かもしれない
        if (m_unit == 2 && start >= 2 && lengthAt(start - 2) == 4)
            start -= 2;
    } else if (!m_codec) {
        for (int i = 0; i < 3 && start > 0 && utf8::isContinuation(bytes[start]); ++i)
            --start;
    } else {
        // 0x30 未満のバイトは、対応する文字コードの2バイト目以降には現れない
        while (start > 0 && static_cast<unsigned char>(bytes[start - 1]) >= 0x30)
            --start;
    }
    for (;;) {
        const std::size_t next = start + lengthAt(start);
        if (next > position)
            return start;
        start = next;
    }
}

} // namespace igusado::igusa
