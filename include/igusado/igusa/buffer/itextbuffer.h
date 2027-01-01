// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include <utility>

namespace igusado::igusa {

/// A position in the text: a byte offset in its UTF-8 form.
using TextOffset = std::int64_t;

/// A line and a column. Both start at 0, and the column is the number of UTF-8 bytes from the
/// start of the line.
struct TextPosition
{
    std::int64_t line = 0;
    std::int64_t column = 0;
};

/// One edit: removedLength bytes at offset were replaced by insertedLength bytes. An edit can
/// also change the line break just before it, when a CR and an LF around the edited place are
/// joined or separated.
struct TextChange
{
    TextOffset offset = 0;
    std::int64_t removedLength = 0;
    std::int64_t insertedLength = 0;
};

enum class EditResult {
    Ok,
    OutOfRange,       ///< The range is outside the text
    NotCharBoundary,  ///< An end of the range is inside a character
    InvalidUtf8,      ///< The text to insert is not valid UTF-8
};

/// Bytes in the original encoding. In a stateful encoding such as ISO-2022-JP, they have a
/// meaning only together with the states at the start and the end.
struct EncodedPart
{
    std::string bytes;
    int startState = 0;
    int endState = 0;
    bool encoded = true; ///< false if the bytes are UTF-8 (text that was typed)
};

/// Text as bytes in the original encoding. In a stateful encoding, parts that were not adjacent
/// are kept separate, because the seams could not be found once they were joined.
struct EncodedText
{
    std::vector<EncodedPart> parts;

    EncodedText() = default;
    EncodedText(EncodedPart part) { append(std::move(part)); }
    EncodedText(std::string bytes) : EncodedText(EncodedPart{std::move(bytes)}) {}
    EncodedText(const char *bytes) : EncodedText(std::string(bytes)) {}

    bool empty() const { return parts.empty(); }
    void append(EncodedPart part);
};

/// A piece of text passed by ITextReader::visitEncoded().
struct EncodedChunk
{
    std::string_view data;
    bool encoded = false; ///< true if in the requested encoding, false if in UTF-8
    int startState = 0;   ///< The states at the start and the end, when encoded is true
    int endState = 0;
};

/// The interface for reading text, common to buffers and snapshots.
///
/// Lines end with LF, CRLF or a lone CR, and a text may mix them. CRLF counts as one line break,
/// and the position between its CR and LF belongs to the line before the break. An empty text has
/// one line. Arguments out of range are clamped to the valid range.
class ITextReader
{
public:
    /// Receives consecutive pieces of the text. Return false to stop.
    using ChunkVisitor = std::function<bool(std::string_view)>;
    using EncodedVisitor = std::function<void(const EncodedChunk &)>;

    virtual ~ITextReader() = default;

    virtual TextOffset size() const = 0;
    virtual std::int64_t lineCount() const = 0;
    /// The start of a line.
    virtual TextOffset lineStart(std::int64_t line) const = 0;
    /// The line that contains a position.
    virtual std::int64_t lineAt(TextOffset offset) const = 0;
    /// Passes the text of a range piece by piece, without ever copying all of it. If both ends of
    /// the range are on character boundaries, no piece is cut inside a character. The string_view
    /// is valid only inside the visitor.
    virtual void visit(TextOffset offset, std::int64_t length,
                       const ChunkVisitor &visitor) const = 0;
    /// Passes the text of a range piece by piece, for saving. Parts that are held in the given
    /// encoding are passed without conversion. Both ends of the range must be on character
    /// boundaries; no piece is cut inside a character. In a stateful encoding the states of
    /// adjacent pieces may not match, so the pieces cannot simply be concatenated (the classes
    /// that save files take care of this). If the original file ended in a state other than 0, an
    /// empty piece with that state is passed at the end of the text.
    virtual void visitEncoded(TextOffset offset, std::int64_t length, const std::string &encoding,
                              const EncodedVisitor &visitor) const;

    std::string text(TextOffset offset, std::int64_t length) const;
    std::string text() const { return text(0, size()); }
    /// The end of a line, not including its line break.
    TextOffset lineEnd(std::int64_t line) const;
    /// The text of a line, not including its line break.
    std::string lineText(std::int64_t line) const;
    bool isCharBoundary(TextOffset offset) const;

    TextPosition positionAt(TextOffset offset) const;
    /// Converts a line and a column to an offset. A column past the end of the line becomes the
    /// end of the line, and one inside a character becomes the start of that character.
    TextOffset offsetAt(TextPosition position) const;
};

/// The interface of text buffers.
///
/// Use a buffer from one thread only. A snapshot from snapshot() can be read from other threads,
/// even while the buffer is being edited.
class ITextBuffer : public ITextReader
{
public:
    using ChangeListener = std::function<void(const TextChange &)>;
    using ListenerId = std::uint64_t;

    /// Every edit comes down to this operation. On failure the buffer does not change.
    virtual EditResult replace(TextOffset offset, std::int64_t length,
                               std::string_view text) = 0;
    /// Replaces the whole text, for example when a file is loaded.
    virtual EditResult assign(std::string text) = 0;
    /// Replaces the whole text with bytes, which are in encoding and have no BOM. text is the
    /// same content converted to UTF-8. Only buffers that can hold the original encoding use
    /// bytes.
    virtual EditResult assignEncoded(std::string bytes, const std::string &encoding,
                                     std::string text);

    /// Returns the original bytes of a range if it is held in the original encoding and
    /// converting the text again would give different bytes, which happens when a character has
    /// more than one code. Otherwise the result is empty. In a stateful encoding the bytes depend
    /// on their surroundings, so they are always returned if the range is held in the original
    /// encoding. Used to restore removed text exactly with replaceEncoded().
    virtual EncodedText nonstandardBytes(TextOffset offset, std::int64_t length) const;
    /// Like replace(), but holds text as bytes, in the encoding the buffer holds. Does the same
    /// as replace() if bytes do not match text, or if the buffer cannot hold them.
    virtual EditResult replaceEncoded(TextOffset offset, std::int64_t length,
                                      std::string_view text, const EncodedText &bytes);

    virtual std::shared_ptr<const ITextReader> snapshot() const = 0;
    /// A number that increases with every edit. Use it to tell whether a result from a snapshot
    /// is out of date.
    virtual std::uint64_t revision() const = 0;

    /// The listener is called right after each edit. It must not edit the buffer.
    virtual ListenerId addChangeListener(ChangeListener listener) = 0;
    virtual void removeChangeListener(ListenerId id) = 0;

    EditResult insert(TextOffset offset, std::string_view text)
    {
        return replace(offset, 0, text);
    }
    EditResult remove(TextOffset offset, std::int64_t length)
    {
        return replace(offset, length, {});
    }
};

} // namespace igusado::igusa
