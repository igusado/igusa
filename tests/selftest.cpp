// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "selftest.h"

#include "tester.h"

#include "common/utf8.h"
#include "io/charactercodec.h"

#include <igusado/igusa/buffer/edithistory.h>
#include <igusado/igusa/buffer/utf8memorybuffer.h>
#include <igusado/igusa/io/textfileio.h>

#include <QByteArray>
#include <QFile>
#include <QFontDatabase>
#include <QFontInfo>
#include <QGlyphRun>
#include <QGuiApplication>
#include <QLocale>
#include <QRawFont>
#include <QStringList>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QTextLayout>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace igusado::igusa;

namespace {

void testUtf8(Tester &t)
{
    CHECK(utf8::isValid(""));
    CHECK(utf8::isValid("aé日😀"));
    CHECK(utf8::isValid("\xF4\x8F\xBF\xBF"));
    CHECK(!utf8::isValid("\x80"));
    CHECK(!utf8::isValid("\xC0\x80"));         // 冗長表現
    CHECK(!utf8::isValid("\xE0\x80\x80"));
    CHECK(!utf8::isValid("\xF0\x80\x80\x80"));
    CHECK(!utf8::isValid("\xED\xA0\x80"));     // サロゲート
    CHECK(!utf8::isValid("\xF4\x90\x80\x80")); // U+10FFFF 超
    CHECK(!utf8::isValid("\xE6\x97"));         // 途中切れ
}

void testBasics(Tester &t)
{
    Utf8MemoryBuffer b;
    CHECK(b.size() == 0 && b.lineCount() == 1 && b.lineText(0).empty());
    CHECK(b.insert(0, "日本\r\nabc\n") == EditResult::Ok);
    CHECK(b.lineCount() == 3);
    CHECK(b.lineText(0) == "日本" && b.lineText(1) == "abc" && b.lineText(2).empty());
    CHECK(b.lineStart(1) == 8 && b.lineEnd(0) == 6);
    CHECK(b.positionAt(9).line == 1 && b.positionAt(9).column == 1);
    CHECK(b.offsetAt({0, 4}) == 3); // 文字の途中は文字の先頭へ
    CHECK(b.offsetAt({0, 100}) == 6);
    CHECK(b.offsetAt({9, 0}) == b.size());

    int calls = 0;
    TextChange last;
    const auto id = b.addChangeListener([&](const TextChange &change) {
        ++calls;
        last = change;
    });
    const auto revision = b.revision();
    CHECK(b.insert(1, "x") == EditResult::NotCharBoundary);
    CHECK(b.remove(0, 2) == EditResult::NotCharBoundary);
    CHECK(b.insert(-1, "x") == EditResult::OutOfRange);
    CHECK(b.remove(0, b.size() + 1) == EditResult::OutOfRange);
    CHECK(b.insert(0, "\xFF") == EditResult::InvalidUtf8);
    CHECK(b.assign("\xFF") == EditResult::InvalidUtf8);
    CHECK(calls == 0 && b.revision() == revision);

    const auto old = b.snapshot();
    CHECK(b.replace(3, 3, "語") == EditResult::Ok);
    CHECK(calls == 1 && b.revision() == revision + 1);
    CHECK(last.offset == 3 && last.removedLength == 3 && last.insertedLength == 3);
    CHECK(b.lineText(0) == "日語" && old->lineText(0) == "日本");
    b.removeChangeListener(id);
    CHECK(b.remove(0, b.size()) == EditResult::Ok);
    CHECK(calls == 1 && b.size() == 0 && b.lineCount() == 1);
}

// 単純な std::string での編集結果と比べる
void compare(Tester &t, const ITextReader &reader, const std::string &expected)
{
    CHECK(reader.text() == expected);
    std::int64_t line = 0;
    std::size_t start = 0;
    bool ok = true;
    for (;;) {
        const std::size_t end = std::min(expected.find_first_of("\r\n", start), expected.size());
        ok = ok && reader.lineStart(line) == static_cast<TextOffset>(start)
            && reader.lineEnd(line) == static_cast<TextOffset>(end)
            && reader.lineAt(static_cast<TextOffset>(start)) == line
            && reader.lineAt(static_cast<TextOffset>(end)) == line;
        if (end == expected.size())
            break;
        const std::size_t length = expected.compare(end, 2, "\r\n") == 0 ? 2 : 1;
        // CRLF の途中は前の行に属する
        ok = ok && reader.lineAt(static_cast<TextOffset>(end + length - 1)) == line;
        start = end + length;
        ++line;
    }
    CHECK(ok);
    CHECK(reader.lineCount() == line + 1);
    bool chunksValid = true;
    reader.visit(0, reader.size(), [&](std::string_view chunk) {
        chunksValid = chunksValid && utf8::isValid(chunk);
        return true;
    });
    CHECK(chunksValid);
}

// 改行の全ての並びを、いろいろな断片の分かれ方で試す
void testLineBreaks(Tester &t)
{
    constexpr int length = 6;
    for (int code = 0; code < 729; ++code) { // 3^6
        std::string text;
        for (int i = 0, rest = code; i < length; ++i, rest /= 3)
            text += "a\r\n"[rest % 3];

        Utf8MemoryBuffer whole;
        whole.assign(text);
        compare(t, whole, text);

        // 1文字おきに後から挿入し、1文字ずつの断片にする
        Utf8MemoryBuffer pieces;
        for (int i = 0; i < length; i += 2)
            pieces.insert(pieces.size(), std::string_view(text).substr(i, 1));
        for (int i = 1; i < length; i += 2)
            pieces.insert(i, std::string_view(text).substr(i, 1));
        compare(t, pieces, text);

        // 1文字の削除で CR と LF がつながる場合
        for (int i = 0; i < length; ++i) {
            Utf8MemoryBuffer removed;
            removed.assign(text);
            removed.remove(i, 1);
            std::string expected = text;
            expected.erase(static_cast<std::size_t>(i), 1);
            compare(t, removed, expected);
        }
    }
}

void testRandomEdits(Tester &t)
{
    std::mt19937 random(12345);
    const std::vector<std::string> parts = {"a", "\n", "\r\n", "\r", "日本語", "😀", "é", "word "};
    const auto randomText = [&](int count) {
        std::string text;
        for (int i = 0; i < count; ++i)
            text += parts[random() % parts.size()];
        return text;
    };
    std::string model = randomText(20000); // 複数の断片に分かれる大きさ
    Utf8MemoryBuffer b;
    CHECK(b.assign(model) == EditResult::Ok);
    compare(t, b, model);

    std::vector<std::pair<std::shared_ptr<const ITextReader>, std::string>> snapshots;
    const auto boundary = [&](std::size_t at) {
        while (at < model.size() && utf8::isContinuation(model[at]))
            --at;
        return at;
    };
    std::size_t cursor = 0;
    for (int i = 0; i < 5000; ++i) {
        // 半分は直前の続きに入力する (断片をまとめる処理を通す)
        std::size_t at = random() % 2 ? cursor : boundary(random() % (model.size() + 1));
        std::size_t end = at;
        if (random() % 3 == 0)
            end = boundary(at + random() % (std::min<std::size_t>(200, model.size() - at) + 1));
        const std::string text = randomText(random() % 500 == 0 ? 10000 : random() % 6);
        const auto result = b.replace(static_cast<TextOffset>(at),
                                      static_cast<std::int64_t>(end - at), text);
        CHECK(result == EditResult::Ok);
        model.replace(at, end - at, text);
        cursor = at + text.size();
        if (i % 250 == 0) {
            compare(t, b, model);
            snapshots.emplace_back(b.snapshot(), model);
        }
    }
    compare(t, b, model);
    for (const auto &entry : snapshots)
        compare(t, *entry.first, entry.second);
}

// 編集中に別スレッドからスナップショットを読む
void testSnapshotThread(Tester &t)
{
    Utf8MemoryBuffer b;
    b.assign(std::string(100000, 'x'));
    b.insert(0, "start");
    const auto snapshot = b.snapshot();
    const std::string expected = snapshot->text();
    std::atomic<bool> stop{false};
    std::atomic<bool> same{true};
    std::atomic<int> reads{0};
    std::thread reader([&] {
        do {
            if (snapshot->text() != expected)
                same = false;
            ++reads;
        } while (!stop);
    });
    for (int i = 0; i < 50000; ++i)
        b.insert(5 + i, "y");
    stop = true;
    reader.join();
    CHECK(same && reads > 0);
    CHECK(b.size() == 150005);
}

void testFileIo(Tester &t)
{
    QTemporaryDir directory;
    CHECK(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("テスト.txt"));
    const auto write = [&](const QByteArray &bytes) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
    };
    const auto read = [&] {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("(open failed)");
    };
    TextFileIo io(path);
    Utf8MemoryBuffer b;

