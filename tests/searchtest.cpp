// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "tester.h"

#include "common/searchbar.h"

#include <igusado/igusa/buffer/utf8memorybuffer.h>
#include <igusado/igusa/editor/editorsearch.h>
#include <igusado/igusa/editor/texteditorengine.h>
#include <igusado/igusa/search/regextextsearch.h>

#include <QCheckBox>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPixmap>
#include <QPushButton>
#include <QVBoxLayout>
#include <QThread>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <random>
#include <thread>

using namespace igusado::igusa;

namespace {

using Pairs = std::vector<std::pair<TextOffset, std::int64_t>>;

Pairs pairsOf(const SearchResult &result)
{
    Pairs pairs;
    for (const SearchMatch &match : result.matches)
        pairs.emplace_back(match.offset, match.length);
    return pairs;
}

SearchQuery plain(std::string pattern)
{
    SearchQuery query;
    query.pattern = std::move(pattern);
    return query;
}

SearchQuery regex(std::string pattern, bool multiline = false)
{
    SearchQuery query = plain(std::move(pattern));
    query.regex = true;
    query.multiline = multiline;
    return query;
}

void testRules(Tester &t)
{
    const RegexTextSearch search;
    Utf8MemoryBuffer b;
    const auto all = [&](const SearchQuery &query) {
        const SearchResult result = search.findAll(b, query, {0, b.size()}, {});
        CHECK(result.status == SearchStatus::Ok);
        return pairsOf(result);
    };

    b.assign("Foo foo 日本foo\r\nfood a.b axb");
    CHECK(all(plain("foo")) == Pairs({{0, 3}, {4, 3}, {14, 3}, {19, 3}}));
    SearchQuery query = plain("foo");
    query.caseSensitive = true;
    CHECK(all(query) == Pairs({{4, 3}, {14, 3}, {19, 3}}));
    query.wholeWord = true;
    CHECK(all(query) == Pairs({{4, 3}}));
    CHECK(all(plain("a.b")) == Pairs({{24, 3}})); // 記号はそのまま
    CHECK(all(regex("a.b")) == Pairs({{24, 3}, {28, 3}}));
    CHECK(all(plain("日本")) == Pairs({{8, 6}}));
    CHECK(all(plain("")).empty() && all(plain("zzz")).empty());

    // 行単位の検索は改行をまたがず、複数行の検索はまたぐ
    b.assign("a1\r\nb2\rc3\nd4");
    CHECK(all(regex("\\d$")) == Pairs({{1, 1}, {5, 1}, {8, 1}, {11, 1}}));
    CHECK(all(regex("^\\w", true)) == Pairs({{0, 1}, {4, 1}, {7, 1}, {10, 1}}));
    CHECK(all(regex("\\d$", true)) == Pairs({{1, 1}, {5, 1}, {8, 1}, {11, 1}}));
    CHECK(all(regex("1\\s+b")).empty());
    CHECK(all(regex("1\\s+b", true)) == Pairs({{1, 4}}));
    CHECK(all(regex("[^x]+")) == Pairs({{0, 2}, {4, 2}, {7, 2}, {10, 2}}));
    CHECK(all(plain("1\nb")) == Pairs({{1, 4}})); // 改行の種類が違っても一致する
    CHECK(all(plain("2\nc")) == Pairs({{5, 3}}));

    // 空の一致
    b.assign("ab\n\n😀");
    CHECK(all(regex("^")) == Pairs({{0, 0}, {3, 0}, {4, 0}}));
    CHECK(all(regex("$")) == Pairs({{2, 0}, {3, 0}, {8, 0}}));
    CHECK(all(regex("x*")) == Pairs({{0, 0}, {1, 0}, {2, 0}, {3, 0}, {4, 0}, {8, 0}}));

    // 範囲。前後の文脈は見るが、範囲の外には一致しない
    b.assign("aaaa\nab\nab");
    const auto within = [&](const SearchQuery &q, TextRange range) {
        return pairsOf(search.findAll(b, q, range, {}));
    };
    CHECK(within(regex("a+"), {1, 3}) == Pairs({{1, 2}}));
    CHECK(within(regex("^a"), {1, 6}) == Pairs({{5, 1}}));
    CHECK(within(regex("^"), {0, 8}) == Pairs({{0, 0}, {5, 0}})); // 改行の直後で終わる範囲
    CHECK(within(regex("^", true), {5, 10}) == Pairs({{5, 0}, {8, 0}}));

    // 前後の検索
    b.assign("x1 x2\nx3");
    const auto next = [&](TextOffset from, bool wrap) {
        return search.findNext(b, plain("x"), from, wrap, {});
    };
    const auto previous = [&](TextOffset from, bool wrap) {
        return search.findPrevious(b, plain("x"), from, wrap, {});
    };
    CHECK(pairsOf(next(0, false)) == Pairs({{0, 1}}) && pairsOf(next(1, false)) == Pairs({{3, 1}}));
    CHECK(next(7, false).matches.empty());
    CHECK(pairsOf(next(7, true)) == Pairs({{0, 1}}) && next(7, true).wrapped);
    CHECK(pairsOf(previous(6, false)) == Pairs({{3, 1}}) && !previous(6, false).wrapped);
    CHECK(previous(0, false).matches.empty());
    CHECK(pairsOf(previous(0, true)) == Pairs({{6, 1}}) && previous(0, true).wrapped);
    CHECK(!next(0, true).wrapped);

    // 件数の上限、誤ったパターン
    query = plain("x");
    query.maxMatches = 2;
    const SearchResult limited = search.findAll(b, query, {0, b.size()}, {});
    CHECK(limited.matches.size() == 2 && limited.truncated);
    query.maxMatches = 3;
    CHECK(!search.findAll(b, query, {0, b.size()}, {}).truncated);
    const SearchResult invalid = search.findAll(b, regex("(a"), {0, b.size()}, {});
    CHECK(invalid.status == SearchStatus::InvalidPattern && !invalid.error.empty());
}

void testReplacementText(Tester &t)
{
    const RegexTextSearch search;
    Utf8MemoryBuffer b;
    b.assign("key=値");
    const auto expand = [&](std::string replacement, bool isRegex = true) {
        SearchQuery query = isRegex ? regex("(?<name>\\w+)=(\\w+)") : plain("key=");
        query.replacement = std::move(replacement);
        const SearchResult result = search.findAll(b, query, {0, b.size()}, {});
        return result.matches.empty() ? "(none)" : result.matches.front().replacement;
    };
    CHECK(expand("$2=$1") == "値=key");
    CHECK(expand("\\2:${name}:${1}") == "値:key:key");
    CHECK(expand("[$&][$0]") == "[key=値][key=値]");
    CHECK(expand("$10") == "key0"); // 10番のグループはないので $1 と 0
    CHECK(expand("$$1 \\$1 \\\\") == "$1 $1 \\");
    CHECK(expand("a\\nb\\tc") == "a\nb\tc");
    CHECK(expand("$9 ${none} $x \\q $") == "$9 ${none} $x \\q $");
    CHECK(expand("$1\\n", false) == "$1\\n"); // 通常の検索では、そのまま
}

// 複数のブロックにまたがるテキストで、単純な検索の結果と比べる
void testLargeText(Tester &t)
{
    std::mt19937 random(11);
    const std::vector<std::string> parts = {"ab", "a", "b", "\n", "\r\n", "\r", "日", "😀", "xyzzy "};
    std::string text;
    while (text.size() < 300000)
        text += parts[random() % parts.size()];
    Utf8MemoryBuffer b;
    b.assign(text);
    Pairs expected;
    for (std::size_t at = text.find("ab"); at != std::string::npos; at = text.find("ab", at + 2))
        expected.emplace_back(static_cast<TextOffset>(at), 2);

    const RegexTextSearch search;
    for (const SearchQuery &query : {plain("ab"), regex("ab"), regex("ab", true)}) {
        CHECK(pairsOf(search.findAll(b, query, {0, b.size()}, {})) == expected);
        bool ok = true;
        const int count = query.multiline ? 5 : 100;
        for (int i = 0; i < count; ++i) {
            const auto from = static_cast<TextOffset>(random() % text.size());
            const TextOffset at = validPosition(b, from);
            const auto after = std::lower_bound(expected.begin(), expected.end(),
                                                std::make_pair(at, std::int64_t(0)));
            const Pairs next = after == expected.end() ? Pairs() : Pairs({*after});
            const Pairs previous = after == expected.begin() ? Pairs() : Pairs({*(after - 1)});
            ok = ok && pairsOf(search.findNext(b, query, at, false, {})) == next
                && pairsOf(search.findPrevious(b, query, at, false, {})) == previous;
        }
        CHECK(ok);
    }
}

template <typename Condition> bool waitFor(Condition condition, int milliseconds = 20000)
{
    QElapsedTimer timer;
    timer.start();
    while (!condition()) {
        if (timer.elapsed() > milliseconds)
            return false;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(1);
    }
    return true;
}

// 取り消しを確かめるために、取り消されるまで終わらない検索
SearchResult endless(const CancelToken &cancel, std::atomic<bool> &started)
{
    started = true;
    while (!cancel.isCancelled())
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    SearchResult result;
    result.status = SearchStatus::Cancelled;
    return result;
}

void testCancel(Tester &t)
{
    const auto search = std::make_shared<RegexTextSearch>();
    Utf8MemoryBuffer b;
    std::string text;
    while (text.size() < 8u * 1024 * 1024)
        text += "abc abc abc abc\n";
    b.assign(std::move(text));

    // 先に取り消してあれば、すぐに戻る
    const CancelToken cancelled;
    cancelled.cancel();
    CHECK(search->findAll(b, plain("abc"), {0, b.size()}, cancelled).status
          == SearchStatus::Cancelled);

    // 同期の呼び出しを、別スレッドから取り消す
    for (const bool multiline : {false, true}) {
        const CancelToken token;
        std::thread canceller([token] {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            token.cancel();
        });
        const SearchResult result = search->findAll(b, regex("(a|b|c)", multiline),
                                                    {0, b.size()}, token);
        canceller.join();
        CHECK(result.status == SearchStatus::Cancelled && result.matches.empty());
    }

    // 非同期: 結果は呼び出したスレッドに届く
    int calls = 0;
    SearchResult received;
    const Qt::HANDLE thread = QThread::currentThreadId();
    bool sameThread = false;
    const auto callback = [&](SearchResult result) {
        ++calls;
        received = std::move(result);
        sameThread = QThread::currentThreadId() == thread;
    };
    const auto snapshot = b.snapshot();
    SearchJob job(search, snapshot,
                  [](const ITextSearch &s, const ITextReader &reader, const CancelToken &cancel) {
                      return s.findNext(reader, plain("abc"), 1, false, cancel);
                  },
                  callback);
    b.assign(""); // 検索中に編集しても、スナップショットの結果になる
    CHECK(waitFor([&] { return calls > 0; }));
    CHECK(sameThread && pairsOf(received) == Pairs({{4, 3}}));

    // 非同期の取り消し
    std::atomic<bool> started{false};
    const auto operation = [&started](const ITextSearch &, const ITextReader &,
                                      const CancelToken &cancel) {
        return endless(cancel, started);
    };
    calls = 0;
    SearchJob second(search, snapshot, operation, callback);
    CHECK(waitFor([&] { return started.load(); }));
    second.cancel();
    CHECK(waitFor([&] { return calls > 0; }) && received.status == SearchStatus::Cancelled);

    // 破棄したら、結果は届かない
    calls = 0;
    started = false;
    {
        const SearchJob third(search, snapshot, operation, callback);
        CHECK(waitFor([&] { return started.load(); }));
    }
    waitFor([] { return false; }, 50);
    CHECK(calls == 0);

    // 終わらない正規表現は、エラーで打ち切られる
    b.assign(std::string(40, 'a') + "!");
    QElapsedTimer timer;
    timer.start();
    const SearchResult complex = search->findAll(b, regex("^(a+)+$"), {0, b.size()}, {});
    t.result.log += "catastrophic regex: status " + std::to_string(static_cast<int>(complex.status))
        + ", " + std::to_string(timer.elapsed()) + " ms\n";
    CHECK(complex.matches.empty());
}

void testEditorSearch(Tester &t)
{
    TextEditorEngine e;
    e.resize(500, 300);
    e.setLineEnding(LineEnding::CrLf);
    EditorSearch search(e);
    int foundCount = 0;
    int notFoundCount = 0;
    int cancelledCount = 0;
    bool wrapped = false;
    qint64 replacedCount = -1;
    qint64 counted = -1;
    QString error;
    QObject::connect(&search, &EditorSearch::found, [&](bool w) {
        ++foundCount;
        wrapped = w;
    });
    QObject::connect(&search, &EditorSearch::notFound, [&] { ++notFoundCount; });
    QObject::connect(&search, &EditorSearch::cancelled, [&] { ++cancelledCount; });
    QObject::connect(&search, &EditorSearch::replaced, [&](qint64 n) { replacedCount = n; });
    QObject::connect(&search, &EditorSearch::counted, [&](qint64 n, bool) { counted = n; });
    QObject::connect(&search, &EditorSearch::failed, [&](const QString &m) { error = m; });
    const auto idle = [&] { return waitFor([&] { return !search.isRunning(); }); };
    const auto text = [&] { return e.buffer().text(); };
    const auto selected = [&](TextOffset start, TextOffset end) {
        return e.selection() == TextSelection({start, end});
    };

    e.buffer().assign("cat dog cat\ncat");
    search.setQuery(plain("cat"));
    CHECK(waitFor([&] { return counted == 3; }));
    search.findNext();
    CHECK(idle() && selected(0, 3) && !wrapped);
    search.findNext();
    CHECK(idle() && selected(8, 11));
    search.findNext();
    CHECK(idle() && selected(12, 15));
    search.findNext();
    CHECK(idle() && selected(0, 3) && wrapped);
    search.findPrevious();
    CHECK(idle() && selected(12, 15) && wrapped && foundCount == 5);

    // 1つずつ置換
    e.setSelection({0, 0});
    search.replaceNext("bird"); // 最初は見つけるだけ
    CHECK(idle() && selected(0, 3) && text() == "cat dog cat\ncat");
    search.replaceNext("bird");
    CHECK(idle() && text() == "bird dog cat\ncat" && selected(9, 12));
    e.setSelection({5, 8}); // 一致していない選択は置き換えない
    search.replaceNext("bird");
    CHECK(idle() && text() == "bird dog cat\ncat" && selected(9, 12));

    // 全置換。1回の Undo で戻り、カーソルは同じ場所に残る
    e.setSelection({8, 8});
    search.replaceAll("a\nb");
    CHECK(idle() && replacedCount == 2 && text() == "bird dog a\r\nb\na\r\nb");
    CHECK(selected(8, 8));
    e.undo();
    CHECK(text() == "bird dog cat\ncat");
    e.setSelection({16, 16});
    search.replaceAll("x");
    CHECK(idle() && text() == "bird dog x\nx" && selected(12, 12));
    e.undo();
    search.replaceAll("x", TextRange{0, 12});
    CHECK(idle() && replacedCount == 1 && text() == "bird dog x\ncat");

    // 見つからない・誤ったパターン
    search.setQuery(plain("zebra"));
    search.findNext();
    CHECK(idle() && notFoundCount == 1);
    search.replaceAll("x");
    CHECK(idle() && replacedCount == 0);
    search.setQuery(regex("(("));
    search.findNext();
    CHECK(idle() && !error.isEmpty());

    // 空の一致でも先に進む
    e.buffer().assign("a\nb\nc");
    search.setQuery(regex("^"));
    std::vector<TextOffset> stops;
    for (int i = 0; i < 4; ++i) {
        search.findNext();
        CHECK(idle());
        stops.push_back(e.selection().caret);
    }
    CHECK(stops == std::vector<TextOffset>({0, 2, 4, 0}));
    search.replaceAll("> ");
    CHECK(idle() && text() == "> a\n> b\n> c");
    e.undo();
    e.setSelection({0, 0});
    search.replaceNext("> ");
    CHECK(idle());
    search.replaceNext("> ");
    CHECK(idle());
    search.replaceNext("> ");
    CHECK(idle() && text() == "> a\n> b\nc" && selected(8, 8));

    // 検索中に編集すると取り消され、選択は変わらない
    std::string large;
    while (large.size() < 4u * 1024 * 1024)
        large += "aaaa bbbb cccc\n";
    e.buffer().assign(large);
    search.setQuery(plain("not there"));
    cancelledCount = 0;
    const int before = notFoundCount;
    search.findNext();
    e.insertText("x");
    CHECK(!search.isRunning() && cancelledCount == 1);
    waitFor([] { return false; }, 100);
    CHECK(notFoundCount == before && selected(1, 1));
    // 利用者による中止
    search.findNext();
    search.cancel();
    CHECK(idle() && cancelledCount + notFoundCount - before == 2);

    // 離れた箇所と近い箇所の混ざった置換
    std::string sparse;
    std::string expected;
    for (int i = 0; i < 300; ++i) {
        const std::string gap(static_cast<std::size_t>(i % 7 == 0 ? 6000 : 10), '-');
        sparse += "@" + gap;
        expected += "日本" + gap;
    }
    e.buffer().assign(sparse);
    search.setQuery(plain("@"));
    search.replaceAll("日本");
    CHECK(idle() && replacedCount == 300 && text() == expected);
    e.undo();
    CHECK(text() == sparse);

    // 読み取り専用
    e.setReadOnly(true);
    search.replaceAll("z");
    CHECK(!search.isRunning() && text() == sparse);
    e.setReadOnly(false);

    // 強調表示
    RenderOptions options = e.renderOptions();
    options.highlightColor = QColor(10, 200, 30);
    e.setRenderOptions(options);
    e.buffer().assign("find me, 日本 find\n");
    const auto highlighted = [&] {
        const QImage image = e.grab().toImage().convertToFormat(QImage::Format_RGB32);
        int count = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x)
                count += image.pixelColor(x, y) == options.highlightColor;
        }
        return count;
    };
    CHECK(highlighted() == 0);
    counted = -1;
    search.setQuery(plain("find"));
    CHECK(waitFor([&] { return counted == 2; }) && highlighted() > 100);
    e.setSelection({0, 0});
    e.insertText("find ");
    CHECK(highlighted() == 0);
    CHECK(waitFor([&] { return counted == 3; }) && highlighted() > 100); // 編集後に検索し直す
    search.setQuery({});
    CHECK(highlighted() == 0);
}

