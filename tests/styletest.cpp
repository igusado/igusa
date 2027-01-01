// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "tester.h"

#include "decoration/rangedecorations.h"
#include "decoration/syntaxdecorations.h"
#include "styled_editor/cpphighlighter.h"

#include <igusado/igusa/buffer/utf8memorybuffer.h>
#include <igusado/igusa/editor/styledtexteditor.h>
#include <igusado/igusa/render/qttextrenderer.h>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFontDatabase>
#include <QFontInfo>
#include <QImage>
#include <QInputMethodEvent>
#include <QPixmap>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>

using namespace igusado::igusa;

namespace {

bool sameSpans(const StyleSpans &a, const StyleSpans &b)
{
    return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                      [](const StyleSpan &x, const StyleSpan &y) {
                          return x.offset == y.offset && x.length == y.length && x.style == y.style;
                      });
}

// 1バイトごとの装飾に展開する。範囲の順序と重なりも確かめる
std::vector<TextStyle> expand(Tester &t, const StyleSpans &spans, std::size_t size)
{
    std::vector<TextStyle> result(size);
    TextOffset last = 0;
    bool ok = true;
    for (const StyleSpan &span : spans) {
        ok = ok && span.offset >= last && span.length > 0
            && span.end() <= static_cast<TextOffset>(size);
        if (!ok)
            break;
        std::fill(result.begin() + span.offset, result.begin() + span.end(), span.style);
        last = span.end();
    }
    CHECK(ok);
    return result;
}

TextStyle colored(int index)
{
    TextStyle style;
    style.color = QColor(index * 40, 0, 0);
    return style;
}

void testRanges(Tester &t)
{
    RangeDecorations d;
    const auto spans = [&] { return d.styles({0, 1000}); };
    d.setStyle({10, 20}, colored(1));
    d.textChanged({15, 0, 5}); // 中への挿入は広がる
    CHECK(sameSpans(spans(), {{10, 15, colored(1)}}));
    d.textChanged({25, 0, 5}); // 端への挿入は広がらない
    d.textChanged({10, 0, 5});
    CHECK(sameSpans(spans(), {{15, 15, colored(1)}}));
    d.textChanged({0, 5, 0});
    CHECK(sameSpans(spans(), {{10, 15, colored(1)}}));
    d.textChanged({5, 10, 2}); // 前の端にかかる置き換え
    CHECK(sameSpans(spans(), {{7, 10, colored(1)}}));
    d.textChanged({7, 10, 3}); // ちょうど全体の置き換え
    CHECK(spans().empty());

    TextStyle bold;
    bold.bold = true;
    d.setStyle({0, 10}, colored(1));
    d.addStyle({5, 15}, bold);
    TextStyle both = colored(1);
    both.bold = true;
    CHECK(sameSpans(spans(), {{0, 5, colored(1)}, {5, 5, both}, {10, 5, bold}}));
    d.setStyle({3, 12}, {});
    CHECK(sameSpans(spans(), {{0, 3, colored(1)}, {12, 3, bold}}));
    CHECK(d.styles({3, 12}).empty());

    // ランダムな操作を、1バイトごとの装飾の配列と比べる
    std::mt19937 random(5);
    d.clear();
    std::vector<TextStyle> model(300);
    for (int i = 0; i < 4000; ++i) {
        const auto a = static_cast<TextOffset>(random() % (model.size() + 1));
        const auto b = std::min<TextOffset>(static_cast<TextOffset>(model.size()),
                                            a + static_cast<TextOffset>(random() % 30));
        const auto begin = model.begin() + a;
        const auto end = model.begin() + b;
        const auto action = random() % 4;
        if (action == 0) {
            const TextStyle style = random() % 3 ? colored(static_cast<int>(random() % 4) + 1)
                                                 : TextStyle();
            d.setStyle({a, b}, style);
            std::fill(begin, end, style);
        } else if (action == 1) {
            d.addStyle({a, b}, bold);
            std::for_each(begin, end, [&](TextStyle &s) { s = s.mergedWith(bold); });
        } else if (action == 2) {
            d.textChanged({a, b - a, 0});
            model.erase(begin, end);
        } else {
            // 範囲の境目への挿入は、隣り合う範囲の持ち方で変わるので、装飾のない所で試す
            const bool plain = (a == 0 || model[static_cast<std::size_t>(a - 1)].isPlain())
                || (a == static_cast<TextOffset>(model.size()) || begin->isPlain());
            if (!plain || model.size() > 600)
                continue;
            d.textChanged({a, 0, 7});
            model.insert(begin, 7, TextStyle());
        }
        CHECK(expand(t, d.styles({0, 10000}), model.size()) == model);
    }
}

