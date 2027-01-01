// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "tester.h"

#include "decoration/compounddecorations.h"
#include "layout/linemaps.h"

#include <igusado/igusa/buffer/utf8memorybuffer.h>
#include <igusado/igusa/editor/markdowneditor.h>
#include <igusado/igusa/render/qttextrenderer.h>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QImage>
#include <QInputMethodEvent>
#include <QPixmap>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>

using namespace igusado::igusa;

namespace {

class TestEditor final : public MarkdownEditor
{
public:
    using MarkdownEditor::contentHeight;
    using MarkdownEditor::renderer;
    using MarkdownEditor::rowAtY;
    using MarkdownEditor::rowHeight;
    using MarkdownEditor::rowTop;
};

// 装飾の種類が色で分かるようにする
MarkdownTheme testTheme()
{
    MarkdownTheme theme;
    theme.mark.color = QColor(1, 0, 0);
    theme.heading.color = QColor(2, 0, 0);
    theme.code.background = QColor(3, 0, 0);
    theme.link.underline = true;
    theme.url.color = QColor(4, 0, 0);
    theme.quote.color = QColor(5, 0, 0);
    theme.listMarker.color = QColor(6, 0, 0);
    return theme;
}

// 1バイトごとの装飾を1文字で表す。前の行の後に続く行として調べ、最後の行の結果を返す。
// m 記号, h 見出し, u URL, q 引用, l 箇条書き, L リンク, C コード,
// b 太字, i 斜体, B 太字と斜体, s 取り消し線, . なし
std::string shape(Tester &t, const std::vector<std::string> &lines, double *scale = nullptr)
{
    const MarkdownHighlighter highlighter(testTheme());
    int state = 0;
    std::string result;
    for (const std::string &line : lines) {
        std::vector<ISyntaxHighlighter::Token> tokens;
        std::vector<ISyntaxHighlighter::Token> work;
        const auto info = highlighter.scan(line, state, work);
        state = highlighter.highlight(line, state, tokens);
        CHECK(info.state == state); // 2つの関数の結果が合うこと
        if (scale)
            *scale = info.scale;
        result.assign(line.size(), '.');
        std::size_t last = 0;
        for (const auto &token : tokens) {
            CHECK(token.begin >= last && token.length > 0
                  && token.begin + token.length <= line.size());
            last = token.begin + token.length;
            const TextStyle &s = token.style;
            const int red = s.color.isValid() ? s.color.red() : 0;
            const char c = red == 1      ? 'm'
                : red == 4               ? 'u'
                : red == 6               ? 'l'
                : s.background.isValid() ? 'C'
                : s.strikeOut            ? 's'
                : s.bold && s.italic     ? 'B'
                : s.bold                 ? 'b'
                : s.italic               ? 'i'
                : s.underline            ? 'L'
                : red == 2               ? 'h'
                                         : 'q';
            std::fill_n(result.begin() + static_cast<std::ptrdiff_t>(token.begin), token.length, c);
        }
    }
    return result;
}

void testInline(Tester &t)
{
    const std::pair<const char *, const char *> cases[] = {
        {"a *b* c", "..mim.."},
        {"a **b** c", "..mmbmm.."},
        {"***b***", "mmmBmmm"},
        {"**a *b* c**", "mmbbmBmbbmm"},
        {"*a **b** c*", "miimmBmmiim"},
        {"* a*", "l..."},                 // 箇条書き
        {"x * a*", "......"},             // 後ろが空白なら強調にならない
        {"a_b_c", "....."},               // 単語の中の _
        {"_a_ __b__", "mim.mmbmm"},
        {"a*b*c", ".mim."},
        {"**a*", ".mim"},
        {"*a**", "mim."},
        {"*a **b*", "....mim"}, // 近い方の記号と対応する
        {"**日本**語", "mmbbbbbbmm..."},
        {"\\*a\\*", "m..m."},
        {"~~a~~ ~b~", "mmsmm.msm"},
        {"~~~a~~~x", "........"},         // 3つは取り消し線にならない (下の fence の確認とは別)
        {"`a*b*`", "mCCCCm"},
        {"``a`b``", "mmCCCmm"},
        {"`a", ".."},
        {"*a `*` b*", "miimCmiim"},
        {"[a](b)", "mLmmum"},
        {"[*a*](b \"t\")", "mmimmmummmmm"},
        {"![a](b)", "mmLmmum"},
        {"[a](b c)", "........"},
        {"[a] (b)", "......."},
        {"[a](b(c)d)", "mLmmuuuuum"},
        {"[a](<b c>)", "mLmmmuuumm"},
        {"[[a](b)](c)", ".mLmmum...."},   // リンクの中のリンク
        {"[a *b](c) d*", "mLLLLmmum..."},  // 強調はリンクの境目を越えない
        {"<http://a>", "muuuuuuuum"},
        {"a <b> *c*", "..mmm.mim"},
        {"a < b > *c*", "........mim"},
        {"http://a.b/_c_.", "uuuuuuuuuuuuu.."},
        {"(http://a.b)", ".uuuuuuuuuu."},
        {"**http://a**", "mmbbbbbbbbmm"},
        {"xhttp://a", "........."},
    };
    for (const auto &item : cases) {
        std::string text = item.first;
        std::string expected = item.second;
        if (text.rfind("~~~", 0) == 0) {
            text = "x" + text;
            expected += ".";
        }
        std::string actual = shape(t, {text});
        // URL の色は太字より優先して表している
        if (text == "**http://a**")
            expected = "mmuuuuuuuumm";
        CHECK(actual == expected);
        if (actual != expected)
            t.result.log += text + "\n" + actual + "\n" + expected + "\n";
    }

    // 極端な入力でも、時間がかかりすぎないこと
    const char *patterns[] = {"*", "_", "*a ", "*a_ ", "a* ", "[", "[a](", "[a](b", "`", "`a``",
                              "<a", "<a:", "![", "~a", "**a*b", "](", "[](<", "https://", "\\`",
                              "> ", "- ", "*a **b "};
    QElapsedTimer timer;
    for (const char *pattern : patterns) {
        std::string text;
        while (text.size() < SyntaxDecorations::maxLineLength)
            text += pattern;
        timer.start();
        shape(t, {text});
        CHECK(timer.elapsed() < 1000);
        if (timer.elapsed() >= 200) {
            t.result.log += std::string("slow pattern ") + pattern + ": "
                + std::to_string(timer.elapsed()) + " ms\n";
        }
    }
}

void testBlocks(Tester &t)
{
    struct Case
    {
        std::vector<std::string> lines;
        const char *expected; // 最後の行
        double scale = 1;
    };
    const Case cases[] = {
        {{"# a"}, "m.h", 1.8},
        {{"### a *b* ##"}, "mmm.hhmimhmm", 1.3},
        {{"#a"}, ".."},
        {{"####### a"}, "........."},
        {{"#"}, "m", 1.8},
        {{"    # a"}, "....CCC"},
        {{"text", "    # a"}, "......."}, // 段落の続き
        {{"text", "", "    a"}, "....C"},
        {{"> a *b*"}, "m.qqmim"},
        {{"> > a"}, "m.m.q"},
        {{"> # a"}, "m.mqh", 1.8},
        {{"- a"}, "l.."},
        {{"12. a"}, "lll.."},
        {{"text", "12. a"}, "....."}, // 段落の途中では 1 だけ
        {{"text", "1. a"}, "ll.."},
        {{"1. a", "2. b"}, "ll.."},
        {{"- [x] a"}, "l.lll.."},
        {{"- [y] a"}, "l......"},
        {{"- - a"}, "l.l.."},
        {{"- # a"}, "l.m.h", 1.8},
        {{"- a", "", "  b"}, "..."},
        {{"- a", "", "      b"}, "......C"},
        {{"- a", "    - b"}, "....l.."},
        {{"-a"}, ".."},
        {{"---"}, "mmm"},
        {{"* * *"}, "mmmmm"},
        {{"a", "==="}, "mmm"},
        {{"==="}, "..."},
        {{"```cpp"}, "mmmmmm"},
        {{"```", "# a *b*"}, "CCCCCCC"},
        {{"```", "a", "```"}, "mmm"},
        {{"````", "```"}, "CCC"},
        {{"```", "~~~"}, "CCC"},
        {{"```", "``` a"}, "CCCCC"},
        {{"```", "a", "```", "# a"}, "m.h", 1.8},
        {{"~~~", "a", "~~~", "*a*"}, "mim"},
        {{"``` a`b"}, "......."},
        {{"> ```", "> # a"}, "m.CCC"},
        {{"> ```", "# a"}, "m.h", 1.8}, // 引用が終わるとコードも終わる
        {{"- ```", "  # a"}, "CCCCC"},
        {{"- ```", "", "# a"}, "m.h", 1.8},
    };
    for (const Case &item : cases) {
        double scale = 0;
        const std::string actual = shape(t, item.lines, &scale);
        CHECK(actual == item.expected);
        CHECK(std::abs(scale - item.scale) < 1e-9);
        if (actual != item.expected || std::abs(scale - item.scale) > 1e-9) {
            t.result.log += item.lines.back() + "\n" + actual + " " + std::to_string(scale) + "\n"
                + item.expected + "\n";
        }
    }
}

void finish(Tester &t, StyledTextEditor &e)
{
    QElapsedTimer timer;
    timer.start();
    while (!e.isHighlightComplete() && timer.elapsed() < 10000)
        QCoreApplication::processEvents();
    CHECK(e.isHighlightComplete());
}

QImage grab(QWidget &widget, const char *name = "")
{
    const QImage image = widget.grab().toImage().convertToFormat(QImage::Format_RGB32);
    const QString directory = qEnvironmentVariable("IGUSA_TEST_IMAGE_DIR");
    if (*name && !directory.isEmpty())
        image.save(directory + QLatin1Char('/') + QLatin1String(name) + QLatin1String(".png"));
    return image;
}

void testMarkdownView(Tester &t)
{
    TestEditor e;
    e.resize(640, 560);
    const double line = e.renderer().rowHeight();
    e.buffer().assign("# 見出し Heading\ntext\n");
    CHECK(e.rowHeight(0) == std::ceil(line * 1.8f) && e.rowHeight(1) == line);
    // 文字の幅・カーソル・クリックの位置も、大きさに合う
    e.setSelection({2, 2});
    const QRectF two = e.caretRect();
    CHECK(std::abs(two.height() - line * 1.8f) < 0.01);
    CHECK(std::abs(two.left() - e.textRect().left()
                   - 1.8f * (e.renderer().advance("#", '#') + e.renderer().advance(" ", ' ')))
          < 0.01);
    CHECK(e.hitTest(two.center() + QPointF(1, 0)).offset == 2);

    // 見出しを普通の行にすると、高さも戻る
    e.setSelection({0, 1});
    e.insertText("");
    CHECK(e.rowHeight(0) == line);
    e.undo();
    CHECK(e.rowHeight(0) > line);
    // 上にコードブロックの始まりを書くと、下の見出しは見出しでなくなる
    e.setSelection({0, 0});
    e.insertText("```\n");
    CHECK(e.rowHeight(1) == line);
    e.undo();
    e.setMarkdownEnabled(false);
    CHECK(e.contentHeight() == line * 3);
    e.setMarkdownEnabled(true);
    CHECK(e.contentHeight() > line * 3);

    // 変換中の文字も大きく表示する
    e.setSelection({2, 2});
    const QRectF before = e.caretRect();
    QInputMethodEvent compose(QStringLiteral("へんかん"), {});
    QCoreApplication::sendEvent(&e, &compose);
    CHECK(std::abs(e.caretRect().height() - before.height()) < 0.01);
    CHECK(std::abs(e.caretRect().left() - before.left()
                   - 4 * 1.8f * e.renderer().advance("へ", U'へ'))
          < 0.5);
    QInputMethodEvent cancel;
    QCoreApplication::sendEvent(&e, &cancel);
    CHECK(e.caretRect() == before);

    WrapSettings wrap;
    wrap.mode = WrapMode::Pixels;
    e.setWrapSettings(wrap);
    e.buffer().assign("# 見出し1 **強調** と `code`\n"
                      "普通の文章の中に **太字** と *斜体* と ***両方***、~~取り消し~~、`inline code` があります。"
                      "[リンク](https://example.com) と https://example.com/path も。\n"
                      "## 見出し2 これは長い見出しなので、ウィンドウの幅で折り返されて2行になります\n"
                      "- 項目\n  - 入れ子の項目 **bold**\n- [x] 済み\n- [ ] まだ\n1. 番号\n\n"
                      "> 引用の文章 *emphasis*\n\n### 見出し3\n"
                      "```cpp\nint main() { return 0; } // **not bold**\n"
                      "```\n#### 見出し4\n\n---\n\\*記号\\* はそのまま\n");
    finish(t, e);
    CHECK(e.lineMap().rowOf(e.buffer().lineStart(3)) >= 4);
    e.setSelection({0, 0});
    grab(e, "markdown");
    QPalette dark = e.palette();
    dark.setColor(QPalette::Base, QColor(30, 30, 30));
    dark.setColor(QPalette::Text, QColor(220, 220, 220));
    e.setPalette(dark);
    finish(t, e);
    grab(e, "markdown_dark");

    // 描画のオプションで背景色を変えたときも、明るさに合うテーマになる
    MarkdownEditor custom;
    custom.resize(300, 100);
    custom.buffer().assign("`code code`");
    const auto count = [&](QRgb color) {
        const QImage image = custom.grab().toImage();
        int result = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x)
                result += image.pixelColor(x, y) == QColor(color);
        }
        return result;
    };
    // 文字の縁やスクロールバーに、同じ色がたまたま少し混ざることがある
    const auto isMostly = [&](QRgb color, QRgb other) {
        const int expected = count(color);
        return expected > 300 && count(other) < expected / 10;
    };
    RenderOptions options = custom.renderOptions();
    options.showLineNumbers = false;
    options.backgroundColor = Qt::white;
    custom.setRenderOptions(options);
    CHECK(isMostly(0xEFEFEF, 0x363636));
    options.backgroundColor = QColor(20, 20, 40);
    options.textColor = Qt::white;
    custom.setRenderOptions(options);
    CHECK(isMostly(0x363636, 0xEFEFEF));
}

