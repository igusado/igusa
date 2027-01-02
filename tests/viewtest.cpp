// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "tester.h"

#include "layout/linemaps.h"

#include <igusado/igusa/buffer/utf8memorybuffer.h>
#include <igusado/igusa/common/qtstring.h>
#include <igusado/igusa/editor/texteditorengine.h>
#include <igusado/igusa/render/qttextrenderer.h>

#include <QCoreApplication>
#include <QEnterEvent>
#include <QFontDatabase>
#include <QFontInfo>
#include <QFontMetricsF>
#include <QImage>
#include <QInputMethodEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextLayout>

#include <chrono>
#include <cmath>
#include <random>

using namespace igusado::igusa;

namespace {

std::vector<std::string> rowTexts(const ITextReader &reader, const ILineMap &map)
{
    std::vector<std::string> rows;
    for (std::int64_t i = 0; i < map.rowCount(); ++i) {
        const DisplayRow row = map.rowAt(i);
        rows.push_back(reader.text(row.start, row.end - row.start));
    }
    return rows;
}

using Rows = std::vector<std::string>;

void testClusters(Tester &t)
{
    const auto split = [](std::string_view text) {
        Rows result;
        for (std::size_t at = 0; at < text.size();) {
            const TextCluster cluster = nextCluster(text, at);
            result.emplace_back(text.substr(at, cluster.length));
            at += cluster.length;
        }
        return result;
    };
    CHECK(split("aé日😀") == Rows({"a", "é", "日", "😀"}));
    CHECK(split("か\xE3\x82\x99x") == Rows({"か\xE3\x82\x99", "x"}));       // 結合の濁点
    CHECK(split("e\xCC\x81\xCC\x82z") == Rows({"e\xCC\x81\xCC\x82", "z"})); // 結合文字2つ
    CHECK(split("👨\xE2\x80\x8D👩\xE2\x80\x8D👧!") == Rows({"👨\xE2\x80\x8D👩\xE2\x80\x8D👧", "!"}));
    CHECK(split("👍🏽👍") == Rows({"👍🏽", "👍"}));
    CHECK(split("🇯🇵🇺🇸") == Rows({"🇯🇵", "🇺🇸"}));
    CHECK(split("\xEF\xBB\xBF" "a") == Rows({"\xEF\xBB\xBF", "a"})); // U+FEFF
}

void testWrapRules(Tester &t)
{
    Utf8MemoryBuffer b;
    const auto wrap = [&](std::string text, int characters, bool word) {
        b.assign(std::move(text));
        return rowTexts(b, CharacterLineMap(b, characters, 4, word));
    };
    CHECK(wrap("", 5, true) == Rows({""}));
    CHECK(wrap("abcdefg", 3, false) == Rows({"abc", "def", "g"}));
    CHECK(wrap("abcdef", 3, false) == Rows({"abc", "def"}));
    CHECK(wrap("日本語テキスト\r\nab\r\n", 3, false) == Rows({"日本語", "テキス", "ト", "ab", ""}));
    CHECK(wrap("a\tb\tc", 5, false) == Rows({"a\tb", "\tc"}));
    CHECK(wrap("the quick fox", 6, true) == Rows({"the ", "quick ", "fox"}));
    CHECK(wrap("abcdefgh ij", 4, true) == Rows({"abcd", "efgh ", "ij"})); // 長い単語は途中で分ける
    CHECK(wrap("あいう。えお", 3, true) == Rows({"あい", "う。え", "お"}));
    CHECK(wrap("あい「うえ", 3, true) == Rows({"あい", "「うえ"}));

    b.assign("abcdef\nx");
    const CharacterLineMap map(b, 3, 4, false);
    CHECK(map.rowOf(2) == 0 && map.rowOf(3) == 1 && map.rowOf(6) == 1 && map.rowOf(7) == 2);
    CHECK(map.rowOf(-5) == 0 && map.rowOf(100) == 2);
    CHECK(map.rowAt(0).isFirstOfLine && !map.rowAt(0).isLastOfLine);
    CHECK(!map.rowAt(1).isFirstOfLine && map.rowAt(1).isLastOfLine);
    CHECK(map.rowAt(2).line == 1);
}

bool sameRows(const ILineMap &a, const ILineMap &b, std::int64_t step)
{
    if (a.rowCount() != b.rowCount())
        return false;
    for (std::int64_t i = 0; i < a.rowCount(); i += step) {
        const DisplayRow x = a.rowAt(i);
        const DisplayRow y = b.rowAt(i);
        if (x.line != y.line || x.start != y.start || x.end != y.end
            || x.isFirstOfLine != y.isFirstOfLine || x.isLastOfLine != y.isLastOfLine) {
            return false;
        }
        // 空でない表示行の先頭の位置は、その表示行に属する
        if (a.rowOf(x.start) != i)
            return false;
    }
    return true;
}

// 編集ごとの更新の結果が、作り直した結果と同じになること
void testIncrementalWrap(Tester &t)
{
    std::mt19937 random(3);
    const std::vector<std::string> parts = {"a", "bc ", "\n", "\r", "\r\n", "日本", "\t", "😀", "。"};
    const auto randomText = [&](int count) {
        std::string text;
        for (int i = 0; i < count; ++i)
            text += parts[random() % parts.size()];
        return text;
    };
    Utf8MemoryBuffer b;
    b.assign(randomText(6000));
    QtTextRenderer renderer;
    CharacterLineMap characters(b, 7, 4, true);
    PixelLineMap pixels(b, renderer, 60, true);
    b.addChangeListener([&](const TextChange &change) {
        characters.textChanged(change);
        pixels.textChanged(change);
    });
    for (int i = 0; i < 600; ++i) {
        const auto boundary = [&](TextOffset offset) {
            while (!b.isCharBoundary(offset))
                --offset;
            return offset;
        };
        // ときどき大きく消したり入れたりして、かたまりの分割と結合を通す
        const bool big = random() % 40 == 0;
        const TextOffset begin = boundary(static_cast<TextOffset>(random() % (b.size() + 1)));
        const TextOffset end = boundary(
            std::min<TextOffset>(b.size(), begin + random() % (big ? 4000 : 8)));
        const std::string text = randomText(static_cast<int>(random() % (big ? 3000 : 4)));
        CHECK(b.replace(begin, end - begin, text) == EditResult::Ok);
        if (i % 20 == 0) {
            CHECK(sameRows(characters, CharacterLineMap(b, 7, 4, true), 7));
            CHECK(sameRows(pixels, PixelLineMap(b, renderer, 60, true), 7));
        }
    }
    CHECK(sameRows(characters, CharacterLineMap(b, 7, 4, true), 1));
    b.assign("");
    CHECK(characters.rowCount() == 1 && pixels.rowCount() == 1);
    b.insert(0, "x\ny");
    CHECK(characters.rowCount() == 2 && characters.rowAt(1).start == 2);
}

// QtTextRenderer がまとめて描く文字の種類 (欧文、記号、日本語など)。種類の境目で区切って描く
int runKind(char32_t codepoint)
{
    return codepoint < 0x250 ? 0 : codepoint < 0x3000 ? 1 : 2;
}

// 1文字ずつの幅の合計が、まとめて描いたときの幅と合うこと
void testAdvances(Tester &t)
{
    for (const char *family : {"", "Consolas", "Arial", "Meiryo", "Yu Gothic UI"}) {
        QtTextRenderer renderer;
        RenderOptions options = renderer.options();
        if (*family)
            options.font = QFont(QString::fromLatin1(family), 11);
        renderer.setOptions(options);
        QFont font = options.font;
        font.setKerning(false);
        for (const QFont::Tag feature :
             {QFont::Tag("liga"), QFont::Tag("clig"), QFont::Tag("calt")}) {
            font.setFeature(feature, 0);
        }
        for (const char *text : {"AVATAR office fi ffl -> != WAVE.", "日本語のテキスト、混在abc。",
                                 "👨‍👩‍👧 か\xE3\x82\x99 e\xCC\x81"}) {
            const double sum = RowMeasurer(renderer).width(text);
            const std::string_view all(text);
            const QFontMetricsF metrics(font);
            double whole = 0;
            std::size_t begin = 0;
            int kind = 0;
            for (std::size_t at = 0; at < all.size();) {
                const TextCluster cluster = nextCluster(all, at);
                if (at > begin && runKind(cluster.codepoint) != kind) {
                    whole += metrics.horizontalAdvance(toQString(all.substr(begin, at - begin)));
                    begin = at;
                }
                kind = runKind(cluster.codepoint);
                at += cluster.length;
            }
            whole += metrics.horizontalAdvance(toQString(all.substr(begin)));
            const bool close = std::abs(sum - whole) < 1.5;
            if (!close) {
                t.result.log += std::string(family) + " \"" + text + "\": " + std::to_string(sum)
                    + " / " + std::to_string(whole) + "\n";
                // どの文字で差が出たか。1文字だけの幅と、まとめたときの幅を比べる
                QTextLayout layout(toQString(text), font);
                layout.beginLayout();
                const QTextLine line = layout.createLine();
                layout.endLayout();
                for (std::size_t at = 0; at < all.size();) {
                    const TextCluster cluster = nextCluster(all, at);
                    const std::string_view part = all.substr(at, cluster.length);
                    const int first = static_cast<int>(toQString(all.substr(0, at)).size());
                    const int last = first + static_cast<int>(toQString(part).size());
                    t.result.log += "  \"" + std::string(part) + "\": "
                        + std::to_string(renderer.advance(part, cluster.codepoint)) + " / "
                        + std::to_string(line.cursorToX(last) - line.cursorToX(first)) + ", "
                        + usedFonts(toQString(part), font) + "\n";
                    at += cluster.length;
                }
                t.result.log += "  all: " + usedFonts(toQString(text), font) + "\n";
            }
            CHECK(close);
        }
    }
}

// 欧文・記号・日本語の混ざった行でも、文字が測った位置に描かれること。Noto などのフォントでは、
// 日本語に続く「—」や引用符の幅が変わる
void testDrawnPositions(Tester &t)
{
    bool symbols = true;
    for (const char *family : {"", "Consolas", "Arial", "Courier New", "Noto Sans JP",
                               "Noto Serif JP", "Noto Sans CJK JP", "Source Han Sans HC"}) {
        const QString name = QString::fromLatin1(family);
        const bool optional = name.startsWith(QLatin1String("Noto"))
            || name.startsWith(QLatin1String("Source"));
        if (optional && !QFontDatabase::hasFamily(name))
            continue;
        QtTextRenderer renderer;
        RenderOptions options = renderer.options();
        if (*family)
            options.font = QFont(name, 11);
        options.showLineNumbers = false;
        options.textColor = Qt::black;
        options.backgroundColor = Qt::white;
        renderer.setOptions(options);
        // 最後の文字の右端
        const auto right = [&](const std::string &text) {
            Utf8MemoryBuffer buffer;
            buffer.assign(text);
            RenderScene scene;
            scene.reader = &buffer;
            scene.size = QSizeF(600, 40);
            RenderRow row;
            row.row = {0, 0, buffer.size(), true, true};
            row.height = renderer.rowHeight();
            row.ascent = renderer.rowAscent();
            scene.rows.push_back(row);
            QImage image(600, 40, QImage::Format_RGB32);
            image.fill(Qt::white);
            QPainter painter(&image);
            renderer.paint(painter, scene);
            painter.end();
            for (int x = image.width() - 1; x >= 0; --x) {
                for (int y = 0; y < image.height(); ++y) {
                    if (qGray(image.pixel(x, y)) < 128)
                        return x;
                }
            }
            return -1;
        };
        // 最後の文字は、直前の文字と続けて描かれるものにする。区切った後の文字では、ずれが分からない
        const int kanji = right("口");
        for (const std::string prefix : {"日—本——日…本", "日“本”日‘本’日"}) {
            const double expected = kanji + RowMeasurer(renderer).width(prefix);
            const int actual = right(prefix + "口");
            if (std::abs(actual - expected) > 2) {
                symbols = false;
                t.result.log += std::string(family) + " \"" + prefix + "\": "
                    + std::to_string(actual) + " / " + std::to_string(expected) + "\n";
            }
        }
        if (optional)
            continue;
        const int single = right("H");
        CHECK(single > 0);
        for (const std::string prefix : {"日 本 語 と 空 白 の 行 ", "第1章 2027年1月2日 の 記録 abc "}) {
            const double expected = single + RowMeasurer(renderer).width(prefix);
            const int actual = right(prefix + "H");
            const bool close = std::abs(actual - expected) <= 2;
            if (!close) {
                t.result.log += std::string(family) + " \"" + prefix + "\": "
                    + std::to_string(actual) + " / " + std::to_string(expected) + "\n";
            }
            CHECK(close);
        }
    }
    CHECK(symbols);
}

int countPixels(const QImage &image, const QColor &color, const QRect &area)
{
    int count = 0;
    for (int y = std::max(0, area.top()); y <= std::min(area.bottom(), image.height() - 1); ++y) {
        for (int x = std::max(0, area.left()); x <= std::min(area.right(), image.width() - 1); ++x)
            count += image.pixelColor(x, y) == color;
    }
    return count;
}

// 行の高さは、フォントが指定する行間と、日本語の文字の高さを含む
void testRowHeight(Tester &t)
{
    QtTextRenderer renderer;
#ifdef Q_OS_MACOS
    constexpr double minimumSize = 13;
#else
    constexpr double minimumSize = 11;
#endif
    // 既定のフォント。Qt が大きさをピクセル単位に丸めるので、96 dpi で半ピクセル分の誤差を認める
    CHECK(QFontInfo(renderer.options().font).pointSizeF() >= minimumSize - 0.4);
    for (const char *family : {"Consolas", "Arial", "Times New Roman", "Lucida Console",
                               "Meiryo"}) {
        RenderOptions options = renderer.options();
        options.font = QFont(QString::fromLatin1(family), 12);
        options.extraLineSpacing = 0;
        renderer.setOptions(options);
        const double height = renderer.rowHeight();
        CHECK(height >= std::ceil(QFontMetricsF(options.font).lineSpacing()));
        // Qt の標準のエディタの、日本語を含む行と同じ
        QPlainTextEdit standard;
        standard.setFont(options.font);
        standard.setPlainText(QStringLiteral("abc あ漢"));
        standard.grab();
        CHECK(height == standard.document()->firstBlock().layout()->lineAt(0).height());
        options.extraLineSpacing = 4;
        renderer.setOptions(options);
        CHECK(renderer.rowHeight() == height + 4);
    }
}

void testWidget(Tester &t)
{
    TextEditorEngine editor;
    editor.resize(500, 300);
    RenderOptions options = editor.renderOptions();
    options.textColor = Qt::black;
    options.backgroundColor = Qt::white;
    options.lineNumberBackgroundColor = QColor(1, 2, 3);
    options.selectionColor = QColor(255, 0, 0);
    options.selectedTextColor = QColor(0, 0, 255);
    editor.setRenderOptions(options);
    const auto grab = [&](const char *name) {
        const QImage image = editor.grab().toImage().convertToFormat(QImage::Format_RGB32);
        // 目で確かめるための画像。環境変数で保存先を指定したときだけ書き出す
        const QString directory = qEnvironmentVariable("IGUSA_TEST_IMAGE_DIR");
        if (!directory.isEmpty())
            image.save(directory + QLatin1Char('/') + QLatin1String(name) + QLatin1String(".png"));
        return image;
    };

    const QImage empty = grab("empty");
    CHECK(countPixels(empty, Qt::white, empty.rect()) > 1000);
    CHECK(countPixels(empty, QColor(1, 2, 3), empty.rect()) > 1000);

    std::string text = "選択 selection テスト\n\tタブ　全角空白 and spaces\r\n"
                       "CR\rcontrol:\x01 👨‍👩‍👧 か\xE3\x82\x99\n";
    text += "The quick brown fox jumps over the lazy dog. 吾輩は猫である。名前はまだ無い。"
            "どこで生れたかとんと見当がつかぬ。\n";
    for (int i = 0; i < 1000; ++i)
        text += "line " + std::to_string(i) + "\n";
    editor.buffer().assign(text);
    options.showSpaces = true;
    options.showTabs = true;
    options.showLineBreaks = true;
    options.distinguishLineBreaks = true;
    editor.setRenderOptions(options);
    editor.setSelection({0, 16});
    const QImage plain = grab("plain");
    CHECK(countPixels(plain, QColor(255, 0, 0), plain.rect()) > 100);
    CHECK(countPixels(plain, Qt::black, plain.rect()) > 100);

    // スクロール。範囲の外には出ない
    CHECK(editor.scrollY() == 0);
    editor.scrollTo(0, 1e9);
    const double bottom = editor.scrollY();
    CHECK(bottom > 5000 && bottom < 1e6);
    const QImage scrolled = grab("bottom");
    CHECK(countPixels(scrolled, QColor(255, 0, 0), scrolled.rect()) == 0);
    editor.scrollTo(1e9, 0);
    CHECK(editor.scrollX() > 0); // 長い行があるので横にも動く
    grab("right");

    // 折り返し。幅に合わせて変わり、横スクロールはなくなる
    const std::int64_t lines = editor.buffer().lineCount();
    WrapSettings wrap;
    wrap.mode = WrapMode::Pixels;
    editor.setWrapSettings(wrap);
    const std::int64_t rows = editor.lineMap().rowCount();
    CHECK(rows > lines && editor.scrollX() == 0);
    grab("wrapped");
    editor.resize(250, 300);
    grab("narrow");
    CHECK(editor.lineMap().rowCount() > rows);
    editor.resize(5000, 300);
    grab("wide");
    CHECK(editor.lineMap().rowCount() == lines);
    wrap.mode = WrapMode::Characters;
    wrap.characters = 10;
    editor.resize(500, 300);
    editor.setWrapSettings(wrap);
    CHECK(editor.lineMap().rowCount() > rows);
    grab("characters");

    // 編集と Undo が表示に反映される
    const std::int64_t before = editor.lineMap().rowCount();
    editor.history().replace(0, 0, "a\nb\n");
    CHECK(editor.lineMap().rowCount() == before + 2);
    editor.history().undo();
    CHECK(editor.lineMap().rowCount() == before);

    // 短いテキストに入れ替えたら、スクロール位置も範囲内に戻る
    editor.scrollTo(0, 1e9);
    editor.buffer().assign("short");
    CHECK(editor.scrollY() == 0);
    editor.resize(0, 0);
    grab("zero");
}

// 空白・タブ・改行の記号は、それぞれの設定で描き分ける
void testMarks(Tester &t)
{
    TextEditorEngine editor;
    editor.resize(300, 100);
    const auto grab = [&](const char *text, auto change) {
        RenderOptions options = editor.renderOptions();
        options.showSpaces = options.showFullWidthSpaces = options.showTabs = false;
        options.showControlCharacters = options.showEndOfFile = false;
        options.showLineBreaks = options.distinguishLineBreaks = false;
        change(options);
        editor.setRenderOptions(options);
        editor.buffer().assign(text);
        return editor.grab().toImage();
    };
    const auto none = [](RenderOptions &) {};
    const auto whitespace = [](RenderOptions &o) { o.showSpaces = true; };
    const auto tabs = [](RenderOptions &o) { o.showTabs = true; };
    CHECK(grab("a\tb", tabs) != grab("a\tb", none));
    CHECK(grab("a\tb", whitespace) == grab("a\tb", none));

    // タブの記号の位置。記号の左端と右端を、タブの範囲と比べる
    const QColor markColor(255, 0, 0);
    double tabLeft = 0;
    double tabWidth = 0;
    const auto ink = [&](TabMark mark) {
        const QImage image = grab("\t", [&](RenderOptions &o) {
            o.showTabs = true;
            o.tabMark = mark;
            o.tabColumns = 8;
            o.markColor = markColor;
            o.backgroundColor = Qt::white;
            o.textColor = Qt::black;
            o.showLineNumbers = false;
        });
        QtTextRenderer renderer;
        renderer.setOptions(editor.renderOptions());
        tabLeft = renderer.textLeft(1);
        tabWidth = renderer.advance(" ", ' ') * 8;
        const QString directory = qEnvironmentVariable("IGUSA_TEST_IMAGE_DIR");
        if (!directory.isEmpty())
            image.save(directory + QStringLiteral("/tab%1.png").arg(static_cast<int>(mark)));
        int left = image.width();
        int right = -1;
        for (int y = 0; y < image.height() / 3; ++y) {
            for (int x = 0; x < image.width(); ++x) {
                const QColor color = image.pixelColor(x, y);
                if (color.red() - color.green() < 60 || color.red() < 200)
                    continue;
                left = std::min(left, x);
                right = std::max(right, x);
            }
        }
        const double ratio = image.devicePixelRatio();
        return std::pair<double, double>(left / ratio - tabLeft, (right + 1) / ratio - tabLeft);
    };
    const auto near = [](double a, double b) { return std::abs(a - b) <= 4; };
    const auto center = ink(TabMark::Center);
    const auto left = ink(TabMark::Left);
    const auto right = ink(TabMark::Right);
    const auto stretch = ink(TabMark::Stretch);
    CHECK(near(center.first + center.second, tabWidth));
    CHECK(near(left.first, 0) && left.second < tabWidth / 2);
    CHECK(near(right.second, tabWidth) && right.first > tabWidth / 2);
    CHECK(stretch.first >= 0 && stretch.first <= 2);
    CHECK(stretch.second <= tabWidth && stretch.second >= tabWidth - 2);
    CHECK(grab("a b", whitespace) != grab("a b", none));
    CHECK(grab("a b", tabs) == grab("a b", none));

    // 半角と全角の空白は、別々に切り替えられる
    const auto fullWidth = [](RenderOptions &o) { o.showFullWidthSpaces = true; };
    CHECK(grab("a　b", fullWidth) != grab("a　b", none));
    CHECK(grab("a　b", whitespace) == grab("a　b", none));
    CHECK(grab("a b", fullWidth) == grab("a b", none));

    // 制御文字。表示しないときも幅は変えない
    const auto controls = [](RenderOptions &o) { o.showControlCharacters = true; };
    for (const char *text : {"\x01|", "\x1A|", "\x7F|", "\xC2\x85|", "\xC2\x9F|"}) {
        CHECK(grab(text, controls) != grab(text, none));
        CHECK(grab(text, none) != grab("|", none));
    }
    CHECK(grab("\x01", none) == grab("", none));
    CHECK(grab("\xC2\x85", controls) != grab("\xC2\x86", controls));
    CHECK(grab("a b　\tc\n", controls) == grab("a b　\tc\n", none));

    // テキストの終わり。最後の行の、文字のすぐ後ろに付く
    const auto endOfFile = [](RenderOptions &o) { o.showEndOfFile = true; };
    const auto endAsText = [](RenderOptions &o) { o.markColor = Qt::black; };
    for (const char *text : {"", "ab", "ab\n", "ab\ncd"}) {
        CHECK(grab(text, endOfFile) != grab(text, none));
        const auto black = [&](RenderOptions &o) {
            endOfFile(o);
            endAsText(o);
            o.textColor = Qt::black;
        };
        const auto plain = [](RenderOptions &o) { o.textColor = Qt::black; };
        const QImage marked = grab(text, black);
        CHECK(marked == grab((std::string(text) + "[EOF]").c_str(), plain));
    }
    // 記号の背景色。記号を表示している文字だけに付き、選択範囲の下になる
    const QColor green(0, 200, 0);
    const auto cells = [&](const char *text, bool shown) {
        const QImage image = grab(text, [&](RenderOptions &o) {
            o.showSpaces = o.showFullWidthSpaces = o.showTabs = shown;
            o.showControlCharacters = o.showLineBreaks = o.showEndOfFile = shown;
            o.markBackgroundColor = green;
            o.selectionColor = QColor(0, 0, 255);
        });
        // 1行目の上端の近くで、色の変わり目をまとめる
        std::string result;
        for (int x = 0; x < image.width() * 9 / 10; ++x) {
            const QColor color = image.pixelColor(x, 1);
            const char kind = color == green ? 'g' : color == QColor(0, 0, 255) ? 's' : '.';
            if (result.empty() || result.back() != kind)
                result += kind;
        }
        return result;
    };
    CHECK(cells("a b　c\td\x01x\n", true) == ".g.g.g.g.g.");
    CHECK(cells("a b　c\td\x01x\n", false) == ".");
    CHECK(cells("ab", true) == ".g."); // [EOF]
    RenderOptions unmarked = editor.renderOptions();
    unmarked.markBackgroundColor = QColor();
    editor.setRenderOptions(unmarked);

    // 折り返さない長い行でも、横にスクロールすると見える
    const std::string longLine(200, 'x');
    grab(longLine.c_str(), none);
    editor.scrollTo(1e9, 0);
    const double withoutMark = editor.scrollX();
    grab(longLine.c_str(), endOfFile);
    editor.scrollTo(1e9, 0);
    CHECK(editor.scrollX() > withoutMark + 20);
    // 変換中も、終わりに1つだけ付く
    grab("ab", endOfFile);
    editor.setSelection({2, 2});
    QInputMethodEvent compose(QStringLiteral("か"), {});
    QCoreApplication::sendEvent(&editor, &compose);
    const QImage composing = editor.grab().toImage();
    RenderOptions hidden = editor.renderOptions();
    hidden.showEndOfFile = false;
    editor.setRenderOptions(hidden);
    CHECK(composing != editor.grab().toImage());
    QInputMethodEvent cancel;
    QCoreApplication::sendEvent(&editor, &cancel);

    const QString directory = qEnvironmentVariable("IGUSA_TEST_IMAGE_DIR");
    if (!directory.isEmpty()) {
        const QImage image = grab("半角 a b\n全角　あ　い\n制御 \x01\x1A\x1B\x7F\xC2\x85\n終わり",
                                  [](RenderOptions &o) {
                                      o.showSpaces = o.showFullWidthSpaces = true;
                                      o.showControlCharacters = o.showEndOfFile = true;
                                      o.showLineBreaks = true;
                                  });
        image.save(directory + QStringLiteral("/controls.png"));
    }

    const auto breaks = [](RenderOptions &o) { o.showLineBreaks = true; };
    const auto kinds = [](RenderOptions &o) { o.showLineBreaks = o.distinguishLineBreaks = true; };
    const auto kindsOnly = [](RenderOptions &o) { o.distinguishLineBreaks = true; };
    const QImage same = grab("a\nb", breaks);
    CHECK(same != grab("a\nb", none));
    CHECK(same == grab("a\r\nb", breaks) && same == grab("a\rb", breaks));
    CHECK(same == grab("a\r\nb", kinds));
    CHECK(same != grab("a\nb", kinds) && same != grab("a\rb", kinds));
    CHECK(grab("a\nb", kinds) != grab("a\rb", kinds));
    CHECK(grab("a\nb", kindsOnly) == grab("a\nb", none));
}

} // namespace

