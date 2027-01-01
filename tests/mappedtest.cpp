// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "tester.h"

#include "buffer/piecetree.h"
#include "io/textcodec.h"

#include <igusado/igusa/buffer/edithistory.h>
#include <igusado/igusa/buffer/utf8memorybuffer.h>
#include <igusado/igusa/editor/texteditorengine.h>
#include <igusado/igusa/io/mappedfileio.h>
#include <igusado/igusa/io/textfileio.h>
#include <igusado/igusa/render/qttextrenderer.h>
#include <igusado/igusa/search/regextextsearch.h>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <algorithm>
#include <chrono>
#include <random>

using namespace igusado::igusa;

namespace {

bool writeFile(const QString &path, const std::string &bytes)
{
    QFile file(path);
    const auto size = static_cast<qint64>(bytes.size());
    return file.open(QIODevice::WriteOnly) && file.write(bytes.data(), size) == size;
}

std::string readFile(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().toStdString() : "(open failed)";
}

TextIoResult load(MappedFileBuffer &buffer, const QString &path,
                  const TextLoadOptions &options = {})
{
    MappedFileLoad loader(path, options);
    const TextIoResult result = loader.run();
    if (result.ok())
        loader.finish(buffer);
    return result;
}

TextIoResult save(MappedFileBuffer &buffer, const QString &path, const TextFormat &format)
{
    MappedFileSave saver(buffer, path, format);
    const TextIoResult result = saver.run();
    saver.finish();
    return result;
}

std::string encode(const std::string &encoding, const std::string &text)
{
    return CharsetEncoder(encoding).encode(QString::fromStdString(text)).toStdString();
}

void compareReaders(Tester &t, const ITextReader &a, const ITextReader &b, std::mt19937 &random)
{
    CHECK(a.size() == b.size() && a.lineCount() == b.lineCount());
    CHECK(a.text() == b.text());
    bool ok = true;
    for (int i = 0; i < 200; ++i) {
        const auto at = static_cast<TextOffset>(random() % (a.size() + 1));
        const auto line = static_cast<std::int64_t>(random() % a.lineCount());
        ok = ok && a.lineAt(at) == b.lineAt(at) && a.isCharBoundary(at) == b.isCharBoundary(at)
            && a.lineStart(line) == b.lineStart(line) && a.lineEnd(line) == b.lineEnd(line)
            && a.text(at, 3000) == b.text(at, 3000);
    }
    CHECK(ok);
}

// 改行を数える処理を、1バイトずつ数えた結果と比べる
void testCounting(Tester &t)
{
    std::mt19937 random(8);
    bool ok = true;
    for (int i = 0; i < 5000; ++i) {
        std::string text(random() % 60, 'x');
        for (char &c : text)
            c = "\r\n\x0B\x8A\x8D x\0"[random() % 8];
        const auto counts = PieceTree::countLineBreaks(text);
        std::int64_t pairs = 0;
        for (std::size_t k = 1; k < text.size(); ++k)
            pairs += text[k] == '\n' && text[k - 1] == '\r';
        ok = ok && counts.lf == std::count(text.begin(), text.end(), '\n')
            && counts.cr == std::count(text.begin(), text.end(), '\r') && counts.crLf == pairs;
    }
    CHECK(ok);
}

// TextFileIo と同じ結果になること
void testLoading(Tester &t, const QTemporaryDir &directory)
{
    const QString path = directory.filePath(QStringLiteral("読み込み.txt"));
    std::string large;
    while (large.size() < 300000)
        large += "日本語 text 😀\r\n";
    const std::string japanese = "日本語\\~ソ\r\n";
    const std::string bom8 = "\xEF\xBB\xBF";
    std::string sjis;
    while (sjis.size() < 100000)
        sjis += encode("Shift_JIS", japanese);
    const std::string cases[] = {"", "a", "a\nb\r\nc\r", bom8, bom8 + "a\r\n", large, "x" + large,
                                 "xy" + large, sjis, "\xFF\xFE" + encode("UTF-16LE", large),
                                 "\xFE\xFF" + encode("UTF-16BE", "日本\n"), "a\xFF\xFF", "\xE6\x97",
                                 large + "\xFF" + large, encode("ISO-2022-JP", japanese)};
    for (const std::string &bytes : cases) {
        CHECK(writeFile(path, bytes));
        for (const char *encoding : {"", "UTF-8", "Shift_JIS", "UTF-16", "ISO-2022-JP", "none"}) {
            for (const bool replace : {false, true}) {
                TextLoadOptions options;
                options.encoding = encoding;
                options.replaceInvalid = replace;
                Utf8MemoryBuffer expected;
                expected.assign("before");
                MappedFileBuffer actual;
                actual.assign("before");
                const TextIoResult a = TextFileIo(path).load(expected, options);
                const TextIoResult b = load(actual, path, options);
                bool same = a.status == b.status && expected.text() == actual.text();
                if (a.ok()) {
                    same = same && a.format.encoding == b.format.encoding
                        && a.format.bom == b.format.bom
                        && a.format.lineEnding == b.format.lineEnding
                        && a.mixedLineEndings == b.mixedLineEndings
                        && a.replacedInvalid == b.replacedInvalid
                        && expected.lineCount() == actual.lineCount();
                }
                CHECK(same);
                if (!same) {
                    t.result.log += "size " + std::to_string(bytes.size()) + " encoding " + encoding
                        + " replace " + std::to_string(replace) + "\n";
                }
                // 判定した形式での保存も同じになる
                if (!b.ok() || b.replacedInvalid)
                    continue;
                const QString copy = directory.filePath(QStringLiteral("copy.txt"));
                CHECK(save(actual, copy, b.format).ok());
                CHECK(readFile(copy) == bytes);
                CHECK(expected.text() == actual.text());
            }
        }
    }
    MappedFileBuffer b;
    CHECK(load(b, directory.filePath(QStringLiteral("none"))).status == TextIoStatus::OpenFailed);
}

void testSaving(Tester &t, const QTemporaryDir &directory, const std::string &encoding)
{
    const QString path = directory.filePath(QStringLiteral("保存.txt"));
    std::mt19937 random(5);
    std::string text;
    while (text.size() < 400000)
        text += "日本語のテキスト text\r\n";
    CHECK(writeFile(path, encode(encoding, text)));
    TextLoadOptions options;
    options.encoding = encoding;
    MappedFileBuffer b;
    const TextIoResult loaded = load(b, path, options);
    CHECK(loaded.ok() && b.isMapped() && b.encoding() == (encoding == "UTF-8" ? "" : encoding));
    EditHistory history(b);
    int changes = 0;
    b.addChangeListener([&](const TextChange &) { ++changes; });
    Utf8MemoryBuffer expected;
    expected.assign(text);
    const auto edit = [&](int count) {
        for (int i = 0; i < count; ++i) {
            TextOffset at = static_cast<TextOffset>(random() % (b.size() + 1));
            while (!b.isCharBoundary(at))
                --at;
            TextOffset end = std::min<TextOffset>(b.size(),
                                                  at + static_cast<TextOffset>(random() % 50));
            while (!b.isCharBoundary(end))
                --end;
            const std::string inserted = random() % 2 ? "挿入\n" : "";
            history.replace(at, end - at, inserted);
            expected.replace(at, end - at, inserted);
        }
    };
    const auto files = [&] { return QDir(directory.path()).entryList({QStringLiteral("保存.*")}); };

    // 開いているファイルへの上書きを繰り返す
    for (int round = 0; round < 4; ++round) {
        edit(100);
        const int before = changes;
        const auto revision = b.revision();
        CHECK(save(b, path, loaded.format).ok());
        CHECK(changes == before && b.revision() == revision);
        CHECK(readFile(path) == encode(encoding, expected.text()));
        CHECK(b.isMapped() && !b.isFileChanged());
        compareReaders(t, b, expected, random);
        CHECK(files().size() == 1); // 退避したファイルは残らない
    }
    // 保存の後も Undo できる
    while (history.canUndo())
        history.undo();
    CHECK(b.text() == text);

    // スナップショットは、保存の後も元の内容を読める。古いファイルは、それがなくなったら消える
    const std::string old = b.text();
    std::shared_ptr<const ITextReader> snapshot = b.snapshot();
    b.insert(0, "x");
    CHECK(save(b, path, loaded.format).ok());
    CHECK(snapshot->text() == old && b.text() == "x" + old);
    snapshot.reset();
    CHECK(files().size() == 1);

    // 保存の間に編集しても、編集は失われない
    MappedFileSave saver(b, path, loaded.format);
    CHECK(saver.run().ok());
    b.insert(0, "y");
    saver.finish();
    CHECK(b.text() == "yx" + old && readFile(path) == encode(encoding, "x" + old));
    CHECK(save(b, path, loaded.format).ok() && readFile(path) == encode(encoding, "yx" + old));
    CHECK(files().size() == 1); // 参照が続いた古いファイルも、2回目の保存で両方消える

    // 取り消しと、表せない文字。ファイルは変わらない
    const std::string kept = readFile(path);
    b.insert(0, "z");
    MappedFileSave cancelled(b, path, loaded.format);
    const CancelToken cancel;
    cancel.cancel();
    CHECK(cancelled.run(cancel).status == TextIoStatus::Cancelled);
    cancelled.finish();
    CHECK(readFile(path) == kept);
    if (encoding == "Shift_JIS") {
        b.insert(0, "😀");
        CHECK(save(b, path, loaded.format).status == TextIoStatus::EncodeFailed);
        CHECK(readFile(path) == kept);
        b.remove(0, 4);
    }
    MappedFileLoad loader(path, options);
    if (encoding == "UTF-8") // 他の文字コードは、16MB ごとにしか取り消しを調べない
        CHECK(loader.run(cancel).status == TextIoStatus::Cancelled);

    // 別の文字コードで上書きし、別のファイルにも保存する
    TextFormat other = loaded.format;
    other.encoding = encoding == "UTF-16LE" ? "UTF-8" : "UTF-16LE";
    CHECK(save(b, path, other).ok());
    CHECK(readFile(path) == encode(other.encoding, b.text()) && b.text() == "zyx" + old);
    const QString second = directory.filePath(QStringLiteral("second.txt"));
    CHECK(save(b, second, loaded.format).ok());
    CHECK(readFile(second) == encode(encoding, b.text()));
    b.assign("done");
    CHECK(!b.isMapped() && !b.isFileChanged() && b.encoding().empty() && files().size() == 1);
    CHECK(QFile::remove(second) && QFile::remove(path)); // もう参照していない
}

// ISO-2022-JP: 編集した継ぎ目を含めて保存し、切り替えた参照先から読める
void testStateful(Tester &t, const QTemporaryDir &directory)
{
    const QString path = directory.filePath(QStringLiteral("jis.txt"));
    const std::string encoding = "ISO-2022-JP";
    std::string bytes;
    while (bytes.size() < 60000)
        bytes += "x\x1B$B\x46\x7C\x4B\x5C\x38\x6C\x1B(Ba\r\n\x1B$B\x46\x7C\x1B(B\n";
    bytes += "\x1B$B\x46\x7C\x1B(B";
    std::mt19937 random(9);
    for (int round = 0; round < 10; ++round) {
        CHECK(writeFile(path, bytes));
        MappedFileBuffer b;
        EncodedMemoryBuffer reference;
        TextLoadOptions options;
        options.encoding = encoding;
        const TextIoResult loaded = load(b, path, options);
        CHECK(loaded.ok() && b.encoding() == encoding
              && TextFileIo(path).load(reference, options).ok());
        for (int step = 0; step < 4; ++step) {
            for (int i = 0; i < 30; ++i) {
                // 終わりのエスケープシーケンスの後にも入力する
                TextOffset at = i == 0 ? b.size() : static_cast<TextOffset>(random() % b.size());
                TextOffset end = std::min<TextOffset>(at + random() % 20, b.size());
                while (!b.isCharBoundary(at))
                    --at;
                while (!b.isCharBoundary(end))
                    ++end;
                const char *text = random() % 3 == 0 ? "" : random() % 2 ? "入力" : "z";
                b.replace(at, end - at, text);
                reference.replace(at, end - at, text);
            }
            MappedFileSave save(b, path, loaded.format);
            CHECK(save.run().ok());
            save.finish();
            QByteArray expected;
            CHECK(encodeText(b, loaded.format, expected).ok());
            QFile file(path);
            CHECK(file.open(QIODevice::ReadOnly) && file.readAll() == expected);
            CHECK(b.text() == reference.text());
            Utf8MemoryBuffer again;
            CHECK(TextFileIo(path).load(again, options).ok() && again.text() == reference.text());
        }
    }
}

} // namespace