// 操作欄から検索と置換をする
void testSearchBar(Tester &t)
{
    QWidget window;
    auto *layout = new QVBoxLayout(&window);
    auto *editor = new TextEditorEngine;
    layout->addWidget(editor, 1);
    auto *bar = new SearchBar(*editor, &window);
    layout->addWidget(bar);
    window.resize(800, 300);
    editor->buffer().assign("検索 find\nfind 置換\n");
    editor->setSelection({7, 11});
    bar->activate(); // 選択したテキストが検索する文字列になる

    const auto edits = bar->findChildren<QLineEdit *>();
    CHECK(edits.size() == 2 && edits.front()->text() == QStringLiteral("find"));
    const auto click = [&](const QString &text) {
        for (QPushButton *button : bar->findChildren<QPushButton *>()) {
            if (button->text() == text) {
                button->click();
                return true;
            }
        }
        return false;
    };
    CHECK(click(QStringLiteral("次へ")));
    CHECK(waitFor([&] { return editor->selection() == TextSelection({12, 16}); }, 5000));
    waitFor([] { return false; }, 100); // 件数の表示を待つ
    const QString directory = qEnvironmentVariable("IGUSA_TEST_IMAGE_DIR");
    if (!directory.isEmpty())
        window.grab().save(directory + QStringLiteral("/search.png"));
    edits.back()->setText(QStringLiteral("見つける"));
    CHECK(click(QStringLiteral("すべて置換")));
    CHECK(waitFor([&] { return editor->buffer().text() == "検索 見つける\n見つける 置換\n"; }, 5000));
}

