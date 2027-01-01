// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/editor/textdocument.h>

#include <igusado/igusa/editor/texteditorengine.h>

#include <algorithm>
#include <utility>

namespace igusado::igusa {

TextDocument::TextDocument(std::unique_ptr<ITextBuffer> buffer)
    : m_buffer(std::move(buffer))
    , m_history(*m_buffer)
{
    setDecorations(std::make_unique<NoDecorations>());
    m_listener = m_buffer->addChangeListener(
        [this](const TextChange &change) { textChanged(change); });
}

TextDocument::~TextDocument()
{
    m_buffer->removeChangeListener(m_listener);
}

void TextDocument::addView(TextEditorEngine &view)
{
    m_views.push_back(&view);
    if (!m_current)
        setCurrentView(view);
}

void TextDocument::removeView(TextEditorEngine &view)
{
    m_views.erase(std::remove(m_views.begin(), m_views.end(), &view), m_views.end());
    if (m_current != &view)
        return;
    m_current = nullptr;
    if (!m_views.empty())
        setCurrentView(*m_views.front());
}

void TextDocument::setCurrentView(TextEditorEngine &view)
{
    // 編集の途中では、履歴の選択範囲がまだ決まっていない
    if (m_current == &view || m_history.isApplying())
        return;
    if (m_current)
        m_current->storeSelection(m_history.selection());
    const TextSelection selection = view.selection();
    m_current = &view;
    m_history.setSelection(selection);
}

void TextDocument::setDecorations(std::unique_ptr<ITextDecorations> decorations)
{
    m_history.setDecorations(decorations.get());
    // 今の折り返しは古い装飾を参照しているので、作り直してから古い方を破棄する
    const std::unique_ptr<ITextDecorations> old
        = std::exchange(m_decorations, std::move(decorations));
    m_decorations->setChangeCallback([this](TextRange range, DecorationChange kind) {
        forEachView([&](TextEditorEngine &view) { view.decorationsChanged(range, kind); });
    });
    forEachView([](TextEditorEngine &view) { view.decorationsReplaced(); });
}

void TextDocument::textChanged(const TextChange &change)
{
    // 折り返しは装飾 (行の中のオブジェクトの幅) を使うので、装飾を先に更新する
    m_decorations->textChanged(change);
    // 画面への反映の途中で、ほかのエディタの折り返しも使われることがある。先にすべて更新しておく
    forEachView([&](TextEditorEngine &view) { view.applyChange(change); });
    if (!m_history.isBatching()) {
        finishEdits();
    } else if (!m_finishScheduled) {
        // ふつうは編集の後のカーソルの更新で反映する。それがないときのために予約もする
        m_finishScheduled = true;
        QMetaObject::invokeMethod(
            this,
            [this] {
                m_finishScheduled = false;
                finishEdits();
            },
            Qt::QueuedConnection);
    }
}

void TextDocument::finishEdits()
{
    forEachView([](TextEditorEngine &view) {
        if (view.m_editPending)
            view.finishEdit();
    });
}

void TextDocument::forEachView(const std::function<void(TextEditorEngine &)> &function)
{
    const std::vector<TextEditorEngine *> views = m_views;
    for (TextEditorEngine *view : views) {
        if (std::find(m_views.begin(), m_views.end(), view) != m_views.end())
            function(*view);
    }
}

} // namespace igusado::igusa
