// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "common/editorwindow.h"

#ifdef Q_OS_WIN
#include <igusado/igusa/render/directwritetextrenderer.h>
#endif
#include "common/hexview.h"

#include <igusado/igusa/buffer/utf8memorybuffer.h>
#include <igusado/igusa/io/textfileio.h>
#include <igusado/igusa/render/qttextrenderer.h>
#ifdef IGUSA_RHI_RENDERER
#include <igusado/igusa/render/rhitextrenderer.h>
#endif
#include "common/colordialog.h"
#include "common/searchbar.h"

#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDialog>
#include <QInputDialog>
#include <QInputMethod>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStatusBar>
#include <QTimer>
#include <QVBoxLayout>

#include <atomic>
#include <chrono>
#include <thread>

using namespace igusado::igusa;

EditorWindow::EditorWindow(QWidget *parent)
    : QMainWindow(parent)
    , m_status(new QLabel(this))
{
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
        for (TextEditorEngine *editor : m_editors) {
            if (editor == now)
                setActiveEditor(*editor);
        }
    });
    statusBar()->addWidget(m_status);
    resize(900, 600);
}

void EditorWindow::initialize(BufferKind kind, RendererKind renderer)
{
    m_kind = kind;
    m_renderer = renderer;
    buildEditor();
}

std::unique_ptr<ITextRenderer> EditorWindow::createRenderer() const
{
#ifdef Q_OS_WIN
    if (m_renderer == RendererKind::DirectWrite) {
        if (std::unique_ptr<ITextRenderer> renderer = DirectWriteTextRenderer::create())
            return renderer;
    }
#endif
#ifdef IGUSA_RHI_RENDERER
    if (m_renderer == RendererKind::Gpu)
        return std::make_unique<RhiTextRenderer>();
#endif
    return std::make_unique<QtTextRenderer>();
}

TextEditorEngine *EditorWindow::createEditor(std::shared_ptr<TextDocument> document,
                                             std::unique_ptr<ITextRenderer> renderer)
{
    return new TextEditorEngine(std::move(document), std::move(renderer));
}

QString EditorWindow::editorName() const
{
    return QStringLiteral("TextEditorEngine");
}

// バッファはエディタを作るときに決まるので、変えるときはエディタとメニューを作り直す
void EditorWindow::buildEditor()
{
    const TextEditorEngine *old = m_editor;
    m_hex = nullptr; // 前のエディタと一緒に消える
    m_encoded = nullptr;
    m_mapped = nullptr;
    std::unique_ptr<ITextBuffer> buffer;
    switch (m_kind) {
    case BufferKind::Utf8:
        buffer = std::make_unique<Utf8MemoryBuffer>();
        break;
    case BufferKind::Encoded: {
        auto encoded = std::make_unique<EncodedMemoryBuffer>();
        m_encoded = encoded.get();
        buffer = std::move(encoded);
        break;
    }
    case BufferKind::Mapped: {
        auto mapped = std::make_unique<MappedFileBuffer>();
        m_mapped = mapped.get();
        m_encoded = m_mapped;
        buffer = std::move(mapped);
        break;
    }
    }
    for (TextEditorEngine *editor : m_editors)
        disconnect(editor, nullptr, this, nullptr);
    m_editors.clear();
    m_editor = createEditor(std::make_shared<TextDocument>(std::move(buffer)), createRenderer());
    if (old)
        copySettings(*old, *m_editor);
    m_path.clear();
    m_format = {};
    m_mixedLineEndings = false;
    m_loadTime = 0;
    m_editor->setLineEnding(m_format.lineEnding);

    auto *central = new QWidget(this);
    auto *layout = new QVBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    m_splitter = new QSplitter(central);
    m_splitter->setChildrenCollapsible(false);
    layout->addWidget(m_splitter, 1);
    addToSplitter(*m_editor);
    m_searchBar = new SearchBar(*m_editor, central);
    layout->addWidget(m_searchBar);
    m_searchBar->hide();
    setCentralWidget(central); // 前のエディタは、イベントの処理が終わってから消える
    setMenuBar(new QMenuBar(this));
    createMenus();
    m_editor->installEventFilter(this); // メニューができてから、配色の変更を受ける
    m_editor->setFocus();
    documentOpened({});
    if (const SplitMode split = std::exchange(m_split, SplitMode::None); split != SplitMode::None)
        setSplitMode(split);
    updateStatus();
}

void EditorWindow::copySettings(const TextEditorEngine &from, TextEditorEngine &to)
{
    to.setRenderOptions(from.renderOptions());
    to.setWrapSettings(from.wrapSettings());
    to.setReadOnly(from.isReadOnly());
    to.setTabExpanded(from.isTabExpanded());
    to.setAutoIndent(from.isAutoIndent());
}

void EditorWindow::addToSplitter(TextEditorEngine &editor)
{
    m_editors.push_back(&editor);
    m_splitter->addWidget(&editor);
    connect(&editor, &TextEditorEngine::textChanged, this, &EditorWindow::updateStatus);
    // 変更の有無は編集の記録の後に決まるので、カーソルの更新でも調べる
    connect(&editor, &TextEditorEngine::selectionChanged, this, &EditorWindow::updateStatus);
}

void EditorWindow::setSplitMode(SplitMode mode)
{
    if (m_hex)
        return;
    m_split = mode;
    m_splitActions->actions().at(static_cast<int>(mode))->setChecked(true);
    m_splitter->setOrientation(mode == SplitMode::Stacked ? Qt::Vertical : Qt::Horizontal);
    if (mode == SplitMode::None && m_editors.size() > 1) {
        for (TextEditorEngine *editor : m_editors) {
            if (editor == m_editor)
                continue;
            disconnect(editor, nullptr, this, nullptr);
            editor->hide();
            editor->deleteLater();
        }
        m_editors = {m_editor};
        m_editor->setFocus();
    } else if (mode != SplitMode::None && m_editors.size() == 1) {
        TextEditorEngine *second = createEditor(m_editor->document(), createRenderer());
        copySettings(*m_editor, *second);
        addToSplitter(*second);
        second->installEventFilter(this);
        // 同じ所を表示して始める
        second->resize(m_editor->size());
        second->setSelection(m_editor->selection());
        second->scrollTo(m_editor->scrollX(), m_editor->scrollY());
        m_splitter->setSizes({1000, 1000}); // 半分ずつ
    }
}

