// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/render/directwritetextrenderer.h>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <d2d1_3.h>
#include <dwrite_3.h>
#include <wrl/client.h>

#include <QFontInfo>
#include <QGuiApplication>
#include <QImage>
#include <QLocale>
#include <QPainter>
#include <QScreen>

#include <algorithm>
#include <array>
#include <cmath>

namespace igusado::igusa {

using Microsoft::WRL::ComPtr;

namespace {

const wchar_t *wide(const QString &text)
{
    return reinterpret_cast<const wchar_t *>(text.utf16());
}

// 同じフォントで続くグリフ
struct GlyphPart
{
    ComPtr<IDWriteFontFace> face;
    float size = 0;
    float x = 0; // クラスタの左端から
    bool rightToLeft = false;
    bool color = false; // 色の付いたグリフを持つフォント
    std::vector<UINT16> glyphs;
    std::vector<FLOAT> advances;
    std::vector<DWRITE_GLYPH_OFFSET> offsets;
};

struct ShapedCluster
{
    std::vector<GlyphPart> parts;
    float width = 0;
};

// IDWriteTextLayout が選んだフォントとグリフを受け取る。スタック上でだけ使う
class GlyphCollector final : public IDWriteTextRenderer
{
public:
    explicit GlyphCollector(std::vector<GlyphPart> &parts)
        : m_parts(parts)
    {
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **object) override
    {
        if (id == __uuidof(IUnknown) || id == __uuidof(IDWritePixelSnapping)
            || id == __uuidof(IDWriteTextRenderer)) {
            *object = this;
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }

    HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void *, BOOL *disabled) override
    {
        *disabled = TRUE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetCurrentTransform(void *, DWRITE_MATRIX *transform) override
    {
        *transform = {1, 0, 0, 1, 0, 0};
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void *, FLOAT *pixels) override
    {
        *pixels = 1;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DrawGlyphRun(void *, FLOAT x, FLOAT, DWRITE_MEASURING_MODE,
                                           const DWRITE_GLYPH_RUN *run,
                                           const DWRITE_GLYPH_RUN_DESCRIPTION *,
                                           IUnknown *) override
    {
        GlyphPart part;
        part.face = run->fontFace;
        part.size = run->fontEmSize;
        part.x = x;
        part.rightToLeft = (run->bidiLevel & 1) != 0;
        ComPtr<IDWriteFontFace2> face2;
        part.color = SUCCEEDED(part.face.As(&face2)) && face2->IsColorFont();
        part.glyphs.assign(run->glyphIndices, run->glyphIndices + run->glyphCount);
        part.advances.assign(run->glyphAdvances, run->glyphAdvances + run->glyphCount);
        if (run->glyphOffsets)
            part.offsets.assign(run->glyphOffsets, run->glyphOffsets + run->glyphCount);
        else
            part.offsets.resize(run->glyphCount);
        m_parts.push_back(std::move(part));
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DrawUnderline(void *, FLOAT, FLOAT, const DWRITE_UNDERLINE *,
                                            IUnknown *) override
    {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void *, FLOAT, FLOAT, const DWRITE_STRIKETHROUGH *,
                                                IUnknown *) override
    {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DrawInlineObject(void *, FLOAT, FLOAT, IDWriteInlineObject *, BOOL,
                                               BOOL, IUnknown *) override
    {
        return S_OK;
    }

private:
    std::vector<GlyphPart> &m_parts;
};

// Direct2D と QPainter の両方から描ける画像
class Surface
{
public:
    Surface() = default;
    ~Surface() { release(); }
    Surface(const Surface &) = delete;
    Surface &operator=(const Surface &) = delete;

    bool resize(QSize size)
    {
        if (m_bitmap && m_image.size() == size)
            return true;
        release();
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof info.bmiHeader;
        info.bmiHeader.biWidth = size.width();
        info.bmiHeader.biHeight = -size.height(); // 上の行から並べる
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void *bits = nullptr;
        m_dc = CreateCompatibleDC(nullptr);
        m_bitmap
            = m_dc ? CreateDIBSection(m_dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
        if (!m_bitmap) {
            release();
            return false;
        }
        m_old = SelectObject(m_dc, m_bitmap);
        m_image = QImage(static_cast<uchar *>(bits), size.width(), size.height(),
                         QImage::Format_RGB32);
        return true;
    }

    HDC dc() const { return m_dc; }
    QImage &image() { return m_image; }

private:
    void release()
    {
        m_image = {};
        if (m_old)
            SelectObject(m_dc, m_old);
        if (m_bitmap)
            DeleteObject(m_bitmap);
        if (m_dc)
            DeleteDC(m_dc);
        m_old = nullptr;
        m_bitmap = nullptr;
        m_dc = nullptr;
    }

    HDC m_dc = nullptr;
    HBITMAP m_bitmap = nullptr;
    HGDIOBJ m_old = nullptr;
    QImage m_image;
};

D2D1_COLOR_F toD2D(const QColor &color)
{
    return {color.redF(), color.greenF(), color.blueF(), color.alphaF()};
}

// Windows の設定と QFont の指定に合わせた、文字の輪郭のなめらかさ
D2D1_TEXT_ANTIALIAS_MODE antialiasMode(const QFont &font)
{
    BOOL smoothing = TRUE;
    UINT type = FE_FONTSMOOTHINGCLEARTYPE;
    SystemParametersInfoW(SPI_GETFONTSMOOTHING, 0, &smoothing, 0);
    SystemParametersInfoW(SPI_GETFONTSMOOTHINGTYPE, 0, &type, 0);
    if (!smoothing || (font.styleStrategy() & QFont::NoAntialias))
        return D2D1_TEXT_ANTIALIAS_MODE_ALIASED;
    return type == FE_FONTSMOOTHINGCLEARTYPE && !(font.styleStrategy() & QFont::NoSubpixelAntialias)
        ? D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE
        : D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE;
}

} // namespace

struct DirectWriteTextRenderer::Engine
{
    ComPtr<ID2D1Factory> direct2D;
    ComPtr<IDWriteFactory2> directWrite;
    ComPtr<IDWriteFactory4> colorFactory; // 色の付いたグリフ用。古い Windows では空
    ComPtr<IDWriteFontCollection> collection;
    std::array<ComPtr<IDWriteFontFallback>, 2> fallbacks; // 通常とコード用
    // Face の組み合わせごと
    std::array<ComPtr<IDWriteTextFormat>, faceCount> formats;
    std::array<std::unordered_map<std::string, ShapedCluster>, faceCount> clusters;

    Surface surface;
    double pixelRatio = 1; // 画像の1ピクセルと論理座標の比
    QPointF origin;        // 画像の中での、論理座標の原点 (論理座標の単位)
    ComPtr<ID2D1DCRenderTarget> target;
    ComPtr<ID2D1DeviceContext4> context; // target の別のインタフェース。古い Windows では空
    ComPtr<ID2D1SolidColorBrush> brush;

    // まとめて描くグリフ
    std::vector<UINT16> glyphs;
    std::vector<FLOAT> advances;
    std::vector<DWRITE_GLYPH_OFFSET> offsets;

    ComPtr<IDWriteFont> findFont(const QFont &font) const;
    const ShapedCluster &shape(std::string_view cluster, char32_t codepoint, std::size_t face);
    bool prepareTarget();
    void drawRun(D2D1_POINT_2F at, const DWRITE_GLYPH_RUN &run, const QColor &color, bool hasColor);
    void drawLayer(const TextLayer &layer);
};

ComPtr<IDWriteFont> DirectWriteTextRenderer::Engine::findFont(const QFont &font) const
{
    const auto weight = static_cast<DWRITE_FONT_WEIGHT>(std::clamp<int>(font.weight(), 1, 999));
    const auto style = font.style() == QFont::StyleItalic ? DWRITE_FONT_STYLE_ITALIC
        : font.style() == QFont::StyleOblique             ? DWRITE_FONT_STYLE_OBLIQUE
                                                          : DWRITE_FONT_STYLE_NORMAL;
    ComPtr<IDWriteGdiInterop> interop;
    directWrite->GetGdiInterop(&interop);
    ComPtr<IDWriteFont> result;
    QStringList names = font.families();
    names << QFontInfo(font).family() << QStringLiteral("Consolas") << QStringLiteral("Segoe UI");
    for (const QString &name : std::as_const(names)) {
        UINT32 index = 0;
        BOOL exists = FALSE;
        ComPtr<IDWriteFontFamily> family;
        if (SUCCEEDED(collection->FindFamilyName(wide(name), &index, &exists)) && exists
            && SUCCEEDED(collection->GetFontFamily(index, &family))
            && SUCCEEDED(family->GetFirstMatchingFont(weight, DWRITE_FONT_STRETCH_NORMAL, style,
                                                      &result))) {
            return result;
        }
        // "Yu Gothic UI Semibold" のように、太さを含む GDI の名前
        LOGFONTW logical{};
        logical.lfWeight = font.weight();
        logical.lfItalic = font.italic();
        logical.lfCharSet = DEFAULT_CHARSET;
        if (name.isEmpty() || name.size() >= LF_FACESIZE)
            continue;
        name.toWCharArray(logical.lfFaceName);
        if (interop && SUCCEEDED(interop->CreateFontFromLOGFONT(&logical, &result)))
            return result;
    }
    // 名前で見つからなければ、何かのフォントを使う
    ComPtr<IDWriteFontFamily> family;
    if (collection->GetFontFamilyCount() > 0 && SUCCEEDED(collection->GetFontFamily(0, &family)))
        family->GetFirstMatchingFont(weight, DWRITE_FONT_STRETCH_NORMAL, style, &result);
    return result;
}

const ShapedCluster &DirectWriteTextRenderer::Engine::shape(std::string_view cluster,
                                                            char32_t codepoint, std::size_t face)
{
    const auto [entry, inserted] = clusters[face].try_emplace(std::string(cluster));
    ShapedCluster &result = entry->second;
    if (!inserted || !formats[face])
        return result;
    const QString text = displayText(cluster, codepoint);
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(directWrite->CreateTextLayout(wide(text), static_cast<UINT32>(text.size()),
                                             formats[face].Get(), 1e6f, 1e6f, &layout))) {
        return result;
    }
    ComPtr<IDWriteTextLayout2> layout2;
    const ComPtr<IDWriteFontFallback> &fallback = fallbacks[(face & Code) ? 1 : 0];
    if (fallback && SUCCEEDED(layout.As(&layout2)))
        layout2->SetFontFallback(fallback.Get());
    DWRITE_TEXT_METRICS metrics{};
    if (SUCCEEDED(layout->GetMetrics(&metrics)))
        result.width = metrics.widthIncludingTrailingWhitespace;
    GlyphCollector collector(result.parts);
    layout->Draw(nullptr, &collector, 0, 0);
    return result;
}

bool DirectWriteTextRenderer::Engine::prepareTarget()
{
    if (!target) {
        const D2D1_RENDER_TARGET_PROPERTIES properties = {
            D2D1_RENDER_TARGET_TYPE_SOFTWARE,
            {DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE},
            96,
            96,
            D2D1_RENDER_TARGET_USAGE_NONE,
            D2D1_FEATURE_LEVEL_DEFAULT};
        if (FAILED(direct2D->CreateDCRenderTarget(&properties, &target))
            || FAILED(target->CreateSolidColorBrush(D2D1_COLOR_F{0, 0, 0, 1}, &brush))) {
            target.Reset();
            return false;
        }
        context.Reset();
        target.As(&context);
    }
    const QSize size = surface.image().size();
    const RECT area{0, 0, size.width(), size.height()};
    return SUCCEEDED(target->BindDC(surface.dc(), &area));
}

void DirectWriteTextRenderer::Engine::drawRun(D2D1_POINT_2F at, const DWRITE_GLYPH_RUN &run,
                                              const QColor &color, bool hasColor)
{
    ComPtr<IDWriteColorGlyphRunEnumerator1> layers;
    if (hasColor && colorFactory && context) {
        constexpr auto formatsToUse = static_cast<DWRITE_GLYPH_IMAGE_FORMATS>(
            DWRITE_GLYPH_IMAGE_FORMATS_TRUETYPE | DWRITE_GLYPH_IMAGE_FORMATS_CFF
            | DWRITE_GLYPH_IMAGE_FORMATS_COLR | DWRITE_GLYPH_IMAGE_FORMATS_SVG
            | DWRITE_GLYPH_IMAGE_FORMATS_PNG | DWRITE_GLYPH_IMAGE_FORMATS_JPEG
            | DWRITE_GLYPH_IMAGE_FORMATS_TIFF
            | DWRITE_GLYPH_IMAGE_FORMATS_PREMULTIPLIED_B8G8R8A8);
        // 色の付いたグリフがなければ失敗する
        if (FAILED(colorFactory->TranslateColorGlyphRun(at, &run, nullptr, formatsToUse,
                                                        DWRITE_MEASURING_MODE_NATURAL, nullptr, 0,
                                                        &layers))) {
            layers.Reset();
        }
    }
    brush->SetColor(toD2D(color));
    if (!layers) {
        target->DrawGlyphRun(at, &run, brush.Get(), DWRITE_MEASURING_MODE_NATURAL);
        return;
    }
    BOOL more = FALSE;
    while (SUCCEEDED(layers->MoveNext(&more)) && more) {
        const DWRITE_COLOR_GLYPH_RUN1 *layer = nullptr;
        if (FAILED(layers->GetCurrentRun(&layer)))
            break;
        const D2D1_POINT_2F start{layer->baselineOriginX, layer->baselineOriginY};
        switch (layer->glyphImageFormat) {
        case DWRITE_GLYPH_IMAGE_FORMATS_PNG:
        case DWRITE_GLYPH_IMAGE_FORMATS_JPEG:
        case DWRITE_GLYPH_IMAGE_FORMATS_TIFF:
        case DWRITE_GLYPH_IMAGE_FORMATS_PREMULTIPLIED_B8G8R8A8:
            context->DrawColorBitmapGlyphRun(layer->glyphImageFormat, start, &layer->glyphRun,
                                             DWRITE_MEASURING_MODE_NATURAL);
            break;
        case DWRITE_GLYPH_IMAGE_FORMATS_SVG:
            context->DrawSvgGlyphRun(start, &layer->glyphRun, brush.Get(), nullptr, 0,
                                     DWRITE_MEASURING_MODE_NATURAL);
            break;
        default:
            // 0xFFFF は、文字の色で描く部分
            brush->SetColor(layer->paletteIndex == 0xFFFF ? toD2D(color) : layer->runColor);
            target->DrawGlyphRun(start, &layer->glyphRun, brush.Get(),
                                 DWRITE_MEASURING_MODE_NATURAL);
            brush->SetColor(toD2D(color));
            break;
        }
    }
}

void DirectWriteTextRenderer::Engine::drawLayer(const TextLayer &layer)
{
    const D2D1_RECT_F clip{static_cast<FLOAT>(layer.clip.left()),
                           static_cast<FLOAT>(layer.clip.top()),
                           static_cast<FLOAT>(layer.clip.right()),
                           static_cast<FLOAT>(layer.clip.bottom())};
    target->PushAxisAlignedClip(clip, D2D1_ANTIALIAS_MODE_ALIASED);

    DWRITE_GLYPH_RUN run{};
    D2D1_POINT_2F start{};
    QColor color;
    bool hasColor = false;
    double endX = 0;
    double baseline = 0;
    const auto flush = [&] {
        if (!glyphs.empty()) {
            run.glyphCount = static_cast<UINT32>(glyphs.size());
            run.glyphIndices = glyphs.data();
            run.glyphAdvances = advances.data();
            run.glyphOffsets = offsets.data();
            drawRun(start, run, color, hasColor);
        }
        glyphs.clear();
        advances.clear();
        offsets.clear();
    };
    for (const TextItem &item : layer.items) {
        const ShapedCluster &shaped = shape(item.cluster, item.codepoint, item.face);
        const auto scale = static_cast<float>(item.scale);
        for (const GlyphPart &part : shaped.parts) {
            const float size = part.size * scale;
            const double x = item.x + static_cast<double>(part.x * scale);
            const bool simple = shaped.parts.size() == 1 && !part.rightToLeft;
            // 同じ色とフォントで続く文字は、まとめて描く
            if (!simple || part.face.Get() != run.fontFace || size != run.fontEmSize
                || item.color != color || item.baseline != baseline || run.bidiLevel != 0
                || std::abs(x - endX) > 0.001) {
                flush();
                run.fontFace = part.face.Get();
                run.fontEmSize = size;
                run.bidiLevel = part.rightToLeft ? 1 : 0;
                color = item.color;
                hasColor = part.color;
                baseline = item.baseline;
                // 文字がぼやけないように、ベースラインはピクセルの境目に合わせる
                const double y = (std::round((baseline + origin.y()) * pixelRatio)) / pixelRatio
                    - origin.y();
                start = {static_cast<FLOAT>(x), static_cast<FLOAT>(y)};
            }
            float width = 0;
            for (std::size_t i = 0; i < part.glyphs.size(); ++i) {
                glyphs.push_back(part.glyphs[i]);
                advances.push_back(part.advances[i] * scale);
                offsets.push_back({part.offsets[i].advanceOffset * scale,
                                   part.offsets[i].ascenderOffset * scale});
                width += advances.back();
            }
            if (simple && !advances.empty()) {
                // 太字などで幅が違っても、次の文字は通常の文字の位置に置く
                advances.back() += static_cast<float>(item.advance) - width;
                endX = item.x + item.advance;
            } else {
                flush();
            }
        }
    }
    flush();
    target->PopAxisAlignedClip();
}

std::unique_ptr<DirectWriteTextRenderer> DirectWriteTextRenderer::create()
{
    auto engine = std::make_unique<Engine>();
    ComPtr<IUnknown> factory;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                                 engine->direct2D.GetAddressOf()))
        || FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory2),
                                      &factory))
        || FAILED(factory.As(&engine->directWrite))
        || FAILED(engine->directWrite->GetSystemFontCollection(&engine->collection))
        || !engine->findFont(QFont()) || !engine->surface.resize({1, 1})
        || !engine->prepareTarget()) {
        return nullptr;
    }
    factory.As(&engine->colorFactory);
    return std::unique_ptr<DirectWriteTextRenderer>(
        new DirectWriteTextRenderer(std::move(engine)));
}

