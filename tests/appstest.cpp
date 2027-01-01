// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "tester.h"

#include "common/colordialog.h"
#include "common/searchbar.h"
#include "compound_editor/compoundwindow.h"
#include "decoration/styleddecorations.h"
#include "markdown_editor/markdownwindow.h"
#include "styled_editor/styledwindow.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCoreApplication>
#include <QFile>
#include <QGuiApplication>
#include <QInputDialog>
#include <QKeyEvent>
#include <QMenuBar>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>

#include <typeinfo>

using namespace igusado::igusa;

namespace {

QByteArray readAll(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("(open failed)");
}

bool writeAll(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

// 削除を待っている前のエディタを消す
void deletePending()
{
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

template <typename Window, typename Editor>
void testWindow(Tester &t, const QTemporaryDir &directory, qsizetype menus)
{
    const QString path = directory.filePath(QStringLiteral("sample.txt"));
    const QByteArray original("\x93\xFA\x96\x7B\x8C\xEA text\r\n# x\r\n"); // Shift_JIS の「日本語」
    const BufferKind kinds[] = {BufferKind::Utf8, BufferKind::Encoded, BufferKind::Mapped};
    for (const BufferKind first : kinds) {
        CHECK(writeAll(path, original));
        Window window;
        window.initialize(first);
        CHECK(typeid(window.editor()) == typeid(Editor));
        CHECK(window.menuBar()->actions().size() == menus);
        CHECK(window.openFile(path));
        // 改行の種類の区別は、改行を表示しているときだけ選べる
        const auto action = [&window](const QString &text) {
            for (QAction *each : window.template findChildren<QAction *>()) {
                if (each->text().startsWith(text))
                    return each;
            }
            return static_cast<QAction *>(nullptr);
        };
        QAction *breaks = action(QStringLiteral("改行(&B)"));
        QAction *breakKinds = action(QStringLiteral("改行の種類を区別"));
        QAction *tabs = action(QStringLiteral("タブ(&I)"));
        QAction *stretch = action(QStringLiteral("タブの幅に伸ばす"));
        QAction *fullWidth = action(QStringLiteral("全角スペース"));
        QAction *controls = action(QStringLiteral("その他の制御コード"));
        QAction *endOfFile = action(QStringLiteral("ファイルの終わり"));
        CHECK(breaks && breakKinds && tabs && stretch && fullWidth && controls && endOfFile);
        if (breaks && breakKinds && tabs && stretch && fullWidth && controls && endOfFile) {
            fullWidth->trigger();
            controls->trigger();
            endOfFile->trigger();
            CHECK(!breakKinds->isEnabled());
            breaks->trigger();
            CHECK(breakKinds->isEnabled());
            breakKinds->trigger();
            tabs->trigger();
            stretch->trigger();
        }
        RenderOptions options = window.editor().renderOptions();
        CHECK(options.showLineBreaks && options.distinguishLineBreaks && options.showTabs);
        CHECK(options.tabMark == TabMark::Stretch);
        CHECK(options.showFullWidthSpaces && !options.showSpaces);
        CHECK(!options.showControlCharacters && options.showEndOfFile);
        options.showSpaces = true;
        window.editor().setRenderOptions(options);
        WrapSettings wrap;
        wrap.mode = WrapMode::Characters;
        wrap.characters = 5;
        window.editor().setWrapSettings(wrap);
        QByteArray expected = original;
        for (const BufferKind kind :
             {BufferKind::Encoded, BufferKind::Mapped, BufferKind::Utf8, first}) {
            CHECK(window.setBufferKind(kind) && window.bufferKind() == kind);
            deletePending();
            const ITextBuffer &buffer = window.editor().buffer();
            const auto *encoded = dynamic_cast<const EncodedMemoryBuffer *>(&buffer);
            const auto *mapped = dynamic_cast<const MappedFileBuffer *>(&buffer);
            CHECK((encoded != nullptr) == (kind != BufferKind::Utf8));
            CHECK((mapped != nullptr) == (kind == BufferKind::Mapped));
            CHECK(!encoded || encoded->encoding() == "Shift_JIS");
            CHECK(!mapped || mapped->isMapped());
            // 設定は引き継ぎ、ファイルは読み込み直す
            CHECK(window.editor().renderOptions().showSpaces);
            CHECK(window.editor().wrapSettings().characters == 5);
            CHECK(!window.editor().history().isModified());
            CHECK(buffer.lineText(0).find("日本語 text") != std::string::npos);
            window.editor().insertText("a");
            expected.prepend('a');
            CHECK(window.editor().history().isModified());
            CHECK(window.save() && readAll(path) == expected);
            CHECK(!window.editor().history().isModified());
            window.editor().grab();
        }
    }
    // 名前のないテキストは引き継ぐ。変更があっても尋ねない
    Window window;
    window.initialize();
    window.editor().insertText("無題\n");
    const std::string text = window.editor().buffer().text();
    CHECK(window.setBufferKind(BufferKind::Mapped));
    CHECK(!text.empty() && window.editor().buffer().text() == text
          && window.editor().history().isModified());
    window.editor().undo(); // 閉じるときに尋ねられないように戻す
}

// 色の設定。変えるたびに知らせ、既定に戻せる
void testColors(Tester &t)
{
    RenderOptions options;
    options.caretColor = Qt::red;
    options.tabColumns = 7;
    ColorDialog dialog(options, QPalette(), nullptr);
    int changes = 0;
    QObject::connect(&dialog, &ColorDialog::changed, [&] { ++changes; });
    dialog.setColor(&RenderOptions::markBackgroundColor, Qt::green);
    dialog.setColor(&RenderOptions::markBackgroundColor, Qt::green);
    CHECK(changes == 1 && dialog.options().markBackgroundColor == QColor(Qt::green));
    const QString directory = qEnvironmentVariable("IGUSA_TEST_IMAGE_DIR");
    if (!directory.isEmpty())
        dialog.grab().save(directory + QStringLiteral("/colors.png"));
    int enabled = 0;
    for (const QToolButton *reset : dialog.findChildren<QToolButton *>())
        enabled += reset->isEnabled();
    CHECK(enabled == 2 && dialog.findChildren<QToolButton *>().size() == 17);
    dialog.resetAll();
    CHECK(changes == 2 && !dialog.options().markBackgroundColor.isValid());
    CHECK(!dialog.options().caretColor.isValid() && dialog.options().tabColumns == 7);
}

QAction *findAction(QWidget &window, const QString &text)
{
    for (QAction *action : window.findChildren<QAction *>()) {
        if (action->text() == text)
            return action;
    }
    return nullptr;
}

// 「色の設定」の取り消しと、背景の明るさに合わせたハイライトの色
template <typename Window> void testColorCommand(Tester &t)
{
    Window window;
    window.initialize();
    auto &editor = static_cast<StyledTextEditor &>(window.editor());
    QAction *choose = findAction(window, QStringLiteral("色の設定(&O)..."));
    QAction *cpp = findAction(window, QStringLiteral("C++ のハイライト(&H)"));
    CHECK(choose && cpp);
    if (!choose || !cpp)
        return;
    cpp->trigger();
    const auto keywordColor = [&] {
        std::vector<ISyntaxHighlighter::Token> tokens;
        const auto *styled
            = dynamic_cast<const StyledDecorations *>(&editor.document()->decorations());
        if (styled && styled->syntax.highlighter())
            styled->syntax.highlighter()->highlight("int", 0, tokens);
        return tokens.empty() ? QColor() : tokens.front().style.color;
    };
    const auto run = [&](bool accept) {
        bool opened = false;
        QTimer::singleShot(0, &window, [&] {
            auto *dialog = qobject_cast<ColorDialog *>(QApplication::activeModalWidget());
            opened = dialog != nullptr;
            if (dialog) {
                dialog->setColor(&RenderOptions::backgroundColor, QColor(20, 20, 40));
                dialog->setColor(&RenderOptions::textColor, Qt::white);
                CHECK(editor.renderOptions().textColor == QColor(Qt::white)); // すぐに反映する
                accept ? dialog->accept() : dialog->reject();
            }
        });
        choose->trigger();
        return opened;
    };
    RenderOptions options = editor.renderOptions();
    options.textColor = Qt::darkRed;
    options.backgroundColor = Qt::white;
    editor.setRenderOptions(options);
    const QColor light = keywordColor();
    CHECK(light.isValid() && run(false));
    CHECK(editor.renderOptions().textColor == QColor(Qt::darkRed));
    CHECK(editor.renderOptions().backgroundColor == QColor(Qt::white) && keywordColor() == light);
    CHECK(run(true) && editor.renderOptions().backgroundColor == QColor(20, 20, 40));
    const QColor dark = keywordColor();
    CHECK(dark.isValid() && dark != light && cpp->isChecked());
    // OS の配色が変わって、背景の明るさが変わったとき
    options.textColor = options.backgroundColor = QColor();
    editor.setRenderOptions(options);
    const QPalette original = QApplication::palette();
    // Qt が配色の変更を伝えるのは、exec() の間の、表示しているウィンドウだけ
    window.show();
    const auto applyPalette = [](const QPalette &palette) {
        QTimer::singleShot(0, qApp, [&palette] {
            QApplication::setPalette(palette);
            QCoreApplication::processEvents(); // 後から届く通知を待つ
            QCoreApplication::exit();
        });
        QApplication::exec();
    };
    for (const bool isDark : {false, true, false}) {
        QPalette palette = original;
        palette.setColor(QPalette::Base, isDark ? QColor(30, 30, 30) : QColor(Qt::white));
        applyPalette(palette);
        CHECK((editor.backgroundColor().lightness() < 128) == isDark);
        CHECK(keywordColor() == (isDark ? dark : light) && cpp->isChecked());
    }
    // ハイライトを切っているときは、付けない
    QAction *none = findAction(window, QStringLiteral("ハイライトなし(&N)"));
    CHECK(none);
    if (none) {
        none->trigger();
        QPalette palette = original;
        palette.setColor(QPalette::Base, QColor(30, 30, 30));
        applyPalette(palette);
        CHECK(!keywordColor().isValid() && none->isChecked());
    }
    applyPalette(original);
}

// 折り返しの幅を指定するダイアログ。取り消すと、設定もメニューのチェックも変わらない
template <typename Window> void testWrapCommand(Tester &t)
{
    Window window;
    window.initialize();
    QAction *width = findAction(window, QStringLiteral("ウィンドウの幅(&W)"));
    QAction *pixels = findAction(window, QStringLiteral("ピクセル数を指定(&P)..."));
    QAction *characters = findAction(window, QStringLiteral("文字数を指定(&C)..."));
    CHECK(width && pixels && characters);
    if (!width || !pixels || !characters)
        return;
    const QActionGroup *group = width->actionGroup();
    const QAction *none = group->checkedAction(); // 初めは折り返さない
    const auto run = [&](QAction &action, int value, bool accept) {
        bool opened = false;
        QTimer::singleShot(0, &window, [&] {
            auto *dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
            opened = dialog != nullptr;
            if (dialog) {
                dialog->setIntValue(value);
                accept ? dialog->accept() : dialog->reject();
            }
        });
        action.trigger();
        return opened;
    };
    const auto wrap = [&] { return window.editor().wrapSettings(); };
    const int defaultCharacters = wrap().characters;
    for (QAction *action : {pixels, characters}) {
        CHECK(run(*action, 123, false) && wrap().mode == WrapMode::None);
        CHECK(wrap().pixels == 0 && wrap().characters == defaultCharacters);
        CHECK(none && group->checkedAction() == none);
    }
    width->trigger();
    CHECK(run(*characters, 20, false) && wrap().mode == WrapMode::Pixels && wrap().pixels == 0);
    CHECK(group->checkedAction() == width);
    CHECK(run(*pixels, 300, true) && wrap().mode == WrapMode::Pixels && wrap().pixels == 300);
    CHECK(pixels->isChecked());
    CHECK(run(*pixels, 500, false) && wrap().pixels == 300 && pixels->isChecked());
    CHECK(run(*characters, 30, true) && wrap().mode == WrapMode::Characters);
    CHECK(wrap().characters == 30 && characters->isChecked());
}

// 折り返しとタブ位置の目安のメニュー
void testGuideMenus(Tester &t)
{
    EditorWindow window;
    window.initialize();
    const auto find = [&](const QString &menu, const QString &text) -> QAction * {
        for (QMenu *each : window.findChildren<QMenu *>()) {
            if (each->title() != menu)
                continue;
            for (QAction *action : each->actions()) {
                if (action->text() == text)
                    return action;
            }
        }
        return nullptr;
    };
    const QString wrap = QStringLiteral("折り返しの目安(&E)");
    const QString tab = QStringLiteral("タブ位置の目安(&U)");
    QAction *wrapLine = find(wrap, QStringLiteral("縦線(&L)"));
    QAction *wrapPosition = find(wrap, QStringLiteral("位置を半角の文字数で指定(&C)..."));
    QAction *tabArea = find(tab, QStringLiteral("1つおきの背景(&A)"));
    QAction *tabNone = find(tab, QStringLiteral("なし(&N)"));
    QAction *tabStyles = find(tab, QStringLiteral("線の種類(&T)"));
    CHECK(wrapLine && wrapPosition && tabArea && tabNone && tabStyles);
    if (!wrapLine || !wrapPosition || !tabArea || !tabNone || !tabStyles)
        return;
    const auto options = [&] { return window.editor().renderOptions(); };
    CHECK(tabNone->isChecked() && !tabStyles->isEnabled() && !wrapPosition->isEnabled());
    wrapLine->trigger();
    CHECK(options().wrapGuide == GuideShape::Line && options().tabGuide == GuideShape::None);
    CHECK(wrapPosition->isEnabled() && !tabStyles->isEnabled());
    tabArea->trigger();
    CHECK(options().tabGuide == GuideShape::Area && tabStyles->isEnabled());
    // 値を尋ねる項目。取り消すと、設定もチェックも変わらない
    QAction *fullWidth = find(wrap, QStringLiteral("位置を全角の文字数で指定(&Z)..."));
    const QString range = QStringLiteral("表示する範囲(&R)");
    QAction *noLimit = find(range, QStringLiteral("制限なし(&N)"));
    QAction *limit = find(range, QStringLiteral("行頭からのタブの数を指定(&C)..."));
    CHECK(fullWidth && noLimit && limit);
    // ダイアログを出すので、offscreen のときだけ試す
    if (fullWidth && noLimit && limit
        && QGuiApplication::platformName() == QStringLiteral("offscreen")) {
        const auto run = [&](QAction &action, int value, bool accept) {
            QTimer::singleShot(0, &window, [&] {
                auto *dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
                CHECK(dialog);
                if (dialog) {
                    dialog->setIntValue(value);
                    accept ? dialog->accept() : dialog->reject();
                }
            });
            action.trigger();
        };
        run(*fullWidth, 30, false);
        CHECK(options().wrapGuideUnit == GuideUnit::Characters && wrapPosition->isChecked());
        CHECK(options().wrapGuideCharacters == 80);
        run(*fullWidth, 30, true);
        CHECK(options().wrapGuideUnit == GuideUnit::FullWidthCharacters);
        CHECK(options().wrapGuideCharacters == 30 && fullWidth->isChecked());
        run(*limit, 5, false);
        CHECK(options().tabGuideCount == 0 && noLimit->isChecked());
        run(*limit, 5, true);
        CHECK(options().tabGuideCount == 5 && limit->isChecked());
        noLimit->trigger();
        CHECK(options().tabGuideCount == 0 && noLimit->isChecked());
    }
    // 分割した側は設定を引き継ぎ、メニューは操作しているエディタに合わせる
    window.setSplitMode(SplitMode::SideBySide);
    CHECK(window.editors().back()->renderOptions().wrapGuide == GuideShape::Line);
    tabNone->trigger();
    CHECK(options().tabGuide == GuideShape::None && !tabStyles->isEnabled());
}

template <typename Window, typename Editor> void testSplit(Tester &t)
{
    Window window;
    window.initialize();
    TextEditorEngine &first = window.editor();
    first.setLineEnding(LineEnding::Lf);
    first.insertText("one\ntwo\n");
    window.setSplitMode(SplitMode::SideBySide);
    CHECK(window.editors().size() == 2 && &window.editor() == &first);
    TextEditorEngine &second = *window.editors().back();
    CHECK(typeid(second) == typeid(Editor));
    CHECK(second.document() == first.document() && second.selection() == first.selection());

    // メニューは、操作しているエディタに働く
    QAction *readOnly = findAction(window, QStringLiteral("読み取り専用(&O)"));
    QAction *whitespace = findAction(window, QStringLiteral("半角スペース(&S)"));
    QAction *expandTabs = findAction(window, QStringLiteral("タブキーで空白を入力(&I)"));
    QAction *autoIndent = findAction(window, QStringLiteral("オートインデント(&N)"));
    CHECK(expandTabs && autoIndent);
    if (expandTabs && autoIndent) {
        expandTabs->trigger();
        autoIndent->trigger();
        CHECK(first.isTabExpanded() && !second.isTabExpanded());
        CHECK(first.isAutoIndent() && !second.isAutoIndent());
        window.setActiveEditor(second);
        CHECK(!expandTabs->isChecked() && !autoIndent->isChecked());
        window.setActiveEditor(first);
        CHECK(expandTabs->isChecked() && autoIndent->isChecked());
    }
    QAction *indent = findAction(window, QStringLiteral("インデント(&D)"));
    QAction *unindent = findAction(window, QStringLiteral("インデント解除(&E)"));
    CHECK(indent && unindent);
    if (indent && unindent) {
        const std::string before = first.buffer().text();
        indent->trigger();
        CHECK(first.buffer().text().size() == before.size() + 4); // 空白で字下げする
        unindent->trigger();
        CHECK(first.buffer().text() == before);
        CHECK(window.setHexMode(true) && !indent->isEnabled() && !unindent->isEnabled());
        CHECK(window.setHexMode(false) && indent->isEnabled() && unindent->isEnabled());
    }
    QAction *wrapNone = findAction(window, QStringLiteral("なし(&N)"));
    QAction *wrapWidth = findAction(window, QStringLiteral("ウィンドウの幅(&W)"));
    CHECK(readOnly && whitespace && wrapNone && wrapWidth);
    window.setActiveEditor(second);
    CHECK(&window.editor() == &second);
    readOnly->setChecked(true);
    whitespace->setChecked(true);
    wrapWidth->trigger();
    CHECK(second.isReadOnly() && !first.isReadOnly());
    CHECK(second.renderOptions().showSpaces && !first.renderOptions().showSpaces);
    CHECK(second.wrapSettings().mode == WrapMode::Pixels
          && first.wrapSettings().mode == WrapMode::None);
    window.setActiveEditor(first);
    CHECK(!readOnly->isChecked() && !whitespace->isChecked() && !wrapWidth->isChecked());
    CHECK(!first.isReadOnly() && second.isReadOnly()); // チェックを直しただけでは変わらない
    window.setActiveEditor(second);
    CHECK(readOnly->isChecked() && whitespace->isChecked() && wrapWidth->isChecked());
    readOnly->setChecked(false);

    // 片方での編集が、もう片方に出る
    second.setSelection({0, 0});
    second.insertText("zero\n");
    CHECK(first.buffer().text() == "zero\none\ntwo\n" && first.lineMap().rowCount() == 4);
    CHECK(first.selection().caret == 13 && window.isWindowModified());

    // 16進エディタの間は、両方とも隠れる
    CHECK(window.setHexMode(true));
    CHECK(first.isHidden() || first.parentWidget()->isHidden());
    window.setSplitMode(SplitMode::None); // この間は変えられない
    CHECK(window.editors().size() == 2);
    CHECK(window.setHexMode(false));
    CHECK(!first.parentWidget()->isHidden());

    // バッファを変えても、分割したまま
    window.setSplitMode(SplitMode::Stacked);
    CHECK(window.editors().size() == 2 && window.splitMode() == SplitMode::Stacked);
    CHECK(window.setBufferKind(BufferKind::Encoded));
    deletePending();
    CHECK(window.editors().size() == 2 && window.splitMode() == SplitMode::Stacked);
    CHECK(window.editors().front()->document() == window.editors().back()->document());
    CHECK(window.editor().buffer().text() == "zero\none\ntwo\n");

    // 分割をやめると、操作しているエディタが残る
    TextEditorEngine *kept = window.editors().back();
    window.setActiveEditor(*kept);
    window.setSplitMode(SplitMode::None);
    deletePending();
    CHECK(window.editors().size() == 1 && &window.editor() == kept);
    CHECK(kept->document()->views().size() == 1);
    kept->insertText("x");
    window.grab();
    while (kept->history().canUndo()) // 閉じるときに尋ねられないように戻す
        kept->undo();
    kept->history().markSaved();
}

// 部品を隠したときに、フォーカスがもう一方のエディタへ移らない
void testSplitFocus(Tester &t)
{
    StyledWindow window;
    window.initialize();
    window.setSplitMode(SplitMode::SideBySide);
    window.show();
    window.activateWindow();
    auto *bar = window.findChild<SearchBar *>();
    for (TextEditorEngine *editor : window.editors()) {
        editor->setFocus();
        QCoreApplication::processEvents();
        CHECK(editor->hasFocus() && &window.editor() == editor);
        bar->activate();
        QCoreApplication::processEvents();
        CHECK(!editor->hasFocus() && &window.editor() == editor);
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QCoreApplication::sendEvent(bar, &escape);
        CHECK(bar->isHidden() && editor->hasFocus() && &window.editor() == editor);
        CHECK(window.setHexMode(true));
        QCoreApplication::processEvents();
        CHECK(window.setHexMode(false));
        deletePending();
        QCoreApplication::processEvents();
        CHECK(editor->hasFocus() && &window.editor() == editor);
    }
    window.editors().front()->setFocus();
    window.setSplitMode(SplitMode::None);
    deletePending();
    CHECK(window.editor().hasFocus());
}

} // namespace

void testApps(Tester &t)
{
    // 画面に出さずに試すときだけ。ほかのウィンドウのフォーカスを奪わない
    if (QGuiApplication::platformName() == QStringLiteral("offscreen")) {
        testSplitFocus(t);
        testColorCommand<StyledWindow>(t);
        testColorCommand<CompoundWindow>(t);
        testColorCommand<MarkdownWindow>(t);
        testWrapCommand<EditorWindow>(t);
        testWrapCommand<StyledWindow>(t);
        testWrapCommand<CompoundWindow>(t);
        testWrapCommand<MarkdownWindow>(t);
    }
    testColors(t);
    testGuideMenus(t);
    testSplit<EditorWindow, TextEditorEngine>(t);
    testSplit<StyledWindow, StyledTextEditor>(t);
    testSplit<CompoundWindow, CompoundTextEditor>(t);
    testSplit<MarkdownWindow, MarkdownEditor>(t);
    QTemporaryDir directory;
    CHECK(directory.isValid());
    testWindow<EditorWindow, TextEditorEngine>(t, directory, 6);
    testWindow<StyledWindow, StyledTextEditor>(t, directory, 7);
    testWindow<CompoundWindow, CompoundTextEditor>(t, directory, 8);
    testWindow<MarkdownWindow, MarkdownEditor>(t, directory, 8);
}
