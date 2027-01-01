// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "common/hexview.h"

#include <igusado/igusa/common/qtstring.h>

#include <QApplication>
#include <QClipboard>
#include <QInputMethod>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>

#include <algorithm>
#include <cmath>
#include <utility>

using namespace igusado::igusa;

namespace {
QString hex(std::uint64_t value, int digits)
{
    return QStringLiteral("%1")
        .arg(static_cast<qulonglong>(value), digits, 16, QChar(u'0'))
        .toUpper();
}
} // namespace

HexView::HexView(HexDocument document, QWidget *parent)
    : QAbstractScrollArea(parent)
    , m_document(std::move(document))
{
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::StrongFocus);
    viewport()->setCursor(Qt::IBeamCursor);
    setTextFont(font());
    // ダイアログを閉じた後に IME が無効のままになるのを防ぐ (理由は TextEditorEngine の同じ処理を参照)
    connect(qGuiApp, &QGuiApplication::focusObjectChanged, this, [this](QObject *object) {
        if (object != this && QGuiApplication::focusObject() == this)
            QGuiApplication::inputMethod()->update(Qt::ImEnabled);
    });
}

void HexView::setDocument(HexDocument document)
{
    m_document = std::move(document);
    m_caret = std::min(m_caret, m_document.size());
    m_anchor = std::min(m_anchor, m_document.size());
    m_lowDigit = false;
    edited();
}

void HexView::setDecodesText(bool on)
{
    m_decodesText = on;
    updateInputMethod();
    viewport()->update();
    emit changed();
}

void HexView::setReadOnly(bool readOnly)
{
    m_readOnly = readOnly;
    m_lowDigit = false;
    updateInputMethod();
    viewport()->update();
}

void HexView::setTextFont(const QFont &font)
{
    setFont(font);
    const QFontMetricsF metrics(font);
    m_cell = 1;
    for (const QChar c : QStringLiteral("0123456789ABCDEFMW"))
        m_cell = std::max(m_cell, std::ceil(metrics.horizontalAdvance(c)));
    m_rowHeight = std::ceil(metrics.height()) + 2;
    m_ascent = metrics.ascent() + 1;
    updateScrollBars();
    viewport()->update();
}

void HexView::updateInputMethod()
{
    // 16進の値の入力には IME を使わない
    setAttribute(Qt::WA_InputMethodEnabled,
                 !m_readOnly && m_pane == Pane::Text && m_decodesText);
}

void HexView::setPane(Pane pane)
{
    m_pane = pane;
    m_lowDigit = false;
    updateInputMethod();
    viewport()->update();
    emit changed();
}

// --- 配置 ---

double HexView::hexX(int column) const
{
    // 8バイトごとに間を空ける
    return (m_addressDigits + 2.5 + column * 3 + (column >= bytesPerRow / 2 ? 1 : 0)) * m_cell
        - horizontalScrollBar()->value();
}

double HexView::textX(int column) const
{
    return (m_addressDigits + 2.5 + bytesPerRow * 3 + 2 + column) * m_cell
        - horizontalScrollBar()->value();
}

// 先頭の行は見出し
double HexView::rowY(std::size_t row) const
{
    return (static_cast<double>(row) - verticalScrollBar()->value() + 1) * m_rowHeight;
}

int HexView::visibleRows() const
{
    return std::max(1, static_cast<int>(viewport()->height() / m_rowHeight) - 1);
}

void HexView::updateScrollBars()
{
    m_addressDigits = std::max(
        8, static_cast<int>(QString::number(m_document.address() + m_document.size(), 16).size()));
    verticalScrollBar()->setPageStep(visibleRows());
    verticalScrollBar()->setRange(
        0, std::max(0, static_cast<int>(rowCount()) - visibleRows()));
    // 行の末尾から始まる全角文字がはみ出す分を足す
    const double width = textX(bytesPerRow + 2) + horizontalScrollBar()->value();
    horizontalScrollBar()->setPageStep(viewport()->width());
    horizontalScrollBar()->setSingleStep(static_cast<int>(m_cell));
    horizontalScrollBar()->setRange(
        0, std::max(0, static_cast<int>(std::ceil(width)) - viewport()->width()));
}

QRectF HexView::caretRect() const
{
    const int column = columnOf(m_caret);
    const double y = rowY(rowOf(m_caret));
    if (m_pane == Pane::Text)
        return {textX(column), y, m_cell, m_rowHeight};
    return {hexX(column) + (m_lowDigit ? m_cell : 0), y, m_cell, m_rowHeight};
}

