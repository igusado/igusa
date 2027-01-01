// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/decoration/isyntaxhighlighter.h>

#include <array>

namespace igusado::igusa {

/// The styles used to show Markdown.
struct MarkdownTheme
{
    TextStyle mark;       ///< Marks such as `#` and `**`
    TextStyle heading;
    TextStyle code;
    TextStyle link;       ///< The text of a link
    TextStyle url;
    TextStyle quote;
    TextStyle listMarker; ///< The mark of a list item
    /// The font size of headings.
    std::array<double, 6> headingScales = {1.8, 1.5, 1.3, 1.15, 1, 1};

    static MarkdownTheme light();
    static MarkdownTheme dark();

    bool operator==(const MarkdownTheme &other) const;
    bool operator!=(const MarkdownTheme &other) const { return !(*this == other); }
};

/// Styles Markdown. The marks are not hidden; they stay, in the style mark.
///
/// The rules were written to follow the CommonMark specification and the extensions of GitHub
/// (strikethrough, task lists and URLs). They look at one line at a time, so these are not
/// supported: emphasis, links and code spans across lines, headings underlined with `===` or `---`
/// on the next line, `[text][label]` links, and tables.
class MarkdownHighlighter final : public ISyntaxHighlighter
{
public:
    explicit MarkdownHighlighter(MarkdownTheme theme = MarkdownTheme::light());
    const MarkdownTheme &theme() const { return m_theme; }

    int highlight(std::string_view line, int state, std::vector<Token> &tokens) const override;
    LineInfo scan(std::string_view line, int state, std::vector<Token> &work) const override;

private:
    TextStyle styleOf(unsigned flags) const;

    MarkdownTheme m_theme;
};

} // namespace igusado::igusa