void EditorWindow::setActiveEditor(TextEditorEngine &editor)
{
    if (&editor == m_editor)
        return;
    m_editor = &editor;
    m_editor->makeCurrent();
    m_searchBar->setEditor(editor);
    for (const auto &update : m_menuUpdates)
        update();
    updateStatus();
}

void EditorWindow::switchEditor()
{
    for (TextEditorEngine *editor : m_editors) {
        if (editor != m_editor) {
            setActiveEditor(*editor);
            editor->setFocus();
            return;
        }
    }
}

bool EditorWindow::setBufferKind(BufferKind kind)
{
    if (kind == m_kind)
        return true;
    const bool hex = m_hex != nullptr;
    // 名前のないテキストは、そのまま引き継ぐ
    if (!(m_path.isEmpty() ? applyHex(true) : confirmDiscard())) {
        m_bufferActions->actions().at(static_cast<int>(m_kind))->setChecked(true);
        return false;
    }
    const QString path = m_path;
    const std::string encoding = m_format.encoding;
    const std::string text = path.isEmpty() ? m_editor->buffer().text() : std::string();
    m_kind = kind;
    buildEditor();
    if (!path.isEmpty() && !openFile(path, encoding))
        return false;
    if (!text.empty())
        m_editor->history().replace(0, 0, text);
    if (hex)
        setHexMode(true);
    return true;
}

bool EditorWindow::setHexMode(bool on)
{
    bool ok = true;
    if (on && !m_hex) {
        ok = showHex();
    } else if (!on && m_hex) {
        ok = applyHex(true);
        if (ok)
            hideHex();
    }
    updateHexMenus();
    updateStatus();
    return ok;
}

bool EditorWindow::showHex()
{
    QGuiApplication::inputMethod()->commit(); // 変換中の文字は確定する
    m_hexEncoding = "UTF-8";
    if (m_encoded && !m_encoded->encoding().empty()) {
        // 通常のエディタで入力した部分も、バッファの中で元の文字コードにそろえる
        if (const std::optional<TextOffset> failed = m_encoded->encodeEdits()) {
            const auto answer = QMessageBox::question(
                this, QStringLiteral("16進エディタ"),
                QStringLiteral("%1 行目に、%2 で表せない文字があります。\n"
                               "元の文字コードでは表示できません。UTF-8 に変換して表示しますか?")
                    .arg(m_encoded->lineAt(*failed) + 1)
                    .arg(QString::fromStdString(m_encoded->encoding())));
            if (answer != QMessageBox::Yes)
                return false;
        } else {
            m_hexEncoding = m_encoded->encoding();
        }
    }
    chooseHexRange();
    m_hex = new HexView(hexDocument());
    m_hex->setTextFont(m_editor->renderOptions().font);
    m_hex->setReadOnly(m_editor->isReadOnly());
    m_hex->setDecodesText(m_hexDecodesText);
    m_splitter->hide();
    m_searchBar->hide();
    static_cast<QVBoxLayout *>(centralWidget()->layout())->insertWidget(0, m_hex, 1);
    setHexSelection();
    m_hex->setFocus();
    connect(m_hex, &HexView::changed, this, &EditorWindow::updateStatus);
    return true;
}

void EditorWindow::hideHex()
{
    TextSelection selection = m_selectionBeforeHex;
    if (m_editor->buffer().revision() != m_revisionBeforeHex
        || m_hex->anchor() != m_initialHexAnchor || m_hex->caret() != m_initialHexCaret) {
        // 文字の途中までの選択は、その文字を含むように広げる
        const HexDocument &document = m_hex->document();
        const std::size_t anchor = m_hex->anchor();
        const std::size_t caret = m_hex->caret();
        selection = {m_hexRange.start + document.boundaryOffset(anchor, anchor > caret),
                     m_hexRange.start + document.boundaryOffset(caret, caret > anchor)};
    }
    m_hex->hide();
    m_hex->deleteLater();
    m_hex = nullptr;
    m_splitter->show();
    m_editor->setSelection(selection);
    m_editor->setFocus();
}

void EditorWindow::setHexSelection()
{
    m_selectionBeforeHex = m_editor->selection();
    m_revisionBeforeHex = m_editor->buffer().revision();
    const auto toBytes = [this](TextOffset offset) {
        return m_hex->document().byteOffset(std::clamp(offset, m_hexRange.start, m_hexRange.end)
                                            - m_hexRange.start);
    };
    m_initialHexAnchor = toBytes(m_selectionBeforeHex.anchor);
    m_initialHexCaret = toBytes(m_selectionBeforeHex.caret);
    m_hex->setSelection(m_initialHexAnchor, m_initialHexCaret);
}

void EditorWindow::chooseHexRange()
{
    const ITextBuffer &buffer = m_editor->buffer();
    const TextOffset size = buffer.size();
    if (size <= m_hexLimit) {
        m_hexRange = {0, size};
        return;
    }
    // 端に近いときは、反対側を広げる
    const TextOffset start = std::clamp<TextOffset>(m_editor->selection().caret - m_hexLimit / 2, 0,
                                                    size - m_hexLimit);
    m_hexRange = {start, start + m_hexLimit};
    while (!buffer.isCharBoundary(m_hexRange.start))
        ++m_hexRange.start;
    while (!buffer.isCharBoundary(m_hexRange.end))
        --m_hexRange.end;
}

HexDocument EditorWindow::hexDocument() const
{
    // m_hexEncoding で表せることは、showHex() で確かめている
    return *HexDocument::fromText(m_editor->buffer(), m_hexEncoding, m_hexRange.start,
                                  m_hexRange.end - m_hexRange.start);
}

