// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/editor/texteditorengine.h>

#include "layout/linemaps.h"

#include <igusado/igusa/buffer/utf8memorybuffer.h>
#include <igusado/igusa/common/qtstring.h>
#include <igusado/igusa/common/textnavigation.h>
#include <igusado/igusa/editor/editorinput.h>
#include <igusado/igusa/render/qttextrenderer.h>

#include <QApplication>
#include <QClipboard>
#include <QEvent>
#include <QInputMethod>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QStyleHints>
#include <QTimerEvent>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <utility>

namespace igusado::igusa {

namespace {
// スクロールバーは int なので、これを超える高さは縮めて割り当てる
constexpr double maxBarRange = 1e9;
// これより長い表示行の幅は概算する
constexpr std::size_t exactWidthLimit = 64 * 1024;

// 行頭の空白とタブの幅を、空白の数で数える
std::size_t indentColumns(std::string_view spaces, std::size_t tab)
{
    std::size_t column = 0;
    for (const char c : spaces)
        column += c == '\t' ? tab - column % tab : 1;
    return column;
}

// 変換中の文字を挿入した行で、挿入する前の位置に直して問い合わせる
class ComposedMetrics final : public IInlineMetrics
{
public:
    ComposedMetrics(const IInlineMetrics &inner, TextOffset split, std::int64_t inserted,
                    bool isInsertedCode)
        : m_inner(inner)
        , m_split(split)
        , m_inserted(inserted)
        , m_isInsertedCode(isInsertedCode)
    {
    }
    bool appliesTo(TextRange range) const override
    {
        return m_inner.appliesTo({original(range.start), original(range.end)});
    }
    std::optional<double> advanceAt(TextOffset offset, char32_t codepoint) const override
    {
        if (offset >= m_split && offset < m_split + m_inserted)
            return std::nullopt;
        return m_inner.advanceAt(original(offset), codepoint);
    }
    double scale(TextRange range) const override
    {
        return m_inner.scale({original(range.start), original(range.end)});
    }
    std::vector<TextRange> codeRanges(TextRange range) const override
    {
        std::vector<TextRange> result;
        const auto add = [&](TextOffset start, TextOffset end) {
            start = std::max(start, range.start);
            end = std::min(end, range.end);
            if (start < end)
                result.push_back({start, end});
        };
        const std::vector<TextRange> inner
            = m_inner.codeRanges({original(range.start), original(range.end)});
        for (const TextRange &code : inner)
            add(code.start, std::min(code.end, m_split));
        if (m_isInsertedCode)
            add(m_split, m_split + m_inserted);
        for (const TextRange &code : inner)
            add(std::max(code.start, m_split) + m_inserted, code.end + m_inserted);
        return result;
    }

private:
    TextOffset original(TextOffset offset) const
    {
        return offset <= m_split ? offset : std::max(m_split, offset - m_inserted);
    }

    const IInlineMetrics &m_inner;
    TextOffset m_split;
    std::int64_t m_inserted;
    bool m_isInsertedCode;
};

// コピーしたテキストと、付いている装飾やオブジェクト。同じプロセスの中でだけ使われる
class EditorMimeData final : public QMimeData
{
    Q_OBJECT

public:
    std::string content; // 元の改行のまま
    TextAttributes attributes;
};

// 改行をそろえた後の位置を求める。小さい位置から順に問い合わせること
class ConvertedOffsets
{
public:
    ConvertedOffsets(std::string_view text, LineEnding ending)
        : m_text(text)
        , m_breakLength(static_cast<TextOffset>(lineEndingText(ending).size()))
    {
    }
    TextOffset operator()(TextOffset offset)
    {
        while (m_at < static_cast<std::size_t>(offset) && m_at < m_text.size()) {
            const char c = m_text[m_at++];
            if (c == '\r' && m_at < m_text.size() && m_text[m_at] == '\n')
                ++m_at;
            m_converted += c == '\r' || c == '\n' ? m_breakLength : 1;
        }
        return m_converted;
    }

private:
    std::string_view m_text;
    TextOffset m_breakLength;
    std::size_t m_at = 0;
    TextOffset m_converted = 0;
};
}

TextEditorEngine::TextEditorEngine(QWidget *parent)
    : TextEditorEngine(std::make_unique<Utf8MemoryBuffer>(), std::make_unique<QtTextRenderer>(),
                       parent)
{
}

TextEditorEngine::TextEditorEngine(std::unique_ptr<ITextBuffer> buffer,
                                   std::unique_ptr<ITextRenderer> renderer, QWidget *parent)
    : TextEditorEngine(std::make_shared<TextDocument>(std::move(buffer)), std::move(renderer),
                       parent)
{
}

TextEditorEngine::TextEditorEngine(std::shared_ptr<TextDocument> document, QWidget *parent)
    : TextEditorEngine(std::move(document), std::make_unique<QtTextRenderer>(), parent)
{
}

TextEditorEngine::TextEditorEngine(std::shared_ptr<TextDocument> document,
                                   std::unique_ptr<ITextRenderer> renderer, QWidget *parent)
    : QWidget(parent)
    , m_document(std::move(document))
    , m_buffer(&m_document->buffer())
    , m_history(&m_document->history())
    , m_renderer(std::move(renderer))
    , m_input(std::make_unique<EditorInput>(*this))
    , m_verticalBar(new QScrollBar(Qt::Vertical, this))
    , m_horizontalBar(new QScrollBar(Qt::Horizontal, this))
{
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_InputMethodEnabled);
    setMouseTracking(true);
    setCursor(Qt::IBeamCursor);
    m_verticalBar->setCursor(Qt::ArrowCursor);
    m_horizontalBar->setCursor(Qt::ArrowCursor);
    m_horizontalBar->hide();
    m_verticalBar->installEventFilter(this);
    m_horizontalBar->installEventFilter(this);
    connect(m_verticalBar, &QScrollBar::valueChanged, this, [this](int value) {
        if (!m_updating)
            scrollTo(m_scrollX, value * m_barScale);
    });
    connect(m_horizontalBar, &QScrollBar::valueChanged, this, [this](int value) {
        if (!m_updating)
            scrollTo(value, m_scrollY);
    });
    // ダイアログを閉じてフォーカスが戻った後に、破棄されるダイアログの「フォーカスなし」の通知が
    // 届き、Qt がこのウィンドウの IME を無効にしてしまう (Qt 6.12.1 の Windows で確認)。
    // そのままでは次の1文字目が IME に渡らないので、フォーカスがあれば有効に戻す
    connect(qGuiApp, &QGuiApplication::focusObjectChanged, this, [this](QObject *object) {
        if (object != this && QGuiApplication::focusObject() == this)
            QGuiApplication::inputMethod()->update(Qt::ImEnabled);
    });
    rebuildLineMap();
    createSurface();
    m_document->addView(*this);
}

TextEditorEngine::~TextEditorEngine()
{
    m_input.reset(); // 変換の途中なら、履歴のグループを閉じる
    delete std::exchange(m_surface, nullptr);
    m_document->removeView(*this);
}

TextSelection TextEditorEngine::selection() const
{
    if (m_document->currentView() == this)
        return m_history->selection();
    return {m_anchor.offset, m_caret.offset};
}

void TextEditorEngine::storeSelection(TextSelection selection)
{
    m_anchor = tracked(selection.anchor);
    m_caret = tracked(selection.caret);
}