void testCommands(Tester &t)
{
    TestEditor e;
    e.setLineEnding(LineEnding::Lf);
    const auto text = [&] { return e.buffer().text(); };
    const auto selected = [&] { return e.selectedText(); };
    e.buffer().assign("one two");
    e.setSelection({5, 5});
    e.toggleBold();
    CHECK(text() == "one **two**" && selected() == "two");
    e.toggleItalic();
    CHECK(text() == "one ***two***" && selected() == "two");
    e.toggleBold();
    CHECK(text() == "one *two*" && selected() == "two");
    e.toggleBold();
    e.toggleItalic();
    CHECK(text() == "one **two**");
    e.setSelection({4, 11}); // 記号ごと選択
    e.toggleBold();
    CHECK(text() == "one two" && selected() == "two");
    e.undo();
    CHECK(text() == "one **two**");

    e.buffer().assign("**b**");
    e.selectAll();
    e.toggleItalic(); // 太字の記号は残る
    CHECK(text() == "***b***");
    e.selectAll();
    e.toggleBold();
    CHECK(text() == "*b*");

    e.buffer().assign("a \n\n b\nc");
    e.selectAll();
    e.toggleStrikeOut();
    CHECK(text() == "~~a~~ \n\n ~~b~~\n~~c~~");
    e.toggleStrikeOut();
    CHECK(text() == "a \n\n b\nc");
    e.undo();
    e.undo();
    CHECK(text() == "a \n\n b\nc");

    e.buffer().assign("");
    e.toggleCode();
    CHECK(text() == "``" && e.selection().caret == 1);

    e.buffer().assign("a\n## b\nc");
    e.setSelection({5, 5});
    e.setHeadingLevel(1);
    CHECK(text() == "a\n# b\nc" && e.selection().caret == 4);
    e.setHeadingLevel(0);
    CHECK(text() == "a\nb\nc" && e.selection().caret == 2);
    e.selectAll();
    e.setHeadingLevel(3);
    CHECK(text() == "### a\n### b\n### c");
    e.undo();
    CHECK(text() == "a\nb\nc");
    e.setReadOnly(true);
    e.toggleBold();
    e.setHeadingLevel(1);
    CHECK(text() == "a\nb\nc");
}

