// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
// Internal header: not part of the public API. It may change without notice.
#pragma once

#include "render/glyphatlas.h"

#include <igusado/igusa/render/rhitextrenderer.h>

#include <QRhiWidget>

#include <functional>
#include <memory>
#include <vector>

class QRhiBuffer;
class QRhiGraphicsPipeline;
class QRhiSampler;
class QRhiShaderResourceBindings;
class QRhiTexture;

namespace igusado::igusa {

// RhiTextRenderer の描画面。GPU の資源を持つ
class RhiTextSurface final : public QRhiWidget
{
    Q_OBJECT

public:
    RhiTextSurface(const RhiTextRenderer &renderer, std::function<RenderScene()> scene,
                   std::function<void()> failed);
    ~RhiTextSurface() override;

protected:
    void initialize(QRhiCommandBuffer *commands) override;
    void render(QRhiCommandBuffer *commands) override;
    void releaseResources() override;
    void resizeEvent(QResizeEvent *event) override;

private:
    struct Image // テクスチャと、それを使う設定
    {
        std::unique_ptr<QRhiTexture> texture;
        std::unique_ptr<QRhiShaderResourceBindings> bindings;
    };
    bool createImage(Image &image, QSize size);

    const RhiTextRenderer &m_renderer;
    std::function<RenderScene()> m_scene;
    bool m_resizingHidden = false;

    QRhi *m_rhi = nullptr;
    std::unique_ptr<QRhiBuffer> m_corners;
    std::unique_ptr<QRhiBuffer> m_quads;
    std::unique_ptr<QRhiBuffer> m_uniforms;
    std::unique_ptr<QRhiSampler> m_sampler;
    std::unique_ptr<QRhiGraphicsPipeline> m_pipeline;
    Image m_atlasImage;
    std::vector<Image> m_objectImages;

    GlyphAtlas m_atlas;
    double m_pixelRatio = 0;
    QFont m_font;
    RhiTextRenderer::Frame m_frame;
};

} // namespace igusado::igusa
