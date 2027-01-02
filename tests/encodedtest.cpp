// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "tester.h"

#include "io/charactercodec.h"
#include "io/charsetconverter.h"
#include "io/textcodec.h"

#include <igusado/igusa/buffer/edithistory.h>
#include <igusado/igusa/buffer/encodedmemorybuffer.h>
#include <igusado/igusa/buffer/utf8memorybuffer.h>
#include <igusado/igusa/editor/texteditorengine.h>
#include <igusado/igusa/io/textencoding.h>
#include <igusado/igusa/render/qttextrenderer.h>

#include <QByteArray>
#include <QString>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <random>
#include <thread>

using namespace igusado::igusa;

namespace {

std::string encode(const std::string &encoding, const std::string &text)
{
    return CharsetEncoder(encoding).encode(QString::fromStdString(text)).toStdString();
}

TextIoResult load(ITextBuffer &buffer, const std::string &encoding, const std::string &bytes)
{
    TextLoadOptions options;
    options.encoding = encoding;
    return decodeText(bytes, options, buffer);
}

std::string save(Tester &t, const ITextReader &reader, const std::string &encoding)
{
    TextFormat format;
    format.encoding = encoding;
    QByteArray bytes;
    CHECK(encodeText(reader, format, bytes).ok());
    return bytes.toStdString();
}

// 2つの読み取りの結果が、どの位置でも同じこと
void compareReaders(Tester &t, const ITextReader &a, const ITextReader &b, std::mt19937 &random)
{
    CHECK(a.size() == b.size() && a.lineCount() == b.lineCount());
    CHECK(a.text() == b.text());
    bool ok = true;
    for (int i = 0; i < 200; ++i) {
        const auto at = static_cast<TextOffset>(random() % (a.size() + 1));
        const auto length = static_cast<std::int64_t>(random() % 5000);
        const auto line = static_cast<std::int64_t>(random() % a.lineCount());
        ok = ok && a.lineAt(at) == b.lineAt(at) && a.isCharBoundary(at) == b.isCharBoundary(at)
            && a.lineStart(line) == b.lineStart(line) && a.lineEnd(line) == b.lineEnd(line)
            && a.text(at, length) == b.text(at, length);
    }
    CHECK(ok);
}

// すべての文字を読み込んで保存すると、同じバイト列になること
void testAllCharacters(Tester &t)
{
    for (const std::string encoding : {"Shift_JIS", "EUC-JP", "GBK", "Big5", "EUC-KR",
                                       "windows-1252", "ISO-8859-1", "UTF-16LE", "UTF-16BE",
                                       "UTF-32LE", "UTF-32BE"}) {
        const ICharacterCodec *codec = characterCodec(encoding);
        CHECK(codec && codec->name() == encoding && characterCodec(encoding) == codec);
        if (!codec)
            continue;
        std::string bytes;
        std::int64_t count = 0;
        if (encoding.rfind("UTF", 0) == 0) {
            std::string text;
            for (const char *part : {"a", "é", "日", "😀", "\r\n", "\uFFFD", "\uE000"})
                text += part;
            bytes = encode(encoding, text);
        } else {
            // 1〜3バイトの全ての並びのうち、1文字になるもの
            std::string text;
            const auto add = [&](const std::string &code) {
                if (codec->decode(code, 4, text) == code.size() && !text.empty()) {
                    bytes += code;
                    ++count;
                    return true;
                }
                return false;
            };
            for (int a = 0; a < 256; ++a) {
                const std::string one(1, static_cast<char>(a));
                if (add(one))
                    continue;
                for (int b = 0; b < 256; ++b) {
                    const std::string two = one + static_cast<char>(b);
                    if (add(two) || encoding != "EUC-JP" || a != 0x8F)
                        continue;
                    for (int c = 0; c < 256; ++c)
                        add(two + static_cast<char>(c));
                }
            }
        }
        EncodedMemoryBuffer kept;
        const TextIoResult result = load(kept, encoding, bytes);
        CHECK(result.ok() && kept.encoding() == encoding);
        CHECK(save(t, kept, encoding) == bytes);
        CHECK(save(t, *kept.snapshot(), encoding) == bytes);
        Utf8MemoryBuffer converted;
        CHECK(load(converted, encoding, bytes).ok());
        CHECK(converted.text() == kept.text());
        // UTF-8 に変換するバッファでは、変わる文字や保存できない文字がある (参考のために数える)
        TextFormat format;
        format.encoding = encoding;
        QByteArray again;
        std::string changes = "cannot be saved";
        if (encodeText(converted, format, again).ok()) {
            std::int64_t changed = 0;
            for (std::size_t i = 0; i < std::min<std::size_t>(again.size(), bytes.size()); ++i)
                changed += again[static_cast<qsizetype>(i)] != bytes[i];
            changes = std::to_string(changed) + " bytes changed";
        }
        t.result.log += encoding + ": " + std::to_string(count) + " characters, "
            + changes + " by the UTF-8 buffer\n";
        // 別の文字コードでの保存は、変換した結果になる
        CHECK(save(t, kept, "UTF-16LE") == encode("UTF-16LE", kept.text()));
    }
}

void testFallback(Tester &t)
{
    CHECK(!characterCodec("ISO-2022-JP-2") && !characterCodec("UTF-8")
          && !characterCodec("UTF-16"));
    CHECK(!characterCodec("no-such-encoding"));
    EncodedMemoryBuffer b;
    const std::string bytes = encode("ISO-2022-JP-2", "日本 abc\n");
    CHECK(load(b, "ISO-2022-JP-2", bytes).ok());
    CHECK(b.encoding().empty() && b.text() == "日本 abc\n");
    CHECK(save(t, b, "ISO-2022-JP-2") == bytes);

    // 変換表に入らない4バイトの文字も読み書きできる
    const std::string four = "a\x94\x39\xFC\x36\xC8\xD5";
    CHECK(load(b, "GB18030", four).ok() && b.text() == "a😀日");
    CHECK(save(t, b, "GB18030") == four);
    // EUC-JP の補助漢字は、使えない環境 (macOS) ではエラーになる。別の文字として読まない
    const std::string supplementary = "a\x8F\xB0\xA1\x8E\xB1";
    b.assign("");
    if (load(b, "EUC-JP", supplementary).ok())
        CHECK(b.text() == "a丂ｱ" && save(t, b, "EUC-JP") == supplementary);
    else
        CHECK(CharsetEncoder("EUC-JP").encode(QStringLiteral("丂")).isEmpty());

    // text と合わないバイト列は使わない
    CHECK(b.assignEncoded("abc", "Shift_JIS", "abd") == EditResult::Ok);
    CHECK(b.encoding().empty() && b.text() == "abd");
    CHECK(b.assignEncoded("abc", "Shift_JIS", "abcd") == EditResult::Ok && b.text() == "abcd");
    CHECK(b.assignEncoded("abc", "Shift_JIS", "\xFF") == EditResult::InvalidUtf8);
    CHECK(b.text() == "abcd");
    CHECK(b.assignEncoded("abc", "Shift_JIS", "abc") == EditResult::Ok);
    CHECK(b.encoding() == "Shift_JIS");
    CHECK(b.assignEncoded("", "Shift_JIS", "") == EditResult::Ok);
    CHECK(b.size() == 0 && b.lineCount() == 1);

    // 不正なバイト
    CHECK(load(b, "Shift_JIS", "a\xFF\xFF").status == TextIoStatus::DecodeFailed);
    TextLoadOptions options;
    options.encoding = "Shift_JIS";
    options.replaceInvalid = true;
    CHECK(decodeText("a\xFF\xFF", options, b).replacedInvalid && b.encoding().empty());

    // 表せない文字も入力できて、保存のときにエラーになる
    CHECK(load(b, "Shift_JIS", encode("Shift_JIS", "日本")).ok());
    CHECK(b.insert(3, "😀") == EditResult::Ok && b.text() == "日😀本");
    QByteArray saved;
    TextFormat format;
    format.encoding = "Shift_JIS";
    CHECK(encodeText(b, format, saved).status == TextIoStatus::EncodeFailed);
    CHECK(save(t, b, "UTF-16LE") == encode("UTF-16LE", "日😀本"));
    CHECK(b.assign("x") == EditResult::Ok && b.encoding().empty());

    // BOM は、バッファには入らず、保存で付く
    const std::string withBom = "\xFF\xFE" + encode("UTF-16LE", "日本\n");
    const TextIoResult result = decodeText(withBom, {}, b);
    CHECK(result.ok() && result.format.bom && b.encoding() == "UTF-16LE" && b.text() == "日本\n");
    CHECK(encodeText(b, result.format, saved).ok() && saved.toStdString() == withBom);
}

// ランダムな編集の結果を、UTF-8 のバッファと、1文字ずつのバイト列と比べる
void testEncodedEdits(Tester &t, const std::string &encoding, std::vector<std::string> parts)
{
    std::mt19937 random(77);
    struct Unit
    {
        std::string text;
        std::string bytes;
    };
    std::vector<Unit> model;
    const auto units = [&](std::size_t count) {
        std::vector<Unit> result;
        for (std::size_t i = 0; i < count; ++i) {
            const std::string &part = parts[random() % parts.size()];
            result.push_back({part, encode(encoding, part)});
        }
        return result;
    };
    const auto join = [](const auto &list, std::string Unit::*member) {
        std::string result;
        for (const Unit &unit : list)
            result += unit.*member;
        return result;
    };
    model = units(6000);
    // Shift_JIS では、変換し直すと変わるコードも混ぜる
    if (encoding == "Shift_JIS") {
        for (std::size_t i = 0; i < model.size(); i += 7)
            model[i] = {"∵", "\x87\x9A"};
    }
    EncodedMemoryBuffer b;
    Utf8MemoryBuffer reference;
    CHECK(load(b, encoding, join(model, &Unit::bytes)).ok() && b.encoding() == encoding);
    reference.assign(join(model, &Unit::text));
    compareReaders(t, b, reference, random);
    std::vector<std::pair<std::shared_ptr<const ITextReader>, std::shared_ptr<const ITextReader>>>
        snapshots;
    for (int i = 0; i < 1500; ++i) {
        const std::size_t at = random() % (model.size() + 1);
        const std::size_t count = random() % 3 ? 0 : std::min<std::size_t>(model.size() - at,
                                                                         random() % 40);
        const auto inserted = units(random() % 200 == 0 ? 3000 : random() % 5);
        const auto first = model.begin() + static_cast<std::ptrdiff_t>(at);
        const auto last = first + static_cast<std::ptrdiff_t>(count);
        TextOffset offset = 0;
        for (auto it = model.begin(); it != first; ++it)
            offset += static_cast<TextOffset>(it->text.size());
        std::int64_t length = 0;
        for (auto it = first; it != last; ++it)
            length += static_cast<std::int64_t>(it->text.size());
        const std::string text = join(inserted, &Unit::text);
        CHECK(b.replace(offset, length, text) == EditResult::Ok);
        CHECK(reference.replace(offset, length, text) == EditResult::Ok);
        model.insert(model.erase(first, last), inserted.begin(), inserted.end());
        if (i % 100 == 0) {
            compareReaders(t, b, reference, random);
            CHECK(save(t, b, encoding) == join(model, &Unit::bytes));
            snapshots.emplace_back(b.snapshot(), reference.snapshot());
        }
    }
    CHECK(save(t, b, encoding) == join(model, &Unit::bytes));
    for (const auto &entry : snapshots)
        compareReaders(t, *entry.first, *entry.second, random);
}

void testEncodedThread(Tester &t)
{
    std::string text;
    while (text.size() < 200000)
        text += "日本語 text\r\n";
    EncodedMemoryBuffer b;
    CHECK(load(b, "Shift_JIS", encode("Shift_JIS", text)).ok());
    const auto snapshot = b.snapshot();
    std::atomic<bool> stop{false};
    std::atomic<bool> same{true};
    std::vector<std::thread> readers;
    for (int i = 0; i < 2; ++i) {
        readers.emplace_back([&] {
            do {
                if (snapshot->text() != text)
                    same = false;
            } while (!stop);
        });
    }
    for (int i = 0; i < 20000; ++i)
        b.insert(9 + i, "y");
    stop = true;
    for (std::thread &reader : readers)
        reader.join();
    CHECK(same);
}

// エディタに組み込んで使えること
void testEncodedEditor(Tester &t)
{
    auto owned = std::make_unique<EncodedMemoryBuffer>();
    EncodedMemoryBuffer &b = *owned;
    TextEditorEngine e(std::move(owned), std::make_unique<QtTextRenderer>());
    e.resize(300, 200);
    const std::string bytes = "\x87\x9A\r\n" + encode("Shift_JIS", "日本語\r\n");
    CHECK(load(b, "Shift_JIS", bytes).ok());
    e.setLineEnding(LineEnding::CrLf);
    e.setSelection({5, 5}); // 2行目の先頭
    e.insertText("ソ\n");
    CHECK(save(t, b, "Shift_JIS")
          == "\x87\x9A\r\n" + encode("Shift_JIS", "ソ\r\n日本語\r\n"));
    e.undo();
    CHECK(save(t, b, "Shift_JIS") == bytes);
}

// 保持しているのが、すべて encoding のバイト列かどうか
bool allEncoded(const ITextReader &reader, const std::string &encoding)
{
    bool all = true;
    reader.visitEncoded(0, reader.size(), encoding,
                        [&all](const EncodedChunk &chunk) { all = all && chunk.encoded; });
    return all;
}

// 同じ文字を表す複数のバイト列を、編集・Undo・保存を通して区別する
void testExactBytes(Tester &t)
{
    // ∵ の標準のコードは 81E6 で、879A は変換し直すと変わる
    const std::string bytes = "a\x87\x9A\x81\xE6z\r\n";
    EncodedMemoryBuffer b;
    CHECK(load(b, "Shift_JIS", bytes).ok() && b.text() == "a∵∵z\r\n");
    const auto firstBytes = [&b](TextOffset offset, std::int64_t length) {
        const EncodedText bytes = b.nonstandardBytes(offset, length);
        return bytes.parts.empty() ? std::string("(none)") : bytes.parts.front().bytes;
    };
    CHECK(firstBytes(1, 3) == "\x87\x9A"
          && b.nonstandardBytes(4, 3).empty());
    CHECK(firstBytes(0, 8) == "a\x87\x9A\x81\xE6z"
          && b.nonstandardBytes(7, 3).empty());
    EditHistory history(b);
    history.replace(0, b.size(), "");
    history.undo();
    CHECK(save(t, b, "Shift_JIS") == bytes && allEncoded(b, "Shift_JIS"));
    // 続けて消しても、まとめて戻る
    for (const TextOffset at : {4, 1})
        history.replace(at, 3, "", EditKind::Backspace);
    CHECK(b.text() == "az\r\n");
    while (history.canUndo())
        history.undo();
    CHECK(save(t, b, "Shift_JIS") == bytes);

    CHECK(history.replaceEncoded(4, 3, "∵", "\x87\x9A") == EditResult::Ok);
    const std::string changed = "a\x87\x9A\x87\x9Az\r\n";
    CHECK(save(t, b, "Shift_JIS") == changed);
    history.undo();
    CHECK(save(t, b, "Shift_JIS") == bytes);
    history.redo();
    CHECK(save(t, b, "Shift_JIS") == changed);
    // 表せない文字と一緒に消しても、元のバイト列に戻る
    history.replace(4, 0, "😀");
    history.replace(0, b.size(), "");
    history.undo();
    history.undo();
    CHECK(save(t, b, "Shift_JIS") == changed);
    // 合わないバイト列は使わない
    CHECK(history.replaceEncoded(0, 1, "b", "c") == EditResult::Ok && b.text().front() == 'b');
    CHECK(history.replaceEncoded(2, 1, "b", "b") == EditResult::NotCharBoundary);
    CHECK(history.replaceEncoded(0, 99, "b", "b") == EditResult::OutOfRange);

    // 入力した部分を、テキストを変えずに変換する
    history.replace(1, 0, "入力");
    CHECK(!allEncoded(b, "Shift_JIS"));
    const std::string text = b.text();
    const std::string saved = save(t, b, "Shift_JIS");
    const std::uint64_t revision = b.revision();
    CHECK(!b.encodeEdits() && allEncoded(b, "Shift_JIS") && b.revision() == revision);
    CHECK(b.text() == text && save(t, b, "Shift_JIS") == saved);
    history.replace(1, 0, "か😀");
    CHECK(b.encodeEdits() == std::optional<TextOffset>(4) && b.text().substr(1, 7) == "か😀");
    while (history.canUndo())
        history.undo();
    CHECK(save(t, b, "Shift_JIS") == bytes && !b.encodeEdits());
}

// ランダムな編集を Undo で戻すと、バイト列も元に戻る
void testExactUndo(Tester &t)
{
    std::mt19937 random(135);
    std::string bytes;
    while (bytes.size() < 30000) {
        bytes += std::vector<std::string>{"a", "\n", "\x87\x9A", "\x81\xE6",
                                          "\x93\xFA"}[random() % 5];
    }
    EncodedMemoryBuffer b;
    const bool loaded = load(b, "Shift_JIS", bytes).ok();
    CHECK(loaded);
    if (!loaded)
        return;
    EditHistory history(b);
    std::vector<std::string> states;
    for (int i = 0; i < 300; ++i) {
        states.push_back(save(t, b, "Shift_JIS"));
        TextOffset at = static_cast<TextOffset>(random() % b.size());
        TextOffset end = std::min<TextOffset>(at + random() % 300, b.size());
        while (!b.isCharBoundary(at))
            --at;
        while (!b.isCharBoundary(end))
            ++end;
        if (random() % 2)
            history.replace(at, end - at, random() % 2 ? "x日∵" : "");
        else
            history.replaceEncoded(at, end - at, "∵y", "\x87\x9Ay");
        if (random() % 10 == 0)
            CHECK(!b.encodeEdits() && allEncoded(b, "Shift_JIS"));
    }
    const std::string last = save(t, b, "Shift_JIS");
    bool same = true;
    for (auto state = states.rbegin(); state != states.rend(); ++state) {
        if (save(t, b, "Shift_JIS") == *state)
            continue; // 何も変わらなかった編集
        history.undo();
        same = same && save(t, b, "Shift_JIS") == *state;
    }
    CHECK(same && save(t, b, "Shift_JIS") == bytes);
    while (history.canRedo())
        history.redo();
    CHECK(save(t, b, "Shift_JIS") == last);
}

// --- 状態を持つ文字コード (ISO-2022-JP) ---

#define KANJI "\x1B$B"
#define ASCII "\x1B(B"

// Qt か OS の変換器で変換する。不正なら nullopt
std::optional<std::string> converterDecode(const std::string &bytes)
{
    CharsetDecoder decoder("ISO-2022-JP");
    const QString text
        = decoder.decode(QByteArrayView(bytes.data(), static_cast<qsizetype>(bytes.size())));
    if (decoder.hasError() || text.contains(QChar::ReplacementCharacter))
        return std::nullopt;
    return text.toStdString();
}

// 変換の結果が変換器と同じこと。どの文字の境目で分けても、続きを変換できること
void testStatefulCodec(Tester &t)
{
    const ICharacterCodec *codec = characterCodec("ISO-2022-JP");
    CHECK(codec && codec->isStateful() && characterCodec("csISO2022JP"));
    if (!codec)
        return;
    const std::vector<std::string> parts = {
        "a", "|", "\n", "\r", "\t", " ", "\x46\x7C", "\x4B\x5C", "\x30\x21", "\x7E\x7E", ASCII,
        KANJI, "\x1B$@", "\x1B(J", "\x1B(I", "\x1B$(D", "\x1B%G", "\x1B", "\x80", "F"};
    std::mt19937 random(2022);
    std::int64_t valid = 0;
    bool same = true;
    bool splits = true;
    for (int i = 0; i < 60000; ++i) {
        std::string bytes;
        for (std::size_t n = random() % 7; n > 0; --n)
            bytes += parts[random() % (random() % 3 ? 14 : parts.size())];
        std::string text;
        int state = 0;
        const bool ok = codec->decode(bytes, 1000, text, state) == bytes.size();
        const std::optional<std::string> expected = converterDecode(bytes);
        // 変換器より厳しいのはよい (UTF-8 に変換して保持するだけなので)
        if (ok && (!expected || *expected != text)) {
            same = false;
            t.result.log += "differs: " + QByteArray::fromStdString(bytes).toHex(' ').toStdString()
                + "\n";
        }
        if (!ok)
            continue;
        ++valid;
        for (std::size_t limit = 0; limit <= text.size(); ++limit) {
            std::string first;
            std::string second;
            int middle = 0;
            const std::size_t length = codec->decode(bytes, limit, first, middle);
            splits = splits
                && codec->decode(std::string_view(bytes).substr(length), 1000, second, middle)
                        + length == bytes.size()
                && first + second == text && middle == state;
        }
    }
    CHECK(same && splits && valid > 5000);
    t.result.log += "ISO-2022-JP: " + std::to_string(valid) + " valid sequences\n";
}

void testStatefulBuffer(Tester &t)
{
    const std::string encoding = "ISO-2022-JP";
    const std::string bytes = "x" KANJI "\x46\x7C\x4B\x5C\x38\x6C" ASCII "a\r\n";
    EncodedMemoryBuffer b;
    CHECK(load(b, encoding, bytes).ok() && b.encoding() == encoding && b.text() == "x日本語a\r\n");
    CHECK(save(t, b, encoding) == bytes);
    EditHistory history(b);
    const auto edit = [&](TextOffset at, std::int64_t length, const char *text,
                          const std::string &expected) {
        history.replace(at, length, text);
        CHECK(save(t, b, encoding) == expected);
        history.undo();
        CHECK(save(t, b, encoding) == bytes);
        history.redo();
        CHECK(save(t, b, encoding) == expected);
        // 入力した部分をバッファの中で変換しても、同じになる
        CHECK(!b.encodeEdits() && allEncoded(b, encoding) && save(t, b, encoding) == expected);
        history.undo();
        CHECK(save(t, b, encoding) == bytes);
    };
    // 漢字の間への英字、漢字の間への漢字
    edit(4, 0, "b", "x" KANJI "\x46\x7C" ASCII "b" KANJI "\x4B\x5C\x38\x6C" ASCII "a\r\n");
    edit(4, 0, "漢", "x" KANJI "\x46\x7C\x34\x41\x4B\x5C\x38\x6C" ASCII "a\r\n");
    // エスケープシーケンスの前後の文字を消す
    edit(1, 3, "", "x" KANJI "\x4B\x5C\x38\x6C" ASCII "a\r\n");
    edit(7, 3, "", "x" KANJI "\x46\x7C\x4B\x5C" ASCII "a\r\n");
    edit(10, 3, "", "x" KANJI "\x46\x7C\x4B\x5C\x38\x6C" ASCII);
    edit(1, 9, "", "xa\r\n");
    edit(0, 4, "", KANJI "\x4B\x5C\x38\x6C" ASCII "a\r\n");

    // 1文字ずつ消しても、1回の Undo で元のバイト列に戻る
    for (TextOffset at = 11; at > 0; at = at > 10 || at < 2 ? at - 1 : at - 3) {
        history.replace(at > 10 || at < 2 ? at - 1 : at - 3, at > 10 || at < 2 ? 1 : 3, "",
                        EditKind::Backspace);
    }
    CHECK(b.text() == "\r\n");
    history.undo();
    CHECK(!history.canUndo() && save(t, b, encoding) == bytes);
    for (const std::int64_t length : {1, 3, 3, 3, 1})
        history.replace(0, length, "", EditKind::DeleteForward);
    CHECK(b.text() == "\r\n");
    history.undo();
    CHECK(!history.canUndo() && save(t, b, encoding) == bytes);

    // 終わりのエスケープシーケンスの後に続けて入力する (並ぶと不正になる)
    CHECK(load(b, encoding, KANJI "\x46\x7C" ASCII).ok());
    b.insert(3, "本");
    CHECK(save(t, b, encoding) == KANJI "\x46\x7C\x4B\x5C" ASCII);
    // ASCII に戻さずに終わるファイルは、編集しなければそのまま
    CHECK(load(b, encoding, "a" KANJI "\x46\x7C").ok());
    CHECK(save(t, b, encoding) == "a" KANJI "\x46\x7C");
    b.insert(4, "z");
    CHECK(save(t, b, encoding) == "a" KANJI "\x46\x7C" ASCII "z");
    // 新しく書き出すときは ASCII に戻す
    Utf8MemoryBuffer converted;
    converted.assign("日");
    CHECK(save(t, converted, encoding) == KANJI "\x46\x7C" ASCII);

    // 表せない文字
    CHECK(load(b, encoding, bytes).ok());
    b.insert(4, "😀");
    CHECK(b.encodeEdits() == std::optional<TextOffset>(4));
    QByteArray saved;
    TextFormat format;
    format.encoding = encoding;
    CHECK(encodeText(b, format, saved).status == TextIoStatus::EncodeFailed);
}

// ランダムな編集の結果を UTF-8 のバッファと比べ、Undo でバイト列も戻ることを確かめる
void testStatefulEdits(Tester &t)
{
    const std::string encoding = "ISO-2022-JP";
    std::mt19937 random(50);
    const std::vector<std::string> parts = {"a", "\n", "\r\n", "日", "本語", "¥", "word ", "漢"};
    const std::vector<std::string> source = {
        "a", "\n", KANJI "\x46\x7C" ASCII "b", KANJI "\x46\x7C\x4B\x5C\n",
        "\x1B$@\x46\x7C" ASCII "c", "\x1B(J\x5C" ASCII "d", "\x1B(I\x31\x32\r\n",
        KANJI "\x46\x7C" KANJI "\x4B\x5C" ASCII "e"};
    for (int round = 0; round < 12; ++round) {
        std::string bytes;
        for (int i = round % 3 ? 40 : 4000; i > 0; --i)
            bytes += source[random() % source.size()];
        if (round % 4 == 0)
            bytes += KANJI "\x46\x7C";
        EncodedMemoryBuffer b;
        CHECK(load(b, encoding, bytes).ok() && b.encoding() == encoding);
        CHECK(save(t, b, encoding) == bytes);
        Utf8MemoryBuffer reference;
        reference.assign(b.text());
        EditHistory history(b);
        std::vector<std::string> states;
        bool same = true;
        for (int i = 0; i < 150; ++i) {
            states.push_back(save(t, b, encoding));
            same = same && converterDecode(states.back()) == std::optional<std::string>(b.text());
            TextOffset at = static_cast<TextOffset>(random() % (b.size() + 1));
            TextOffset end
                = std::min<TextOffset>(at + (random() % 3 ? random() % 12 : 0), b.size());
            while (!b.isCharBoundary(at))
                --at;
            while (!b.isCharBoundary(end))
                ++end;
            const std::string text
                = at == end || random() % 2 ? parts[random() % parts.size()] : "";
            CHECK(history.replace(at, end - at, text) == EditResult::Ok);
            reference.replace(at, end - at, text);
        }
        const std::string last = save(t, b, encoding);
        CHECK(same && b.text() == reference.text());
        compareReaders(t, b, reference, random);
        for (auto state = states.rbegin(); state != states.rend(); ++state) {
            const std::string before = save(t, b, encoding);
            history.undo();
            const std::string undone = save(t, b, encoding);
            if (same && undone != *state && undone.size() < 400) {
                const auto hex = [](const std::string &bytes) {
                    return QByteArray::fromStdString(bytes).toHex(' ').toStdString() + "\n";
                };
                t.result.log += "expected " + hex(*state) + "undone   " + hex(undone) + "edited   "
                    + hex(before);
            }
            same = same && undone == *state;
        }
        CHECK(same && !history.canUndo() && save(t, b, encoding) == bytes);
        while (history.canRedo())
            history.redo();
        CHECK(save(t, b, encoding) == last);
        // バッファの中での変換は、保存するバイト列を変えない
        CHECK(!b.encodeEdits() && allEncoded(b, encoding));
        CHECK(save(t, b, encoding) == last);
    }
}

void testTextEncoding(Tester &t)
{
    CHECK(!TextEncoding::find("ISO-2022-KR") && !TextEncoding::find("no such encoding"));
    const std::string text = "aソ日本\r\n語b\nｱ漢字 c";
    std::mt19937 random(7);
    for (const char *name : {"UTF-8", "UTF-16LE", "UTF-16BE", "UTF-32LE", "Shift_JIS", "EUC-JP",
                             "ISO-2022-JP"}) {
        const std::optional<TextEncoding> encoding = TextEncoding::find(name);
        CHECK(encoding.has_value());
        if (!encoding)
            continue;
        const bool stateful = encoding->isStateful();
        CHECK(encoding->name() == name && stateful == (std::string(name) == "ISO-2022-JP"));
        // ISO-2022-JP には半角カナがない
        std::string source = text;
        if (stateful)
            source.erase(source.find("ｱ"), 3);

        Utf8MemoryBuffer buffer;
        buffer.assign(source);
        const auto whole = encoding->encode(buffer, 0, buffer.size());
        CHECK(whole && whole->address == 0 && whole->startState == 0);
        if (!whole)
            continue;
        CHECK(whole->bytes == encode(name, source));
        std::string decoded;
        int state = 0;
        CHECK(encoding->decode(whole->bytes, source.size(), decoded, state) == whole->bytes.size());
        CHECK(decoded == source && state == 0);

        // 途中だけを変換しても、全体を変換した結果の一部になる
        const TextOffset from = 4;
        const TextOffset to = buffer.offsetAt({1, 3});
        const auto part = encoding->encode(buffer, from, to - from);
        CHECK(part.has_value());
        if (part) {
            state = part->startState;
            encoding->decode(part->bytes, source.size(), decoded, state);
            CHECK(decoded == buffer.text(from, to - from));
            CHECK(part->address > 0 && part->address < whole->bytes.size());
        }

        // テキストの変換。両端の状態をつなぐと、全体を変換した形になる
        const std::optional<EncodedPart> japanese = encoding->encode("日本");
        CHECK(japanese.has_value());
        if (japanese) {
            std::string bytes(encoding->switchState(0, japanese->startState));
            bytes += japanese->bytes;
            bytes += encoding->switchState(japanese->endState, 0);
            buffer.assign("日本");
            const auto expected = encoding->encode(buffer, 0, buffer.size());
            CHECK(expected && bytes == expected->bytes);
        }
        CHECK(encoding->switchState(0, 0).empty());
        const bool unicode = std::string(name).rfind("UTF", 0) == 0;
        CHECK(encoding->encode("😀").has_value() == unicode);

        // 文字の先頭。先頭から1文字ずつ進んだ結果と比べる。壊れたバイト列でも同じ
        bool same = true;
        for (int i = 0; i < 200; ++i) {
            std::string bytes = whole->bytes + whole->bytes;
            // 状態のない文字コードは近くだけを調べるので、正しいバイト列で比べる
            for (int j = 0; stateful && j < i % 5; ++j)
                bytes[random() % bytes.size()] = "\x1B$B(J\n!a\x80"[random() % 9];
            std::size_t start = 0;
            int expected = 0;
            for (std::size_t position = 0; position < bytes.size(); ++position) {
                int next = expected;
                const std::size_t length = encoding->characterAt(bytes, start, next).length;
                if (start + length <= position) {
                    start += length;
                    expected = next;
                }
                int found = 0;
                same = same && encoding->characterStart(bytes, position, 0, found) == start
                    && found == expected;
            }
        }
        CHECK(same);
        // 終わりより後ろを渡しても、範囲の外を読まない
        state = 0;
        CHECK(encoding->characterStart(whole->bytes, whole->bytes.size() + 9, 0, state)
              == whole->bytes.size());
        state = 0;
        CHECK(encoding->characterAt(whole->bytes, whole->bytes.size() + 9, state).text.empty());
    }
}

} // namespace