bool EditorWindow::applyHex(bool canDiscard)
{
    if (!m_hex || !m_hex->document().isModified())
        return true;
    const HexDocument &document = m_hex->document();
    std::size_t invalidAt = 0;
    const auto edits = document.textEdits(invalidAt);
    if (!edits) {
        QMessageBox box(QMessageBox::Warning, QStringLiteral("16進エディタ"),
                        QStringLiteral("アドレス %1 に、%2 の文字として不正なバイトがあります。\n"
                                       "このままではテキストに戻せません。")
                            .arg(static_cast<qulonglong>(document.address() + invalidAt), 8, 16,
                                 QChar(u'0'))
                            .arg(QString::fromStdString(document.encoding())),
                        QMessageBox::NoButton, this);
        box.addButton(QStringLiteral("編集を続ける"), QMessageBox::RejectRole);
        const QAbstractButton *discard = canDiscard
            ? box.addButton(QStringLiteral("16進での変更を捨てる"), QMessageBox::DestructiveRole)
            : nullptr;
        box.exec();
        if (discard && box.clickedButton() == discard) {
            m_hex->setDocument(hexDocument());
            return true;
        }
        m_hex->setCaret(invalidAt);
        return false;
    }
    {
        const TextOffset oldSize = m_editor->buffer().size();
        m_editor->makeCurrent();
        EditHistory &history = m_editor->history();
        const EditGroup group(history);
        // 後ろから置き換えれば、前の位置は変わらない
        for (auto edit = edits->rbegin(); edit != edits->rend(); ++edit) {
            history.replaceEncoded(m_hexRange.start + edit->offset, edit->length, edit->text,
                                   edit->bytes);
        }
        m_hexRange.end += m_editor->buffer().size() - oldSize;
    }
    m_hex->setDocument(hexDocument());
    return true;
}

void EditorWindow::updateHexMenus()
{
    m_hexAction->setChecked(m_hex != nullptr);
    // 無効にしたメニューの中は、ショートカットも効かなくなる
    for (QAction *action : std::as_const(m_textMenus))
        action->setEnabled(!m_hex);
}

template <typename Change> void EditorWindow::changeOptions(Change change)
{
    RenderOptions options = m_editor->renderOptions();
    change(options);
    m_editor->setRenderOptions(options);
    if (m_hex)
        m_hex->setTextFont(options.font);
}

void EditorWindow::setColors(const RenderOptions &options)
{
    const QColor background = m_editor->backgroundColor();
    m_editor->setRenderOptions(options);
    if (m_editor->backgroundColor() != background)
        backgroundChanged();
}

bool EditorWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_editor && event->type() == QEvent::PaletteChange)
        backgroundChanged();
    return QMainWindow::eventFilter(watched, event);
}

void EditorWindow::chooseColors()
{
    const RenderOptions original = m_editor->renderOptions();
    ColorDialog dialog(original, m_editor->palette(), this);
    connect(&dialog, &ColorDialog::changed, this, [&] { setColors(dialog.options()); });
    if (dialog.exec() != QDialog::Accepted)
        setColors(original);
}

void EditorWindow::setWrap(WrapSettings settings)
{
    m_editor->setWrapSettings(settings);
    updateStatus();
}

void EditorWindow::createMenus()
{
    m_menuUpdates.clear();
    m_textMenus.clear();
    createFileMenu();
    createEditMenu();
    createBufferMenu();
    createSearchMenu();
    m_textMenus.append(menuBar()->actions().last());
    createViewMenu();
    const qsizetype common = menuBar()->actions().size();
    addEditorMenus();
    createWrapMenu();
    m_textMenus.append(menuBar()->actions().mid(common));
}

void EditorWindow::createFileMenu()
{
    QMenu *file = menuBar()->addMenu(QStringLiteral("ファイル(&F)"));
    file->addAction(QStringLiteral("開く(&O)..."), QKeySequence::Open, this, [this] {
        if (!confirmDiscard())
            return;
        const QString path = QFileDialog::getOpenFileName(this);
        if (!path.isEmpty())
            openFile(path);
    });
    file->addAction(QStringLiteral("文字コードを指定して開き直す(&E)..."), this, [this] {
        QString name;
        if (!m_path.isEmpty() && confirmDiscard() && chooseEncoding(name))
            openFile(m_path, name.toStdString());
    });
    file->addSeparator();
    file->addAction(QStringLiteral("上書き保存(&S)"), QKeySequence::Save, this, &EditorWindow::save);
    file->addAction(QStringLiteral("名前を付けて保存(&A)..."), QKeySequence::SaveAs, this,
                    &EditorWindow::saveAs);
    file->addAction(QStringLiteral("文字コードを変えて保存(&C)..."), this, [this] {
        QString name;
        if (m_path.isEmpty() || !chooseEncoding(name))
            return;
        TextFormat format = m_format;
        format.encoding = name.toStdString();
        format.bom = name.startsWith(QStringLiteral("UTF-16"));
        saveTo(m_path, format);
    });
    file->addSeparator();
    file->addAction(QStringLiteral("終了(&X)"), this, &QWidget::close);
}

std::optional<QFont> EditorWindow::chooseFont(const QFont &current)
{
    bool ok = false;
    QFontDialog::FontDialogOptions dialogOptions;
#ifdef Q_OS_MACOS
    // macOS 27 では、標準のダイアログに OK ボタンが出ず、選んだフォントを受け取れない
    dialogOptions |= QFontDialog::DontUseNativeDialog;
#endif
    const QFont font = QFontDialog::getFont(&ok, current, this, QString(), dialogOptions);
    return ok ? std::optional<QFont>(font) : std::nullopt;
}

