// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "tester.h"

#include "common/searchbar.h"

#include <igusado/igusa/buffer/utf8memorybuffer.h>
#include <igusado/igusa/common/textnavigation.h>
#include <igusado/igusa/editor/editorinput.h>
#include <igusado/igusa/editor/texteditorengine.h>

#include <QApplication>
#include <QClipboard>
#include <QFontDatabase>
#include <QImage>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPixmap>
#include <QTextCharFormat>
#include <QVBoxLayout>
#include <QWindow>

using namespace igusado::igusa;

namespace {

void testNavigation(Tester &t)
{
    Utf8MemoryBuffer b;
    const auto stops = [&](std::string text, auto step, TextOffset from) {
        b.assign(std::move(text));
        std::vector<TextOffset> result;
        for (TextOffset at = from;;) {
            const TextOffset next = step(b, at);
            if (next == at)
                return result;
            result.push_back(next);
            at = next;
        }
    };
    using Offsets = std::vector<TextOffset>;
    const std::string mixed = "a\r\nか\xE3\x82\x99👍🏽\r\r\n"; // 1+2+6+8+1+2
    CHECK(stops(mixed, nextPosition, 0) == Offsets({1, 3, 9, 17, 18, 20}));
    CHECK(stops(mixed, previousPosition, 20) == Offsets({18, 17, 9, 3, 1, 0}));
    const std::string words = "foo  bar_1, 漢字かなカナ\n x"; // 3+2+5+1+1+6+6+6
    CHECK(stops(words, nextWord, 0) == Offsets({5, 10, 12, 18, 24, 30, 31, 32, 33}));
    CHECK(stops(words, previousWord, 33) == Offsets({32, 31, 30, 24, 18, 12, 10, 5, 0}));

    // 読む範囲より長い行でも、前後の移動が対応する
    std::string text;
    for (int i = 0; i < 700; ++i)
        text += "日";
    b.assign(text);
    CHECK(nextPosition(b, 300) == 303 && previousPosition(b, 1500) == 1497);

    b.assign("ab cd\n\n漢字");
    CHECK(wordAt(b, 1).start == 0 && wordAt(b, 1).end == 2);
    CHECK(wordAt(b, 5).start == 3 && wordAt(b, 5).end == 5); // 行末は直前の単語
    CHECK(wordAt(b, 6).start == 6 && wordAt(b, 6).end == 6); // 空行
    CHECK(wordAt(b, 13).start == 7 && wordAt(b, 13).end == 13);
    b.assign("日\r\n");
    CHECK(validPosition(b, 2) == 0 && validPosition(b, 4) == 3 && validPosition(b, 99) == 5);
}

// イベントを直接送る
class Driver
{
public:
    explicit Driver(TextEditorEngine &editor) : m_editor(editor) {}

