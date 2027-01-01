// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/editor/markdowneditor.h>

#include "decoration/styleddecorations.h"

#include <igusado/igusa/render/qttextrenderer.h>

#include <QEvent>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace igusado::igusa {

MarkdownEditor::MarkdownEditor(QWidget *parent)
    : CompoundTextEditor(parent)
{
    applyTheme();
}

MarkdownEditor::MarkdownEditor(std::unique_ptr<ITextBuffer> buffer,
                               std::unique_ptr<ITextRenderer> renderer, QWidget *parent)
    : CompoundTextEditor(std::move(buffer), std::move(renderer), parent)
{
    applyTheme();
}

MarkdownEditor::MarkdownEditor(std::shared_ptr<TextDocument> document, QWidget *parent)
    : MarkdownEditor(std::move(document), std::make_unique<QtTextRenderer>(), parent)
{
}

MarkdownEditor::MarkdownEditor(std::shared_ptr<TextDocument> document,
                               std::unique_ptr<ITextRenderer> renderer, QWidget *parent)
    : CompoundTextEditor(std::move(document), std::move(renderer), parent)
{
    // すでにほかのエディタで表示している文書の規則は変えない
    if (this->document()->views().size() == 1)
        applyTheme();
}

const MarkdownHighlighter *MarkdownEditor::highlighter() const
{
    return dynamic_cast<const MarkdownHighlighter *>(
        styledDecorations().syntax.highlighter().get());
}

void MarkdownEditor::setMarkdownEnabled(bool enabled)
{
    if (enabled == isMarkdownEnabled())
        return;
    if (enabled)
        applyTheme();
    else
        setHighlighter(nullptr);
}

void MarkdownEditor::setTheme(std::optional<MarkdownTheme> theme)
{
    m_theme = std::move(theme);
    if (isMarkdownEnabled())
        applyTheme();
}

bool MarkdownEditor::isDark() const
{
    return backgroundColor().lightness() < 128;
}

void MarkdownEditor::applyTheme()
{
    setHighlighter(std::make_shared<MarkdownHighlighter>(
        m_theme ? *m_theme : isDark() ? MarkdownTheme::dark() : MarkdownTheme::light()));
}

void MarkdownEditor::backgroundChanged()
{
    if (m_theme || !isMarkdownEnabled())
        return;
    // ほかのエディタで指定された設定は変えない
    if (highlighter()->theme() == (isDark() ? MarkdownTheme::light() : MarkdownTheme::dark()))
        applyTheme();
}

// range の外側に markup が付いているかどうか
bool MarkdownEditor::isMarked(TextRange range, std::string_view markup) const
{
    // 前後に続く記号の数。強調の記号は3個まで重なる
    constexpr TextOffset limit = 4;
    const char c = markup.front();
    const std::string before = buffer().text(std::max<TextOffset>(0, range.start - limit),
                                             std::min(limit, range.start));
    const std::string after
        = buffer().text(range.end, std::min(limit, buffer().size() - range.end));
    const auto count = std::min(
        std::find_if(before.rbegin(), before.rend(), [c](char x) { return x != c; })
            - before.rbegin(),
        std::find_if(after.begin(), after.end(), [c](char x) { return x != c; }) - after.begin());
    if (markup == "*")
        return count == 1 || count == 3;
    return count >= static_cast<std::ptrdiff_t>(markup.size());
}

