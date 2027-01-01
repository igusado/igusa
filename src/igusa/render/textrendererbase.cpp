// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/detail/textrendererbase.h>

#include <igusado/igusa/common/qtstring.h>

#include <QFontDatabase>
#include <QFontInfo>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <utility>

namespace igusado::igusa {

namespace {

constexpr double textMargin = 4;
constexpr double numberPadding = 8;

bool isControl(char32_t c)
{
    return (c < 0x20 && c != '\t') || (c >= 0x7F && c < 0xA0);
}

QColor pick(const QColor &color, const QColor &fallback)
{
    return color.isValid() ? color : fallback;
}

QColor mix(const QColor &a, const QColor &b, double ratio)
{
    return QColor::fromRgbF(static_cast<float>(a.redF() * (1 - ratio) + b.redF() * ratio),
                            static_cast<float>(a.greenF() * (1 - ratio) + b.greenF() * ratio),
                            static_cast<float>(a.blueF() * (1 - ratio) + b.blueF() * ratio));
}

// 縦の破線や点線を、四角形に分けて lines に加える。thickness は線の太さで、模様の長さの単位にもなる
void addVerticalLine(double x, double top, double bottom, double thickness, GuideLineStyle style,
                     std::vector<QRectF> &lines)
{
    if (style == GuideLineStyle::Solid) {
        lines.emplace_back(x, top, thickness, bottom - top);
        return;
    }
    // 線と、その後の間の長さ
    std::vector<std::pair<int, int>> pattern;
    if (style == GuideLineStyle::Dash)
        pattern = {{4, 3}};
    else if (style == GuideLineStyle::Dot)
        pattern = {{1, 2}};
    else
        pattern = {{5, 2}, {1, 2}};
    for (double y = top; y < bottom;) {
        for (const auto &[line, gap] : pattern) {
            if (y < bottom)
                lines.emplace_back(x, y, thickness, std::min(line * thickness, bottom - y));
            y += (line + gap) * thickness;
        }
    }
}

} // namespace

RenderOptions withDefaultColors(RenderOptions options, const QPalette &palette)
{
    RenderOptions &o = options;
    o.textColor = pick(o.textColor, palette.color(QPalette::Text));
    o.backgroundColor = pick(o.backgroundColor, palette.color(QPalette::Base));
    o.lineNumberColor = pick(o.lineNumberColor, mix(o.textColor, o.backgroundColor, 0.45));
    o.lineNumberBackgroundColor = pick(o.lineNumberBackgroundColor,
                                       mix(o.backgroundColor, o.textColor, 0.05));
    o.markColor = pick(o.markColor, mix(o.textColor, o.backgroundColor, 0.6));
    o.caretColor = pick(o.caretColor, o.textColor);
    o.selectionColor = pick(o.selectionColor, palette.color(QPalette::Highlight));
    o.selectedTextColor = pick(o.selectedTextColor, palette.color(QPalette::HighlightedText));
    o.caretLineColor = pick(o.caretLineColor, mix(o.backgroundColor, o.selectionColor, 0.12));
    o.caretLineNumberColor = pick(o.caretLineNumberColor, o.caretLineColor);
    o.lineGuideColor = pick(o.lineGuideColor, mix(o.selectionColor, o.textColor, 0.3));
    o.lineGuideNumberColor = pick(o.lineGuideNumberColor,
                                  mix(o.lineNumberBackgroundColor, o.selectionColor, 0.35));
    o.wrapGuideLineColor = pick(o.wrapGuideLineColor, mix(o.backgroundColor, o.textColor, 0.25));
    o.wrapGuideAreaColor = pick(o.wrapGuideAreaColor, mix(o.backgroundColor, o.textColor, 0.07));
    o.tabGuideLineColor = pick(o.tabGuideLineColor, mix(o.backgroundColor, o.textColor, 0.15));
    o.tabGuideAreaColor = pick(o.tabGuideAreaColor, mix(o.backgroundColor, o.textColor, 0.04));
    o.highlightColor = pick(o.highlightColor, mix(o.backgroundColor, QColor(255, 165, 0), 0.4));
    return options;
}

struct TextRendererBase::Colors
{
    QColor text;
    QColor background;
    QColor number;
    QColor numberBackground;
    QColor mark;
    QColor markBackground;
    QColor caret;
    QColor caretLine;
    QColor caretLineNumber;
    QColor lineGuide;
    QColor lineGuideNumber;
    QColor wrapGuideLine;
    QColor wrapGuideArea;
    QColor tabGuideLine;
    QColor tabGuideArea;
    QColor selection;
    QColor selectedText;
    QColor highlight;
};

// 描画する表示行の、文字と装飾の位置。x は行頭からの距離
struct TextRendererBase::Row
{
    struct Placed
    {
        TextCluster cluster;
        double x;
        double advance;
        const IInlineObject *object;
        bool code; // コード用のフォントで表示する
    };
    struct Style // 位置は表示行の先頭から
    {
        std::size_t begin;
        std::size_t end;
        const TextStyle *style;
    };

