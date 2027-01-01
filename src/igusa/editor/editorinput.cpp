// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/editor/editorinput.h>

#include <igusado/igusa/common/qtstring.h>
#include <igusado/igusa/editor/texteditorengine.h>

#include <QApplication>
#include <QClipboard>
#include <QInputMethod>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QStyleHints>
#include <QTextCharFormat>

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <utility>

namespace igusado::igusa {

namespace {

struct MoveKey
{
    QKeySequence::StandardKey key;
    CaretMove move;
    bool extend;
};

constexpr MoveKey moveKeys[] = {
    {QKeySequence::MoveToNextChar, CaretMove::Right, false},
    {QKeySequence::MoveToPreviousChar, CaretMove::Left, false},
    {QKeySequence::MoveToNextWord, CaretMove::NextWord, false},
    {QKeySequence::MoveToPreviousWord, CaretMove::PreviousWord, false},
    {QKeySequence::MoveToNextLine, CaretMove::Down, false},
    {QKeySequence::MoveToPreviousLine, CaretMove::Up, false},
    {QKeySequence::MoveToNextPage, CaretMove::PageDown, false},
    {QKeySequence::MoveToPreviousPage, CaretMove::PageUp, false},
    {QKeySequence::MoveToStartOfLine, CaretMove::RowStart, false},
    {QKeySequence::MoveToEndOfLine, CaretMove::RowEnd, false},
    {QKeySequence::MoveToStartOfDocument, CaretMove::DocumentStart, false},
    {QKeySequence::MoveToEndOfDocument, CaretMove::DocumentEnd, false},
    {QKeySequence::SelectNextChar, CaretMove::Right, true},
    {QKeySequence::SelectPreviousChar, CaretMove::Left, true},
    {QKeySequence::SelectNextWord, CaretMove::NextWord, true},
    {QKeySequence::SelectPreviousWord, CaretMove::PreviousWord, true},
    {QKeySequence::SelectNextLine, CaretMove::Down, true},
    {QKeySequence::SelectPreviousLine, CaretMove::Up, true},
    {QKeySequence::SelectNextPage, CaretMove::PageDown, true},
    {QKeySequence::SelectPreviousPage, CaretMove::PageUp, true},
    {QKeySequence::SelectStartOfLine, CaretMove::RowStart, true},
    {QKeySequence::SelectEndOfLine, CaretMove::RowEnd, true},
    {QKeySequence::SelectStartOfDocument, CaretMove::DocumentStart, true},
    {QKeySequence::SelectEndOfDocument, CaretMove::DocumentEnd, true},
};

// 文字として入力するキーかどうか
bool isTextInput(const QKeyEvent &event)
{
    const QString text = event.text();
    if (text.isEmpty() || !text.isValidUtf16())
        return false;
    const char16_t c = text.front().unicode();
    if (c < 0x20 || c == 0x7F)
        return false;
    const auto modifiers = event.modifiers();
    const bool ctrl = modifiers & Qt::ControlModifier;
#ifdef Q_OS_MACOS
    return !ctrl && !(modifiers & Qt::MetaModifier); // Option は文字入力に使う
#else
    // Ctrl と Alt の両方は AltGr による文字入力
    const bool alt = modifiers & Qt::AltModifier;
    return ctrl == alt && !(modifiers & Qt::MetaModifier);
#endif
}

bool isEnter(const QKeyEvent &event)
{
    return (event.key() == Qt::Key_Return || event.key() == Qt::Key_Enter)
        && !(event.modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier));
}

bool isTab(const QKeyEvent &event)
{
    return event.key() == Qt::Key_Tab && event.modifiers() == Qt::NoModifier;
}

// Shift+Tab。環境によって、どちらのキーとして届くかが違う
bool isBacktab(const QKeyEvent &event)
{
    return (event.key() == Qt::Key_Backtab || event.key() == Qt::Key_Tab)
        && event.modifiers() == Qt::ShiftModifier;
}

bool isPlainKey(const QKeyEvent &event, int key)
{
    return event.key() == key
        && !(event.modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier));
}

} // namespace

EditorInput::EditorInput(TextEditorEngine &editor)
    : m_editor(editor)
{
    m_scrollTimer.setInterval(50);
    connect(&m_scrollTimer, &QTimer::timeout, this, [this] { drag(m_position); });
}

