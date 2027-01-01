// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "tester.h"

#include "decoration/compounddecorations.h"
#include "layout/linemaps.h"
#include "layout/rowheights.h"

#include <igusado/igusa/editor/compoundtexteditor.h>

#include <QClipboard>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QImage>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMimeData>
#include <QPainter>
#include <QPixmap>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>

using namespace igusado::igusa;

namespace {

// 1色の長方形
class Box final : public IInlineObject
{
public:
    Box(double width, double height, QColor color = Qt::red, double below = 0)
        : m_size(width, height)
        , m_color(color)
        , m_below(below)
    {
    }
    QSizeF size() const override { return m_size; }
    double ascent() const override { return m_size.height() - m_below; }
    void paint(QPainter &painter, const QRectF &rect, const QPalette &) const override
    {
        painter.fillRect(rect, m_color);
    }

private:
    QSizeF m_size;
    QColor m_color;
    double m_below;
};

InlineObjectPtr box(double width, double height, QColor color = Qt::red, double below = 0)
{
    return std::make_shared<Box>(width, height, color, below);
}

// 保護された関数を試すため
class TestEditor final : public CompoundTextEditor
{
public:
    using CompoundTextEditor::contentHeight;
    using CompoundTextEditor::insertMimeData;
    using CompoundTextEditor::renderer;
    using CompoundTextEditor::rowAtY;
    using CompoundTextEditor::rowHeight;
    using CompoundTextEditor::rowTop;
    double lineHeight() const { return renderer().rowHeight(); }
};

void testRowHeights(Tester &t)
{
    RowHeights h;
    h.reset(10);
    CHECK(h.top(5) == 50 && h.height(5) == 10 && h.rowAt(49.9) == 4 && h.rowAt(50) == 5);
    std::mt19937 random(2);
    std::vector<double> model(200, 10);
    std::vector<RowHeights::Row> rows;
    for (std::size_t row = 0; row < model.size(); ++row) {
        if (random() % 4 == 0) {
            model[row] = 11 + static_cast<double>(random() % 50);
            rows.emplace_back(static_cast<std::int64_t>(row), model[row]);
        }
    }
    h.replaceRows(0, 0, 200, rows);
    // 一部の行の入れ替えを繰り返しても、最初から作ったものと同じになる
    for (int i = 0; i < 300; ++i) {
        const auto first = random() % (model.size() + 1);
        const auto oldEnd = std::min<std::size_t>(model.size(), first + random() % 6);
        std::vector<double> added(random() % 6, 10);
        rows.clear();
        for (std::size_t k = 0; k < added.size(); ++k) {
            if (random() % 2) {
                added[k] = 11 + static_cast<double>(random() % 50);
                rows.emplace_back(static_cast<std::int64_t>(first + k), added[k]);
            }
        }
        h.replaceRows(static_cast<std::int64_t>(first), static_cast<std::int64_t>(oldEnd),
                      static_cast<std::int64_t>(first + added.size()), rows);
        model.erase(model.begin() + static_cast<std::ptrdiff_t>(first),
                    model.begin() + static_cast<std::ptrdiff_t>(oldEnd));
        model.insert(model.begin() + static_cast<std::ptrdiff_t>(first), added.begin(),
                     added.end());
    }
    bool ok = true;
    double top = 0;
    for (std::size_t i = 0; i < model.size(); ++i) {
        const auto row = static_cast<std::int64_t>(i);
        ok = ok && h.top(row) == top && h.height(row) == model[i] && h.rowAt(top) == row
            && h.rowAt(top + model[i] - 0.5) == row;
        top += model[i];
    }
    CHECK(ok);
    CHECK(h.top(static_cast<std::int64_t>(model.size())) == top);
}

// 色の一致する面積。画面の倍率 (Retina など) によらず、論理ピクセルで数える
int countColor(const QImage &image, const QColor &color)
{
    int count = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x)
            count += image.pixelColor(x, y) == color;
    }
    const double ratio = image.devicePixelRatio();
    return static_cast<int>(std::lround(count / (ratio * ratio)));
}