    CHECK(io.load(b).status == TextIoStatus::OpenFailed);

    // 判定した形式のまま保存すると、元と同じバイト列になる
    struct Case
    {
        QByteArray bytes;
        std::string text;
        std::string encoding;
        bool bom;
        LineEnding ending;
        bool mixed;
    };
    const std::vector<Case> cases = {
        {"", "", "UTF-8", false, nativeLineEnding(), false},
        {"a\xE6\x97\xA5\n", "a日\n", "UTF-8", false, LineEnding::Lf, false},
        {"\xEF\xBB\xBF" "a\r\n", "a\r\n", "UTF-8", true, LineEnding::CrLf, false},
        {"a\rb\rc\n", "a\rb\rc\n", "UTF-8", false, LineEnding::Cr, true},
        {QByteArray("\xFF\xFE" "a\0\xE5\x65\x3D\xD8\x00\xDE\r\0", 12), "a日😀\r", "UTF-16LE", true,
         LineEnding::Cr, false},
        {QByteArray("\xFE\xFF\0a\x65\xE5\0\n", 8), "a日\n", "UTF-16BE", true, LineEnding::Lf, false},
        // 日本語\~ソ (ソは2バイト目が 0x5C)
        {"\x93\xFA\x96\x7B\x8C\xEA\\~\x83\x5C\r\n", "日本語\\~ソ\r\n", "Shift_JIS", false,
         LineEnding::CrLf, false},
    };
    for (const Case &c : cases) {
        CHECK(write(c.bytes));
        const TextIoResult result = io.load(b);
        CHECK(result.ok());
        CHECK(b.text() == c.text);
        CHECK(result.format.encoding == c.encoding);
        CHECK(result.format.bom == c.bom);
        CHECK(result.format.lineEnding == c.ending);
        CHECK(result.mixedLineEndings == c.mixed);
        CHECK(!result.replacedInvalid);
        CHECK(write("overwritten"));
        CHECK(io.save(b, result.format).ok());
        CHECK(read() == c.bytes);
    }