// コード用のフォント。折り返し・カーソル・クリックの位置・行の高さ・描画が合うこと
void testCodeFont(Tester &t)
{
    TestEditor e;
    e.setLineEnding(LineEnding::Lf);
    e.resize(640, 400);
    RenderOptions options = e.renderOptions();
    options.font = QFont(QStringLiteral("Arial"), 12);
    options.backgroundColor = Qt::white;
    e.setRenderOptions(options);
    const std::string text = "iiii `iiii` iiii\n\n```\n\tiiii\nWWWW\n```\n# a `ii`\nWWWW\n";
    e.buffer().assign(text);
    finish(t, e);
    const auto x = [&e](TextOffset offset) {
        e.setSelection({offset, offset});
        return e.caretRect().left();
    };
    const auto near = [](double a, double b) { return std::abs(a - b) < 0.05; };
    const ITextRenderer &r = e.renderer();
    const double i = r.advance("i", 'i');
    const double w = r.advance("W", 'W');
    CHECK(!r.hasCodeFont() && r.codeAdvance("i", 'i') == i);
    CHECK(near(x(10) - x(6), 4 * i));
    const QImage same = grab(e);

    options.codeFont = QFont(QStringLiteral("Courier New"), 12);
    e.setRenderOptions(options);
    const double ci = r.codeAdvance("i", 'i');
    CHECK(r.hasCodeFont() && ci > i * 1.5 && r.advance("i", 'i') == i);
    CHECK(near(r.codeAdvance("W", 'W'), ci) && w > ci);
    CHECK(near(x(4) - x(0), 4 * i) && near(x(10) - x(6), 4 * ci));
    CHECK(near(x(16) - x(12), 4 * i));
    CHECK(grab(e, "codefont") != same);
    const auto at = [&e](const char *part) {
        return static_cast<TextOffset>(e.buffer().text().find(part));
    };
    // コードブロック。タブもコード用のフォントの幅になる
    const TextOffset block = at("\tiiii");
    CHECK(near(x(block + 1) - x(block), r.codeTabWidth()));
    CHECK(near(r.codeTabWidth(), 4 * r.codeAdvance(" ", ' ')));
    CHECK(near(x(block + 10) - x(block + 6), 4 * ci));
    // 見出しの中では、見出しに合わせて大きくなる
    const TextOffset heading = at("ii`\nWWWW");
    CHECK(near(x(heading + 2) - x(heading), 2 * 1.8f * ci));
    CHECK(near(x(at("WWWW\n") + 4) - x(at("WWWW\n")), 4 * ci));
    // すべての文字の位置を、クリックで選べる
    bool hit = true;
    for (TextOffset offset = 0; offset < e.buffer().size(); ++offset) {
        e.setSelection({offset, offset});
        hit = hit && e.hitTest(e.caretRect().center()).offset == offset;
    }
    CHECK(hit);

    // 大きいコードの行だけが高くなり、小さくても低くならない
    const double line = r.rowHeight();
    options.codeFont->setPointSizeF(24);
    e.setRenderOptions(options);
    CHECK(r.rowHeight() == line && e.rowHeight(0) > line * 1.5 && e.rowHeight(1) == line);
    CHECK(e.rowHeight(3) > line * 1.5 && e.rowHeight(7) == line);
    grab(e, "codefont_large");
    e.setSelection({0, 11});
    e.insertText("a"); // コードがなくなれば、元の高さに戻る
    CHECK(e.rowHeight(0) == line);
    e.undo();
    CHECK(e.rowHeight(0) > line);
    options.codeFont->setPointSizeF(6);
    e.setRenderOptions(options);
    CHECK(e.rowHeight(0) == line && e.rowHeight(3) == line);
    options.codeFont->setPointSizeF(12);
    e.setRenderOptions(options);

    // 囲みを作ると、下の行もコード用のフォントになる。Undo で戻る
    e.buffer().assign("iiii\niiii\n");
    finish(t, e);
    CHECK(near(x(9) - x(5), 4 * i));
    e.setSelection({0, 0});
    e.insertText("```\n");
    finish(t, e);
    CHECK(near(x(13) - x(9), 4 * ci));
    // 変換中の文字も、入力した後と同じフォントで表示する
    const auto compose = [&e](TextOffset offset) {
        e.setSelection({offset, offset});
        const double before = e.caretRect().left();
        QInputMethodEvent event(QStringLiteral("WWWW"), {});
        QCoreApplication::sendEvent(&e, &event);
        const double width = e.caretRect().left() - before;
        QInputMethodEvent cancel;
        QCoreApplication::sendEvent(&e, &cancel);
        return width;
    };
    CHECK(near(compose(8), 4 * ci) && near(compose(6), 4 * ci));
    e.undo();
    finish(t, e);
    CHECK(near(x(9) - x(5), 4 * i) && near(compose(9), 4 * w));
    e.buffer().assign("a `ii` b `ii`");
    finish(t, e);
    CHECK(near(compose(4), 4 * ci) && near(compose(13), 4 * w) && near(compose(1), 4 * w));

    // コードの中では、コード用のフォントの空白の幅で数える
    e.setTabExpanded(true);
    e.buffer().assign("```\nab\n");
    finish(t, e);
    e.setSelection({6, 6});
    e.insertTab();
    CHECK(e.buffer().text() == "```\nab  \n");

    // 折り返し
    WrapSettings wrap;
    wrap.mode = WrapMode::Pixels;
    wrap.pixels = static_cast<int>(20 * ci) + 1;
    e.setWrapSettings(wrap);
    e.buffer().assign("```\n" + std::string(40, 'i') + "\n```\n" + std::string(20, 'i') + "\n");
    finish(t, e);
    CHECK(e.lineMap().rowCount() == 6 && e.lineMap().rowAt(1).end == 24);
    options.codeFont.reset();
    e.setRenderOptions(options);
    CHECK(e.lineMap().rowAt(1).end == 44 || 40 * i > 20 * ci);

    // 範囲を指定した装飾でも使える。ほかの種類のエディタでは、通常のフォントで表示する
    options.codeFont = QFont(QStringLiteral("Courier New"), 12);
    e.setWrapSettings({});
    e.setRenderOptions(options);
    e.buffer().assign("iiii iiii");
    finish(t, e);
    TextStyle code;
    code.codeFont = true;
    e.addStyle({0, 4}, code);
    CHECK(near(x(4) - x(0), 4 * ci) && near(x(9) - x(5), 4 * i));
    StyledTextEditor plain(e.document());
    plain.resize(640, 400);
    plain.setRenderOptions(options);
    plain.setSelection({4, 4});
    const double right = plain.caretRect().left();
    plain.setSelection({0, 0});
    CHECK(near(right - plain.caretRect().left(), 4 * i));
    e.clearStyles();
    CHECK(near(x(4) - x(0), 4 * i));
}

