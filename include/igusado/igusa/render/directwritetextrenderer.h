// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/detail/textrendererbase.h>

#include <memory>

namespace igusado::igusa {

/// A renderer that uses DirectWrite and Direct2D (Windows only).
///
/// It positions characters more finely than a pixel, and draws color emoji. It does not use the
/// GPU. Only fonts registered in Windows can be used; one added with
/// QFontDatabase::addApplicationFont() is replaced by another font. The letter spacing and the
/// stretch of a QFont are ignored.
class DirectWriteTextRenderer final : public TextRendererBase
{
public:
    /// Returns nullptr where it cannot be used.
    static std::unique_ptr<DirectWriteTextRenderer> create();
    ~DirectWriteTextRenderer() override;

    void paint(QPainter &painter, const RenderScene &scene) const override;

protected:
    FontExtent prepareFont(const QFont &font, bool code) override;
    double measureCluster(std::string_view cluster, char32_t codepoint, bool code) const override;
    void drawText(QPainter &painter, const std::vector<TextLayer> &layers) const override;

private:
    struct Engine;
    explicit DirectWriteTextRenderer(std::unique_ptr<Engine> engine);

    std::unique_ptr<Engine> m_engine;
};

} // namespace igusado::igusa
