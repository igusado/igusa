// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/common/textnavigation.h>

#include <QObject>
#include <QPointF>
#include <QTimer>

class QInputMethodEvent;
class QKeyEvent;
class QMouseEvent;

namespace igusado::igusa {

class TextEditorEngine;

/// Turns input from the keyboard, the mouse and an input method into operations of the editor. To
/// change them, derive a class and set it with TextEditorEngine::setInputHandler().
class EditorInput : public QObject
{
    Q_OBJECT

public:
    explicit EditorInput(TextEditorEngine &editor);
    ~EditorInput() override;

    /// Returns true if the key was handled.
    virtual bool keyPress(QKeyEvent &event);
    /// Whether the editor handles the key before shortcuts such as those of menus.
    virtual bool wantsKey(const QKeyEvent &event) const;

    virtual void mousePress(QMouseEvent &event);
    virtual void mouseMove(QMouseEvent &event);
    virtual void mouseRelease(QMouseEvent &event);
    virtual void mouseDoubleClick(QMouseEvent &event);

    virtual void inputMethod(QInputMethodEvent &event);

protected:
    TextEditorEngine &editor() const { return m_editor; }

private:
    enum class Unit { Character, Word, Line };

    TextRange unitAt(TextOffset offset) const;
    void beginDrag(QPointF position, Unit unit, bool extend);
    // Selects whole lines from the one at position. If extend, from the selected line that is the
    // farthest from it
    void beginLineDrag(QPointF position, bool extend);
    void drag(QPointF position);

    TextEditorEngine &m_editor;

    bool m_dragging = false;
    Unit m_unit = Unit::Character;
    bool m_onLineNumbers = false; // The drag started on the line numbers
    TextRange m_origin; // The character, word or line where the drag started
    QPointF m_position;
    QTimer m_scrollTimer; // Scrolls while dragging outside the view
    qint64 m_doubleClickTime = -1; // For detecting a triple click
    QPointF m_doubleClickPosition;

    bool m_composing = false;
    bool m_compositionDeleted = false; // The selection was removed when composing started
};

} // namespace igusado::igusa