std::size_t HexView::positionAt(QPointF point, Pane pane) const
{
    const double row = std::floor(point.y() / m_rowHeight) - 1 + verticalScrollBar()->value();
    int column = 0;
    // 境目は、値の間の空白の中央
    while (column < bytesPerRow - 1
           && point.x()
               >= (pane == Pane::Hex ? hexX(column + 1) - m_cell / 2 : textX(column + 1))) {
        ++column;
    }
    if (row < 0)
        return 0;
    const std::size_t cell
        = static_cast<std::size_t>(row) * bytesPerRow + static_cast<std::size_t>(column);
    return std::min(cell - std::min(cell, lead()), m_document.size());
}

// --- 描画 ---

void HexView::paintEvent(QPaintEvent *)
{
    QPainter painter(viewport());
    painter.setFont(font());
    painter.fillRect(viewport()->rect(), palette().base());
    painter.fillRect(QRectF(0, 0, viewport()->width(), m_rowHeight), palette().alternateBase());
    painter.setPen(palette().color(QPalette::PlaceholderText));
    for (int i = 0; i < bytesPerRow; ++i)
        painter.drawText(QPointF(hexX(i), m_ascent), hex(static_cast<std::size_t>(i), 2));
    painter.drawText(QPointF(textX(0), m_ascent),
                     m_decodesText ? QString::fromStdString(m_document.encoding())
                                   : QStringLiteral("ASCII"));
    painter.setClipRect(QRectF(0, m_rowHeight, viewport()->width(), viewport()->height()));
    const auto first = static_cast<std::size_t>(verticalScrollBar()->value());
    for (std::size_t row = first;
         row < rowCount() && row <= first + static_cast<std::size_t>(visibleRows()); ++row) {
        paintRow(painter, row);
    }

    if (m_preedit.isEmpty())
        return;
    const QRectF caret = caretRect();
    const QRectF area(caret.topLeft(),
                      QSizeF(QFontMetricsF(font()).horizontalAdvance(m_preedit), m_rowHeight));
    painter.fillRect(area, palette().base());
    painter.setPen(palette().color(QPalette::Text));
    painter.drawText(QPointF(area.left(), area.top() + m_ascent), m_preedit);
    painter.drawLine(area.bottomLeft() - QPointF(0, 1), area.bottomRight() - QPointF(0, 1));
}

void HexView::paintRow(QPainter &painter, std::size_t row)
{
    const std::size_t begin = rowStart(row);
    const std::size_t end = std::min(rowStart(row + 1), m_document.size());
    const double y = rowY(row);
    painter.setPen(palette().color(QPalette::PlaceholderText));
    painter.drawText(QPointF(m_cell / 2 - horizontalScrollBar()->value(), y + m_ascent),
                     hex(m_document.address() - lead() + row * bytesPerRow, m_addressDigits));

    // 選択範囲
    const std::size_t from = std::max(begin, selectionStart());
    const std::size_t to = std::min(end, selectionEnd());
    if (from < to) {
        const int a = columnOf(from);
        const int b = columnOf(to - 1);
        QColor active = palette().color(QPalette::Highlight);
        active.setAlpha(110);
        QColor inactive = active;
        inactive.setAlpha(50);
        const bool hexActive = m_pane == Pane::Hex;
        painter.fillRect(QRectF(hexX(a), y, hexX(b) + 2 * m_cell - hexX(a), m_rowHeight),
                         hexActive ? active : inactive);
        painter.fillRect(QRectF(textX(a), y, textX(b + 1) - textX(a), m_rowHeight),
                         hexActive ? inactive : active);
    }

    // 値。元から変わったバイトは色を変える
    const auto &changes = m_document.changes();
    auto change = std::lower_bound(
        changes.begin(), changes.end(), begin,
        [](const HexDocument::Change &c, std::size_t position) { return c.newEnd <= position; });
    for (std::size_t i = begin; i < end; ++i) {
        while (change != changes.end() && change->newEnd <= i)
            ++change;
        const bool modified = change != changes.end() && change->newBegin <= i;
        painter.setPen(modified ? QColor(0xD0, 0x20, 0x20) : palette().color(QPalette::Text));
        painter.drawText(QPointF(hexX(columnOf(i)), y + m_ascent),
                         hex(static_cast<unsigned char>(m_document.bytes()[i]), 2));
    }
    paintText(painter, begin, end, y);

    if (rowOf(m_caret) != row)
        return;
    // カーソル。もう一方の側にも、同じバイトの位置を枠で示す
    const int column = columnOf(m_caret);
    const QRectF other = m_pane == Pane::Hex
        ? QRectF(textX(column), y, m_cell, m_rowHeight)
        : QRectF(hexX(column), y, 2 * m_cell, m_rowHeight);
    painter.setPen(palette().color(QPalette::PlaceholderText));
    painter.drawRect(other.adjusted(0, 0, -1, -1));
    const QRectF caret = caretRect();
    const QColor color = palette().color(QPalette::Text);
    if (!hasFocus()) {
        painter.setPen(color);
        painter.drawRect(caret.adjusted(0, 0, -1, -1));
    } else if (m_insertMode) {
        painter.fillRect(QRectF(caret.left() - 1, y, 2, m_rowHeight), color);
    } else {
        painter.fillRect(QRectF(caret.left(), caret.bottom() - 3, m_cell, 3), color);
    }
}