// 途中まで調べた状態での編集も含めて、知らせのあった行だけを折り返し直した結果が合うこと
void testCodeRanges(Tester &t)
{
    std::mt19937 random(44);
    QtTextRenderer renderer;
    RenderOptions options = renderer.options();
    options.codeFont = QFont(QStringLiteral("Arial"), 16);
    renderer.setOptions(options);
    const std::vector<std::string> parts = {"```\n", "text text text\n", "`code` text ", "\n", "`",
                                            "    code\n", "> ```\n", "- a\n", "~~~\n", "iii"};
    for (int round = 0; round < 60; ++round) {
        Utf8MemoryBuffer buffer;
        std::string text;
        while (text.size() < 6000)
            text += parts[random() % parts.size()];
        buffer.assign(text);
        CompoundDecorations decorations(buffer);
        PixelLineMap map(buffer, renderer, 120, true, &decorations);
        decorations.setChangeCallback([&map](TextRange range, DecorationChange kind) {
            const std::int64_t length = range.end - range.start;
            if (kind != DecorationChange::Appearance)
                map.textChanged({range.start, length, length});
        });
        const int listener = static_cast<int>(
            buffer.addChangeListener([&](const TextChange &change) {
                decorations.textChanged(change);
                map.textChanged(change);
            }));
        decorations.syntax.setHighlighter(std::make_shared<MarkdownHighlighter>());
        for (int i = 0; i < 40; ++i) {
            // 1回に調べるのは1KBほど
            for (std::uint32_t k = random() % 4; k > 0; --k)
                decorations.syntax.advance(0);
            if (random() % 12 == 0) {
                while (!decorations.syntax.isComplete())
                    decorations.syntax.advance(0);
            }
            const auto at = static_cast<TextOffset>(random() % (buffer.size() + 1));
            const auto length = std::min<TextOffset>(random() % 3 ? 0 : random() % 200,
                                                     buffer.size() - at);
            buffer.replace(at, length, parts[random() % parts.size()]);
        }
        while (!decorations.syntax.isComplete())
            decorations.syntax.advance(0);
        const PixelLineMap expected(buffer, renderer, 120, true, &decorations);
        bool same = expected.rowCount() == map.rowCount();
        for (std::int64_t row = 0; same && row < expected.rowCount(); ++row)
            same = expected.rowAt(row).start == map.rowAt(row).start;
        CHECK(same);
        buffer.removeChangeListener(listener);
    }
}