// カーソルのある行の背景色。折り返したすべての表示行に、右端まで付く
void testCaretLine(Tester &t)
{
    TextEditorEngine editor;
    editor.resize(300, 200);
    const QColor yellow(255, 255, 0);
    RenderOptions options = editor.renderOptions();
    options.backgroundColor = Qt::white;
    options.selectionColor = QColor(0, 0, 255);
    options.caretLineColor = yellow;
    editor.setRenderOptions(options);
    WrapSettings wrap;
    wrap.mode = WrapMode::Characters;
    wrap.characters = 5;
    editor.setWrapSettings(wrap);
    editor.setLineEnding(LineEnding::Lf);
    editor.buffer().assign("ab\nabcdefgh\n\nab");
    QtTextRenderer renderer;
    renderer.setOptions(options);
    // x の位置の色を、文字に当たらない行の上端の近くで、表示行ごとに調べる
    const auto rows = [&](int x) {
        const QImage image = editor.grab().toImage();
        const double ratio = image.devicePixelRatio();
        std::string result;
        for (int row = 0; row < 6; ++row) {
            const QPoint at(static_cast<int>(x * ratio),
                            static_cast<int>((row + 0.1) * renderer.rowHeight() * ratio));
            const QColor color = image.pixelColor(at);
            result += color == yellow ? 'y' : color == options.selectionColor ? 's' : '.';
        }
        return result;
    };
    editor.setSelection({4, 4});
    CHECK(rows(250) == "......"); // 既定はオフ
    options.highlightCaretLine = true;
    editor.setRenderOptions(options);
    CHECK(rows(250) == ".yy...");
    CHECK(rows(2) == "......"); // 行番号の欄には、指定したときだけ付ける
    options.highlightCaretLineNumber = true;
    editor.setRenderOptions(options);
    CHECK(rows(2) == ".yy..." && rows(250) == ".yy...");
    options.caretLineNumberColor = options.selectionColor; // 行番号の欄だけ別の色にする
    editor.setRenderOptions(options);
    CHECK(rows(2) == ".ss..." && rows(250) == ".yy...");
    options.caretLineNumberColor = QColor();
    options.highlightCaretLine = false; // 単独では働かない
    editor.setRenderOptions(options);
    CHECK(rows(2) == "......" && rows(250) == "......");
    options.highlightCaretLine = true;
    options.showLineNumbers = false;
    editor.setRenderOptions(options);
    CHECK(rows(250) == ".yy...");
    options.showLineNumbers = true;
    options.highlightCaretLineNumber = false;
    editor.setRenderOptions(options);
    editor.setSelection({12, 12});
    CHECK(rows(250) == "...y..");
    editor.setSelection({15, 15}); // テキストの最後
    CHECK(rows(250) == "....y.");
    // 選択範囲は上に重なる。塗るのはカーソルのある側の行だけ
    editor.setSelection({0, 11});
    CHECK(rows(250) == ".yy...");
    CHECK(rows(static_cast<int>(renderer.textLeft(4)) + 1).substr(1, 2) == "ss");
    editor.moveCaret(CaretMove::Up, false);
    CHECK(rows(250) == ".yy...");
    editor.moveCaret(CaretMove::Up, false);
    CHECK(rows(250) == "y.....");
    // 変換中の文字で行が増えても、その行の全体に付く
    QInputMethodEvent compose(QStringLiteral("あいうえお"), {});
    QCoreApplication::sendEvent(&editor, &compose);
    CHECK(rows(250) == "yy....");
    QInputMethodEvent cancel;
    QCoreApplication::sendEvent(&editor, &cancel);
    // 色を指定しなくても、背景と違う色になる
    options.caretLineColor = QColor();
    options.highlightCaretLineNumber = true;
    editor.setRenderOptions(options);
    const QImage image = editor.grab().toImage();
    const QString directory = qEnvironmentVariable("IGUSA_TEST_IMAGE_DIR");
    if (!directory.isEmpty())
        image.save(directory + QStringLiteral("/caretline.png"));
    CHECK(image.pixelColor(image.width() * 4 / 5, 3) != QColor(Qt::white));
}