void EditorWindow::createEditMenu()
{
    QMenu *edit = menuBar()->addMenu(QStringLiteral("編集(&E)"));
    // 16進エディタを表示しているときは、そちらを操作する
    const auto add = [&](const QString &text, QKeySequence::StandardKey key,
                         void (TextEditorEngine::*command)(), void (HexView::*hexCommand)()) {
        edit->addAction(text, key, this, [this, command, hexCommand] {
            if (m_hex)
                (m_hex->*hexCommand)();
            else
                (m_editor->*command)();
        });
    };
    add(QStringLiteral("元に戻す(&U)"), QKeySequence::Undo, &TextEditorEngine::undo,
        &HexView::undo);
    add(QStringLiteral("やり直し(&R)"), QKeySequence::Redo, &TextEditorEngine::redo,
        &HexView::redo);
    edit->addSeparator();
    add(QStringLiteral("切り取り(&T)"), QKeySequence::Cut, &TextEditorEngine::cut,
        &HexView::cut);
    add(QStringLiteral("コピー(&C)"), QKeySequence::Copy, &TextEditorEngine::copy,
        &HexView::copy);
    add(QStringLiteral("貼り付け(&P)"), QKeySequence::Paste, &TextEditorEngine::paste,
        &HexView::paste);
    add(QStringLiteral("すべて選択(&A)"), QKeySequence::SelectAll, &TextEditorEngine::selectAll,
        &HexView::selectAll);
    edit->addSeparator();
    m_textMenus.append(edit->addAction(QStringLiteral("インデント(&D)"), this,
                                       [this] { m_editor->indent(); }));
    m_textMenus.append(edit->addAction(QStringLiteral("インデント解除(&E)"), this,
                                       [this] { m_editor->unindent(); }));
    edit->addSeparator();
    const auto addToggle = [&](const QString &text, bool (TextEditorEngine::*value)() const,
                               void (TextEditorEngine::*setValue)(bool)) {
        QAction *action = edit->addAction(text);
        action->setCheckable(true);
        action->setChecked((m_editor->*value)());
        m_menuUpdates.push_back([this, action, value] {
            const QSignalBlocker blocker(action);
            action->setChecked((m_editor->*value)());
        });
        connect(action, &QAction::toggled, this,
                [this, setValue](bool on) { (m_editor->*setValue)(on); });
        return action;
    };
    const QAction *readOnly = addToggle(QStringLiteral("読み取り専用(&O)"),
                                        &TextEditorEngine::isReadOnly,
                                        &TextEditorEngine::setReadOnly);
    connect(readOnly, &QAction::toggled, this, [this](bool on) {
        if (m_hex)
            m_hex->setReadOnly(on);
    });
    addToggle(QStringLiteral("タブキーで空白を入力(&I)"), &TextEditorEngine::isTabExpanded,
              &TextEditorEngine::setTabExpanded);
    addToggle(QStringLiteral("オートインデント(&N)"), &TextEditorEngine::isAutoIndent,
              &TextEditorEngine::setAutoIndent);
}

void EditorWindow::createBufferMenu()
{
    QMenu *buffer = menuBar()->addMenu(QStringLiteral("バッファ(&B)"));
    m_bufferActions = new QActionGroup(buffer);
    const std::pair<QString, BufferKind> kinds[] = {
        {QStringLiteral("&Utf8MemoryBuffer (UTF-8 に変換して保持)"), BufferKind::Utf8},
        {QStringLiteral("&EncodedMemoryBuffer (元の文字コードのまま保持)"), BufferKind::Encoded},
        {QStringLiteral("&MappedFileBuffer (ファイルを直接参照)"), BufferKind::Mapped},
    };
    for (const auto &kind : kinds) {
        QAction *action = buffer->addAction(kind.first);
        action->setCheckable(true);
        action->setChecked(kind.second == m_kind);
        m_bufferActions->addAction(action);
        connect(action, &QAction::triggered, this,
                [this, value = kind.second] { setBufferKind(value); });
    }
}

void EditorWindow::createSearchMenu()
{
    QMenu *search = menuBar()->addMenu(QStringLiteral("検索(&S)"));
    search->addAction(QStringLiteral("検索と置換(&F)"), QKeySequence::Find, m_searchBar,
                      &SearchBar::activate);
    search->addAction(QStringLiteral("次を検索(&N)"), QKeySequence(Qt::Key_F3), m_searchBar,
                      &SearchBar::findNext);
    search->addAction(QStringLiteral("前を検索(&P)"), QKeySequence(Qt::SHIFT | Qt::Key_F3),
                      m_searchBar, &SearchBar::findPrevious);
}

