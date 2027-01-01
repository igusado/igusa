// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "tester.h"

#include "common/hexview.h"
#include "compound_editor/compoundwindow.h"
#include "io/charactercodec.h"
#include "io/textcodec.h"

#include <igusado/igusa/buffer/utf8memorybuffer.h>
#include <igusado/igusa/decoration/inlineobjects.h>
#include <igusado/igusa/editor/compoundtexteditor.h>

#include <QCoreApplication>
#include <QFile>
#include <QImage>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMenuBar>
#include <QPixmap>
#include <QTemporaryDir>

#include <random>

using namespace igusado::igusa;

namespace {

const char sjis[] = "\x93\xFA\x96\x7B\x8C\xEA text\r\n\x83\x5C\x95\x5C\r\n"; // 日本語・ソ表

HexDocument document(const std::string &text, const std::string &encoding = "UTF-8")
{
    Utf8MemoryBuffer buffer;
    buffer.assign(text);
    return *HexDocument::fromText(buffer, encoding);
}

// 編集した部分をテキストに書き戻し、全体を変換した結果と比べる
bool sameAsWhole(const HexDocument &edited, const std::string &original)
{
    std::size_t invalidAt = 0;
    const auto edits = edited.textEdits(invalidAt);
    std::string expected;
    for (std::size_t at = 0; at < edited.size();) {
        const HexDocument::Character c = edited.characterAt(at);
        if (c.text.empty())
            return !edits && invalidAt == at;
        expected += c.text;
        at += c.length;
    }
    if (!edits)
        return false;
    std::string text = original;
    for (auto edit = edits->rbegin(); edit != edits->rend(); ++edit) {
        text.replace(static_cast<std::size_t>(edit->offset), static_cast<std::size_t>(edit->length),
                     edit->text);
    }
    return text == expected;
}

void testDocument(Tester &t)
{
    HexDocument d = document("aあb");
    CHECK(d.bytes() == "aあb" && !d.isModified());
    CHECK(d.characterStart(3) == 1 && d.characterAt(1).text == "あ" && d.characterStart(4) == 4);
    d.replace(3, 1, "\x84"); // あ → い
    std::size_t invalidAt = 0;
    auto edits = d.textEdits(invalidAt);
    CHECK(edits && edits->size() == 1 && edits->front().offset == 1 && edits->front().length == 3
          && edits->front().text == "い");
    d.replace(1, 1, "x");
    CHECK(!d.textEdits(invalidAt) && invalidAt == 2);
    CHECK(d.undo() == 1 && d.undo() == 3 && !d.canUndo() && d.bytes() == "aあb");
    CHECK(d.changes().empty());
    CHECK(d.redo() == 3 && d.bytes() == "aいb");

    // 離れた編集は、間のテキストに触らない
    HexDocument far = document("0123456789");
    far.replace(1, 1, "x");
    far.replace(8, 1, "yz");
    edits = far.textEdits(invalidAt);
    CHECK(edits && edits->size() == 2 && (*edits)[0].offset == 1 && (*edits)[1].offset == 8
          && (*edits)[1].text == "yz");

    const HexDocument s = document("日本語 ソ表", "Shift_JIS");
    CHECK(s.size() == 11 && s.characterStart(1) == 0 && s.characterStart(8) == 7);
    CHECK(s.textOffset(4) == 6 && s.byteOffset(6) == 4 && s.byteOffset(7) == 4);
    CHECK(s.replacement(0, 2, "表")->bytes == "\x95\x5C" && !s.replacement(0, 0, "👍"));
    Utf8MemoryBuffer emoji;
    emoji.assign("👍");
    CHECK(!HexDocument::fromText(emoji, "Shift_JIS"));
    // 同じ文字を表す別のバイト列に変えたことも、編集として扱う (∵ の 81E6 と 879A)
    HexDocument twin = document("a∵", "Shift_JIS");
    twin.replace(1, 2, "\x87\x9A");
    edits = twin.textEdits(invalidAt);
    CHECK(!edits || (edits->size() == 1 && edits->front().text == "∵"
                     && edits->front().bytes.bytes == "\x87\x9A"));
    const HexDocument u = document("a😀b", "UTF-16LE");
    CHECK(u.size() == 8 && u.characterStart(5) == 2 && u.characterStart(3) == 2
          && u.characterStart(6) == 6 && u.characterAt(2).length == 4);
}

void testRandom(Tester &t)
{
    std::mt19937 random(2468);
    const std::string text = "日本語 abc\r\nソ表 é 0123\nかな漢字の続く行です。終わり\n";
    bool same = true;
    bool starts = true;
    bool history = true;
    int valid = 0;
    for (const char *encoding :
         {"UTF-8", "Shift_JIS", "EUC-JP", "UTF-16LE", "UTF-16BE", "UTF-32LE"}) {
        std::string source = text;
        if (encoding != std::string("UTF-8") && std::string(encoding).find("UTF") != 0)
            source.erase(source.find("é"), 2);
        const HexDocument original = document(source, encoding);
        for (int round = 0; round < 400; ++round) {
            HexDocument d = original;
            const int count = 1 + static_cast<int>(random() % 5);
            for (int i = 0; i < count; ++i) {
                // 半分は、別の所の文字を写す (正しい文字になりやすい)
                std::string bytes;
                std::size_t at = random() % (d.size() + 1);
                std::size_t length = random() % 4;
                if (random() % 4) {
                    at = d.characterStart(at);
                    length = at < d.size() ? d.characterAt(at).length : 0;
                    const std::size_t from
                        = original.characterStart(random() % original.size());
                    bytes = original.bytes().substr(from, original.characterAt(from).length);
                } else {
                    for (std::size_t n = random() % 4; n > 0; --n)
                        bytes += static_cast<char>(random());
                }
                d.replace(at, length, bytes, random() % 3 == 0);
            }
            same = same && sameAsWhole(d, source);
            std::size_t invalidAt = 0;
            valid += d.textEdits(invalidAt).has_value();
            // 途中から数えた文字の先頭が、初めから数えたものと同じ
            for (std::size_t at = 0; at < d.size();) {
                const std::size_t next = std::min(at + d.characterAt(at).length, d.size());
                for (std::size_t i = at; i < next; ++i)
                    starts = starts && d.characterStart(i) == at;
                at = next;
            }
            const std::string bytes = d.bytes();
            while (d.canUndo())
                d.undo();
            history = history && d.bytes() == original.bytes();
            while (d.canRedo())
                d.redo();
            history = history && d.bytes() == bytes;
        }
    }
    CHECK(same);
    CHECK(starts);
    CHECK(history);
    CHECK(valid > 500 && valid < 2400);
}

void key(QWidget &widget, int code, Qt::KeyboardModifiers modifiers = Qt::NoModifier,
         const QString &text = {})
{
    QKeyEvent event(QEvent::KeyPress, code, modifiers, text);
    QCoreApplication::sendEvent(&widget, &event);
}

void type(QWidget &widget, const QString &text)
{
    for (const QChar c : text)
        key(widget, 0, Qt::NoModifier, QString(c));
}

void testViewInput(Tester &t)
{
    HexView view(document("0123456789abcdefghij"));
    view.resize(900, 300);
    type(view, QStringLiteral("4"));
    CHECK(view.document().bytes()[0] == 0x40 && view.caret() == 0);
    type(view, QStringLiteral("1zF")); // z は無視する
    CHECK(view.document().bytes().substr(0, 2) == "A\xF1" && view.caret() == 1);
    view.undo();
    CHECK(view.document().bytes()[1] == '1');
    view.undo(); // 2桁で1回
    CHECK(view.document().bytes()[0] == '0');
    view.redo();
    CHECK(view.document().bytes()[0] == 'A');
    view.undo();

    view.setCaret(0);
    key(view, Qt::Key_Down);
    CHECK(view.caret() == 16);
    key(view, Qt::Key_End, Qt::ControlModifier);
    CHECK(view.caret() == 20);
    type(view, QStringLiteral("7A")); // 末尾では追加
    CHECK(view.document().size() == 21 && view.document().bytes().back() == 'z');
    key(view, Qt::Key_Backspace);
    CHECK(view.document().size() == 20);

    key(view, Qt::Key_Home, Qt::ControlModifier);
    key(view, Qt::Key_Insert);
    type(view, QStringLiteral("58"));
    CHECK(view.insertMode() && view.document().bytes().substr(0, 3) == "X01" && view.caret() == 1);
    key(view, Qt::Key_Right, Qt::ShiftModifier);
    key(view, Qt::Key_Right, Qt::ShiftModifier);
    CHECK(view.selectedText() == QStringLiteral("30 31"));
    CHECK(!view.insertText(QStringLiteral("123")) && view.insertText(QStringLiteral("59 0x5a,")));
    CHECK(view.document().bytes().substr(0, 4) == "XYZ2");
    key(view, Qt::Key_Insert);

    // 文字欄
    key(view, Qt::Key_Tab);
    CHECK(view.pane() == HexView::Pane::Text);
    view.setCaret(0);
    type(view, QStringLiteral("q"));
    CHECK(view.document().bytes()[0] == 'q');
    CHECK(!view.insertText(QStringLiteral("あ")));
    CHECK(!view.testAttribute(Qt::WA_InputMethodEnabled));
    view.setDecodesText(true);
    CHECK(view.testAttribute(Qt::WA_InputMethodEnabled));
    QInputMethodEvent commit;
    commit.setCommitString(QStringLiteral("あ"));
    QCoreApplication::sendEvent(&view, &commit);
    CHECK(view.document().bytes().substr(0, 5) == "qあ3" && view.caret() == 4);
    view.setCaret(1);
    view.setCaret(4, true);
    CHECK(view.selectedText() == QStringLiteral("あ"));
    view.setReadOnly(true);
    const std::string bytes = view.document().bytes();
    type(view, QStringLiteral("z"));
    key(view, Qt::Key_Delete);
    CHECK(view.document().bytes() == bytes);
}

QByteArray readAll(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("(open failed)");
}

void testWindow(Tester &t)
{
    QTemporaryDir directory;
    const QString path = directory.filePath(QStringLiteral("a.txt"));
    const QByteArray original(sjis);
    for (const BufferKind kind : {BufferKind::Utf8, BufferKind::Encoded, BufferKind::Mapped}) {
        {
            QFile file(path);
            CHECK(file.open(QIODevice::WriteOnly) && file.write(original) == original.size());
        }
        CompoundWindow window;
        window.initialize(kind);
        window.resize(900, 300);
        CHECK(window.openFile(path));
        TextEditorEngine &editor = window.editor();
        const std::string text = editor.buffer().text();
        const TextOffset line = editor.buffer().lineStart(1);
        editor.setSelection({line, line});
        CHECK(window.setHexMode(true) && window.hexView());
        HexView *view = window.hexView();
        const bool raw = kind != BufferKind::Utf8;
        CHECK(view->document().encoding() == (raw ? "Shift_JIS" : "UTF-8"));
        CHECK(view->document().bytes() == (raw ? original.toStdString() : text));
        CHECK(view->caret() == static_cast<std::size_t>(original.indexOf('\n') + 1)
              || !raw);
        CHECK(!window.menuBar()->actions().last()->isEnabled());

        // 何も変えなければ、テキストも変わらない
        CHECK(window.setHexMode(false) && !window.hexView() && !editor.history().isModified());
        CHECK(editor.selection().caret == line && window.menuBar()->actions().last()->isEnabled());

        // 離れた2か所の編集が、1回の Undo になる
        CHECK(window.setHexMode(true));
        view = window.hexView();
        const std::size_t end = view->document().size();
        view->setCaret(0);
        CHECK(view->insertText(raw ? QStringLiteral("83 5C") : QStringLiteral("E3 82 BD")));
        view->setCaret(end);
        CHECK(view->insertText(QStringLiteral("7A")));
        CHECK(window.isWindowModified() && !editor.history().isModified());
        CHECK(window.setHexMode(false) && editor.history().isModified());
        CHECK(editor.buffer().text() == "ソ" + text.substr(3) + "z");
        editor.undo();
        CHECK(editor.buffer().text() == text && !editor.history().canUndo());

        // 16進エディタのまま保存する
        editor.redo();
        CHECK(window.setHexMode(true));
        view = window.hexView();
        view->setCaret(view->document().size() - 1);
        CHECK(view->insertText(QStringLiteral("79")));
        CHECK(window.save() && window.hexView() == view && !window.isWindowModified());
        CHECK(readAll(path) == QByteArray("\x83\x5C") + original.mid(2) + "y");

        // バッファを変えても16進エディタのまま
        CHECK(window.setBufferKind(raw ? BufferKind::Utf8 : BufferKind::Encoded));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        CHECK(window.hexView()
              && window.hexView()->document().encoding() == (raw ? "UTF-8" : "Shift_JIS"));
        window.hexView()->setDecodesText(true);
        const QString images = qEnvironmentVariable("IGUSA_TEST_IMAGE_DIR");
        const QPixmap image = window.grab();
        if (!images.isEmpty()) {
            CHECK(image.save(images + (raw ? QStringLiteral("/hex-utf8.png")
                                           : QStringLiteral("/hex-sjis.png"))));
        }
    }
}

// 離れた所の編集では、行の中の画像が消えない
void testObject(Tester &t)
{
    CompoundWindow window;
    window.initialize();
    auto &editor = static_cast<CompoundTextEditor &>(window.editor());
    editor.insertText("abc");
    QImage image(20, 20, QImage::Format_ARGB32);
    image.fill(Qt::red);
    editor.insertObject(std::make_shared<ImageObject>(image));
    editor.insertText("def");
    const auto redPixels = [&] {
        const QImage shot = editor.grab().toImage();
        int count = 0;
        for (int y = 0; y < shot.height(); ++y) {
            for (int x = 0; x < shot.width(); ++x)
                count += shot.pixelColor(x, y) == QColor(Qt::red);
        }
        return count;
    };
    const int before = redPixels();
    CHECK(before > 0);
    CHECK(window.setHexMode(true));
    HexView *view = window.hexView();
    view->setCaret(0);
    CHECK(view->insertText(QStringLiteral("58")));
    view->setCaret(view->document().size() - 1);
    CHECK(view->insertText(QStringLiteral("59")));
    CHECK(window.setHexMode(false) && editor.buffer().text() == "Xbc\uFFFCdeY");
    CHECK(redPixels() == before);
    while (editor.history().canUndo())
        editor.undo();
}

// 元の文字コードのまま持つバッファでは、保持しているバイト列そのものを見て書き換える
void testRawBuffer(Tester &t)
{
    QTemporaryDir directory;
    const QString path = directory.filePath(QStringLiteral("raw.txt"));
    for (const BufferKind kind : {BufferKind::Encoded, BufferKind::Mapped}) {
        {
            QFile file(path);
            CHECK(file.open(QIODevice::WriteOnly) && file.write("\x81\xE6 abc\r\n") == 8);
        }
        EditorWindow window;
        window.initialize(kind);
        CHECK(window.openFile(path));
        TextEditorEngine &editor = window.editor();
        const auto held = [&] {
            std::string bytes;
            editor.buffer().visitEncoded(0, editor.buffer().size(), "Shift_JIS",
                                         [&](const EncodedChunk &chunk) {
                                             bytes += chunk.encoded ? std::string(chunk.data)
                                                                    : "(UTF-8)";
                                         });
            return bytes;
        };
        editor.setSelection({4, 4});
        editor.insertText("ソ");
        CHECK(held().find("(UTF-8)") != std::string::npos);
        CHECK(window.setHexMode(true));
        // 入力した部分も、バッファの中で変換される
        CHECK(held() == "\x81\xE6 \x83\x5C" "abc\r\n"
              && window.hexView()->document().bytes() == held());
        window.hexView()->setCaret(0);
        CHECK(window.hexView()->insertText(QStringLiteral("87 9A")));
        const std::string wanted = window.hexView()->document().bytes();
        CHECK(window.setHexMode(false) && held() == wanted && editor.buffer().text(0, 3) == "∵");
        editor.undo();
        CHECK(!static_cast<EncodedMemoryBuffer &>(editor.buffer()).encodeEdits());
        CHECK(held().substr(0, 2) == "\x81\xE6");
        editor.redo();
        CHECK(held() == wanted);
        CHECK(window.setHexMode(true) && window.hexView()->document().bytes() == wanted);
        CHECK(window.save() && readAll(path).toStdString() == wanted && held() == wanted);
        CHECK(window.openFile(path) && window.hexView()->document().bytes() == wanted);
    }
}

// ISO-2022-JP のバイト列をランダムに書き換え、バッファに書き戻すと同じバイト列になること
void testStatefulHex(Tester &t)
{
    const std::string encoding = "ISO-2022-JP";
    const std::vector<std::string> parts = {
        "a", "\n", "\x1B$B\x46\x7C\x1B(B" "b", "\x1B$B\x46\x7C\x4B\x5C\n", "\x1B(J\x5C\x1B(B" "c"};
    std::mt19937 random(7);
    int applied = 0;
    int rejected = 0;
    bool same = true;
    bool starts = true;
    for (int i = 0; i < 4000; ++i) {
        std::string bytes;
        for (std::size_t n = i % 400 == 0 ? 3000 : random() % 12; n > 0; --n)
            bytes += parts[random() % parts.size()];
        bytes += "\x1B$B\x46\x7C\x1B(B";
        EncodedMemoryBuffer buffer;
        TextLoadOptions options;
        options.encoding = encoding;
        if (!decodeText(bytes, options, buffer).ok() || buffer.encoding() != encoding) {
            same = false;
            break;
        }
        // 一部だけを取り込む
        TextOffset from = random() % 2 ? 0 : static_cast<TextOffset>(random() % buffer.size());
        TextOffset to = random() % 2 ? buffer.size() : from + static_cast<TextOffset>(
            random() % (buffer.size() - from + 1));
        while (!buffer.isCharBoundary(from))
            --from;
        while (!buffer.isCharBoundary(to))
            ++to;
        const TextOffset originalSize = buffer.size();
        HexDocument d = *HexDocument::fromText(buffer, encoding, from, to - from);
        const auto address = static_cast<std::size_t>(d.address());
        same = same && bytes.substr(address, d.size()) == d.bytes();
        for (std::size_t n = random() % 3 + 1; n > 0; --n) {
            const std::size_t at = random() % (d.size() + 1);
            const std::vector<std::string> inserted = {
                "", "a", "\x46\x7C", "\x1B$B", "\x1B(B", "\x1B$B\x4B\x5C\x1B(B", "\n", "\x80"};
            d.replace(at, random() % 5, inserted[random() % inserted.size()]);
        }
        // 文字の先頭は、最初から数えたものと同じ
        for (std::size_t at = 0; at < d.size() && d.size() < 200;) {
            const std::size_t next = std::min(at + d.characterAt(at).length, d.size());
            for (std::size_t p = at; p < next; ++p)
                starts = starts && d.characterStart(p) == at;
            at = next;
        }
        std::size_t invalidAt = 0;
        const auto edits = d.textEdits(invalidAt);
        if (!edits) {
            ++rejected;
            starts = starts && invalidAt <= d.size();
            continue;
        }
        EditHistory history(buffer);
        for (auto edit = edits->rbegin(); edit != edits->rend(); ++edit)
            history.replaceEncoded(from + edit->offset, edit->length, edit->text, edit->bytes);
        TextFormat format;
        format.encoding = encoding;
        QByteArray saved;
        const bool ok = encodeText(buffer, format, saved).ok();
        // 一部だけのときは、後ろとの継ぎ目でエスケープシーケンスを補うことがある
        if (from == 0 && to == originalSize) {
            std::string end;
            int state = 0;
            characterCodec(encoding)->decode(d.bytes(), d.size() * 3, end, state);
            if (state == 0 && !end.empty()) {
                ++applied;
                same = same && ok && saved.toStdString() == d.bytes();
            }
        }
        same = same && ok;
        while (history.canUndo())
            history.undo();
        same = same && encodeText(buffer, format, saved).ok() && saved.toStdString() == bytes;
        if (!same) {
            t.result.log += "original " + QByteArray::fromStdString(bytes).toHex(' ').toStdString()
                + "\nedited   " + QByteArray::fromStdString(d.bytes()).toHex(' ').toStdString()
                + "\nsaved    " + saved.toHex(' ').toStdString() + "\n";
            break;
        }
    }
    CHECK(same && starts);
    CHECK(applied > 200 && rejected > 200);
    t.result.log += "ISO-2022-JP hex: " + std::to_string(applied) + " applied, "
        + std::to_string(rejected) + " rejected\n";

    // 文字欄への入力では、必要なエスケープシーケンスだけを補う
    Utf8MemoryBuffer source;
    source.assign("a日本b");
    const auto typed = [&](std::size_t at, const char *text) {
        HexView view(*HexDocument::fromText(source, encoding));
        view.setPane(HexView::Pane::Text);
        view.setDecodesText(true);
        key(view, Qt::Key_Insert);
        view.setCaret(at);
        CHECK(view.insertText(QString::fromUtf8(text)));
        std::size_t invalidAt = 0;
        CHECK(view.document().textEdits(invalidAt).has_value());
        return view.document().bytes();
    };
    CHECK(source.size() == 8);
    CHECK(typed(6, "漢") == "a\x1B$B\x46\x7C\x34\x41\x4B\x5C\x1B(Bb");
    CHECK(typed(6, "z") == "a\x1B$B\x46\x7C\x1B(Bz\x1B$B\x4B\x5C\x1B(Bb");
    CHECK(typed(1, "漢") == "a\x1B$B\x34\x41\x1B$B\x46\x7C\x4B\x5C\x1B(Bb");
    CHECK(typed(1, "z") == "az\x1B$B\x46\x7C\x4B\x5C\x1B(Bb");
    CHECK(typed(11, "漢") == "a\x1B$B\x46\x7C\x4B\x5C\x34\x41\x1B(Bb");
    CHECK(typed(12, "漢") == "a\x1B$B\x46\x7C\x4B\x5C\x1B(Bb\x1B$B\x34\x41\x1B(B");
}

// 選択範囲を、切り替えるたびに引き継ぐ
void testSelection(Tester &t)
{
    EditorWindow window;
    window.initialize();
    TextEditorEngine &editor = window.editor();
    editor.history().replace(0, 0, "aあいb\n");
    const auto roundTrip = [&](TextSelection selection) {
        editor.setSelection(selection);
        window.setHexMode(true);
        const HexView *view = window.hexView();
        const bool same = static_cast<TextOffset>(view->anchor()) == selection.anchor
            && static_cast<TextOffset>(view->caret()) == selection.caret;
        window.setHexMode(false);
        return same && editor.selection() == selection;
    };
    CHECK(roundTrip({1, 7}) && roundTrip({7, 1}) && roundTrip({4, 4}));
    const auto fromHex = [&](std::size_t anchor, std::size_t caret) {
        window.setHexMode(true);
        window.hexView()->setSelection(anchor, caret);
        window.setHexMode(false);
        return editor.selection();
    };
    CHECK(fromHex(1, 4) == TextSelection{1, 4});
    CHECK(fromHex(2, 5) == TextSelection{1, 7}); // 文字の途中は広げる
    CHECK(fromHex(5, 2) == TextSelection{7, 1});
    CHECK(fromHex(5, 5) == TextSelection{4, 4});
    // 編集した後も、選んだ所が合う
    window.setHexMode(true);
    window.hexView()->setSelection(0, 1);
    CHECK(window.hexView()->insertText(QStringLiteral("58")));
    window.hexView()->setSelection(4, 7);
    window.setHexMode(false);
    CHECK(editor.selectedText() == QStringLiteral("い"));
    while (editor.history().canUndo())
        editor.undo();
}

// 大きなテキストは、カーソルの前後だけを取り込む
void testRange(Tester &t)
{
    QTemporaryDir directory;
    const QString path = directory.filePath(QStringLiteral("big.txt"));
    std::string text;
    for (int i = 0; i < 3000; ++i)
        text += "日本 " + std::to_string(i) + "\n";
    const std::string sjisText = document(text, "Shift_JIS").bytes();
    for (const BufferKind kind : {BufferKind::Utf8, BufferKind::Encoded, BufferKind::Mapped}) {
        {
            QFile file(path);
            CHECK(file.open(QIODevice::WriteOnly)
                  && file.write(QByteArray::fromStdString(sjisText)) > 0);
        }
        EditorWindow window;
        window.initialize(kind);
        window.resize(900, 300);
        CHECK(window.openFile(path));
        window.setHexLimit(1000);
        TextEditorEngine &editor = window.editor();
        std::string expected = text;
        // 前の方で入力した文字 (元の文字コードとは別に保持する) も、アドレスに数える
        editor.history().replace(6, 0, "かな");
        expected.insert(6, "かな");
        const bool raw = kind != BufferKind::Utf8;
        const std::string encoding = raw ? "Shift_JIS" : "UTF-8";
        std::string whole = document(expected, encoding).bytes();
        const auto matches = [&] {
            const HexDocument &d = window.hexView()->document();
            const auto at = static_cast<std::size_t>(d.address());
            return d.encoding() == encoding && d.size() <= 1000 && d.size() > 500
                && whole.compare(at, d.size(), d.bytes()) == 0;
        };
        const auto size = static_cast<TextOffset>(expected.size());
        for (const TextOffset line : {0, 1, 40, 1500, 1501, 1502, 2990, 3000}) {
            const TextOffset caret = editor.buffer().lineStart(line);
            const TextSelection selection{std::min(caret + 3, size), caret};
            editor.setSelection(selection);
            CHECK(window.setHexMode(true) && matches());
            const HexView &view = *window.hexView();
            CHECK(view.selectedText().size() == (line == 3000 ? 0 : raw ? 5 : 8));
            window.grab();
            CHECK(window.setHexMode(false) && editor.selection() == selection);
        }
        // 取り込んだ範囲より広い選択は、何もしなければそのまま残る
        editor.selectAll();
        const TextSelection all = editor.selection();
        CHECK(window.setHexMode(true) && matches());
        CHECK(window.setHexMode(false) && editor.selection() == all);

        // 途中の範囲の編集
        const TextOffset at = editor.buffer().lineStart(1500);
        editor.setSelection({at, at});
        CHECK(window.setHexMode(true));
        HexView *view = window.hexView();
        CHECK(view->insertText(raw ? QStringLiteral("83 5C") : QStringLiteral("E3 82 BD")));
        view->setCaret(view->document().size() - 1);
        const std::size_t last = view->document().address() + view->document().size() - 1;
        const QString shown = qEnvironmentVariable("IGUSA_TEST_IMAGE_DIR");
        view->setSelection(view->caret() - 40, view->caret());
        if (!shown.isEmpty()) {
            CHECK(window.grab().save(shown + (raw ? QStringLiteral("/hexrange-sjis.png")
                                                  : QStringLiteral("/hexrange-utf8.png"))));
        }
        view->setCaret(view->document().size() - 1);
        view->cut(); // 選択がないので何もしない
        expected.replace(static_cast<std::size_t>(at), 3, "ソ");
        whole = document(expected, encoding).bytes();
        CHECK(window.save() && matches() && window.hexView() == view);
        CHECK(readAll(path).toStdString() == document(expected, "Shift_JIS").bytes());
        CHECK(view->document().address() + view->caret() == last);
        CHECK(window.setHexMode(false) && editor.buffer().text() == expected);
    }
}

} // namespace

void testHex(Tester &t)
{
    testDocument(t);
    testRandom(t);
    testViewInput(t);
    testWindow(t);
    testObject(t);
    testRawBuffer(t);
    testStatefulHex(t);
    testSelection(t);
    testRange(t);
}