DirectWriteTextRenderer::DirectWriteTextRenderer(std::unique_ptr<Engine> engine)
    : m_engine(std::move(engine))
{
    setDefaultOptions();
}

DirectWriteTextRenderer::~DirectWriteTextRenderer()
    = default;

TextRendererBase::FontExtent DirectWriteTextRenderer::prepareFont(const QFont &font,
                                                                  bool code)
{
    Engine &e = *m_engine;
    const std::size_t base = code ? Code : 0;
    for (std::size_t i = base; i < base + Code; ++i) {
        e.formats[i].Reset();
        e.clusters[i].clear();
    }

    double size = font.pixelSize();
    if (font.pointSizeF() > 0) {
        const QScreen *screen = QGuiApplication::primaryScreen();
        size = font.pointSizeF() * (screen ? screen->logicalDotsPerInchY() : 96) / 72;
    }
    const ComPtr<IDWriteFont> found = e.findFont(font);
    ComPtr<IDWriteFontFamily> family;
    ComPtr<IDWriteLocalizedStrings> names;
    UINT32 length = 0;
    if (!found || FAILED(found->GetFontFamily(&family)) || FAILED(family->GetFamilyNames(&names))
        || FAILED(names->GetStringLength(0, &length))) {
        return {size, size * 0.25, 0};
    }
    std::wstring name(length + 1, L'\0');
    names->GetString(0, name.data(), length + 1);

    // 2番目以降に指定されたフォントは、Windows の代わりのフォントより先に使う
    ComPtr<IDWriteFontFallback> &fallback = e.fallbacks[code ? 1 : 0];
    fallback.Reset();
    ComPtr<IDWriteFontFallbackBuilder> builder;
    const QStringList families = font.families();
    if (families.size() > 1
        && SUCCEEDED(e.directWrite->CreateFontFallbackBuilder(&builder))) {
        std::vector<const wchar_t *> targets;
        for (const QString &other : families)
            targets.push_back(wide(other));
        const DWRITE_UNICODE_RANGE all{0, 0x10FFFF};
        ComPtr<IDWriteFontFallback> system;
        if (SUCCEEDED(builder->AddMapping(&all, 1, targets.data(),
                                          static_cast<UINT32>(targets.size())))
            && SUCCEEDED(e.directWrite->GetSystemFontFallback(&system))
            && SUCCEEDED(builder->AddMappings(system.Get()))) {
            builder->CreateFontFallback(&fallback);
        }
    }

    // 漢字の字体は言語によって違うので、システムの言語を伝える
    const QString locale = QLocale::system().name().replace(u'_', u'-');
    for (std::size_t i = base; i < base + Code; ++i) {
        const DWRITE_FONT_WEIGHT weight
            = (i & Bold) ? std::max(found->GetWeight(), DWRITE_FONT_WEIGHT_BOLD)
                         : found->GetWeight();
        const DWRITE_FONT_STYLE style = (i & Italic) ? DWRITE_FONT_STYLE_ITALIC
                                                      : found->GetStyle();
        if (SUCCEEDED(e.directWrite->CreateTextFormat(name.c_str(), nullptr, weight, style,
                                                      found->GetStretch(), static_cast<FLOAT>(size),
                                                      wide(locale), &e.formats[i]))) {
            e.formats[i]->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }
    }

    FontExtent extent;
    const auto include = [&extent](const DWRITE_FONT_METRICS &metrics, double emSize) {
        const double unit = emSize / std::max<int>(1, metrics.designUnitsPerEm);
        const double ascent = metrics.ascent * unit;
        const double top = std::max(extent.ascent + extent.leading,
                                    ascent + metrics.lineGap * unit);
        extent.ascent = std::max(extent.ascent, ascent);
        extent.descent = std::max(extent.descent, metrics.descent * unit);
        extent.leading = top - extent.ascent;
    };
    DWRITE_FONT_METRICS metrics{};
    found->GetMetrics(&metrics);
    include(metrics, size);
    // 文字がないときに使われる、代わりのフォント
    for (const char32_t codepoint : {U'あ', U'漢'}) {
        const std::string text = QString::fromUcs4(&codepoint, 1).toStdString();
        for (const GlyphPart &part : e.shape(text, codepoint, base).parts) {
            part.face->GetMetrics(&metrics);
            include(metrics, static_cast<double>(part.size));
        }
    }
    return extent;
}