void testMerge(Tester &t)
{
    TextStyle bold;
    bold.bold = true;
    TextStyle both = colored(2);
    both.bold = true;
    const StyleSpans merged = mergeStyles({{0, 10, colored(2)}, {20, 5, colored(2)}},
                                          {{5, 17, bold}, {40, 1, bold}});
    CHECK(sameSpans(merged, {{0, 5, colored(2)},
                             {5, 5, both},
                             {10, 10, bold},
                             {20, 2, both},
                             {22, 3, colored(2)},
                             {40, 1, bold}}));
}

void testHighlighter(Tester &t)
{
    const CppHighlighter cpp;
    const auto parts = [&](std::string_view line, int state, int &next) {
        std::vector<ISyntaxHighlighter::Token> tokens;
        next = cpp.highlight(line, state, tokens);
        std::vector<std::string> result;
        for (const auto &token : tokens)
            result.emplace_back(line.substr(token.begin, token.length));
        return result;
    };
    using Parts = std::vector<std::string>;
    int next = 0;
    CHECK(parts("int x = 0x1F; // 日本", 0, next)
          == Parts({"int", "0x1F", "// 日本"}));
    CHECK(next == 0);
    CHECK(parts("  #include \"a\\\"b\" 'c'", 0, next) == Parts({"#include", "\"a\\\"b\"", "'c'"}));
    CHECK(parts("a /* b */ return /* c", 0, next) == Parts({"/* b */", "return", "/* c"}));
    CHECK(next == 1);
    CHECK(parts("d */ if", 1, next) == Parts({"d */", "if"}) && next == 0);
    CHECK(parts("printf integer \"open\\", 0, next) == Parts({"\"open\\"}));
}

// 編集ごとの更新の結果が、最初から調べた結果と同じになること
void testIncrementalSyntax(Tester &t)
{
    std::mt19937 random(9);
    const std::vector<std::string> parts = {"int ", "x", "\n", "\r\n", "\r", "/*", "*/", "// ",
                                            "\"", "日", "\\"};
    const auto randomText = [&](int count) {
        std::string text;
        for (int i = 0; i < count; ++i)
            text += parts[random() % parts.size()];
        return text;
    };
    const auto cpp = std::make_shared<CppHighlighter>();
    Utf8MemoryBuffer b;
    b.assign(randomText(3000));
    SyntaxDecorations d(b);
    d.setHighlighter(cpp);
    b.addChangeListener([&](const TextChange &change) { d.textChanged(change); });
    const auto finish = [](SyntaxDecorations &decorations) {
        while (!decorations.isComplete())
            decorations.advance(1);
    };
    for (int i = 0; i < 1500; ++i) {
        const auto boundary = [&](TextOffset offset) {
            while (!b.isCharBoundary(offset))
                --offset;
            return offset;
        };
        const TextOffset begin = boundary(static_cast<TextOffset>(random() % (b.size() + 1)));
        const TextOffset end = boundary(std::min<TextOffset>(b.size(), begin + random() % 12));
        CHECK(b.replace(begin, end - begin, randomText(static_cast<int>(random() % 5)))
              == EditResult::Ok);
        // 調べ終わらないうちに次の編集をすることもある
        if (random() % 3)
            d.advance(0);
        if (i % 10 == 0) {
            finish(d);
            SyntaxDecorations fresh(b);
            fresh.setHighlighter(cpp);
            finish(fresh);
            CHECK(sameSpans(d.styles({0, b.size()}), fresh.styles({0, b.size()})));
        }
    }
    b.assign("");
    finish(d);
    CHECK(d.styles({0, 0}).empty());
}