    void key(int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier, const QString &text = {})
    {
        QKeyEvent event(QEvent::KeyPress, key, modifiers, text);
        QApplication::sendEvent(&m_editor, &event);
    }
    // その OS で割り当てられているキー (行頭への移動は、Windows では Home、macOS では Command+←)
    void press(QKeySequence::StandardKey standardKey)
    {
        const QKeyCombination keys = QKeySequence::keyBindings(standardKey).value(0)[0];
        key(keys.key(), keys.keyboardModifiers());
    }
    void type(const QString &text)
    {
        for (const QChar c : text)
            key(0, Qt::NoModifier, QString(c));
    }
    void mouse(QEvent::Type type, QPointF at, Qt::KeyboardModifiers modifiers = Qt::NoModifier,
               quint64 time = 0)
    {
        const bool release = type == QEvent::MouseButtonRelease;
        QMouseEvent event(type, at, m_editor.mapToGlobal(at),
                          type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                          release ? Qt::NoButton : Qt::LeftButton, modifiers);
        event.setTimestamp(time);
        QApplication::sendEvent(&m_editor, &event);
    }
    void click(QPointF at, Qt::KeyboardModifiers modifiers = Qt::NoModifier, quint64 time = 0)
    {
        mouse(QEvent::MouseButtonPress, at, modifiers, time);
        mouse(QEvent::MouseButtonRelease, at, modifiers, time);
    }
    void ime(const QString &preedit, const QString &commit = {},
             const QList<QInputMethodEvent::Attribute> &attributes = {}, int from = 0,
             int length = 0)
    {
        QInputMethodEvent event(preedit, attributes);
        event.setCommitString(commit, from, length);
        QApplication::sendEvent(&m_editor, &event);
    }
    // 位置の座標 (その行の中央の高さ)
    QPointF pointOf(TextOffset offset)
    {
        const TextSelection saved = m_editor.selection();
        m_editor.setSelection({offset, offset});
        const QPointF point = m_editor.caretRect().center();
        m_editor.setSelection(saved);
        return point;
    }

private:
    TextEditorEngine &m_editor;
};

void testKeys(Tester &t)
{
    TextEditorEngine e;
    e.resize(500, 300);
    e.setLineEnding(LineEnding::CrLf);
    Driver d(e);
    const auto text = [&] { return e.buffer().text(); };
    const auto at = [&](TextOffset anchor, TextOffset caret) {
        return e.selection() == TextSelection({anchor, caret});
    };

    d.type(QStringLiteral("ab日"));
    d.key(Qt::Key_Return, Qt::NoModifier, QStringLiteral("\r"));
    d.key(Qt::Key_Tab, Qt::NoModifier, QStringLiteral("\t"));
    d.type(QStringLiteral("cd"));
    CHECK(text() == "ab日\r\n\tcd");
#ifdef Q_OS_MACOS
    d.key(Qt::Key_A, Qt::AltModifier, QStringLiteral("å")); // Option は文字入力に使う
    CHECK(text() == "ab日\r\n\tcdå");
    d.key(Qt::Key_Backspace);
#else
    d.key(Qt::Key_A, Qt::AltModifier, QStringLiteral("a")); // 文字入力ではない
#endif
    CHECK(text() == "ab日\r\n\tcd");

    d.press(QKeySequence::MoveToStartOfLine);
    CHECK(at(7, 7));
    d.key(Qt::Key_Left);
    CHECK(at(5, 5)); // CRLF をまとめて越える
    d.key(Qt::Key_Backspace);
    CHECK(text() == "ab\r\n\tcd");
    d.key(Qt::Key_Delete);
    CHECK(text() == "ab\tcd");
    d.key(Qt::Key_Z, Qt::ControlModifier);
    CHECK(text() == "ab\r\n\tcd" && at(2, 2));
    d.key(Qt::Key_Z, Qt::ControlModifier);
    CHECK(text() == "ab日\r\n\tcd");
    d.press(QKeySequence::Redo);
    CHECK(text() == "ab\r\n\tcd");

    // 選択して入力すると置き換わり、1回で戻る
    d.press(QKeySequence::MoveToStartOfDocument);
    d.key(Qt::Key_Right, Qt::ShiftModifier);
    d.press(QKeySequence::SelectEndOfLine);
    CHECK(at(0, 2));
    d.type(QStringLiteral("xyz"));
    CHECK(text() == "xyz\r\n\tcd");
    d.key(Qt::Key_Z, Qt::ControlModifier);
    CHECK(text() == "ab\r\n\tcd" && at(0, 2));
    d.key(Qt::Key_Right);
    CHECK(at(2, 2)); // 選択の端に移るだけ
    d.key(Qt::Key_A, Qt::ControlModifier);
    CHECK(at(0, e.buffer().size()));
    CHECK(e.selectedText() == QStringLiteral("ab\n\tcd"));

    // 単語の削除
    e.buffer().assign("foo bar baz");
    e.setSelection({7, 7});
    d.press(QKeySequence::DeleteStartOfWord);
    CHECK(text() == "foo  baz");
    d.press(QKeySequence::DeleteEndOfWord);
    CHECK(text() == "foo baz");

    // 上下の移動は、短い行を通っても横の位置を保つ
    e.buffer().assign("abcdef\nx\nabcdef");
    e.setSelection({4, 4});
    d.key(Qt::Key_Down);
    CHECK(at(8, 8));
    d.key(Qt::Key_Down);
    CHECK(at(13, 13));
    d.key(Qt::Key_Down);
    CHECK(at(15, 15)); // 最後の行より下は末尾
    d.key(Qt::Key_Up, Qt::ShiftModifier);
    d.key(Qt::Key_Up);
    d.key(Qt::Key_Up);
    CHECK(e.selection().caret == 0);

    // ページ移動とカーソルの追従
    std::string lines;
    for (int i = 0; i < 500; ++i)
        lines += "line\n";
    e.buffer().assign(lines);
    d.key(Qt::Key_PageDown);
    d.key(Qt::Key_PageDown);
    CHECK(e.scrollY() > 0 && e.selection().caret > 0);
    CHECK(e.textRect().intersects(e.caretRect()));
    d.press(QKeySequence::MoveToEndOfDocument);
    CHECK(at(2500, 2500) && e.textRect().contains(e.caretRect().center()));
    e.scrollTo(0, 0);
    d.type(QStringLiteral("z")); // 画面の外で入力したら、そこまで戻る
    CHECK(e.textRect().contains(e.caretRect().center()));
    e.insertText(std::string(300, 'w'));
    CHECK(e.scrollX() > 0 && e.textRect().contains(e.caretRect().center()));
    d.press(QKeySequence::MoveToStartOfLine);
    CHECK(e.scrollX() == 0);

    // 読み取り専用
    const std::string before = text();
    e.setReadOnly(true);
    d.type(QStringLiteral("q"));
    d.key(Qt::Key_Backspace);
    d.key(Qt::Key_Z, Qt::ControlModifier);
    d.ime(QStringLiteral("あ"));
    d.ime({}, QStringLiteral("あ"));
    CHECK(text() == before);
    e.setReadOnly(false);

    // 貼り付けるテキストの改行は、設定した種類にそろう
    e.buffer().assign("");
    e.insertText("a\nb\r\nc\rd");
    CHECK(text() == "a\r\nb\r\nc\r\nd");

    // 利用者のクリップボードを書き換えないように、offscreen のときだけ試す
    if (QGuiApplication::platformName() == QStringLiteral("offscreen")) {
        e.setSelection({0, 4});
        d.key(Qt::Key_X, Qt::ControlModifier);
        CHECK(QGuiApplication::clipboard()->text() == QStringLiteral("a\nb"));
        CHECK(text() == "\r\nc\r\nd");
        d.key(Qt::Key_V, Qt::ControlModifier);
        d.key(Qt::Key_V, Qt::ControlModifier);
        CHECK(text() == "a\r\nba\r\nb\r\nc\r\nd");
        t.result.log += "clipboard tested\n";
    }
}

// タブキーで、タブ文字か、次のタブ位置までの空白を入力する
void testTabKey(Tester &t)
{
    TextEditorEngine e;
    e.resize(500, 300);
    Driver d(e);
    RenderOptions options = e.renderOptions();
    // 桁数で確かめるので、等幅のフォントを使う。MS Gothic の全角は、半角2つ分の幅。
    // macOS の offscreen では、FixedFont が等幅にならないので、Menlo を使う
    options.font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    for (const QString &family : {QStringLiteral("MS Gothic"), QStringLiteral("Menlo")}) {
        if (QFontDatabase::hasFamily(family)) {
            options.font = QFont(family, 12);
            break;
        }
    }
    options.tabColumns = 4;
    e.setRenderOptions(options);
    const auto tabAt = [&](const std::string &text, TextSelection selection) {
        e.buffer().assign(text);
        e.setSelection(selection);
        d.key(Qt::Key_Tab, Qt::NoModifier, QStringLiteral("\t"));
        return e.buffer().text();
    };
    CHECK(!e.isTabExpanded() && tabAt("ab", {1, 1}) == "a\tb");
    e.setTabExpanded(true);
    CHECK(tabAt("", {0, 0}) == "    ");
    CHECK(tabAt("ab", {1, 1}) == "a   b");
    CHECK(tabAt("abc", {3, 3}) == "abc ");
    CHECK(tabAt("abcd", {4, 4}) == "abcd    ");
    CHECK(tabAt("x\n\ta", {4, 4}) == "x\n\ta   ");
    if (QFontInfo(options.font).family().contains(QStringLiteral("Gothic")))
        CHECK(tabAt("あ", {3, 3}) == "あ  ");
    // 選択範囲は置き換え、1回で元に戻る
    CHECK(tabAt("abcdef", {5, 1}) == "a   f");
    CHECK(e.selection() == TextSelection({4, 4}));
    e.undo();
    CHECK(e.buffer().text() == "abcdef");
    options.tabColumns = 8;
    e.setRenderOptions(options);
    CHECK(tabAt("ab", {2, 2}) == "ab      ");
    // 折り返しても、改行からの位置で数える
    WrapSettings wrap;
    wrap.mode = WrapMode::Characters;
    wrap.characters = 5;
    e.setWrapSettings(wrap);
    CHECK(tabAt("abcdefg", {7, 7}) == "abcdefg ");
    e.setReadOnly(true);
    CHECK(tabAt("ab", {2, 2}) == "ab");
}

// 改行したときに、行頭の空白とタブを引き継ぐ
void testAutoIndent(Tester &t)
{
    TextEditorEngine e;
    e.resize(500, 300);
    e.setLineEnding(LineEnding::Lf);
    Driver d(e);
    const auto enterAt = [&](const std::string &text, TextSelection selection) {
        e.buffer().assign(text);
        e.setSelection(selection);
        d.key(Qt::Key_Return, Qt::NoModifier, QStringLiteral("\r"));
        return e.buffer().text();
    };
    CHECK(!e.isAutoIndent() && enterAt("  ab", {4, 4}) == "  ab\n");
    e.setAutoIndent(true);
    CHECK(enterAt("ab", {2, 2}) == "ab\n");
    CHECK(enterAt("  ab", {4, 4}) == "  ab\n  ");
    CHECK(e.selection() == TextSelection({7, 7}));
    CHECK(enterAt("x\n\t ab cd", {7, 7}) == "x\n\t ab \n\t cd");
    CHECK(enterAt("\t \tab", {4, 4}) == "\t \ta\n\t \tb");
    CHECK(enterAt("  a  b", {5, 5}) == "  a  \n  b"); // 行の途中の空白は含めない
    CHECK(enterAt("\xE3\x80\x80 ab", {6, 6}) == "\xE3\x80\x80 ab\n"); // 全角空白は対象外
    // 行頭の空白の途中では、カーソルの前の分だけ。全体の字下げは変わらない
    CHECK(enterAt("    ab", {2, 2}) == "  \n    ab");
    CHECK(enterAt("    ab", {0, 0}) == "\n    ab");
    CHECK(enterAt("   ", {3, 3}) == "   \n   ");
    // 選択範囲は置き換え、始まりの行の字下げを使う。1回で元に戻る
    CHECK(enterAt("  ab\n\tcd", {7, 3}) == "  a\n  d");
    e.undo();
    CHECK(e.buffer().text() == "  ab\n\tcd");
    // 改行の種類が違っても、続けて入力しても同じ
    e.setLineEnding(LineEnding::CrLf);
    CHECK(enterAt("\tab", {3, 3}) == "\tab\r\n\t");
    d.type(QStringLiteral("c"));
    d.key(Qt::Key_Return, Qt::NoModifier, QStringLiteral("\r"));
    CHECK(e.buffer().text() == "\tab\r\n\tc\r\n\t");
    e.setReadOnly(true);
    CHECK(enterAt("  ab", {4, 4}) == "  ab");
}

// 選択した行の字下げを、まとめて増減する
void testIndent(Tester &t)
{
    TextEditorEngine e;
    e.resize(500, 300);
    Driver d(e);
    const auto set = [&](const std::string &text, TextSelection selection) {
        e.buffer().assign(text);
        e.setSelection(selection);
    };
    const auto is = [&](const std::string &text, TextSelection selection) {
        return e.buffer().text() == text && e.selection() == selection;
    };
    const auto tab = [&] { d.key(Qt::Key_Tab, Qt::NoModifier, QStringLiteral("\t")); };
    const auto backtab = [&] { d.key(Qt::Key_Backtab, Qt::ShiftModifier); };

    // 改行を含む選択範囲では、キーで字下げする。空の行はそのまま
    const std::string text = "ab\r\n\r\n  cd\nef\n";
    set(text, {1, 9});
    tab();
    CHECK(is("\tab\r\n\r\n\t  cd\nef\n", {2, 11}));
    tab();
    CHECK(is("\t\tab\r\n\r\n\t\t  cd\nef\n", {3, 13}));
    backtab();
    backtab();
    CHECK(is(text, {1, 9}));
    backtab();
    CHECK(is("ab\r\n\r\ncd\nef\n", {1, 7}));
    for (int i = 0; i < 5; ++i)
        e.undo(); // 1回の操作が1回で戻る
    CHECK(is(text, {1, 9}));
    // 行頭からの選択は行頭からのまま。行頭で終わる選択は、その行を含まない。向きも保つ
    set("ab\ncd\nef", {6, 0});
    tab();
    CHECK(is("\tab\n\tcd\nef", {8, 0}));
    d.key(Qt::Key_Tab, Qt::ShiftModifier);
    CHECK(is("ab\ncd\nef", {6, 0}));
    set("ab\ncd", {2, 3});
    tab();
    CHECK(is("\tab\ncd", {3, 4}));

    // 改行を含まなければ、キーは今までどおり。関数 (メニュー) では、その行に働く
    set("abc\nd", {1, 2});
    backtab();
    CHECK(is("abc\nd", {1, 2}));
    tab();
    CHECK(is("a\tc\nd", {2, 2}));
    set("abc\nd", {1, 2});
    e.indent();
    CHECK(is("\tabc\nd", {2, 3}));
    e.unindent();
    CHECK(is("abc\nd", {1, 2}));
    e.unindent();
    CHECK(is("abc\nd", {1, 2}));
    set("", {0, 0});
    e.indent();
    CHECK(is("\t", {1, 1}));
    e.unindent();
    CHECK(is("", {0, 0}));

    // タブ文字での字下げを減らすときは、空白でもよい
    RenderOptions options = e.renderOptions();
    options.tabColumns = 4;
    e.setRenderOptions(options);
    set("     a\n  b\n\tc\n  \td\n    \te", {0, 25});
    backtab();
    CHECK(e.buffer().text() == " a\nb\nc\nd\n\te");

    // 空白での字下げは、行ごとに次か前のタブ位置にそろえる
    e.setTabExpanded(true);
    set("a\n b\n  c\n    d\n     e\n\n\tf\n \tg\n\t h", {0, 35});
    tab();
    CHECK(e.buffer().text()
          == "    a\n    b\n    c\n        d\n        e\n\n\t    f\n \t    g\n\t    h");
    backtab();
    CHECK(e.buffer().text() == "a\nb\nc\n    d\n    e\n\n\tf\n \tg\n\th");
    set("a\n b\n    c\n     d\n       e\n        f", {0, 38});
    backtab();
    CHECK(e.buffer().text() == "a\nb\nc\n    d\n    e\n    f");
    // タブ文字に当たったら、それを消して終わる
    set("\ta\n  \tb\n\t  c\n    \td\n \t\te", {0, 25});
    backtab();
    CHECK(e.buffer().text() == "a\n  b\n\tc\n    d\n \te");
    // カーソルと選択範囲は、同じ文字を指したまま
    set("  ab", {3, 3});
    e.indent();
    CHECK(is("    ab", {5, 5}));
    e.unindent();
    CHECK(is("ab", {1, 1}));
    set("  ab", {2, 2});
    e.indent();
    CHECK(is("    ab", {4, 4}));
    set("      ab", {5, 5}); // 消える部分の中
    e.unindent();
    CHECK(is("    ab", {4, 4}));
    set("      ab", {1, 1});
    e.unindent();
    CHECK(is("    ab", {1, 1}));
    set("  ab\n cd", {3, 7});
    tab();
    CHECK(is("    ab\n    cd", {5, 12}));
    e.undo();
    CHECK(is("  ab\n cd", {3, 7}));
    e.setReadOnly(true);
    set("a\nb", {0, 3});

    e.indent();
    CHECK(is("a\nb", {0, 3}));
}

void testWrappedCaret(Tester &t)
{
    TextEditorEngine e;
    e.resize(500, 300);
    WrapSettings wrap;
    wrap.mode = WrapMode::Characters;
    wrap.characters = 4;
    wrap.wordWrap = false;
    e.setWrapSettings(wrap);
    e.buffer().assign("abcdefgh");
    Driver d(e);
    // 折り返しの位置では、End は前の行の末尾、Home は後ろの行の先頭に表示する
    d.press(QKeySequence::MoveToEndOfLine);
    CHECK(e.selection().caret == 4);
    const QRectF end = e.caretRect();
    d.press(QKeySequence::MoveToEndOfLine);
    CHECK(e.selection().caret == 4);
    d.key(Qt::Key_Right);
    d.press(QKeySequence::MoveToStartOfLine);
    CHECK(e.selection().caret == 4);
    const QRectF start = e.caretRect();
    CHECK(start.top() > end.top() && start.left() < end.left());
    d.click(end.center() + QPointF(20, 0));
    CHECK(e.selection().caret == 4 && e.caretRect() == end);
}

void testMouse(Tester &t)
{
    TextEditorEngine e;
    e.resize(500, 300);
    e.buffer().assign("foo 漢字 bar\nsecond line\nthird");
    Driver d(e);
    const auto at = [&](TextOffset anchor, TextOffset caret) {
        return e.selection() == TextSelection({anchor, caret});
    };
    for (const TextOffset offset : {0, 4, 7, 14, 15, 26, 27, 32}) {
        d.click(d.pointOf(offset));
        CHECK(at(offset, offset));
    }
    d.click(d.pointOf(4));
    d.click(d.pointOf(20), Qt::ShiftModifier);
    CHECK(at(4, 20));

    // ドラッグ
    d.mouse(QEvent::MouseButtonPress, d.pointOf(20));
    d.mouse(QEvent::MouseMove, d.pointOf(2));
    CHECK(at(20, 2));
    d.mouse(QEvent::MouseButtonRelease, d.pointOf(2));
    d.mouse(QEvent::MouseMove, d.pointOf(10));
    CHECK(at(20, 2));

    // ダブルクリックは単語単位、トリプルクリックは行単位
    const QPointF kanji = d.pointOf(7);
    d.click(kanji, Qt::NoModifier, 1000);
    d.mouse(QEvent::MouseButtonDblClick, kanji, Qt::NoModifier, 1100);
    CHECK(at(4, 10));
    d.mouse(QEvent::MouseMove, d.pointOf(1));
    CHECK(at(10, 0));
    d.mouse(QEvent::MouseMove, d.pointOf(12));
    CHECK(at(4, 14));
    d.mouse(QEvent::MouseButtonRelease, kanji, Qt::NoModifier, 1150);
    d.click(kanji, Qt::NoModifier, 1200);
    CHECK(at(0, 15));
    d.click(kanji, Qt::NoModifier, 9000);
    CHECK(at(7, 7));
    // 行番号のクリックは行を選ぶ
    d.click(QPointF(5, d.pointOf(20).y()));
    CHECK(at(15, 27));
}

// 行番号の欄のクリックとドラッグ
void testLineNumberMouse(Tester &t)
{
    TextEditorEngine e;
    e.resize(300, 300);
    e.buffer().assign("aa\nbb\ncc\ndd\nee\nff"); // 1行は3バイト
    Driver d(e);
    const auto at = [&](TextOffset anchor, TextOffset caret) {
        return e.selection() == TextSelection({anchor, caret});
    };
    const double height = d.pointOf(3).y() - d.pointOf(0).y();
    const auto number = [&](int line) { return QPointF(5, d.pointOf(0).y() + line * height); };
    d.click(number(1));
    CHECK(at(3, 6));
    d.click(number(5)); // 最後の行
    CHECK(at(15, 17));
    // 続けてクリックしても、単語の選択にならない
    d.click(number(1), Qt::NoModifier, 1000);
    d.mouse(QEvent::MouseButtonDblClick, number(1), Qt::NoModifier, 1100);
    d.mouse(QEvent::MouseButtonRelease, number(1), Qt::NoModifier, 1150);
    CHECK(at(3, 6));

    // Shift を押すと、カーソルのある行から
    e.setSelection({7, 7});
    d.click(number(4), Qt::ShiftModifier);
    CHECK(at(6, 15));
    e.setSelection({7, 7});
    d.click(number(0), Qt::ShiftModifier);
    CHECK(at(9, 0));
    e.setSelection({7, 7});
    d.click(number(2), Qt::ShiftModifier);
    CHECK(at(6, 9));
    // 選択範囲があれば、クリックした行から一番遠い行から
    for (const TextSelection s : {TextSelection{4, 10}, TextSelection{10, 4}}) { // 1〜3行目
        e.setSelection(s);
        d.click(number(5), Qt::ShiftModifier);
        CHECK(at(3, 17));
        e.setSelection(s);
        d.click(number(0), Qt::ShiftModifier);
        CHECK(at(12, 0));
        e.setSelection(s);
        d.click(number(2), Qt::ShiftModifier); // 同じ距離なら、選択を始めた側から
        CHECK(s.anchor < s.caret ? at(3, 9) : at(12, 6));
    }
    e.setSelection({0, 13}); // 0〜4行目の中
    d.click(number(1), Qt::ShiftModifier);
    CHECK(at(15, 3));
    // 行頭で終わる選択範囲は、その行を含まない
    d.click(number(2));
    d.click(number(1), Qt::ShiftModifier);
    CHECK(at(9, 3));
    d.click(number(4), Qt::ShiftModifier);
    CHECK(at(3, 15));

    // ドラッグ。欄の中でもすぐに反映する
    d.mouse(QEvent::MouseButtonPress, number(2));
    d.mouse(QEvent::MouseMove, number(4));
    CHECK(at(6, 15));
    d.mouse(QEvent::MouseMove, number(1));
    CHECK(at(9, 3));
    d.mouse(QEvent::MouseMove, number(3) + QPointF(100, 0)); // テキストの上でも行単位
    CHECK(at(6, 12));
    d.mouse(QEvent::MouseButtonRelease, number(3));
    d.mouse(QEvent::MouseMove, number(5));
    CHECK(at(6, 12));

    // 折り返した行は、どの表示行の横でも行全体
    WrapSettings wrap;
    wrap.mode = WrapMode::Characters;
    wrap.characters = 4;
    e.setWrapSettings(wrap);
    e.buffer().assign("aa\nbbbbbbbbbb\ncc");
    d.click(number(2));
    CHECK(at(3, 14));
    d.click(number(4), Qt::ShiftModifier);
    CHECK(at(3, 16));
}

void testInputMethod(Tester &t)
{
    TextEditorEngine e;
    e.resize(300, 200);
    RenderOptions options = e.renderOptions();
    options.textColor = Qt::black;
    options.backgroundColor = Qt::white;
    e.setRenderOptions(options);
    Driver d(e);
    const auto text = [&] { return e.buffer().text(); };
    const auto grab = [&](const char *name) {
        const QImage image = e.grab().toImage().convertToFormat(QImage::Format_RGB32);
        const QString directory = qEnvironmentVariable("IGUSA_TEST_IMAGE_DIR");
        if (!directory.isEmpty())
            image.save(directory + QLatin1Char('/') + QLatin1String(name) + QLatin1String(".png"));
        return image;
    };

    // 変換中はバッファが変わらず、確定すると1回で戻せる
    e.buffer().assign("前後\n次の行");
    e.history().markSaved();
    e.setSelection({3, 3});
    const QImage before = grab("ime_before");
    const double x = e.caretRect().left();
    QTextCharFormat target;
    target.setBackground(QColor(0, 200, 0));
    d.ime(QStringLiteral("にほんご"), {},
          {{QInputMethodEvent::Cursor, 2, 1, {}},
           {QInputMethodEvent::TextFormat, 0, 2, QVariant(target)}});
    CHECK(text() == "前後\n次の行" && !e.history().isModified() && !e.history().canUndo());
    CHECK(e.caretRect().left() > x);
    CHECK(e.inputMethodQuery(Qt::ImCursorRectangle).toRectF() == e.caretRect());
    const QImage composing = grab("ime");
    CHECK(composing != before);
    int targetPixels = 0;
    for (int y = 0; y < composing.height(); ++y) {
        for (int i = 0; i < composing.width(); ++i)
            targetPixels += composing.pixelColor(i, y) == QColor(0, 200, 0);
    }
    CHECK(targetPixels > 50);
    d.ime({}, QStringLiteral("日本語"));
    CHECK(text() == "前日本語後\n次の行" && e.selection().caret == 12);
    d.key(Qt::Key_Z, Qt::ControlModifier);
    CHECK(text() == "前後\n次の行" && !e.history().canUndo());

    // 取り消すと元のまま。選択範囲も戻る
    d.ime(QStringLiteral("あ"));
    d.ime({});
    CHECK(text() == "前後\n次の行");
    e.setSelection({0, 3});
    d.ime(QStringLiteral("あ"));
    CHECK(text() == "後\n次の行");
    d.ime({});
    CHECK(text() == "前後\n次の行" && e.selection() == TextSelection({0, 3}));
    CHECK(!e.history().isModified());
    // 選択範囲の置き換えも1回で戻る
    d.ime(QStringLiteral("あ"));
    d.ime({}, QStringLiteral("亜"));
    CHECK(text() == "亜後\n次の行");
    d.key(Qt::Key_Z, Qt::ControlModifier);
    CHECK(text() == "前後\n次の行" && e.selection() == TextSelection({0, 3}));

    // 確定と同時に次の変換が始まる場合
    e.setSelection({0, 0});
    d.ime(QStringLiteral("か"));
    d.ime(QStringLiteral("き"), QStringLiteral("火"));
    CHECK(text() == "火前後\n次の行");
    d.ime({}, QStringLiteral("木"));
    CHECK(text() == "火木前後\n次の行");

    // 前後のテキストと、その置き換え (位置は UTF-16)
    e.buffer().assign("x\na😀b");
    e.setSelection({7, 7});
    CHECK(e.inputMethodQuery(Qt::ImSurroundingText).toString() == QStringLiteral("a😀b"));
    CHECK(e.inputMethodQuery(Qt::ImCursorPosition).toInt() == 3);
    d.ime({}, QStringLiteral("Z"), {}, -2, 2);
    CHECK(text() == "x\naZb");

    // 折り返しがあると、変換中の文字も折り返して後の行を下げる
    WrapSettings wrap;
    wrap.mode = WrapMode::Pixels;
    e.setWrapSettings(wrap);
    e.buffer().assign("先頭の行\n次の行");
    e.setSelection({12, 12});
    const double top = e.caretRect().top();
    d.ime(QStringLiteral("とてもながいへんかんちゅうのもじれつをにゅうりょくしているところです"));
    CHECK(e.caretRect().top() > top);
    CHECK(e.textRect().contains(e.caretRect().center()));
    grab("ime_wrapped");
    d.ime({});
    CHECK(e.caretRect().top() == top);

    // 最後の行でも、変換中の文字が見える位置までスクロールする
    std::string lines;
    for (int i = 0; i < 50; ++i)
        lines += "line\n";
    e.buffer().assign(lines);
    e.setSelection({250, 250});
    d.ime(QStringLiteral("とてもながいへんかんちゅうのもじれつをにゅうりょくしているところです"));
    CHECK(e.textRect().contains(e.caretRect().center()));
    d.ime({});
}

// 破棄されるダイアログの「フォーカスなし」の通知で、IME が無効のままにならない
void testStaleFocusNotice(Tester &t)
{
    // ウィンドウを表示するので、offscreen のときだけ試す
    if (QGuiApplication::platformName() != QStringLiteral("offscreen"))
        return;
    struct Counter : QObject
    {
        int count = 0;
        bool eventFilter(QObject *, QEvent *event) override
        {
            if (event->type() == QEvent::InputMethodQuery
                && (static_cast<QInputMethodQueryEvent *>(event)->queries() & Qt::ImEnabled)) {
                ++count;
            }
            return false;
        }
    } counter;
    QWidget window;
    auto *layout = new QVBoxLayout(&window);
    auto *editor = new TextEditorEngine;
    layout->addWidget(editor);
    auto *bar = new SearchBar(*editor, &window);
    layout->addWidget(bar);
    window.show();
    window.activateWindow();
    QList<QWidget *> targets{editor};
    for (QLineEdit *edit : bar->findChildren<QLineEdit *>())
        targets.append(edit);
    CHECK(targets.size() == 3);
    for (QWidget *target : std::as_const(targets)) {
        target->setFocus();
        QCoreApplication::processEvents();
        CHECK(QGuiApplication::focusObject() == target);
        counter.count = 0;
        target->installEventFilter(&counter);
        emit window.windowHandle()->focusObjectChanged(nullptr);
        CHECK(counter.count > 0); // IME を使えるか、Qt が問い合わせ直している
        target->removeEventFilter(&counter);
    }
}

} // namespace

void testInput(Tester &t)
{
    testNavigation(t);
    testKeys(t);
    testTabKey(t);
    testAutoIndent(t);
    testIndent(t);
    testWrappedCaret(t);
    testMouse(t);
    testLineNumberMouse(t);
    testInputMethod(t);
    testStaleFocusNotice(t);
}