void EditorWindow::createViewMenu()
{
    QMenu *view = menuBar()->addMenu(QStringLiteral("表示(&V)"));
    m_hexAction = view->addAction(QStringLiteral("16進エディタ(&H)"));
    m_hexAction->setCheckable(true);
    m_hexAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_H));
    connect(m_hexAction, &QAction::triggered, this, &EditorWindow::setHexMode);
    QMenu *hexText = view->addMenu(QStringLiteral("16進エディタの文字欄(&A)"));
    auto *hexGroup = new QActionGroup(hexText);
    const std::pair<QString, bool> interpretations[] = {
        {QStringLiteral("&ASCII"), false},
        {QStringLiteral("エディタの文字コード(&E)"), true},
    };
    for (const auto &interpretation : interpretations) {
        QAction *action = hexText->addAction(interpretation.first);
        action->setCheckable(true);
        action->setChecked(interpretation.second == m_hexDecodesText);
        hexGroup->addAction(action);
        connect(action, &QAction::triggered, this, [this, on = interpretation.second] {
            m_hexDecodesText = on;
            if (m_hex)
                m_hex->setDecodesText(on);
        });
    }
    view->addSeparator();
    createSplitMenu(*view);
    view->addSeparator();
    QMenu *caret = view->addMenu(QStringLiteral("カーソルの形(&C)"));
    const std::pair<QString, CaretShape> shapes[] = {
        {QStringLiteral("縦線(&L)"), CaretShape::Line},
        {QStringLiteral("ブロック(&B)"), CaretShape::Block},
        {QStringLiteral("下線(&U)"), CaretShape::Underline},
    };
    for (const auto &shape : shapes) {
        caret->addAction(shape.first, this, [this, value = shape.second] {
            changeOptions([&](RenderOptions &options) { options.caretShape = value; });
        });
    }
    // オンのときだけ選べる項目
    const auto enableWith = [this](const QAction *toggle, QAction *action) {
        action->setEnabled(toggle->isChecked());
        connect(toggle, &QAction::toggled, action, &QAction::setEnabled);
        m_menuUpdates.push_back([toggle, action] { action->setEnabled(toggle->isChecked()); });
    };
    const auto addToggle = [&](const QString &text, bool RenderOptions::*member) {
        QAction *action = view->addAction(text);
        action->setCheckable(true);
        action->setChecked(m_editor->renderOptions().*member);
        m_menuUpdates.push_back([this, action, member] {
            const QSignalBlocker blocker(action);
            action->setChecked(m_editor->renderOptions().*member);
        });
        connect(action, &QAction::toggled, this, [this, member](bool on) {
            changeOptions([&](RenderOptions &options) { options.*member = on; });
        });
        return action;
    };
    const QAction *caretLine = addToggle(QStringLiteral("カーソルのある行を強調(&M)"),
                                         &RenderOptions::highlightCaretLine);
    QAction *caretLineNumber = addToggle(QStringLiteral("行番号の欄も強調(&J)"),
                                         &RenderOptions::highlightCaretLineNumber);
    enableWith(caretLine, caretLineNumber);
    const QAction *numbers = addToggle(QStringLiteral("行番号(&N)"),
                                       &RenderOptions::showLineNumbers);
    QAction *guide = addToggle(QStringLiteral("行番号を指した行を強調(&P)"),
                               &RenderOptions::showLineGuide);
    enableWith(numbers, guide);
    addToggle(QStringLiteral("半角スペース(&S)"), &RenderOptions::showSpaces);
    addToggle(QStringLiteral("全角スペース(&Z)"), &RenderOptions::showFullWidthSpaces);
    const QAction *tabs = addToggle(QStringLiteral("タブ(&I)"), &RenderOptions::showTabs);
    QMenu *tabMarks = view->addMenu(QStringLiteral("タブの記号(&G)"));
    enableWith(tabs, tabMarks->menuAction());
    auto *tabMarkGroup = new QActionGroup(tabMarks);
    const std::pair<QString, TabMark> marks[] = {
        {QStringLiteral("中央寄せ(&C)"), TabMark::Center},
        {QStringLiteral("左寄せ(&L)"), TabMark::Left},
        {QStringLiteral("右寄せ(&R)"), TabMark::Right},
        {QStringLiteral("タブの幅に伸ばす(&S)"), TabMark::Stretch},
    };
    for (const auto &mark : marks) {
        QAction *action = tabMarks->addAction(mark.first);
        action->setCheckable(true);
        action->setChecked(mark.second == m_editor->renderOptions().tabMark);
        tabMarkGroup->addAction(action);
        m_menuUpdates.push_back([this, action, value = mark.second] {
            if (m_editor->renderOptions().tabMark == value)
                action->setChecked(true);
        });
        connect(action, &QAction::triggered, this, [this, value = mark.second] {
            changeOptions([&](RenderOptions &options) { options.tabMark = value; });
        });
    }
    const QAction *breaks = addToggle(QStringLiteral("改行(&B)"), &RenderOptions::showLineBreaks);
    QAction *breakKinds = addToggle(QStringLiteral("改行の種類を区別 (LF ↓、CR+LF ↵、CR ←)(&K)"),
                                    &RenderOptions::distinguishLineBreaks);
    enableWith(breaks, breakKinds);
    addToggle(QStringLiteral("その他の制御コード(&X)"), &RenderOptions::showControlCharacters);
    addToggle(QStringLiteral("ファイルの終わり [EOF](&Q)"), &RenderOptions::showEndOfFile);
    createGuideMenus(*view);
    QMenu *renderers = view->addMenu(QStringLiteral("描画エンジン(&R)"));
    auto *rendererGroup = new QActionGroup(renderers);
    const std::pair<QString, RendererKind> kinds[] = {
        {QStringLiteral("&Qt"), RendererKind::Qt},
#ifdef Q_OS_WIN
        {QStringLiteral("&DirectWrite"), RendererKind::DirectWrite},
#endif
#ifdef IGUSA_RHI_RENDERER
        {QStringLiteral("&GPU"), RendererKind::Gpu},
#endif
    };
    for (const auto &kind : kinds) {
        QAction *action = renderers->addAction(kind.first);
        action->setCheckable(true);
        action->setChecked(kind.second == m_renderer);
        rendererGroup->addAction(action);
        connect(action, &QAction::triggered, this, [this, value = kind.second] {
            m_renderer = value;
            for (TextEditorEngine *editor : m_editors)
                editor->setRenderer(createRenderer());
            updateStatus();
        });
    }
    view->addSeparator();
    view->addAction(QStringLiteral("色の設定(&O)..."), this, &EditorWindow::chooseColors);
    view->addAction(QStringLiteral("フォント(&F)..."), this, [this] {
        if (const auto font = chooseFont(m_editor->renderOptions().font))
            changeOptions([&](RenderOptions &options) { options.font = *font; });
    });
    view->addAction(QStringLiteral("行間(&L)..."), this, [this] {
        bool ok = false;
        const double value = QInputDialog::getDouble(
            this, QStringLiteral("行間"), QStringLiteral("追加するピクセル数:"),
            m_editor->renderOptions().extraLineSpacing, -10, 100, 1, &ok);
        if (ok)
            changeOptions([&](RenderOptions &options) { options.extraLineSpacing = value; });
    });
    view->addAction(QStringLiteral("タブ幅(&T)..."), this, [this] {
        bool ok = false;
        const int value = QInputDialog::getInt(this, QStringLiteral("タブ幅"),
                                               QStringLiteral("空白の個数:"),
                                               m_editor->renderOptions().tabColumns, 1, 32, 1, &ok);
        if (ok)
            changeOptions([&](RenderOptions &options) { options.tabColumns = value; });
    });
}

