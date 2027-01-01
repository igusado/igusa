// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "markdown_editor/markdownwindow.h"

#include <QMenu>

#include <optional>
#include <utility>

using namespace igusado::igusa;

TextEditorEngine *MarkdownWindow::createEditor(std::shared_ptr<TextDocument> document,
                                               std::unique_ptr<ITextRenderer> renderer)
{
    return new MarkdownEditor(std::move(document), std::move(renderer));
}

QString MarkdownWindow::editorName() const
{
    return QStringLiteral("MarkdownEditor");
}

void MarkdownWindow::setMarkdownEnabled(bool enabled)
{
    markdownEditor().setMarkdownEnabled(enabled);
    for (QAction *action : m_markupMenu->actions())
        action->setEnabled(enabled); // ショートカットも使えなくする
}

void MarkdownWindow::addHighlights(QMenu &menu)
{
    m_markdownHighlight = addHighlight(menu, QStringLiteral("Markdown(&M)"),
                                       [this] { setMarkdownEnabled(true); });
    CompoundWindow::addHighlights(menu);
    menu.addSeparator();

    // 操作しているエディタは、画面を分割すると変わる
    const auto add = [this](const QString &text, QKeySequence key, auto command) {
        m_markupMenu->addAction(text, key, this, [this, command] { command(markdownEditor()); });
    };
    m_markupMenu = menu.addMenu(QStringLiteral("Markdown の記号(&D)"));
    const auto setCodeFont = [this](std::optional<QFont> font) {
        RenderOptions options = editor().renderOptions();
        options.codeFont = std::move(font);
        editor().setRenderOptions(options);
    };
    menu.addAction(QStringLiteral("コードのフォント(&F)..."), this, [this, setCodeFont] {
        const RenderOptions options = editor().renderOptions();
        if (const auto font = chooseFont(options.codeFont.value_or(options.font)))
            setCodeFont(font);
    });
    menu.addAction(QStringLiteral("コードのフォントを本文と同じにする(&T)"), this,
                   [setCodeFont] { setCodeFont(std::nullopt); });
    add(QStringLiteral("太字(&B)"), QKeySequence::Bold, [](MarkdownEditor &e) { e.toggleBold(); });
    add(QStringLiteral("斜体(&I)"), QKeySequence::Italic,
        [](MarkdownEditor &e) { e.toggleItalic(); });
    add(QStringLiteral("取り消し線(&S)"), {}, [](MarkdownEditor &e) { e.toggleStrikeOut(); });
    add(QStringLiteral("コード(&C)"), {}, [](MarkdownEditor &e) { e.toggleCode(); });
    m_markupMenu->addSeparator();
    for (int level = 0; level <= 6; ++level) {
        const QString text = level > 0 ? QStringLiteral("見出し &%1").arg(level)
                                       : QStringLiteral("見出しをやめる(&0)");
        add(text, QKeySequence(Qt::CTRL | static_cast<Qt::Key>(Qt::Key_0 + level)),
            [level](MarkdownEditor &e) { e.setHeadingLevel(level); });
    }
}

void MarkdownWindow::applyHighlighter(std::shared_ptr<const ISyntaxHighlighter> highlighter)
{
    setMarkdownEnabled(false);
    CompoundWindow::applyHighlighter(std::move(highlighter));
}

QAction *MarkdownWindow::highlightFor(const QString &suffix) const
{
    // 普通のテキストも Markdown として表示する
    QAction *action = CompoundWindow::highlightFor(suffix);
    return action == CompoundWindow::highlightFor({}) ? m_markdownHighlight : action;
}