// 行番号を指した行の、行番号の欄の背景と、テキストの下の線
void testLineGuide(Tester &t)
{
    TextEditorEngine editor;
    editor.resize(300, 200);
    const QColor red(255, 0, 0);
    const QColor green(0, 255, 0);
    RenderOptions options = editor.renderOptions();
    options.backgroundColor = Qt::white;
    options.lineGuideColor = red;
    options.lineGuideNumberColor = green;
    editor.setRenderOptions(options);
    WrapSettings wrap;
    wrap.mode = WrapMode::Characters;
    wrap.characters = 5;
    editor.setWrapSettings(wrap);
    editor.setLineEnding(LineEnding::Lf);
    editor.buffer().assign("ab\nabcdefgh\n\nab"); // 表示行は 0 / 1・2 / 3 / 4
    QtTextRenderer renderer;
    renderer.setOptions(options);
    const double height = renderer.rowHeight();
    const auto move = [&](QPointF at) {
        QMouseEvent event(QEvent::MouseMove, at, editor.mapToGlobal(at), Qt::NoButton,
                          Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&editor, &event);
    };
    const auto point = [&](int row) { move(QPointF(3, (row + 0.5) * height)); };
    // 表示行ごとに、行番号の欄が塗られているか (n) と、下端に線があるか (_)
    const auto rows = [&] {
        const QImage image = editor.grab().toImage();
        const double ratio = image.devicePixelRatio();
        const auto color = [&](double x, double y) {
            return image.pixelColor(static_cast<int>(x * ratio), static_cast<int>(y));
        };
        std::string result;
        for (int row = 0; row < 6; ++row) {
            const double bottom = std::round((row + 1) * height * ratio) - 1;
            if (bottom >= image.height())
                break;
            // 左端から右端まで続いていて、その上の行には付かない
            const double left = renderer.textLeft(4) + 1;
            const double right = editor.textRect().right() - 2;
            const bool number = color(2, (row + 0.5) * height * ratio) == green;
            const bool line = color(left, bottom) == red && color(right, bottom) == red
                && color(right, bottom - std::max(1.0, std::round(ratio))) != red;
            result += number && line ? 'b' : number ? 'n' : line ? '_' : '.';
        }
        return result;
    };
    point(0);
    CHECK(rows() == "......"); // 既定はオフ
    options.showLineGuide = true;
    editor.setRenderOptions(options);
    CHECK(rows() == "b.....");
    point(1); // 折り返した行では、欄はすべての表示行、線は最後の表示行
    CHECK(rows() == ".nb...");
    point(2);
    CHECK(rows() == ".nb...");
    point(3); // 空の行
    CHECK(rows() == "...b..");
    const QString directory = qEnvironmentVariable("IGUSA_TEST_IMAGE_DIR");
    if (!directory.isEmpty())
        editor.grab().save(directory + QStringLiteral("/lineguide.png"));
    point(5); // テキストの終わりより下
    CHECK(rows() == "......");
    point(4);
    CHECK(rows() == "....b.");
    move(QPointF(150, 4.5 * height)); // テキストの上
    CHECK(rows() == "......");
    point(4);
    QEvent leave(QEvent::Leave);
    QCoreApplication::sendEvent(&editor, &leave);
    CHECK(rows() == "......");
    // スクロールバーに移ったとき
    point(0);
    for (QScrollBar *bar : editor.findChildren<QScrollBar *>()) {
        if (bar->orientation() == Qt::Horizontal) {
            QEnterEvent enter(QPointF(1, 1), QPointF(1, 1), QPointF(1, 1));
            QCoreApplication::sendEvent(bar, &enter);
        }
    }
    CHECK(rows() == "......");
    // カーソルのある行の強調より優先する。選択範囲の上にも引く
    options.highlightCaretLine = options.highlightCaretLineNumber = true;
    options.caretLineColor = QColor(255, 255, 0);
    editor.setRenderOptions(options);
    editor.setSelection({0, 14});
    point(0);
    CHECK(rows() == "b.....");
    // 変換中の文字で表示行が増えたとき
    editor.setSelection({0, 0});
    QInputMethodEvent compose(QStringLiteral("あいうえお"), {});
    QCoreApplication::sendEvent(&editor, &compose);
    point(1);
    CHECK(rows() == "nb....");
    point(2);
    CHECK(rows() == "..nb..");
    QInputMethodEvent cancel;
    QCoreApplication::sendEvent(&editor, &cancel);
    // マウスを動かさずにスクロールしても、その下の行に付く
    editor.resize(300, static_cast<int>(3 * height));
    editor.grab(); // 表示していないウィジェットには、大きさの変更がここで届く
    point(0);
    editor.scrollTo(0, 3 * height);
    CHECK(editor.scrollY() > 0);
    CHECK(rows().find('.') != 0);
    editor.scrollTo(0, 0);
    editor.resize(300, 200);
    editor.grab();
    // 行番号がなければ働かない
    options.showLineNumbers = false;
    editor.setRenderOptions(options);
    point(0);
    CHECK(rows() == "......");
    // 色を指定しなくても、背景と違う色になる
    const RenderOptions colors = withDefaultColors(RenderOptions(), QPalette());
    CHECK(colors.lineGuideColor.isValid() && colors.lineGuideColor != colors.backgroundColor);
    CHECK(colors.lineGuideNumberColor.isValid()
          && colors.lineGuideNumberColor != colors.lineNumberBackgroundColor);
}