QImage grab(QWidget &widget, const char *name = "")
{
    const QImage image = widget.grab().toImage().convertToFormat(QImage::Format_RGB32);
    const QString directory = qEnvironmentVariable("IGUSA_TEST_IMAGE_DIR");
    if (*name && !directory.isEmpty())
        image.save(directory + QLatin1Char('/') + QLatin1String(name) + QLatin1String(".png"));
    return image;
}

void testEditing(Tester &t)
{
    TestEditor e;
    e.resize(500, 300);
    const double line = e.lineHeight();
    e.buffer().assign("ab\ncd\nef");
    e.setSelection({4, 4});
    e.insertObject(box(50, 60));
    const std::string inserted = "ab\nc\xEF\xBF\xBC" "d\nef";
    CHECK(e.buffer().text() == inserted && e.selection().caret == 7);
    CHECK(e.objects().size() == 1 && e.objects().front().offset == 4);
    CHECK(e.rowHeight(0) == line && e.rowHeight(1) >= 60 && e.rowHeight(2) == line);
    const double tall = e.rowHeight(1);
    CHECK(e.contentHeight() == line * 2 + tall);
    CHECK(countColor(grab(e, "object"), Qt::red) == 50 * 60);

    // カーソルは1文字として越え、幅の分だけ動く
    const double after = e.caretRect().left();
    QKeyEvent left(QEvent::KeyPress, Qt::Key_Left, Qt::NoModifier);
    QCoreApplication::sendEvent(&e, &left);
    CHECK(e.selection().caret == 4 && std::abs(after - e.caretRect().left() - 50) < 0.01);
    CHECK(std::abs(e.caretRect().height() - line) < 0.01); // 高い行でも文字の高さ
    const QPointF object(e.caretRect().left() + 10, line + 20);
    CHECK(e.hitTest(object).offset == 4);
    CHECK(e.hitTest(object + QPointF(30, 0)).offset == 7);
    CHECK(e.hitTest(QPointF(object.x(), line + tall + 2)).offset > 8);

    // 削除と Undo/Redo でオブジェクトも消え、戻る
    e.undo();
    CHECK(e.buffer().text() == "ab\ncd\nef" && e.objects().empty());
    CHECK(e.contentHeight() == line * 3 && countColor(grab(e), Qt::red) == 0);
    e.redo();
    CHECK(e.buffer().text() == inserted && e.objects().size() == 1);
    CHECK(e.contentHeight() == line * 2 + tall);
    e.setSelection({7, 7});
    e.deleteText(CaretMove::Left);
    CHECK(e.objects().empty() && e.contentHeight() == line * 3);
    e.undo();
    CHECK(e.objects().size() == 1 && countColor(grab(e), Qt::red) == 50 * 60);

    // 続けて Backspace で消した場合も、まとめて戻る
    e.setSelection({7, 7});
    e.insertObject(box(20, 20, Qt::blue));
    e.deleteText(CaretMove::Left);
    e.deleteText(CaretMove::Left);
    e.deleteText(CaretMove::Left);
    CHECK(e.buffer().text() == "ab\nd\nef" && e.objects().empty());
    e.undo();
    CHECK(e.objects().size() == 2 && e.objects()[0].offset == 4 && e.objects()[1].offset == 7);
    const QImage both = grab(e);
    CHECK(countColor(both, Qt::red) == 50 * 60 && countColor(both, Qt::blue) == 400);

    // ベースラインより下に出るオブジェクト
    e.buffer().assign("x");
    CHECK(e.objects().empty());
    e.insertObject(box(10, 100, Qt::red, 40));
    CHECK(e.rowHeight(0) == 100);

    // 普通のテキストの U+FFFC は、ただの文字
    e.buffer().assign(std::string(objectCharacter));
    CHECK(e.objects().empty() && e.contentHeight() == line);

    // 画像
    QImage image(30, 20, QImage::Format_RGB32);
    image.fill(QColor(0, 255, 0));
    e.buffer().assign("");
    e.insertObject(std::make_shared<ImageObject>(image, QSizeF(60, 40)));
    CHECK(countColor(grab(e), QColor(0, 255, 0)) > 58 * 38);
    QMimeData mime;
    mime.setImageData(image);
    CHECK(e.insertMimeData(mime) && e.objects().size() == 2);
    e.setReadOnly(true);
    e.insertObject(box(5, 5));
    CHECK(e.objects().size() == 2);
}

