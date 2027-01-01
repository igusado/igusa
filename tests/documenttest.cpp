// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "tester.h"

#include <igusado/igusa/buffer/encodedmemorybuffer.h>
#include <igusado/igusa/decoration/markdownhighlighter.h>
#include <igusado/igusa/editor/editorsearch.h>
#include <igusado/igusa/editor/markdowneditor.h>
#include <igusado/igusa/render/qttextrenderer.h>

#include <QApplication>
#include <QElapsedTimer>
#include <QInputMethodEvent>
#include <QScrollBar>

#include <cmath>
#include <memory>
#include <random>

using namespace igusado::igusa;

namespace {

// 保護された関数を試すため
template <typename Editor> class View final : public Editor
{
public:
    using Editor::contentHeight;

    template <typename... Arguments>
    explicit View(Arguments &&...arguments) : Editor(std::forward<Arguments>(arguments)...)
    {
        this->setLineEnding(LineEnding::Lf);
    }
    using Editor::rowAtY;
    using Editor::rowHeight;
    using Editor::rowTop;

    // 先頭に見えている表示行のテキストの位置
    TextOffset top() const
    {
        return this->lineMap().rowAt(this->rowAtY(this->scrollY())).start;
    }
};

using Plain = View<TextEditorEngine>;
using Markdown = View<MarkdownEditor>;

std::string lines(int count)
{
    std::string text;
    for (int i = 0; i < count; ++i)
        text += "line " + std::to_string(i) + "\n";
    return text;
}

TextSelection at(TextOffset offset)
{
    return {offset, offset};
}

template <typename Function> bool waitFor(Function done)
{
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < 5000)
        QApplication::processEvents(QEventLoop::AllEvents, 10);
    return done();
}

void ime(TextEditorEngine &editor, const QString &preedit, const QString &commit = {})
{
    QInputMethodEvent event(preedit, {});
    event.setCommitString(commit);
    QApplication::sendEvent(&editor, &event);
}

// 折り返しと行の高さが、作り直したものと同じか
template <typename Editor> bool sameLayout(const Editor &view, const Editor &fresh)
{
    const ILineMap &a = view.lineMap();
    const ILineMap &b = fresh.lineMap();
    if (a.rowCount() != b.rowCount()
        || std::abs(view.contentHeight() - fresh.contentHeight()) > 0.01) {
        return false;
    }
    for (std::int64_t row = 0; row < a.rowCount(); ++row) {
        const DisplayRow x = a.rowAt(row);
        const DisplayRow y = b.rowAt(row);
        if (x.start != y.start || x.end != y.end || view.rowHeight(row) != fresh.rowHeight(row)
            || std::abs(view.rowTop(row) - fresh.rowTop(row)) > 0.01) {
            return false;
        }
    }
    return true;
}

