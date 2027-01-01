// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include "common/hexdocument.h"

#include <QAbstractScrollArea>
#include <QString>

#include <algorithm>

// HexDocument を表示・編集する16進エディタ。
//
// 左から、アドレス・16バイトの16進の値・そのバイトを文字とみなした表示 (文字欄) が並ぶ。
// 値と文字欄のどちらでも編集できる。Tab で行き来し、Insert で上書きと挿入を切り替える
class HexView : public QAbstractScrollArea
{
    Q_OBJECT

public:
    static constexpr int bytesPerRow = 16;
    enum class Pane { Hex, Text };

    explicit HexView(HexDocument document, QWidget *parent = nullptr);

    const HexDocument &document() const { return m_document; }
    // 内容を入れ替える。カーソルの位置はできるだけ保つ
    void setDocument(HexDocument document);

    // 文字欄を、false なら ASCII、true なら document() の文字コードで表示・編集する
    bool decodesText() const { return m_decodesText; }
    void setDecodesText(bool on);
    void setReadOnly(bool readOnly);
    void setTextFont(const QFont &font);
    bool insertMode() const { return m_insertMode; }

    std::size_t caret() const { return m_caret; }
    std::size_t selectionStart() const { return std::min(m_anchor, m_caret); }
    std::size_t selectionEnd() const { return std::max(m_anchor, m_caret); }
    Pane pane() const { return m_pane; }
    void setPane(Pane pane);
    void setCaret(std::size_t position, bool extendSelection = false);
    std::size_t anchor() const { return m_anchor; }
    void setSelection(std::size_t anchor, std::size_t caret);

    // 選択範囲の内容。16進の側では "E3 81 82" の形、文字欄では文字
    QString selectedText() const;
    // selectedText() と同じ形のテキストを入力する。解釈できなければ何もせず false
    bool insertText(const QString &text);

public slots:
    void undo();
    void redo();
    void cut();
    void copy();
    void paste();
    void selectAll();

signals:
    // 内容・カーソル・モードのどれかが変わった
    void changed();

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    bool focusNextPrevChild(bool) override { return false; }
    void inputMethodEvent(QInputMethodEvent *event) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;

private:
    double hexX(int column) const;
    double textX(int column) const;
    double rowY(std::size_t row) const;
    int visibleRows() const;
    // 先頭の行の、左の空きの数。行の区切りを、全体の中でのアドレスに合わせる
    std::size_t lead() const { return m_document.address() % bytesPerRow; }
    std::size_t rowOf(std::size_t position) const { return (position + lead()) / bytesPerRow; }
    int columnOf(std::size_t position) const
    {
        return static_cast<int>((position + lead()) % bytesPerRow);
    }
    // 行の先頭の位置 (先頭の行では、最初のバイト)
    std::size_t rowStart(std::size_t row) const
    {
        return row == 0 ? 0 : row * bytesPerRow - lead();
    }
    std::size_t rowCount() const { return rowOf(m_document.size()) + 1; }
    QRectF caretRect() const;
    std::size_t positionAt(QPointF point, Pane pane) const;
    void paintRow(QPainter &painter, std::size_t row);
    void paintText(QPainter &painter, std::size_t begin, std::size_t end, double y);
    void typeDigit(int value);
    void writeBytes(std::string_view bytes);
    void removeBytes(std::size_t begin, std::size_t end);
    void updateScrollBars();
    void updateInputMethod();
    void edited();

    HexDocument m_document;
    std::size_t m_caret = 0;
    std::size_t m_anchor = 0;
    Pane m_pane = Pane::Hex;
    bool m_lowDigit = false; // 次の入力が、カーソルの位置の下位の桁になる
    bool m_insertMode = false;
    bool m_decodesText = false;
    bool m_readOnly = false;
    QString m_preedit; // 変換中の文字
    int m_addressDigits = 8;
    double m_cell = 1; // 1文字の幅と高さ
    double m_rowHeight = 1;
    double m_ascent = 0;
};