    const RenderRow &item;
    std::string text{};
    double origin = 0; // 行頭の x 座標
    double baseline = 0;
    std::vector<Placed> placed{}; // 見える範囲の文字
    std::vector<Style> styles{};
    double endX = 0; // 調べた範囲の右端
    bool reachedEnd = false;
    // 選択範囲のうち、この行の部分
    TextOffset selectedFrom = 0;
    TextOffset selectedTo = 0;

    const ComposedRow *composed() const { return item.composed ? &*item.composed : nullptr; }
    // 位置の x 座標。見える範囲の外は、範囲のすぐ外側に丸める
    double xOf(std::size_t relative) const
    {
        for (const Placed &p : placed) {
            if (relative < p.cluster.begin + p.cluster.length)
                return p.x;
        }
        return endX;
    }
    bool isSelected(const Placed &p) const
    {
        const TextOffset offset = item.row.start + static_cast<TextOffset>(p.cluster.begin);
        return !composed() && offset >= selectedFrom && offset < selectedTo;
    }
};

struct TextRendererBase::Line
{
    QRectF rect;
    QColor color;
};

QString TextRendererBase::displayText(std::string_view cluster, char32_t codepoint)
{
    if (isControl(codepoint)) {
        if (codepoint >= 0x80)
            return QStringLiteral("<%1>").arg(static_cast<uint>(codepoint), 0, 16).toUpper();
        // U+2400〜 の記号は、普通の大きさの文字では読めない
        return QStringLiteral("^") + QChar(static_cast<char16_t>(codepoint ^ 0x40));
    }
    return toQString(cluster);
}

void TextRendererBase::setDefaultOptions()
{
    RenderOptions options;
    options.font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    // システムの設定 (Windows では9ポイント) のままでは小さい。
    // macOS では1ポイントが1ピクセルなので、同じポイント数でもほかの OS より小さく見える
#ifdef Q_OS_MACOS
    constexpr double minimumSize = 13;
#else
    constexpr double minimumSize = 11;
#endif
    if (QFontInfo(options.font).pointSizeF() < minimumSize)
        options.font.setPointSizeF(minimumSize);
    setOptions(options);
}

void TextRendererBase::setOptions(const RenderOptions &options)
{
    m_options = options;
    setMetrics(options.font, false);
    if (options.codeFont)
        setMetrics(*options.codeFont, true);
    else
        m_code = {};
    m_digitWidth = 0;
    for (char digit = '0'; digit <= '9'; ++digit)
        m_digitWidth = std::max(m_digitWidth, advance({&digit, 1}, static_cast<char32_t>(digit)));
}

void TextRendererBase::setMetrics(const QFont &font, bool code)
{
    FontMetrics &metrics = code ? m_code : m_body;
    metrics.bmpAdvances.assign(0x10000, -1.0f);
    metrics.otherAdvances.clear();

    const FontExtent extent = prepareFont(font, code);
    const double height = std::ceil(extent.ascent + extent.descent);
    const double natural = std::ceil(extent.ascent + extent.descent
                                     + std::max(0.0, extent.leading));
    metrics.rowHeight = std::max(1.0, natural + m_options.extraLineSpacing);
    // 行間は文字の上下に分ける
    metrics.ascent = extent.ascent + std::floor((natural - height) / 2)
        + (metrics.rowHeight - natural) / 2;
    metrics.tabWidth = std::max(1.0, cachedAdvance(" ", ' ', code)
                                         * std::max(1, m_options.tabColumns));
}

double TextRendererBase::advance(std::string_view cluster, char32_t codepoint) const
{
    return cachedAdvance(cluster, codepoint, false);
}

double TextRendererBase::codeAdvance(std::string_view cluster, char32_t codepoint) const
{
    return cachedAdvance(cluster, codepoint, hasCodeFont());
}

double TextRendererBase::cachedAdvance(std::string_view cluster, char32_t codepoint,
                                       bool code) const
{
    const FontMetrics &metrics = code ? m_code : m_body;
    const std::size_t codeLength = codepoint < 0x80 ? 1 : codepoint < 0x800 ? 2 : 3;
    if (codepoint < 0x10000 && cluster.size() == codeLength) {
        float &cached = metrics.bmpAdvances[codepoint];
        if (cached < 0)
            cached = static_cast<float>(measureCluster(cluster, codepoint, code));
        return cached;
    }
    const auto [entry, inserted] = metrics.otherAdvances.try_emplace(std::string(cluster), 0.0f);
    if (inserted)
        entry->second = static_cast<float>(measureCluster(cluster, codepoint, code));
    return entry->second;
}

double TextRendererBase::textLeft(std::int64_t lineCount) const
{
    if (!m_options.showLineNumbers)
        return textMargin;
    const auto digits = std::max<std::size_t>(3, std::to_string(lineCount).size());
    return std::ceil(static_cast<double>(digits) * m_digitWidth + numberPadding * 2) + textMargin;
}

class TextRendererBase::PainterCanvas final : public Canvas
{
public:
    PainterCanvas(const TextRendererBase &renderer, QPainter &painter)
        : m_renderer(renderer)
        , m_painter(painter)
    {
        m_painter.save();
    }
    ~PainterCanvas() override { m_painter.restore(); }