void testSharing(Tester &t)
{
    Plain a;
    a.resize(400, 200);
    a.insertText("abc\ndef\n");
    Plain b(a.document());
    b.resize(300, 200);
    CHECK(&a.buffer() == &b.buffer() && &a.history() == &b.history());
    CHECK(a.document()->views().size() == 2);
    CHECK(b.selection() == at(0) && a.selection() == at(8));

    int changesA = 0;
    int changesB = 0;
    int movesA = 0;
    QObject::connect(&a, &TextEditorEngine::textChanged, [&] { ++changesA; });
    QObject::connect(&b, &TextEditorEngine::textChanged, [&] { ++changesB; });
    QObject::connect(&a, &TextEditorEngine::selectionChanged, [&] { ++movesA; });

    // 前で編集されても、同じテキストを指したままになる
    b.insertText("12\n");
    CHECK(a.buffer().text() == "12\nabc\ndef\n");
    CHECK(a.selection() == at(11) && b.selection() == at(3));
    CHECK(changesA == 1 && changesB == 1 && movesA == 1);
    CHECK(a.lineMap().rowCount() == 4 && b.lineMap().rowCount() == 4);
    // 後ろの編集では動かない
    a.setSelection({4, 6});
    b.setSelection(at(11));
    b.insertText("x");
    CHECK(a.selection() == TextSelection({4, 6}));
    // 選択範囲の端に入ったテキストは、選択に含めない。中に入ったものは含める
    b.setSelection(at(6));
    b.insertText("R");
    CHECK(a.selection() == TextSelection({4, 6}));
    b.setSelection(at(4));
    b.insertText("L");
    CHECK(a.selection() == TextSelection({5, 7}));
    b.setSelection(at(6));
    b.insertText("M");
    CHECK(a.selection() == TextSelection({5, 8}) && a.selectedText() == QStringLiteral("bMc"));
    a.setSelection({8, 5}); // 逆向きの選択
    b.setSelection(at(8));
    b.insertText("R");
    b.setSelection(at(5));
    b.insertText("L");
    CHECK(a.selection() == TextSelection({9, 6}));
    // 選択範囲を含めて消された
    b.setSelection({3, 11});
    b.insertText({});
    CHECK(a.selection() == at(3));

    // Undo は文書で1つ。実行した側のカーソルが、編集した所に移る
    const std::string before = a.buffer().text();
    a.setSelection(at(0));
    a.insertText("A");
    b.setSelection(at(b.buffer().size()));
    b.insertText("B");
    const TextSelection other = b.selection();
    a.undo();
    CHECK(a.buffer().text() == "A" + before);
    CHECK(a.selection() == at(static_cast<TextOffset>(before.size()) + 1));
    a.undo();
    CHECK(a.buffer().text() == before && a.selection() == at(0));
    CHECK(b.selection() == at(other.caret - 2));
    b.redo();
    CHECK(b.buffer().text() == "A" + before && b.selection() == at(1) && a.selection() == at(1));

    // 続けて入力しても、エディタを替えたら別の Undo になる
    a.setSelection(at(0));
    b.setSelection(at(3));
    a.insertText("p", EditKind::Typing);
    b.insertText("q", EditKind::Typing);
    a.insertText("r", EditKind::Typing);
    a.undo();
    CHECK(a.buffer().text(0, 5) == ("pA" + before).substr(0, 4) + "q");

    // 読み取り専用はエディタごと。改行の種類は文書ごと
    a.setReadOnly(true);
    const std::string locked = a.buffer().text();
    a.insertText("x");
    a.undo();
    CHECK(a.buffer().text() == locked && !b.isReadOnly());
    b.setLineEnding(LineEnding::CrLf);
    CHECK(a.lineEnding() == LineEnding::CrLf);
    b.setSelection(at(0));
    b.insertText("\n");
    CHECK(a.buffer().text() == "\r\n" + locked);

    // ファイルの読み込みなどで全体が入れ替わる
    a.setSelection(at(5));
    CHECK(b.buffer().assign("x") == EditResult::Ok);
    CHECK(a.selection().caret <= 1 && b.selection().caret <= 1);
    CHECK(a.lineMap().rowCount() == 1 && b.lineMap().rowCount() == 1);
}