void MarkdownEditor::toggleMarkup(std::string_view markup)
{
    if (isReadOnly())
        return;
    const ITextBuffer &text = buffer();
    const auto size = static_cast<TextOffset>(markup.size());
    const TextSelection s = selection();
    TextRange selected{std::min(s.anchor, s.caret), std::max(s.anchor, s.caret)};
    if (selected.start == selected.end) {
        const TextRange word = wordAt(text, s.caret);
        const std::string content = text.text(word.start, word.end - word.start);
        const bool isWord = std::any_of(content.begin(), content.end(), [](char c) {
            return static_cast<unsigned char>(c) >= 0x80 || (c >= '0' && c <= '9')
                || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        });
        if (isWord)
            selected = word;
    }

    // 強調は行をまたげないので、行ごとに付ける。前後の空白は含めない
    std::vector<TextRange> ranges;
    const auto isSpace = [](char c) { return c == ' ' || c == '\t'; };
    const std::int64_t last = text.lineAt(selected.end);
    for (std::int64_t line = text.lineAt(selected.start); line <= last; ++line) {
        TextRange range{std::max(selected.start, text.lineStart(line)),
                        std::min(selected.end, text.lineEnd(line))};
        if (range.start >= range.end)
            continue;
        std::string content = text.text(range.start, range.end - range.start);
        while (!content.empty() && isSpace(content.back()))
            content.pop_back();
        const auto lead = std::find_if_not(content.begin(), content.end(), isSpace)
            - content.begin();
        range = {range.start + lead, range.start + static_cast<TextOffset>(content.size())};
        // 端の記号も選択していて、内側に付いているときは、内側を対象にする
        TextRange inside = range;
        const auto isMarkup = [c = markup.front()](char x) { return x == c; };
        inside.start += std::find_if_not(content.begin() + lead, content.end(), isMarkup)
            - (content.begin() + lead);
        inside.end -= std::find_if_not(content.rbegin(), content.rend(), isMarkup)
            - content.rbegin();
        if (inside.start < inside.end && isMarked(inside, markup))
            range = inside;
        if (range.start < range.end)
            ranges.push_back(range);
    }
    if (ranges.empty()) {
        if (selected.start != selected.end)
            return;
        // 記号の組を入れて、間にカーソルを置く
        const EditGroup group(history());
        insertText(std::string(markup) + std::string(markup));
        const TextOffset middle = selection().caret - size;
        setSelection({middle, middle});
        return;
    }

    const bool remove = std::all_of(ranges.begin(), ranges.end(), [&](const TextRange &range) {
        return isMarked(range, markup);
    });
    if (!remove) {
        const auto end
            = std::remove_if(ranges.begin(), ranges.end(),
                             [&](const TextRange &range) { return isMarked(range, markup); });
        ranges.erase(end, ranges.end());
    }
    makeCurrent();
    const EditGroup group(history());
    for (auto range = ranges.rbegin(); range != ranges.rend(); ++range) {
        if (remove) {
            history().replace(range->end, size, {});
            history().replace(range->start - size, size, {});
        } else {
            history().replace(range->end, 0, markup);
            history().replace(range->start, 0, markup);
        }
    }
    // 同じテキストを選択したままにする
    const TextOffset change = remove ? -size : size;
    const auto count = static_cast<TextOffset>(ranges.size());
    setSelection({ranges.front().start + change, ranges.back().end + change * (count * 2 - 1)});
}

void MarkdownEditor::setHeadingLevel(int level)
{
    if (isReadOnly())
        return;
    level = std::clamp(level, 0, 6);
    const std::string prefix = level > 0 ? std::string(static_cast<std::size_t>(level), '#') + ' '
                                         : std::string();
    TextSelection s = selection();
    const std::int64_t first = buffer().lineAt(std::min(s.anchor, s.caret));
    const std::int64_t last = buffer().lineAt(std::max(s.anchor, s.caret));
    makeCurrent();
    const EditGroup group(history());
    for (std::int64_t line = last; line >= first; --line) {
        const std::string text = buffer().lineText(line);
        if (text.empty() && first != last)
            continue;
        std::size_t begin = 0;
        while (begin < text.size() && begin < 3 && text[begin] == ' ')
            ++begin;
        std::size_t end = begin;
        while (end < text.size() && text[end] == '#')
            ++end;
        const bool heading = end > begin && end - begin <= 6
            && (end == text.size() || text[end] == ' ' || text[end] == '\t');
        if (!heading)
            end = begin;
        while (heading && end < text.size() && (text[end] == ' ' || text[end] == '\t'))
            ++end;
        if (std::string_view(text).substr(begin, end - begin) == prefix)
            continue;
        const TextOffset start = buffer().lineStart(line) + static_cast<TextOffset>(begin);
        const auto removed = static_cast<TextOffset>(end - begin);
        const auto inserted = static_cast<TextOffset>(prefix.size());
        history().replace(start, removed, prefix);
        // 記号の後ろの文字に対する位置を保つ
        for (TextOffset *at : {&s.anchor, &s.caret}) {
            if (*at >= start)
                *at = std::max(*at - start, removed) + start - removed + inserted;
        }
    }
    setSelection(s);
}

} // namespace igusado::igusa