TextEditorEngine::TrackedPosition TextEditorEngine::tracked(TextOffset offset) const
{
    return {offset, m_buffer->positionAt(offset)};
}

TextEditorEngine::TrackedPosition TextEditorEngine::moved(const TrackedPosition &from,
                                                          const TextChange &change,
                                                          bool staysBefore) const
{
    const TextOffset removedEnd = change.offset + change.removedLength;
    const bool inserted = change.removedLength == 0 && from.offset == change.offset;
    if (from.offset < change.offset || (inserted && staysBefore))
        return from;
    if (from.offset >= removedEnd)
        return tracked(from.offset + change.insertedLength - change.removedLength);
    // 置き換わった中の位置。全置換では広い範囲が一度に置き換わるが、行はほとんど変わらない
    return tracked(std::clamp(m_buffer->offsetAt(from.position), change.offset,
                              change.offset + change.insertedLength));
}

void TextEditorEngine::applyChange(const TextChange &change)
{
    m_lineMap->textChanged(change);
    rowsChanged({change.offset, change.offset + change.insertedLength});
    m_caretAtRowEnd = false;
    m_preferredX = -1;
    m_highlights.clear(); // 位置が合わなくなる
    // 全体が入れ替わったら、前のテキストの幅は忘れる
    if (change.offset == 0 && change.insertedLength == m_buffer->size())
        m_contentWidth = 0;
    m_top = moved(m_top, change);
    if (m_document->currentView() != this) {
        // 選択範囲の端に挿入されたテキストは、選択に含めない
        const TextSelection old = selection();
        m_anchor = moved(m_anchor, change, old.anchor > old.caret);
        m_caret = moved(m_caret, change, old.caret > old.anchor);
        m_selectionMoved |= selection() != old;
        m_keepsTop = true;
    }
    m_editPending = true;
}

void TextEditorEngine::finishEdit()
{
    m_editPending = false;
    if (std::exchange(m_keepsTop, false))
        m_scrollY = rowTop(m_lineMap->rowOf(m_top.offset)) + m_topHidden;
    if (m_document->currentView() != this) {
        // 前後の文字が変わって、CRLF の間などになることがある
        const TextSelection old = selection();
        storeSelection({validPosition(*m_buffer, old.anchor), validPosition(*m_buffer, old.caret)});
        m_selectionMoved |= selection() != old;
    }
    const bool selectionMoved = std::exchange(m_selectionMoved, false);
    updateWrapWidth(); // 行番号の桁数が変わることがある
    updateCompositionHeight();
    updateLayout();
    emit textChanged();
    if (selectionMoved)
        emit selectionChanged();
}

void TextEditorEngine::setRenderOptions(const RenderOptions &options)
{
    const TextOffset top = m_lineMap->rowAt(rowAtY(m_scrollY)).start;
    const QColor background = backgroundColor();
    m_renderer->setOptions(options);
    m_contentWidth = 0;
    rebuildLineMap();
    updateLayout();
    scrollTo(m_scrollX, rowTop(m_lineMap->rowOf(top)));
    if (backgroundColor() != background)
        backgroundChanged();
}

QColor TextEditorEngine::backgroundColor() const
{
    const QColor &color = renderOptions().backgroundColor;
    return color.isValid() ? color : palette().color(QPalette::Base);
}

void TextEditorEngine::setRenderer(std::unique_ptr<ITextRenderer> renderer)
{
    removeSurface();
    // 折り返しのクラスが前の描画エンジンを参照しているので、作り直すまで残しておく
    const std::unique_ptr<ITextRenderer> old = std::exchange(m_renderer, std::move(renderer));
    createSurface();
    setRenderOptions(old->options());
}

void TextEditorEngine::createSurface()
{
    m_surface = m_renderer->createSurface(this, [this] {
        RenderScene content = scene();
        for (QScrollBar *bar : {m_verticalBar, m_horizontalBar}) {
            if (bar->isHidden())
                continue;
            content.overlays.push_back({bar->geometry(), [bar](QPainter &painter) {
                bar->render(&painter, QPoint(), QRegion(), DrawChildren);
            }});
        }
        return content;
    }, [this] { removeSurface(); });
    if (!m_surface)
        return;
    // 入力とフォーカスは、すべてこのウィジェットとスクロールバーで受ける
    m_surface->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_surface->setFocusPolicy(Qt::NoFocus);
    m_surface->hide();
    if (isVisible())
        showSurface();
}

// エディタを表示するまでは、QPainter で描く。QRhiWidget は、一度も表示していないものを
// 繰り返し画像に取り込むと、前の QRhi の資源を使ってしまい、正しく描けない
void TextEditorEngine::showSurface()
{
    // 普通のウィジェットを描き直すと、Qt はウィンドウ全体の画像を GPU に送り直す。大きな画面では
    // それが描画の時間のほとんどになるので、スクロールバーも描画面に描く
    for (QScrollBar *bar : {m_verticalBar, m_horizontalBar})
        bar->setUpdatesEnabled(false);
    m_surface->setGeometry(rect());
    m_surface->raise();
    m_surface->show();
}

void TextEditorEngine::removeSurface()
{
    QWidget *surface = std::exchange(m_surface, nullptr);
    if (!surface)
        return;
    // 描画面の処理の中から呼ばれることがあるので、後で破棄する
    surface->hide();
    surface->deleteLater();
    for (QScrollBar *bar : {m_verticalBar, m_horizontalBar})
        bar->setUpdatesEnabled(true);
    update();
}

// スクロールバーに届く出来事
bool TextEditorEngine::eventFilter(QObject *watched, QEvent *event)
{
    // 子ウィジェットに入っても、このウィジェットに leaveEvent() は届かない
    if (event->type() == QEvent::Enter)
        setNumberPointer({});
    if (!isSurfaceShown())
        return QWidget::eventFilter(watched, event);
    // 描画面に描いているときは、見た目が変わったら描き直す
    switch (event->type()) {
    case QEvent::Enter:
    case QEvent::Leave:
    case QEvent::HoverMove:
    case QEvent::MouseMove:
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    case QEvent::StyleAnimationUpdate:
    case QEvent::EnabledChange:
        updateView();
        break;
    default:
        break;
    }
    return QWidget::eventFilter(watched, event);
}

void TextEditorEngine::updateView()
{
    if (isSurfaceShown())
        m_surface->update();
    else
        update();
}

void TextEditorEngine::setWrapSettings(const WrapSettings &settings)
{
    const TextOffset top = m_lineMap->rowAt(rowAtY(m_scrollY)).start;
    m_wrap = settings;
    m_contentWidth = 0;
    rebuildLineMap();
    updateLayout();
    scrollTo(0, rowTop(m_lineMap->rowOf(top)));
}

void TextEditorEngine::setSelection(TextSelection selection, bool atRowEnd)
{
    m_preferredX = -1;
    applySelection({validPosition(*m_buffer, selection.anchor),
                    validPosition(*m_buffer, selection.caret)},
                   atRowEnd);
}

void TextEditorEngine::applySelection(TextSelection selection, bool atRowEnd)
{
    if (m_document->currentView() == this)
        m_history->setSelection(selection);
    else
        storeSelection(selection);
    m_caretAtRowEnd = atRowEnd;
    caretMoved();
}