// 折り返しとタブ位置の目安
void EditorWindow::createGuideMenus(QMenu &view)
{
    // 1つだけを選ぶ項目。最初の項目を返す
    const auto addChoices = [this](QMenu &menu, auto RenderOptions::*member, const auto &choices) {
        auto *group = new QActionGroup(&menu);
        for (const auto &choice : choices) {
            QAction *action = menu.addAction(choice.first);
            action->setCheckable(true);
            group->addAction(action);
            const auto update = [this, action, member, value = choice.second] {
                if (m_editor->renderOptions().*member == value)
                    action->setChecked(true);
            };
            update();
            m_menuUpdates.push_back(update);
            connect(action, &QAction::triggered, this, [this, member, value = choice.second] {
                changeOptions([&](RenderOptions &options) { options.*member = value; });
            });
        }
        return group->actions().constFirst();
    };
    const auto disableWith = [this](const QAction *none, QAction *action) {
        const auto update = [none, action] { action->setEnabled(!none->isChecked()); };
        update();
        connect(none, &QAction::toggled, action, update);
        m_menuUpdates.push_back(update);
    };
    // 選ぶと値を尋ねることもある項目。取り消したら、チェックを元に戻す
    const auto addMode = [this](QMenu &menu, QActionGroup &group, const QString &text,
                                const std::function<bool(const RenderOptions &)> &isCurrent,
                                const std::function<bool(RenderOptions &)> &choose) {
        QAction *action = menu.addAction(text);
        action->setCheckable(true);
        group.addAction(action);
        const auto update = [this, action, isCurrent] {
            if (isCurrent(m_editor->renderOptions()))
                action->setChecked(true);
        };
        update();
        m_menuUpdates.push_back(update);
        connect(action, &QAction::triggered, this, [this, choose] {
            RenderOptions options = m_editor->renderOptions();
            if (choose(options)) {
                changeOptions([&](RenderOptions &current) { current = options; });
                return;
            }
            for (const auto &each : m_menuUpdates)
                each();
        });
        return action;
    };
    using Shapes = std::vector<std::pair<QString, GuideShape>>;
    const std::pair<QString, GuideLineStyle> lineStyles[] = {
        {QStringLiteral("実線(&S)"), GuideLineStyle::Solid},
        {QStringLiteral("破線(&D)"), GuideLineStyle::Dash},
        {QStringLiteral("点線(&O)"), GuideLineStyle::Dot},
        {QStringLiteral("一点鎖線(&H)"), GuideLineStyle::DashDot},
    };

    QMenu *wrap = view.addMenu(QStringLiteral("折り返しの目安(&E)"));
    const QAction *noWrap = addChoices(
        *wrap, &RenderOptions::wrapGuide,
        Shapes{{QStringLiteral("なし(&N)"), GuideShape::None},
               {QStringLiteral("縦線(&L)"), GuideShape::Line},
               {QStringLiteral("越えた部分の背景(&A)"), GuideShape::Area}});
    wrap->addSeparator();
    struct Unit
    {
        QString text;
        QString label;
        GuideUnit unit;
    };
    const Unit units[] = {
        {QStringLiteral("位置を半角の文字数で指定(&C)..."), QStringLiteral("半角の文字数:"),
         GuideUnit::Characters},
        {QStringLiteral("位置を全角の文字数で指定(&Z)..."), QStringLiteral("全角の文字数:"),
         GuideUnit::FullWidthCharacters},
        {QStringLiteral("位置をピクセル数で指定(&P)..."), QStringLiteral("ピクセル数:"),
         GuideUnit::Pixels},
    };
    auto *unitGroup = new QActionGroup(wrap);
    for (const Unit &unit : units) {
        const auto isCurrent = [value = unit.unit](const RenderOptions &options) {
            return options.wrapGuideUnit == value;
        };
        const auto choose = [this, unit](RenderOptions &options) {
            const bool pixels = unit.unit == GuideUnit::Pixels;
            bool ok = false;
            const int value = QInputDialog::getInt(
                this, QStringLiteral("折り返しの目安"), unit.label,
                pixels ? static_cast<int>(options.wrapGuidePixels) : options.wrapGuideCharacters,
                1, pixels ? 100000 : 10000, 1, &ok);
            options.wrapGuideUnit = unit.unit;
            if (pixels)
                options.wrapGuidePixels = value;
            else
                options.wrapGuideCharacters = value;
            return ok;
        };
        disableWith(noWrap, addMode(*wrap, *unitGroup, unit.text, isCurrent, choose));
    }
    wrap->addSeparator();
    QMenu *wrapLine = wrap->addMenu(QStringLiteral("線の種類(&T)"));
    addChoices(*wrapLine, &RenderOptions::wrapGuideLineStyle, lineStyles);
    disableWith(noWrap, wrapLine->menuAction());

    QMenu *tab = view.addMenu(QStringLiteral("タブ位置の目安(&U)"));
    const QAction *noTab = addChoices(
        *tab, &RenderOptions::tabGuide,
        Shapes{{QStringLiteral("なし(&N)"), GuideShape::None},
               {QStringLiteral("縦線(&L)"), GuideShape::Line},
               {QStringLiteral("1つおきの背景(&A)"), GuideShape::Area}});
    tab->addSeparator();
    QMenu *tabLine = tab->addMenu(QStringLiteral("線の種類(&T)"));
    addChoices(*tabLine, &RenderOptions::tabGuideLineStyle, lineStyles);
    disableWith(noTab, tabLine->menuAction());
    QMenu *tabAreas = tab->addMenu(QStringLiteral("背景を付ける位置(&B)"));
    addChoices(*tabAreas, &RenderOptions::tabGuideAreas,
               std::vector<std::pair<QString, TabGuideAreas>>{
                   {QStringLiteral("奇数番目 (行頭から)(&O)"), TabGuideAreas::Odd},
                   {QStringLiteral("偶数番目(&E)"), TabGuideAreas::Even}});
    disableWith(noTab, tabAreas->menuAction());
    QMenu *tabCount = tab->addMenu(QStringLiteral("表示する範囲(&R)"));
    disableWith(noTab, tabCount->menuAction());
    auto *countGroup = new QActionGroup(tabCount);
    addMode(*tabCount, *countGroup, QStringLiteral("制限なし(&N)"),
            [](const RenderOptions &options) { return options.tabGuideCount <= 0; },
            [](RenderOptions &options) {
        options.tabGuideCount = 0;
        return true;
    });
    addMode(*tabCount, *countGroup, QStringLiteral("行頭からのタブの数を指定(&C)..."),
            [](const RenderOptions &options) { return options.tabGuideCount > 0; },
            [this](RenderOptions &options) {
        bool ok = false;
        options.tabGuideCount = QInputDialog::getInt(
            this, QStringLiteral("タブ位置の目安"), QStringLiteral("表示するタブの数:"),
            options.tabGuideCount > 0 ? options.tabGuideCount : 4, 1, 10000, 1, &ok);
        return ok;
    });
}

void EditorWindow::createSplitMenu(QMenu &view)
{
    QMenu *split = view.addMenu(QStringLiteral("画面の分割(&D)"));
    m_textMenus.append(split->menuAction());
    m_splitActions = new QActionGroup(split);
    const std::pair<QString, SplitMode> modes[] = {
        {QStringLiteral("なし(&N)"), SplitMode::None},
        {QStringLiteral("左右に並べる(&H)"), SplitMode::SideBySide},
        {QStringLiteral("上下に並べる(&V)"), SplitMode::Stacked},
    };
    for (const auto &mode : modes) {
        QAction *action = split->addAction(mode.first);
        action->setCheckable(true);
        action->setChecked(mode.second == m_split);
        m_splitActions->addAction(action);
        connect(action, &QAction::triggered, this,
                [this, value = mode.second] { setSplitMode(value); });
    }
    split->addSeparator();
    split->addAction(QStringLiteral("もう一方に移る(&O)"), QKeySequence(Qt::Key_F6), this,
                     &EditorWindow::switchEditor);
}

