// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "common/hexdocument.h"

#include "common/utf8.h"
#include "io/charactercodec.h"
#include "io/textcodec.h"

#include <QStringConverter>

#include <algorithm>
#include <limits>
#include <utility>

using namespace igusado::igusa;

HexDocument::HexDocument(std::string bytes, const std::string &encoding, int startState)
    : m_original(bytes)
    , m_bytes(std::move(bytes))
    , m_encoding(encoding)
    , m_codec(isUtf8Encoding(encoding) ? nullptr : characterCodec(encoding))
    , m_startState(startState)
{
    using Encoding = QStringConverter::Encoding;
    const auto unicode = QStringConverter::encodingForName(QAnyStringView(encoding.c_str()));
    if (unicode == Encoding::Utf16LE || unicode == Encoding::Utf16BE)
        m_unit = 2;
    else if (unicode == Encoding::Utf32LE || unicode == Encoding::Utf32BE)
        m_unit = 4;
}

std::optional<HexDocument> HexDocument::fromText(const ITextReader &reader,
                                                 const std::string &encoding, TextOffset offset,
                                                 std::int64_t length)
{
    if (isUtf8Encoding(encoding)) {
        HexDocument document(reader.text(offset, length), encoding, 0);
        document.m_address = static_cast<std::uint64_t>(offset);
        return document;
    }
    if (!characterCodec(encoding))
        return std::nullopt;
    // 元の文字コードのまま保持している部分は、変換せずに大きさが分かる
    std::uint64_t address = 0;
    std::string bytes;
    bool inside = false;
    EncodedWriter writer(encoding, [&](std::string_view chunk) {
        if (inside)
            bytes += chunk;
        else
            address += chunk.size();
    });
    const auto add = [&writer](const EncodedChunk &chunk) { writer.add(chunk); };
    reader.visitEncoded(0, offset, encoding, add);
    if (offset > 0)
        writer.convertPending();
    const int startState = writer.state();
    inside = true;
    reader.visitEncoded(offset, length, encoding, add);
    if (offset + length >= reader.size())
        writer.finish();
    else
        writer.flush();
    if (!writer.ok())
        return std::nullopt;
    HexDocument document(std::move(bytes), encoding, startState);
    document.m_address = address;
    return document;
}

bool HexDocument::isStateful() const
{
    return m_codec && m_codec->isStateful();
}

void HexDocument::replace(std::size_t offset, std::size_t length, std::string_view bytes,
                          bool merge)
{
    offset = std::min(offset, m_bytes.size());
    length = std::min(length, m_bytes.size() - offset);
    if (length == 0 && bytes.empty())
        return;
    m_steps.resize(m_position);
    if (!merge || m_steps.empty()) {
        m_steps.emplace_back();
        ++m_position;
    }
    m_steps.back().push_back({offset, m_bytes.substr(offset, length), std::string(bytes)});
    m_bytes.replace(offset, length, bytes);
    updateChanges();
}

std::size_t HexDocument::undo()
{
    if (!canUndo())
        return 0;
    const Step &step = m_steps[--m_position];
    for (auto edit = step.rbegin(); edit != step.rend(); ++edit)
        m_bytes.replace(edit->offset, edit->inserted.size(), edit->removed);
    updateChanges();
    return step.front().offset;
}

std::size_t HexDocument::redo()
{
    if (!canRedo())
        return 0;
    const Step &step = m_steps[m_position++];
    for (const Edit &edit : step)
        m_bytes.replace(edit.offset, edit.removed.size(), edit.inserted);
    updateChanges();
    return step.front().offset;
}