void TextEditorEngine::caretMoved()
{
    if (m_editPending)
        m_document->finishEdits();
    restartBlink();
    ensureCaretVisible();
    updateMicroFocus();
    updateView();
    emit selectionChanged();
}

QString TextEditorEngine::selectedText() const
{
    const TextSelection s = selection();
    const TextOffset start = std::min(s.anchor, s.caret);
    return toQString(convertLineBreaks(m_buffer->text(start, std::max(s.anchor, s.caret) - start),
                                       LineEnding::Lf));
}

void TextEditorEngine::setReadOnly(bool readOnly)
{
    m_readOnly = readOnly;
    setAttribute(Qt::WA_InputMethodEnabled, !readOnly);
    updateMicroFocus();
}

void TextEditorEngine::insertText(std::string_view text, EditKind kind)
{
    if (m_readOnly)
        return;
    makeCurrent();
    const TextSelection s = selection();
    const TextOffset start = std::min(s.anchor, s.caret);
    const TextOffset end = std::max(s.anchor, s.caret);
    m_history->replace(start, end - start, convertLineBreaks(text, lineEnding()), kind);
    caretMoved();
}

void TextEditorEngine::insertTab()
{
    if (!m_expandsTabs) {
        insertText("\t", EditKind::Typing);
        return;
    }
    // ウィジェットの幅で結果が変わらないように、折り返しではなく改行からの位置で数える
    const TextSelection s = selection();
    const TextOffset at = std::min(s.anchor, s.caret);
    const TextOffset start = m_buffer->lineStart(m_buffer->lineAt(at));
    const std::string before = m_buffer->text(start, at - start);
    const RowMeasurer measurer(*m_renderer, inlineMetrics(), {start, at});
    const double x = measurer.width(before);
    const IInlineMetrics *metrics = inlineMetrics();
    const bool code = m_renderer->hasCodeFont() && metrics && metrics->insertsCode(at);
    const double tab = code ? m_renderer->codeTabWidth() : m_renderer->tabWidth();
    const double next = (std::floor(x / tab + 1e-6) + 1) * tab;
    // 代わりのフォントの文字があると、空白の幅では割り切れないことがある
    const double space = (code ? m_renderer->codeAdvance(" ", ' ')
                               : m_renderer->advance(" ", ' '))
        * rowScale({start, at});
    const auto count = std::max<long>(1, std::lround((next - x) / std::max(space, 1e-3)));
    insertText(std::string(static_cast<std::size_t>(count), ' '), EditKind::Typing);
}

void TextEditorEngine::insertLineBreak()
{
    std::string text = "\n";
    if (m_autoIndent) {
        // カーソルより後ろの空白は、そのまま新しい行に移るので含めない
        const TextSelection s = selection();
        const TextOffset at = std::min(s.anchor, s.caret);
        const TextOffset start = m_buffer->lineStart(m_buffer->lineAt(at));
        text += indentation(start, at);
    }
    insertText(text, EditKind::Typing);
}

bool TextEditorEngine::isMultiLineSelection() const
{
    const TextSelection s = selection();
    return s.anchor != s.caret && m_buffer->lineAt(s.anchor) != m_buffer->lineAt(s.caret);
}

void TextEditorEngine::indent()
{
    if (!m_expandsTabs) {
        changeIndent([](std::string_view) { return IndentChange{0, 0, "\t"}; });
        return;
    }
    const auto tab = static_cast<std::size_t>(std::max(1, renderOptions().tabColumns));
    changeIndent([tab](std::string_view spaces) {
        const std::size_t column = indentColumns(spaces, tab);
        return IndentChange{spaces.size(), 0, std::string(tab - column % tab, ' ')};
    });
}

void TextEditorEngine::unindent()
{
    const auto tab = static_cast<std::size_t>(std::max(1, renderOptions().tabColumns));
    if (!m_expandsTabs) {
        changeIndent([tab](std::string_view spaces) {
            std::size_t length = 0;
            while (length < std::min(tab, spaces.size()) && spaces[length] == ' ')
                ++length;
            // 1段に満たない空白の後のタブは、合わせて1段になる
            if (length < tab && length < spaces.size())
                ++length;
            return IndentChange{0, length, {}};
        });
        return;
    }
    // 文字の側から行頭に向かって、前のタブ位置まで消す。タブ文字に当たったら、それを消して終わる
    changeIndent([tab](std::string_view spaces) {
        const std::size_t column = indentColumns(spaces, tab);
        const std::size_t excess = column == 0 ? 0 : (column - 1) % tab + 1;
        std::size_t length = 0;
        while (length < excess) {
            ++length;
            if (spaces[spaces.size() - length] == '\t')
                break;
        }
        return IndentChange{spaces.size() - length, length, {}};
    });
}

std::string TextEditorEngine::indentation(TextOffset lineStart, TextOffset end) const
{
    std::string result;
    m_buffer->visit(lineStart, end - lineStart, [&result](std::string_view chunk) {
        const std::size_t length = std::min(chunk.find_first_not_of(" \t"), chunk.size());
        result += chunk.substr(0, length);
        return length == chunk.size();
    });
    return result;
}

void TextEditorEngine::changeIndent(const std::function<IndentChange(std::string_view)> &change)
{
    if (m_readOnly)
        return;
    TextSelection s = selection();
    const bool isEmpty = s.anchor == s.caret;
    const TextOffset to = std::max(s.anchor, s.caret);
    const std::int64_t first = m_buffer->lineAt(std::min(s.anchor, s.caret));
    std::int64_t last = m_buffer->lineAt(to);
    // 行頭で終わる選択範囲は、その行を含まない
    if (last > first && to == m_buffer->lineStart(last))
        --last;
    makeCurrent();
    const EditGroup group(*m_history);
    for (std::int64_t line = last; line >= first; --line) {
        const TextOffset start = m_buffer->lineStart(line);
        const TextOffset end = m_buffer->lineEnd(line);
        if (start == end && first != last)
            continue;
        const IndentChange edit = change(indentation(start, end));
        if (edit.length == 0 && edit.inserted.empty())
            continue;
        const TextOffset offset = start + static_cast<TextOffset>(edit.offset);
        const auto length = static_cast<TextOffset>(edit.length);
        m_history->replace(offset, length, edit.inserted);
        // 同じテキストを選択したままにする。行頭からの選択は、行頭からのままにする
        for (TextOffset *at : {&s.anchor, &s.caret}) {
            if (*at >= offset && (*at > start || isEmpty)) {
                *at = offset + std::max<TextOffset>(*at - offset - length, 0)
                    + static_cast<TextOffset>(edit.inserted.size());
            }
        }
    }
    setSelection(s);
}

void TextEditorEngine::deleteText(CaretMove move)
{
    if (m_readOnly)
        return;
    const TextSelection s = selection();
    if (s.anchor != s.caret) {
        insertText({});
        return;
    }
    bool atRowEnd = false;
    const TextOffset target = moveTarget(move, atRowEnd);
    const EditKind kind = move == CaretMove::Left ? EditKind::Backspace
        : move == CaretMove::Right                ? EditKind::DeleteForward
                                                  : EditKind::Other;
    makeCurrent();
    m_history->replace(std::min(s.caret, target), std::abs(target - s.caret), {}, kind);
    caretMoved();
}

