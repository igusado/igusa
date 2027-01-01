// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "common/colordialog.h"

#include <QColorDialog>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

using namespace igusado::igusa;

ColorDialog::ColorDialog(const RenderOptions &options, const QPalette &palette, QWidget *parent)
    : QDialog(parent)
    , m_options(options)
    , m_palette(palette)
{
    setWindowTitle(QStringLiteral("色の設定"));
    auto *layout = new QVBoxLayout(this);
    auto *grid = new QGridLayout;
    layout->addLayout(grid);
    grid->addWidget(new QLabel(QStringLiteral("文字・記号")), 0, 1);
    grid->addWidget(new QLabel(QStringLiteral("背景")), 0, 3);

    struct Entry
    {
        QString name;
        Member text;
        Member background;
    };
    const Entry entries[] = {
        {QStringLiteral("標準"), &RenderOptions::textColor, &RenderOptions::backgroundColor},
        {QStringLiteral("選択範囲"), &RenderOptions::selectedTextColor,
         &RenderOptions::selectionColor},
        {QStringLiteral("制御コード・空白・改行などの記号"), &RenderOptions::markColor,
         &RenderOptions::markBackgroundColor},
        {QStringLiteral("カーソル"), &RenderOptions::caretColor, nullptr},
        {QStringLiteral("行番号"), &RenderOptions::lineNumberColor,
         &RenderOptions::lineNumberBackgroundColor},
        {QStringLiteral("カーソルのある行"), nullptr, &RenderOptions::caretLineColor},
        {QStringLiteral("カーソルのある行の行番号"), nullptr,
         &RenderOptions::caretLineNumberColor},
        {QStringLiteral("行番号を指した行 (下線・行番号の欄)"), &RenderOptions::lineGuideColor,
         &RenderOptions::lineGuideNumberColor},
        {QStringLiteral("折り返しの目安 (縦線・背景)"), &RenderOptions::wrapGuideLineColor,
         &RenderOptions::wrapGuideAreaColor},
        {QStringLiteral("タブ位置の目安 (縦線・背景)"), &RenderOptions::tabGuideLineColor,
         &RenderOptions::tabGuideAreaColor},
    };
    int row = 1;
    for (const Entry &entry : entries) {
        grid->addWidget(new QLabel(entry.name), row, 0);
        if (entry.text)
            addColor(*grid, row, 1, entry.text, entry.name);
        if (entry.background)
            addColor(*grid, row, 3, entry.background, entry.name);
        ++row;
    }
    layout->addWidget(new QLabel(
        QStringLiteral("カーソルのある行・行番号を指した行・目安の色は、"
                       "「表示」メニューでオンにすると付きます。")));

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    QPushButton *reset = buttons->addButton(QStringLiteral("すべて既定に戻す(&R)"),
                                            QDialogButtonBox::ResetRole);
    reset->setAutoDefault(false);
    connect(reset, &QPushButton::clicked, this, &ColorDialog::resetAll);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
    updateButtons();
}

void ColorDialog::setColor(Member member, const QColor &color)
{
    if (m_options.*member == color)
        return;
    m_options.*member = color;
    updateButtons();
    emit changed();
}

void ColorDialog::resetAll()
{
    for (const Member member : m_members)
        m_options.*member = QColor();
    updateButtons();
    emit changed();
}

void ColorDialog::addColor(QGridLayout &grid, int row, int column, Member member,
                           const QString &name)
{
    auto *button = new QPushButton;
    button->setAutoDefault(false);
    auto *reset = new QToolButton;
    reset->setText(QStringLiteral("戻す"));
    reset->setToolTip(QStringLiteral("既定の色に戻す"));
    grid.addWidget(button, row, column);
    grid.addWidget(reset, row, column + 1);
    connect(button, &QPushButton::clicked, this, [this, member, name] { choose(member, name); });
    connect(reset, &QToolButton::clicked, this, [this, member] { setColor(member, {}); });
    m_members.push_back(member);
    m_updates.push_back([this, member, button, reset] {
        const QColor color = shownColor(member);
        QPixmap sample(32, 16);
        sample.fill(color.isValid() ? color : palette().color(QPalette::Button));
        QPainter painter(&sample);
        painter.setPen(palette().color(QPalette::Mid));
        painter.drawRect(0, 0, sample.width() - 1, sample.height() - 1);
        painter.end();
        button->setIcon(sample);
        button->setIconSize(sample.size());
        const bool isSet = (m_options.*member).isValid();
        button->setText(isSet ? color.name().toUpper()
                            : color.isValid() ? QStringLiteral("既定")
                                              : QStringLiteral("なし"));
        reset->setEnabled(isSet);
    });
}

void ColorDialog::choose(Member member, const QString &name)
{
    QColorDialog::ColorDialogOptions dialogOptions;
#ifdef Q_OS_MACOS
    // フォントのダイアログと同じく、標準のものでは OK ボタンが出ないおそれがある
    dialogOptions |= QColorDialog::DontUseNativeDialog;
#endif
    const QColor current = shownColor(member);
    const QColor color = QColorDialog::getColor(current.isValid() ? current : QColor(Qt::white),
                                                this, name, dialogOptions);
    if (color.isValid())
        setColor(member, color);
}

QColor ColorDialog::shownColor(Member member) const
{
    return withDefaultColors(m_options, m_palette).*member;
}

void ColorDialog::updateButtons()
{
    for (const auto &update : m_updates)
        update();
}
