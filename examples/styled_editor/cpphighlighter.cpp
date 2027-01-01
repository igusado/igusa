// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "styled_editor/cpphighlighter.h"

#include <algorithm>
#include <iterator>

using namespace igusado::igusa;

namespace {

enum State { Normal = 0, BlockComment = 1, LineComment = 2 };

// 二分探索するので、文字コードの順に並べる
constexpr std::string_view keywords[] = {
    "alignas", "alignof", "auto", "bool", "break", "case", "catch", "char", "char16_t", "char32_t",
    "class", "const", "const_cast", "constexpr", "continue", "decltype", "default", "delete", "do",
    "double", "dynamic_cast", "else", "enum", "explicit", "extern", "false", "final", "float",
    "for", "friend", "goto", "if", "inline", "int", "long", "mutable", "namespace", "new",
    "noexcept", "nullptr", "operator", "override", "private", "protected", "public",
    "reinterpret_cast", "return", "short", "signed", "sizeof", "static", "static_assert",
    "static_cast", "struct", "switch", "template", "this", "thread_local", "throw", "true", "try",
    "typedef", "typename", "union", "unsigned", "using", "virtual", "void", "volatile", "while"};

bool isDigit(char c)
{
    return c >= '0' && c <= '9';
}

bool isWord(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || isDigit(c)
        || static_cast<unsigned char>(c) >= 0x80;
}

} // namespace

CppHighlighter::CppHighlighter(bool dark)
{
    m_keyword.color = dark ? QColor(86, 156, 214) : QColor(0, 0, 200);
    m_keyword.bold = true;
    m_comment.color = dark ? QColor(106, 153, 85) : QColor(0, 120, 0);
    m_comment.italic = true;
    m_string.color = dark ? QColor(206, 145, 120) : QColor(163, 21, 21);
    m_number.color = dark ? QColor(181, 206, 168) : QColor(150, 80, 0);
    m_preprocessor.color = dark ? QColor(197, 134, 192) : QColor(128, 0, 128);
}

int CppHighlighter::highlight(std::string_view line, int state, std::vector<Token> &tokens) const
{
    const std::size_t size = line.size();
    std::size_t at = 0;
    const auto add = [&](std::size_t end, const TextStyle &style) {
        if (end > at)
            tokens.push_back({at, end - at, style});
        at = end;
    };
    const bool continues = size > 0 && line.back() == '\\';
    if (state == LineComment) {
        add(size, m_comment);
        return continues ? LineComment : Normal;
    }
    if (state == BlockComment) {
        const std::size_t close = line.find("*/");
        if (close == std::string_view::npos) {
            add(size, m_comment);
            return BlockComment;
        }
        add(close + 2, m_comment);
    }
    bool first = state == Normal; // 行の最初の文字 (空白を除く)
    while (at < size) {
        const char c = line[at];
        if (c == ' ' || c == '\t') {
            ++at;
            continue;
        }
        const std::string_view rest = line.substr(at);
        if (rest.substr(0, 2) == "//") {
            add(size, m_comment);
            return continues ? LineComment : Normal;
        }
        if (rest.substr(0, 2) == "/*") {
            const std::size_t close = line.find("*/", at + 2);
            if (close == std::string_view::npos) {
                add(size, m_comment);
                return BlockComment;
            }
            add(close + 2, m_comment);
        } else if (first && c == '#') {
            std::size_t end = at + 1;
            while (end < size && (line[end] == ' ' || line[end] == '\t'))
                ++end;
            while (end < size && isWord(line[end]))
                ++end;
            add(end, m_preprocessor);
        } else if (c == '"' || c == '\'') {
            std::size_t end = at + 1;
            while (end < size && line[end] != c)
                end += line[end] == '\\' ? 2 : 1;
            add(std::min(end + 1, size), m_string);
        } else if (isDigit(c)) {
            std::size_t end = at + 1;
            while (end < size && (isWord(line[end]) || line[end] == '.' || line[end] == '\''))
                ++end;
            add(end, m_number);
        } else if (isWord(c)) {
            std::size_t end = at + 1;
            while (end < size && isWord(line[end]))
                ++end;
            if (std::binary_search(std::begin(keywords), std::end(keywords),
                                   line.substr(at, end - at))) {
                add(end, m_keyword);
            } else {
                at = end;
            }
        } else {
            ++at;
        }
        first = false;
    }
    return Normal;
}
