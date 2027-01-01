// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/buffer/itextbuffer.h>

#include <string>
#include <string_view>

namespace igusado::igusa {

enum class LineEnding { Lf, CrLf, Cr };

/// The characters of a line break.
std::string_view lineEndingText(LineEnding ending);
/// Changes every line break to ending.
std::string convertLineBreaks(std::string_view text, LineEnding ending);
/// The usual line break of this operating system.
LineEnding nativeLineEnding();

/// The format in which text is saved. Pass the one from a load result to save in the original
/// format.
struct TextFormat
{
    std::string encoding = "UTF-8"; ///< For example "UTF-8", "UTF-16LE" or "Shift_JIS"
    bool bom = false;               ///< Used only with a Unicode encoding
    /// The line break for new input. Saving does not convert the line breaks that are already in
    /// the text.
    LineEnding lineEnding = nativeLineEnding();
};

struct TextLoadOptions
{
    /// Detected automatically if empty: by a BOM, then valid UTF-8, then fallbackEncoding.
    std::string encoding;
    std::string fallbackEncoding = "Shift_JIS";
    /// Loads invalid bytes as U+FFFD. The original bytes are lost when the text is saved.
    bool replaceInvalid = false;
};

enum class TextIoStatus {
    Ok,
    OpenFailed,
    ReadFailed,
    WriteFailed,
    UnsupportedEncoding,
    DecodeFailed, ///< There are bytes that are not valid in the encoding
    EncodeFailed, ///< There are characters that the target encoding cannot represent
    Cancelled,    ///< Cancelled before it finished
};

struct TextIoResult
{
    TextIoStatus status = TextIoStatus::Ok;
    std::string message; ///< A description of the error from the system. May be empty
    /// Valid only after a successful load, like the members below.
    TextFormat format;
    bool mixedLineEndings = false;
    bool replacedInvalid = false; ///< Invalid bytes were replaced

    bool ok() const { return status == TextIoStatus::Ok; }
};

/// The interface for loading and saving text. Implement it for each kind of source, such as a
/// file.
class ITextIo
{
public:
    virtual ~ITextIo() = default;

    /// On failure the buffer does not change.
    virtual TextIoResult load(ITextBuffer &buffer, const TextLoadOptions &options) = 0;
    /// Pass a snapshot to save from another thread while the buffer is being edited. On failure
    /// the previous content of the target does not change.
    virtual TextIoResult save(const ITextReader &reader, const TextFormat &format) = 0;
};

} // namespace igusado::igusa
