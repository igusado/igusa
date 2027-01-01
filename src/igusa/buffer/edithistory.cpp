// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/buffer/edithistory.h>

#include <utility>

namespace igusado::igusa {

namespace {

bool isSpace(char c)
{
    return c == ' ' || c == '\t';
}

bool hasLineBreak(const std::string &text)
{
    return text.find_first_of("\r\n") != std::string::npos;
}

} // namespace

EditHistory::EditHistory(ITextBuffer &buffer)
    : m_buffer(buffer)
{
    m_listener = m_buffer.addChangeListener([this](const TextChange &) {
        if (m_applying)
            return;
        // 履歴の位置が合わなくなるので使えない
        clear();
        m_savedPosition.reset();
        m_selection = {};
    });
}

EditHistory::~EditHistory()
{
    m_buffer.removeChangeListener(m_listener);
}

EditResult EditHistory::edit(TextOffset offset, std::int64_t length, std::string_view text,
                             const EncodedText &bytes, EditKind kind)
{
    // 範囲の検査はバッファが行う。text() は範囲外を丸めるので、先に読んでも安全
    Edit edit{offset, length > 0 ? m_buffer.text(offset, length) : std::string(),
              std::string(text), {}, bytes, {}, {}};
    if (!edit.removed.empty())
        edit.removedBytes = m_buffer.nonstandardBytes(offset, length);
    if (m_decorations && length > 0)
        edit.removedAttributes = m_decorations->attributes({offset, offset + length});
    m_applying = true;
    const EditResult result = bytes.empty()
        ? m_buffer.replace(offset, length, text)
        : m_buffer.replaceEncoded(offset, length, text, bytes);
    m_applying = false;
    if (result != EditResult::Ok || (edit.removed.empty() && edit.inserted.empty()))
        return result;

    const TextSelection before = m_selection;
    const TextOffset caret = offset + static_cast<TextOffset>(edit.inserted.size());
    m_selection = {caret, caret};

    // 新しい編集をしたら Redo はできなくなる
    m_steps.resize(m_position);
    if (m_savedPosition && *m_savedPosition > m_position)
        m_savedPosition.reset();

    if (m_groupDepth > 0 && m_groupHasStep) {
        m_steps.back().edits.push_back(std::move(edit));
    } else if (m_groupDepth > 0 || !mergeIntoLast(edit, kind)) {
        Step step;
        step.edits.push_back(std::move(edit));
        step.before = before;
        step.kind = m_groupDepth > 0 ? EditKind::Other : kind;
        m_steps.push_back(std::move(step));
        m_position = m_steps.size();
        m_groupHasStep = m_groupDepth > 0;
    }
    m_steps.back().after = m_selection;
    m_canMerge = m_groupDepth == 0;
    return EditResult::Ok;
}

bool EditHistory::mergeIntoLast(const Edit &edit, EditKind kind)
{
    if (!m_canMerge || kind == EditKind::Other || m_steps.empty() || m_steps.back().kind != kind
        || m_savedPosition == m_position) {
        return false;
    }
    Edit &last = m_steps.back().edits.back();
    if (!last.insertedBytes.empty())
        return false;
    // 消した部分のバイト列をつなげる。片方だけにあるときは、もう片方のテキストも合わせて持つ
    const auto joinBytes = [](const EncodedText &first, const std::string &firstText,
                              const EncodedText &second, const std::string &secondText) {
        EncodedText joined = first;
        if (first.empty() && second.empty())
            return joined;
        if (first.empty())
            joined.append({firstText, 0, 0, false});
        if (second.empty())
            joined.append({secondText, 0, 0, false});
        for (const EncodedPart &part : second.parts)
            joined.append(part);
        return joined;
    };
    switch (kind) {
    case EditKind::Typing:
        if (!edit.removed.empty() || last.inserted.empty()
            || edit.offset != last.offset + static_cast<TextOffset>(last.inserted.size())
            || hasLineBreak(edit.inserted) || hasLineBreak(last.inserted)
            || (isSpace(last.inserted.back()) && !isSpace(edit.inserted.front()))) {
            return false;
        }
        last.inserted += edit.inserted;
        return true;
    case EditKind::Backspace:
        if (!edit.inserted.empty() || !last.inserted.empty()
            || edit.offset + static_cast<TextOffset>(edit.removed.size()) != last.offset) {
            return false;
        }
        last.removedBytes
            = joinBytes(edit.removedBytes, edit.removed, last.removedBytes, last.removed);
        {
            TextAttributes joined = edit.removedAttributes;
            joined.append(last.removedAttributes, static_cast<TextOffset>(edit.removed.size()));
            last.removedAttributes = std::move(joined);
        }
        last.removed.insert(0, edit.removed);
        last.offset = edit.offset;
        return true;
    case EditKind::DeleteForward:
        if (!edit.inserted.empty() || !last.inserted.empty() || edit.offset != last.offset)
            return false;
        last.removedBytes
            = joinBytes(last.removedBytes, last.removed, edit.removedBytes, edit.removed);
        last.removedAttributes.append(edit.removedAttributes,
                                      static_cast<TextOffset>(last.removed.size()));
        last.removed += edit.removed;
        return true;
    case EditKind::Other:
        break;
    }
    return false;
}

void EditHistory::beginGroup()
{
    if (m_groupDepth++ == 0)
        m_groupHasStep = false;
}

void EditHistory::endGroup()
{
    if (m_groupDepth > 0 && --m_groupDepth == 0) {
        m_groupHasStep = false;
        m_canMerge = false;
    }
}

void EditHistory::apply(TextOffset offset, const std::string &from, TextAttributes &fromAttributes,
                        const std::string &to, const EncodedText &toBytes,
                        const TextAttributes &toAttributes)
{
    const auto fromLength = static_cast<std::int64_t>(from.size());
    if (m_decorations && fromLength > 0)
        fromAttributes = m_decorations->attributes({offset, offset + fromLength});
    m_applying = true;
    if (toBytes.empty())
        m_buffer.replace(offset, fromLength, to);
    else
        m_buffer.replaceEncoded(offset, fromLength, to, toBytes);
    m_applying = false;
    if (m_decorations && !to.empty()) {
        m_decorations->setAttributes({offset, offset + static_cast<TextOffset>(to.size())},
                                     toAttributes);
    }
}

std::optional<TextSelection> EditHistory::undo()
{
    if (!canUndo())
        return std::nullopt;
    Step &step = m_steps[--m_position];
    m_restoring = step.edits.size() > 1;
    for (auto edit = step.edits.rbegin(); edit != step.edits.rend(); ++edit) {
        apply(edit->offset, edit->inserted, edit->insertedAttributes, edit->removed,
              edit->removedBytes, edit->removedAttributes);
    }
    m_restoring = false;
    m_canMerge = false;
    m_selection = step.before;
    return m_selection;
}

std::optional<TextSelection> EditHistory::redo()
{
    if (!canRedo())
        return std::nullopt;
    Step &step = m_steps[m_position++];
    m_restoring = step.edits.size() > 1;
    for (Edit &edit : step.edits) {
        apply(edit.offset, edit.removed, edit.removedAttributes, edit.inserted,
              edit.insertedBytes, edit.insertedAttributes);
    }
    m_restoring = false;
    m_canMerge = false;
    m_selection = step.after;
    return m_selection;
}

void EditHistory::clear()
{
    const bool modified = isModified();
    m_steps.clear();
    m_position = 0;
    m_savedPosition = modified ? std::nullopt : std::optional<std::size_t>(0);
    m_groupHasStep = false;
    m_canMerge = false;
}

void EditHistory::setSelection(TextSelection selection)
{
    if (selection != m_selection)
        m_canMerge = false;
    m_selection = selection;
}

void EditHistory::markSaved()
{
    m_savedPosition = m_position;
}

} // namespace igusado::igusa
