// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/common/textnavigation.h>

#include "common/utf8.h"

#include <igusado/igusa/layout/textmeasure.h>

#include <QChar>

#include <algorithm>
#include <string>

namespace igusado::igusa {

namespace {

// 書記素を調べるために読む長さ
constexpr std::int64_t window = 512;

enum class CharClass { LineBreak, Space, Word, Hiragana, Katakana, Kanji, Other };

bool isLineBreak(char c)
{
    return c == '\n' || c == '\r';
}

CharClass classAt(const ITextReader &reader, TextOffset offset)
{
    std::string text = reader.text(offset, 4);
    if (text.empty() || isLineBreak(text.front()))
        return CharClass::LineBreak;
    // 最初の1文字だけにする。残りは文字の途中で切れていることがある
    std::size_t length = 1;
    while (length < text.size() && utf8::isContinuation(text[length]))
        ++length;
    text.resize(length);
    const char32_t c = nextCluster(text, 0).codepoint;
    if (c == ' ' || c == '\t' || c == 0x3000)
        return CharClass::Space;
    if (c >= 0x3041 && c <= 0x309F)
        return CharClass::Hiragana;
    if ((c >= 0x30A1 && c <= 0x30FF && c != 0x30FB) || (c >= 0xFF66 && c <= 0xFF9F))
        return CharClass::Katakana;
    if ((c >= 0x3400 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF) || c == 0x3005
        || (c >= 0x20000 && c <= 0x3FFFF)) {
        return CharClass::Kanji;
    }
    if (c == '_' || QChar::isLetterOrNumber(c))
        return CharClass::Word;
    return CharClass::Other;
}

} // namespace

TextOffset nextPosition(const ITextReader &reader, TextOffset offset)
{
    std::string text = reader.text(offset, window);
    if (text.empty())
        return reader.size();
    if (text.compare(0, 2, "\r\n") == 0)
        return offset + 2;
    if (isLineBreak(text.front()))
        return offset + 1;
    // 読んだ範囲の終わりが文字の途中なら、その文字を除く
    if (offset + static_cast<TextOffset>(text.size()) < reader.size()) {
        while (utf8::isContinuation(text.back()))
            text.pop_back();
        text.pop_back();
    }
    return offset + static_cast<TextOffset>(nextCluster(text, 0).length);
}

TextOffset previousPosition(const ITextReader &reader, TextOffset offset)
{
    if (offset <= 0)
        return 0;
    TextOffset start = std::max<TextOffset>(0, offset - window);
    while (!reader.isCharBoundary(start))
        ++start;
    const std::string text = reader.text(start, offset - start);
    if (isLineBreak(text.back())) {
        const bool crLf = text.size() >= 2 && text.compare(text.size() - 2, 2, "\r\n") == 0;
        return offset - (crLf ? 2 : 1);
    }
    // 行頭 (または読んだ範囲の先頭) から順に区切り、最後のクラスタを探す
    const std::size_t lineBreak = text.find_last_of("\r\n");
    std::size_t at = lineBreak == std::string::npos ? 0 : lineBreak + 1;
    for (;;) {
        const TextCluster cluster = nextCluster(text, at);
        if (at + cluster.length >= text.size())
            return start + static_cast<TextOffset>(at);
        at += cluster.length;
    }
}

TextOffset nextWord(const ITextReader &reader, TextOffset offset)
{
    const TextOffset size = reader.size();
    if (offset >= size)
        return size;
    const CharClass first = classAt(reader, offset);
    offset = nextPosition(reader, offset);
    if (first == CharClass::LineBreak)
        return offset;
    while (offset < size && classAt(reader, offset) == first)
        offset = nextPosition(reader, offset);
    while (offset < size && classAt(reader, offset) == CharClass::Space)
        offset = nextPosition(reader, offset);
    return offset;
}

TextOffset previousWord(const ITextReader &reader, TextOffset offset)
{
    if (offset <= 0)
        return 0;
    offset = previousPosition(reader, offset);
    if (classAt(reader, offset) == CharClass::LineBreak)
        return offset;
    while (offset > 0 && classAt(reader, offset) == CharClass::Space) {
        const TextOffset before = previousPosition(reader, offset);
        if (classAt(reader, before) == CharClass::LineBreak)
            return offset;
        offset = before;
    }
    const CharClass kind = classAt(reader, offset);
    while (offset > 0) {
        const TextOffset before = previousPosition(reader, offset);
        if (classAt(reader, before) != kind)
            break;
        offset = before;
    }
    return offset;
}

TextRange wordAt(const ITextReader &reader, TextOffset offset)
{
    if (classAt(reader, offset) == CharClass::LineBreak) {
        const TextOffset before = previousPosition(reader, offset);
        if (offset <= 0 || classAt(reader, before) == CharClass::LineBreak)
            return {offset, offset}; // 空行
        offset = before;
    }
    const CharClass kind = classAt(reader, offset);
    TextRange range{offset, nextPosition(reader, offset)};
    while (range.start > 0) {
        const TextOffset before = previousPosition(reader, range.start);
        if (classAt(reader, before) != kind)
            break;
        range.start = before;
    }
    while (range.end < reader.size() && classAt(reader, range.end) == kind)
        range.end = nextPosition(reader, range.end);
    return range;
}

TextOffset validPosition(const ITextReader &reader, TextOffset offset)
{
    offset = std::clamp<TextOffset>(offset, 0, reader.size());
    while (!reader.isCharBoundary(offset))
        --offset;
    if (offset > 0 && reader.text(offset - 1, 2) == "\r\n")
        --offset;
    return offset;
}

} // namespace igusado::igusa
