// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "tester.h"

#include "markdown_editor/markdownwindow.h"
#include "render/glyphatlas.h"

#include <igusado/igusa/buffer/utf8memorybuffer.h>
#include <igusado/igusa/decoration/inlineobjects.h>
#include <igusado/igusa/editor/markdowneditor.h>
#include <igusado/igusa/render/rhitextrenderer.h>

#include <QAction>
#include <QApplication>
#include <QFontDatabase>
#include <QFontInfo>
#include <QGuiApplication>
#include <QInputMethodEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QRhiWidget>
#include <QScrollBar>

#include <cmath>
#include <memory>

using namespace igusado::igusa;

namespace {

class Editor final : public MarkdownEditor
{
public:
    using MarkdownEditor::MarkdownEditor;
    using MarkdownEditor::renderer;
};

// GPU で描いている描画面。QPainter での描画に戻ったエディタでは nullptr
QRhiWidget *surfaceOf(QWidget &editor)
{
    QRhiWidget *surface = editor.findChild<QRhiWidget *>();
    return surface && !surface->isHidden() ? surface : nullptr;
}

// 描画面は、表示したエディタだけで働く
void present(QWidget &editor)
{
    editor.setAttribute(Qt::WA_ShowWithoutActivating);
    editor.show();
    QApplication::processEvents();
}

QImage shot(QWidget &editor)
{
    return editor.grab().toImage().convertToFormat(QImage::Format_RGB32);
}

int countColor(const QImage &image, const QColor &color)
{
    int count = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x)
            count += image.pixelColor(x, y) == color;
    }
    return count;
}

// 小さな四角に分けて平均した明るさの、最大の差。文字のなめらかさの違いは無視できる
double difference(const QImage &a, const QImage &b)
{
    if (a.size() != b.size())
        return 255;
    constexpr int cell = 8;
    double worst = 0;
    for (int top = 0; top + cell <= a.height(); top += cell) {
        for (int left = 0; left + cell <= a.width(); left += cell) {
            double sum = 0;
            for (int y = top; y < top + cell; ++y) {
                for (int x = left; x < left + cell; ++x)
                    sum += qGray(a.pixel(x, y)) - qGray(b.pixel(x, y));
            }
            worst = std::max(worst, std::abs(sum) / (cell * cell));
        }
    }
    return worst;
}

void ime(TextEditorEngine &editor, const QString &preedit, const QString &commit = {})
{
    QInputMethodEvent event(preedit, {});
    event.setCommitString(commit);
    QApplication::sendEvent(&editor, &event);
}

void testAtlas(Tester &t)
{
    GlyphAtlas atlas;
    CHECK(atlas.takeUploads().size() == 1); // 塗りつぶし用の白い点
    QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    const GlyphAtlas::Glyph *a = atlas.find("a", QStringLiteral("a"), font, 1, 0);
    CHECK(a && !a->source.isEmpty() && !a->isColored);
    CHECK(atlas.find("a", QStringLiteral("a"), font, 1, 0) == a);
    CHECK(atlas.takeUploads().size() == 1 && atlas.takeUploads().empty());
    const GlyphAtlas::Glyph *space = atlas.find(" ", QStringLiteral(" "), font, 1, 0);
    CHECK(space && space->source.isEmpty() && atlas.takeUploads().empty());

    // 結合文字を付けても、元の文字が欠けない
    for (const char *family : {"", "BIZ UDGothic", "Noto Sans CJK JP"}) {
        const QFont each = *family ? QFont(QString::fromLatin1(family), 12) : font;
        const QString base = QStringLiteral("か");
        const QString combined = base + QChar(0x3099);
        const std::string key = std::string(family) + "/";
        const int width = atlas.find(key + "1", base, each, 1, 0)->source.width();
        CHECK(atlas.find(key + "2", combined, each, 1, 0)->source.width() >= width - 1);
    }

    // 重ならずに入り、いっぱいになったら nullptr になる
    atlas.reset(128);
    std::vector<QRect> used = {QRect(0, 0, 3, 3)};
    bool full = false;
    bool separate = true;
    for (char32_t c = 0x4E00; c < 0x4F00 && !full; ++c) {
        const QString text = QString::fromUcs4(&c, 1);
        const GlyphAtlas::Glyph *glyph = atlas.find(text.toStdString(), text, font, 1, 0);
        full = !glyph;
        if (!glyph || glyph->source.isEmpty())
            continue;
        for (const QRect &other : used)
            separate = separate && !other.adjusted(0, 0, 1, 1).intersects(glyph->source);
        separate = separate && QRect(0, 0, 128, 128).contains(glyph->source);
        used.push_back(glyph->source);
    }
    CHECK(full && separate && used.size() > 10);
}

