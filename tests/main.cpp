// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "selftest.h"

#include <QApplication>

// 自己テスト。引数: [--self-test] [項目]。項目を省くとすべて実行する
int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QStringList arguments = app.arguments().mid(1);
    arguments.removeAll(QStringLiteral("--self-test"));
    return runSelfTest(arguments.value(0).toStdString()).failures == 0 ? 0 : 1;
}
