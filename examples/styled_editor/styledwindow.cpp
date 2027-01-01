// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "styled_editor/styledwindow.h"

#include "styled_editor/cpphighlighter.h"

#include <QActionGroup>
#include <QColorDialog>
#include <QMenuBar>

#include <algorithm>

using namespace igusado::igusa;

TextEditorEngine *StyledWindow::createEditor(std::shared_ptr<TextDocument> document,
                                             std::unique_ptr<ITextRenderer> renderer)
{
    return new StyledTextEditor(std::move(document), std::move(renderer));
}

QString StyledWindow::editorName() const
{
    return QStringLiteral("StyledTextEditor");
}

void StyledWindow::addStyle(const TextStyle &style)
{
    const TextSelection s = editor().selection();
    styledEditor().addStyle({std::min(s.anchor, s.caret), std::max(s.anchor, s.caret)}, style);
}

QAction *StyledWindow::addHighlight(QMenu &menu, const QString &text, std::function<void()> apply)
{
    QAction *action = menu.addAction(text);
    action->setCheckable(true);
    m_highlights->addAction(action);
    connect(action, &QAction::triggered, this, std::move(apply));
    return action;
}

void StyledWindow::addHighlights(QMenu &menu)
{
    m_noHighlight = addHighlight(menu, QStringLiteral("ハイライトなし(&N)"),
                                 [this] { applyHighlighter(nullptr); });
    m_cppHighlight = addHighlight(menu, QStringLiteral("C++ のハイライト(&H)"), [this] {
        const bool dark = editor().backgroundColor().lightness() < 128;
        applyHighlighter(std::make_shared<CppHighlighter>(dark));
    });
}

void StyledWindow::applyHighlighter(std::shared_ptr<const ISyntaxHighlighter> highlighter)
{
    styledEditor().setHighlighter(std::move(highlighter));
}

QAction *StyledWindow::highlightFor(const QString &suffix) const
{
    static const QStringList cppSuffixes = {
        QStringLiteral("cpp"), QStringLiteral("cc"), QStringLiteral("cxx"), QStringLiteral("c"),
        QStringLiteral("h"), QStringLiteral("hpp")};
    return cppSuffixes.contains(suffix) ? m_cppHighlight : m_noHighlight;
}

void StyledWindow::documentOpened(const QString &suffix)
{
    styledEditor().clearStyles();
    highlightFor(suffix)->trigger();
}

void StyledWindow::backgroundChanged()
{
    if (m_cppHighlight->isChecked())
        m_cppHighlight->trigger(); // 背景の明るさに合う色を選び直す
}

void StyledWindow::addEditorMenus()
{
    QMenu *menu = menuBar()->addMenu(QStringLiteral("装飾(&O)"));
    m_highlights = new QActionGroup(menu);
    addHighlights(*menu);
    menu->addSeparator();
    const std::pair<QString, bool TextStyle::*> flags[] = {
        {QStringLiteral("選択範囲を太字(&B)"), &TextStyle::bold},
        {QStringLiteral("選択範囲を斜体(&I)"), &TextStyle::italic},
        {QStringLiteral("選択範囲に下線(&U)"), &TextStyle::underline},
        {QStringLiteral("選択範囲に取り消し線(&S)"), &TextStyle::strikeOut},
    };
    for (const auto &flag : flags) {
        menu->addAction(flag.first, this, [this, member = flag.second] {
            TextStyle style;
            style.*member = true;
            addStyle(style);
        });
    }
    const std::pair<QString, QColor TextStyle::*> colors[] = {
        {QStringLiteral("選択範囲の文字色(&C)..."), &TextStyle::color},
        {QStringLiteral("選択範囲の背景色(&K)..."), &TextStyle::background},
        {QStringLiteral("選択範囲に波線(&W)..."), &TextStyle::waveUnderline},
    };
    for (const auto &color : colors) {
        menu->addAction(color.first, this, [this, member = color.second] {
            TextStyle style;
            style.*member = QColorDialog::getColor(Qt::red, this);
            addStyle(style);
        });
    }
    menu->addAction(QStringLiteral("選択範囲の装飾を消す(&R)"), this, [this] {
        const TextSelection s = styledEditor().selection();
        styledEditor().setStyle({std::min(s.anchor, s.caret), std::max(s.anchor, s.caret)}, {});
    });
}
