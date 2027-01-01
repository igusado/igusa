// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/render/rhitextrenderer.h>

#include "render/glyphatlas.h"
#include "render/rhitextsurface.h"

#include <QPainter>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace igusado::igusa {

namespace {

std::array<std::uint8_t, 4> premultiplied(const QColor &color)
{
    const QRgb value = qPremultiply(color.rgba());
    return {static_cast<std::uint8_t>(qRed(value)), static_cast<std::uint8_t>(qGreen(value)),
            static_cast<std::uint8_t>(qBlue(value)), static_cast<std::uint8_t>(qAlpha(value))};
}

} // namespace

// 描く内容を四角形にする。はみ出す部分は、ここで切り取る
class RhiTextRenderer::FrameCanvas final : public Canvas
{
public:
    FrameCanvas(const RhiTextRenderer &renderer, Frame &frame, GlyphAtlas &atlas,
                double pixelRatio)
        : m_renderer(renderer)
        , m_frame(frame)
        , m_atlas(atlas)
        , m_pixelRatio(pixelRatio)
    {
    }

    bool isAtlasFull() const { return m_isAtlasFull; }

    void setClip(const QRectF &clip) override { m_clip = pixels(clip); }

    void fillRect(const QRectF &rect, const QColor &color) override
    {
        const QRect target = pixels(rect) & m_clip;
        if (target.isEmpty())
            return;
        m_fills.push_back({target, static_cast<float>(qGray(color.rgb())), color.alphaF()});
        const float at = 1.5f / static_cast<float>(m_atlas.size());
        add(-1, target, {at, at, 0, 0}, premultiplied(color));
    }

    void drawLines(const std::vector<QRectF> &lines, const QColor &color) override
    {
        const float at = 1.5f / static_cast<float>(m_atlas.size());
        for (const QRectF &line : lines) {
            const QRect target = pixels(line) & m_clip;
            if (!target.isEmpty())
                add(-1, target, {at, at, 0, 0}, premultiplied(color));
        }
    }

    void drawText(const std::vector<TextLayer> &layers) override
    {
        for (const TextLayer &layer : layers) {
            const QRect clip = pixels(layer.clip);
            for (const TextItem &item : layer.items) {
                drawItem(item, clip);
                if (m_isAtlasFull)
                    return;
            }
        }
    }

    void drawObject(const IInlineObject &object, const QRectF &rect,
                    const QPalette &palette) override
    {
        drawImage(rect, [&](QPainter &painter) {
            painter.translate(-rect.topLeft());
            object.paint(painter, rect, palette);
        });
    }

    double pixelRatio() const override { return m_pixelRatio; }

    // paint の原点は rect の左上
    void drawImage(const QRectF &rect, const std::function<void(QPainter &)> &paint)
    {
        const QRect visible = pixels(rect) & m_clip;
        if (visible.isEmpty())
            return;
        QImage image(visible.size(), QImage::Format_RGBA8888_Premultiplied);
        image.fill(Qt::transparent);
        image.setDevicePixelRatio(m_pixelRatio);
        {
            QPainter painter(&image);
            painter.translate(rect.topLeft() - QPointF(visible.topLeft()) / m_pixelRatio);
            paint(painter);
        }
        m_frame.objectImages.push_back(std::move(image));
        add(static_cast<int>(m_frame.objectImages.size()) - 1, visible, {0, 0, 1, 1},
            {255, 255, 255, 255});
    }

private:
    QRect pixels(const QRectF &rect) const
    {
        const auto round = [this](double value) {
            return static_cast<int>(std::lround(value * m_pixelRatio));
        };
        return QRect(QPoint(round(rect.left()), round(rect.top())),
                     QPoint(round(rect.right()) - 1, round(rect.bottom()) - 1));
    }

    void add(int objectImage, const QRect &target, const std::array<float, 4> &source,
             const std::array<std::uint8_t, 4> &color)
    {
        if (m_frame.batches.empty() || m_frame.batches.back().objectImage != objectImage) {
            m_frame.batches.push_back(
                {objectImage, static_cast<std::uint32_t>(m_frame.quads.size()), 0});
        }
        m_frame.quads.push_back(
            {{static_cast<float>(target.x()), static_cast<float>(target.y()),
              static_cast<float>(target.width()), static_cast<float>(target.height())},
             source,
             color});
        ++m_frame.batches.back().count;
    }