void TextEditorEngine::moveCaret(CaretMove move, bool extendSelection)
{
    const TextSelection s = selection();
    if (!extendSelection && s.anchor != s.caret
        && (move == CaretMove::Left || move == CaretMove::Right)) {
        // 選択を解除して、その端に移る
        const TextOffset edge = move == CaretMove::Left ? std::min(s.anchor, s.caret)
                                                        : std::max(s.anchor, s.caret);
        setSelection({edge, edge});
        return;
    }
    const bool vertical = move == CaretMove::Up || move == CaretMove::Down
        || move == CaretMove::PageUp || move == CaretMove::PageDown;
    if (!vertical)
        m_preferredX = -1;
    bool atRowEnd = false;
    const TextOffset target = moveTarget(move, atRowEnd);
    if (move == CaretMove::PageUp || move == CaretMove::PageDown) {
        const double page = std::max(0.0, m_viewSize.height() - m_renderer->rowHeight());
        scrollTo(m_scrollX, m_scrollY + (move == CaretMove::PageUp ? -page : page));
    }
    applySelection({extendSelection ? s.anchor : target, target}, atRowEnd);
}

TextOffset TextEditorEngine::moveTarget(CaretMove move, bool &atRowEnd)
{
    const TextOffset caret = selection().caret;
    const auto toRow = [&](std::int64_t row) -> TextOffset {
        if (m_preferredX < 0) {
            const DisplayRow current = m_lineMap->rowAt(caretRow());
            m_preferredX = rowMeasurer(current).widthBefore(
                rowText(current), static_cast<std::size_t>(caret - current.start));
        }
        if (row < 0)
            return 0;
        if (row >= m_lineMap->rowCount())
            return m_buffer->size();
        const DisplayRow target = m_lineMap->rowAt(row);
        const std::string text = rowText(target);
        const std::size_t offset = rowMeasurer(target).offsetNearX(text, m_preferredX);
        atRowEnd = offset == text.size() && !target.isLastOfLine;
        return target.start + static_cast<TextOffset>(offset);
    };
    const auto pageTarget = [&](double direction) {
        const double page = std::max(m_renderer->rowHeight(),
                                     m_viewSize.height() - m_renderer->rowHeight());
        const std::int64_t row = caretRow();
        const double y = rowTop(row) + rowHeight(row) / 2 + direction * page;
        return toRow(y < 0 ? -1 : y >= contentHeight() ? m_lineMap->rowCount() : rowAtY(y));
    };
    switch (move) {
    case CaretMove::Left:
        return previousPosition(*m_buffer, caret);
    case CaretMove::Right:
        return nextPosition(*m_buffer, caret);
    case CaretMove::PreviousWord:
        return previousWord(*m_buffer, caret);
    case CaretMove::NextWord:
        return nextWord(*m_buffer, caret);
    case CaretMove::Up:
        return toRow(caretRow() - 1);
    case CaretMove::Down:
        return toRow(caretRow() + 1);
    case CaretMove::PageUp:
        return pageTarget(-1);
    case CaretMove::PageDown:
        return pageTarget(1);
    case CaretMove::RowStart:
        return m_lineMap->rowAt(caretRow()).start;
    case CaretMove::RowEnd: {
        const DisplayRow row = m_lineMap->rowAt(caretRow());
        atRowEnd = !row.isLastOfLine;
        return row.end;
    }
    case CaretMove::DocumentStart:
        return 0;
    case CaretMove::DocumentEnd:
        break;
    }
    return m_buffer->size();
}

void TextEditorEngine::undo()
{
    if (m_readOnly)
        return;
    makeCurrent();
    if (const auto restored = m_history->undo())
        setSelection(*restored);
}

void TextEditorEngine::redo()
{
    if (m_readOnly)
        return;
    makeCurrent();
    if (const auto restored = m_history->redo())
        setSelection(*restored);
}

void TextEditorEngine::cut()
{
    if (m_readOnly)
        return;
    copy();
    insertText({});
}

void TextEditorEngine::copy()
{
    if (std::unique_ptr<QMimeData> mime = createMimeData())
        QGuiApplication::clipboard()->setMimeData(mime.release());
}

void TextEditorEngine::paste()
{
    if (m_readOnly)
        return;
    if (const QMimeData *mime = QGuiApplication::clipboard()->mimeData())
        insertMimeData(*mime);
}

std::unique_ptr<QMimeData> TextEditorEngine::createMimeData() const
{
    const TextSelection s = selection();
    const TextRange range{std::min(s.anchor, s.caret), std::max(s.anchor, s.caret)};
    if (range.start == range.end)
        return nullptr;
    auto mime = std::make_unique<EditorMimeData>();
    mime->content = m_buffer->text(range.start, range.end - range.start);
    mime->attributes = m_document->decorations().attributes(range);
    // 他のアプリには、オブジェクトを表す文字を除いて渡す
    std::string plain = mime->content;
    const PlacedObjects &objects = mime->attributes.objects;
    for (auto placed = objects.rbegin(); placed != objects.rend(); ++placed)
        plain.erase(static_cast<std::size_t>(placed->offset), objectCharacter.size());
    mime->setText(toQString(convertLineBreaks(plain, LineEnding::Lf)));
    return mime;
}

bool TextEditorEngine::insertMimeData(const QMimeData &mime)
{
    const auto *own = qobject_cast<const EditorMimeData *>(&mime);
    if (!own) {
        if (!mime.hasText() || mime.text().isEmpty())
            return false;
        insertText(mime.text().toStdString());
        return true;
    }
    // 貼り付けの間にクリップボードが変わってもよいように、写しを使う
    const std::string content = own->content;
    TextAttributes attributes = own->attributes;
    insertText(content);
    if (attributes.isEmpty())
        return true;
    ConvertedOffsets styleOffset(content, lineEnding());
    for (StyleSpan &span : attributes.styles) {
        const TextOffset start = styleOffset(span.offset);
        span.length = styleOffset(span.end()) - start;
        span.offset = start;
    }
    ConvertedOffsets objectOffset(content, lineEnding());
    for (PlacedObject &placed : attributes.objects)
        placed.offset = objectOffset(placed.offset);
    const TextOffset end = selection().caret;
    const TextOffset length
        = ConvertedOffsets(content, lineEnding())(static_cast<TextOffset>(content.size()));
    m_document->decorations().setAttributes({end - length, end}, attributes);
    ensureCaretVisible();
    return true;
}

void TextEditorEngine::selectAll()
{
    // 表示位置は動かさない
    m_preferredX = -1;
    m_caretAtRowEnd = false;
    if (m_document->currentView() == this)
        m_history->setSelection({0, m_buffer->size()});
    else
        storeSelection({0, m_buffer->size()});
    restartBlink();
    updateMicroFocus();
    updateView();
    emit selectionChanged();
}

void TextEditorEngine::setDecorations(std::unique_ptr<ITextDecorations> decorations)
{
    m_decorationUse = DecorationUse::All;
    m_document->setDecorations(std::move(decorations));
}

void TextEditorEngine::setDecorationUse(DecorationUse use)
{
    if (use == m_decorationUse)
        return;
    m_decorationUse = use;
    decorationsReplaced();
}

void TextEditorEngine::decorationsReplaced()
{
    rebuildLineMap();
    updateLayout();
}

const IInlineMetrics *TextEditorEngine::inlineMetrics() const
{
    return m_decorationUse == DecorationUse::All ? m_document->decorations().inlineMetrics()
                                                 : nullptr;
}

