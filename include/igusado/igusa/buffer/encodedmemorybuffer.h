// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/detail/piecetextbuffer.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace igusado::igusa {

class TextEncoder;

/// A text buffer in memory that holds the loaded text in its original encoding.
///
/// Positions and text are UTF-8 in the interface, and each piece is converted whenever it is
/// read. Parts that were not edited keep their original bytes when saved in the same encoding.
/// Text that was typed is held as UTF-8, and is converted when it is saved or by encodeEdits().
/// Text from replaceEncoded() is held as the given bytes, and text that was removed and restored
/// by undo also gets its original bytes back when converted.
///
/// In a stateful encoding (ISO-2022-JP), an edit can leave a seam that needs an escape sequence.
/// The buffer does not hold it; the classes that save files add it. The pieces around the seam
/// are not changed, so undo restores them.
///
/// Text in an encoding that cannot be held this way (such as ISO-2022-KR) is converted to UTF-8.
class EncodedMemoryBuffer : public PieceTextBuffer
{
public:
    EncodedMemoryBuffer();
    ~EncodedMemoryBuffer() override;

    EditResult assignEncoded(std::string bytes, const std::string &encoding,
                             std::string text) override;
    EncodedText nonstandardBytes(TextOffset offset, std::int64_t length) const override;
    EditResult replaceEncoded(TextOffset offset, std::int64_t length, std::string_view text,
                              const EncodedText &bytes) override;

    /// Converts the typed parts, which are held as UTF-8, to bytes in encoding(). The text does
    /// not change, so this does not count as an edit. The surroundings of characters that the
    /// encoding cannot represent stay in UTF-8, and the position of the first such character is
    /// returned.
    std::optional<TextOffset> encodeEdits();

    /// The encoding in which the last loaded text is held. Empty if it was converted to UTF-8.
    const std::string &encoding() const { return m_encoding; }

protected:
    void assigned() override;
    /// @internal
    /// Switches to a tree that holds its text in encoding (empty for UTF-8), and notifies the
    /// listeners.
    void setEncodedTree(PieceTree tree, const std::string &encoding);

private:
    // Converts text to m_encoding. false if it has characters that cannot be represented
    template <typename Bytes> bool encode(std::string_view text, Bytes &bytes) const;

    std::string m_encoding;
    // For m_encoding. Created when it is first used
    mutable std::unique_ptr<TextEncoder> m_encoder;
};

} // namespace igusado::igusa