    // エンコードを指定した読み込み (EUC-JP の「日本」)
    TextLoadOptions options;
    options.encoding = "EUC-JP";
    CHECK(write("\xC6\xFC\xCB\xDC"));
    CHECK(io.load(b, options).ok() && b.text() == "日本");
    options.encoding = "no-such-encoding";
    CHECK(io.load(b, options).status == TextIoStatus::UnsupportedEncoding);
    CHECK(b.text() == "日本");

    // 不正なバイト
    for (const char *encoding : {"UTF-8", "Shift_JIS", "UTF-16LE"}) {
        CHECK(write("a\xFF\xFF"));
        options = {};
        options.encoding = encoding;
        CHECK(io.load(b, options).status == TextIoStatus::DecodeFailed);
        CHECK(b.text() == "日本");
    }
    options.encoding = "UTF-8";
    options.replaceInvalid = true;
    const TextIoResult replaced = io.load(b, options);
    CHECK(replaced.ok() && replaced.replacedInvalid);
    CHECK(b.text() == "a\xEF\xBF\xBD\xEF\xBF\xBD");

    // 表せない文字があるときは、元のファイルを変えない
    CHECK(write("original"));
    b.assign("日本😀");
    TextFormat format;
    format.encoding = "Shift_JIS";
    CHECK(io.save(b, format).status == TextIoStatus::EncodeFailed);
    CHECK(read() == "original");

    // 保存できない場所
    TextFileIo missing(directory.filePath(QStringLiteral("none/file.txt")));
    CHECK(missing.save(b).status == TextIoStatus::OpenFailed);

    // 複数の断片に分かれる大きさ
    std::string large;
    while (large.size() < 200000)
        large += "日本語 text\r\n";
    b.assign(large);
    b.insert(100002, "x");
    for (const char *encoding : {"UTF-8", "UTF-16LE", "Shift_JIS"}) {
        format.encoding = encoding;
        CHECK(io.save(*b.snapshot(), format).ok());
        Utf8MemoryBuffer loaded;
        options = {};
        options.encoding = encoding;
        CHECK(io.load(loaded, options).ok());
        CHECK(loaded.text() == b.text());
    }
}

