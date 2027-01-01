// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/buffer/edithistory.h>
#include <igusado/igusa/buffer/itextbuffer.h>
#include <igusado/igusa/editor/textdocument.h>
#include <igusado/igusa/io/itextio.h>
#include <igusado/igusa/layout/ilinemap.h>
#include <igusado/igusa/render/itextrenderer.h>
#include <igusado/igusa/search/itextsearch.h>

#include <QBasicTimer>
#include <QWidget>

#include <functional>
#include <memory>
#include <optional>

class QMimeData;
class QScrollBar;

namespace igusado::igusa {

enum class WrapMode {
    None,       ///< Only at line breaks
    Pixels,     ///< At a width in pixels
    Characters, ///< At a number of characters
};

struct WrapSettings
{
    WrapMode mode = WrapMode::None;
    double pixels = 0;   ///< The width for Pixels. The width of the widget if 0 or less
    int characters = 80; ///< The number of characters for Characters
    /// Avoids breaking words, and follows simple Japanese line breaking rules.
    bool wordWrap = true;
};

enum class CaretMove {
    Left,
    Right,
    PreviousWord,
    NextWord,
    Up,
    Down,
    PageUp,
    PageDown,
    RowStart, ///< The start and the end of the row on the screen
    RowEnd,
    DocumentStart,
    DocumentEnd,
};

/// The position in the text for a point.
struct TextHit
{
    TextOffset offset = 0;
    /// The point is at the end of the earlier row, where the line is wrapped.
    bool atRowEnd = false;
};

/// Which decorations of the document an editor shows.
enum class DecorationUse {
    None,
    Styles, ///< Only the styles of characters
    All,    ///< Also objects in lines, and the font size of each line
};

/// The heights of a row above and below the baseline.
struct RowExtent
{
    double ascent = 0;
    double descent = 0;
};

class EditorInput;

/// A text editor widget. This is the simplest editor, without decorations, and the base class of
/// the others.
///
/// The text, the history and the decorations belong to a TextDocument. Several editors can show
/// the same document, and an edit in any of them appears in all. The caret and the visible part
/// of the other editors stay at the same text.
class TextEditorEngine : public QWidget
{
    Q_OBJECT

public:
    explicit TextEditorEngine(QWidget *parent = nullptr);
    TextEditorEngine(std::unique_ptr<ITextBuffer> buffer, std::unique_ptr<ITextRenderer> renderer,
                     QWidget *parent = nullptr);
    /// Pass the document() of another editor to show the same document.
    explicit TextEditorEngine(std::shared_ptr<TextDocument> document, QWidget *parent = nullptr);
    TextEditorEngine(std::shared_ptr<TextDocument> document,
                     std::unique_ptr<ITextRenderer> renderer, QWidget *parent = nullptr);
    ~TextEditorEngine() override;

    const std::shared_ptr<TextDocument> &document() const { return m_document; }

    /// Edit the buffer through history(), except when loading a file. If several editors show the
    /// document, call makeCurrent() before editing with history().
    ITextBuffer &buffer() { return *m_buffer; }
    const ITextBuffer &buffer() const { return *m_buffer; }
    EditHistory &history() { return *m_history; }
    /// Makes edits move the caret of this editor, and undo restore it. This happens by itself
    /// when a function of this class edits the text, and when the editor gets the focus.
    void makeCurrent() { m_document->setCurrentView(*this); }
    const ILineMap &lineMap() const { return *m_lineMap; }

    const RenderOptions &renderOptions() const { return m_renderer->options(); }
    void setRenderOptions(const RenderOptions &options);
    /// The background color that is actually used: the one of the palette if none is set.
    QColor backgroundColor() const;
    /// Changes the renderer. The options are kept.
    void setRenderer(std::unique_ptr<ITextRenderer> renderer);
    WrapSettings wrapSettings() const { return m_wrap; }
    void setWrapSettings(const WrapSettings &settings);

    TextSelection selection() const;
    /// If the caret is where a line is wrapped, atRowEnd shows it at the end of the earlier row.
    void setSelection(TextSelection selection, bool atRowEnd = false);
    /// The selected text, with LF for every line break.
    QString selectedText() const;

    bool isReadOnly() const { return m_readOnly; }
    void setReadOnly(bool readOnly);
    /// Whether the Tab key inserts spaces up to the next tab stop instead of a tab character.
    bool isTabExpanded() const { return m_expandsTabs; }
    /// Sets whether the Tab key inserts spaces. Off by default.
    void setTabExpanded(bool expanded) { m_expandsTabs = expanded; }
    /// Whether a new line starts with the spaces and tabs at the start of the previous line.
    bool isAutoIndent() const { return m_autoIndent; }
    /// Sets whether a new line keeps the indentation. Off by default.
    void setAutoIndent(bool on) { m_autoIndent = on; }
    /// The line break for new input. Pasted text is converted to it too. Each document has one.
    LineEnding lineEnding() const { return m_document->lineEnding(); }
    void setLineEnding(LineEnding ending) { m_document->setLineEnding(ending); }