bool EditorInput::wantsKey(const QKeyEvent &event) const
{
    for (const MoveKey &entry : moveKeys) {
        if (event.matches(entry.key))
            return true;
    }
    for (const auto key : {QKeySequence::Undo, QKeySequence::Redo, QKeySequence::Cut,
                           QKeySequence::Copy, QKeySequence::Paste, QKeySequence::SelectAll,
                           QKeySequence::Delete, QKeySequence::DeleteStartOfWord,
                           QKeySequence::DeleteEndOfWord}) {
        if (event.matches(key))
            return true;
    }
    return isTextInput(event) || isEnter(event) || isPlainKey(event, Qt::Key_Backspace)
        || isTab(event) || (isBacktab(event) && m_editor.isMultiLineSelection());
}

// 変換の途中で破棄されても、文書の履歴はほかのエディタで使われることがある
EditorInput::~EditorInput()
{
    if (m_composing)
        m_editor.history().endGroup();
}

bool EditorInput::keyPress(QKeyEvent &event)
{
    for (const MoveKey &entry : moveKeys) {
        if (event.matches(entry.key)) {
            m_editor.moveCaret(entry.move, entry.extend);
            return true;
        }
    }
    const std::pair<QKeySequence::StandardKey, void (TextEditorEngine::*)()> commands[] = {
        {QKeySequence::Undo, &TextEditorEngine::undo},
        {QKeySequence::Redo, &TextEditorEngine::redo},
        {QKeySequence::Cut, &TextEditorEngine::cut},
        {QKeySequence::Copy, &TextEditorEngine::copy},
        {QKeySequence::Paste, &TextEditorEngine::paste},
        {QKeySequence::SelectAll, &TextEditorEngine::selectAll},
    };
    for (const auto &command : commands) {
        if (event.matches(command.first)) {
            (m_editor.*command.second)();
            return true;
        }
    }
    if (event.matches(QKeySequence::DeleteStartOfWord))
        m_editor.deleteText(CaretMove::PreviousWord);
    else if (event.matches(QKeySequence::DeleteEndOfWord))
        m_editor.deleteText(CaretMove::NextWord);
    else if (event.matches(QKeySequence::Delete))
        m_editor.deleteText(CaretMove::Right);
    else if (isPlainKey(event, Qt::Key_Backspace))
        m_editor.deleteText(CaretMove::Left);
    else if (isEnter(event))
        m_editor.insertLineBreak();
    else if (isTab(event) && m_editor.isMultiLineSelection())
        m_editor.indent();
    else if (isTab(event))
        m_editor.insertTab();
    else if (isBacktab(event) && m_editor.isMultiLineSelection())
        m_editor.unindent();
    else if (isTextInput(event))
        m_editor.insertText(event.text().toStdString(), EditKind::Typing);
    else
        return false;
    return true;
}

TextRange EditorInput::unitAt(TextOffset offset) const
{
    const ITextReader &reader = m_editor.buffer();
    if (m_unit == Unit::Word)
        return wordAt(reader, offset);
    if (m_unit == Unit::Line) {
        const std::int64_t line = reader.lineAt(offset);
        const bool last = line + 1 >= reader.lineCount();
        return {reader.lineStart(line), last ? reader.size() : reader.lineStart(line + 1)};
    }
    return {offset, offset};
}

void EditorInput::beginDrag(QPointF position, Unit unit, bool extend)
{
    m_dragging = true;
    m_onLineNumbers = false;
    m_unit = unit;
    if (extend) {
        const TextOffset anchor = m_editor.selection().anchor;
        m_origin = {anchor, anchor};
    } else {
        m_origin = unitAt(m_editor.hitTest(position).offset);
    }
    drag(position);
}

