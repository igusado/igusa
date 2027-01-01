// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/editor/editorsearch.h>

#include <igusado/igusa/editor/texteditorengine.h>
#include <igusado/igusa/search/regextextsearch.h>

#include <algorithm>
#include <utility>

namespace igusado::igusa {

namespace {

constexpr std::int64_t maxHighlights = 100000;
// 置換する箇所の間がこれより短ければ、間のテキストごと1回の編集にまとめる
constexpr std::int64_t mergeGap = 4096;

TextRange selectedRange(const TextEditorEngine &editor)
{
    const TextSelection s = editor.selection();
    return {std::min(s.anchor, s.caret), std::max(s.anchor, s.caret)};
}

} // namespace

EditorSearch::EditorSearch(TextEditorEngine &editor, std::shared_ptr<const ITextSearch> search)
    : QObject(&editor)
    , m_editor(editor)
    , m_search(search ? std::move(search) : std::make_shared<RegexTextSearch>())
{
    m_highlightTimer.setSingleShot(true);
    m_highlightTimer.setInterval(200); // 入力のたびに検索し直さない
    connect(&m_highlightTimer, &QTimer::timeout, this, &EditorSearch::startHighlight);
    connect(&m_editor, &TextEditorEngine::textChanged, this, &EditorSearch::textChanged);
}

EditorSearch::~EditorSearch()
    = default;

void EditorSearch::setQuery(const SearchQuery &query)
{
    stop();
    m_query = query;
    m_query.replacement.reset();
    m_query.maxMatches = 0;
    m_current.reset();
    m_highlightJob.reset();
    m_highlightTimer.stop();
    if (m_query.pattern.empty()) {
        m_editor.setHighlights({});
        emit counted(0, false);
    } else {
        startHighlight();
    }
}

void EditorSearch::setHighlightEnabled(bool enabled)
{
    if (enabled == m_highlightEnabled)
        return;
    m_highlightEnabled = enabled;
    m_highlightJob.reset();
    m_highlightTimer.stop();
    if (!enabled)
        m_editor.setHighlights({});
    else if (!m_query.pattern.empty())
        startHighlight();
}

void EditorSearch::textChanged()
{
    // 編集前のテキストの結果は使えない
    if (m_job) {
        stop();
        emit cancelled();
    }
    m_current.reset();
    m_highlightJob.reset();
    if (m_highlightEnabled && !m_query.pattern.empty())
        m_highlightTimer.start();
}

void EditorSearch::startHighlight()
{
    if (!m_highlightEnabled)
        return;
    SearchQuery query = m_query;
    query.maxMatches = maxHighlights;
    m_highlightJob = std::make_unique<SearchJob>(
        m_search, m_editor.buffer().snapshot(),
        [query](const ITextSearch &search, const ITextReader &reader, const CancelToken &cancel) {
            return search.findAll(reader, query, {0, reader.size()}, cancel);
        },
        [this](SearchResult result) {
            m_highlightJob.reset();
            const auto count = static_cast<qint64>(result.matches.size());
            const bool truncated = result.truncated;
            if (result.status == SearchStatus::InvalidPattern)
                emit failed(QString::fromStdString(result.error));
            m_editor.setHighlights(std::move(result.matches));
            if (result.status == SearchStatus::Ok)
                emit counted(count, truncated);
        });
}

void EditorSearch::start(SearchJob::Operation operation, std::function<void(SearchResult)> done)
{
    stop();
    m_job = std::make_unique<SearchJob>(
        m_search, m_editor.buffer().snapshot(), std::move(operation),
        [this, done = std::move(done)](SearchResult result) {
            m_job.reset();
            emit runningChanged(false);
            switch (result.status) {
            case SearchStatus::Ok:
                done(std::move(result));
                break;
            case SearchStatus::Cancelled:
                emit cancelled();
                break;
            case SearchStatus::InvalidPattern:
                emit failed(QString::fromStdString(result.error));
                break;
            case SearchStatus::MatchFailed:
                emit failed(tr("The regular expression is too complex."));
                break;
            }
        });
    emit runningChanged(true);
}

void EditorSearch::stop()
{
    if (!m_job)
        return;
    m_job.reset();
    emit runningChanged(false);
}

void EditorSearch::cancel()
{
    if (m_job)
        m_job->cancel(); // 結果 (Cancelled) が届いてから終わる
}

void EditorSearch::find(bool forward, TextOffset from)
{
    if (m_query.pattern.empty())
        return;
    start(
        [query = m_query, forward, from, current = m_current](
            const ITextSearch &search, const ITextReader &reader, const CancelToken &cancel) {
            if (!forward)
                return search.findPrevious(reader, query, from, true, cancel);
            SearchResult result = search.findNext(reader, query, from, true, cancel);
            // 空の一致で同じ場所に留まらないようにする
            const bool stuck = !result.matches.empty() && result.matches.front().length == 0
                && result.matches.front().offset == from && current
                && current->start == from && current->end == from;
            if (!stuck)
                return result;
            if (from < reader.size())
                return search.findNext(reader, query, nextPosition(reader, from), true, cancel);
            result = search.findNext(reader, query, 0, false, cancel);
            result.wrapped = true;
            return result;
        },
        [this](SearchResult result) { showMatch(result); });
}

void EditorSearch::showMatch(const SearchResult &result)
{
    if (result.matches.empty()) {
        m_current.reset();
        emit notFound();
        return;
    }
    const SearchMatch &match = result.matches.front();
    m_current = TextRange{match.offset, match.offset + match.length};
    m_editor.setSelection({m_current->start, m_current->end});
    emit found(result.wrapped);
}

void EditorSearch::findNext()
{
    find(true, selectedRange(m_editor).end);
}

void EditorSearch::findPrevious()
{
    find(false, selectedRange(m_editor).start);
}

void EditorSearch::replaceNext(const std::string &replacement)
{
    if (m_query.pattern.empty() || m_editor.isReadOnly())
        return;
    const TextRange selected = selectedRange(m_editor);
    const bool isCurrent = m_current && m_current->start == selected.start
        && m_current->end == selected.end;
    if (selected.start == selected.end && !isCurrent) {
        findNext();
        return;
    }
    SearchQuery query = m_query;
    query.replacement = replacement;
    start(
        [query, selected](const ITextSearch &search, const ITextReader &reader,
                          const CancelToken &cancel) {
            return search.findNext(reader, query, selected.start, false, cancel);
        },
        [this, selected](SearchResult result) {
            // 待っている間に選択範囲が変わっていたら、置き換えない
            const TextRange now = selectedRange(m_editor);
            if (!result.matches.empty() && now.start == selected.start && now.end == selected.end) {
                const SearchMatch &match = result.matches.front();
                if (match.offset == selected.start
                    && match.offset + match.length == selected.end) {
                    m_editor.insertText(match.replacement);
                    // 空の一致の直後に、同じ場所の空の一致をまた見つけない
                    const TextOffset caret = m_editor.selection().caret;
                    if (match.length == 0)
                        m_current = TextRange{caret, caret};
                }
            }
            findNext();
        });
}

void EditorSearch::replaceAll(const std::string &replacement, std::optional<TextRange> range)
{
    if (m_query.pattern.empty() || m_editor.isReadOnly())
        return;
    SearchQuery query = m_query;
    query.replacement = replacement;
    start(
        [query, range](const ITextSearch &search, const ITextReader &reader,
                       const CancelToken &cancel) {
            return search.findAll(reader, query, range.value_or(TextRange{0, reader.size()}),
                                  cancel);
        },
        [this](SearchResult result) {
            apply(result.matches);
            emit replaced(static_cast<qint64>(result.matches.size()));
        });
}

void EditorSearch::apply(const std::vector<SearchMatch> &matches)
{
    if (matches.empty() || m_editor.isReadOnly())
        return;
    m_editor.makeCurrent();
    EditHistory &history = m_editor.history();
    const ITextReader &reader = m_editor.buffer();
    TextOffset caret = m_editor.selection().caret;
    const TextOffset oldCaret = caret;
    std::int64_t delta = 0; // ここまでの置換による位置のずれ
    {
        const EditGroup group(history);
        for (std::size_t i = 0; i < matches.size();) {
            const TextOffset start = matches[i].offset;
            TextOffset end = start;
            std::string text;
            do {
                const SearchMatch &match = matches[i];
                text += reader.text(end + delta, match.offset - end);
                const std::string inserted
                    = convertLineBreaks(match.replacement, m_editor.lineEnding());
                text += inserted;
                end = match.offset + match.length;
                // カーソルは、周りのテキストに対する位置を保つ
                if (end <= oldCaret)
                    caret += static_cast<std::int64_t>(inserted.size()) - match.length;
                else if (match.offset < oldCaret)
                    caret -= oldCaret - match.offset;
                ++i;
            } while (i < matches.size() && matches[i].offset - end < mergeGap);
            history.replace(start + delta, end - start, text);
            delta += static_cast<std::int64_t>(text.size()) - (end - start);
        }
    }
    m_editor.setSelection({caret, caret});
}

} // namespace igusado::igusa