void testFrame(Tester &t)
{
    // 文字の種類が多いと、アトラスを大きくして作り直す
    std::string text;
    for (char32_t c = 0x4E00; c < 0x4E00 + 1500; ++c) {
        text += QString::fromUcs4(&c, 1).toStdString();
        if (c % 50 == 49)
            text += '\n';
    }
    Editor editor(std::make_unique<Utf8MemoryBuffer>(), std::make_unique<RhiTextRenderer>());
    const auto &renderer = static_cast<const RhiTextRenderer &>(editor.renderer());
    editor.buffer().assign(text);
    RenderScene scene;
    scene.reader = &editor.buffer();
    scene.size = QSizeF(2000, 1000);
    for (std::int64_t row = 0; row < editor.lineMap().rowCount(); ++row) {
        const double height = renderer.rowHeight();
        scene.rows.push_back({editor.lineMap().rowAt(row), static_cast<double>(row) * height,
                              height, renderer.rowAscent(), 1, false, {}});
    }
    GlyphAtlas atlas;
    atlas.reset(128);
    RhiTextRenderer::Frame frame;
    renderer.buildFrame(frame, atlas, scene, 1, 4096);
    CHECK(atlas.size() > 128 && frame.quads.size() > 1000);
    CHECK(frame.batches.size() == 1 && frame.batches[0].count == frame.quads.size());
    bool inside = true;
    for (const RhiTextRenderer::Quad &quad : frame.quads) {
        inside = inside && quad.rect[0] >= 0 && quad.rect[1] >= 0
            && quad.rect[0] + quad.rect[2] <= 2000 && quad.rect[1] + quad.rect[3] <= 1000;
    }
    CHECK(inside);
    // 上限でも入りきらないときに、終わらなくならない
    atlas.reset(128);
    renderer.buildFrame(frame, atlas, scene, 1, 128);
    CHECK(atlas.size() == 128);
}

// 濃さが合わないときに原因を調べるための情報。Qt だけで描いたときの濃さも書き出す
std::string weightDetails(const QFont &font, double pixelRatio)
{
    const auto ink = [&](QImage::Format format, QColor text, QColor background) {
        QImage image(QSize(400, 60) * pixelRatio, format);
        image.setDevicePixelRatio(pixelRatio);
        image.fill(background);
        QPainter painter(&image);
        painter.setPen(text);
        painter.setFont(font);
        painter.drawText(QPointF(10, 40), QStringLiteral("The quick brown fox 日本語"));
        painter.end();
        double sum = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                sum += background.alpha() == 0
                    ? image.pixelColor(x, y).alpha()
                    : std::abs(qGray(image.pixel(x, y)) - qGray(background.rgb()));
            }
        }
        return " " + std::to_string(std::lround(sum));
    };
    const QFontInfo info(font);
    std::string text = "platform " + QGuiApplication::platformName().toStdString() + ", scale "
        + std::to_string(pixelRatio) + ", font " + info.family().toStdString() + " "
        + std::to_string(info.pixelSize()) + ", Qt " + qVersion() + "\nink:";
    for (const QImage::Format format :
         {QImage::Format_RGB32, QImage::Format_ARGB32_Premultiplied}) {
        text += ink(format, Qt::black, Qt::white) + ink(format, Qt::white, Qt::black);
    }
    return text + ink(QImage::Format_ARGB32_Premultiplied, Qt::white, Qt::transparent) + "\n";
}