    // すでに塗った色の、その位置での明るさ
    int backgroundGray(int x, int y)
    {
        // 文字は行ごとに続くので、その高さにあるものだけを覚えておく
        if (y != m_fillsY) {
            m_fillsY = y;
            m_rowFills.clear();
            for (const Fill &fill : m_fills) {
                if (fill.rect.top() <= y && y <= fill.rect.bottom())
                    m_rowFills.push_back(fill);
            }
        }
        float gray = 255;
        for (const Fill &fill : m_rowFills) {
            if (fill.rect.left() <= x && x <= fill.rect.right())
                gray += (fill.gray - gray) * fill.alpha;
        }
        return static_cast<int>(std::lround(gray));
    }

    void drawItem(const TextItem &item, const QRect &clip)
    {
        constexpr int phases = GlyphAtlas::phases;
        // Qt と同じ位置に描く。Qt は、1/64 ピクセルの単位で 1 を足してから切り捨てる。
        // 丸め方が違うと、縁のぼけ方が変わり、文字の濃さまで違って見える
        const double fixed = std::floor(item.x * m_pixelRatio * 64) + 1;
        const int position = static_cast<int>(std::floor(fixed * phases / 64));
        const int phase = ((position % phases) + phases) % phases;
        const int x = (position - phase) / phases;
        const int y = static_cast<int>(std::lround(item.baseline * m_pixelRatio));
        const int center = static_cast<int>((item.x + item.advance / 2) * m_pixelRatio);
        const GlyphContrast contrast(qGray(item.color.rgb()), backgroundGray(center, y - 1));

        m_key.assign(reinterpret_cast<const char *>(&item.scale), sizeof(item.scale));
        m_key += static_cast<char>(item.face * phases + static_cast<std::size_t>(phase));
        m_key += static_cast<char>(contrast.text);
        m_key += static_cast<char>(contrast.background);
        m_key += item.cluster;
        const GlyphAtlas::Glyph *glyph
            = m_atlas.find(m_key, displayText(item.cluster, item.codepoint),
                           m_renderer.fontSet(item.scale).fonts[item.face], m_pixelRatio, phase,
                           contrast);
        if (!glyph) {
            m_isAtlasFull = true;
            return;
        }
        const QRect whole(QPoint(x, y) + glyph->offset, glyph->source.size());
        const QRect target = whole & clip;
        if (target.isEmpty())
            return;
        const auto size = static_cast<float>(m_atlas.size());
        const QPoint from = glyph->source.topLeft() + target.topLeft() - whole.topLeft();
        std::array<std::uint8_t, 4> color = premultiplied(item.color);
        if (glyph->isColored)
            color.fill(color[3]);
        add(-1, target,
            {static_cast<float>(from.x()) / size, static_cast<float>(from.y()) / size,
             static_cast<float>(target.width()) / size, static_cast<float>(target.height()) / size},
            color);
    }

    const RhiTextRenderer &m_renderer;
    Frame &m_frame;
    GlyphAtlas &m_atlas;
    double m_pixelRatio;
    QRect m_clip;
    struct Fill
    {
        QRect rect;
        float gray = 0;
        float alpha = 0;
    };
    std::vector<Fill> m_fills;
    std::vector<Fill> m_rowFills; // m_fills のうち、m_fillsY の高さにあるもの
    int m_fillsY = std::numeric_limits<int>::min();
    std::string m_key;
    bool m_isAtlasFull = false;
};

QWidget *RhiTextRenderer::createSurface(QWidget *parent, std::function<RenderScene()> scene,
                                        std::function<void()> failed)
{
    // 親は後から設定する。初めから親を付けると、すでに表示しているウィンドウに QRhi が用意されない
    auto *surface = new RhiTextSurface(*this, std::move(scene), std::move(failed));
    surface->setParent(parent);
    return surface;
}

void RhiTextRenderer::buildFrame(Frame &frame, GlyphAtlas &atlas, const RenderScene &scene,
                                 double pixelRatio, int maximumSize) const
{
    // 1画面に使う文字の種類は限られるので、上限の大きさで空から作れば、ふつうは入る
    for (int attempt = 0; attempt < 8; ++attempt) {
        frame.quads.clear();
        frame.batches.clear();
        frame.objectImages.clear();
        FrameCanvas canvas(*this, frame, atlas, pixelRatio);
        paintScene(canvas, scene);
        for (const RenderOverlay &overlay : scene.overlays) {
            canvas.setClip(overlay.rect);
            canvas.drawImage(overlay.rect, overlay.paint);
        }
        if (!canvas.isAtlasFull())
            return;
        const bool atLimit = atlas.size() >= maximumSize;
        atlas.reset(std::min(atlas.size() * 2, maximumSize));
        if (atLimit && attempt > 0)
            return;
    }
}

} // namespace igusado::igusa
