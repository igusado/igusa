// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/decoration/markdownhighlighter.h>
#include <igusado/igusa/editor/compoundtexteditor.h>

#include <optional>
#include <string_view>

namespace igusado::igusa {

/// An editor that shows Markdown with styles. The text stays Markdown, and the marks remain in a
/// faint color. Editing, searching and saving are the same as for ordinary text.
class MarkdownEditor : public CompoundTextEditor
{
    Q_OBJECT

public:
    explicit MarkdownEditor(QWidget *parent = nullptr);
    MarkdownEditor(std::unique_ptr<ITextBuffer> buffer, std::unique_ptr<ITextRenderer> renderer,
                   QWidget *parent = nullptr);
    /// A document that is already shown elsewhere keeps its current rules.
    explicit MarkdownEditor(std::shared_ptr<TextDocument> document, QWidget *parent = nullptr);
    MarkdownEditor(std::shared_ptr<TextDocument> document, std::unique_ptr<ITextRenderer> renderer,
                   QWidget *parent = nullptr);

    /// Sets whether Markdown is styled. If not, other rules can be set with setHighlighter(). The
    /// editors that show the same document share this.
    void setMarkdownEnabled(bool enabled);
    bool isMarkdownEnabled() const { return highlighter() != nullptr; }
    /// Sets the styles. If not given, they are chosen by the brightness of the background.
    void setTheme(std::optional<MarkdownTheme> theme);

public slots:
    /// Adds marks around the selection, or around the word at the caret. Removes them if they are
    /// already there.
    void toggleBold() { toggleMarkup("**"); }
    void toggleItalic() { toggleMarkup("*"); }
    void toggleStrikeOut() { toggleMarkup("~~"); }
    void toggleCode() { toggleMarkup("`"); }
    /// Makes the selected lines headings. 0 makes them ordinary lines.
    void setHeadingLevel(int level);

protected:
    void backgroundChanged() override;

private:
    void toggleMarkup(std::string_view markup);
    bool isMarked(TextRange range, std::string_view markup) const;
    bool isDark() const;
    // The current rules of the document, or nullptr if they are not for Markdown
    const MarkdownHighlighter *highlighter() const;
    void applyTheme();

    std::optional<MarkdownTheme> m_theme;
};

} // namespace igusado::igusa