void testEncoded(Tester &t)
{
    testAllCharacters(t);
    testFallback(t);
    testEncodedEdits(t, "Shift_JIS", {"a", "\n", "\r\n", "\r", "日本", "ソ", "ｱ", "word "});
    std::vector<std::string> eucParts = {"a", "\n", "\r", "日本", "ｱ"};
    CharsetEncoder eucEncoder("EUC-JP");
    eucEncoder.encode(QStringLiteral("丂"));
    if (!eucEncoder.hasError()) // macOS では補助漢字を使えない
        eucParts.push_back("丂");
    testEncodedEdits(t, "EUC-JP", eucParts);
    testEncodedEdits(t, "UTF-16BE", {"a", "\n", "\r\n", "é", "日本", "😀"});
    testEncodedThread(t);
    testEncodedEditor(t);
    testExactBytes(t);
    testExactUndo(t);
    testStatefulCodec(t);
    testStatefulBuffer(t);
    testStatefulEdits(t);
    testTextEncoding(t);
}

void measureEncoded(Tester &t)
{
    using Clock = std::chrono::steady_clock;
    const auto run = [&](const std::string &name, auto function) {
        const auto start = Clock::now();
        function();
        const auto elapsed = std::chrono::duration<double, std::milli>(Clock::now() - start);
        t.result.log += name + ": " + std::to_string(elapsed.count()) + " ms\n";
    };
    std::string text;
    while (text.size() < 50u * 1024 * 1024)
        text += "The quick brown fox jumps over the lazy dog / 日本語のテキストを表示する\n";
    const std::string bytes = encode("Shift_JIS", text);
    text = {};
    run("Windows-31J table", [&] { CHECK(characterCodec("windows-31j")); });
    EncodedMemoryBuffer kept;
    Utf8MemoryBuffer converted;
    run("Shift_JIS load, converted", [&] { CHECK(load(converted, "Shift_JIS", bytes).ok()); });
    run("Shift_JIS load, kept", [&] { CHECK(load(kept, "Shift_JIS", bytes).ok()); });
    CHECK(!kept.encoding().empty());
    for (ITextBuffer *b : {static_cast<ITextBuffer *>(&converted),
                           static_cast<ITextBuffer *>(&kept)}) {
        const std::string name = b == &kept ? "kept: " : "converted: ";
        run(name + "read all", [&] { CHECK(b->text().size() > 0); });
        run(name + "10000 line lookups + inserts", [&] {
            std::mt19937 random(1);
            for (int i = 0; i < 10000; ++i) {
                const auto line = static_cast<std::int64_t>(random() % b->lineCount());
                b->insert(b->lineStart(line), "x");
            }
        });
        run(name + "save", [&] { save(t, *b, "Shift_JIS"); });
        TextEditorEngine e(b == &kept ? std::unique_ptr<ITextBuffer>(new EncodedMemoryBuffer)
                                      : std::unique_ptr<ITextBuffer>(new Utf8MemoryBuffer),
                           std::make_unique<QtTextRenderer>());
        e.resize(1000, 800);
        load(e.buffer(), "Shift_JIS", bytes);
        run(name + "paint x100", [&] {
            for (int i = 0; i < 100; ++i)
                e.grab();
        });
    }
}