double DirectWriteTextRenderer::measureCluster(std::string_view cluster, char32_t codepoint,
                                               bool code) const
{
    return static_cast<double>(m_engine->shape(cluster, codepoint, code ? Code : 0).width);
}

void DirectWriteTextRenderer::paint(QPainter &painter, const RenderScene &scene) const
{
    // 描画先のピクセルにぴったり重なる画像に描いてから、画面に写す
    Engine &e = *m_engine;
    const QTransform transform = painter.deviceTransform();
    const bool aligned = transform.type() <= QTransform::TxScale && transform.m11() > 0
        && std::abs(transform.m11() - transform.m22()) < 1e-6;
    e.pixelRatio = aligned ? transform.m11() : painter.device()->devicePixelRatioF();
    const QPointF corner = aligned ? QPointF(transform.dx(), transform.dy()) : QPointF();
    const QPoint first(static_cast<int>(std::floor(corner.x())),
                       static_cast<int>(std::floor(corner.y())));
    const QSize size(
        static_cast<int>(std::ceil(corner.x() + scene.size.width() * e.pixelRatio)) - first.x(),
        static_cast<int>(std::ceil(corner.y() + scene.size.height() * e.pixelRatio)) - first.y());
    if (size.isEmpty())
        return;
    if (!e.surface.resize(size)) { // 画像を作れないほど大きいとき
        painter.fillRect(QRectF(QPointF(0, 0), scene.size), scene.palette.color(QPalette::Base));
        return;
    }
    e.origin = (corner - first) / e.pixelRatio;
    QImage &image = e.surface.image();
    image.setDevicePixelRatio(e.pixelRatio);
    {
        QPainter surfacePainter(&image);
        surfacePainter.translate(e.origin);
        TextRendererBase::paint(surfacePainter, scene);
    }
    painter.drawImage(-e.origin, image);
}

void DirectWriteTextRenderer::drawText(QPainter &, const std::vector<TextLayer> &layers) const
{
    Engine &e = *m_engine;
    // 描画先が失われたら、作り直してもう一度描く
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (!e.prepareTarget())
            return;
        const auto ratio = static_cast<FLOAT>(e.pixelRatio);
        e.target->BeginDraw();
        e.target->SetTextAntialiasMode(antialiasMode(options().font));
        e.target->SetTransform(D2D1_MATRIX_3X2_F{
            {{ratio, 0, 0, ratio, static_cast<FLOAT>(e.origin.x()) * ratio,
              static_cast<FLOAT>(e.origin.y()) * ratio}}});
        for (const TextLayer &layer : layers)
            e.drawLayer(layer);
        const HRESULT result = e.target->EndDraw();
        GdiFlush(); // この後 QPainter が同じ画像に描く
        if (result != D2DERR_RECREATE_TARGET)
            return;
        e.context.Reset();
        e.brush.Reset();
        e.target.Reset();
    }
}

} // namespace igusado::igusa