bool waitForHighlight(const StyledTextEditor &editor)
{
    QElapsedTimer timer;
    timer.start();
    while (!editor.isHighlightComplete()) {
        if (timer.elapsed() > 30000)
            return false;
        QCoreApplication::processEvents();
    }
    return true;
}

void testStyledWidget(Tester &t)
{
    StyledTextEditor e;
    e.resize(720, 400);
    RenderOptions options = e.renderOptions();
    options.textColor = Qt::black;
    options.backgroundColor = Qt::white;
    e.setRenderOptions(options);
    const auto grab = [&](const char *name) {
        const QImage image = e.grab().toImage().convertToFormat(QImage::Format_RGB32);
        const QString directory = qEnvironmentVariable("IGUSA_TEST_IMAGE_DIR");
        if (*name && !directory.isEmpty())
            image.save(directory + QLatin1Char('/') + QLatin1String(name) + QLatin1String(".png"));
        return image;
    };
    const auto count = [](const QImage &image, const QColor &color) {
        int result = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x)
                result += image.pixelColor(x, y) == color;
        }
        return result;
    };
    // その色のピクセルを囲む範囲
    const auto colorArea = [](const QImage &image, const QColor &color) {
        QRect area;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                if (image.pixelColor(x, y) == color)
                    area |= QRect(x, y, 1, 1);
            }
        }
        return area;
    };

    e.buffer().assign("#include <vector>\n// コメント comment\nint main(int argc, char **argv)\n{\n"
                      "    return 42; /* 複数行の\n    コメント */ const char *s = \"文字列\";\n}\n"
                      "太字 bold 斜体 italic 下線 under 取消 strike 背景 back\n");
    const QImage plain = grab("");
    e.setHighlighter(std::make_shared<CppHighlighter>());
    CHECK(waitForHighlight(e));
    CHECK(grab("") != plain);

    const std::string text = e.buffer().text();
    const auto range = [&](const std::string &part) {
        const auto at = static_cast<TextOffset>(text.find(part));
        return TextRange{at, at + static_cast<TextOffset>(part.size())};
    };
    TextStyle style;
    style.bold = true;
    e.setStyle(range("太字 bold"), style);
    style = {};
    style.italic = true;
    e.setStyle(range("斜体 italic"), style);
    style = {};
    style.underline = true;
    style.color = QColor(255, 0, 0);
    e.setStyle(range("下線 under"), style);
    style = {};
    style.strikeOut = true;
    e.setStyle(range("取消 strike"), style);
    style = {};
    style.background = QColor(255, 255, 0);
    e.setStyle(range("背景 back"), style);
    const QImage styled = grab("styled");
    CHECK(count(styled, QColor(255, 255, 0)) > 300);
    CHECK(count(styled, QColor(255, 0, 0)) > 40); // 下線
    CHECK(count(plain, QColor(255, 255, 0)) == 0);

    // 装飾は編集に付いて動き、折り返しと変換中の表示でも残る
    e.history().replace(0, 0, "\n\n");
    const QColor yellow(255, 255, 0);
    const QRect moved = colorArea(grab(""), yellow);
    const QRect original = colorArea(styled, yellow);
    // 拡大した表示では、行の上端と下端がピクセルに丸められ、高さが1ピクセル変わることがある
    CHECK(moved.left() == original.left() && moved.width() == original.width());
    CHECK(moved.top() > original.top() && std::abs(moved.height() - original.height()) <= 1);
    const TextOffset line = static_cast<TextOffset>(e.buffer().text().find("太字"));
    e.setSelection({line, line});
    QInputMethodEvent compose(QStringLiteral("へんかん"), {});
    QCoreApplication::sendEvent(&e, &compose);
    const QImage composing = grab("styled_ime");
    QInputMethodEvent end;
    QCoreApplication::sendEvent(&e, &end);
    // 変換中の文字より後ろは、同じ文字を入力したときとまったく同じに描かれる
    e.insertText("へんかん");
    const QRect background = colorArea(composing, yellow);
    CHECK(std::abs(background.width() - original.width()) <= 1);
    CHECK(background.left() > original.left());
    CHECK(composing.copy(background) == grab("").copy(background));
    e.undo();
    WrapSettings wrap;
    wrap.mode = WrapMode::Characters;
    wrap.characters = 20;
    e.setWrapSettings(wrap);
    CHECK(count(grab("styled_wrapped"), QColor(255, 255, 0)) > 300);

    // 波線。色を選べて、文字の境目でも途切れず、ほかの行にはみ出さない
    e.setWrapSettings({});
    e.clearStyles();
    e.setHighlighter(nullptr);
    e.buffer().assign("abc 誤り\tdef ghi\nnext 次の行\n");
    e.setSelection({0, 0});
    const QImage noWave = grab("");
    const QColor green(0, 160, 0);
    style = {};
    style.waveUnderline = green;
    CHECK(!style.isPlain() && TextStyle().mergedWith(style) == style);
    CHECK(style.mergedWith(TextStyle()) == style && style != TextStyle());
    e.addStyle({4, 14}, style); // 「誤り」から「def」まで
    // 太さが1ピクセルのときは、漢字などの下端が波線に重なって、隠れる列がある
    const auto isContinuous = [&](const QImage &image, const QColor &color) {
        const QRect area = colorArea(image, color);
        for (int x = area.left(); x <= area.right(); ++x) {
            bool found = false;
            for (int y = area.top(); y <= area.bottom(); ++y) {
                found = found || image.pixelColor(x, y) == color
                    || noWave.pixelColor(x, y) != QColor(Qt::white);
            }
            if (!found)
                return false;
        }
        return !area.isEmpty();
    };
    const QImage wave = grab("wave");
    QtTextRenderer metrics;
    metrics.setOptions(e.renderOptions());
    const QRect waveRect = colorArea(wave, green);
    const double ratio = e.devicePixelRatioF();
    CHECK(count(noWave, green) == 0 && isContinuous(wave, green));
    CHECK(waveRect.bottom() < metrics.rowHeight() * ratio);
    CHECK(waveRect.height() >= 3);
    const RowMeasurer measurer(metrics);
    const std::string waveText = e.buffer().lineText(0);
    const double textLeft = metrics.textLeft(e.buffer().lineCount());
    CHECK(std::abs(waveRect.left() - (textLeft + measurer.width(waveText.substr(0, 4))) * ratio)
          <= 2);
    CHECK(std::abs(waveRect.right() + 1
                   - (textLeft + measurer.width(waveText.substr(0, 14))) * ratio)
          <= 2);
    // 選択しても、文字色を変えても、波線の色は変わらない
    e.setSelection({0, 18});
    CHECK(colorArea(grab("wave_selected"), green).width() == waveRect.width());
    e.setSelection({0, 0});
    TextStyle blue;
    blue.color = Qt::blue;
    e.addStyle({4, 14}, blue);
    CHECK(colorArea(grab(""), green) == waveRect && count(grab(""), Qt::blue) > 0);
    // 後から重ねた色になる
    style.waveUnderline = QColor(255, 0, 255);
    e.addStyle({4, 14}, style);
    CHECK(count(grab(""), green) == 0 && isContinuous(grab(""), style.waveUnderline));
    // 編集に付いて動き、装飾を消すと消える
    e.history().replace(0, 0, "\n");
    CHECK(colorArea(grab(""), style.waveUnderline).top() >= metrics.rowHeight() * ratio);
    e.setStyle({0, e.buffer().size()}, {});
    CHECK(count(grab(""), style.waveUnderline) == 0);

    // 太字の幅が違うフォントでも、文字の位置は変わらない
    options.font = QFont(QStringLiteral("Arial"), 12);
    e.setRenderOptions(options);
    e.setHighlighter(nullptr);
    e.clearStyles();
    e.buffer().assign("mmmm WWWW iiii llll wwww    |");
    const auto lastInk = [ratio](const QImage &image) {
        for (int x = image.width() - static_cast<int>(30 * ratio); x > 60 * ratio; --x) {
            for (int y = 0; y < 15 * ratio; ++y) {
                if (image.pixelColor(x, y).lightness() < 100)
                    return x;
            }
        }
        return 0;
    };
    const int regular = lastInk(grab(""));
    style = {};
    style.bold = true;
    e.setStyle({0, 24}, style);
    CHECK(regular > 100 && lastInk(grab("proportional")) == regular);

    // フォントの選択のダイアログは、「Regular」などのスタイル名の付いたフォントを返す。
    // その名前が残っていると、太字や斜体のフォントが選ばれない
    TextStyle both = style;
    both.italic = true;
    TextStyle italic;
    italic.italic = true;
    std::vector<QImage> images[2];
    for (std::vector<QImage> &result : images) {
        e.setRenderOptions(options);
        for (const TextStyle &each : {TextStyle(), style, italic, both}) {
            e.clearStyles();
            e.setStyle({0, 24}, each);
            result.push_back(grab(""));
        }
        options.font.setStyleName(QFontDatabase::styleString(QFontInfo(options.font)));
    }
    CHECK(!options.font.styleName().isEmpty());
    for (std::size_t i = 0; i < images[0].size(); ++i)
        CHECK(images[1][i] == images[0][i]);
}

} // namespace

