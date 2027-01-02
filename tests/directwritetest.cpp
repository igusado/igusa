// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "tester.h"

#include "layout/linemaps.h"

#include <igusado/igusa/buffer/utf8memorybuffer.h>
#include <igusado/igusa/editor/markdowneditor.h>
#include <igusado/igusa/render/directwritetextrenderer.h>
#include <igusado/igusa/render/qttextrenderer.h>

#include <QGuiApplication>
#include <QImage>
#include <QLocale>
#include <QPainter>
#include <QPixmap>

#include <algorithm>
#include <chrono>
#include <cmath>

using namespace igusado::igusa;

namespace {

// Qt の描画と比べられるかどうか。offscreen では、Qt にフォントがない
bool canCompareWithQt()
{
    return QGuiApplication::platformName() == QLatin1String("windows");
}

// 行の高さを Qt と比べられるかどうか。日本語の環境でなければ、日本語を補うフォントが Qt と違ったり、
// 日本語のフォント名を Qt が認識しなかったりする
bool canCompareMetricsWithQt()
{
    return canCompareWithQt() && QLocale::system().language() == QLocale::Japanese;
}

bool isColorful(QRgb pixel)
{
    const int high = std::max({qRed(pixel), qGreen(pixel), qBlue(pixel)});
    const int low = std::min({qRed(pixel), qGreen(pixel), qBlue(pixel)});
    return high - low > 120;
}

// 背景と違う色のピクセルを囲む範囲
QRect inkBounds(const QImage &image)
{
    QRect bounds;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (image.pixel(x, y) != qRgb(255, 255, 255))
                bounds |= QRect(x, y, 1, 1);
        }
    }
    return bounds;
}

long long inkAmount(const QImage &image)
{
    long long sum = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x)
            sum += 255 - qGray(image.pixel(x, y));
    }
    return sum;
}

RenderOptions plainOptions(const QFont &font)
{
    RenderOptions options;
    options.font = font;
    options.showLineNumbers = false;
    options.textColor = Qt::black;
    options.backgroundColor = Qt::white;
    return options;
}

// 1行のテキストを描く
QImage drawLine(const ITextRenderer &renderer, const std::string &text, double ratio = 1,
                const TextStyle &style = {}, double scale = 1, QPointF at = {})
{
    Utf8MemoryBuffer buffer;
    buffer.assign(text);
    RenderScene scene;
    scene.reader = &buffer;
    scene.size = QSizeF(400, 60);
    RenderRow row;
    row.row = {0, 0, buffer.size(), true, true};
    row.height = renderer.rowHeight() * scale;
    row.ascent = renderer.rowAscent() * scale;
    row.scale = scale;
    scene.rows.push_back(row);
    scene.styles.push_back({0, buffer.size(), style});
    QImage image(static_cast<int>(420 * ratio), static_cast<int>(80 * ratio), QImage::Format_RGB32);
    image.setDevicePixelRatio(ratio);
    image.fill(Qt::white);
    QPainter painter(&image);
    painter.translate(at);
    renderer.paint(painter, scene);
    return image;
}

