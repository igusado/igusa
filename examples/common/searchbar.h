// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/editor/editorsearch.h>

#include <QPointer>
#include <QWidget>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;

// 検索と置換の操作
class SearchBar : public QWidget
{
    Q_OBJECT

public:
    SearchBar(igusado::igusa::TextEditorEngine &editor, QWidget *parent);
    // 検索するエディタを変える
    void setEditor(igusado::igusa::TextEditorEngine &editor);

public slots:
    void activate();
    void findNext();
    void findPrevious();

protected:
    void keyPressEvent(QKeyEvent *event) override;

private:
    void connectSearch();
    void updateQuery();
    void close();

    igusado::igusa::TextEditorEngine *m_editor;
    QPointer<igusado::igusa::EditorSearch> m_search; // m_editor と一緒に消える
    QLineEdit *m_pattern = nullptr;
    QLineEdit *m_replacement = nullptr;
    QCheckBox *m_case = nullptr;
    QCheckBox *m_word = nullptr;
    QCheckBox *m_regex = nullptr;
    QCheckBox *m_multiline = nullptr;
    QCheckBox *m_selectionOnly = nullptr;
    QLabel *m_count = nullptr;
    QLabel *m_message = nullptr;
    QPushButton *m_stop = nullptr;
};