// 操作欄のチェックボックスが、検索の条件になる
void testSearchBarOptions(Tester &t)
{
    TextEditorEngine editor;
    editor.setLineEnding(LineEnding::Lf);
    SearchBar bar(editor, nullptr);
    const auto box = [&](const QString &text) {
        for (QCheckBox *each : bar.findChildren<QCheckBox *>()) {
            if (each->text() == text)
                return each;
        }
        return static_cast<QCheckBox *>(nullptr);
    };
    QCheckBox *sensitive = box(QStringLiteral("大文字と小文字を区別"));
    QCheckBox *word = box(QStringLiteral("単語単位"));
    QCheckBox *isRegex = box(QStringLiteral("正規表現"));
    QCheckBox *multiline = box(QStringLiteral("複数行にまたがる"));
    QCheckBox *selectionOnly = box(QStringLiteral("選択範囲だけ置換"));
    CHECK(sensitive && word && isRegex && multiline && selectionOnly);
    if (!sensitive || !word || !isRegex || !multiline || !selectionOnly)
        return;
    const auto edits = bar.findChildren<QLineEdit *>();
    // 件数の表示が、期待したものになるまで待つ
    const auto shows = [&](const QString &text) {
        return waitFor([&] {
            for (const QLabel *label : bar.findChildren<QLabel *>()) {
                if (label->text() == text)
                    return true;
            }
            return false;
        }, 5000);
    };
    editor.buffer().assign("cat Cat cats\nc.t cat\n");
    edits.front()->setText(QStringLiteral("cat"));
    CHECK(shows(QStringLiteral("4 件")));
    sensitive->click();
    CHECK(shows(QStringLiteral("3 件")));
    word->click();
    CHECK(shows(QStringLiteral("2 件")));
    sensitive->click();
    CHECK(shows(QStringLiteral("3 件")));
    word->click();
    edits.front()->setText(QStringLiteral("c.t"));
    CHECK(shows(QStringLiteral("1 件")) && !multiline->isEnabled());
    isRegex->click();
    CHECK(shows(QStringLiteral("5 件")) && multiline->isEnabled());
    edits.front()->setText(QStringLiteral("s\\nc"));
    CHECK(shows(QStringLiteral("0 件")));
    multiline->click();
    CHECK(shows(QStringLiteral("1 件")));
    isRegex->click();
    CHECK(shows(QStringLiteral("0 件")) && !multiline->isEnabled());
    // 誤った正規表現は、理由を表示する
    isRegex->click();
    edits.front()->setText(QStringLiteral("(("));
    bar.findNext();
    CHECK(waitFor([&] {
        for (const QLabel *label : bar.findChildren<QLabel *>()) {
            if (label->text().contains(QStringLiteral("parenthes")))
                return true;
        }
        return false;
    }, 5000));
    isRegex->click();

    // 選択範囲だけの置換
    edits.front()->setText(QStringLiteral("cat"));
    edits.back()->setText(QStringLiteral("dog"));
    selectionOnly->click();
    editor.setSelection({12, 4});
    const auto replaceAll = [&] {
        for (QPushButton *button : bar.findChildren<QPushButton *>()) {
            if (button->text() == QStringLiteral("すべて置換"))
                button->click();
        }
    };
    replaceAll();
    CHECK(shows(QStringLiteral("2 件を置換しました")));
    CHECK(editor.buffer().text() == "cat dog dogs\nc.t cat\n");
    selectionOnly->click();
    replaceAll();
    CHECK(waitFor([&] { return editor.buffer().text() == "dog dog dogs\nc.t dog\n"; }, 5000));
}

