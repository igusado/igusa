// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/buffer/edithistory.h>
#include <igusado/igusa/buffer/itextbuffer.h>
#include <igusado/igusa/common/textnavigation.h>
#include <igusado/igusa/decoration/itextdecorations.h>
#include <igusado/igusa/layout/ilinemap.h>
#include <igusado/igusa/layout/textmeasure.h>

#include <QColor>
#include <QFont>
#include <QPalette>
#include <QSizeF>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class QPainter;
class QWidget;

namespace igusado::igusa {

enum class CaretShape { Line, Block, Underline };
/// Where the mark of a tab is shown. Stretch extends the arrow over the whole width of the tab.
enum class TabMark { Center, Left, Right, Stretch };

/// How a guide is shown behind the text: a vertical line, or a filled area.
enum class GuideShape { None, Line, Area };
enum class GuideLineStyle { Solid, Dash, Dot, DashDot };
enum class GuideUnit {
    Characters,          ///< Widths of a space
    FullWidthCharacters, ///< Widths of a full-width space (U+3000)
    Pixels,
};
/// Which areas between tab stops are filled. The area from the start of the line to the first tab
/// stop is the first one, so it is odd.
enum class TabGuideAreas { Odd, Even };

/// The mark shown at the end of the text.
inline constexpr std::string_view endOfFileMark = "[EOF]";

/// The options of drawing. An invalid color (QColor()) means the color of the palette unless
/// noted.
struct RenderOptions
{
    QFont font;
    /// The font for code, such as code in Markdown. Its size can differ too. font is used if not
    /// set.
    std::optional<QFont> codeFont;
    double extraLineSpacing = 0; ///< Pixels added to the row height of the font. Can be negative
    int tabColumns = 4;          ///< In widths of a space
    bool showLineNumbers = true;
    bool showSpaces = false;          ///< Spaces (·)
    bool showFullWidthSpaces = false; ///< Full-width spaces, as a square of their width
    bool showTabs = false;
    TabMark tabMark = TabMark::Center;
    bool showLineBreaks = false;
    /// Shows a different mark for each line break: ↓ for LF, ↵ for CR+LF and ← for CR. If false,
    /// all are ↵.
    bool distinguishLineBreaks = false;
    /// Shows control characters other than tabs and line breaks: U+0000 to 001F and U+007F as `^A`,
    /// and U+0080 to 009F as `<85>`. If false, they are blanks of the same width.
    bool showControlCharacters = true;
    bool showEndOfFile = false; ///< Shows endOfFileMark at the end of the text

    QColor textColor;
    QColor backgroundColor;
    QColor lineNumberColor;
    QColor lineNumberBackgroundColor;
    QColor markColor; ///< Marks of spaces, tabs, line breaks, control characters and so on
    /// The background of characters shown as marks. Not filled if invalid.
    QColor markBackgroundColor;

    CaretShape caretShape = CaretShape::Line;
    double caretWidth = 2; ///< The width of Line, or the height of Underline
    QColor caretColor;
    /// Fills the background of the whole line with the caret, including all of its rows if it is
    /// wrapped.
    bool highlightCaretLine = false;
    bool highlightCaretLineNumber = false; ///< Also fills the line number, if the above is on
    /// If invalid, the background with a little of the selection color.
    QColor caretLineColor;
    /// The color at the line number. The same as caretLineColor if invalid.
    QColor caretLineNumberColor;
    /// While the mouse is over the line numbers, fills the number of the line under it, and draws
    /// a line below the text of that line up to the right edge.
    bool showLineGuide = false;
    QColor lineGuideColor;       ///< The line below the text
    QColor lineGuideNumberColor; ///< The background of the line number

    /// Shows where a row should end, without wrapping the text there: a line at the position, or
    /// the area beyond it.
    GuideShape wrapGuide = GuideShape::None;
    GuideUnit wrapGuideUnit = GuideUnit::Characters; ///< Which of the next two is used
    /// For Characters and FullWidthCharacters. The width is the one in font.
    int wrapGuideCharacters = 80;
    double wrapGuidePixels = 640; ///< From the left edge of the text
    GuideLineStyle wrapGuideLineStyle = GuideLineStyle::Solid;
    QColor wrapGuideLineColor;
    QColor wrapGuideAreaColor;
    /// Shows the tab stops: a line at each of them, or every other area between them.
    GuideShape tabGuide = GuideShape::None;
    TabGuideAreas tabGuideAreas = TabGuideAreas::Odd;
    /// Shows the guide only up to this tab stop from the start of the line. No limit if 0 or less.
    int tabGuideCount = 0;
    GuideLineStyle tabGuideLineStyle = GuideLineStyle::Solid;
    QColor tabGuideLineColor;
    QColor tabGuideAreaColor;