StyleSpans TextEditorEngine::stylesIn(TextRange range) const
{
    if (m_decorationUse == DecorationUse::None)
        return {};
    StyleSpans styles = m_document->decorations().styles(range);
    if (m_decorationUse == DecorationUse::Styles) {
        // 文字の幅は変えられない
        for (StyleSpan &span : styles)
            span.style.codeFont = false;
    }
    return styles;
}

PlacedObjects TextEditorEngine::objectsIn(TextRange range) const
{
    return m_decorationUse == DecorationUse::All ? m_document->decorations().objectsIn(range)
                                                 : PlacedObjects();
}

void TextEditorEngine::decorationsChanged(TextRange range, DecorationChange kind)
{
    if (m_decorationUse == DecorationUse::None)
        return;
    if (kind == DecorationChange::CodeFont && !m_renderer->hasCodeFont())
        kind = DecorationChange::Appearance;
    if (kind == DecorationChange::Appearance) {
        const TextRange visible = visibleRange();
        if (range.start <= visible.end && range.end >= visible.start)
            updateView();
        return;
    }
    if (inlineMetrics()) {
        // 文字の幅が変わるので、この範囲の行を折り返し直す
        const std::int64_t length = range.end - range.start;
        if (m_editPending) {
            m_lineMap->textChanged({range.start, length, length});
            rowsChanged(range);
            return; // 画面への反映は finishEdit() で行う
        }
        // 見えている所より上の高さが変わっても、先頭に見えているテキストの位置を保つ
        const std::int64_t oldRow = rowAtY(m_scrollY);
        const TextOffset top = m_lineMap->rowAt(oldRow).start;
        const double inside = m_scrollY - rowTop(oldRow);
        m_lineMap->textChanged({range.start, length, length});
        rowsChanged(range);
        if (range.start < top)
            m_scrollY = rowTop(m_lineMap->rowOf(top)) + inside;
        updateLayout();
    }
    updateView();
}

TextRange TextEditorEngine::visibleRange() const
{
    return {m_lineMap->rowAt(rowAtY(m_scrollY)).start,
            m_lineMap->rowAt(rowAtY(m_scrollY + m_viewSize.height())).end};
}

void TextEditorEngine::setHighlights(std::vector<SearchMatch> highlights)
{
    m_highlights = std::move(highlights);
    updateView();
}

void TextEditorEngine::setInputHandler(std::unique_ptr<EditorInput> input)
{
    m_input = std::move(input);
}

void TextEditorEngine::setComposition(Composition composition)
{
    if (m_composition.text.empty() && composition.text.empty())
        return;
    m_composition = std::move(composition);
    updateCompositionHeight();
    updateLayout();
    restartBlink();
    ensureCaretVisible();
    updateMicroFocus();
}

void TextEditorEngine::updateCompositionHeight()
{
    m_compositionHeight = 0;
    if (m_composition.text.empty())
        return;
    const ComposedLine line = composedLine();
    const double old = rowTop(line.firstRow + line.oldRows) - rowTop(line.firstRow);
    m_compositionHeight = std::max(0.0, line.height(line.rows.size()) - old);
}

std::string TextEditorEngine::rowText(const DisplayRow &row) const
{
    return m_buffer->text(row.start, row.end - row.start);
}

RowMeasurer TextEditorEngine::rowMeasurer(const DisplayRow &row) const
{
    return RowMeasurer(*m_renderer, inlineMetrics(), {row.start, row.end});
}

double TextEditorEngine::rowScale(TextRange range) const
{
    const IInlineMetrics *metrics = inlineMetrics();
    return metrics ? metrics->scale(range) : 1;
}

RowExtent TextEditorEngine::rowExtent(TextRange range) const
{
    const double scale = rowScale(range);
    const double ascent = m_renderer->rowAscent() * scale;
    const double height = m_renderer->rowHeight() * scale;
    const RowExtent extent{ascent, (scale == 1 ? height : std::ceil(height)) - ascent};
    if (!isCodeTaller() || inlineMetrics()->codeRanges(range).empty())
        return extent;
    return withCode(extent, scale);
}

bool TextEditorEngine::isCodeTaller() const
{
    const ITextRenderer &r = *m_renderer;
    return r.hasCodeFont() && inlineMetrics()
        && (r.codeRowAscent() > r.rowAscent()
            || r.codeRowHeight() - r.codeRowAscent() > r.rowHeight() - r.rowAscent());
}

// コード用のフォントも入る高さ。ベースラインはそろえる
RowExtent TextEditorEngine::withCode(RowExtent extent, double scale) const
{
    const double ascent = m_renderer->codeRowAscent() * scale;
    const double descent = m_renderer->codeRowHeight() * scale - ascent;
    const double top = std::max(extent.ascent, ascent);
    return {top, std::ceil(top + std::max(extent.descent, descent)) - top};
}

double TextEditorEngine::ComposedLine::height(std::size_t count) const
{
    double sum = 0;
    for (std::size_t i = 0; i < count; ++i)
        sum += extents[i].ascent + extents[i].descent;
    return sum;
}

std::int64_t TextEditorEngine::caretRow() const
{
    const TextOffset caret = selection().caret;
    const std::int64_t row = m_lineMap->rowOf(caret);
    if (m_caretAtRowEnd && row > 0) {
        const DisplayRow display = m_lineMap->rowAt(row);
        if (display.start == caret && !display.isFirstOfLine)
            return row - 1;
    }
    return row;
}