void EditorInput::beginLineDrag(QPointF position, bool extend)
{
    m_dragging = true;
    m_onLineNumbers = true;
    m_unit = Unit::Line;
    const ITextReader &reader = m_editor.buffer();
    std::int64_t line = reader.lineAt(m_editor.hitTest(position).offset);
    if (extend) {
        const TextSelection s = m_editor.selection();
        const std::int64_t first = reader.lineAt(std::min(s.anchor, s.caret));
        const TextOffset end = std::max(s.anchor, s.caret);
        std::int64_t last = reader.lineAt(end);
        // 行頭で終わる選択範囲は、その行を含まない
        if (last > first && end == reader.lineStart(last))
            --last;
        const std::int64_t before = std::abs(line - first);
        const std::int64_t after = std::abs(last - line);
        // 同じ距離なら、選択を始めた側
        const bool fromFirst = before == after ? s.anchor <= s.caret : before > after;
        line = fromFirst ? first : last;
    }
    m_origin = unitAt(reader.lineStart(line));
    drag(position);
}

void EditorInput::drag(QPointF position)
{
    m_position = position;
    const QRectF area = m_editor.textRect();
    const auto outside = [](double value, double low, double high) {
        return value < low ? value - low : value > high ? value - high : 0.0;
    };
    // 行番号の欄は、いつもテキストの左の外側にある
    const double dx = m_onLineNumbers ? 0 : outside(position.x(), area.left(), area.right());
    const double dy = outside(position.y(), area.top(), area.bottom());
    // クリックしただけのときに動かないよう、ドラッグ中のタイマーでだけスクロールする
    if (m_scrollTimer.isActive() && (dx != 0 || dy != 0))
        m_editor.scrollTo(m_editor.scrollX() + dx, m_editor.scrollY() + dy);

    const QPointF inside(std::clamp(position.x(), area.left(), std::max(area.left(), area.right())),
                         std::clamp(position.y(), area.top(), std::max(area.top(), area.bottom())));
    const TextHit hit = m_editor.hitTest(inside);
    const TextRange unit = unitAt(hit.offset);
    if (unit.start < m_origin.start)
        m_editor.setSelection({m_origin.end, unit.start}, hit.atRowEnd);
    else
        m_editor.setSelection({m_origin.start, std::max(unit.end, m_origin.end)}, hit.atRowEnd);
}

void EditorInput::mousePress(QMouseEvent &event)
{
    // 変換中の文字は確定する
    if (m_composing)
        QGuiApplication::inputMethod()->commit();
    if (event.button() == Qt::MiddleButton) {
        // X11 の選択範囲の貼り付け
        const QClipboard *clipboard = QGuiApplication::clipboard();
        if (clipboard->supportsSelection()) {
            const TextHit hit = m_editor.hitTest(event.position());
            m_editor.setSelection({hit.offset, hit.offset}, hit.atRowEnd);
            m_editor.insertText(clipboard->text(QClipboard::Selection).toStdString());
        }
        return;
    }
    if (event.button() != Qt::LeftButton)
        return;
    const bool triple = m_doubleClickTime >= 0
        && static_cast<qint64>(event.timestamp()) - m_doubleClickTime
            < QGuiApplication::styleHints()->mouseDoubleClickInterval()
        && (event.position() - m_doubleClickPosition).manhattanLength()
            < QApplication::startDragDistance();
    m_doubleClickTime = -1;
    const bool extend = event.modifiers() & Qt::ShiftModifier;
    if (event.position().x() < m_editor.textRect().left())
        beginLineDrag(event.position(), extend);
    else
        beginDrag(event.position(), triple ? Unit::Line : Unit::Character, extend);
}

void EditorInput::mouseDoubleClick(QMouseEvent &event)
{
    if (event.button() != Qt::LeftButton)
        return;
    // 行番号の欄では、続けて押しても1回ずつのクリックと同じにする
    if (event.position().x() < m_editor.textRect().left()) {
        beginLineDrag(event.position(), event.modifiers() & Qt::ShiftModifier);
        return;
    }
    m_doubleClickTime = static_cast<qint64>(event.timestamp());
    m_doubleClickPosition = event.position();
    beginDrag(event.position(), Unit::Word, false);
}

void EditorInput::mouseMove(QMouseEvent &event)
{
    if (!m_dragging) {
        const bool overText = event.position().x() >= m_editor.textRect().left();
        m_editor.setCursor(overText ? Qt::IBeamCursor : Qt::ArrowCursor);
        return;
    }
    if (!m_scrollTimer.isActive())
        m_scrollTimer.start();
    m_position = event.position();
    const QRectF area = m_editor.textRect();
    if (area.contains(m_position)
        || (m_onLineNumbers && m_position.y() >= area.top() && m_position.y() <= area.bottom())) {
        drag(m_position);
    }
}