void testWrapping(Tester &t)
{
    TestEditor e;
    e.resize(400, 300);
    WrapSettings wrap;
    wrap.mode = WrapMode::Pixels;
    wrap.pixels = 200;
    e.setWrapSettings(wrap);
    e.buffer().assign("日本");
    e.setSelection({3, 3});
    e.insertObject(box(150, 30));
    CHECK(e.lineMap().rowCount() == 1);
    e.insertObject(box(150, 50, Qt::blue)); // 2つは並ばない
    CHECK(e.lineMap().rowCount() == 2);
    CHECK(e.rowHeight(0) < e.rowHeight(1) && e.rowHeight(0) >= 30);
    e.undo();
    CHECK(e.lineMap().rowCount() == 1);
    e.redo();
    CHECK(e.lineMap().rowCount() == 2);
    e.insertObject(box(500, 20)); // 幅より広いものは、1つで1行を占める
    CHECK(e.lineMap().rowCount() == 4);

    // 変換中の文字があっても、オブジェクトの位置と高さを保つ
    e.buffer().assign("a\nb\nc");
    e.setSelection({3, 3});
    e.insertObject(box(150, 60));
    e.setSelection({2, 2});
    const QRectF before = e.caretRect();
    QInputMethodEvent compose(QStringLiteral("にほんごをにゅうりょく"), {});
    QCoreApplication::sendEvent(&e, &compose);
    const QImage image = grab(e, "object_ime");
    CHECK(countColor(image, Qt::red) == 150 * 60);
    CHECK(e.textRect().contains(e.caretRect().center()));
    QInputMethodEvent cancel;
    QCoreApplication::sendEvent(&e, &cancel);
    CHECK(e.caretRect() == before && e.objects().size() == 1);

    // 文字数での折り返しでは1文字
    wrap.mode = WrapMode::Characters;
    wrap.characters = 2;
    wrap.wordWrap = false;
    e.setWrapSettings(wrap);
    e.buffer().assign("abc");
    e.setSelection({1, 1});
    e.insertObject(box(500, 20));
    CHECK(e.lineMap().rowCount() == 2 && e.lineMap().rowAt(1).start == 4);
}

// ランダムな編集と Undo/Redo で、オブジェクト・折り返し・高さが正しく保たれること
void testRandomObjects(Tester &t)
{
    std::mt19937 random(21);
    TestEditor e;
    e.resize(400, 300);
    WrapSettings wrap;
    wrap.mode = WrapMode::Pixels;
    wrap.pixels = 180;
    e.setWrapSettings(wrap);
    e.setLineEnding(LineEnding::Lf);
    const std::vector<std::string> parts = {"a", "word ", "日本", "\n", "\n\n", ""};

    struct State
    {
        std::string text;
        std::vector<const IInlineObject *> objects;
        bool operator==(const State &o) const { return text == o.text && objects == o.objects; }
    };
    const auto capture = [&] {
        State state;
        state.text = e.buffer().text();
        for (const PlacedObject &placed : e.objects())
            state.objects.push_back(placed.object.get());
        return state;
    };
    std::vector<State> states = {capture()};
    std::size_t at = 0;
    for (int i = 0; i < 1200; ++i) {
        const auto action = random() % 6;
        if (action == 0) {
            if (at > 0)
                --at;
            e.undo();
        } else if (action == 1) {
            if (at + 1 < states.size())
                ++at;
            e.redo();
        } else {
            const TextOffset size = e.buffer().size();
            const TextOffset a = static_cast<TextOffset>(random() % (size + 1));
            const TextOffset b
                = std::min<TextOffset>(size, a + static_cast<TextOffset>(random() % 8));
            e.setSelection({a, b});
            const auto revision = e.buffer().revision();
            if (action == 2)
                e.insertObject(box(10 + random() % 100, 5 + random() % 60));
            else
                e.insertText(parts[random() % parts.size()]);
            if (e.buffer().revision() != revision) {
                states.resize(++at);
                states.push_back(capture());
            }
        }
        CHECK(capture() == states[at]);

        // オブジェクトは、すべて専用の文字の位置にある
        bool ok = true;
        for (const PlacedObject &placed : e.objects())
            ok = ok && e.buffer().text(placed.offset, 3) == objectCharacter;
        // 折り返しは、最初から計算した結果と同じ
        CompoundDecorations fresh(e.buffer());
        fresh.objects.replace({0, 0}, e.objects());
        const PixelLineMap expected(e.buffer(), e.renderer(), 180, true, &fresh);
        ok = ok && expected.rowCount() == e.lineMap().rowCount();
        double top = 0;
        for (std::int64_t row = 0; ok && row < expected.rowCount(); ++row) {
            const DisplayRow display = expected.rowAt(row);
            ok = display.start == e.lineMap().rowAt(row).start
                && std::abs(e.rowTop(row) - top) < 0.01 && e.rowAtY(top + 1) == row;
            double height = e.lineHeight();
            for (const PlacedObject &placed : e.objects()) {
                if (placed.offset >= display.start && placed.offset < display.end) {
                    height = std::max(height, placed.object->size().height()
                                                  + e.lineHeight() - e.renderer().rowAscent());
                }
            }
            ok = ok && std::abs(e.rowHeight(row) - height) < 0.01;
            top += e.rowHeight(row);
        }
        CHECK(ok);
    }
}