TextEditorEngine::ComposedLine TextEditorEngine::composedLine() const
{
    const TextOffset caret = selection().caret;
    ComposedLine result;
    result.line = m_buffer->lineAt(caret);
    const TextOffset start = m_buffer->lineStart(result.line);
    result.firstRow = m_lineMap->rowOf(start);
    result.oldRows = m_lineMap->rowOf(m_buffer->lineEnd(result.line)) - result.firstRow + 1;

    std::string text = m_buffer->lineText(result.line);
    const StyleSpans styles = stylesIn({start, start + static_cast<TextOffset>(text.size())});
    const auto lineLength = static_cast<TextOffset>(text.size());
    const auto begin = static_cast<std::size_t>(caret - start);
    const std::size_t end = begin + m_composition.text.size();
    const std::size_t caretAt = begin + std::min(m_composition.caret, m_composition.text.size());
    text.insert(begin, m_composition.text);
    result.scale = rowScale({start, start + lineLength});

    const auto composedLength = static_cast<std::int64_t>(end - begin);
    const PlacedObjects objects = objectsIn({start, start + lineLength});
    const bool isInsertedCode = m_renderer->hasCodeFont() && inlineMetrics()
        && inlineMetrics()->insertsCode(caret);
    TextStyle insertedStyle;
    insertedStyle.codeFont = true;
    std::optional<ComposedMetrics> metrics;
    if (const IInlineMetrics *inner = inlineMetrics())
        metrics.emplace(*inner, caret, composedLength, isInsertedCode);
    const IInlineMetrics *composedMetrics = metrics ? &*metrics : nullptr;
    std::vector<std::int64_t> bounds = m_lineMap->wrapText(text, start, composedMetrics);
    bounds.insert(bounds.begin(), 0);
    bounds.push_back(static_cast<std::int64_t>(text.size()));
    for (std::size_t i = 0; i + 1 < bounds.size(); ++i) {
        const auto rowBegin = static_cast<std::size_t>(bounds[i]);
        const auto rowEnd = static_cast<std::size_t>(bounds[i + 1]);
        const auto inRow = [&](std::size_t offset) {
            return std::clamp(offset, rowBegin, rowEnd) - rowBegin;
        };
        ComposedRow row;
        row.text = text.substr(rowBegin, rowEnd - rowBegin);
        row.begin = inRow(begin);
        row.end = inRow(end);
        row.caret = inRow(caretAt);
        if (caretAt >= rowBegin)
            result.caretRow = i;
        for (CompositionSegment segment : m_composition.segments) {
            segment.begin = inRow(begin + segment.begin);
            segment.end = inRow(begin + segment.end);
            if (segment.begin < segment.end)
                row.segments.push_back(segment);
        }
        // 変換中の文字の前後に分けて、装飾の位置を直す
        const auto addStyle = [&](TextOffset from, TextOffset to, const TextStyle &style) {
            const std::size_t first = inRow(static_cast<std::size_t>(from));
            const std::size_t last = inRow(static_cast<std::size_t>(to));
            if (from < to && first < last) {
                row.styles.push_back({static_cast<TextOffset>(first),
                                      static_cast<std::int64_t>(last - first), style});
            }
        };
        const auto split = static_cast<TextOffset>(begin);
        const TextOffset inserted = composedLength;
        for (const StyleSpan &span : styles) {
            addStyle(std::max<TextOffset>(span.offset - start, 0),
                     std::min(span.end() - start, split), span.style);
        }
        if (isInsertedCode)
            addStyle(split, split + inserted, insertedStyle);
        for (const StyleSpan &span : styles) {
            addStyle(std::max(span.offset - start, split) + inserted,
                     std::min(span.end() - start, lineLength) + inserted, span.style);
        }
        for (const PlacedObject &placed : objects) {
            const TextOffset relative = placed.offset - start;
            const auto at = static_cast<std::size_t>(relative < split ? relative
                                                                      : relative + inserted);
            if (at >= rowBegin && at < rowEnd)
                row.objects.push_back({static_cast<TextOffset>(at - rowBegin), placed.object});
        }
        // この表示行の、変換中の文字を除いた範囲
        const auto original = [&](std::size_t offset) {
            const auto at = static_cast<TextOffset>(offset);
            return start + (at <= split ? at : std::max(split, at - inserted));
        };
        result.extents.push_back(rowExtent({original(rowBegin), original(rowEnd)}));
        if (isInsertedCode && isCodeTaller() && row.begin < row.end)
            result.extents.back() = withCode(result.extents.back(), result.scale);
        const RowMeasurer measurer(*m_renderer, composedMetrics,
                                   {start + static_cast<TextOffset>(rowBegin),
                                    start + static_cast<TextOffset>(rowEnd)});
        result.widths.push_back(measurer.width(row.text));
        if (result.caretRow == i)
            result.caretX = measurer.widthBefore(row.text, row.caret);
        result.rows.push_back(std::move(row));
    }
    return result;
}

QRectF TextEditorEngine::caretInContent() const
{
    const double left = m_renderer->textLeft(m_buffer->lineCount());
    if (!m_composition.text.empty()) {
        const ComposedLine line = composedLine();
        const double baseline = rowTop(line.firstRow) + line.height(line.caretRow)
            + line.extents[line.caretRow].ascent;
        return {left + line.caretX, baseline - m_renderer->rowAscent() * line.scale, 1,
                m_renderer->rowHeight() * line.scale};
    }
    const std::int64_t index = caretRow();
    const DisplayRow row = m_lineMap->rowAt(index);
    const double x = rowMeasurer(row).widthBefore(
        rowText(row), static_cast<std::size_t>(selection().caret - row.start));
    // オブジェクトで高くなった行でも、文字の高さにする
    const double scale = rowScale({row.start, row.end});
    const double baseline = rowTop(index) + rowExtent({row.start, row.end}).ascent;
    return {left + x, baseline - m_renderer->rowAscent() * scale, 1,
            m_renderer->rowHeight() * scale};
}

QRectF TextEditorEngine::caretRect() const
{
    return caretInContent().translated(-m_scrollX, -m_scrollY);
}

QRectF TextEditorEngine::textRect() const
{
    const double left = std::min(m_renderer->textLeft(m_buffer->lineCount()), m_viewSize.width());
    return {left, 0, m_viewSize.width() - left, m_viewSize.height()};
}

TextHit TextEditorEngine::hitTest(QPointF position) const
{
    const DisplayRow row = m_lineMap->rowAt(rowAtY(position.y() + m_scrollY));
    const std::string text = rowText(row);
    const double x = position.x() + m_scrollX - m_renderer->textLeft(m_buffer->lineCount());
    const std::size_t offset = rowMeasurer(row).offsetNearX(text, x);
    return {row.start + static_cast<TextOffset>(offset),
            offset == text.size() && !row.isLastOfLine};
}

void TextEditorEngine::ensureCaretVisible()
{
    const QRectF caret = caretInContent();
    const double left = m_renderer->textLeft(m_buffer->lineCount());
    double y = m_scrollY;
    if (caret.bottom() > y + m_viewSize.height())
        y = caret.bottom() - m_viewSize.height();
    if (caret.top() < y)
        y = caret.top();

    double x = m_scrollX;
    if (m_wrap.mode != WrapMode::Pixels || m_wrap.pixels > 0) {
        // 端に近づいたら、先が少し見えるところまで動かす
        const double textWidth = std::max(0.0, m_viewSize.width() - left);
        const double slack = std::min(40.0, textWidth / 4);
        const double caretX = caret.left() - left;
        m_contentWidth = std::max(m_contentWidth, caretX);
        if (caretX > x + textWidth - 8)
            x = caretX - textWidth + slack;
        if (caretX < x)
            x = std::max(0.0, caretX - slack);
    }
    if (x != m_scrollX || y != m_scrollY)
        scrollTo(x, y);
}

QVariant TextEditorEngine::inputMethodQuery(Qt::InputMethodQuery query) const
{
    // 前後のテキストとして渡す長さ。非常に長い行でも全体は渡さない
    constexpr TextOffset around = 1024;
    const TextSelection s = selection();
    const std::int64_t line = m_buffer->lineAt(s.caret);
    TextOffset start = std::max(m_buffer->lineStart(line), s.caret - around);
    start = validPosition(*m_buffer, start);
    const TextOffset end = validPosition(*m_buffer,
                                         std::min(m_buffer->lineEnd(line), s.caret + around));
    const auto units = [&](TextOffset offset) {
        offset = std::clamp(offset, start, end);
        return static_cast<int>(toQString(m_buffer->text(start, offset - start)).size());
    };
    switch (query) {
    case Qt::ImEnabled:
        return !m_readOnly;
    case Qt::ImReadOnly:
        return m_readOnly;
    case Qt::ImCursorRectangle:
        return caretRect();
    case Qt::ImFont:
        return m_renderer->options().font;
    case Qt::ImHints:
        return static_cast<int>(Qt::ImhMultiLine | inputMethodHints());
    case Qt::ImCursorPosition:
        return units(s.caret);
    case Qt::ImAnchorPosition:
        return units(s.anchor);
    case Qt::ImSurroundingText:
        return toQString(m_buffer->text(start, end - start));
    case Qt::ImTextBeforeCursor:
        return toQString(m_buffer->text(start, s.caret - start));
    case Qt::ImTextAfterCursor:
        return toQString(m_buffer->text(s.caret, end - s.caret));
    case Qt::ImCurrentSelection:
        return selectedText();
    default:
        return QWidget::inputMethodQuery(query);
    }
}