    QColor selectionColor;
    QColor selectedTextColor; ///< The color of the palette if invalid
    QColor highlightColor;    ///< For matches of a search and so on
};

/// Replaces invalid colors with the ones that are actually drawn. markBackgroundColor stays
/// invalid, because then nothing is filled.
RenderOptions withDefaultColors(RenderOptions options, const QPalette &palette);

/// A part of the text being composed by an input method, such as a clause. Positions are in
/// bytes.
struct CompositionSegment
{
    std::size_t begin = 0;
    std::size_t end = 0;
    QColor textColor;       ///< The usual color if invalid
    QColor backgroundColor; ///< Not filled if invalid
};

/// Text being composed by an input method. It is not in the buffer, but is shown as if inserted
/// at the caret.
struct Composition
{
    std::string text;
    std::size_t caret = 0; ///< The position of the caret in text
    bool caretVisible = true;
    std::vector<CompositionSegment> segments;
};

/// The content of a row that contains text being composed. Positions are from the start of the
/// row.
struct ComposedRow
{
    std::string text;
    std::size_t begin = 0; ///< The range of the text being composed
    std::size_t end = 0;
    std::size_t caret = 0;
    std::vector<CompositionSegment> segments;
    StyleSpans styles;
    PlacedObjects objects;
};

/// A row to draw. Each row can have a different height.
struct RenderRow
{
    DisplayRow row;
    double top = 0;
    double height = 0;
    double ascent = 0; ///< From the top to the baseline
    double scale = 1;  ///< The scale of the font size
    bool hasCaret = false;
    /// If set, shown instead of the text in the buffer.
    std::optional<ComposedRow> composed;
};

/// Something drawn around the text area, such as a scroll bar.
struct RenderOverlay
{
    QRectF rect;
    std::function<void(QPainter &)> paint; ///< The origin is the top left of rect
};

/// What to draw at a time. The origin of the coordinates is the top left of the text area.
struct RenderScene
{
    const ITextReader *reader = nullptr;
    std::vector<RenderRow> rows;
    QSizeF size;
    double scrollX = 0;
    QPalette palette;
    TextSelection selection;
    std::vector<TextRange> highlights; ///< In order of position
    StyleSpans styles;                 ///< In order of position, without overlaps
    PlacedObjects objects;             ///< In order of position
    bool caretVisible = false;
    /// The line whose number is under the mouse, or -1. Used for RenderOptions::showLineGuide.
    std::int64_t guideLine = -1;
    /// Used only by a surface from createSurface(). paint() does not draw them.
    std::vector<RenderOverlay> overlays;
};

/// The interface of renderers. A renderer also measures the width of characters.
class ITextRenderer : public ITextMeasurer
{
public:
    virtual const RenderOptions &options() const = 0;
    virtual void setOptions(const RenderOptions &options) = 0;

    /// The height of a row that has only text.
    virtual double rowHeight() const = 0;
    /// The part of rowHeight() above the baseline.
    virtual double rowAscent() const = 0;
    /// The height of a row that has only text in the font for code. Not used without
    /// options().codeFont.
    virtual double codeRowHeight() const { return rowHeight(); }
    virtual double codeRowAscent() const { return rowAscent(); }
    /// The left edge of the text, after the line numbers and the margin.
    virtual double textLeft(std::int64_t lineCount) const = 0;
    virtual void paint(QPainter &painter, const RenderScene &scene) const = 0;

    /// A renderer that draws on a surface of its own creates it as a child of parent and returns
    /// it. The surface covers all of parent. Each time it is shown, it gets the content from
    /// scene and draws it, including overlays. It calls failed when it can no longer draw, and
    /// paint() is used from then on. Destroy the surface before the renderer. If this returns
    /// nullptr, paint() is always used.
    virtual QWidget *createSurface(QWidget *parent, std::function<RenderScene()> scene,
                                   std::function<void()> failed)
    {
        Q_UNUSED(parent);
        Q_UNUSED(scene);
        Q_UNUSED(failed);
        return nullptr;
    }
};

} // namespace igusado::igusa
