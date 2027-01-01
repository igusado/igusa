// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/buffer/encodedmemorybuffer.h>

#include "buffer/piecetree.h"
#include "common/utf8.h"
#include "io/charactercodec.h"
#include "io/textcodec.h"

#include <algorithm>
#include <utility>

namespace igusado::igusa {

EncodedMemoryBuffer::EncodedMemoryBuffer()
    = default;

EncodedMemoryBuffer::~EncodedMemoryBuffer()
    = default;

void EncodedMemoryBuffer::assigned()
{
    m_encoding.clear();
    m_encoder.reset();
}

template <typename Bytes>
bool EncodedMemoryBuffer::encode(std::string_view text, Bytes &bytes) const
{
    if (!m_encoder)
        m_encoder = std::make_unique<TextEncoder>(m_encoding);
    if (m_encoder->encode(text, bytes))
        return true;
    m_encoder.reset(); // 変換器は、一度エラーになるとその状態が残る
    return false;
}

EditResult EncodedMemoryBuffer::assignEncoded(std::string bytes, const std::string &encoding,
                                              std::string text)
{
    if (const ICharacterCodec *codec = characterCodec(encoding)) {
        // text と同じ内容に変換できることを、ここで確かめている
        if (std::optional<PieceTree> tree = buildTree(std::move(bytes), *codec, text)) {
            setEncodedTree(std::move(*tree), encoding);
            return EditResult::Ok;
        }
    }
    return assign(std::move(text));
}

void EncodedMemoryBuffer::setEncodedTree(PieceTree tree, const std::string &encoding)
{
    m_encoding = encoding;
    m_encoder.reset();
    setTree(std::move(tree));
}

EncodedText EncodedMemoryBuffer::nonstandardBytes(TextOffset offset, std::int64_t length) const
{
    // Unicode では、1つの文字のバイト列は1通りしかない
    if (m_encoding.empty() || m_encoding.rfind("UTF", 0) == 0)
        return {};
    const ICharacterCodec &codec = *characterCodec(m_encoding);
    EncodedText result;
    // 状態を持つ文字コードでは、エスケープシーケンスの位置が前後によって変わる
    bool same = !codec.isStateful();
    bool any = false;
    std::string text;
    QByteArray standard;
    visitEncoded(offset, length, m_encoding, [&](const EncodedChunk &chunk) {
        result.append({std::string(chunk.data), chunk.startState, chunk.endState, chunk.encoded});
        any = any || chunk.encoded;
        const bool ascii = std::all_of(chunk.data.begin(), chunk.data.end(), [](char c) {
            return static_cast<unsigned char>(c) < 0x80;
        });
        if (!chunk.encoded || ascii || !same)
            return;
        codec.decode(chunk.data, chunk.data.size() * 3, text);
        same = encode(text, standard)
            && std::string_view(standard.constData(), static_cast<std::size_t>(standard.size()))
                == chunk.data;
    });
    return any && !same ? result : EncodedText();
}

EditResult EncodedMemoryBuffer::replaceEncoded(TextOffset offset, std::int64_t length,
                                               std::string_view text, const EncodedText &bytes)
{
    if (!m_encoding.empty() && !bytes.empty()) {
        if (const auto inserted
            = buildTree(bytes, *characterCodec(m_encoding), text)) {
            return replaceTree(offset, length, text, *inserted);
        }
    }
    return replace(offset, length, text);
}

std::optional<TextOffset> EncodedMemoryBuffer::encodeEdits()
{
    std::optional<TextOffset> failed;
    if (m_encoding.empty())
        return failed;
    const ICharacterCodec &codec = *characterCodec(m_encoding);
    TextOffset offset = 0;
    EncodedPart converted;
    std::string decoded;
    relocate(PieceTreeEditor::transform(tree(), [&](const PieceTree::Piece &piece) {
        const TextOffset start = offset;
        offset += piece.size;
        if (piece.codec)
            return piece;
        const std::string_view text = piece.stored();
        const auto convert = [&](std::string_view part) {
            if (!encode(part, converted))
                return false;
            int state = converted.startState;
            return codec.decode(converted.bytes, part.size(), decoded, state)
                == converted.bytes.size()
                && decoded == part;
        };
        if (convert(text)) {
            const auto owner = std::make_shared<const std::string>(std::move(converted.bytes));
            return PieceTree::Piece::encoded({owner, owner->data()},
                                             static_cast<std::int64_t>(owner->size()), codec, text,
                                             converted.startState, converted.endState);
        }
        if (!failed) {
            std::size_t at = 0;
            for (std::size_t end = 1; end <= text.size(); ++end) {
                if (end < text.size() && utf8::isContinuation(text[end]))
                    continue;
                if (!convert(text.substr(at, end - at)))
                    break;
                at = end;
            }
            failed = start + static_cast<TextOffset>(at);
        }
        return piece;
    }));
    return failed;
}

} // namespace igusado::igusa
