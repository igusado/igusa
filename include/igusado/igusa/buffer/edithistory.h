// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/buffer/itextbuffer.h>
#include <igusado/igusa/decoration/itextdecorations.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace igusado::igusa {

/// A selection. anchor is where it started and caret is where the caret is. Nothing is selected
/// if they are equal.
struct TextSelection
{
    TextOffset anchor = 0;
    TextOffset caret = 0;

    bool operator==(const TextSelection &other) const
    {
        return anchor == other.anchor && caret == other.caret;
    }
    bool operator!=(const TextSelection &other) const { return !(*this == other); }
};

/// The kind of an edit. Consecutive edits of the same kind become one undo step, except for
/// Other.
enum class EditKind {
    Other,
    /// Typed characters. A new step starts at a line break, and at a word that follows a space.
    Typing,
    Backspace,
    DeleteForward,
};

/// The undo and redo history. Make every edit through this class.
///
/// If the buffer changes in another way, for example when a file is loaded, the history is
/// cleared. Use it on the thread of the buffer, and destroy it before the buffer.
class EditHistory
{
public:
    explicit EditHistory(ITextBuffer &buffer);
    ~EditHistory();
    EditHistory(const EditHistory &) = delete;
    EditHistory &operator=(const EditHistory &) = delete;

    /// Once set, undo and redo also restore the styles and objects of removed text.
    void setDecorations(ITextDecorations *decorations) { m_decorations = decorations; }

    EditResult replace(TextOffset offset, std::int64_t length, std::string_view text,
                       EditKind kind = EditKind::Other)
    {
        return edit(offset, length, text, {}, kind);
    }
    /// Holds text as bytes, in the encoding of the buffer. See ITextBuffer::replaceEncoded().
    EditResult replaceEncoded(TextOffset offset, std::int64_t length, std::string_view text,
                              const EncodedText &bytes)
    {
        return edit(offset, length, text, bytes, EditKind::Other);
    }

    /// Edits from beginGroup() to endGroup() become one undo step. Groups can be nested.
    /// EditGroup calls both.
    void beginGroup();
    void endGroup();

    /// Whether more edits are about to follow: inside a group, or while undoing or redoing
    /// several edits. Used to avoid updating the screen for every edit.
    bool isBatching() const { return m_groupDepth > 0 || m_restoring; }
    /// Whether the buffer is being changed. true inside a change notification.
    bool isApplying() const { return m_applying; }

    bool canUndo() const { return m_groupDepth == 0 && m_position > 0; }
    bool canRedo() const { return m_groupDepth == 0 && m_position < m_steps.size(); }
    /// Returns the selection to restore, or nullopt if there is nothing to undo.
    std::optional<TextSelection> undo();
    /// Returns the selection to restore, or nullopt if there is nothing to redo.
    std::optional<TextSelection> redo();
    void clear();

    /// The selection of the editor that makes the edits. An edit moves it to the end of the
    /// inserted text. Setting it, as when the caret moves, keeps later edits from being merged
    /// with earlier ones.
    TextSelection selection() const { return m_selection; }
    void setSelection(TextSelection selection);

    /// Marks the current state as saved.
    void markSaved();
    bool isModified() const { return m_savedPosition != m_position; }

private:
    struct Edit
    {
        TextOffset offset = 0;
        std::string removed;
        std::string inserted;
        // The bytes in the encoding of the buffer, when converting the text again would not give
        // the original
        EncodedText removedBytes;
        EncodedText insertedBytes;
        TextAttributes removedAttributes;
        TextAttributes insertedAttributes; // Stored when the edit is undone
    };
    struct Step
    {
        std::vector<Edit> edits;
        TextSelection before;
        TextSelection after;
        EditKind kind = EditKind::Other;
    };

    EditResult edit(TextOffset offset, std::int64_t length, std::string_view text,
                    const EncodedText &bytes, EditKind kind);
    bool mergeIntoLast(const Edit &edit, EditKind kind);
    // Replaces from with to. Stores what is attached to from, and restores what was attached to
    // to
    void apply(TextOffset offset, const std::string &from, TextAttributes &fromAttributes,
               const std::string &to, const EncodedText &toBytes,
               const TextAttributes &toAttributes);

    ITextBuffer &m_buffer;
    ITextDecorations *m_decorations = nullptr;
    ITextBuffer::ListenerId m_listener = 0;
    std::vector<Step> m_steps;
    // Edits before this can be undone, and those from here on can be redone
    std::size_t m_position = 0;
    // nullopt if the saved state can no longer be reached
    std::optional<std::size_t> m_savedPosition = 0;
    TextSelection m_selection;
    int m_groupDepth = 0;
    bool m_groupHasStep = false;
    bool m_canMerge = false;
    bool m_applying = false;
    bool m_restoring = false;
};

/// Makes the edits within a scope one undo step.
class EditGroup
{
public:
    explicit EditGroup(EditHistory &history) : m_history(history) { m_history.beginGroup(); }
    ~EditGroup() { m_history.endGroup(); }
    EditGroup(const EditGroup &) = delete;
    EditGroup &operator=(const EditGroup &) = delete;

private:
    EditHistory &m_history;
};

} // namespace igusado::igusa