void testHistory(Tester &t)
{
    Utf8MemoryBuffer b;
    EditHistory h(b);
    const auto type = [&](std::string_view text) {
        h.replace(h.selection().caret, 0, text, EditKind::Typing);
    };
    CHECK(!h.canUndo() && !h.canRedo() && !h.isModified());
    CHECK(!h.undo() && !h.redo());

    // 文字入力は単語と改行で区切る
    for (const char *key : {"a", "b", " ", "c", "\n", "d"})
        type(key);
    CHECK(b.text() == "ab c\nd");
    CHECK(h.undo() && b.text() == "ab c\n");
    CHECK(h.undo() && b.text() == "ab c");
    CHECK(h.undo() && b.text() == "ab ");
    const auto selection = h.undo();
    CHECK(b.text().empty() && !h.canUndo() && !h.isModified());
    CHECK(selection == TextSelection({0, 0}));
    CHECK(h.redo() == TextSelection({3, 3}));
    CHECK(b.text() == "ab ");

    // 新しい編集で Redo は消える
    type("x");
    CHECK(b.text() == "ab x" && !h.canRedo());

    // カーソルを動かすとまとめない
    h.setSelection({0, 0});
    h.setSelection({4, 4});
    type("y");
    CHECK(h.undo() && b.text() == "ab x");

    // 失敗した編集と空の編集は記録しない
    CHECK(h.canRedo());
    CHECK(h.replace(100, 0, "z") == EditResult::OutOfRange);
    CHECK(h.replace(0, 0, "") == EditResult::Ok);
    CHECK(h.canRedo());

    // Backspace と Delete
    b.assign("日本語abc");
    CHECK(!h.canUndo() && !h.canRedo() && h.isModified());
    h.markSaved();
    CHECK(!h.isModified());
    h.setSelection({9, 9});
    h.replace(6, 3, "", EditKind::Backspace);
    h.replace(3, 3, "", EditKind::Backspace);
    h.replace(3, 1, "", EditKind::DeleteForward);
    h.replace(3, 1, "", EditKind::DeleteForward);
    CHECK(b.text() == "日c");
    CHECK(h.undo() && b.text() == "日abc");
    CHECK(h.undo() == TextSelection({9, 9}));
    CHECK(b.text() == "日本語abc" && !h.isModified());

    // 選択範囲を置き換えて入力した場合は、続きの入力ごと戻り、選択も復元する
    h.setSelection({0, 9});
    h.replace(0, 9, "x", EditKind::Typing);
    type("y");
    CHECK(b.text() == "xyabc");
    CHECK(h.undo() == TextSelection({0, 9}));
    CHECK(b.text() == "日本語abc");

    // グループ (入れ子を含む)
    {
        EditGroup outer(h);
        h.replace(9, 1, "A");
        {
            EditGroup inner(h);
            h.replace(0, 3, "");
        }
        h.replace(0, 0, "[");
        CHECK(!h.canUndo() && !h.undo());
    }
    CHECK(b.text() == "[本語Abc");
    CHECK(h.undo() && b.text() == "日本語abc" && !h.canUndo());
    CHECK(h.redo() && b.text() == "[本語Abc" && !h.canRedo());
    {
        EditGroup empty(h);
    }
    CHECK(h.undo() && !h.canUndo());

    // 保存した所で入力を区切り、保存した状態に戻れば変更なしになる
    b.assign("");
    h.markSaved();
    type("a");
    h.markSaved();
    type("b");
    CHECK(h.isModified());
    CHECK(h.undo() && b.text() == "a" && !h.isModified());
    CHECK(h.undo() && h.isModified());
    type("c"); // 保存した状態には戻れなくなる
    CHECK(h.isModified() && h.undo() && h.isModified());
}

// ランダムな編集と Undo/Redo を、各時点のテキストの記録と比べる
void testRandomHistory(Tester &t)
{
    std::mt19937 random(7);
    const std::vector<std::string> parts = {"", "a", " ", "\r", "\n", "日本", "\r\n", "😀"};
    Utf8MemoryBuffer b;
    EditHistory h(b);
    std::vector<std::string> states = {""};
    std::size_t at = 0;
    const auto edit = [&] {
        const auto boundary = [&](TextOffset offset) {
            while (!b.isCharBoundary(offset))
                --offset;
            return offset;
        };
        const TextOffset begin = boundary(static_cast<TextOffset>(random() % (b.size() + 1)));
        const TextOffset end = boundary(std::min<TextOffset>(b.size(), begin + random() % 6));
        CHECK(h.replace(begin, end - begin, parts[random() % parts.size()]) == EditResult::Ok);
    };
    for (int i = 0; i < 3000; ++i) {
        const auto action = random() % 5;
        if (action == 0) {
            CHECK(h.undo().has_value() == (at > 0));
            at -= at > 0;
        } else if (action == 1) {
            CHECK(h.redo().has_value() == (at + 1 < states.size()));
            at += at + 1 < states.size();
        } else {
            const auto revision = b.revision();
            {
                EditGroup group(h);
                for (auto count = random() % 3 + 1; count > 0; --count)
                    edit();
            }
            if (b.revision() == revision)
                continue; // 何も変わらない編集だけだった
            states.resize(++at);
            states.push_back(b.text());
        }
        CHECK(b.text() == states[at]);
    }
    while (h.undo())
        --at;
    CHECK(at == 0 && b.size() == 0);
}