void testAttributes(Tester &t)
{
    // 消した文字の装飾も Undo で戻る
    TestEditor e;
    e.resize(400, 200);
    e.setLineEnding(LineEnding::Lf);
    e.buffer().assign("plain marked plain");
    TextStyle style;
    style.background = QColor(255, 255, 0);
    e.setStyle({6, 12}, style);
    const int marked = countColor(grab(e), QColor(255, 255, 0));
    CHECK(marked > 100);
    e.setSelection({3, 15});
    e.insertText("");
    CHECK(countColor(grab(e), QColor(255, 255, 0)) == 0);
    e.undo();
    e.setSelection({0, 0});
    CHECK(countColor(grab(e), QColor(255, 255, 0)) == marked);

    // 装飾とオブジェクトのコピー (利用者のクリップボードを書き換えないように、offscreen のときだけ)
    if (QGuiApplication::platformName() != QStringLiteral("offscreen"))
        return;
    e.buffer().assign("a\nbold\n");
    e.setStyle({2, 6}, style);
    e.setSelection({4, 4});
    e.insertObject(box(20, 20));
    e.selectAll();
    e.copy();
    CHECK(QGuiApplication::clipboard()->text() == QStringLiteral("a\nbold\n"));
    e.setLineEnding(LineEnding::CrLf); // 改行の長さが変わっても、位置が合う
    e.setSelection({e.buffer().size(), e.buffer().size()});
    const TextOffset start = e.buffer().size();
    e.paste();
    CHECK(e.objects().size() == 2 && e.objects()[1].offset == start + 5);
    CHECK(e.buffer().text(start, 100) == "a\r\nbo\xEF\xBF\xBCld\r\n");
    e.undo();
    CHECK(e.objects().size() == 1);
    e.redo();
    CHECK(e.objects().size() == 2);
    e.setSelection({0, 0});
    grab(e, "object_paste");
    t.result.log += "clipboard tested\n";
}

} // namespace

void testObjects(Tester &t)
{
    testRowHeights(t);
    testEditing(t);
    testWrapping(t);
    testRandomObjects(t);
    testAttributes(t);
}

void measureObjects(Tester &t)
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
    CompoundTextEditor e;
    e.resize(1000, 800);
    e.grab(); // 大きさを反映する
    e.buffer().assign(std::move(text));
    WrapSettings wrap;
    wrap.mode = WrapMode::Pixels;
    e.setWrapSettings(wrap);
    run("insert 1000 objects", [&] {
        EditGroup group(e.history());
        for (int i = 0; i < 1000; ++i) {
            const TextOffset at = e.buffer().lineStart(i * 500);
            e.setSelection({at, at});
            e.insertObject(box(100, 50));
        }
    });
    CHECK(e.objects().size() == 1000);
    e.setSelection({0, 0});
    run("100 edits with 1000 objects", [&] {
        for (int i = 0; i < 100; ++i)
            e.insertText("x");
    });
}
