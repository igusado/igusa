// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/search/itextsearch.h>
#include <igusado/igusa/search/searchjob.h>

#include <QObject>
#include <QString>
#include <QTimer>

#include <memory>
#include <optional>

namespace igusado::igusa {

class TextEditorEngine;

/// Search and replace for an editor. Every search is asynchronous, and signals report the
/// results. Editing the text cancels a search in progress.
class EditorSearch : public QObject
{
    Q_OBJECT

public:
    explicit EditorSearch(TextEditorEngine &editor,
                          std::shared_ptr<const ITextSearch> search = nullptr);
    ~EditorSearch() override;

    /// Sets what to search for, and highlights every match. An empty pattern clears it.
    void setQuery(const SearchQuery &query);
    const SearchQuery &query() const { return m_query; }
    /// Sets whether matches are highlighted. On by default. While it is off, the query stays and
    /// can be searched for.
    void setHighlightEnabled(bool enabled);
    bool isHighlightEnabled() const { return m_highlightEnabled; }

    void findNext();
    void findPrevious();
    /// Replaces the selection if it is a match, and moves to the next match.
    void replaceNext(const std::string &replacement);
    /// Replaces every match in range, or in the whole text if omitted. One undo restores all of
    /// them.
    void replaceAll(const std::string &replacement, std::optional<TextRange> range = std::nullopt);

    bool isRunning() const { return m_job != nullptr; }

public slots:
    /// Cancels a search or a replacement.
    void cancel();

signals:
    void found(bool wrapped);
    void notFound();
    void replaced(qint64 count);
    void failed(const QString &message);
    void cancelled();
    /// The number of highlighted matches. There are more if truncated.
    void counted(qint64 count, bool truncated);
    void runningChanged(bool running);

private:
    void start(SearchJob::Operation operation, std::function<void(SearchResult)> done);
    void stop();
    void find(bool forward, TextOffset from);
    void showMatch(const SearchResult &result);
    void apply(const std::vector<SearchMatch> &matches);
    void startHighlight();
    void textChanged();

    TextEditorEngine &m_editor;
    std::shared_ptr<const ITextSearch> m_search;
    SearchQuery m_query;
    std::unique_ptr<SearchJob> m_job;
    std::unique_ptr<SearchJob> m_highlightJob;
    QTimer m_highlightTimer;
    bool m_highlightEnabled = true;
    std::optional<TextRange> m_current; // The match found last
};

} // namespace igusado::igusa