// 折り返しとタブ位置の目安。テキストの後ろの縦線か背景
void testGuides(Tester &t)
{
    TextEditorEngine editor;
    editor.resize(500, 200);
    const QColor red(255, 0, 0);
    const QColor pink(255, 200, 200);
    const QColor green(0, 160, 0);
    const QColor lime(200, 255, 200);
    RenderOptions options = editor.renderOptions();
    options.font = QFont(QStringLiteral("Courier New"), 12);
    options.backgroundColor = Qt::white;
    options.wrapGuideLineColor = red;
    options.wrapGuideAreaColor = pink;
    options.tabGuideLineColor = green;
    options.tabGuideAreaColor = lime;
    options.selectionColor = QColor(0, 0, 255);
    options.tabColumns = 4;
    options.wrapGuideCharacters = 10;
    editor.setRenderOptions(options);
    QtTextRenderer renderer;
    const auto set = [&] {
        editor.setRenderOptions(options);
        renderer.setOptions(options);
    };
    set();
    const double left = renderer.textLeft(1);
    const double space = renderer.advance(" ", ' ');
    const double height = renderer.rowHeight();
    // x の位置の色 (行頭からの距離)。y は行単位
    const auto colorAt = [&](const QImage &image, double x, double row) {
        const double ratio = image.devicePixelRatio();
        return image.pixelColor(static_cast<int>(std::lround((left + x) * ratio)),
                                static_cast<int>(row * height * ratio));
    };
    const auto grab = [&] { return editor.grab().toImage(); };
    const auto countIn = [](const QImage &image, const QColor &color) {
        int count = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x)
                count += image.pixelColor(x, y) == color;
        }
        return count;
    };
    for (const QColor &color : {red, pink, green, lime})
        CHECK(countIn(grab(), color) == 0); // 既定はオフ

    // 折り返しの目安。文字のない所にも、下まで付く
    options.wrapGuide = GuideShape::Line;
    set();
    QImage image = grab();
    CHECK(colorAt(image, space * 10, 0.5) == red && colorAt(image, space * 10, 5.5) == red);
    CHECK(colorAt(image, space * 10 - 2, 0.5) == QColor(Qt::white));
    CHECK(colorAt(image, space * 10 + 3, 0.5) == QColor(Qt::white));
    const int solid = countIn(image, red);
    // 線の種類。塗られる割合で確かめる
    const std::pair<GuideLineStyle, double> styles[] = {
        {GuideLineStyle::Dash, 4.0 / 7},
        {GuideLineStyle::Dot, 1.0 / 3},
        {GuideLineStyle::DashDot, 6.0 / 10},
    };
    for (const auto &[style, part] : styles) {
        options.wrapGuideLineStyle = style;
        set();
        CHECK(std::abs(static_cast<double>(countIn(grab(), red)) / solid - part) < 0.05);
    }
    options.wrapGuideLineStyle = GuideLineStyle::Solid;
    options.wrapGuideUnit = GuideUnit::FullWidthCharacters;
    set();
    const double wide = renderer.advance("\u3000", 0x3000);
    CHECK(colorAt(grab(), wide * 10, 0.5) == red);
    // 日本語を補うフォントによっては、半角の空白とほとんど同じ幅になる
    if (std::abs(wide - space) * 10 > 3)
        CHECK(colorAt(grab(), space * 10, 0.5) != red);
    options.wrapGuideUnit = GuideUnit::Pixels;
    options.wrapGuidePixels = 123;
    set();
    CHECK(colorAt(grab(), 123, 0.5) == red && colorAt(grab(), space * 10, 0.5) != red);
    options.wrapGuide = GuideShape::Area;
    set();
    image = grab();
    CHECK(colorAt(image, 121, 0.5) == QColor(Qt::white) && colorAt(image, 125, 0.5) == pink);
    CHECK(colorAt(image, editor.textRect().width() - 2, 5.5) == pink);

    // タブ位置の目安
    options.wrapGuide = GuideShape::None;
    options.tabGuide = GuideShape::Line;
    set();
    image = grab();
    for (int i = 1; i <= 5; ++i)
        CHECK(colorAt(image, space * 4 * i, 3.5) == green);
    CHECK(colorAt(image, 0, 3.5) == QColor(Qt::white)); // 行頭には引かない
    CHECK(colorAt(image, space * 6, 3.5) == QColor(Qt::white));
    options.tabColumns = 6; // タブの設定に従う
    set();
    CHECK(colorAt(grab(), space * 6, 3.5) == green && colorAt(grab(), space * 4, 3.5) != green);
    options.tabColumns = 4;
    options.tabGuide = GuideShape::Area;
    set();
    const auto areas = [&] {
        const QImage now = grab();
        std::string result;
        for (int i = 0; i < 6; ++i)
            result += colorAt(now, space * (4 * i + 2), 3.5) == lime ? '#' : '.';
        return result;
    };
    CHECK(areas() == "#.#.#.");
    options.tabGuideAreas = TabGuideAreas::Even;
    set();
    CHECK(areas() == ".#.#.#");
    // 表示する数の制限
    options.tabGuideCount = 4;
    set();
    CHECK(areas() == ".#.#..");
    options.tabGuideAreas = TabGuideAreas::Odd;
    options.tabGuideCount = 3;
    set();
    CHECK(areas() == "#.#...");
    options.tabGuide = GuideShape::Line;
    set();
    image = grab();
    CHECK(colorAt(image, space * 4, 3.5) == green && colorAt(image, space * 12, 3.5) == green);
    CHECK(colorAt(image, space * 16, 3.5) == QColor(Qt::white));
    options.tabGuide = GuideShape::Area;
    options.tabGuideAreas = TabGuideAreas::Even;
    options.tabGuideCount = 0;

    // 重ね方。越えた部分の背景はタブの背景より上、選択範囲はその上
    options.wrapGuide = GuideShape::Area;
    options.wrapGuideUnit = GuideUnit::Characters;
    options.wrapGuideCharacters = 12;
    set();
    image = grab();
    CHECK(colorAt(image, space * 6, 3.5) == lime && colorAt(image, space * 14, 3.5) == pink);
    options.wrapGuide = options.tabGuide = GuideShape::Line;
    set();
    image = grab();
    CHECK(colorAt(image, space * 12, 3.5) == red && colorAt(image, space * 8, 3.5) == green);
    editor.buffer().assign(std::string(200, ' ') + "\nx");
    editor.setSelection({0, 9});
    image = grab();
    CHECK(colorAt(image, space * 8, 0.5) == options.selectionColor);
    CHECK(colorAt(image, space * 8, 1.5) == green);
    // カーソルのある行の強調の上にも、線は見える
    options.highlightCaretLine = true;
    options.caretLineColor = QColor(255, 255, 0);
    set();
    editor.setSelection({0, 0});
    image = grab();
    CHECK(colorAt(image, space * 8, 0.5) == green);
    CHECK(colorAt(image, space * 9, 0.5) == options.caretLineColor);
    options.highlightCaretLine = false;
    set();

    // 横にスクロールすると、テキストと一緒に動く。行番号の欄にははみ出さない
    const double scroll = std::round(space * 5);
    editor.scrollTo(scroll, 0);
    CHECK(editor.scrollX() == scroll);
    image = grab();
    CHECK(colorAt(image, space * 12 - scroll, 1.5) == red);
    CHECK(colorAt(image, space * 8 - scroll, 1.5) == green);
    const int number = static_cast<int>((left - 6) * image.devicePixelRatio());
    options.wrapGuide = options.tabGuide = GuideShape::Area;
    set();
    image = grab();
    for (const double row : {0.5, 1.5, 4.5}) {
        const QColor color = image.pixelColor(
            number, static_cast<int>(row * height * image.devicePixelRatio()));
        CHECK(color != pink && color != lime);
    }
    const QString directory = qEnvironmentVariable("IGUSA_TEST_IMAGE_DIR");
    if (!directory.isEmpty())
        image.save(directory + QStringLiteral("/guides.png"));
}

