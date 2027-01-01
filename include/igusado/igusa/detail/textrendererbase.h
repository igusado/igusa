// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
// Internal header: not part of the public API. It may change without notice.
#pragma once

#include <igusado/igusa/render/itextrenderer.h>

#include <QRectF>
#include <QString>

#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace igusado::igusa {

// 描画エンジンの共通部分。文字の配置と、背景・選択範囲・記号・カーソルなどの描画を受け持つ。
// 派生クラスは、フォントの準備、文字の幅の測定、文字の描画だけを実装する
class TextRendererBase : public ITextRenderer
{
public:
    double advance(std::string_view cluster, char32_t codepoint) const override;
    double tabWidth() const override { return m_body.tabWidth; }
    bool hasCodeFont() const override { return m_options.codeFont.has_value(); }
    double codeAdvance(std::string_view cluster, char32_t codepoint) const override;
    double codeTabWidth() const override { return m_code.tabWidth; }

    const RenderOptions &options() const override { return m_options; }
    void setOptions(const RenderOptions &options) override;
    double rowHeight() const override { return m_body.rowHeight; }
    double rowAscent() const override { return m_body.ascent; }
    double codeRowHeight() const override { return m_code.rowHeight; }
    double codeRowAscent() const override { return m_code.ascent; }
    double textLeft(std::int64_t lineCount) const override;
    void paint(QPainter &painter, const RenderScene &scene) const override;

protected:
    // 1行に必要な高さ。日本語の文字を代わりのフォントで表示するときは、その高さも含める
    struct FontExtent
    {
        double ascent = 0;
        double descent = 0;
        double leading = 0; // フォントが指定する、行と行の間隔
    };
    // 書体の番号。組み合わせて使う
    enum Face : std::size_t { Bold = 1, Italic = 2, Code = 4 };
    static constexpr std::size_t faceCount = 8;
    // 描画する1文字 (クラスタ)。位置はベースラインの左端
    struct TextItem
    {
        std::string_view cluster;
        char32_t codepoint = 0;
        double x = 0;
        double baseline = 0;
        double advance = 0;
        double scale = 1;     // 文字の大きさの倍率
        std::size_t face = 0; // Face の組み合わせ
        QColor color;
    };
    // clip の中に描く文字。続いて並ぶ文字は順に入っている
    struct TextLayer
    {
        QRectF clip;
        std::vector<TextItem> items;
    };

    // 描く先。重なるときは、後から描いたものが上になる
    class Canvas
    {
    public:
        virtual ~Canvas() = default;
        virtual void setClip(const QRectF &clip) = 0; // fillRect() と drawObject() に働く
        virtual void fillRect(const QRectF &rect, const QColor &color) = 0;
        // 文字の後ろの細い線。fillRect() と違い、文字の背景の色とはみなさない
        virtual void drawLines(const std::vector<QRectF> &lines, const QColor &color) = 0;
        virtual void drawText(const std::vector<TextLayer> &layers) = 0;
        virtual void drawObject(const IInlineObject &object, const QRectF &rect,
                                const QPalette &palette) = 0;
        virtual double pixelRatio() const = 0; // 描く先の1ピクセルと論理座標の比
    };
    void paintScene(Canvas &canvas, const RenderScene &scene) const;

    // 派生クラスのコンストラクタで呼ぶ
    void setDefaultOptions();

    // code なら、コード用のフォントを準備する。通常のフォントの後に、指定があるときだけ呼ぶ
    virtual FontExtent prepareFont(const QFont &font, bool code) = 0;
    // 倍率 1 で、太字や斜体でない文字の幅
    virtual double measureCluster(std::string_view cluster, char32_t codepoint,
                                  bool code) const = 0;
    virtual void drawText(QPainter &painter, const std::vector<TextLayer> &layers) const = 0;

    // 表示する文字列。制御文字は、^A か <85> の形にする
    static QString displayText(std::string_view cluster, char32_t codepoint);

private:
    class PainterCanvas;
    struct Colors;
    struct Row;
    struct Line; // 下線・取り消し線・波線と、タブと全角の空白の記号
    bool isMarkShown(char32_t c) const;
    // 行の最後に付ける、改行かテキストの終わりの記号。なければ空
    std::string_view endMark(const RenderScene &scene, const Row &row) const;
    double endMarkWidth(std::string_view mark, double scale) const;
    // 折り返しとタブ位置の目安。area はテキストの部分、origin は行頭の x 座標
    double wrapGuideOffset() const;
    void paintGuideAreas(Canvas &canvas, const QRectF &area, double origin,
                         const Colors &colors) const;
    void paintGuideLines(Canvas &canvas, const QRectF &area, double origin,
                         const Colors &colors) const;
    Row layOut(const RenderScene &scene, const RenderRow &item, double left) const;
    void paintBackground(Canvas &canvas, const RenderScene &scene, const Row &row,
                         const Colors &colors) const;
    void collectText(const RenderScene &scene, const Row &row, const Colors &colors,
                     double pixelRatio, std::vector<TextItem> &items,
                     std::vector<Line> &lines) const;
    void addTabArrow(double left, double right, double baseline, double scale, double pixelRatio,
                     const QColor &color, std::vector<Line> &lines) const;
    void addSpaceBox(double left, double width, double baseline, double scale, double pixelRatio,
                     const QColor &color, std::vector<Line> &lines) const;
    void addWave(double origin, double left, double right, double baseline, double scale,
                 double pixelRatio, const QColor &color, std::vector<Line> &lines) const;
    void paintForeground(Canvas &canvas, const RenderScene &scene, const Row &row,
                         const Colors &colors) const;

    // 通常のフォントと、コード用のフォントの寸法
    struct FontMetrics
    {
        double ascent = 0;
        double rowHeight = 1;
        double tabWidth = 1;
        // 幅のキャッシュ。負の値は未計測
        mutable std::vector<float> bmpAdvances;
        mutable std::unordered_map<std::string, float> otherAdvances;
    };
    void setMetrics(const QFont &font, bool code);
    double cachedAdvance(std::string_view cluster, char32_t codepoint, bool code) const;

    RenderOptions m_options;
    FontMetrics m_body;
    FontMetrics m_code;
    double m_digitWidth = 0;
};

} // namespace igusado::igusa