void EditorWindow::createWrapMenu()
{
    QMenu *wrap = menuBar()->addMenu(QStringLiteral("折り返し(&W)"));
    auto *group = new QActionGroup(wrap);
    const auto addMode = [&](const QString &text, auto isCurrent, auto choose) {
        QAction *action = wrap->addAction(text);
        action->setCheckable(true);
        group->addAction(action);
        const auto update = [this, action, isCurrent] {
            if (isCurrent(m_editor->wrapSettings()))
                action->setChecked(true); // ほかの項目のチェックは外れる
        };
        update();
        m_menuUpdates.push_back(update);
        connect(action, &QAction::triggered, this, [this, choose] {
            WrapSettings settings = m_editor->wrapSettings();
            if (choose(settings)) {
                setWrap(settings);
                return;
            }
            // 取り消したときは、チェックを元の項目に戻す
            for (const auto &update : m_menuUpdates)
                update();
        });
    };
    addMode(QStringLiteral("なし(&N)"), [](const WrapSettings &current) {
        return current.mode == WrapMode::None;
    }, [](WrapSettings &settings) {
        settings.mode = WrapMode::None;
        return true;
    });
    addMode(QStringLiteral("ウィンドウの幅(&W)"),
            [](const WrapSettings &current) {
        return current.mode == WrapMode::Pixels && current.pixels == 0;
    }, [](WrapSettings &settings) {
        settings.mode = WrapMode::Pixels;
        settings.pixels = 0;
        return true;
    });
    addMode(QStringLiteral("ピクセル数を指定(&P)..."),
            [](const WrapSettings &current) {
        return current.mode == WrapMode::Pixels && current.pixels > 0;
    }, [this](WrapSettings &settings) {
        bool ok = false;
        settings.mode = WrapMode::Pixels;
        settings.pixels = QInputDialog::getInt(this, QStringLiteral("折り返し"),
                                               QStringLiteral("ピクセル数:"), 400, 10, 10000, 1,
                                               &ok);
        return ok;
    });
    addMode(QStringLiteral("文字数を指定(&C)..."),
            [](const WrapSettings &current) {
        return current.mode == WrapMode::Characters;
    }, [this](WrapSettings &settings) {
        bool ok = false;
        settings.mode = WrapMode::Characters;
        settings.characters = QInputDialog::getInt(this, QStringLiteral("折り返し"),
                                                   QStringLiteral("文字数:"), settings.characters,
                                                   1, 10000, 1, &ok);
        return ok;
    });
    wrap->addSeparator();
    QAction *word = wrap->addAction(QStringLiteral("単語の途中で折り返さない(&K)"));
    word->setCheckable(true);
    word->setChecked(m_editor->wrapSettings().wordWrap);
    m_menuUpdates.push_back([this, word] {
        const QSignalBlocker blocker(word);
        word->setChecked(m_editor->wrapSettings().wordWrap);
    });
    connect(word, &QAction::toggled, this, [this](bool on) {
        WrapSettings settings = m_editor->wrapSettings();
        settings.wordWrap = on;
        setWrap(settings);
    });
}

TextIoResult EditorWindow::runWithProgress(
    const QString &title,
    const std::function<TextIoResult(const CancelToken &, const IoProgress &)> &task)
{
    const CancelToken cancel;
    std::atomic<int> permille{0};
    std::atomic<bool> finished{false};
    TextIoResult result;
    std::thread worker([&] {
        result = task(cancel, [&permille](std::int64_t done, std::int64_t total) {
            permille = total > 0 ? static_cast<int>(done * 1000.0 / total) : 0;
        });
        finished = true;
    });
    // すぐに終わるときは、進み具合を表示しない
    QElapsedTimer elapsed;
    elapsed.start();
    while (!finished && elapsed.elapsed() < 200)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    if (finished) {
        worker.join();
        return result;
    }

    QProgressDialog dialog(title, QStringLiteral("キャンセル"), 0, 1000, this);
    dialog.setWindowModality(Qt::WindowModal);
    dialog.setMinimumDuration(0);
    dialog.setAutoClose(false);
    dialog.setAutoReset(false);
    dialog.setValue(0);
    connect(&dialog, &QProgressDialog::canceled, this, [&cancel] { cancel.cancel(); });

    QEventLoop loop;
    QTimer timer;
    connect(&timer, &QTimer::timeout, &loop, [&] {
        if (finished)
            loop.quit();
        else if (!cancel.isCancelled())
            dialog.setValue(permille);
    });
    timer.start(20);
    loop.exec();
    worker.join();
    return result;
}

bool EditorWindow::openFile(const QString &path, const std::string &encoding)
{
    const auto load = [&](const TextLoadOptions &options) {
        if (!m_mapped)
            return TextFileIo(path).load(m_editor->buffer(), options);
        MappedFileLoad loader(path, options);
        const TextIoResult result = runWithProgress(
            QStringLiteral("開いています..."),
            [&loader](const CancelToken &cancel, const IoProgress &progress) {
                return loader.run(cancel, progress);
            });
        if (result.ok())
            loader.finish(*m_mapped);
        return result;
    };
    TextLoadOptions options;
    options.encoding = encoding;
    QElapsedTimer timer;
    timer.start();
    TextIoResult result = load(options);
    if (result.status == TextIoStatus::DecodeFailed) {
        const auto answer = QMessageBox::question(
            this, QStringLiteral("ファイルを開く"),
            QStringLiteral("文字コードとして不正なバイトがあります。置き換えて開きますか?"));
        if (answer != QMessageBox::Yes)
            return false;
        options.replaceInvalid = true;
        timer.restart();
        result = load(options);
    }
    if (result.status == TextIoStatus::Cancelled)
        return false;
    if (!result.ok()) {
        QMessageBox::warning(this, QStringLiteral("ファイルを開く"),
                             QStringLiteral("開けませんでした。\n%1")
                                 .arg(QString::fromStdString(result.message)));
        return false;
    }
    m_loadTime = timer.elapsed();
    m_editor->history().markSaved();
    for (TextEditorEngine *editor : m_editors) {
        editor->setSelection({0, 0});
        editor->scrollTo(0, 0);
    }
    m_path = path;
    m_format = result.format;
    m_mixedLineEndings = result.mixedLineEndings;
    m_editor->setLineEnding(m_format.lineEnding);
    documentOpened(QFileInfo(path).suffix().toLower());
    if (m_hex) {
        const bool raw = m_encoded && !m_encoded->encoding().empty();
        m_hexEncoding = raw ? m_encoded->encoding() : "UTF-8";
        chooseHexRange();
        m_hex->setDocument(hexDocument());
        setHexSelection();
    }
    updateStatus();
    return true;
}