// 操作欄を閉じると強調表示は消えるが、続けて検索できる
void testClosedSearchBar(Tester &t)
{
    QWidget window;
    auto *layout = new QVBoxLayout(&window);
    auto *editor = new TextEditorEngine;
    auto *other = new TextEditorEngine(editor->document());
    layout->addWidget(editor);
    layout->addWidget(other);
    auto *bar = new SearchBar(*editor, &window);
    layout->addWidget(bar);
    window.resize(600, 300);
    RenderOptions options = editor->renderOptions();
    options.highlightColor = QColor(10, 200, 30);
    editor->setRenderOptions(options);
    other->setRenderOptions(options);
    const auto highlighted = [&](TextEditorEngine &each) {
        const QImage image = each.grab().toImage().convertToFormat(QImage::Format_RGB32);
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                if (image.pixelColor(x, y) == options.highlightColor)
                    return true;
            }
        }
        return false;
    };
    editor->buffer().assign("dog cat dog cat dog cat");
    editor->setSelection({4, 7});
    bar->activate();
    CHECK(waitFor([&] { return highlighted(*editor); }, 5000));
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QCoreApplication::sendEvent(bar, &escape);
    CHECK(bar->isHidden() && !highlighted(*editor));
    const auto selects = [&](TextEditorEngine &each, TextSelection selection) {
        return waitFor([&] { return each.selection() == selection; }, 5000);
    };
    bar->findNext();
    CHECK(selects(*editor, {12, 15}));
    bar->findPrevious();
    CHECK(selects(*editor, {4, 7}));
    // 編集した後も、強調表示は出ない
    editor->setSelection({0, 0});
    editor->insertText("x");
    waitFor([] { return false; }, 400);
    CHECK(!highlighted(*editor));
    bar->findNext();
    CHECK(selects(*editor, {5, 8}));
    // 分割したもう一方のエディタでも、同じ条件で続けられる
    bar->setEditor(*other);
    other->setSelection({0, 0});
    bar->findNext();
    CHECK(selects(*other, {5, 8}) && !highlighted(*other));
    // 開き直すと、強調表示も戻る
    bar->activate();
    CHECK(waitFor([&] { return highlighted(*other); }, 5000) && !highlighted(*editor));
}

} // namespace