// 文字は、そのバイト数の分の幅を使って詰めて描く。
// 表示できないバイトは点で示し、文字として不正なものは色を変える
void HexView::paintText(QPainter &painter, std::size_t begin, std::size_t end, double y)
{
    const QColor normal = palette().color(QPalette::Text);
    const QColor dim = palette().color(QPalette::PlaceholderText);
    const QString dot(QChar(0xB7));
    const auto draw = [&](std::size_t at, const QString &text, const QColor &color) {
        painter.setPen(color);
        painter.drawText(QPointF(textX(columnOf(at)), y + m_ascent), text);
    };
    if (!m_decodesText) {
        for (std::size_t i = begin; i < end; ++i) {
            const char c = m_document.bytes()[i];
            const bool printable = c >= 0x20 && c < 0x7F;
            draw(i, printable ? QString(QLatin1Char(c)) : dot, printable ? normal : dim);
        }
        return;
    }
    for (std::size_t at = begin < end ? m_document.characterStart(begin) : end; at < end;) {
        const HexDocument::Character c = m_document.characterAt(at);
        const QString text = toQString(c.text);
        const bool printable = !text.isEmpty()
            && (text.size() > 1 || (text[0].isPrint() && !text[0].isMark()));
        if (printable && at >= begin) {
            draw(at, text, normal);
        } else {
            // 前の行から続く文字の残りも点で示す
            const std::size_t last = std::min(at + c.length, end);
            for (std::size_t i = std::max(at, begin); i < last; ++i)
                draw(i, dot, c.text.empty() && !c.escape ? QColor(0xD0, 0x20, 0x20) : dim);
        }
        at += c.length;
    }
}

void HexView::resizeEvent(QResizeEvent *)
{
    updateScrollBars();
}

// --- カーソルと編集 ---

void HexView::setCaret(std::size_t position, bool extendSelection)
{
    m_caret = std::min(position, m_document.size());
    if (!extendSelection)
        m_anchor = m_caret;
    m_lowDigit = false;
    const int row = static_cast<int>(rowOf(m_caret));
    QScrollBar *bar = verticalScrollBar();
    if (row < bar->value())
        bar->setValue(row);
    else if (row >= bar->value() + visibleRows())
        bar->setValue(row - visibleRows() + 1);
    updateMicroFocus();
    viewport()->update();
    emit changed();
}

void HexView::setSelection(std::size_t anchor, std::size_t caret)
{
    setCaret(anchor);
    setCaret(caret, true);
}

void HexView::edited()
{
    updateScrollBars();
    viewport()->update();
    emit changed();
}

void HexView::typeDigit(int value)
{
    if (m_lowDigit) {
        const int old = static_cast<unsigned char>(m_document.bytes()[m_caret]);
        const char byte = static_cast<char>((old & 0xF0) | value);
        m_document.replace(m_caret, 1, {&byte, 1}, true);
        updateScrollBars();
        setCaret(m_caret + 1);
    } else {
        const std::size_t start = selectionStart();
        const std::size_t length = m_insertMode
            ? selectionEnd() - start
            : std::min<std::size_t>(1, m_document.size() - start);
        const int old = !m_insertMode && length
            ? static_cast<unsigned char>(m_document.bytes()[start]) : 0;
        const char byte = static_cast<char>(value << 4 | (old & 0x0F));
        m_document.replace(start, length, {&byte, 1});
        updateScrollBars();
        setCaret(start);
        m_lowDigit = true;
    }
}