    void setClip(const QRectF &clip) override
    {
        m_painter.restore();
        m_painter.save();
        m_painter.setClipRect(clip, Qt::IntersectClip);
    }
    void fillRect(const QRectF &rect, const QColor &color) override
    {
        m_painter.fillRect(rect, color);
    }
    void drawLines(const std::vector<QRectF> &lines, const QColor &color) override
    {
        for (const QRectF &line : lines)
            m_painter.fillRect(line, color);
    }
    void drawText(const std::vector<TextLayer> &layers) override
    {
        m_painter.save();
        m_renderer.drawText(m_painter, layers);
        m_painter.restore();
    }
    void drawObject(const IInlineObject &object, const QRectF &rect,
                    const QPalette &palette) override
    {
        m_painter.save();
        object.paint(m_painter, rect, palette);
        m_painter.restore();
    }
    double pixelRatio() const override
    {
        const double scale = m_painter.deviceTransform().m11();
        return scale > 0 ? scale : m_painter.device()->devicePixelRatioF();
    }

private:
    const TextRendererBase &m_renderer;
    QPainter &m_painter;
};

void TextRendererBase::paint(QPainter &painter, const RenderScene &scene) const
{
    PainterCanvas canvas(*this, painter);
    paintScene(canvas, scene);
}

void TextRendererBase::paintScene(Canvas &canvas, const RenderScene &scene) const
{
    const RenderOptions resolved = withDefaultColors(m_options, scene.palette);
    Colors colors;
    colors.text = resolved.textColor;
    colors.background = resolved.backgroundColor;
    colors.number = resolved.lineNumberColor;
    colors.numberBackground = resolved.lineNumberBackgroundColor;
    colors.mark = resolved.markColor;
    colors.markBackground = resolved.markBackgroundColor;
    colors.caret = resolved.caretColor;
    colors.selection = resolved.selectionColor;
    colors.caretLine = resolved.caretLineColor;
    colors.caretLineNumber = resolved.caretLineNumberColor;
    colors.lineGuide = resolved.lineGuideColor;
    colors.lineGuideNumber = resolved.lineGuideNumberColor;
    colors.wrapGuideLine = resolved.wrapGuideLineColor;
    colors.wrapGuideArea = resolved.wrapGuideAreaColor;
    colors.tabGuideLine = resolved.tabGuideLineColor;
    colors.tabGuideArea = resolved.tabGuideAreaColor;
    colors.selectedText = resolved.selectedTextColor;
    colors.highlight = resolved.highlightColor;

    const QRectF area(QPointF(0, 0), scene.size);
    const double left = textLeft(scene.reader->lineCount());
    const double clipLeft = m_options.showLineNumbers ? left - textMargin : 0;
    const QRectF textArea(clipLeft, 0, area.width() - clipLeft, area.height());
    canvas.setClip(area);
    canvas.fillRect(area, colors.background);
    if (m_options.showLineNumbers)
        canvas.fillRect(QRectF(0, 0, clipLeft, area.height()), colors.numberBackground);
    canvas.setClip(textArea);
    paintGuideAreas(canvas, textArea, left - scene.scrollX, colors);
    canvas.setClip(area);

    std::vector<Row> rows;
    rows.reserve(scene.rows.size());
    for (const RenderRow &item : scene.rows)
        rows.push_back(layOut(scene, item, left));

    // 文字はまとめて描く。文字列は rows と numbers が持つ
    std::vector<TextLayer> layers;
    layers.push_back({textArea, {}});
    std::vector<Line> lines;
    for (const Row &row : rows)
        collectText(scene, row, colors, canvas.pixelRatio(), layers.front().items, lines);

    if (m_options.highlightCaretLine) {
        const std::int64_t caretLine = scene.reader->lineAt(scene.selection.caret);
        for (const Row &row : rows) {
            if (row.item.row.line != caretLine)
                continue;
            canvas.fillRect(QRectF(clipLeft, row.item.top, textArea.width(), row.item.height),
                            colors.caretLine);
            if (m_options.highlightCaretLineNumber && clipLeft > 0) {
                canvas.fillRect(QRectF(0, row.item.top, clipLeft, row.item.height),
                                colors.caretLineNumber);
            }
        }
    }
    const bool hasGuide = m_options.showLineGuide && m_options.showLineNumbers
        && scene.guideLine >= 0;
    for (const Row &row : rows) {
        if (hasGuide && row.item.row.line == scene.guideLine) {
            canvas.fillRect(QRectF(0, row.item.top, clipLeft, row.item.height),
                            colors.lineGuideNumber);
        }
    }
    canvas.setClip(textArea);
    paintGuideLines(canvas, textArea, left - scene.scrollX, colors);
    for (const Row &row : rows)
        paintBackground(canvas, scene, row, colors);
    for (const Row &row : rows) {
        // 折り返した行では、最後の表示行の下に引く
        if (!hasGuide || row.item.row.line != scene.guideLine || !row.item.row.isLastOfLine)
            continue;
        const double ratio = canvas.pixelRatio();
        const double thickness = std::max(1.0, std::round(ratio)) / ratio;
        const double bottom = std::round((row.item.top + row.item.height) * ratio) / ratio;
        canvas.fillRect(QRectF(clipLeft, bottom - thickness, textArea.width(), thickness),
                        colors.lineGuide);
    }
    for (const Line &line : lines)
        canvas.fillRect(line.rect, line.color);

    std::vector<std::string> numbers;
    if (m_options.showLineNumbers) {
        numbers.reserve(rows.size());
        layers.push_back({area, {}});
        for (const Row &row : rows) {
            if (!row.item.row.isFirstOfLine)
                continue;
            const std::string &number = numbers.emplace_back(
                std::to_string(row.item.row.line + 1));
            double x = clipLeft - numberPadding;
            for (const char &digit : number)
                x -= advance({&digit, 1}, static_cast<char32_t>(digit));
            for (const char &digit : number) {
                TextItem item;
                item.cluster = {&digit, 1};
                item.codepoint = static_cast<char32_t>(digit);
                item.x = x;
                item.baseline = row.baseline;
                item.advance = advance(item.cluster, item.codepoint);
                item.color = colors.number;
                x += item.advance;
                layers.back().items.push_back(item);
            }
        }
    }
    canvas.setClip(area);
    canvas.drawText(layers);
    canvas.setClip(textArea);
    for (const Row &row : rows)
        paintForeground(canvas, scene, row, colors);
}

double TextRendererBase::wrapGuideOffset() const
{
    if (m_options.wrapGuideUnit == GuideUnit::Pixels)
        return std::max(0.0, m_options.wrapGuidePixels);
    const double width = m_options.wrapGuideUnit == GuideUnit::FullWidthCharacters
        ? advance("\u3000", 0x3000)
        : advance(" ", ' ');
    return std::max(0, m_options.wrapGuideCharacters) * width;
}

void TextRendererBase::paintGuideAreas(Canvas &canvas, const QRectF &area, double origin,
                                       const Colors &colors) const
{
    const int count = m_options.tabGuideCount;
    if (m_options.tabGuide == GuideShape::Area) {
        const double width = tabWidth();
        auto index = static_cast<std::int64_t>(
            std::max(0.0, std::floor((area.left() - origin) / width)));
        // 番号は0から数えるので、奇数番目は偶数になる
        if ((index % 2 == 0) != (m_options.tabGuideAreas == TabGuideAreas::Odd))
            ++index;
        for (; count <= 0 || index < count; index += 2) {
            const double x = origin + static_cast<double>(index) * width;
            if (x >= area.right())
                break;
            canvas.fillRect(QRectF(x, area.top(), width, area.height()), colors.tabGuideArea);
        }
    }
    if (m_options.wrapGuide == GuideShape::Area) {
        const double x = std::max(area.left(), origin + wrapGuideOffset());
        if (x < area.right()) {
            canvas.fillRect(QRectF(x, area.top(), area.right() - x, area.height()),
                            colors.wrapGuideArea);
        }
    }
}

void TextRendererBase::paintGuideLines(Canvas &canvas, const QRectF &area, double origin,
                                       const Colors &colors) const
{
    const double ratio = canvas.pixelRatio();
    const double thickness = std::max(1.0, std::round(ratio)) / ratio;
    std::vector<QRectF> lines;
    const auto add = [&](double x, GuideLineStyle style) {
        addVerticalLine(std::round(x * ratio) / ratio, area.top(), area.bottom(), thickness, style,
                        lines);
    };
    if (m_options.tabGuide == GuideShape::Line) {
        const double width = tabWidth();
        const int count = m_options.tabGuideCount;
        for (double index = std::max(1.0, std::floor((area.left() - origin) / width));
             count <= 0 || index <= count; ++index) {
            const double x = origin + index * width;
            if (x >= area.right())
                break;
            add(x, m_options.tabGuideLineStyle);
        }
        canvas.drawLines(lines, colors.tabGuideLine);
        lines.clear();
    }
    if (m_options.wrapGuide == GuideShape::Line) {
        const double x = origin + wrapGuideOffset();
        if (x + thickness > area.left() && x < area.right()) {
            add(x, m_options.wrapGuideLineStyle);
            canvas.drawLines(lines, colors.wrapGuideLine);
        }
    }
}

TextRendererBase::Row TextRendererBase::layOut(const RenderScene &scene, const RenderRow &item,
                                               double left) const
{
    const DisplayRow &row = item.row;
    Row result{item};
    const ComposedRow *composed = result.composed();
    result.text = composed ? composed->text : scene.reader->text(row.start, row.end - row.start);
    result.origin = left - scene.scrollX;
    result.baseline = item.top + item.ascent;
    result.selectedFrom = std::max(std::min(scene.selection.anchor, scene.selection.caret),
                                   row.start);
    result.selectedTo = std::min(std::max(scene.selection.anchor, scene.selection.caret), row.end);

    const PlacedObjects &objects = composed ? composed->objects : scene.objects;
    const TextOffset objectBase = composed ? 0 : row.start;
    // クラスタの位置にあるオブジェクト
    const auto objectOf = [&](const TextCluster &cluster) -> const IInlineObject * {
        if (cluster.codepoint != objectCodepoint)
            return nullptr;
        const TextOffset offset = objectBase + static_cast<TextOffset>(cluster.begin);
        const auto found = std::partition_point(
            objects.begin(), objects.end(),
            [offset](const PlacedObject &o) { return o.offset < offset; });
        return found != objects.end() && found->offset == offset ? found->object.get() : nullptr;
    };
    if (composed) {
        for (const StyleSpan &span : composed->styles) {
            result.styles.push_back({static_cast<std::size_t>(span.offset),
                                     static_cast<std::size_t>(span.end()), &span.style});
        }
    } else {
        auto span = std::partition_point(
            scene.styles.begin(), scene.styles.end(),
            [&row](const StyleSpan &s) { return s.end() <= row.start; });
        for (; span != scene.styles.end() && span->offset < row.end; ++span) {
            result.styles.push_back(
                {static_cast<std::size_t>(std::max(span->offset, row.start) - row.start),
                 static_cast<std::size_t>(std::min(span->end(), row.end) - row.start),
                 &span->style});
        }
    }
    std::vector<TextRange> codeRanges;
    for (const Row::Style &s : result.styles) {
        if (s.style->codeFont && hasCodeFont()) {
            codeRanges.push_back({static_cast<TextOffset>(s.begin),
                                  static_cast<TextOffset>(s.end)});
        }
    }
    const RowMeasurer measurer(*this, item.scale, std::move(codeRanges));
    const double visibleLeft = scene.scrollX - left;
    const double visibleRight = visibleLeft + scene.size.width();
    const std::string &text = result.text;
    double x = 0;
    std::size_t at = 0;
    while (at < text.size() && x <= visibleRight) {
        const TextCluster cluster = nextCluster(text, at);
        const IInlineObject *object = objectOf(cluster);
        const double width = object ? object->size().width() : measurer.advance(text, cluster, x);
        if (x + width >= visibleLeft)
            result.placed.push_back({cluster, x, width, object, measurer.isCode(at)});
        x += width;
        at += cluster.length;
    }
    result.endX = x;
    result.reachedEnd = at >= text.size();

    return result;
}

bool TextRendererBase::isMarkShown(char32_t c) const
{
    switch (c) {
    case ' ':
        return m_options.showSpaces;
    case '\t':
        return m_options.showTabs;
    case 0x3000:
        return m_options.showFullWidthSpaces;
    default:
        return isControl(c) && m_options.showControlCharacters;
    }
}

std::string_view TextRendererBase::endMark(const RenderScene &scene, const Row &row) const
{
    const DisplayRow &display = row.item.row;
    if (!display.isLastOfLine || !row.reachedEnd)
        return {};
    if (display.end >= scene.reader->size())
        return m_options.showEndOfFile ? endOfFileMark : std::string_view();
    if (!m_options.showLineBreaks)
        return {};
    const std::string ending = scene.reader->text(display.end, 2);
    if (!m_options.distinguishLineBreaks || ending == "\r\n")
        return "↵";
    return ending.front() == '\n' ? "↓" : "←";
}

double TextRendererBase::endMarkWidth(std::string_view mark, double scale) const
{
    double width = 0;
    for (std::size_t at = 0; at < mark.size();) {
        const TextCluster letter = nextCluster(mark, at);
        width += advance(mark.substr(at, letter.length), letter.codepoint) * scale;
        at += letter.length;
    }
    return width;
}

void TextRendererBase::paintBackground(Canvas &canvas, const RenderScene &scene, const Row &row,
                                       const Colors &colors) const
{
    const RenderRow &item = row.item;
    const DisplayRow &display = item.row;
    const auto fill = [&](double x1, double x2, const QColor &color) {
        canvas.fillRect(QRectF(row.origin + x1, item.top, x2 - x1, item.height), color);
    };
    for (const Row::Style &s : row.styles) {
        if (s.style->background.isValid())
            fill(row.xOf(s.begin), row.xOf(s.end), s.style->background);
    }
    const bool breakSelected = !row.composed() && display.isLastOfLine
        && std::min(scene.selection.anchor, scene.selection.caret) <= display.end
        && std::max(scene.selection.anchor, scene.selection.caret) > display.end;
    if (colors.markBackground.isValid()) {
        for (const Row::Placed &p : row.placed) {
            if (!p.object && isMarkShown(p.cluster.codepoint))
                fill(p.x, p.x + p.advance, colors.markBackground);
        }
        const std::string_view mark = endMark(scene, row);
        if (!mark.empty() && !breakSelected)
            fill(row.endX, row.endX + endMarkWidth(mark, item.scale), colors.markBackground);
    }
    if (const ComposedRow *composed = row.composed()) {
        for (const CompositionSegment &segment : composed->segments) {
            if (segment.backgroundColor.isValid())
                fill(row.xOf(segment.begin), row.xOf(segment.end), segment.backgroundColor);
        }
        if (composed->begin < composed->end) {
            const double x1 = row.xOf(composed->begin);
            canvas.fillRect(QRectF(row.origin + x1, item.top + item.height - 1,
                                    row.xOf(composed->end) - x1, 1),
                             colors.text);
        }
        return;
    }
    for (const TextRange &range : scene.highlights) {
        const TextOffset start = std::max(range.start, display.start);
        const TextOffset end = std::min(range.end, display.end);
        if (start < end) {
            fill(row.xOf(static_cast<std::size_t>(start - display.start)),
                 row.xOf(static_cast<std::size_t>(end - display.start)), colors.highlight);
        }
    }
    if (row.selectedFrom < row.selectedTo || breakSelected) {
        double x2 = row.xOf(static_cast<std::size_t>(row.selectedTo - display.start));
        if (breakSelected)
            x2 += m_digitWidth; // 改行も選択していることを示す
        fill(row.xOf(static_cast<std::size_t>(row.selectedFrom - display.start)), x2,
             colors.selection);
    }
}

// 棒線の長さを変えられるように、文字ではなく四角形で描く。すべて描く先のピクセルに合わせる
void TextRendererBase::addTabArrow(double left, double right, double baseline, double scale,
                                   double pixelRatio, const QColor &color,
                                   std::vector<Line> &lines) const
{
    const auto pixels = [pixelRatio](double value) {
        return static_cast<int>(std::lround(value * pixelRatio));
    };
    const auto add = [&](int x, int y, int width, int height) {
        lines.push_back({QRectF(x / pixelRatio, y / pixelRatio, width / pixelRatio,
                                height / pixelRatio),
                         color});
    };
    const int margin = std::max(1, pixels(1)); // 続くタブの矢印とくっつかないようにする
    const int from = pixels(left) + margin;
    const int to = pixels(right) - margin;
    const int thickness = std::max(1, pixels(m_body.rowHeight * scale / 16));
    const int head = std::max(2, pixels(m_body.rowHeight * scale / 6));
    const int y = pixels(baseline - m_body.ascent * scale * 0.2) - thickness / 2;
    if (to <= from)
        return;
    add(from, y, to - from, thickness);
    for (int i = 1; i <= head && to - thickness - i >= from; ++i) {
        add(to - thickness - i, y - i, thickness, thickness);
        add(to - thickness - i, y + i, thickness, thickness);
    }
}

// 全角の空白の記号。フォントによって大きさや幅が違わないように、四角形で描く
void TextRendererBase::addSpaceBox(double left, double width, double baseline, double scale,
                                   double pixelRatio, const QColor &color,
                                   std::vector<Line> &lines) const
{
    const auto pixels = [pixelRatio](double value) {
        return static_cast<int>(std::lround(value * pixelRatio));
    };
    const auto add = [&](int x, int y, int w, int h) {
        lines.push_back({QRectF(x / pixelRatio, y / pixelRatio, w / pixelRatio, h / pixelRatio),
                         color});
    };
    const int thickness = std::max(1, pixels(m_body.rowHeight * scale / 24));
    const int size = std::max(thickness * 3, pixels(width * 0.7));
    const int x = pixels(left + width / 2) - size / 2;
    const int y = pixels(baseline - width * 0.38) - size / 2; // 全角の文字の中央
    add(x, y, size, thickness);
    add(x, y + size - thickness, size, thickness);
    add(x, y + thickness, thickness, size - thickness * 2);
    add(x + size - thickness, y + thickness, thickness, size - thickness * 2);
}

// left と right は行頭 (origin) からの距離。波の位置も行頭から決めるので、続く文字の波はつながり、
// スクロールしても形が変わらない
void TextRendererBase::addWave(double origin, double left, double right, double baseline,
                               double scale, double pixelRatio, const QColor &color,
                               std::vector<Line> &lines) const
{
    const auto pixels = [pixelRatio](double value) {
        return static_cast<int>(std::lround(value * pixelRatio));
    };
    const int thickness = std::max(1, pixels(m_body.rowHeight * scale / 20));
    const int swing = thickness * 2;
    // 斜めの線なので、縦に少し長くして太さをそろえる
    const int height = static_cast<int>(std::lround(thickness * 1.4));
    // 次の行にはみ出さないようにする
    const int bottom = pixels(baseline + (m_body.rowHeight - m_body.ascent) * scale);
    const int top = std::min(pixels(baseline) + thickness, bottom - swing - height);
    const int start = pixels(origin);
    const int end = pixels(right);
    for (int x = pixels(left); x < end; ++x) {
        const int y = top + std::abs(x % (swing * 2) - swing);
        lines.push_back({QRectF((start + x) / pixelRatio, y / pixelRatio, 1 / pixelRatio,
                                height / pixelRatio),
                         color});
    }
}

void TextRendererBase::collectText(const RenderScene &scene, const Row &row, const Colors &colors,
                                   double pixelRatio, std::vector<TextItem> &items,
                                   std::vector<Line> &lines) const
{
    const ComposedRow *composed = row.composed();
    const double scale = row.item.scale;
    // mark は、描き終わるまで残る文字列 (リテラルなど) であること
    const auto addMark = [&](std::string_view mark, char32_t c, double x, double width,
                             TabMark place = TabMark::Center) {
        const double markWidth = advance(mark, c) * scale;
        const double space = width - markWidth;
        const double shift = place == TabMark::Left ? 0
            : place == TabMark::Right               ? space
                                                    : space / 2;
        items.push_back({mark, c, row.origin + x + shift, row.baseline, markWidth, scale, 0,
                         colors.mark});
    };
    std::size_t nextStyle = 0;
    for (const Row::Placed &p : row.placed) {
        if (p.object)
            continue;
        while (nextStyle < row.styles.size() && row.styles[nextStyle].end <= p.cluster.begin)
            ++nextStyle;
        const TextStyle *style
            = nextStyle < row.styles.size() && row.styles[nextStyle].begin <= p.cluster.begin
            ? row.styles[nextStyle].style
            : nullptr;
        QColor color = row.isSelected(p) ? colors.selectedText
            : style && style->color.isValid() ? style->color
                                              : colors.text;
        if (composed) {
            for (const CompositionSegment &segment : composed->segments) {
                if (p.cluster.begin >= segment.begin && p.cluster.begin < segment.end
                    && segment.textColor.isValid()) {
                    color = segment.textColor;
                    break;
                }
            }
        }
        if (style && (style->underline || style->strikeOut)) {
            const double thickness = std::max(1.0, std::round(m_body.rowHeight * scale / 16));
            const auto addLine = [&](double y) {
                lines.push_back(
                    {QRectF(row.origin + p.x, std::round(y), p.advance, thickness), color});
            };
            if (style->underline)
                addLine(row.baseline + thickness);
            if (style->strikeOut)
                addLine(row.baseline - m_body.ascent * scale * 0.3);
        }
        // 誤りなどを示すので、選択していても色を変えない
        if (style && style->waveUnderline.isValid()) {
            addWave(row.origin, p.x, p.x + p.advance, row.baseline, scale, pixelRatio,
                    style->waveUnderline, lines);
        }
        const char32_t c = p.cluster.codepoint;
        if (c == '\t' || c == ' ' || c == 0x3000) {
            if (!isMarkShown(c)) {
                // 何も描かない
            } else if (c == '\t') {
                if (m_options.tabMark == TabMark::Stretch) {
                    const double x = row.origin + p.x;
                    addTabArrow(x, x + p.advance, row.baseline, scale, pixelRatio, colors.mark,
                                lines);
                } else {
                    addMark("→", U'→', p.x, p.advance, m_options.tabMark);
                }
            } else if (c == ' ') {
                addMark("·", U'·', p.x, p.advance);
            } else {
                addSpaceBox(row.origin + p.x, p.advance, row.baseline, scale, pixelRatio,
                            colors.mark, lines);
            }
            // 空白に付いた結合文字は描く必要がある
            if (p.cluster.length <= (c == 0x3000 ? 3u : 1u))
                continue;
        }
        if (isControl(c)) {
            if (!isMarkShown(c))
                continue;
            color = colors.mark;
        }
        TextItem item;
        item.cluster = std::string_view(row.text).substr(p.cluster.begin, p.cluster.length);
        item.codepoint = c;
        item.x = row.origin + p.x;
        item.baseline = row.baseline;
        item.advance = p.advance;
        item.scale = scale;
        if (style && style->bold)
            item.face |= Bold;
        if (style && style->italic)
            item.face |= Italic;
        if (p.code)
            item.face |= Code;
        item.color = color;
        items.push_back(item);
    }

    const std::string_view mark = endMark(scene, row);
    double x = row.endX;
    for (std::size_t at = 0; at < mark.size();) {
        const TextCluster letter = nextCluster(mark, at);
        const std::string_view text = mark.substr(at, letter.length);
        const double width = advance(text, letter.codepoint) * scale;
        addMark(text, letter.codepoint, x, width);
        x += width;
        at += letter.length;
    }
}

void TextRendererBase::paintForeground(Canvas &canvas, const RenderScene &scene, const Row &row,
                                       const Colors &colors) const
{
    const RenderRow &item = row.item;
    for (const Row::Placed &p : row.placed) {
        if (!p.object)
            continue;
        const QRectF rect(QPointF(row.origin + p.x, row.baseline - p.object->ascent()),
                          p.object->size());
        canvas.drawObject(*p.object, rect, scene.palette);
        if (row.isSelected(p)) {
            QColor cover = colors.selection;
            cover.setAlphaF(0.4f);
            canvas.fillRect(rect, cover);
        }
    }
    if (!scene.caretVisible || !item.hasCaret)
        return;

    const ComposedRow *composed = row.composed();
    const auto relative = composed
        ? composed->caret
        : static_cast<std::size_t>(scene.selection.caret - item.row.start);
    double width = m_digitWidth;
    for (const Row::Placed &p : row.placed) {
        if (relative >= p.cluster.begin && relative < p.cluster.begin + p.cluster.length)
            width = p.advance;
    }
    const double x = row.origin + row.xOf(relative);
    // オブジェクトで高くなった行でも、文字の高さで描く
    const double top = row.baseline - m_body.ascent * item.scale;
    const double height = m_body.rowHeight * item.scale;
    switch (m_options.caretShape) {
    case CaretShape::Line:
        canvas.fillRect(QRectF(x, top, m_options.caretWidth, height), colors.caret);
        break;
    case CaretShape::Underline:
        canvas.fillRect(QRectF(x, top + height - m_options.caretWidth, width,
                                m_options.caretWidth),
                         colors.caret);
        break;
    case CaretShape::Block: {
        QColor translucent = colors.caret;
        translucent.setAlphaF(0.4f); // 下の文字が読めるようにする
        canvas.fillRect(QRectF(x, top, width, height), translucent);
        break;
    }
    }
}

} // namespace igusado::igusa