void testWrap(Tester &t)
{
    testClusters(t);
    testWrapRules(t);
    testIncrementalWrap(t);
}

void testView(Tester &t)
{
    testAdvances(t);
    testDrawnPositions(t);
    testRowHeight(t);
    testWidget(t);
    testMarks(t);
    testCaretLine(t);
    testLineGuide(t);
    testGuides(t);
}

void measureView(Tester &t)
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
        text += "The quick brown fox jumps over the lazy dog / 日本語のテキストを表示する\n";
    TextEditorEngine editor;
    editor.resize(1000, 800);
    editor.grab();
    editor.buffer().assign(std::move(text));
    CHECK(editor.lineMap().rowCount() > 0);
    run("paint x100", [&] {
        for (int i = 0; i < 100; ++i) {
            editor.scrollTo(0, i * 1000);
            editor.grab();
        }
    });
    WrapSettings wrap;
    wrap.mode = WrapMode::Characters;
    run("50MB wrap by characters", [&] { editor.setWrapSettings(wrap); });
    wrap.mode = WrapMode::Pixels;
    run("50MB wrap by pixels", [&] { editor.setWrapSettings(wrap); });
    run("1000 edits with wrap", [&] {
        bool ok = true;
        for (int i = 0; i < 1000; ++i) {
            const TextOffset at = editor.buffer().lineStart(i * 500);
            ok = ok && editor.history().replace(at, 0, "x") == EditResult::Ok;
        }
        CHECK(ok);
    });
}
