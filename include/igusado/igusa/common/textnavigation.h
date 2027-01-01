// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/buffer/itextbuffer.h>

namespace igusado::igusa {

/// A range of text, from start up to but not including end.
struct TextRange
{
    TextOffset start = 0;
    TextOffset end = 0;
};

// These functions find where the caret moves to. CRLF and a grapheme cluster each count as one
// character.

/// The position after the next character.
TextOffset nextPosition(const ITextReader &reader, TextOffset offset);
/// The position before the previous character.
TextOffset previousPosition(const ITextReader &reader, TextOffset offset);
/// The start of the next word. Japanese text is divided where the kind of character (kanji,
/// hiragana, katakana) changes.
TextOffset nextWord(const ITextReader &reader, TextOffset offset);
/// The start of the previous word.
TextOffset previousWord(const ITextReader &reader, TextOffset offset);
/// The word at offset. At the end of a line, the word just before it.
TextRange wordAt(const ITextReader &reader, TextOffset offset);
/// Moves offset to a valid position: inside the text, on a character boundary, and not between CR
/// and LF.
TextOffset validPosition(const ITextReader &reader, TextOffset offset);

} // namespace igusado::igusa
