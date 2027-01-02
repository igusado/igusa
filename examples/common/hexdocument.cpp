// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "common/hexdocument.h"

#include <algorithm>
#include <limits>
#include <utility>

using namespace igusado::igusa;

namespace {

constexpr std::size_t unlimited = std::numeric_limits<std::size_t>::max();

} // namespace

HexDocument::HexDocument(const TextEncoding &encoding, TextEncoding::Range range)
    : m_address(range.address)
    , m_original(range.bytes)
    , m_bytes(std::move(range.bytes))
    , m_encoding(encoding)
    , m_startState(range.startState)
{
}

std::optional<HexDocument> HexDocument::fromText(const ITextReader &reader,
                                                 const std::string &encoding, TextOffset offset,
                                                 std::int64_t length)
{
    const std::optional<TextEncoding> found = TextEncoding::find(encoding);
    if (!found)
        return std::nullopt;
    std::optional<TextEncoding::Range> range = found->encode(reader, offset, length);
    if (!range)
        return std::nullopt;
    return HexDocument(*found, std::move(*range));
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

HexDocument::Character HexDocument::characterAt(std::size_t position) const
{
    int state = isStateful() ? locate(position).state : 0;
    return m_encoding.characterAt(m_bytes, position, state);
}

HexDocument::Place HexDocument::locate(std::size_t position) const
{
    constexpr std::size_t interval = 4096;
    if (m_places.empty())
        m_places.push_back({0, m_startState});
    while (isStateful() && m_places.back().position + interval <= position) {
        Place next = m_places.back();
        next.position = m_encoding.characterStart(m_bytes, next.position + interval,
                                                  next.position, next.state);
        m_places.push_back(next);
    }
    const auto from = std::upper_bound(
        m_places.begin(), m_places.end(), position,
        [](std::size_t p, const Place &place) { return p < place.position; });
    Place place = *std::prev(from);
    place.position = m_encoding.characterStart(m_bytes, position, place.position, place.state);
    return place;
}

std::size_t HexDocument::characterStart(std::size_t position) const
{
    return locate(std::min(position, m_bytes.size())).position;
}

std::optional<HexDocument::Replacement> HexDocument::replacement(std::size_t begin, std::size_t end,
                                                                 std::string_view text) const
{
    std::optional<EncodedPart> encoded = m_encoding.encode(text);
    if (!encoded)
        return std::nullopt;
    Replacement result{begin, end, {}};
    if (!isStateful() || text.empty()) {
        result.bytes = std::move(encoded->bytes);
        return result;
    }
    const auto escapeLength = [this](std::size_t position) {
        int ignored = 0;
        const Character c = m_encoding.characterAt(m_bytes, position, ignored);
        return c.escape ? c.length : 0;
    };
    // エスケープシーケンスが並ばないように、直前にあれば、その前に入れる
    int after = locate(end).state;
    for (std::size_t length = 3; length <= std::min<std::size_t>(4, begin); ++length) {
        const std::size_t at = begin - length;
        if (escapeLength(at) != length)
            continue;
        result.begin = at;
        if (begin == end)
            result.end = at;
        break;
    }
    if (result.end != end)
        after = locate(result.end).state;
    const int before = locate(result.begin).state;
    result.bytes = m_encoding.switchState(before, encoded->startState);
    result.bytes += encoded->bytes;
    if (escapeLength(result.end) == 0)
        result.bytes += m_encoding.switchState(encoded->endState, after);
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
        std::size_t same = m_encoding.decode(unchanged, unlimited, text, oldState);
        if (stateful) {
            // エスケープシーケンスだけの変更もあるので、直前の1文字も含める
            oldState = start;
            same = text.empty()
                ? 0
                : m_encoding.decode(unchanged, text.size() - 1, text, oldState);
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
                const Character c = m_encoding.characterAt(before, i, oldState);
                oldCharacter = !c.escape;
                i += c.length;
                offset += static_cast<TextOffset>(c.text.size());
            } else {
                const Character c = m_encoding.characterAt(after, j, newState);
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
                = m_encoding.decode(edit.bytes.bytes, unlimited, text, state);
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
    m_encoding.decode(std::string_view(m_bytes).substr(0, position), unlimited, text, state);
    return static_cast<TextOffset>(text.size());
}

std::size_t HexDocument::byteOffset(TextOffset offset) const
{
    if (offset <= 0)
        return 0;
    std::string text;
    int state = m_startState;
    return m_encoding.decode(m_bytes, static_cast<std::size_t>(offset), text, state);
}

TextOffset HexDocument::boundaryOffset(std::size_t position, bool roundUp) const
{
    const std::size_t start = characterStart(position);
    if (roundUp && start < position)
        position = std::min(start + characterAt(start).length, m_bytes.size());
    return textOffset(position);
}
