// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "common/editorapp.h"

#include "common/editorwindow.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QIcon>

int runEditorApp(int argc, char *argv[],
                 const std::function<std::unique_ptr<EditorWindow>()> &createWindow)
{
    QApplication app(argc, argv);
#ifndef Q_OS_MACOS // macOS では、バンドルのアイコンが使われる
    // 実行ファイルごとに違う画像が入っている (CMakeLists.txt)
    QIcon icon;
    icon.addFile(QStringLiteral(":/icons/app-32.png"));
    icon.addFile(QStringLiteral(":/icons/app-256.png"));
    app.setWindowIcon(icon);
#endif
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addPositionalArgument(QStringLiteral("file"), QStringLiteral("開くファイル"),
                                 QStringLiteral("[file]"));
    const QCommandLineOption bufferOption(
        QStringLiteral("buffer"),
        QStringLiteral("バッファのクラス: utf8 (既定)、encoded、mapped"), QStringLiteral("kind"),
        QStringLiteral("utf8"));
    const QCommandLineOption directWriteOption(
        QStringLiteral("directwrite"),
        QStringLiteral("DirectWrite の描画エンジンで始める (Windows だけ)"));
    const QCommandLineOption gpuOption(
        QStringLiteral("gpu"), QStringLiteral("GPU の描画エンジンで始める (組み込んだビルドだけ)"));
    parser.addOptions({bufferOption, directWriteOption, gpuOption});
    parser.process(app);

    const QStringList kinds = {QStringLiteral("utf8"), QStringLiteral("encoded"),
                               QStringLiteral("mapped")}; // BufferKind の順
    const qsizetype kind = kinds.indexOf(parser.value(bufferOption));
    if (kind < 0)
        parser.showHelp(1);

    const std::unique_ptr<EditorWindow> window = createWindow();
    const RendererKind renderer = parser.isSet(gpuOption) ? RendererKind::Gpu
        : parser.isSet(directWriteOption)                 ? RendererKind::DirectWrite
                                                          : RendererKind::Qt;
    window->initialize(static_cast<BufferKind>(kind), renderer);
    window->show();
    if (!parser.positionalArguments().isEmpty())
        window->openFile(QFileInfo(parser.positionalArguments().constFirst()).absoluteFilePath());
    // macOS の Finder から起動すると、作業フォルダが / になっている。
    // ファイルを選ぶダイアログは、最初に作業フォルダを表示する
    if (QDir::current().isRoot())
        QDir::setCurrent(QDir::homePath());
    return app.exec();
}