void EditorInput::mouseRelease(QMouseEvent &event)
{
    if (event.button() != Qt::LeftButton || !m_dragging)
        return;
    m_dragging = false;
    m_scrollTimer.stop();
    QClipboard *clipboard = QGuiApplication::clipboard();
    if (clipboard->supportsSelection()) {
        const QString text = m_editor.selectedText();
        if (!text.isEmpty())
            clipboard->setText(text, QClipboard::Selection);
    }
}

void EditorInput::inputMethod(QInputMethodEvent &event)
{
    if (m_editor.isReadOnly()) {
        event.ignore();
        return;
    }
    const QString preedit = event.preeditString();
    const QString commit = event.commitString();
    EditHistory &history = m_editor.history();

    // 変換を始めてから確定するまでの編集を、1回の Undo にまとめる
    if (!preedit.isEmpty() && !m_composing) {
        m_composing = true;
        m_editor.makeCurrent();
        history.beginGroup();
        const TextSelection selection = m_editor.selection();
        m_compositionDeleted = selection.anchor != selection.caret;
        if (m_compositionDeleted)
            m_editor.insertText({});
    }

    if (!commit.isEmpty() || event.replacementLength() > 0) {
        m_editor.setComposition({});
        if (event.replacementLength() > 0) {
            // 位置はカーソルからの UTF-16 の長さで渡される
            const ITextReader &reader = m_editor.buffer();
            const TextOffset caret = m_editor.selection().caret;
            const auto move = [&reader](TextOffset from, int units) {
                TextOffset offset = from;
                while (units > 0 && offset < reader.size()) {
                    TextOffset next = offset + 1;
                    while (!reader.isCharBoundary(next))
                        ++next;
                    units -= next - offset == 4 ? 2 : 1;
                    offset = next;
                }
                while (units < 0 && offset > 0) {
                    TextOffset next = offset - 1;
                    while (!reader.isCharBoundary(next))
                        --next;
                    units += offset - next == 4 ? 2 : 1;
                    offset = next;
                }
                return offset;
            };
            const TextOffset start = move(caret, event.replacementStart());
            m_editor.setSelection({start, move(start, event.replacementLength())});
        }
        m_editor.insertText(commit.toStdString());
        m_compositionDeleted = false; // 確定したので、消した選択範囲は戻さない
    }

    if (m_composing && preedit.isEmpty()) {
        m_composing = false;
        m_editor.setComposition({});
        history.endGroup();
        if (m_compositionDeleted)
            m_editor.undo(); // 取り消されたので、選択範囲を元に戻す
        m_compositionDeleted = false;
    } else if (m_composing) {
        const auto toBytes = [&preedit](qsizetype position) {
            return preedit.left(position).toUtf8().size();
        };
        Composition composition;
        composition.text = preedit.toStdString();
        composition.caret = composition.text.size();
        for (const QInputMethodEvent::Attribute &attribute : event.attributes()) {
            if (attribute.type == QInputMethodEvent::Cursor) {
                composition.caret = static_cast<std::size_t>(toBytes(attribute.start));
                composition.caretVisible = attribute.length != 0;
            } else if (attribute.type == QInputMethodEvent::TextFormat) {
                const QTextCharFormat format
                    = qvariant_cast<QTextFormat>(attribute.value).toCharFormat();
                const int first = std::min(attribute.start, attribute.start + attribute.length);
                const int last = std::max(attribute.start, attribute.start + attribute.length);
                CompositionSegment segment;
                segment.begin = static_cast<std::size_t>(toBytes(std::max(0, first)));
                segment.end = static_cast<std::size_t>(toBytes(std::max(0, last)));
                if (format.foreground().style() != Qt::NoBrush)
                    segment.textColor = format.foreground().color();
                if (format.background().style() != Qt::NoBrush)
                    segment.backgroundColor = format.background().color();
                if (segment.begin < segment.end)
                    composition.segments.push_back(segment);
            }
        }
        m_editor.setComposition(std::move(composition));
    }
    event.accept();
}

} // namespace igusado::igusa
