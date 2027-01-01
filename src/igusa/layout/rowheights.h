// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
// Internal header: not part of the public API. It may change without notice.
#pragma once

#include <cstdint>
#include <utility>
#include <vector>

namespace igusado::igusa {

// 表示行ごとの高さから、縦の位置を求める。標準の高さと違う行だけを保持する
class RowHeights
{
public:
    using Row = std::pair<std::int64_t, double>; // 行と高さ

    // すべての行を標準の高さにする
    void reset(double standardHeight);
    // [first, oldEnd) の行が [first, newEnd) になった。
    // rows は、その中で高さが標準と違う行を、行の順に並べたもの
    void replaceRows(std::int64_t first, std::int64_t oldEnd, std::int64_t newEnd,
                     const std::vector<Row> &rows);
    double standardHeight() const { return m_standard; }

    double top(std::int64_t row) const;
    double height(std::int64_t row) const;
    // y を含む行。行の数の上限は考えない
    std::int64_t rowAt(double y) const;

private:
    struct Entry
    {
        std::int64_t row = 0;
        double top = 0;
        double height = 0;
    };

    // row 以降の最初の項目
    std::vector<Entry>::const_iterator entryFrom(std::int64_t row) const;

    double m_standard = 1;
    std::vector<Entry> m_entries;
};

} // namespace igusado::igusa