bool EditorWindow::chooseEncoding(QString &name)
{
    const QStringList names = {QStringLiteral("UTF-8"), QStringLiteral("Shift_JIS"),
                               QStringLiteral("EUC-JP"), QStringLiteral("ISO-2022-JP"),
                               QStringLiteral("UTF-16LE"), QStringLiteral("UTF-16BE")};
    bool ok = false;
    name = QInputDialog::getItem(this, QStringLiteral("文字コード"), QStringLiteral("文字コード:"),
                                 names, 0, true, &ok);
    return ok;
}

bool EditorWindow::confirmDiscard()
{
    if (!applyHex(true))
        return false;
    if (!m_editor->history().isModified())
        return true;
    const auto answer = QMessageBox::question(
        this, editorName(), QStringLiteral("変更を保存しますか?"),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if (answer == QMessageBox::Save)
        return save();
    return answer == QMessageBox::Discard;
}

bool EditorWindow::save()
{
    return m_path.isEmpty() ? saveAs() : saveTo(m_path, m_format);
}

bool EditorWindow::saveAs()
{
    const QString path = QFileDialog::getSaveFileName(this, QString(), m_path);
    return !path.isEmpty() && saveTo(path, m_format);
}

bool EditorWindow::saveTo(const QString &path, const TextFormat &format)
{
    if (!applyHex(false))
        return false;
    TextIoResult result;
    if (m_mapped) {
        if (m_mapped->isFileChanged()
            && QMessageBox::question(
                   this, QStringLiteral("保存"),
                   QStringLiteral("開いた後に、元のファイルが他のプログラムで変更されています。保存しますか?"))
                != QMessageBox::Yes) {
            return false;
        }
        MappedFileSave saver(*m_mapped, path, format);
        result = runWithProgress(QStringLiteral("保存しています..."),
                                 [&saver](const CancelToken &cancel, const IoProgress &progress) {
                                     return saver.run(cancel, progress);
                                 });
        saver.finish();
        if (result.status == TextIoStatus::Cancelled)
            return false;
    } else {
        result = TextFileIo(path).save(m_editor->buffer(), format);
    }
    if (!result.ok()) {
        const QString reason = result.status == TextIoStatus::EncodeFailed
            ? QStringLiteral("%1 で表せない文字があります。「文字コードを変えて保存」を使ってください。")
                  .arg(QString::fromStdString(format.encoding))
            : QString::fromStdString(result.message);
        QMessageBox::warning(this, QStringLiteral("保存"),
                             QStringLiteral("保存できませんでした。\n%1").arg(reason));
        return false;
    }
    m_path = path;
    m_format = format;
    m_editor->history().markSaved();
    updateStatus();
    const QString message = savedMessage();
    if (!message.isEmpty())
        statusBar()->showMessage(message, 5000);
    return true;
}

void EditorWindow::closeEvent(QCloseEvent *event)
{
    event->setAccepted(confirmDiscard());
}

void EditorWindow::updateStatus()
{
    const QString name = m_path.isEmpty() ? QStringLiteral("無題") : QFileInfo(m_path).fileName();
    setWindowTitle(name + QStringLiteral("[*] - %1 テスト").arg(editorName()));
    setWindowModified(m_editor->history().isModified()
                      || (m_hex && m_hex->document().isModified()));
    if (m_hex) {
        const HexDocument &document = m_hex->document();
        QString text = QStringLiteral("16進エディタ | %1 | %2 バイト | アドレス %3")
                           .arg(QString::fromStdString(document.encoding()))
                           .arg(document.size())
                           .arg(static_cast<qulonglong>(document.address() + m_hex->caret()), 8, 16,
                                QChar(u'0'));
        if (m_hexRange.start > 0 || m_hexRange.end < m_editor->buffer().size()) {
            text += QStringLiteral(" | 一部だけ表示 (%1-%2)")
                        .arg(static_cast<qulonglong>(document.address()), 8, 16, QChar(u'0'))
                        .arg(static_cast<qulonglong>(document.address() + document.size()), 8, 16,
                             QChar(u'0'));
        }
        if (const std::size_t length = m_hex->selectionEnd() - m_hex->selectionStart())
            text += QStringLiteral(" | 選択 %1 バイト").arg(length);
        m_status->setText(text
                          + (m_editor->isReadOnly()  ? QStringLiteral(" | 読み取り専用")
                                 : m_hex->insertMode() ? QStringLiteral(" | 挿入")
                                                       : QStringLiteral(" | 上書き")));
        return;
    }
    QString buffer = m_mapped ? QStringLiteral("MappedFileBuffer")
        : m_encoded           ? QStringLiteral("EncodedMemoryBuffer")
                              : QStringLiteral("Utf8MemoryBuffer");
    if (m_mapped && m_mapped->isMapped())
        buffer += QStringLiteral(" (ファイルを直接参照)");
    if (m_encoded && !m_encoded->encoding().empty()) {
        buffer += QStringLiteral(" (%1 のまま保持)")
                      .arg(QString::fromStdString(m_encoded->encoding()));
    }
    const QString ending = m_format.lineEnding == LineEnding::CrLf ? QStringLiteral("CRLF")
        : m_format.lineEnding == LineEnding::Lf                    ? QStringLiteral("LF")
                                                                   : QStringLiteral("CR");
    const TextPosition position
        = m_editor->buffer().positionAt(m_editor->selection().caret);
    m_status->setText(
        QStringLiteral("%1 | %2%3 | %4%5 | %6 バイト | %7 行 | 表示 %8 行 | 読み込み %9 ms")
            .arg(buffer, QString::fromStdString(m_format.encoding),
                 m_format.bom ? QStringLiteral(" (BOM)") : QString(), ending,
                 m_mixedLineEndings ? QStringLiteral(" (混在)") : QString())
            .arg(m_editor->buffer().size())
            .arg(m_editor->buffer().lineCount())
            .arg(m_editor->lineMap().rowCount())
            .arg(m_loadTime)
        + QStringLiteral(" | %1 行 %2 バイト目").arg(position.line + 1).arg(position.column + 1));
}