void testStyle(Tester &t)
{
    testMerge(t);
    testRanges(t);
    testHighlighter(t);
    testIncrementalSyntax(t);
    testStyledWidget(t);
}

void measureStyle(Tester &t)
{
    using Clock = std::chrono::steady_clock;
    const auto run = [&](const char *name, auto function) {
        const auto start = Clock::now();
        function();
        const auto elapsed = std::chrono::duration<double, std::milli>(Clock::now() - start);
        t.result.log += std::string(name) + ": " + std::to_string(elapsed.count()) + " ms\n";
    };
    std::string text;
    while (text.size() < 50u * 1024 * 1024)
        text += "    const int value = compute(42, \"text\"); // 日本語のコメント\n";
    StyledTextEditor e;
    e.resize(1000, 800);
    e.grab();
    e.buffer().assign(std::move(text));
    run("50MB highlight, first call",
        [&] { e.setHighlighter(std::make_shared<CppHighlighter>()); });
    run("50MB highlight, complete", [&] { CHECK(waitForHighlight(e)); });
    run("styled paint x100", [&] {
        for (int i = 0; i < 100; ++i) {
            e.scrollTo(0, i * 1000);
            e.grab();
        }
    });
    run("1000 edits with highlight", [&] {
        for (int i = 0; i < 1000; ++i)
            e.history().replace(e.buffer().lineStart(i * 500), 0, "x");
    });
    CHECK(e.isHighlightComplete());
    // 折り返しなしでは、画面内の行の幅を測る時間を含む
    run("1000 edits in a group", [&] {
        EditGroup group(e.history());
        for (int i = 0; i < 1000; ++i)
            e.history().replace(e.buffer().lineStart(i * 500), 0, "x");
    });
    e.setSelection({0, 0});
    run("open a comment at the top", [&] { e.history().replace(0, 0, "/*"); });
}
