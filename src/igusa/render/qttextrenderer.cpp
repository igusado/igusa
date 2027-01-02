// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/render/qttextrenderer.h>

#include <QFontMetricsF>
#include <QPainter>
#include <QTextLayout>

#include <algorithm>
#include <cmath>

namespace igusado::igusa {

namespace {

// まとめて描ける文字の種類。空白や数字、「—」や引用符などの記号は、日本語と続けて描くと、
// 日本語用のフォントや字形になって幅が変わることがある。1文字ずつ測った幅と合うように区切る
enum class RunKind { Latin, Symbol, Other };

RunKind runKind(char32_t codepoint)
{
    if (codepoint < 0x250)
        return RunKind::Latin;
    return codepoint < 0x3000 ? RunKind::Symbol : RunKind::Other;
}

} // namespace

QtTextRenderer::QtTextRenderer()
{
    setDefaultOptions();
}

TextRendererBase::FontExtent QtTextRenderer::prepareFont(const QFont &font, bool code)
{
    QFont &prepared = m_fonts[code ? 1 : 0];
    prepared = font;
    prepared.setKerning(false);
    for (const QFont::Tag feature : {QFont::Tag("liga"), QFont::Tag("clig"), QFont::Tag("calt")})
        prepared.setFeature(feature, 0);
    m_fontSets.clear();
    // 行の寸法は、指定したフォントと、文字がないときに使われる代わりのフォントの大きい方になる
    QTextLayout layout(QStringLiteral("あ漢"), prepared);
    layout.beginLayout();
    const QTextLine line = layout.createLine();
    layout.endLayout();
    return {line.ascent(), line.descent(), line.leading()};
}

double QtTextRenderer::measureCluster(std::string_view cluster, char32_t codepoint,
                                      bool code) const
{
    return QFontMetricsF(m_fonts[code ? 1 : 0]).horizontalAdvance(displayText(cluster, codepoint));
}

const QtTextRenderer::FontSet &QtTextRenderer::fontSet(double scale) const
{
    const auto [entry, inserted] = m_fontSets.try_emplace(scale);
    FontSet &set = entry->second;
    if (!inserted)
        return set;
    for (std::size_t i = 0; i < (hasCodeFont() ? faceCount : Code); ++i) {
        const QFont &base = m_fonts[(i & Code) ? 1 : 0];
        const QFontMetricsF regular(base);
        QFont &font = set.fonts[i];
        font = base;
        if (scale != 1 && font.pointSizeF() > 0)
            font.setPointSizeF(font.pointSizeF() * scale);
        else if (scale != 1)
            font.setPixelSize(std::max(1, static_cast<int>(std::lround(font.pixelSize() * scale))));
        // 「Regular」などのスタイル名は太字や斜体の指定より優先されるので、消しておく
        if (i & (Bold | Italic))
            font.setStyleName({});
        if (i & Bold)
            font.setBold(true);
        if (i & Italic)
            font.setItalic(true);
        const QFontMetricsF styled(font);
        set.sameWidth[i] = true;
        for (const char16_t c : {u'i', u'W', u'0', u'あ', u'漢'}) {
            const QString sample{QChar(c)};
            if (std::abs(styled.horizontalAdvance(sample)
                         - regular.horizontalAdvance(sample) * scale) > 0.01) {
                set.sameWidth[i] = false;
            }
        }
    }
    return set;
}

void QtTextRenderer::drawText(QPainter &painter, const std::vector<TextLayer> &layers) const
{
    for (const TextLayer &layer : layers) {
        painter.save();
        painter.setClipRect(layer.clip, Qt::IntersectClip);
        // 同じ色とフォントで続く文字をまとめて描く
        QString run;
        const TextItem *first = nullptr;
        const FontSet *fonts = nullptr;
        double endX = 0;
        RunKind kind = RunKind::Latin;
        int clusters = 0;
        const auto flush = [&] {
            if (!run.isEmpty()) {
                painter.setPen(first->color);
                painter.setFont(fonts->fonts[first->face]);
                painter.drawText(QPointF(first->x, first->baseline), run);
                run.clear();
            }
            clusters = 0;
        };
        for (const TextItem &item : layer.items) {
            const RunKind itemKind = runKind(item.codepoint);
            // 幅の誤差がたまらないように、長く続くときも区切る
            if (!run.isEmpty()
                && (item.color != first->color || item.face != first->face
                    || item.scale != first->scale || item.baseline != first->baseline
                    || itemKind != kind || std::abs(item.x - endX) > 0.001
                    || clusters >= (fonts->sameWidth[item.face] ? 64 : 1))) {
                flush();
            }
            if (run.isEmpty()) {
                first = &item;
                kind = itemKind;
                fonts = &fontSet(item.scale);
            }
            run += displayText(item.cluster, item.codepoint);
            endX = item.x + item.advance;
            ++clusters;
        }
        flush();
        painter.restore();
    }
}

} // namespace igusado::igusa