void TextEditorEngine::restartBlink()
{
    m_blinkOn = true;
    const int period = QGuiApplication::styleHints()->cursorFlashTime();
    if (hasFocus() && period > 0)
        m_blinkTimer.start(period / 2, this);
    else
        m_blinkTimer.stop();
}

void TextEditorEngine::timerEvent(QTimerEvent *event)
{
    if (event->timerId() != m_blinkTimer.timerId()) {
        QWidget::timerEvent(event);
        return;
    }
    m_blinkOn = !m_blinkOn;
    updateView();
}

bool TextEditorEngine::isSurfaceShown() const
{
    return m_surface && !m_surface->isHidden();
}

bool TextEditorEngine::event(QEvent *event)
{
    switch (event->type()) {
    case QEvent::Show:
        if (m_surface && m_surface->isHidden())
            showSurface();
        break;
    case QEvent::PaletteChange:
    case QEvent::StyleChange:
    case QEvent::EnabledChange:
    case QEvent::ActivationChange:
        updateView(); // Qt が描き直すのは、このウィジェットだけ
        break;
    default:
        break;
    }
    if (event->type() == QEvent::ShortcutOverride
        && m_input->wantsKey(*static_cast<QKeyEvent *>(event))) {
        event->accept();
        return true;
    }
    return QWidget::event(event);
}

// Tab は文字として入力する
bool TextEditorEngine::focusNextPrevChild(bool next)
{
    return m_readOnly && QWidget::focusNextPrevChild(next);
}

void TextEditorEngine::keyPressEvent(QKeyEvent *event)
{
    if (!m_input->keyPress(*event))
        QWidget::keyPressEvent(event);
}

void TextEditorEngine::inputMethodEvent(QInputMethodEvent *event)
{
    m_input->inputMethod(*event);
}

void TextEditorEngine::mousePressEvent(QMouseEvent *event)
{
    m_input->mousePress(*event);
}

void TextEditorEngine::mouseMoveEvent(QMouseEvent *event)
{
    const QPointF at = event->position();
    const bool overNumbers = renderOptions().showLineNumbers && at.x() >= 0
        && at.x() < textRect().left() && at.y() >= 0 && at.y() < m_viewSize.height();
    setNumberPointer(overNumbers ? std::optional<double>(at.y()) : std::nullopt);
    m_input->mouseMove(*event);
}

void TextEditorEngine::leaveEvent(QEvent *event)
{
    setNumberPointer({});
    QWidget::leaveEvent(event);
}

void TextEditorEngine::setNumberPointer(std::optional<double> y)
{
    const std::int64_t before = pointedRow();
    m_numberPointer = y;
    if (!renderOptions().showLineGuide)
        return;
    // 変換中の文字で行が増えているときは、表示行の番号だけでは決まらない
    if (pointedRow() != before || !m_composition.text.empty())
        updateView();
}

std::int64_t TextEditorEngine::pointedRow() const
{
    if (!m_numberPointer || *m_numberPointer + m_scrollY >= totalHeight())
        return -1;
    return rowAtY(*m_numberPointer + m_scrollY);
}

void TextEditorEngine::mouseReleaseEvent(QMouseEvent *event)
{
    m_input->mouseRelease(*event);
}

void TextEditorEngine::mouseDoubleClickEvent(QMouseEvent *event)
{
    m_input->mouseDoubleClick(*event);
}

double TextEditorEngine::totalHeight() const
{
    return contentHeight() + m_compositionHeight;
}

double TextEditorEngine::wrapWidth() const
{
    if (m_wrap.pixels > 0)
        return m_wrap.pixels;
    // 行末のカーソルが隠れないように、少し空ける
    return m_viewSize.width() - m_renderer->textLeft(m_buffer->lineCount()) - 4;
}

void TextEditorEngine::rebuildLineMap()
{
    switch (m_wrap.mode) {
    case WrapMode::None:
        m_lineMap = std::make_unique<UnwrappedLineMap>(*m_buffer);
        break;
    case WrapMode::Characters:
        m_lineMap = std::make_unique<CharacterLineMap>(*m_buffer, m_wrap.characters,
                                                       m_renderer->options().tabColumns,
                                                       m_wrap.wordWrap);
        break;
    case WrapMode::Pixels:
        m_wrapWidth = wrapWidth();
        m_lineMap = std::make_unique<PixelLineMap>(*m_buffer, *m_renderer, m_wrapWidth,
                                                   m_wrap.wordWrap, inlineMetrics());
        break;
    }
    rowsChanged({0, m_buffer->size()});
}

void TextEditorEngine::updateWrapWidth()
{
    if (m_wrap.mode != WrapMode::Pixels || wrapWidth() == m_wrapWidth)
        return;
    // 先頭に見えているテキストの位置を保つ
    const TextOffset top = m_lineMap->rowAt(rowAtY(m_scrollY)).start;
    rebuildLineMap();
    m_scrollY = rowTop(m_lineMap->rowOf(top));
}

double TextEditorEngine::rowTop(std::int64_t row) const
{
    return static_cast<double>(row) * m_renderer->rowHeight();
}

double TextEditorEngine::rowHeight(std::int64_t) const
{
    return m_renderer->rowHeight();
}

std::int64_t TextEditorEngine::rowAtY(double y) const
{
    const auto row = static_cast<std::int64_t>(std::floor(y / m_renderer->rowHeight()));
    return std::clamp<std::int64_t>(row, 0, m_lineMap->rowCount() - 1);
}

double TextEditorEngine::contentHeight() const
{
    return static_cast<double>(m_lineMap->rowCount()) * m_renderer->rowHeight();
}

void TextEditorEngine::scrollTo(double x, double y)
{
    const double maxX = m_contentWidth + m_renderer->textLeft(m_buffer->lineCount()) + 8
        - m_viewSize.width();
    m_scrollX = std::clamp(x, 0.0, std::max(0.0, maxX));
    m_scrollY = std::clamp(y, 0.0, std::max(0.0, totalHeight() - m_viewSize.height()));
    updateLayout();
}

// 見えている表示行の幅を調べて、横スクロールの範囲を広げる
void TextEditorEngine::updateContentWidth()
{
    const bool fitsWidth = m_wrap.mode == WrapMode::Pixels && m_wrap.pixels <= 0;
    if (fitsWidth) {
        m_contentWidth = 0;
        return;
    }
    if (!m_composition.text.empty()) {
        for (const double width : composedLine().widths)
            m_contentWidth = std::max(m_contentWidth, width);
    }
    const std::int64_t last = rowAtY(m_scrollY + m_viewSize.height());
    for (std::int64_t row = rowAtY(m_scrollY); row <= last; ++row) {
        const DisplayRow display = m_lineMap->rowAt(row);
        const TextOffset length = display.end - display.start;
        double width = 0;
        if (length > static_cast<TextOffset>(exactWidthLimit)) {
            width = static_cast<double>(length) * m_renderer->advance("0", '0');
        } else {
            std::string text = rowText(display);
            if (renderOptions().showEndOfFile && display.end >= m_buffer->size())
                text += endOfFileMark;
            width = rowMeasurer(display).width(text);
        }
        m_contentWidth = std::max(m_contentWidth, width);
    }
}