// ランダムな編集の後も、大きさ・折り返し・高さが、最初から調べた結果と同じになること
void testRandomMarkdown(Tester &t, double codeSize)
{
    std::mt19937 random(33);
    TestEditor e;
    e.resize(400, 300);
    WrapSettings wrap;
    wrap.mode = WrapMode::Pixels;
    wrap.pixels = 160;
    e.setWrapSettings(wrap);
    if (codeSize > 0) {
        RenderOptions options = e.renderOptions();
        options.codeFont = QFont(QStringLiteral("Arial"));
        options.codeFont->setPointSizeF(options.font.pointSizeF() * codeSize);
        e.setRenderOptions(options);
    }
    e.setLineEnding(LineEnding::Lf);
    const std::vector<std::string> parts
        = {"# ", "## Heading 見出し", "\n", "\n\n", "```\n", "text ", "**b**", "> ", "- ", "    ",
           "\n# a\n", "\r", "\n### long heading long heading\n", "", "`code` x", "`", "\t"};
    for (int i = 0; i < 1000; ++i) {
        const auto action = random() % 8;
        if (action == 0) {
            e.undo();
        } else if (action == 1) {
            e.redo();
        } else if (action == 2) {
            // まとめた編集
            const EditGroup group(e.history());
            for (int k = 0; k < 3; ++k) {
                const auto at = static_cast<TextOffset>(random() % (e.buffer().size() + 1));
                e.setSelection({at, at});
                e.insertText(parts[random() % parts.size()]);
            }
        } else {
            const TextOffset size = e.buffer().size();
            const auto a = static_cast<TextOffset>(random() % (size + 1));
            // 長くなりすぎないように、ときどき大きく消す
            const auto length = static_cast<TextOffset>(random() % (size > 600 ? 300 : 10));
            e.setSelection({a, std::min(size, a + length)});
            e.insertText(parts[random() % parts.size()]);
        }
        finish(t, e);

        CompoundDecorations fresh(e.buffer());
        fresh.syntax.setHighlighter(std::make_shared<MarkdownHighlighter>());
        while (!fresh.syntax.isComplete())
            fresh.syntax.advance(100);
        const PixelLineMap expected(e.buffer(), e.renderer(), 160, true, &fresh);
        bool ok = expected.rowCount() == e.lineMap().rowCount();
        double top = 0;
        for (std::int64_t row = 0; ok && row < expected.rowCount(); ++row) {
            const DisplayRow display = expected.rowAt(row);
            const double scale = fresh.scale({display.start, display.end});
            const double line = e.renderer().rowHeight();
            double height = scale == 1 ? line : std::ceil(line * scale);
            if (codeSize > 0 && !fresh.codeRanges({display.start, display.end}).empty()) {
                const double ascent = std::max(e.renderer().rowAscent(),
                                               e.renderer().codeRowAscent()) * scale;
                const double descent
                    = std::max(height - e.renderer().rowAscent() * scale,
                               (e.renderer().codeRowHeight() - e.renderer().codeRowAscent())
                                   * scale);
                height = std::ceil(ascent + descent - 1e-6);
            }
            ok = display.start == e.lineMap().rowAt(row).start
                && std::abs(e.rowTop(row) - top) < 0.01 && e.rowAtY(top + 1) == row
                && std::abs(e.rowHeight(row) - height) < 0.01;
            top += e.rowHeight(row);
        }
        CHECK(ok);
        CHECK(std::abs(e.contentHeight() - top) < 0.01);
    }
}

} // namespace

