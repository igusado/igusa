// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/decoration/textstyle.h>

#include <cstddef>
#include <string_view>
#include <vector>

namespace igusado::igusa {

/// The interface for the rules of syntax highlighting. They look at one line at a time.
class ISyntaxHighlighter
{
public:
    /// A styled part of a line. Positions are bytes from the start of the line.
    struct Token
    {
        std::size_t begin = 0;
        std::size_t length = 0;
        TextStyle style;
    };

    struct LineInfo
    {
        int state = 0;    ///< The same as the return value of highlight()
        /// The scale of the font size of the line. Used by CompoundTextEditor and the classes
        /// derived from it.
        double scale = 1;
        /// The line may contain text in the font for code (TextStyle::codeFont).
        bool code = false;
    };

    virtual ~ISyntaxHighlighter() = default;

    /// Adds the styles of line, which has no line break, to tokens in order of position and
    /// without overlaps. state is the return value for the previous line, or 0 for the first
    /// line. It carries what spans lines, such as a comment.
    virtual int highlight(std::string_view line, int state, std::vector<Token> &tokens) const = 0;

    /// Finds only the information about the line, without its styles. Called for every line. work
    /// is scratch space, and its content is not used.
    virtual LineInfo scan(std::string_view line, int state, std::vector<Token> &work) const
    {
        LineInfo info;
        info.state = highlight(line, state, work);
        for (const Token &token : work)
            info.code = info.code || token.style.codeFont;
        return info;
    }
};

} // namespace igusado::igusa