    /// Replaces the selection with text, or inserts it if nothing is selected.
    void insertText(std::string_view text, EditKind kind = EditKind::Other);
    /// Replaces the selection with a tab character, or with spaces if isTabExpanded().
    void insertTab();
    /// Replaces the selection with a line break, and indents the new line if isAutoIndent().
    void insertLineBreak();
    /// Indents the selected lines, or the line of the caret, by one level. If isTabExpanded(),
    /// changes the number of spaces so that each line moves to its next tab stop. Otherwise
    /// inserts a tab character at the start of each line.
    void indent();
    /// Removes one level of indentation from the selected lines, or from the line of the caret.
    /// If isTabExpanded(), each line moves to its previous tab stop. Otherwise removes one tab
    /// character, or as many spaces as the width of a tab, from the start of each line.
    void unindent();
    /// Whether the selection contains a line break.
    bool isMultiLineSelection() const;
    /// Removes the selection. If nothing is selected, removes the text from the caret to where
    /// move would take it.
    void deleteText(CaretMove move);
    void moveCaret(CaretMove move, bool extendSelection);

    /// Ranges to highlight, such as the results of a search, in order of position. An edit clears
    /// them.
    void setHighlights(std::vector<SearchMatch> highlights);

    /// Changes how input is handled.
    void setInputHandler(std::unique_ptr<EditorInput> input);
    /// Sets the text being composed by an input method. An empty text ends it.
    void setComposition(Composition composition);

    TextHit hitTest(QPointF position) const;
    /// The caret, in coordinates of the widget.
    QRectF caretRect() const;
    /// The area of the text, without the line numbers and the scroll bars.
    QRectF textRect() const;

    double scrollX() const { return m_scrollX; }
    double scrollY() const { return m_scrollY; }
    void scrollTo(double x, double y);
    void ensureCaretVisible();

    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;

public slots:
    void undo();
    void redo();
    void cut();
    void copy();
    void paste();
    void selectAll();

signals:
    /// Sent after an edit, but only once at the end of combined edits such as an EditGroup. Also
    /// sent when another editor of the same document made the edit.
    void textChanged();
    void selectionChanged();

protected:
    /// The vertical position of a row. An editor whose rows differ in height reimplements the
    /// five functions from here to rowExtent().
    virtual double rowTop(std::int64_t row) const;
    virtual double rowHeight(std::int64_t row) const;
    virtual std::int64_t rowAtY(double y) const;
    virtual double contentHeight() const;
    /// The height needed to show the text of range in one row.
    virtual RowExtent rowExtent(TextRange range) const;
    /// Called when the rows of the lines that contain range were divided differently or changed
    /// in height.
    virtual void rowsChanged(TextRange) {}

    /// Creates the data to put on the clipboard.
    virtual std::unique_ptr<QMimeData> createMimeData() const;
    /// Pastes data from the clipboard. Returns true if something was pasted.
    virtual bool insertMimeData(const QMimeData &mime);

    const ITextRenderer &renderer() const { return *m_renderer; }

    /// Replaces the decorations of the document and shows all of them. For constructors of
    /// derived classes. This affects the other editors of the document too.
    void setDecorations(std::unique_ptr<ITextDecorations> decorations);
    /// Sets which decorations of the document this editor shows. None at first.
    void setDecorationUse(DecorationUse use);
    /// Whether a row with text in the font for code is higher than others.
    bool isCodeTaller() const;
    /// The text that is visible.
    TextRange visibleRange() const;

    /// Called when backgroundColor() may have changed.
    virtual void backgroundChanged() {}