void testMetrics(Tester &t)
{
    QtTextRenderer qt;
    const auto direct = DirectWriteTextRenderer::create();
    CHECK(direct != nullptr);
    if (!direct)
        return;
    const auto near = [](double a, double b, double limit) { return std::abs(a - b) <= limit; };
    // Qt で使われるフォント。失敗の原因を調べるために表示する
    const auto qtFonts = [&qt] {
        const QFont &font = qt.options().font;
        return "  Qt: " + usedFonts(QStringLiteral("a"), font) + ", "
            + usedFonts(QStringLiteral("あ"), font) + ", " + usedFonts(QStringLiteral("漢"), font)
            + "\n";
    };
    const bool sameDefault
        = !canCompareMetricsWithQt() || near(qt.rowHeight(), direct->rowHeight(), 2);
    if (!sameDefault) {
        t.result.log += "default: " + std::to_string(qt.rowHeight()) + " / "
            + std::to_string(direct->rowHeight()) + "\n" + qtFonts();
    }
    CHECK(sameDefault); // 既定のフォント
    for (const char *family : {"Consolas", "Arial", "Meiryo", "Yu Gothic UI", "MS Gothic",
                               "Yu Gothic UI Semibold", "ＭＳ ゴシック"}) {
        const RenderOptions options = plainOptions(QFont(QString::fromUtf8(family), 11));
        qt.setOptions(options);
        direct->setOptions(options);
        const std::string text = "The quick brown fox 0123";
        const double a = RowMeasurer(qt).width(text);
        const double b = RowMeasurer(*direct).width(text);
        const bool same = !canCompareMetricsWithQt()
            || (near(qt.rowHeight(), direct->rowHeight(), 2) && near(a, b, a * 0.1));
        if (!same) {
            t.result.log += std::string(family) + ": " + std::to_string(qt.rowHeight()) + " / "
                + std::to_string(direct->rowHeight()) + ", " + std::to_string(a) + " / "
                + std::to_string(b) + "\n" + qtFonts();
        }
        CHECK(same); // Qt は幅をピクセルに丸めることがある
        // 描いた文字の右端は、測った幅と合う
        for (const char *line : {"MMMMMMMMMMMMMMMMMMMMH", "日本語のテキストを混ぜたH"}) {
            const QRect ink = inkBounds(drawLine(*direct, line));
            CHECK(near(ink.right(), direct->textLeft(1) + RowMeasurer(*direct).width(line), 4));
        }
    }
    // 存在しないフォントや、いろいろな文字でも動く
    direct->setOptions(plainOptions(QFont(QStringLiteral("no such font"), 11)));
    CHECK(!inkBounds(drawLine(*direct, "abc")).isEmpty());
    CHECK(direct->advance("\x01", 1) > 0);
    CHECK(direct->advance("e\xCC\x81", 'e') == direct->advance("e", 'e'));
    drawLine(*direct, "\xEF\xBB\xBF \xC2\x85 \xE2\x80\xA8 \xD7\xA9\xD7\x9C \xD8\xB9\xD8\xB1 "
                      "\xE0\xA4\x95\xE0\xA5\x8D\xE0\xA4\xB7 \xF4\x8F\xBF\xBF");
    // 2番目に指定したフォントを使う
    QFont fonts;
    fonts.setFamilies({QStringLiteral("Consolas"), QStringLiteral("MS Gothic")});
    fonts.setPixelSize(20);
    direct->setOptions(plainOptions(fonts));
    const QImage mixed = drawLine(*direct, "漢字かな");
    const double baseline = direct->rowAscent();
    QFont single(QStringLiteral("MS Gothic"));
    single.setPixelSize(20);
    direct->setOptions(plainOptions(single));
    CHECK(mixed.copy(inkBounds(mixed))
          == drawLine(*direct, "漢字かな", 1, {}, 1, {0, std::round(baseline)
                                                           - std::round(direct->rowAscent())})
                 .copy(inkBounds(mixed)));
}