void TextEditorEngine::updateLayout()
{
    updateContentWidth();
    const double totalWidth = m_contentWidth + m_renderer->textLeft(m_buffer->lineCount()) + 8;
    m_updating = true;
    const bool horizontal = m_contentWidth > 0 && totalWidth > m_verticalBar->x();
    if (m_horizontalBar->isHidden() == horizontal)
        m_horizontalBar->setVisible(horizontal);
    layoutScrollBars();

    const double maxX = std::max(0.0, totalWidth - m_viewSize.width());
    const double maxY = std::max(0.0, totalHeight() - m_viewSize.height());
    m_scrollX = horizontal ? std::min(m_scrollX, maxX) : 0;
    m_scrollY = std::min(m_scrollY, maxY);

    m_barScale = std::max(1.0, maxY / maxBarRange);
    m_verticalBar->setRange(0, static_cast<int>(std::ceil(maxY / m_barScale)));
    m_verticalBar->setPageStep(std::max(1, static_cast<int>(m_viewSize.height() / m_barScale)));
    m_verticalBar->setSingleStep(
        std::max(1, static_cast<int>(m_renderer->rowHeight() / m_barScale)));
    m_verticalBar->setValue(static_cast<int>(std::lround(m_scrollY / m_barScale)));
    m_horizontalBar->setRange(0, static_cast<int>(std::min(maxBarRange, std::ceil(maxX))));
    m_horizontalBar->setPageStep(std::max(1, static_cast<int>(m_viewSize.width())));
    m_horizontalBar->setSingleStep(20);
    m_horizontalBar->setValue(static_cast<int>(std::lround(std::min(maxBarRange, m_scrollX))));
    m_updating = false;

    const std::int64_t top = rowAtY(m_scrollY);
    m_top = tracked(m_lineMap->rowAt(top).start);
    m_topHidden = m_scrollY - rowTop(top);
    updateView();
}

void TextEditorEngine::layoutScrollBars()
{
    const int barWidth = m_verticalBar->sizeHint().width();
    const int barHeight = m_horizontalBar->isHidden() ? 0 : m_horizontalBar->sizeHint().height();
    const int viewWidth = std::max(0, width() - barWidth);
    const int viewHeight = std::max(0, height() - barHeight);
    m_verticalBar->setGeometry(viewWidth, 0, barWidth, viewHeight);
    m_horizontalBar->setGeometry(0, viewHeight, viewWidth, barHeight);
    m_viewSize = QSizeF(viewWidth, viewHeight);
    if (m_surface)
        m_surface->setGeometry(rect());
}

void TextEditorEngine::paintEvent(QPaintEvent *)
{
    if (isSurfaceShown())
        return; // 全体を描画面が覆っている
    QPainter painter(this);
    painter.fillRect(rect(), palette().color(QPalette::Window)); // スクロールバーの間の隅
    painter.setClipRect(QRectF(QPointF(0, 0), m_viewSize));
    m_renderer->paint(painter, scene());
}

RenderScene TextEditorEngine::scene() const
{
    RenderScene scene;
    scene.reader = m_buffer;
    scene.size = m_viewSize;
    scene.scrollX = m_scrollX;
    scene.palette = palette();
    scene.selection = selection();
    const bool composing = !m_composition.text.empty();
    scene.caretVisible = hasFocus() && m_blinkOn && (!composing || m_composition.caretVisible);
    ComposedLine composed;
    if (composing)
        composed = composedLine();
    const std::int64_t caretRowIndex = composing ? -1 : caretRow();
    const std::int64_t rowCount = m_lineMap->rowCount();
    double shift = 0; // 変換中の文字で行が増えた分、後の行を下げる
    std::int64_t row = rowAtY(m_scrollY);
    if (composing && row >= composed.firstRow && row < composed.firstRow + composed.oldRows)
        row = composed.firstRow;
    while (row < rowCount) {
        const double top = rowTop(row) - m_scrollY + shift;
        if (top >= m_viewSize.height())
            break;
        if (!composing || row != composed.firstRow) {
            const DisplayRow display = m_lineMap->rowAt(row);
            RenderRow item{display, top, rowHeight(row),
                           rowExtent({display.start, display.end}).ascent,
                           rowScale({display.start, display.end}), row == caretRowIndex, {}};
            scene.rows.push_back(std::move(item));
            ++row;
            continue;
        }
        const TextOffset start = m_buffer->lineStart(composed.line);
        const TextOffset end = m_buffer->lineEnd(composed.line);
        for (std::size_t i = 0; i < composed.rows.size(); ++i) {
            const RowExtent extent = composed.extents[i];
            const double height = extent.ascent + extent.descent;
            const double rowY = top + composed.height(i);
            if (rowY + height <= 0 || rowY >= m_viewSize.height())
                continue;
            const DisplayRow display{composed.line, start, end, i == 0,
                                     i + 1 == composed.rows.size()};
            scene.rows.push_back(
                {display, rowY, height, extent.ascent, composed.scale, i == composed.caretRow,
                 std::move(composed.rows[i])});
        }
        row += composed.oldRows;
        shift = top + composed.height(composed.rows.size())
            - (rowTop(composed.firstRow + composed.oldRows) - m_scrollY);
    }
    if (!scene.rows.empty()) {
        // 見える範囲の装飾と強調だけを渡す
        const TextOffset first = scene.rows.front().row.start;
        const TextOffset end = scene.rows.back().row.end;
        scene.styles = stylesIn({first, end});
        scene.objects = objectsIn({first, end});
        auto match = std::partition_point(
            m_highlights.begin(), m_highlights.end(),
            [first](const SearchMatch &m) { return m.offset + m.length <= first; });
        for (; match != m_highlights.end() && match->offset < end; ++match)
            scene.highlights.push_back({match->offset, match->offset + match->length});
    }
    if (m_numberPointer) {
        for (const RenderRow &item : scene.rows) {
            if (item.top <= *m_numberPointer && *m_numberPointer < item.top + item.height)
                scene.guideLine = item.row.line;
        }
    }
    return scene;
}

void TextEditorEngine::resizeEvent(QResizeEvent *)
{
    layoutScrollBars();
    updateWrapWidth();
    updateLayout();
}

void TextEditorEngine::wheelEvent(QWheelEvent *event)
{
    QPointF delta = event->pixelDelta();
    if (delta.isNull()) {
        const double step = QApplication::wheelScrollLines() * m_renderer->rowHeight() / 120.0;
        delta = QPointF(event->angleDelta()) * step;
    }
    if ((event->modifiers() & Qt::ShiftModifier) && delta.x() == 0)
        delta = delta.transposed();
    scrollTo(m_scrollX - delta.x(), m_scrollY - delta.y());
    event->accept();
}

void TextEditorEngine::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::StyleChange) {
        layoutScrollBars();
        updateWrapWidth();
        updateLayout();
    } else if (event->type() == QEvent::PaletteChange) {
        updateView();
        backgroundChanged();
    }
    QWidget::changeEvent(event);
}

void TextEditorEngine::focusInEvent(QFocusEvent *)
{
    makeCurrent();
    restartBlink();
    updateView();
}

void TextEditorEngine::focusOutEvent(QFocusEvent *)
{
    m_blinkTimer.stop();
    updateView();
}

} // namespace igusado::igusa

#include "texteditorengine.moc"
