// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "common/searchbar.h"

#include <igusado/igusa/editor/texteditorengine.h>

#include <QCheckBox>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputMethod>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>

#include <algorithm>

using namespace igusado::igusa;

SearchBar::SearchBar(TextEditorEngine &editor, QWidget *parent)
    : QWidget(parent)
    , m_editor(&editor)
    , m_search(new EditorSearch(editor))
    , m_pattern(new QLineEdit(this))
    , m_replacement(new QLineEdit(this))
    , m_count(new QLabel(this))
    , m_message(new QLabel(this))
{
    auto *grid = new QGridLayout(this);
    grid->setContentsMargins(6, 4, 6, 4);
    grid->setColumnStretch(1, 1);
    const auto addButton = [&](const QString &text, int row, int column, auto action) {
        auto *button = new QPushButton(text, this);
        connect(button, &QPushButton::clicked, this, action);
        grid->addWidget(button, row, column);
        return button;
    };
    grid->addWidget(new QLabel(QStringLiteral("検索"), this), 0, 0);
    grid->addWidget(m_pattern, 0, 1);
    addButton(QStringLiteral("前へ"), 0, 2, [this] { findPrevious(); });
    addButton(QStringLiteral("次へ"), 0, 3, [this] { findNext(); });
    grid->addWidget(new QLabel(QStringLiteral("置換"), this), 1, 0);
    grid->addWidget(m_replacement, 1, 1);
    addButton(QStringLiteral("置換して次へ"), 1, 2, [this] {
        m_search->replaceNext(m_replacement->text().toStdString());
    });
    addButton(QStringLiteral("すべて置換"), 1, 3, [this] {
        std::optional<TextRange> range;
        if (m_selectionOnly->isChecked()) {
            const TextSelection s = m_editor->selection();
            range = TextRange{std::min(s.anchor, s.caret), std::max(s.anchor, s.caret)};
        }
        m_search->replaceAll(m_replacement->text().toStdString(), range);
    });

    auto *options = new QHBoxLayout;
    const auto addOption = [&](const QString &text) {
        auto *box = new QCheckBox(text, this);
        options->addWidget(box);
        return box;
    };
    m_case = addOption(QStringLiteral("大文字と小文字を区別"));
    m_word = addOption(QStringLiteral("単語単位"));
    m_regex = addOption(QStringLiteral("正規表現"));
    m_multiline = addOption(QStringLiteral("複数行にまたがる"));
    m_selectionOnly = addOption(QStringLiteral("選択範囲だけ置換"));
    m_multiline->setEnabled(false);
    options->addWidget(m_count);
    options->addWidget(m_message, 1);
    m_stop = new QPushButton(QStringLiteral("中止"), this);
    m_stop->setEnabled(false);
    options->addWidget(m_stop);
    grid->addLayout(options, 2, 0, 1, 4);

    // ダイアログを閉じた後に IME が無効のままになるのを防ぐ (理由は TextEditorEngine の同じ処理を参照)
    connect(qGuiApp, &QGuiApplication::focusObjectChanged, this, [this](QObject *object) {
        const QObject *focus = QGuiApplication::focusObject();
        if (object != focus && (focus == m_pattern || focus == m_replacement))
            QGuiApplication::inputMethod()->update(Qt::ImEnabled);
    });

    connect(m_pattern, &QLineEdit::textChanged, this, &SearchBar::updateQuery);
    connect(m_pattern, &QLineEdit::returnPressed, this, &SearchBar::findNext);
    for (QCheckBox *box : {m_case, m_word, m_regex, m_multiline})
        connect(box, &QCheckBox::toggled, this, &SearchBar::updateQuery);
    connect(m_regex, &QCheckBox::toggled, m_multiline, &QCheckBox::setEnabled);

    connect(m_stop, &QPushButton::clicked, this, [this] { m_search->cancel(); });
    connectSearch();
}

void SearchBar::setEditor(TextEditorEngine &editor)
{
    if (m_search) {
        m_search->setQuery({}); // 前のエディタの強調表示を消す
        delete m_search.data();
    }
    m_editor = &editor;
    m_search = new EditorSearch(editor);
    m_stop->setEnabled(false);
    connectSearch();
    m_search->setHighlightEnabled(!isHidden());
    updateQuery();
}

void SearchBar::connectSearch()
{
    connect(m_search, &EditorSearch::runningChanged, m_stop, &QPushButton::setEnabled);
    connect(m_search, &EditorSearch::found, this, [this](bool wrapped) {
        m_message->setText(wrapped ? QStringLiteral("端まで検索し、反対側から続けました")
                                   : QString());
    });
    connect(m_search, &EditorSearch::notFound, this,
            [this] { m_message->setText(QStringLiteral("見つかりません")); });
    connect(m_search, &EditorSearch::cancelled, this,
            [this] { m_message->setText(QStringLiteral("中止しました")); });
    connect(m_search, &EditorSearch::replaced, this, [this](qint64 count) {
        m_message->setText(QStringLiteral("%1 件を置換しました").arg(count));
    });
    connect(m_search, &EditorSearch::failed, this,
            [this](const QString &message) { m_message->setText(message); });
    connect(m_search, &EditorSearch::counted, this, [this](qint64 count, bool truncated) {
        m_count->setText(truncated ? QStringLiteral("%1 件以上").arg(count)
                                   : QStringLiteral("%1 件").arg(count));
    });
}

void SearchBar::activate()
{
    show();
    m_search->setHighlightEnabled(true);
    const QString selected = m_editor->selectedText();
    if (!selected.isEmpty() && !selected.contains(u'\n'))
        m_pattern->setText(selected);
    m_pattern->setFocus();
    m_pattern->selectAll();
    updateQuery();
}

void SearchBar::updateQuery()
{
    SearchQuery query;
    query.pattern = m_pattern->text().toStdString();
    query.caseSensitive = m_case->isChecked();
    query.wholeWord = m_word->isChecked();
    query.regex = m_regex->isChecked();
    query.multiline = m_multiline->isChecked();
    m_count->clear();
    m_message->clear();
    m_search->setQuery(query);
}

void SearchBar::findNext()
{
    m_search->findNext();
}

void SearchBar::findPrevious()
{
    m_search->findPrevious();
}

void SearchBar::close()
{
    // 条件は残し、閉じた後も「次を検索」で続けられるようにする
    m_search->cancel();
    m_search->setHighlightEnabled(false);
    m_editor->setFocus(); // 先に隠すと、画面を分割しているときに、もう一方へ移ることがある
    hide();
}

void SearchBar::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape)
        close();
    else
        QWidget::keyPressEvent(event);
}
