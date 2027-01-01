// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/render/itextrenderer.h>

#include <QDialog>

#include <functional>
#include <vector>

class QGridLayout;

// エディタの各部分の色を選ぶ。変えるたびに changed() を送るので、結果を見ながら選べる
class ColorDialog : public QDialog
{
    Q_OBJECT

public:
    using Member = QColor igusado::igusa::RenderOptions::*;

    // palette は、指定のない色を決めるためのもの
    ColorDialog(const igusado::igusa::RenderOptions &options, const QPalette &palette,
                QWidget *parent);

    const igusado::igusa::RenderOptions &options() const { return m_options; }
    // 無効な色 (QColor()) なら既定に戻す
    void setColor(Member member, const QColor &color);
    void resetAll();

signals:
    void changed();

private:
    // 1つの色を選ぶボタンと、既定に戻すボタン
    void addColor(QGridLayout &grid, int row, int column, Member member, const QString &name);
    void choose(Member member, const QString &name);
    QColor shownColor(Member member) const;
    void updateButtons();

    igusado::igusa::RenderOptions m_options;
    QPalette m_palette;
    std::vector<Member> m_members;
    std::vector<std::function<void()>> m_updates;
};
