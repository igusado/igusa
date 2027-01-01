// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
// Internal header: not part of the public API. It may change without notice.
#pragma once

#include <QImage>
#include <QPoint>
#include <QRect>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

class QFont;

namespace igusado::igusa {

// 文字と背景の明るさ (0〜255)。Qt は、この組み合わせに応じて文字の縁の濃さを変える。
// 形を使い回せるように、いくつかの段階にそろえる
struct GlyphContrast
{
    GlyphContrast() = default; // 縁の濃さを変えない
    GlyphContrast(int textGray, int backgroundGray);
    bool isNeutral() const { return text == background; }

    int text = 0;
    int background = 0;
};

// 文字の形を1枚の画像に貯める。GPU の描画エンジンが、テクスチャとして使う。
// 普通の文字は白で、絵文字などは元の色で入れる (どちらもアルファを掛けた色)
class GlyphAtlas
{
public:
    struct Glyph
    {
        QRect source;   // 画像の中の範囲。空なら描くものがない
        QPoint offset;  // ベースラインの左端から見た、左上の位置
        bool isColored = false;
    };
    // 横の位置は、ピクセルをこの数に分けた所にそろえる。Qt が分ける数はフォントの処理によって違い、
    // FreeType では4、ほかでは最大で12。12で切り捨てておくと、4で切り捨てた位置とも合う
    static constexpr int phases = 12;

    GlyphAtlas() { reset(initialSize); }

    // key の形がなければ、text を描いて加える。入りきらないときは nullptr
    const Glyph *find(const std::string &key, const QString &text, const QFont &font,
                      double pixelRatio, int phase, GlyphContrast contrast = {});
    // 空にして、大きさを変える
    void reset(int size);

    int size() const { return m_size; }
    // 塗りつぶしに使う白い点
    QPoint whitePixel() const { return {1, 1}; }

    struct Upload
    {
        QPoint position;
        QImage image;
    };
    // 前に取り出した後に加わった部分
    std::vector<Upload> takeUploads();

    static constexpr int initialSize = 1024;

private:
    bool place(QSize size, QPoint &position);

    int m_size = 0;
    // 棚のように、下へ詰めていく
    int m_shelfTop = 0;
    int m_shelfHeight = 0;
    int m_shelfEnd = 0;
    std::unordered_map<std::string, Glyph> m_glyphs;
    std::vector<Upload> m_uploads;
};

} // namespace igusado::igusa