void testScroll(Tester &t)
{
    Plain a;
    a.resize(300, 200);
    a.buffer().assign(lines(300));
    Plain b(a.document());
    b.resize(300, 200);
    a.grab(); // 大きさの変更を届ける
    b.grab();
    const ITextBuffer &text = a.buffer();
    const TextOffset target = text.lineStart(200);
    b.scrollTo(0, b.rowTop(200) + 3);
    const double hidden = b.scrollY() - b.rowTop(200);
    CHECK(b.top() == target && hidden == 3);

    // 上で行が増減しても、見えているテキストは動かない
    a.insertText("1\n2\n3\n");
    CHECK(b.top() == target + 6 && text.lineAt(b.top()) == 203);
    CHECK(b.scrollY() == b.rowTop(203) + hidden);
    a.undo();
    CHECK(b.top() == target && b.scrollY() == b.rowTop(200) + hidden);
    a.setSelection({0, text.lineStart(50)});
    a.insertText({});
    CHECK(text.lineAt(b.top()) == 150 && text.lineText(150) == "line 200");
    a.undo();
    // 下の編集と、見えている所の編集でも動かない
    a.setSelection(at(text.lineStart(250)));
    a.insertText("x\ny\n");
    a.setSelection(at(text.lineStart(203)));
    a.insertText("x\ny\n");
    CHECK(b.top() == target && b.scrollY() == b.rowTop(200) + hidden);
    // まとめた編集
    {
        const EditGroup group(a.history());
        for (std::int64_t line = 100; line >= 0; --line)
            a.history().replace(text.lineStart(line), 0, "// ----\n");
    }
    a.setSelection(at(0));
    CHECK(text.lineText(text.lineAt(b.top())) == "line 200");
    CHECK(b.scrollY() == b.rowTop(301) + hidden);
    a.undo();
    CHECK(b.top() == target);
    // 編集していない側だけが画面に残っても、反映される (カーソルの更新がないとき)
    {
        const EditGroup group(a.history());
        a.history().replace(0, 0, "a\n");
        a.history().replace(0, 0, "b\n");
    }
    CHECK(waitFor([&] { return b.scrollY() == b.rowTop(202) + hidden; }));

    // 折り返しの幅が違っても、それぞれで保つ
    WrapSettings wrap;
    wrap.mode = WrapMode::Characters;
    wrap.characters = 4;
    b.setWrapSettings(wrap);
    CHECK(text.lineAt(b.top()) == 202 && a.lineMap().rowCount() < b.lineMap().rowCount());
    a.setSelection(at(0));
    a.insertText("long long long line\n");
    CHECK(text.lineText(text.lineAt(b.top())) == "line 200");

    // 全置換は広い範囲を一度に置き換えるが、行の位置は保つ
    b.setWrapSettings({});
    b.setSelection(at(text.lineStart(210) + 2));
    const std::int64_t topLine = text.lineAt(b.top());
    const auto replace = [&](const std::string &from, const std::string &to) {
        EditorSearch search(a);
        SearchQuery query;
        query.pattern = from;
        search.setQuery(query);
        bool done = false;
        QObject::connect(&search, &EditorSearch::replaced, [&] { done = true; });
        search.replaceAll(to);
        return waitFor([&] { return done; });
    };
    CHECK(replace("line", "a longer line"));
    CHECK(text.lineAt(b.top()) == topLine);
    CHECK(text.positionAt(b.selection().caret).line == 210);
    a.undo();
    CHECK(text.lineAt(b.top()) == topLine);
    CHECK(b.selection() == at(text.lineStart(210) + 2));
}

void testLifetime(Tester &t)
{
    std::weak_ptr<TextDocument> document;
    {
        auto a = std::make_unique<Plain>();
        a->insertText("abc");
        document = a->document();
        Plain b(a->document());
        b.setSelection(at(1));
        a.reset(); // 編集していた側が先になくなる
        CHECK(b.document()->views().size() == 1);
        CHECK(b.selection() == at(1));
        b.insertText("x");
        CHECK(b.buffer().text() == "axbc" && b.selection() == at(2));
        b.undo();
        b.undo();
        CHECK(b.buffer().text().empty());
        // 変換の途中でなくなっても、残りのエディタで Undo できる
        auto c = std::make_unique<Plain>(b.document());
        ime(*c, QStringLiteral("か"));
        CHECK(b.history().isBatching());
        c.reset();
        CHECK(!b.history().isBatching());
        b.insertText("z");
        b.undo();
        CHECK(b.buffer().text().empty());
        // 編集の通知の中で、ほかのエディタを消す・作る
        auto d = std::make_unique<Plain>(b.document());
        std::unique_ptr<Plain> added;
        QObject::connect(&b, &TextEditorEngine::textChanged, &b, [&] {
            d.reset();
            if (!added)
                added = std::make_unique<Plain>(b.document());
        });
        b.insertText("1\n2");
        CHECK(!d && added && added->lineMap().rowCount() == 2);
        added->insertText("0\n");
        CHECK(b.lineMap().rowCount() == 3 && b.selection() == at(5));
        CHECK(!document.expired());
    }
    CHECK(document.expired());

    // バッファと描画エンジンを指定したもの
    TextEditorEngine a(std::make_unique<EncodedMemoryBuffer>(), std::make_unique<QtTextRenderer>());
    TextEditorEngine b(a.document(), std::make_unique<QtTextRenderer>());
    CHECK(dynamic_cast<EncodedMemoryBuffer *>(&b.buffer()) != nullptr);
}

