// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/render/qttextrenderer.h>

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace igusado::igusa {

class GlyphAtlas;

/// A renderer that draws with the GPU. It uses QRhiWidget of Qt, which draws with Direct3D,
/// Metal, OpenGL and so on. The shapes and widths of characters are the same as in
/// QtTextRenderer, and they are smoothed in grayscale. Where the surface cannot be used, for
/// example when the GPU cannot be initialized or when drawing to an image, it draws like
/// QtTextRenderer.
///
/// Qt does not guarantee compatibility of QRhi between its versions, so the build option
/// IGUSA_RHI_RENDERER can leave this class out.
class RhiTextRenderer final : public QtTextRenderer
{
public:
    QWidget *createSurface(QWidget *parent, std::function<RenderScene()> scene,
                           std::function<void()> failed) override;

    /// @internal
    /// A rectangle to draw. Passed to the GPU as it is.
    struct Quad
    {
        std::array<float, 4> rect;   ///< x, y, width and height in pixels
        std::array<float, 4> source; ///< The part of the texture, from 0 to 1
        std::array<std::uint8_t, 4> color;
    };
    /// @internal
    /// Rectangles drawn together. They use the atlas if objectImage is negative, and that image
    /// otherwise.
    struct Batch
    {
        int objectImage = -1;
        std::uint32_t first = 0;
        std::uint32_t count = 0;
    };
    /// @internal
    /// What to draw at a time.
    struct Frame
    {
        std::vector<Quad> quads;
        std::vector<Batch> batches;
        std::vector<QImage> objectImages;
    };
    /// @internal
    /// If atlas becomes full, it is enlarged or cleared and the frame is built again from the
    /// start. maximumSize is the limit of the size of atlas.
    void buildFrame(Frame &frame, GlyphAtlas &atlas, const RenderScene &scene, double pixelRatio,
                    int maximumSize) const;

private:
    class FrameCanvas;
};

} // namespace igusado::igusa