void testMapped(Tester &t)
{
    testCounting(t);
    QTemporaryDir directory;
    CHECK(directory.isValid());
    testLoading(t, directory);
    for (const char *encoding : {"UTF-8", "Shift_JIS", "UTF-16LE"})
        testSaving(t, directory, encoding);
    testStateful(t, directory);
}

// 環境変数 IGUSA_TEST_LARGE_MB でファイルの大きさを変えられる
void measureMapped(Tester &t)
{
    using Clock = std::chrono::steady_clock;
    const auto run = [&](const std::string &name, auto function) {
        const auto start = Clock::now();
        function();
        const auto elapsed = std::chrono::duration<double, std::milli>(Clock::now() - start);
        t.result.log += "mapped: " + name + ": " + std::to_string(elapsed.count()) + " ms\n";
    };
    const int megabytes = std::max(1, qEnvironmentVariableIntValue("IGUSA_TEST_LARGE_MB"));
    const std::int64_t target = (megabytes > 1 ? megabytes : 300) * 1024LL * 1024;
    QTemporaryDir directory;
    const QString path = directory.filePath(QStringLiteral("large.txt"));
    {
        std::string block;
        while (block.size() < 8u * 1024 * 1024)
            block += "The quick brown fox jumps over the lazy dog / 日本語のテキストを表示する\n";
        QFile file(path);
        CHECK(file.open(QIODevice::WriteOnly));
        while (file.size() < target
               && file.write(block.data(), static_cast<qint64>(block.size())) > 0) {
            file.flush();
        }
    }
    auto owned = std::make_unique<MappedFileBuffer>();
    MappedFileBuffer &b = *owned;
    TextEditorEngine e(std::move(owned), std::make_unique<QtTextRenderer>());
    e.resize(1000, 800);
    TextFormat format;
    run("load " + std::to_string(target / 1024 / 1024) + " MB", [&] {
        const TextIoResult result = load(b, path);
        CHECK(result.ok());
        format = result.format;
    });
    CHECK(b.isMapped());
    t.result.log += std::to_string(b.lineCount()) + " lines\n";
    run("10000 line lookups", [&] {
        std::mt19937_64 random(1);
        std::int64_t sum = 0;
        for (int i = 0; i < 10000; ++i)
            sum += b.lineStart(static_cast<std::int64_t>(random() % b.lineCount()));
        CHECK(sum > 0);
    });
    run("paint at 100 places", [&] {
        for (int i = 0; i < 100; ++i) {
            e.scrollTo(0, static_cast<double>(b.lineCount()) * i / 101 * 14);
            e.grab();
        }
    });
    run("1000 edits", [&] {
        const TextOffset at = b.lineStart(b.lineCount() / 2);
        e.setSelection({at, at});
        for (int i = 0; i < 1000; ++i)
            e.insertText("x");
    });
    run("search to the end, no match", [&] {
        SearchQuery query;
        query.pattern = "no such text";
        const auto result = RegexTextSearch().findNext(b, query, 0, false, {});
        CHECK(result.matches.empty());
    });
    run("save", [&] { CHECK(save(b, path, format).ok()); });
    run("edit and paint after save", [&] {
        e.insertText("y");
        e.grab();
    });
    b.assign("");
}
