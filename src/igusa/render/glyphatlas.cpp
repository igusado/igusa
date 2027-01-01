// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "render/glyphatlas.h"

#include <QFont>
#include <QFontMetricsF>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <utility>

namespace igusado::igusa {

namespace {

// 描いた部分だけの範囲
QRect inkRect(const QImage &image)
{
    int left = image.width();
    int right = -1;
    int top = image.height();
    int bottom = -1;
    for (int y = 0; y < image.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            if (qAlpha(line[x]) == 0)
                continue;
            left = std::min(left, x);
            right = std::max(right, x);
            top = std::min(top, y);
            bottom = y;
        }
    }
    return right < 0 ? QRect() : QRect(QPoint(left, top), QPoint(right, bottom));
}

// 白で描いたのに、白以外の色があるか
bool hasColor(const QImage &image)
{
    for (int y = 0; y < image.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const int alpha = qAlpha(line[x]);
            if (alpha - qRed(line[x]) > 2 || alpha - qGreen(line[x]) > 2
                || alpha - qBlue(line[x]) > 2) {
                return true;
            }
        }
    }
    return false;
}

// 白で描いた image の濃さを、不透明な背景に描いた drawn と同じ結果になるように直す。
// Qt は、透明な画像に描くときだけ、文字と背景の色に応じた縁の補正をしない
void matchContrast(QImage &image, const QImage &drawn, GlyphContrast contrast)
{
    for (int y = 0; y < image.height(); ++y) {
        auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
        const auto *source = reinterpret_cast<const QRgb *>(drawn.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            if (qAlpha(line[x]) == 0)
                continue;
            const double part = static_cast<double>(qGray(source[x]) - contrast.background)
                / (contrast.text - contrast.background);
            const int alpha = static_cast<int>(std::lround(std::clamp(part, 0.0, 1.0) * 255));
            line[x] = qRgba(alpha, alpha, alpha, alpha);
        }
    }
}

} // namespace

GlyphContrast::GlyphContrast(int textGray, int backgroundGray)
{
    constexpr int step = 5;
    const int textLevel = (textGray + step / 2) / step;
    const int backgroundLevel = (backgroundGray + step / 2) / step;
    // 近い色では補正がほとんどなく、濃さを正しく求められない
    if (std::abs(textLevel - backgroundLevel) < 12)
        return;
    text = textLevel * step;
    background = backgroundLevel * step;
}

void GlyphAtlas::reset(int size)
{
    m_size = size;
    m_glyphs.clear();
    m_uploads.clear();
    QImage white(3, 3, QImage::Format_RGBA8888_Premultiplied);
    white.fill(Qt::white);
    m_uploads.push_back({QPoint(0, 0), white});
    m_shelfTop = 0;
    m_shelfHeight = 4;
    m_shelfEnd = 4;
}

bool GlyphAtlas::place(QSize size, QPoint &position)
{
    if (m_shelfEnd + size.width() > m_size) {
        m_shelfTop += m_shelfHeight;
        m_shelfHeight = 0;
        m_shelfEnd = 0;
    }
    if (size.width() > m_size || m_shelfTop + size.height() > m_size)
        return false;
    position = {m_shelfEnd, m_shelfTop};
    // 隣の形がにじまないように、1ピクセル空ける
    m_shelfEnd += size.width() + 1;
    m_shelfHeight = std::max(m_shelfHeight, size.height() + 1);
    return true;
}

const GlyphAtlas::Glyph *GlyphAtlas::find(const std::string &key, const QString &text,
                                          const QFont &font, double pixelRatio, int phase,
                                          GlyphContrast contrast)
{
    const auto found = m_glyphs.find(key);
    if (found != m_glyphs.end())
        return &found->second;

    constexpr int margin = 3;
    // 結合文字があると、boundingRect() だけでは実際に描かれる範囲より狭いことがある
    const QFontMetricsF metrics(font);
    const QRectF bounds = metrics.boundingRect(text)
        | QRectF(0, -metrics.ascent(), metrics.horizontalAdvance(text), metrics.height());
    const int left = static_cast<int>(std::floor(bounds.left() * pixelRatio)) - margin;
    const int top = static_cast<int>(std::floor(bounds.top() * pixelRatio)) - margin;
    const int right = static_cast<int>(std::ceil(bounds.right() * pixelRatio)) + margin + 1;
    const int bottom = static_cast<int>(std::ceil(bounds.bottom() * pixelRatio)) + margin;
    const auto draw = [&](const QColor &color, const QColor &background) {
        QImage image(std::max(1, right - left), std::max(1, bottom - top),
                     QImage::Format_ARGB32_Premultiplied);
        image.fill(background);
        image.setDevicePixelRatio(pixelRatio);
        {
            QPainter painter(&image);
            painter.setPen(color);
            painter.setFont(font);
            painter.drawText(QPointF((static_cast<double>(phase) / phases - left) / pixelRatio,
                                     -top / pixelRatio),
                             text);
        }
        image.setDevicePixelRatio(1);
        return image;
    };
    const auto gray = [](int value) { return QColor(value, value, value); };
    QImage image = draw(Qt::white, Qt::transparent);

    Glyph glyph;
    glyph.isColored = hasColor(image);
    if (!glyph.isColored && !contrast.isNeutral())
        matchContrast(image, draw(gray(contrast.text), gray(contrast.background)), contrast);
    const QRect ink = inkRect(image);
    if (!ink.isEmpty()) {
        QPoint position;
        if (!place(ink.size(), position))
            return nullptr;
        const QImage cropped = image.copy(ink);
        glyph.source = QRect(position, ink.size());
        glyph.offset = QPoint(left, top) + ink.topLeft();
        m_uploads.push_back(
            {position, cropped.convertToFormat(QImage::Format_RGBA8888_Premultiplied)});
    }
    return &m_glyphs.emplace(key, glyph).first->second;
}

std::vector<GlyphAtlas::Upload> GlyphAtlas::takeUploads()
{
    return std::exchange(m_uploads, {});
}

} // namespace igusado::igusa