// 文字の線の太さ (濃さの合計) が、Qt の描画エンジンと同じになる。
// Qt は、文字と背景の色に応じて縁の濃さを変える
void testWeight(Tester &t)
{
    const auto document = std::make_shared<TextDocument>(std::make_unique<Utf8MemoryBuffer>());
    Editor qt(document);
    Editor gpu(document, std::make_unique<RhiTextRenderer>());
    std::string text;
    for (int i = 0; i < 12; ++i)
        text += "The quick brown fox 0123 日本語の表示\n";
    qt.buffer().assign(text);
    struct Case
    {
        QColor text;
        QColor background;
        bool selected;
    };
    const QColor blue(0, 70, 150);
    std::string details;
    bool allSame = true;
    for (const Case &c : {Case{Qt::black, Qt::white, false}, Case{Qt::white, Qt::black, false},
                          Case{QColor(110, 110, 110), Qt::white, false},
                          Case{QColor(220, 220, 220), QColor(30, 30, 30), false},
                          Case{Qt::white, blue, true}}) {
        double ink[2] = {};
        constexpr int bandCount = 8;
        double bands[2][bandCount] = {}; // 左から順に分けた部分ごとの値
        QImage images[2];
        for (Editor *editor : {&qt, &gpu}) {
            RenderOptions options = editor->renderOptions();
            options.showLineNumbers = false;
            options.textColor = c.selected ? QColor(Qt::black) : c.text;
            options.backgroundColor = c.selected ? QColor(Qt::white) : c.background;
            options.selectedTextColor = c.text;
            options.selectionColor = c.background;
            // GPU では文字をグレースケールでなめらかにするので、Qt も同じにする。Linux では、
            // 画面の赤・緑・青の並びを使ってなめらかにする設定が多い
            options.font.setStyleStrategy(QFont::NoSubpixelAntialias);
            editor->setRenderOptions(options);
            editor->resize(600, 400);
            present(*editor);
            editor->setSelection({0, c.selected ? editor->buffer().size() : 0});
            const QImage image = shot(*editor);
            images[editor == &gpu] = image;
            // 文字のある部分だけを、カーソルを除いて調べる
            const double ratio = image.devicePixelRatio();
            const QRect area(QPoint(static_cast<int>(12 * ratio), static_cast<int>(4 * ratio)),
                             QSize(static_cast<int>(160 * ratio), static_cast<int>(180 * ratio)));
            for (int y = area.top(); y <= area.bottom(); ++y) {
                for (int x = area.left(); x <= area.right(); ++x) {
                    const int value = std::abs(qGray(image.pixel(x, y))
                                               - qGray(c.background.rgb()));
                    ink[editor == &gpu] += value;
                    bands[editor == &gpu][(x - area.left()) * bandCount / area.width()] += value;
                }
            }
        }
        CHECK(surfaceOf(gpu) && ink[0] > 1000);
        const double ratio = ink[1] / ink[0];
        details += "weight: " + std::to_string(ratio) + " (";
        for (int i = 0; i < bandCount; ++i)
            details += " " + std::to_string(bands[1][i] / std::max(1.0, bands[0][i])).substr(0, 5);
        details += " )\n";
        // Qt は、縁の濃さを赤・緑・青ごとに変える。文字の形は1つの濃さで持つので、
        // 色の付いた背景では近い値にしかならない
        const double limit = c.selected ? 0.04 : 0.015;
        allSame = allSame && std::abs(ratio - 1) <= limit;
        CHECK(std::abs(ratio - 1) <= limit);
        // 等倍の表示では、1ピクセルより細かい位置まで Qt と同じになる
        if (!c.selected && images[0].devicePixelRatio() == 1) {
            int different = 0;
            for (int y = 4; y < 180; ++y) {
                for (int x = 12; x < 160; ++x) {
                    different += std::abs(qGray(images[0].pixel(x, y))
                                          - qGray(images[1].pixel(x, y)))
                        > 12;
                }
            }
            const bool matches = different <= 50; // 色の丸めで、わずかに違うことがある
            if (!matches) {
                allSame = false;
                details += "different pixels: " + std::to_string(different) + "\n";
            }
            CHECK(matches);
        }
    }
    if (!allSame)
        t.result.log += details + weightDetails(gpu.renderOptions().font, gpu.devicePixelRatioF());
}