void testDrawing(Tester &t)
{
    const auto direct = DirectWriteTextRenderer::create();
    if (!direct)
        return;
    direct->setOptions(plainOptions(QFont(QStringLiteral("Consolas"), 11)));
    const std::string text = "Hello 日本語 fi ->";
    const QImage plain = drawLine(*direct, text);
    CHECK(plain == drawLine(*direct, text));
    CHECK(inkAmount(plain) > 1000);

    // コード用のフォントは、それを通常のフォントにしたときと同じ形になる
    RenderOptions codeOptions = plainOptions(QFont(QStringLiteral("Consolas"), 11));
    codeOptions.codeFont = QFont(QStringLiteral("Arial"), 14);
    TextStyle code;
    code.codeFont = true;
    TextStyle boldCode = code;
    boldCode.bold = true;
    TextStyle boldOnly;
    boldOnly.bold = true;
    direct->setOptions(codeOptions);
    const QImage inCode = drawLine(*direct, text, 1, code);
    const QImage inBoldCode = drawLine(*direct, text, 1, boldCode);
    CHECK(drawLine(*direct, text) == plain);
    direct->setOptions(plainOptions(*codeOptions.codeFont));
    const auto trimmed = [](const QImage &image) { return image.copy(inkBounds(image)); };
    CHECK(trimmed(inCode) == trimmed(drawLine(*direct, text)));
    CHECK(trimmed(inBoldCode) == trimmed(drawLine(*direct, text, 1, boldOnly)));
    direct->setOptions(plainOptions(QFont(QStringLiteral("Consolas"), 11)));

    // 太字と斜体、大きな文字
    TextStyle bold;
    bold.bold = true;
    TextStyle italic;
    italic.italic = true;
    CHECK(inkAmount(drawLine(*direct, text, 1, bold)) > inkAmount(plain) * 11 / 10);
    CHECK(drawLine(*direct, text, 1, italic) != plain);
    const QRect ink = inkBounds(plain);
    const QRect large = inkBounds(drawLine(*direct, text, 1, {}, 2));
    CHECK(std::abs(large.height() - ink.height() * 2) <= 3);
    CHECK(std::abs(large.width() - ink.width() * 2) <= 4);

    // 色。絵文字には色が付き、普通の文字は指定した色になる
    const auto colorful = [](const QImage &image) {
        int count = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x)
                count += isColorful(image.pixel(x, y));
        }
        return count;
    };
    // ClearType は文字の縁に色が付くので使わない
    QFont gray(QStringLiteral("Consolas"), 11);
    gray.setStyleStrategy(QFont::NoSubpixelAntialias);
    direct->setOptions(plainOptions(gray));
    CHECK(colorful(drawLine(*direct, "😀👨‍👩‍👧🍎", 2)) > 200);
    CHECK(colorful(drawLine(*direct, text, 2)) == 0);
    TextStyle red;
    red.color = Qt::red;
    CHECK(colorful(drawLine(*direct, text, 2, red)) > 200);

    // 下線と取り消し線は、共通の処理がどちらの描画エンジンでも描く
    QtTextRenderer qt;
    qt.setOptions(plainOptions(gray));
    for (const ITextRenderer *renderer : {static_cast<const ITextRenderer *>(direct.get()),
                                          static_cast<const ITextRenderer *>(&qt)}) {
        for (const auto member : {&TextStyle::underline, &TextStyle::strikeOut}) {
            TextStyle style;
            style.*member = true;
            const QImage image = drawLine(*renderer, text, 1, style);
            const int width = static_cast<int>(RowMeasurer(*renderer).width(text));
            int longest = 0; // 黒が横に続く長さ
            for (int y = 0; y < image.height(); ++y) {
                int length = 0;
                for (int x = 0; x < image.width(); ++x) {
                    length = image.pixel(x, y) == qRgb(0, 0, 0) ? length + 1 : 0;
                    longest = std::max(longest, length);
                }
            }
            CHECK(longest >= width - 2);
        }
    }

    // 画面の拡大率と、ピクセルの途中から始まる位置。範囲の外には描かない
    for (const double ratio : {1.0, 1.25, 1.5, 2.0}) {
        for (const QPointF at : {QPointF(0, 0), QPointF(3, 5), QPointF(0.4, 7.3)}) {
            RenderOptions options = direct->options();
            options.backgroundColor = QColor(200, 220, 240);
            direct->setOptions(options);
            const QImage image = drawLine(*direct, text, ratio, {}, 1, at);
            const QRect area = inkBounds(image);
            CHECK(std::abs(area.left() - at.x() * ratio) <= 1);
            CHECK(std::abs(area.top() - at.y() * ratio) <= 1);
            CHECK(std::abs(area.right() + 1 - (at.x() + 400) * ratio) <= 1);
            CHECK(std::abs(area.bottom() + 1 - (at.y() + 60) * ratio) <= 1);
        }
    }
}

