// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/buffer/edithistory.h>
#include <igusado/igusa/buffer/itextbuffer.h>
#include <igusado/igusa/decoration/itextdecorations.h>
#include <igusado/igusa/io/itextio.h>

#include <QObject>

#include <functional>
#include <memory>
#include <vector>

namespace igusado::igusa {

class TextEditorEngine;

/// A document shown in editors: the text, the undo and redo history, and the decorations.
///
/// Several editors can show one document at the same time. Pass the result of
/// TextEditorEngine::document() to the constructor of another editor. Each editor has its own
/// caret, scroll position, wrapping and so on. The document lives as long as an editor shows it.
/// Use all of them on the same thread.
class TextDocument final : public QObject
{
    Q_OBJECT

public:
    explicit TextDocument(std::unique_ptr<ITextBuffer> buffer);
    ~TextDocument() override;

    ITextBuffer &buffer() { return *m_buffer; }
    const ITextBuffer &buffer() const { return *m_buffer; }
    EditHistory &history() { return m_history; }
    const EditHistory &history() const { return m_history; }
    ITextDecorations &decorations() { return *m_decorations; }
    const ITextDecorations &decorations() const { return *m_decorations; }

    /// The line break for new input.
    LineEnding lineEnding() const { return m_lineEnding; }
    void setLineEnding(LineEnding ending) { m_lineEnding = ending; }

    /// The editors that show the document, in the order they were created.
    const std::vector<TextEditorEngine *> &views() const { return m_views; }

private:
    friend class TextEditorEngine;

    void addView(TextEditorEngine &view);
    void removeView(TextEditorEngine &view);
    // The selection in the history belongs to currentView(). This switches to the editor that
    // will make edits.
    void setCurrentView(TextEditorEngine &view);
    const TextEditorEngine *currentView() const { return m_current; }
    void setDecorations(std::unique_ptr<ITextDecorations> decorations);

    void textChanged(const TextChange &change);
    // Shows the edits on the screen in every editor
    void finishEdits();
    // Editors may be added or removed during the calls
    void forEachView(const std::function<void(TextEditorEngine &)> &function);

    std::unique_ptr<ITextBuffer> m_buffer;
    EditHistory m_history; // The first to be notified by the buffer
    std::unique_ptr<ITextDecorations> m_decorations;
    ITextBuffer::ListenerId m_listener = 0;
    LineEnding m_lineEnding = nativeLineEnding();
    std::vector<TextEditorEngine *> m_views;
    TextEditorEngine *m_current = nullptr;
    bool m_finishScheduled = false;
};

} // namespace igusado::igusa
