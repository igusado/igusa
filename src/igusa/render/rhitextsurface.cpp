// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "render/rhitextsurface.h"

#include <QFile>

#include <rhi/qrhi.h>

#include <algorithm>
#include <utility>

namespace igusado::igusa {

namespace {

QShader loadShader(const QString &name)
{
    QFile file(QStringLiteral(":/igusa/render/") + name);
    return file.open(QIODevice::ReadOnly) ? QShader::fromSerialized(file.readAll()) : QShader();
}

} // namespace

RhiTextSurface::RhiTextSurface(const RhiTextRenderer &renderer,
                               std::function<RenderScene()> scene, std::function<void()> failed)
    : m_renderer(renderer)
    , m_scene(std::move(scene))
{
    connect(this, &QRhiWidget::renderFailed, this, [this, failed = std::move(failed)] {
        if (!m_resizingHidden)
            failed();
    });
}

RhiTextSurface::~RhiTextSurface()
    = default;

// QRhiWidget は大きさが変わるとすぐに描こうとする。表示する前に画像に取り込んだときなど、まだ
// QRhi がないと renderFailed が出るが、GPU を使えないわけではない
void RhiTextSurface::resizeEvent(QResizeEvent *event)
{
    m_resizingHidden = !isVisible();
    QRhiWidget::resizeEvent(event);
    m_resizingHidden = false;
}

void RhiTextSurface::releaseResources()
{
    m_objectImages.clear();
    m_atlasImage = {};
    m_pipeline.reset();
    m_sampler.reset();
    m_uniforms.reset();
    m_quads.reset();
    m_corners.reset();
    m_rhi = nullptr;
}

void RhiTextSurface::initialize(QRhiCommandBuffer *commands)
{
    if (m_rhi != rhi())
        releaseResources();
    if (m_pipeline)
        return;
    m_rhi = rhi();

    m_corners.reset(m_rhi->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer,
                                     8 * sizeof(float)));
    m_corners->create();
    m_uniforms.reset(m_rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 64));
    m_uniforms->create();
    m_sampler.reset(m_rhi->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest,
                                      QRhiSampler::None, QRhiSampler::ClampToEdge,
                                      QRhiSampler::ClampToEdge));
    m_sampler->create();
    m_atlas.reset(GlyphAtlas::initialSize);
    createImage(m_atlasImage, QSize(m_atlas.size(), m_atlas.size()));

    static constexpr float corners[] = {0, 0, 1, 0, 0, 1, 1, 1};
    QRhiResourceUpdateBatch *updates = m_rhi->nextResourceUpdateBatch();
    updates->uploadStaticBuffer(m_corners.get(), corners);
    commands->resourceUpdate(updates);

    m_pipeline.reset(m_rhi->newGraphicsPipeline());
    QRhiGraphicsPipeline::TargetBlend blend; // 既定の値は、アルファを掛けた色の重ね合わせ
    blend.enable = true;
    m_pipeline->setTargetBlends({blend});
    m_pipeline->setTopology(QRhiGraphicsPipeline::TriangleStrip);
    m_pipeline->setShaderStages(
        {{QRhiShaderStage::Vertex, loadShader(QStringLiteral("rhitext.vert.qsb"))},
         {QRhiShaderStage::Fragment, loadShader(QStringLiteral("rhitext.frag.qsb"))}});
    using Quad = RhiTextRenderer::Quad;
    QRhiVertexInputLayout layout;
    layout.setBindings({{2 * sizeof(float)},
                        {sizeof(Quad), QRhiVertexInputBinding::PerInstance}});
    layout.setAttributes({{0, 0, QRhiVertexInputAttribute::Float2, 0},
                          {1, 1, QRhiVertexInputAttribute::Float4, offsetof(Quad, rect)},
                          {1, 2, QRhiVertexInputAttribute::Float4, offsetof(Quad, source)},
                          {1, 3, QRhiVertexInputAttribute::UNormByte4, offsetof(Quad, color)}});
    m_pipeline->setVertexInputLayout(layout);
    m_pipeline->setShaderResourceBindings(m_atlasImage.bindings.get());
    m_pipeline->setRenderPassDescriptor(renderTarget()->renderPassDescriptor());
    m_pipeline->create();
}