void HexView::writeBytes(std::string_view bytes)
{
    if (m_readOnly || bytes.empty())
        return;
    const std::size_t start = selectionStart();
    m_document.replace(start, m_insertMode ? selectionEnd() - start : bytes.size(), bytes);
    updateScrollBars();
    setCaret(start + bytes.size());
}

void HexView::removeBytes(std::size_t begin, std::size_t end)
{
    if (m_readOnly || begin >= end)
        return;
    m_document.replace(begin, end - begin, {});
    updateScrollBars();
    setCaret(begin);
}

void HexView::undo()
{
    if (m_readOnly || !m_document.canUndo())
        return;
    const std::size_t position = m_document.undo();
    updateScrollBars();
    setCaret(position);
}

void HexView::redo()
{
    if (m_readOnly || !m_document.canRedo())
        return;
    const std::size_t position = m_document.redo();
    updateScrollBars();
    setCaret(position);
}

QString HexView::selectedText() const
{
    const std::string bytes
        = m_document.bytes().substr(selectionStart(), selectionEnd() - selectionStart());
    if (m_pane == Pane::Hex)
        return QString::fromLatin1(QByteArray::fromStdString(bytes).toHex(' ').toUpper());
    QString text;
    if (!m_decodesText) {
        for (const char c : bytes)
            text += static_cast<unsigned char>(c) < 0x80 ? QLatin1Char(c) : QLatin1Char('.');
        return text;
    }
    for (std::size_t at = selectionStart(); at < selectionEnd();) {
        const HexDocument::Character c = m_document.characterAt(at);
        if (c.escape) {
            at += c.length;
            continue;
        }
        text += c.text.empty() || at + c.length > selectionEnd()
            ? QString(QChar::ReplacementCharacter) : toQString(c.text);
        at += c.length;
    }
    return text;
}

bool HexView::insertText(const QString &text)
{
    if (m_readOnly || text.isEmpty())
        return false;
    std::string bytes;
    if (m_pane == Pane::Hex) {
        QString digits = text;
        digits.remove(QRegularExpression(QStringLiteral("\\s|0[xX]|,")));
        static const QRegularExpression valid(QStringLiteral("\\A([0-9A-Fa-f]{2})+\\z"));
        if (!valid.match(digits).hasMatch())
            return false;
        bytes = QByteArray::fromHex(digits.toLatin1()).toStdString();
    } else if (m_decodesText) {
        const std::size_t start = selectionStart();
        std::size_t end = selectionEnd();
        const bool stateful = m_document.isStateful();
        if (stateful && !m_insertMode) {
            // バイト数では決められないので、同じ数の文字に上書きする
            end = start;
            for (std::size_t rest = text.toUcs4().size(); rest > 0 && end < m_document.size();) {
                const HexDocument::Character c = m_document.characterAt(end);
                end = std::min(end + c.length, m_document.size());
                rest -= c.escape ? 0 : 1;
            }
        }
        const auto replacement = m_document.replacement(start, end, text.toStdString());
        if (!replacement)
            return false;
        if (stateful) {
            m_document.replace(replacement->begin, replacement->end - replacement->begin,
                               replacement->bytes);
            updateScrollBars();
            setCaret(replacement->begin + replacement->bytes.size());
            return true;
        }
        bytes = replacement->bytes;
    } else {
        for (const QChar c : text) {
            if (c.unicode() >= 0x80)
                return false;
            bytes += static_cast<char>(c.unicode());
        }
    }
    writeBytes(bytes);
    return true;
}

void HexView::cut()
{
    if (m_readOnly || m_anchor == m_caret)
        return;
    copy();
    removeBytes(selectionStart(), selectionEnd());
}

void HexView::copy()
{
    if (m_anchor != m_caret)
        QGuiApplication::clipboard()->setText(selectedText());
}

void HexView::paste()
{
    if (!insertText(QGuiApplication::clipboard()->text()))
        QApplication::beep();
}

void HexView::selectAll()
{
    m_anchor = 0;
    setCaret(m_document.size(), true);
}

// --- 入力 ---