    bool event(QEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    bool focusNextPrevChild(bool next) override;
    void keyPressEvent(QKeyEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void timerEvent(QTimerEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void changeEvent(QEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;

private:
    friend class TextDocument;

    // A position that moves with edits. The line and column are used when a large range is
    // replaced at once
    struct TrackedPosition
    {
        TextOffset offset = 0;
        TextPosition position;
    };

    // A replacement of a part of the spaces and tabs at the start of a line, from which the
    // position is counted
    struct IndentChange
    {
        std::size_t offset = 0;
        std::size_t length = 0;
        std::string inserted;
    };

    // How a line looks with the text being composed inserted
    struct ComposedLine
    {
        std::int64_t line = 0;
        std::int64_t firstRow = 0;
        std::int64_t oldRows = 0; // The number of rows before inserting it
        std::vector<ComposedRow> rows;
        std::vector<RowExtent> extents;
        std::vector<double> widths;
        std::size_t caretRow = 0;
        double caretX = 0;
        double scale = 1;

        // The height of the first count rows
        double height(std::size_t count) const;
    };

    std::string rowText(const DisplayRow &row) const;
    RowMeasurer rowMeasurer(const DisplayRow &row) const;
    // The scale of the font size of a row
    double rowScale(TextRange range) const;
    RowExtent withCode(RowExtent extent, double scale) const;
    const IInlineMetrics *inlineMetrics() const;
    StyleSpans stylesIn(TextRange range) const;
    PlacedObjects objectsIn(TextRange range) const;
    // Called by TextDocument
    void decorationsChanged(TextRange range, DecorationChange kind);
    void decorationsReplaced();
    void applyChange(const TextChange &change);
    void storeSelection(TextSelection selection);

    TrackedPosition tracked(TextOffset offset) const;
    // The position after an edit. If text was inserted right there, it moves behind the text
    // unless staysBefore
    TrackedPosition moved(const TrackedPosition &from, const TextChange &change,
                          bool staysBefore = false) const;
    std::int64_t caretRow() const;
    // The caret, with the top left of the whole text as the origin
    QRectF caretInContent() const;
    TextOffset moveTarget(CaretMove move, bool &atRowEnd);
    // The spaces and tabs at the start of a line, up to end
    std::string indentation(TextOffset lineStart, TextOffset end) const;
    // Changes the spaces and tabs at the start of the selected lines. change decides how from the
    // current ones
    void changeIndent(const std::function<IndentChange(std::string_view)> &change);
    void applySelection(TextSelection selection, bool atRowEnd);
    void caretMoved();
    void restartBlink();
    ComposedLine composedLine() const;
    double totalHeight() const;

    // Sets the vertical position of the mouse over the line numbers, or nothing if it is not there
    void setNumberPointer(std::optional<double> y);
    // The row under the mouse if it is over the line numbers, or -1
    std::int64_t pointedRow() const;

    double wrapWidth() const;
    void rebuildLineMap();
    // Wraps the text again if the width has changed
    void updateWrapWidth();
    void updateLayout();
    // Shows an edit on the screen and sends textChanged
    void finishEdit();
    void createSurface();
    void showSurface();
    bool isSurfaceShown() const;
    void removeSurface();
    // The current content in the form for the renderer
    RenderScene scene() const;
    // Draws the text area again
    void updateView();
    void updateCompositionHeight();
    void updateContentWidth();
    void layoutScrollBars();

    std::shared_ptr<TextDocument> m_document;
    ITextBuffer *m_buffer;  // Belongs to m_document
    EditHistory *m_history;
    std::unique_ptr<ITextRenderer> m_renderer;
    QWidget *m_surface = nullptr; // The surface of the renderer, or nullptr if it has none
    std::unique_ptr<ILineMap> m_lineMap;
    DecorationUse m_decorationUse = DecorationUse::None;
    std::unique_ptr<EditorInput> m_input;
    WrapSettings m_wrap;
    double m_wrapWidth = 0; // The width used for the current wrapping

    QScrollBar *m_verticalBar = nullptr;
    QScrollBar *m_horizontalBar = nullptr;
    QSizeF m_viewSize; // The text area without the scroll bars
    double m_scrollX = 0;
    double m_scrollY = 0;
    double m_contentWidth = 0; // The largest width of the rows shown so far
    double m_barScale = 1;     // The number of pixels for a step of the vertical scroll bar
    bool m_updating = false;
    bool m_editPending = false; // There is an edit not shown on the screen yet

    // The selection. While this is currentView() of the document, the one in the history is used
    // instead
    TrackedPosition m_anchor;
    TrackedPosition m_caret;
    bool m_selectionMoved = false; // Moved by an edit in another editor
    // The start of the first visible row, and how much of its height is hidden
    TrackedPosition m_top;
    double m_topHidden = 0;
    bool m_keepsTop = false; // Keep the position of m_top when showing the edits

    bool m_readOnly = false;
    bool m_expandsTabs = false;
    bool m_autoIndent = false;
    bool m_caretAtRowEnd = false;
    // The horizontal position kept while moving up and down. Not set if negative
    double m_preferredX = -1;
    std::vector<SearchMatch> m_highlights;
    std::optional<double> m_numberPointer; // See setNumberPointer()
    Composition m_composition;
    double m_compositionHeight = 0; // The height added by the text being composed
    QBasicTimer m_blinkTimer;
    bool m_blinkOn = true;
};

} // namespace igusado::igusa