void measure(Tester &t)
{
    using Clock = std::chrono::steady_clock;
    const auto ms = [](Clock::time_point from) {
        return std::to_string(
            std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - from).count());
    };
    std::string text;
    while (text.size() < 50u * 1024 * 1024)
        text += "The quick brown fox / 日本語のテキスト\n";
    Utf8MemoryBuffer b;
    auto start = Clock::now();
    b.assign(std::move(text));
    t.result.log += "50MB assign: " + ms(start) + " ms\n";
    std::mt19937 random(1);
    start = Clock::now();
    for (int i = 0; i < 100000; ++i)
        b.insert(b.lineStart(static_cast<std::int64_t>(random() % b.lineCount())), "x");
    t.result.log += "100000 random line lookups + inserts: " + ms(start) + " ms\n";
}

// 結果が環境によって違うときに、原因を調べるための情報
std::string environment()
{
    const QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    const QString text = QStringLiteral("Qt %1, %2, %3, %4, fixed font: %5")
                             .arg(QString::fromLatin1(qVersion()), QSysInfo::prettyProductName(),
                                  QGuiApplication::platformName(), QLocale::system().name(),
                                  QFontInfo(fixed).family());
    return text.toStdString() + "\n";
}

} // namespace

std::string usedFonts(const QString &text, const QFont &font)
{
    QTextLayout layout(text, font);
    layout.beginLayout();
    layout.createLine();
    layout.endLayout();
    QStringList names;
    for (const QGlyphRun &run : layout.glyphRuns()) {
        const QString name = run.rawFont().familyName();
        if (!names.contains(name))
            names << name;
    }
    return names.join(QStringLiteral(" + ")).toStdString();
}

SelfTestResult runSelfTest(const std::string &name)
{
    const std::vector<std::pair<std::string, std::vector<void (*)(Tester &)>>> tests = {
        {"buffer", {testUtf8, testBasics}},
        {"linebreaks", {testLineBreaks}},
        {"edits", {testRandomEdits}},
        {"thread", {testSnapshotThread}},
        {"io", {testFileIo}},
        {"encoded", {testEncoded}},
        {"mapped", {testMapped}},
        {"history", {testHistory, testRandomHistory}},
        {"wrap", {testWrap}},
        {"view", {testView}},
        {"input", {testInput}},
        {"search", {testSearch}},
        {"style", {testStyle}},
        {"objects", {testObjects}},
        {"markdown", {testMarkdown}},
        {"document", {testSharedDocument}},
        {"hex", {testHex}},
        {"apps", {testApps}},
#ifdef IGUSA_RHI_RENDERER
        {"gpu", {testRhi}},
#endif
#ifdef _WIN32
        {"directwrite", {testDirectWrite}},
        {"rendererspeed", {measureDirectWrite}},
#endif
        {"speed",
         {measure, measureView, measureSearch, measureStyle, measureObjects, measureMarkdown,
          measureEncoded, measureMapped}},
    };
    Tester t;
    t.result.log += environment();
    bool found = false;
    for (const auto &test : tests) {
        if (!name.empty() && name != test.first)
            continue;
        found = true;
        t.beginItem(test.first);
        // Shift_JIS を変換できない環境では、続けても止まってしまう項目がある
        const bool needsShiftJis = test.first == "encoded" || test.first == "mapped"
            || test.first == "hex" || test.first == "apps";
        if (needsShiftJis && !characterCodec("Shift_JIS")) {
            t.result.log += "skipped: no converter for Shift_JIS\n";
            CHECK(false);
            continue;
        }
        for (const auto function : test.second)
            function(t);
        t.flush();
    }
    CHECK(found);
    t.result.log += std::to_string(t.result.checks) + " checks, "
        + std::to_string(t.result.failures) + " failures\n";
    t.flush();
    return t.result;
}