// Qt の描画エンジンと同じ内容が描かれる
void testSameAsQt(Tester &t)
{
    const QColor red(255, 0, 0);
    const auto document = std::make_shared<TextDocument>(std::make_unique<Utf8MemoryBuffer>());
    Editor qt(document);
    Editor gpu(document, std::make_unique<RhiTextRenderer>());
    gpu.resize(600, 400);
    CHECK(!surfaceOf(gpu) && shot(gpu) == shot(gpu)); // 表示するまでは QPainter で描く
    present(qt);
    present(gpu);
    CHECK(surfaceOf(gpu) && !surfaceOf(qt));
    const QString images = qEnvironmentVariable("IGUSA_TEST_IMAGE_DIR");
    int index = 0;
    const auto same = [&](double limit = 40) {
        const QImage a = shot(qt);
        const QImage b = shot(gpu);
        if (!surfaceOf(gpu)) {
            t.result.log += "not drawn by the GPU\n";
            return false;
        }
        if (!images.isEmpty()) {
            a.save(images + QStringLiteral("/gpu%1-qt.png").arg(index));
            b.save(images + QStringLiteral("/gpu%1-gpu.png").arg(index));
        }
        ++index;
        const double value = difference(a, b);
        if (value > limit) {
            t.result.log += "image " + std::to_string(index - 1) + ": "
                + std::to_string(value) + "\n";
        }
        return value <= limit;
    };
    const auto both = [&](auto function) {
        function(qt);
        function(gpu);
    };
    both([](Editor &e) {
        e.resize(600, 400);
        RenderOptions options = e.renderOptions();
        options.showSpaces = options.showTabs = true;
        options.showLineBreaks = options.distinguishLineBreaks = true;
        options.showFullWidthSpaces = options.showEndOfFile = true;
        e.setRenderOptions(options);
    });
    qt.insertText("# 見出し Heading\n\n**太字** *斜体* ~~取り消し線~~ `code`\tタブ　全角\n"
                  "絵文字 👨‍👩‍👧😀 結合 か\xE3\x82\x99 e\xCC\x81 制御 \x01\xC2\x85\n[リンク](https://example.com)\n");
    both([](Editor &e) { e.setSelection({10, 60}); });
    CHECK(same());
    CHECK(gpu.lineMap().rowCount() == qt.lineMap().rowCount());

    // タブの記号の位置
    for (const TabMark mark : {TabMark::Left, TabMark::Right, TabMark::Stretch}) {
        both([mark](Editor &e) {
            RenderOptions options = e.renderOptions();
            options.tabMark = mark;
            e.setRenderOptions(options);
        });
        CHECK(same());
    }

    // 波線は同じ位置に描かれる。重なる文字の縁だけは少し違う
    TextStyle wave;
    wave.waveUnderline = QColor(0, 160, 0);
    qt.setStyle({0, qt.buffer().size()}, wave);
    CHECK(same());
    // 文字は波線に重なるので、描かずに波線だけを比べる。絵文字は色の指定によらず描かれるので、
    // その前の行までにする
    qt.clearStyles();
    wave.color = QColor(0, 0, 0, 0);
    qt.setStyle({0, qt.buffer().lineStart(3)}, wave);
    // 選択した文字と記号は別の色で描くので、出さない
    const RenderOptions marked = qt.renderOptions();
    both([](Editor &e) {
        e.setSelection({0, 0});
        RenderOptions options = e.renderOptions();
        options.showSpaces = options.showTabs = options.showLineBreaks = false;
        options.showFullWidthSpaces = options.showEndOfFile = false;
        options.showControlCharacters = false;
        e.setRenderOptions(options);
    });
    const int wavePixels = countColor(shot(qt), wave.waveUnderline);
    const int gpuWavePixels = countColor(shot(gpu), wave.waveUnderline);
    CHECK(wavePixels > 300);
    if (std::abs(gpuWavePixels - wavePixels) > wavePixels / 100) {
        t.result.log += "wave: " + std::to_string(wavePixels) + ", "
            + std::to_string(gpuWavePixels) + "\n";
    }
    CHECK(std::abs(gpuWavePixels - wavePixels) <= wavePixels / 100);
    both([&](Editor &e) {
        e.setRenderOptions(marked);
        e.setSelection({10, 60});
    });
    qt.clearStyles();

    // カーソルのある行の背景色
    const QColor caretLine(255, 240, 180);
    both([&](Editor &e) {
        RenderOptions options = e.renderOptions();
        options.highlightCaretLine = true;
        options.caretLineColor = caretLine;
        e.setRenderOptions(options);
    });
    CHECK(same() && countColor(shot(gpu), caretLine) > 1000);
    const QColor caretLineNumber(180, 200, 255);
    both([&](Editor &e) {
        RenderOptions options = e.renderOptions();
        options.highlightCaretLineNumber = true;
        options.caretLineNumberColor = caretLineNumber;
        options.markBackgroundColor = QColor(200, 240, 200);
        e.setRenderOptions(options);
    });
    CHECK(same() && countColor(shot(gpu), caretLineNumber) > 300);
    both([](Editor &e) {
        RenderOptions options = e.renderOptions();
        options.highlightCaretLine = false;
        options.highlightCaretLineNumber = false;
        options.markBackgroundColor = QColor();
        e.setRenderOptions(options);
    });

    // 行番号を指した行
    const QColor guide(230, 90, 0);
    const QColor guideNumber(140, 230, 230);
    both([&](Editor &e) {
        RenderOptions options = e.renderOptions();
        options.showLineGuide = true;
        options.lineGuideColor = guide;
        options.lineGuideNumberColor = guideNumber;
        e.setRenderOptions(options);
        const QPointF at(3, e.caretRect().center().y());
        QMouseEvent move(QEvent::MouseMove, at, e.mapToGlobal(at), Qt::NoButton, Qt::NoButton,
                         Qt::NoModifier);
        QCoreApplication::sendEvent(&e, &move);
    });
    CHECK(same() && countColor(shot(gpu), guide) > 100);
    CHECK(countColor(shot(gpu), guideNumber) > 100);
    both([](Editor &e) {
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(&e, &leave);
    });
    CHECK(same() && countColor(shot(gpu), guide) == 0);

    // 折り返しとタブ位置の目安
    const QColor wrapGuide(230, 60, 60);
    const QColor tabGuide(60, 180, 60);
    for (const GuideShape shape : {GuideShape::Line, GuideShape::Area, GuideShape::None}) {
        for (const GuideLineStyle style : {GuideLineStyle::Solid, GuideLineStyle::Dot}) {
            both([&](Editor &e) {
                RenderOptions options = e.renderOptions();
                options.wrapGuide = options.tabGuide = shape;
                options.wrapGuideLineStyle = options.tabGuideLineStyle = style;
                options.wrapGuideCharacters = 30;
                options.wrapGuideLineColor = wrapGuide;
                options.tabGuideLineColor = tabGuide;
                e.setRenderOptions(options);
            });
            CHECK(same());
            const bool isLine = shape == GuideShape::Line;
            CHECK((countColor(shot(gpu), wrapGuide) > 50) == isLine);
            CHECK((countColor(shot(gpu), tabGuide) > 100) == isLine);
        }
    }

    // コード用のフォント
    both([](Editor &e) {
        RenderOptions options = e.renderOptions();
        options.codeFont = QFont(QStringLiteral("Arial"), 14);
        e.setRenderOptions(options);
    });
    CHECK(same());
    both([](Editor &e) {
        RenderOptions options = e.renderOptions();
        options.codeFont.reset();
        e.setRenderOptions(options);
    });

    // 画像のオブジェクト。選択すると色が重なる
    QImage image(120, 60, QImage::Format_RGB32);
    image.fill(red);
    both([](Editor &e) { e.setSelection({e.buffer().size(), e.buffer().size()}); });
    gpu.insertObject(std::make_shared<ImageObject>(image));
    CHECK(same());
    const double ratio = gpu.devicePixelRatioF();
    const int area = qRound(120 * ratio) * qRound(60 * ratio);
    CHECK(countColor(shot(gpu), red) == area && countColor(shot(qt), red) == area);
    both([](Editor &e) { e.setSelection({0, e.buffer().size()}); });
    CHECK(same() && countColor(shot(gpu), red) == 0);

    // スクロールと、両方のスクロールバー
    qt.setSelection({0, 0});
    std::string text;
    for (int i = 0; i < 100; ++i)
        text += "row " + std::to_string(i) + std::string(120, 'x') + " end\n";
    qt.insertText(text);
    both([](Editor &e) {
        e.setSelection({0, 0});
        e.setRenderOptions(e.renderOptions()); // これまでに見えた行の幅を忘れ、範囲をそろえる
        e.scrollTo(37, 555.5);
    });
    CHECK(gpu.scrollX() == 37 && gpu.scrollY() == qt.scrollY());
    CHECK(same());

    // 変換中の文字
    both([](Editor &e) {
        e.scrollTo(0, 0);
        ime(e, QStringLiteral("変換中"));
    });
    CHECK(same());
    ime(gpu, {});
    ime(qt, {});

    // フォントと折り返しの変更
    both([](Editor &e) {
        RenderOptions options = e.renderOptions();
        options.font.setPointSizeF(options.font.pointSizeF() * 1.7);
        options.textColor = QColor(0, 0, 160);
        options.backgroundColor = QColor(255, 250, 230);
        e.setRenderOptions(options);
        WrapSettings wrap;
        wrap.mode = WrapMode::Pixels;
        e.setWrapSettings(wrap);
    });
    CHECK(same());
    // 暗い背景のパレット
    QPalette dark;
    dark.setColor(QPalette::Base, QColor(30, 30, 30));
    dark.setColor(QPalette::Text, QColor(220, 220, 220));
    both([&](Editor &e) {
        RenderOptions options = e.renderOptions();
        options.textColor = options.backgroundColor = QColor();
        e.setRenderOptions(options);
        e.setPalette(dark);
    });
    CHECK(same());
    CHECK(countColor(shot(gpu), QColor(30, 30, 30)) > 1000);
}