void HexDocument::updateChanges()
{
    m_changes.clear();
    m_places.clear();
    for (std::size_t i = 0; i < m_position; ++i) {
        for (const Edit &edit : m_steps[i]) {
            const std::size_t begin = edit.offset;
            const std::size_t end = begin + edit.removed.size();
            // この編集と重なるか隣り合う部分を1つにまとめる
            const auto first = std::find_if(m_changes.begin(), m_changes.end(),
                                            [&](const Change &c) { return c.newEnd >= begin; });
            const auto last = std::find_if(first, m_changes.end(),
                                           [&](const Change &c) { return c.newBegin > end; });
            // 前の変更の後ろでは、元の位置との差が一定になる
            const auto original = [&](std::size_t position, auto next) {
                if (next == m_changes.begin())
                    return position;
                const Change &previous = *std::prev(next);
                return position - previous.newEnd + previous.oldEnd;
            };
            Change merged{original(begin, first), 0, begin, end};
            if (first != last && first->newBegin < begin) {
                merged.oldBegin = first->oldBegin;
                merged.newBegin = first->newBegin;
            }
            if (first != last && std::prev(last)->newEnd > end) {
                merged.oldEnd = std::prev(last)->oldEnd;
                merged.newEnd = std::prev(last)->newEnd;
            } else {
                merged.oldEnd = original(end, last);
            }
            const auto shift = [&](std::size_t position) {
                return position - edit.removed.size() + edit.inserted.size();
            };
            merged.newEnd = shift(merged.newEnd);
            for (auto later = last; later != m_changes.end(); ++later) {
                later->newBegin = shift(later->newBegin);
                later->newEnd = shift(later->newEnd);
            }
            m_changes.insert(m_changes.erase(first, last), merged);
        }
    }
}

std::size_t HexDocument::decode(std::string_view bytes, std::size_t maxSize,
                                std::string &text, int &state) const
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
        const Character c = characterIn(bytes, at, state);
        if (c.text.empty() || at + c.length > size)
            break;
        at += c.length;
    }
    text = bytes.substr(0, at);
    return at;
}

HexDocument::Character HexDocument::characterAt(std::size_t position) const
{
    int state = isStateful() ? locate(position).state : 0;
    return characterIn(m_bytes, position, state);
}

HexDocument::Place HexDocument::locate(std::size_t position) const
{
    constexpr std::size_t interval = 4096;
    const std::string_view bytes = m_bytes;
    if (m_places.empty())
        m_places.push_back({0, m_startState});
    // 状態の変わる所だけを順に見て、limit 以前の最後の所まで進む。
    // found には、文字の先頭と分かっている位置を入れる
    const auto advance = [&](Place &place, std::size_t limit, bool &found) {
        while (place.position < limit) {
            const bool breaks = m_codec->isWide(place.state)
                || m_codec->resetsAtLineBreak(place.state);
            const std::size_t next = breaks ? bytes.find_first_of("\x1B\r\n", place.position)
                                            : bytes.find('\x1B', place.position);
            if (next >= limit)
                return;
            int state = place.state;
            std::size_t length = m_codec->escapeAt(bytes.substr(next), state);
            if (length == 0) {
                length = 1;
                if (bytes[next] != '\x1B' && m_codec->resetsAtLineBreak(state))
                    state = 0;
            }
            found = true;
            if (next + length > limit) {
                place.position = next;
                return;
            }
            place = {next + length, state};
        }
    };
    bool found = false;
    while (m_places.back().position + interval <= position) {
        Place next = m_places.back();
        const std::size_t limit = next.position + interval;
        advance(next, limit, found);
        // 次の変わり目がなければ、limit まで同じ状態が続く。2バイトの文字の途中では区切らない
        if (m_codec->isWide(next.state)) {
            while (next.position < limit)
                next.position += characterIn(bytes, next.position, next.state).length;
        } else if (next.position < limit && bytes[next.position] != '\x1B') {
            next.position = limit;
        }
        if (next.position == m_places.back().position)
            break;
        m_places.push_back(next);
    }
    auto from = std::upper_bound(
        m_places.begin(), m_places.end(), position,
        [](std::size_t p, const Place &place) { return p < place.position; });
    Place place = *std::prev(from);
    advance(place, position, found);
    // 残りは同じ状態の文字が続く
    if (!m_codec->isWide(place.state)) {
        int ignored = 0;
        if (m_codec->escapeAt(bytes.substr(place.position), ignored) + place.position <= position)
            place.position = position;
        return place;
    }
    for (;;) {
        int state = place.state;
        const std::size_t next = place.position + characterIn(bytes, place.position, state).length;
        if (next > position || place.position >= bytes.size())
            return place;
        place = {next, state};
    }
}

