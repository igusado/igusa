// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/buffer/itextbuffer.h>
#include <igusado/igusa/layout/textmeasure.h>

#include <cstdint>
#include <string_view>
#include <vector>

namespace igusado::igusa {

/// A row on the screen. Wrapping divides one line into several rows.
struct DisplayRow
{
    std::int64_t line = 0;
    TextOffset start = 0;
    TextOffset end = 0;          ///< Not including the line break
    bool isFirstOfLine = true;
    bool isLastOfLine = true;
};

/// The interface for classes that hold how the text is divided into rows. Each way of wrapping
/// has its own.
class ILineMap
{
public:
    virtual ~ILineMap() = default;

    /// Calculates everything again.
    virtual void rebuild() = 0;
    /// Must be called right after every edit of the buffer.
    virtual void textChanged(const TextChange &change) = 0;

    virtual std::int64_t rowCount() const = 0;
    /// An argument out of range is clamped.
    virtual DisplayRow rowAt(std::int64_t row) const = 0;
    /// The row that contains a position. A position where a line is wrapped belongs to the later
    /// row.
    virtual std::int64_t rowOf(TextOffset offset) const = 0;

    /// Where a line of text that is not in the buffer would be wrapped. Used to show the text
    /// being composed by an input method. start is passed to inlineMetrics as the start of the
    /// line.
    virtual std::vector<std::int64_t> wrapText(std::string_view text, TextOffset start,
                                               const IInlineMetrics *inlineMetrics) const = 0;
};

} // namespace igusado::igusa