// 描画エンジンの入れ替えと、描画面が使えないとき
void testSwitching(Tester &t)
{
    Editor editor;
    editor.resize(400, 200);
    editor.insertText("text\nテキスト\n");
    present(editor);
    editor.clearFocus();
    const QImage before = shot(editor);
    for (int i = 0; i < 3; ++i) {
        editor.setRenderer(std::make_unique<RhiTextRenderer>());
        CHECK(surfaceOf(editor) != nullptr);
        CHECK(difference(shot(editor), before) < 40);
        CHECK(surfaceOf(editor) != nullptr); // 描いた後も GPU のまま
        editor.setRenderer(std::make_unique<QtTextRenderer>());
        QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        CHECK(!surfaceOf(editor));
        CHECK(shot(editor) == before);
    }
    editor.setRenderer(std::make_unique<RhiTextRenderer>());
    shot(editor);
    emit surfaceOf(editor)->renderFailed(); // 初期化できなかったとき
    CHECK(shot(editor) == before);          // QPainter での描画に戻る
    QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    CHECK(!surfaceOf(editor) && shot(editor) == before);
    for (const QScrollBar *bar : editor.findChildren<QScrollBar *>())
        CHECK(bar->updatesEnabled());
}

void testWindow(Tester &t)
{
    MarkdownWindow window;
    window.initialize(BufferKind::Utf8, RendererKind::Gpu);
    window.editor().insertText("abc\n");
    present(window);
    window.setSplitMode(SplitMode::SideBySide);
    CHECK(window.editors().size() == 2);
    for (TextEditorEngine *editor : window.editors())
        CHECK(surfaceOf(*editor) != nullptr);
    CHECK(window.setHexMode(true) && window.setHexMode(false));
    QApplication::processEvents();
    window.grab();
    for (TextEditorEngine *editor : window.editors())
        CHECK(surfaceOf(*editor) != nullptr);
    const auto choose = [&](const QString &name) {
        for (QAction *action : window.findChildren<QAction *>()) {
            if (action->text() == name)
                action->trigger();
        }
        QApplication::processEvents();
        QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    };
    choose(QStringLiteral("&Qt"));
    for (TextEditorEngine *editor : window.editors())
        CHECK(!surfaceOf(*editor));
    choose(QStringLiteral("&GPU"));
    for (TextEditorEngine *editor : window.editors())
        CHECK(surfaceOf(*editor) != nullptr);
    window.editor().history().markSaved();
}

} // namespace

void testRhi(Tester &t)
{
    // GPU を使えない環境では、表示しようとしたときに QPainter での描画に戻る
    if (QGuiApplication::platformName() == QStringLiteral("offscreen")) {
        Editor editor;
        editor.resize(300, 100);
        editor.insertText("text");
        editor.show();
        QApplication::processEvents();
        editor.clearFocus(); // カーソルの点滅で結果を変えない
        const QImage expected = shot(editor);
        editor.setRenderer(std::make_unique<RhiTextRenderer>());
        QApplication::processEvents();
        QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        editor.clearFocus(); // ウィンドウを作り直すと、フォーカスが戻る
        CHECK(!surfaceOf(editor) && shot(editor) == expected);
        t.result.log += "no GPU, fallback tested\n";
        return;
    }
    testAtlas(t);
    testFrame(t);
    // 描いた結果を読み出せない環境では、比べられない
    QRhiWidget probe;
    probe.resize(8, 8);
    if (probe.grabFramebuffer().isNull()) {
        t.result.log += "no GPU, images not tested\n";
        return;
    }
    testWeight(t);
    testSameAsQt(t);
    testSwitching(t);
    testWindow(t);
}
