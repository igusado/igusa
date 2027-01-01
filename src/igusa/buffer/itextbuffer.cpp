// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/buffer/itextbuffer.h>

#include "common/utf8.h"

#include <algorithm>
#include <utility>

namespace igusado::igusa {

std::string ITextReader::text(TextOffset offset, std::int64_t length) const
{
    const TextOffset begin = std::clamp<TextOffset>(offset, 0, size());
    const std::int64_t count = std::clamp<std::int64_t>(length, 0, size() - begin);
    std::string result;
    result.reserve(static_cast<std::size_t>(count));
    visit(begin, count, [&result](std::string_view chunk) {
        result.append(chunk);
        return true;
    });
    return result;
}

void ITextReader::visitEncoded(TextOffset offset, std::int64_t length, const std::string &,
                               const EncodedVisitor &visitor) const
{
    visit(offset, length, [&visitor](std::string_view chunk) {
        visitor({chunk});
        return true;
    });
}

EditResult ITextBuffer::assignEncoded(std::string, const std::string &, std::string text)
{
    return assign(std::move(text));
}

void EncodedText::append(EncodedPart part)
{
    if (part.bytes.empty())
        return;
    // 元のテキストで続いていた部分は、1つにまとめる
    if (!parts.empty() && parts.back().encoded == part.encoded
        && parts.back().endState == part.startState && part.bytes.front() != '\x1B') {
        parts.back().bytes += part.bytes;
        parts.back().endState = part.endState;
        return;
    }
    parts.push_back(std::move(part));
}

EncodedText ITextBuffer::nonstandardBytes(TextOffset, std::int64_t) const
{
    return {};
}

EditResult ITextBuffer::replaceEncoded(TextOffset offset, std::int64_t length,
                                       std::string_view text, const EncodedText &)
{
    return replace(offset, length, text);
}

TextOffset ITextReader::lineEnd(std::int64_t line) const
{
    line = std::clamp<std::int64_t>(line, 0, lineCount() - 1);
    if (line == lineCount() - 1)
        return size();
    const TextOffset start = lineStart(line);
    const TextOffset next = lineStart(line + 1);
    if (next - start >= 2 && text(next - 2, 2) == "\r\n")
        return next - 2;
    return next - 1;
}

std::string ITextReader::lineText(std::int64_t line) const
{
    const TextOffset start = lineStart(line);
    return text(start, lineEnd(line) - start);
}

bool ITextReader::isCharBoundary(TextOffset offset) const
{
    if (offset < 0 || offset > size())
        return false;
    if (offset == 0 || offset == size())
        return true;
    return !utf8::isContinuation(text(offset, 1).front());
}

TextPosition ITextReader::positionAt(TextOffset offset) const
{
    offset = std::clamp<TextOffset>(offset, 0, size());
    const std::int64_t line = lineAt(offset);
    return {line, offset - lineStart(line)};
}

TextOffset ITextReader::offsetAt(TextPosition position) const
{
    if (position.line < 0)
        return 0;
    if (position.line >= lineCount())
        return size();
    const TextOffset start = lineStart(position.line);
    const std::int64_t length = lineEnd(position.line) - start;
    TextOffset offset = start + std::clamp<std::int64_t>(position.column, 0, length);
    while (!isCharBoundary(offset))
        --offset;
    return offset;
}

} // namespace igusado::igusa
