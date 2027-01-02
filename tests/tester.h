// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include "selftest.h"

#include <QFont>
#include <QString>

#include <cstdio>
#include <string>
#include <vector>

// 自己テストの結果を集める。途中で止まっても分かるように、失敗はすぐに表示する
class Tester
{
public:
    void check(bool ok, const char *expression, const char *file, int line)
    {
        ++result.checks;
        if (ok)
            return;
        ++result.failures;
        ++m_itemFailures;
        if (m_itemFailures <= 20) {
            result.log += std::string("FAIL ") + file + ":" + std::to_string(line) + ": "
                + expression + "\n";
            flush();
        }
    }
    void beginItem(const std::string &name)
    {
        m_itemFailures = 0;
        result.log += "[" + name + "]\n";
        flush();
    }
    void flush()
    {
        std::fputs(result.log.c_str(), stdout);
        std::fflush(stdout);
        result.log.clear();
    }
    SelfTestResult result;

private:
    int m_itemFailures = 0; // 表示するのは、項目ごとに20個まで
};

#define CHECK(...) t.check((__VA_ARGS__), #__VA_ARGS__, __FILE__, __LINE__)

// selftest.cpp
// font を指定したときに、text を描くのに実際に使われるフォントの名前。失敗の原因を調べるために表示する
std::string usedFonts(const QString &text, const QFont &font);

// viewtest.cpp
void testWrap(Tester &t);
void testView(Tester &t);
void measureView(Tester &t);

// inputtest.cpp
void testInput(Tester &t);

// searchtest.cpp
void testSearch(Tester &t);
void measureSearch(Tester &t);

// styletest.cpp
void testStyle(Tester &t);
void measureStyle(Tester &t);

// objecttest.cpp
void testObjects(Tester &t);
void measureObjects(Tester &t);

// documenttest.cpp
void testSharedDocument(Tester &t);

// markdowntest.cpp
void testMarkdown(Tester &t);
void measureMarkdown(Tester &t);

// encodedtest.cpp
void testEncoded(Tester &t);
void measureEncoded(Tester &t);

// mappedtest.cpp
void testMapped(Tester &t);
void measureMapped(Tester &t);

// hextest.cpp
void testHex(Tester &t);

// appstest.cpp
void testApps(Tester &t);

// rhitest.cpp (IGUSA_RHI_RENDERER が ON のときだけ)
void testRhi(Tester &t);

// directwritetest.cpp (Windows だけ)
void testDirectWrite(Tester &t);
void measureDirectWrite(Tester &t);
