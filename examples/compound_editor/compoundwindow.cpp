// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "compound_editor/compoundwindow.h"

#include <QFileDialog>
#include <QImageReader>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>

using namespace igusado::igusa;

namespace {

// 画像以外のオブジェクトの見本。棒グラフを描く
class BarChartObject final : public IInlineObject
{
public:
    QSizeF size() const override { return {90, 50}; }
    double ascent() const override { return 40; } // 少しベースラインの下に出す
    void paint(QPainter &painter, const QRectF &rect, const QPalette &palette) const override
    {
        painter.setPen(palette.color(QPalette::Mid));
        painter.drawRect(rect.adjusted(0.5, 0.5, -0.5, -0.5));
        const double values[] = {0.3, 0.7, 0.5, 0.9, 0.6};
        double x = rect.left() + 6;
        for (const double value : values) {
            const double height = (rect.height() - 8) * value;
            painter.fillRect(QRectF(x, rect.bottom() - 4 - height, 12, height),
                             palette.color(QPalette::Highlight));
            x += 16;
        }
    }
};

} // namespace

TextEditorEngine *CompoundWindow::createEditor(std::shared_ptr<TextDocument> document,
                                               std::unique_ptr<ITextRenderer> renderer)
{
    return new CompoundTextEditor(std::move(document), std::move(renderer));
}

QString CompoundWindow::editorName() const
{
    return QStringLiteral("CompoundTextEditor");
}

CompoundTextEditor &CompoundWindow::compoundEditor() const
{
    return static_cast<CompoundTextEditor &>(const_cast<CompoundWindow *>(this)->editor());
}

void CompoundWindow::addEditorMenus()
{
    StyledWindow::addEditorMenus();
    QMenu *insert = menuBar()->addMenu(QStringLiteral("挿入(&I)"));
    insert->addAction(QStringLiteral("画像(&I)..."), this, &CompoundWindow::insertImage);
    insert->addAction(QStringLiteral("グラフの見本(&C)"), this,
                      [this] {
                          compoundEditor().insertObject(std::make_shared<BarChartObject>());
                      });
}

QString CompoundWindow::savedMessage() const
{
    return compoundEditor().objects().empty()
        ? QString()
        : QStringLiteral("保存しました。画像などのオブジェクトはファイルに含まれません。");
}

void CompoundWindow::insertImage()
{
    const QString path = QFileDialog::getOpenFileName(this);
    if (path.isEmpty())
        return;
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QImage image = reader.read();
    if (image.isNull()) {
        QMessageBox::warning(this, QStringLiteral("画像"), reader.errorString());
        return;
    }
    // 大きな画像は縮めて表示する
    QSizeF size = image.deviceIndependentSize();
    if (size.width() > 400)
        size.scale(400, 1e6, Qt::KeepAspectRatio);
    compoundEditor().insertObject(std::make_shared<ImageObject>(image, size));
}