void testMarkdown(Tester &t)
{
    testInline(t);
    testBlocks(t);
    testMarkdownView(t);
    testCommands(t);
    testCodeFont(t);
    testCodeRanges(t);
    testRandomMarkdown(t, 0);
    testRandomMarkdown(t, 1);
    testRandomMarkdown(t, 1.6);
}

void measureMarkdown(Tester &t)
{
    using Clock = std::chrono::steady_clock;
    const auto run = [&](const char *name, auto function) {
        const auto start = Clock::now();
        function();
        const auto elapsed = std::chrono::duration<double, std::milli>(Clock::now() - start);
        t.result.log += std::string(name) + ": " + std::to_string(elapsed.count()) + " ms\n";
    };
    std::string text;
    while (text.size() < 10u * 1024 * 1024) {
        text += "## 見出し Heading\n\nThe quick **brown** fox `jumps` over the [lazy](dog) / "
                "日本語の*テキスト*を表示する\n"
                "- item **one**\n- item two\n\n```\ncode block\n```\n\n";
    }
    MarkdownEditor e;
    e.resize(1000, 800);
    e.grab();
    WrapSettings wrap;
    wrap.mode = WrapMode::Pixels;
    e.setWrapSettings(wrap);
    run("10MB markdown, assign", [&] { e.buffer().assign(std::move(text)); });
    run("10MB markdown, complete", [&] { finish(t, e); });
    t.result.log += std::to_string(e.buffer().lineCount()) + " lines\n";
    RenderOptions options = e.renderOptions();
    options.codeFont = QFont(QStringLiteral("Courier New"), 11);
    run("10MB markdown, set code font", [&] { e.setRenderOptions(options); });
    options.codeFont->setPointSizeF(16);
    run("10MB markdown, set large code font", [&] { e.setRenderOptions(options); });
    options.codeFont.reset();
    run("10MB markdown, reset code font", [&] { e.setRenderOptions(options); });
    run("10MB markdown, rewrap", [&] {
        wrap.pixels = 600;
        e.setWrapSettings(wrap);
    });
    e.setSelection({0, 0});
    run("10MB markdown, 100 edits", [&] {
        for (int i = 0; i < 100; ++i)
            e.insertText("x");
    });
    run("markdown paint x100", [&] {
        for (int i = 0; i < 100; ++i)
            e.grab();
    });
}
