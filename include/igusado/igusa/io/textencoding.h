// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/buffer/itextbuffer.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace igusado::igusa {

class ICharacterCodec;

/// Handles text as bytes in an encoding, one character at a time. A hex editor needs this.
///
/// To load and save text, use TextFileIo instead.
///
/// In a stateful encoding such as ISO-2022-JP, escape sequences switch the character set, so bytes
/// have a meaning only together with the state at their start. The functions take the state at the
/// start and change it to the one after the bytes they read. A text starts in the state 0, and the
/// other values have no fixed meaning. In the other encodings the state is always 0.
class TextEncoding
{
public:
    /// The character that starts at a byte.
    struct Character
    {
        std::size_t length = 1; ///< In bytes, at least 1. The bytes to skip if they are invalid
        std::string text;       ///< In UTF-8. Empty if the bytes are invalid
        bool escape = false;    ///< An escape sequence. text is empty
    };
    /// Part of a text, converted to bytes.
    struct Range
    {
        std::string bytes;
        int startState = 0;
        std::uint64_t address = 0; ///< Where the bytes start in the whole text, without a BOM
    };

    /// Returns std::nullopt if the encoding is not supported here. UTF-8, UTF-16, UTF-32, most
    /// encodings with one to three bytes for a character, ISO-2022-JP and ISO-2022-JP-1 are.
    static std::optional<TextEncoding> find(const std::string &name);

    /// The name passed to find().
    const std::string &name() const { return m_name; }
    bool isStateful() const;

    /// Converts a range of a text. Both ends must be on character boundaries. Parts that the
    /// buffer holds in this encoding are not converted. Returns std::nullopt if there are
    /// characters that the encoding cannot represent.
    std::optional<Range> encode(const ITextReader &reader, TextOffset offset,
                                std::int64_t length) const;
    /// Converts text. In a stateful encoding, the bytes do not include the escape sequences at the
    /// two ends; see switchState(). Returns std::nullopt if there are characters that the encoding
    /// cannot represent.
    std::optional<EncodedPart> encode(std::string_view text) const;
    /// The escape sequence needed between bytes that end in one state and bytes that start in
    /// another. Empty if the states are the same.
    std::string_view switchState(int from, int to) const;

    /// Converts whole characters from the start of bytes, up to maxSize bytes of UTF-8, and stops
    /// before invalid bytes. Returns the number of bytes converted. The previous content of text
    /// is lost.
    std::size_t decode(std::string_view bytes, std::size_t maxSize, std::string &text,
                       int &state) const;
    /// The character at a position, which must be the start of a character.
    Character characterAt(std::string_view bytes, std::size_t position, int &state) const;
    /// The start of the character that contains a position.
    ///
    /// In a stateful encoding, the search goes forward from the character that starts at from, so
    /// remember some places in a long text. state is the one at from, and becomes the one at the
    /// result. The other encodings ignore from, and look only at the bytes near the position.
    std::size_t characterStart(std::string_view bytes, std::size_t position, std::size_t from,
                               int &state) const;

private:
    explicit TextEncoding(const std::string &name);

    std::string m_name;
    const ICharacterCodec *m_codec = nullptr; // nullptr for UTF-8
    std::size_t m_unit = 1;                   // 2 for UTF-16 and 4 for UTF-32
};

} // namespace igusado::igusa