void testSearch(Tester &t)
{
    testSearchBar(t);
    testSearchBarOptions(t);
    testClosedSearchBar(t);
    testRules(t);
    testReplacementText(t);
    testLargeText(t);
    testCancel(t);
    testEditorSearch(t);
}

void measureSearch(Tester &t)
{
    using Clock = std::chrono::steady_clock;
    const auto run = [&](const std::string &name, auto function) {
        const auto start = Clock::now();
        const std::string note = function();
        const auto elapsed = std::chrono::duration<double, std::milli>(Clock::now() - start);
        t.result.log += name + ": " + std::to_string(elapsed.count()) + " ms" + note + "\n";
    };
    std::string text;
    while (text.size() < 50u * 1024 * 1024)
        text += "The quick brown fox jumps over the lazy dog / 日本語のテキストを表示する\n";
    TextEditorEngine e;
    e.resize(1000, 800);
    e.buffer().assign(std::move(text));
    const RegexTextSearch search;
    const auto findAll = [&](const SearchQuery &query) {
        return [&, query] {
            const SearchResult result
                = search.findAll(e.buffer(), query, {0, e.buffer().size()}, {});
            return " (" + std::to_string(result.matches.size()) + ")";
        };
    };
    run("50MB find, no match", findAll(plain("zebra")));
    run("50MB find", findAll(plain("lazy")));
    run("50MB regex by line", findAll(regex("l\\w+y")));
    run("50MB regex multiline", findAll(regex("l\\w+y", true)));
    EditorSearch editorSearch(e);
    editorSearch.setQuery(plain("lazy"));
    run("50MB replace all", [&] {
        editorSearch.replaceAll("sleepy");
        CHECK(waitFor([&] { return !editorSearch.isRunning(); }));
        return std::string();
    });
    run("undo", [&] {
        e.undo();
        return std::string();
    });
    // 離れた箇所の置換。1か所ずつの編集になる
    std::string sparse;
    while (sparse.size() < 50u * 1024 * 1024) {
        sparse += "target\n";
        for (int i = 0; i < 80; ++i)
            sparse += "The quick brown fox jumps over the lazy dog / 日本語のテキストを表示する\n";
    }
    e.buffer().assign(std::move(sparse));
    editorSearch.setQuery(plain("target"));
    int changes = 0;
    QObject::connect(&e, &TextEditorEngine::textChanged, [&changes] { ++changes; });
    run("50MB sparse replace all", [&] {
        qint64 count = 0;
        const auto connection = QObject::connect(&editorSearch, &EditorSearch::replaced,
                                                 [&count](qint64 n) { count = n; });
        editorSearch.replaceAll("x");
        CHECK(waitFor([&] { return !editorSearch.isRunning(); }));
        QObject::disconnect(connection);
        return " (" + std::to_string(count) + ")";
    });
    CHECK(changes == 1);
    run("sparse undo", [&] {
        e.undo();
        return std::string();
    });
    CHECK(changes == 2 && e.buffer().text(0, 7) == "target\n");
}
