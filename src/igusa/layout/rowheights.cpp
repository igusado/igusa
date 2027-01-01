// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "layout/rowheights.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace igusado::igusa {

void RowHeights::reset(double standardHeight)
{
    m_standard = standardHeight;
    m_entries.clear();
}

void RowHeights::replaceRows(std::int64_t first, std::int64_t oldEnd, std::int64_t newEnd,
                             const std::vector<Row> &rows)
{
    const auto begin = entryFrom(first);
    const auto end = entryFrom(oldEnd);
    if (begin == m_entries.end() && rows.empty())
        return;
    const auto index = static_cast<std::size_t>(begin - m_entries.begin());
    for (auto it = m_entries.begin() + (end - m_entries.begin()); it != m_entries.end(); ++it)
        it->row += newEnd - oldEnd;
    std::vector<Entry> added;
    added.reserve(rows.size());
    for (const Row &row : rows)
        added.push_back({row.first, 0, row.second});
    m_entries.insert(m_entries.erase(begin, end), added.begin(), added.end());

    std::int64_t row = index > 0 ? m_entries[index - 1].row + 1 : 0;
    double y = index > 0 ? m_entries[index - 1].top + m_entries[index - 1].height : 0;
    for (std::size_t i = index; i < m_entries.size(); ++i) {
        Entry &entry = m_entries[i];
        entry.top = y + static_cast<double>(entry.row - row) * m_standard;
        y = entry.top + entry.height;
        row = entry.row + 1;
    }
}

std::vector<RowHeights::Entry>::const_iterator RowHeights::entryFrom(std::int64_t row) const
{
    return std::partition_point(m_entries.begin(), m_entries.end(),
                                [row](const Entry &e) { return e.row < row; });
}

double RowHeights::top(std::int64_t row) const
{
    const auto next = entryFrom(row);
    if (next == m_entries.begin())
        return static_cast<double>(row) * m_standard;
    const Entry &before = *std::prev(next);
    return before.top + before.height + static_cast<double>(row - before.row - 1) * m_standard;
}

double RowHeights::height(std::int64_t row) const
{
    const auto found = entryFrom(row);
    return found != m_entries.end() && found->row == row ? found->height : m_standard;
}

std::int64_t RowHeights::rowAt(double y) const
{
    const auto next = std::partition_point(m_entries.begin(), m_entries.end(),
                                           [y](const Entry &e) { return e.top <= y; });
    if (next == m_entries.begin())
        return static_cast<std::int64_t>(std::floor(y / m_standard));
    const Entry &before = *std::prev(next);
    const double rest = y - before.top - before.height;
    if (rest < 0)
        return before.row;
    return before.row + 1 + static_cast<std::int64_t>(std::floor(rest / m_standard));
}

} // namespace igusado::igusa