void testEditor(Tester &t)
{
    MarkdownEditor editor;
    editor.resize(500, 300);
    std::string text = "# 見出し Heading\n\n**太字** *斜体* `code` ~~取り消し~~ 😀 [link](x)\n";
    text += "The quick brown fox jumps over the lazy dog. 吾輩は猫である。名前はまだ無い。"
            "どこで生れたかとんと見当がつかぬ。\n";
    for (int i = 0; i < 100; ++i)
        text += "line " + std::to_string(i) + "\n";
    editor.buffer().assign(text);
    WrapSettings wrap;
    wrap.mode = WrapMode::Pixels;
    editor.setWrapSettings(wrap);
    RenderOptions options = editor.renderOptions();
    options.selectionColor = QColor(255, 0, 0);
    options.lineNumberBackgroundColor = QColor(1, 2, 3);
    options.showLineBreaks = true;
    editor.setRenderOptions(options);
    editor.setSelection({40, 60});

    const auto grab = [&](const char *name) {
        const QImage image = editor.grab().toImage().convertToFormat(QImage::Format_RGB32);
        const QString directory = qEnvironmentVariable("IGUSA_TEST_IMAGE_DIR");
        if (!directory.isEmpty())
            image.save(directory + QLatin1Char('/') + QLatin1String(name) + QLatin1String(".png"));
        return image;
    };
    const auto count = [](const QImage &image, QRgb color) {
        int result = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x)
                result += image.pixel(x, y) == color;
        }
        return result;
    };
    const QImage before = grab("renderer_qt");
    const TextSelection selection = editor.selection();
    auto direct = DirectWriteTextRenderer::create();
    if (!direct)
        return;
    editor.setRenderer(std::move(direct));
    CHECK(editor.renderOptions().selectionColor == QColor(255, 0, 0)); // オプションは引き継ぐ
    CHECK(editor.selection() == selection && editor.buffer().text() == text);
    const QImage after = grab("renderer_directwrite");
    for (const QRgb color : {qRgb(255, 0, 0), qRgb(1, 2, 3)}) {
        const int a = count(before, color);
        const int b = count(after, color);
        CHECK(b > 100 && (!canCompareWithQt() || std::abs(a - b) < a / 4));
    }
    // 入れ替えた後も、編集・折り返し・カーソルが動く
    editor.setSelection({0, 0});
    editor.insertText("日本語 text ");
    editor.resize(250, 300);
    const std::int64_t rows = editor.lineMap().rowCount();
    CHECK(rows > editor.buffer().lineCount());
    CHECK(editor.caretRect().height() > 0);
    grab("renderer_narrow");
    editor.setRenderer(std::make_unique<QtTextRenderer>());
    editor.undo();
    editor.resize(500, 300);
    CHECK(grab("renderer_back") != after);
    editor.setSelection(selection);
    CHECK(grab("renderer_back") == before);
}

} // namespace

void testDirectWrite(Tester &t)
{
    testMetrics(t);
    testDrawing(t);
    testEditor(t);
}

void measureDirectWrite(Tester &t)
{
    using Clock = std::chrono::steady_clock;
    const auto run = [&](const std::string &name, auto function) {
        const auto start = Clock::now();
        function();
        const auto elapsed = std::chrono::duration<double, std::milli>(Clock::now() - start);
        t.result.log += name + ": " + std::to_string(elapsed.count()) + " ms\n";
    };
    std::string text;
    while (text.size() < 10u * 1024 * 1024)
        text += "The quick brown fox jumps over the lazy dog / 日本語のテキストを表示する\n";
    for (const bool direct : {false, true}) {
        const std::string name = direct ? "directwrite: " : "qt: ";
        MarkdownEditor editor;
        editor.setMarkdownEnabled(false);
        editor.resize(1000, 800);
        if (direct) {
            auto renderer = DirectWriteTextRenderer::create();
            CHECK(renderer != nullptr);
            if (!renderer)
                return;
            editor.setRenderer(std::move(renderer));
        }
        editor.buffer().assign(text);
        run(name + "first paint", [&] { editor.grab(); });
        run(name + "paint x200", [&] {
            for (int i = 0; i < 200; ++i) {
                editor.scrollTo(0, i * 1000);
                editor.grab();
            }
        });
        WrapSettings wrap;
        wrap.mode = WrapMode::Pixels;
        run(name + "10MB wrap by pixels", [&] { editor.setWrapSettings(wrap); });
    }
}