void testComposition(Tester &t)
{
    Plain a;
    a.resize(300, 200);
    a.insertText("abc\n");
    Plain b(a.document());
    b.resize(300, 200);
    // 変換中の文字は、入力している側だけに出る。確定すると両方に反映する
    const QRectF caret = b.caretRect();
    ime(a, QStringLiteral("かな"));
    CHECK(a.buffer().text() == "abc\n" && b.caretRect() == caret);
    // 変換中に、もう一方で前を編集する
    b.insertText("1\n");
    CHECK(a.selection() == at(6) && a.caretRect().top() > 0);
    ime(a, {}, QStringLiteral("仮名"));
    CHECK(b.buffer().text() == "1\nabc\n仮名");
    CHECK(!b.history().isBatching() && b.selection() == at(2));
}

void testDecorations(Tester &t)
{
    const QColor red(255, 0, 0);
    Markdown a;
    a.resize(400, 300);
    a.insertText("# head\ntext\n");
    CHECK(waitFor([&] { return a.isHighlightComplete(); }));
    Markdown b(a.document());
    b.resize(300, 300);
    CHECK(b.isMarkdownEnabled() && b.rowHeight(0) > b.rowHeight(1));
    // 片方で入れたオブジェクトと装飾が、もう片方にも出る
    QImage image(40, 90, QImage::Format_RGB32);
    image.fill(red);
    a.insertObject(std::make_shared<ImageObject>(image));
    CHECK(b.objects().size() == 1 && b.rowHeight(2) >= 90 && a.rowHeight(2) == b.rowHeight(2));
    const auto countRed = [&](TextEditorEngine &editor) {
        const QImage shot = editor.grab().toImage();
        int count = 0;
        for (int y = 0; y < shot.height(); ++y) {
            for (int x = 0; x < shot.width(); ++x)
                count += shot.pixelColor(x, y) == red;
        }
        return count;
    };
    CHECK(countRed(a) >= 40 * 90 && countRed(a) == countRed(b));
    b.setSelection(at(0));
    b.deleteText(CaretMove::DocumentEnd);
    CHECK(a.objects().empty() && a.lineMap().rowCount() == 1);
    b.undo();
    CHECK(a.objects().size() == 1 && a.rowHeight(2) >= 90);
    // 見出しをやめると、両方の行の高さが変わる
    b.setSelection(at(0));
    b.setHeadingLevel(0);
    CHECK(a.rowHeight(0) == a.rowHeight(1) && b.rowHeight(0) == b.rowHeight(1));
    // 規則は文書で共通。後から加えたエディタで変わらない
    a.setMarkdownEnabled(false);
    CHECK(!b.isMarkdownEnabled());
    const Markdown c(a.document());
    CHECK(!a.isMarkdownEnabled() && !c.isMarkdownEnabled());
    b.setMarkdownEnabled(true);
    CHECK(a.isMarkdownEnabled());

    // 種類の違うエディタでは、表示できるものだけを表示する
    View<StyledTextEditor> styled(a.document());
    Plain plain(a.document());
    for (TextEditorEngine *view : {static_cast<TextEditorEngine *>(&styled),
                                   static_cast<TextEditorEngine *>(&plain)}) {
        view->resize(300, 300);
        CHECK(countRed(*view) == 0);
    }
    CHECK(styled.rowHeight(2) == styled.rowHeight(1));
    CHECK(a.objects().size() == 1);

    // 装飾の少ないエディタの文書に、後から機能の多いものを加える
    View<StyledTextEditor> first;
    first.resize(300, 200);
    first.insertText("abc def");
    TextStyle style;
    style.background = red;
    first.addStyle({0, 3}, style);
    first.setHighlighter(std::make_shared<MarkdownHighlighter>());
    const int before = countRed(first);
    CHECK(before > 0);
    View<CompoundTextEditor> second(first.document());
    second.resize(300, 200);
    CHECK(countRed(first) == before && countRed(second) == before);
    second.setSelection(at(0));
    second.insertText("# ");
    CHECK(second.lineMap().rowCount() == 1 && second.rowHeight(0) > first.rowHeight(0));
    first.clearStyles();
    CHECK(countRed(second) == 0);
}