bool RhiTextSurface::createImage(Image &image, QSize size)
{
    image.bindings.reset();
    image.texture.reset(m_rhi->newTexture(QRhiTexture::RGBA8, size));
    if (!image.texture->create())
        return false;
    image.bindings.reset(m_rhi->newShaderResourceBindings());
    image.bindings->setBindings(
        {QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage,
                                                  m_uniforms.get()),
         QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage,
                                                   image.texture.get(), m_sampler.get())});
    return image.bindings->create();
}

void RhiTextSurface::render(QRhiCommandBuffer *commands)
{
    const RenderScene scene = m_scene();
    const double pixelRatio = devicePixelRatioF();
    if (m_pixelRatio != pixelRatio || m_font != m_renderer.options().font) {
        m_atlas.reset(m_atlas.size());
        m_pixelRatio = pixelRatio;
        m_font = m_renderer.options().font;
    }
    const int maximumSize = std::min(4096, m_rhi->resourceLimit(QRhi::TextureSizeMax));
    m_renderer.buildFrame(m_frame, m_atlas, scene, pixelRatio, maximumSize);

    QRhiResourceUpdateBatch *updates = m_rhi->nextResourceUpdateBatch();
    const QSize atlasSize(m_atlas.size(), m_atlas.size());
    if (m_atlasImage.texture->pixelSize() != atlasSize)
        createImage(m_atlasImage, atlasSize);
    std::vector<QRhiTextureUploadEntry> entries;
    for (const GlyphAtlas::Upload &upload : m_atlas.takeUploads()) {
        QRhiTextureSubresourceUploadDescription description(upload.image);
        description.setDestinationTopLeft(upload.position);
        entries.emplace_back(0, 0, description);
    }
    if (!entries.empty()) {
        QRhiTextureUploadDescription description;
        description.setEntries(entries.begin(), entries.end());
        updates->uploadTexture(m_atlasImage.texture.get(), description);
    }
    m_objectImages.resize(m_frame.objectImages.size());
    for (std::size_t i = 0; i < m_objectImages.size(); ++i) {
        const QImage &source = m_frame.objectImages[i];
        Image &image = m_objectImages[i];
        if (!image.texture || image.texture->pixelSize() != source.size())
            createImage(image, source.size());
        updates->uploadTexture(image.texture.get(), source);
    }

    const auto bytes = static_cast<quint32>(m_frame.quads.size() * sizeof(RhiTextRenderer::Quad));
    if (!m_quads || m_quads->size() < bytes) {
        m_quads.reset(m_rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::VertexBuffer,
                                       std::max(bytes * 2, 64u * 1024)));
        m_quads->create();
    }
    if (bytes > 0)
        updates->updateDynamicBuffer(m_quads.get(), 0, bytes, m_frame.quads.data());
    const QSize size = renderTarget()->pixelSize();
    QMatrix4x4 matrix = m_rhi->clipSpaceCorrMatrix();
    matrix.ortho(0, static_cast<float>(size.width()), static_cast<float>(size.height()), 0, -1, 1);
    updates->updateDynamicBuffer(m_uniforms.get(), 0, 64, matrix.constData());

    commands->beginPass(renderTarget(), scene.palette.color(QPalette::Window), {1.0f, 0}, updates);
    commands->setGraphicsPipeline(m_pipeline.get());
    commands->setViewport({0, 0, static_cast<float>(size.width()),
                           static_cast<float>(size.height())});
    for (const RhiTextRenderer::Batch &batch : m_frame.batches) {
        const Image &image = batch.objectImage < 0
            ? m_atlasImage
            : m_objectImages[static_cast<std::size_t>(batch.objectImage)];
        commands->setShaderResources(image.bindings.get());
        const QRhiCommandBuffer::VertexInput inputs[]
            = {{m_corners.get(), 0},
               {m_quads.get(),
                batch.first * static_cast<quint32>(sizeof(RhiTextRenderer::Quad))}};
        commands->setVertexInput(0, 2, inputs);
        commands->draw(4, batch.count);
    }
    commands->endPass();
}

} // namespace igusado::igusa