void HexView::keyPressEvent(QKeyEvent *event)
{
    const bool control = event->modifiers() & Qt::ControlModifier;
    const bool shift = event->modifiers() & Qt::ShiftModifier;
    const std::size_t size = m_document.size();
    const auto back = [this](std::size_t count) { return m_caret - std::min(m_caret, count); };
    const std::size_t rowBegin = rowStart(rowOf(m_caret));
    const std::size_t page = static_cast<std::size_t>(visibleRows()) * bytesPerRow;
    const bool selected = m_anchor != m_caret;
    switch (event->key()) {
    case Qt::Key_Left:
        // 下位の桁を待っているときは、同じバイトの上位の桁へ戻る
        return setCaret(m_lowDigit ? m_caret : back(1), shift);
    case Qt::Key_Right:
        return setCaret(m_caret + 1, shift);
    case Qt::Key_Up:
        return setCaret(m_caret >= bytesPerRow ? m_caret - bytesPerRow : m_caret, shift);
    case Qt::Key_Down:
        return setCaret(m_caret + bytesPerRow, shift);
    case Qt::Key_PageUp:
        return setCaret(m_caret >= page ? m_caret - page : 0, shift);
    case Qt::Key_PageDown:
        return setCaret(m_caret + page, shift);
    case Qt::Key_Home:
        return setCaret(control ? 0 : rowBegin, shift);
    case Qt::Key_End:
        return setCaret(control ? size : rowStart(rowOf(m_caret) + 1) - 1, shift);
    case Qt::Key_Tab:
    case Qt::Key_Backtab:
        return setPane(m_pane == Pane::Hex ? Pane::Text : Pane::Hex);
    case Qt::Key_Insert:
        if (event->modifiers() & ~Qt::KeypadModifier)
            break;
        m_insertMode = !m_insertMode;
        m_lowDigit = false;
        viewport()->update();
        emit changed();
        return;
    case Qt::Key_Delete:
        return removeBytes(selected ? selectionStart() : m_caret,
                           selected ? selectionEnd() : std::min(m_caret + 1, size));
    case Qt::Key_Backspace:
        return removeBytes(selected ? selectionStart() : back(1),
                           selected ? selectionEnd() : m_caret);
    default:
        break;
    }
    const QString text = event->text();
    // AltGr (Ctrl+Alt) で入力する文字もある
    const bool command = control != bool(event->modifiers() & Qt::AltModifier);
    if (m_readOnly || command || text.isEmpty() || !text[0].isPrint()) {
        QAbstractScrollArea::keyPressEvent(event);
        return;
    }
    if (m_pane == Pane::Text) {
        if (!insertText(text))
            QApplication::beep();
        return;
    }
    bool ok = false;
    const int digit = text.toInt(&ok, 16);
    if (ok && text.size() == 1)
        typeDigit(digit);
    else if (!text[0].isSpace())
        QApplication::beep();
}

void HexView::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
        return;
    if (!m_preedit.isEmpty())
        QGuiApplication::inputMethod()->commit();
    const Pane pane = event->position().x() >= textX(0) - m_cell ? Pane::Text : Pane::Hex;
    if (pane != m_pane)
        setPane(pane);
    setCaret(positionAt(event->position(), pane), event->modifiers() & Qt::ShiftModifier);
}

void HexView::mouseMoveEvent(QMouseEvent *event)
{
    if (event->buttons() & Qt::LeftButton)
        setCaret(positionAt(event->position(), m_pane), true);
}

void HexView::focusInEvent(QFocusEvent *)
{
    viewport()->update();
}

void HexView::focusOutEvent(QFocusEvent *)
{
    viewport()->update();
}

void HexView::inputMethodEvent(QInputMethodEvent *event)
{
    if (!testAttribute(Qt::WA_InputMethodEnabled)) {
        event->ignore();
        return;
    }
    m_preedit = event->preeditString();
    if (!event->commitString().isEmpty() && !insertText(event->commitString()))
        QApplication::beep();
    viewport()->update();
    event->accept();
}

QVariant HexView::inputMethodQuery(Qt::InputMethodQuery query) const
{
    switch (query) {
    case Qt::ImEnabled:
        return testAttribute(Qt::WA_InputMethodEnabled);
    case Qt::ImCursorRectangle:
        return caretRect().translated(viewport()->pos());
    case Qt::ImFont:
        return font();
    default:
        return QAbstractScrollArea::inputMethodQuery(query);
    }
}