// 上の方の編集で、残りのすべての行の高さが変わる (コードブロックの始まりで、見出しでなくなる)
void testMarkdownScroll(Tester &t)
{
    std::string text = "start\n";
    for (int i = 0; i < 200; ++i)
        text += (i % 3 == 0 ? "# head " : "text ") + std::to_string(i) + "\n";
    Markdown a;
    a.resize(300, 200);
    a.buffer().assign(text);
    Markdown b(a.document());
    b.resize(300, 200);
    a.grab(); // 大きさの変更を届ける
    b.grab();
    const auto complete = [&] { return a.isHighlightComplete(); };
    CHECK(waitFor(complete));
    b.scrollTo(0, b.rowTop(150) + 3);
    const double height = b.contentHeight();
    const auto kept = [&](std::int64_t line) {
        const std::int64_t row = b.rowAtY(b.scrollY());
        return b.buffer().lineAt(b.top()) == line
            && std::abs(b.scrollY() - b.rowTop(row) - 3) < 0.01;
    };
    a.setSelection(at(0));
    a.insertText("```\n");
    CHECK(waitFor(complete) && b.contentHeight() < height && kept(151));
    a.undo();
    CHECK(waitFor(complete) && b.contentHeight() == height && kept(150));
}

// どのエディタで編集しても、すべてのエディタの折り返しと行の高さが、作り直したものと同じになる
void testRandom(Tester &t)
{
    std::mt19937 random(7);
    auto a = std::make_unique<Markdown>();
    a->insertText("# start\n");
    Markdown b(a->document());
    Markdown c(a->document());
    Plain d(a->document());
    WrapSettings wrap;
    wrap.mode = WrapMode::Characters;
    wrap.characters = 7;
    b.setWrapSettings(wrap);
    wrap.mode = WrapMode::Pixels;
    c.setWrapSettings(wrap);
    d.setWrapSettings(wrap);
    a->resize(300, 200);
    b.resize(200, 150);
    c.resize(150, 250);
    d.resize(180, 100);
    const std::vector<std::string> parts = {"a", "word ", "\n", "\r\n", "\r", "# ", "日本語", "**",
                                            "\n## h\n", "```\n", "long text to wrap around "};
    QImage image(20, 50, QImage::Format_RGB32);
    const auto object = std::make_shared<ImageObject>(image);
    const std::vector<TextEditorEngine *> views = {a.get(), &b, &c, &d};
    bool layouts = true;
    bool selections = true;
    bool texts = true;
    std::vector<std::string> undone;
    for (int i = 0; i < 1500; ++i) {
        TextEditorEngine &view = *views[random() % views.size()];
        const auto size = static_cast<std::uint32_t>(view.buffer().size());
        const auto offset = static_cast<TextOffset>(random() % (size + 1));
        switch (random() % 9) {
        case 0:
            view.undo();
            break;
        case 1:
            view.redo();
            break;
        case 2:
            view.setSelection({offset, offset + static_cast<TextOffset>(random() % 30)});
            view.insertText({});
            break;
        case 3:
            view.scrollTo(0, static_cast<double>(random() % 2000));
            break;
        case 4:
            (random() % 2 ? b : c).insertObject(object);
            break;
        case 5: {
            view.makeCurrent();
            const EditGroup group(view.history());
            for (int k = 0; k < 3; ++k)
                view.history().replace(0, 0, parts[random() % parts.size()]);
            view.setSelection(at(0));
            break;
        }
        default:
            view.setSelection(at(offset));
            view.insertText(parts[random() % parts.size()], EditKind::Typing);
            break;
        }
        for (const TextEditorEngine *each : views) {
            const TextSelection s = each->selection();
            selections = selections && s.anchor >= 0 && s.caret >= 0
                && validPosition(each->buffer(), s.anchor) == s.anchor
                && validPosition(each->buffer(), s.caret) == s.caret;
        }
        if (i % 25 != 0)
            continue;
        QApplication::processEvents();
        texts = texts && waitFor([&] { return b.isHighlightComplete(); });
        const auto check = [&](auto &editor) {
            std::decay_t<decltype(editor)> fresh(editor.document());
            fresh.resize(editor.size());
            fresh.setWrapSettings(editor.wrapSettings());
            editor.grab(); // 大きさの変更を届ける
            fresh.grab();
            layouts = layouts && sameLayout(editor, fresh);
        };
        check(*a);
        check(b);
        check(c);
        check(d);
    }
    CHECK(layouts);
    CHECK(selections);
    CHECK(texts);
}

} // namespace

void testSharedDocument(Tester &t)
{
    testSharing(t);
    testScroll(t);
    testLifetime(t);
    testComposition(t);
    testDecorations(t);
    testMarkdownScroll(t);
    testRandom(t);
}