HexDocument::Character HexDocument::characterIn(std::string_view bytes, std::size_t position,
                                                int &state) const
{
    const std::string_view rest = bytes.substr(position, 4);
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

std::size_t HexDocument::characterStart(std::size_t position) const
{
    position = std::min(position, m_bytes.size());
    if (position == m_bytes.size())
        return position;
    if (isStateful())
        return locate(position).position;
    const auto byte = [this](std::size_t at) { return static_cast<unsigned char>(m_bytes[at]); };
    // 確実に文字の先頭といえる位置を探し、そこから数える
    std::size_t start = position;
    if (m_unit > 1) {
        start -= start % m_unit;
        if (m_unit == 2 && start >= 2)
            start -= 2; // サロゲートの組の前半かもしれない
        if (m_unit == 2 && start >= 2 && characterAt(start - 2).length == 4)
            start -= 2;
    } else if (!m_codec) {
        for (int i = 0; i < 3 && start > 0 && utf8::isContinuation(m_bytes[start]); ++i)
            --start;
    } else {
        // 0x30 未満のバイトは、対応する文字コードの2バイト目以降には現れない
        while (start > 0 && byte(start - 1) >= 0x30)
            --start;
    }
    for (;;) {
        const std::size_t next = start + characterAt(start).length;
        if (next > position)
            return start;
        start = next;
    }
}

std::optional<HexDocument::Replacement> HexDocument::replacement(std::size_t begin, std::size_t end,
                                                                 std::string_view text) const
{
    Replacement result{begin, end, std::string(text)};
    if (!m_codec)
        return result;
    EncodedPart encoded;
    if (!TextEncoder(m_encoding).encode(text, encoded))
        return std::nullopt;
    if (!isStateful() || text.empty()) {
        result.bytes = std::move(encoded.bytes);
        return result;
    }
    // エスケープシーケンスが並ばないように、直前にあれば、その前に入れる
    int after = locate(end).state;
    for (std::size_t length = 3; length <= std::min<std::size_t>(4, begin); ++length) {
        const std::size_t at = begin - length;
        int ignored = 0;
        if (m_codec->escapeAt(std::string_view(m_bytes).substr(at), ignored) != length)
            continue;
        result.begin = at;
        if (begin == end)
            result.end = at;
        break;
    }
    if (result.end != end)
        after = locate(result.end).state;
    const int before = locate(result.begin).state;
    result.bytes.clear();
    if (before != encoded.startState)
        result.bytes += m_codec->escape(encoded.startState);
    result.bytes += encoded.bytes;
    int ignored = 0;
    const bool switches
        = m_codec->escapeAt(std::string_view(m_bytes).substr(result.end), ignored) > 0;
    if (after != encoded.endState && !switches)
        result.bytes += m_codec->escape(after);
    return result;
}

std::optional<std::vector<HexDocument::TextEdit>> HexDocument::textEdits(
    std::size_t &invalidAt) const
{
    std::vector<TextEdit> edits;
    const std::string_view before = m_original;
    const std::string_view after = m_bytes;
    // before と after の、どちらも文字の先頭で、ここから次の変更までは同じ内容になっている位置
    std::size_t i = 0;
    std::size_t j = 0;
    TextOffset offset = 0; // i に対応するテキストの位置
    std::string text;
    const bool stateful = isStateful();
    int oldState = m_startState; // i と j での状態
    int newState = m_startState;
    // 直前の編集と、その先頭の位置
    TextEdit last;
    std::size_t lastOldBegin = 0;
    std::size_t lastNewBegin = 0;
    bool hasLast = false;
    bool lastAdded = false;
    for (std::size_t k = 0; k < m_changes.size(); ++k) {
        // 変わっていない部分
        const std::string_view unchanged = before.substr(i, m_changes[k].oldBegin - i);
        const int start = oldState;
        std::size_t same = decode(unchanged, std::numeric_limits<std::size_t>::max(), text,
                                  oldState);
        if (stateful) {
            // エスケープシーケンスだけの変更もあるので、直前の1文字も含める
            oldState = start;
            same = text.empty() ? 0 : decode(unchanged, text.size() - 1, text, oldState);
            if (same == 0)
                text.clear();
        }
        newState = oldState;
        i += same;
        j += same;
        offset += static_cast<TextOffset>(text.size());

        // 変わった部分を含み、両方の文字の境目がまたそろう所まで進む
        std::size_t oldBegin = i;
        std::size_t newBegin = j;
        TextEdit edit;
        edit.offset = offset;
        edit.bytes.startState = newState;
        if (stateful && same == 0 && hasLast) {
            // 直前の編集に続いているので、1つにまとめる。
            // 分けると、エスケープシーケンスだけの編集や、不正な並びができることがある
            edit = std::move(last);
            oldBegin = lastOldBegin;
            newBegin = lastNewBegin;
            if (lastAdded)
                edits.pop_back();
        }
        // 最後に進んだのが文字かどうか。エスケープシーケンスは、次の文字と合わせて置き換える
        bool oldCharacter = !stateful;
        bool newCharacter = !stateful;
        for (;;) {
            while (k + 1 < m_changes.size()
                   && (i > m_changes[k + 1].oldBegin || j > m_changes[k + 1].newBegin)) {
                ++k;
            }
            const Change &change = m_changes[k];
            const auto oldRest
                = static_cast<std::int64_t>(i) - static_cast<std::int64_t>(change.oldEnd);
            const auto newRest
                = static_cast<std::int64_t>(j) - static_cast<std::int64_t>(change.newEnd);
            if (oldRest >= 0 && oldRest == newRest
                && ((oldCharacter && newCharacter && oldState == newState) || i == before.size())) {
                break;
            }
            if (oldRest < newRest) {
                const Character c = characterIn(before, i, oldState);
                oldCharacter = !c.escape;
                i += c.length;
                offset += static_cast<TextOffset>(c.text.size());
            } else {
                const Character c = characterIn(after, j, newState);
                newCharacter = !c.escape;
                if (c.text.empty() && !c.escape) {
                    invalidAt = j;
                    return std::nullopt;
                }
                j += c.length;
                edit.text += c.text;
            }
        }
        edit.length = offset - edit.offset;
        edit.bytes.bytes = after.substr(newBegin, j - newBegin);
        edit.bytes.endState = newState;
        if (stateful) {
            // 文字ごとには正しくても、エスケープシーケンスの並びが不正なことがある
            int state = edit.bytes.startState;
            const std::size_t valid
                = decode(edit.bytes.bytes, std::numeric_limits<std::size_t>::max(), text, state);
            if (valid != edit.bytes.bytes.size()) {
                invalidAt = newBegin + valid;
                return std::nullopt;
            }
        }
        const bool hasText = edit.length > 0 || !edit.text.empty();
        lastAdded = hasText && before.substr(oldBegin, i - oldBegin) != edit.bytes.bytes;
        if (stateful) {
            last = edit;
            hasLast = true;
            lastOldBegin = oldBegin;
            lastNewBegin = newBegin;
        }
        if (lastAdded)
            edits.push_back(std::move(edit));
    }
    return edits;
}

TextOffset HexDocument::textOffset(std::size_t position) const
{
    std::string text;
    int state = m_startState;
    decode(std::string_view(m_bytes).substr(0, position), std::numeric_limits<std::size_t>::max(),
           text, state);
    return static_cast<TextOffset>(text.size());
}

std::size_t HexDocument::byteOffset(TextOffset offset) const
{
    std::string text;
    int state = m_startState;
    return offset > 0 ? decode(m_bytes, static_cast<std::size_t>(offset), text, state) : 0;
}

TextOffset HexDocument::boundaryOffset(std::size_t position, bool roundUp) const
{
    const std::size_t start = characterStart(position);
    if (roundUp && start < position)
        position = std::min(start + characterAt(start).length, m_bytes.size());
    return textOffset(position);
}
