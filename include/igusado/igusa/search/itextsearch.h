// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/buffer/itextbuffer.h>
#include <igusado/igusa/common/canceltoken.h>
#include <igusado/igusa/common/textnavigation.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace igusado::igusa {

struct SearchQuery
{
    std::string pattern;
    bool regex = false;
    bool caseSensitive = false;
    bool wholeWord = false;
    /// Allows a regular expression to match across lines. The whole range is converted at once,
    /// which takes that much memory. A search for plain text spans lines by itself if the text
    /// contains a line break.
    bool multiline = false;
    /// If set, the replacement text of each match is found too. With a regular expression it can
    /// contain `$1`, `${name}`, `$&`, `\n` and so on.
    std::optional<std::string> replacement;
    std::int64_t maxMatches = 0; ///< The limit of findAll(). 0 for no limit
};

struct SearchMatch
{
    TextOffset offset = 0;
    std::int64_t length = 0; ///< Can be 0 with a regular expression
    std::string replacement;
};

enum class SearchStatus {
    Ok, ///< Also when nothing was found
    Cancelled,
    InvalidPattern,
    MatchFailed, ///< The regular expression was too complex, and matching was given up
};

struct SearchResult
{
    SearchStatus status = SearchStatus::Ok;
    std::vector<SearchMatch> matches; ///< In order of position
    bool truncated = false; ///< Stopped at maxMatches
    bool wrapped = false;   ///< Found from the opposite end after reaching the end
    std::string error;      ///< The explanation of InvalidPattern
};

/// The interface for searching.
///
/// Every function blocks until it has a result; cancelling the token from another thread makes it
/// return early. There is no state, so several threads can call it at once. Use SearchJob to
/// search asynchronously.
class ITextSearch
{
public:
    virtual ~ITextSearch() = default;

    /// Finds every match in range.
    virtual SearchResult findAll(const ITextReader &reader, const SearchQuery &query,
                                 TextRange range, const CancelToken &cancel) const = 0;
    /// The first match that starts at from or later. If there is none and wrap is true, searches
    /// from the start.
    virtual SearchResult findNext(const ITextReader &reader, const SearchQuery &query,
                                  TextOffset from, bool wrap, const CancelToken &cancel) const = 0;
    /// The last match that starts before from. If there is none and wrap is true, searches from
    /// the end.
    virtual SearchResult findPrevious(const ITextReader &reader, const SearchQuery &query,
                                      TextOffset from, bool wrap,
                                      const CancelToken &cancel) const = 0;
};

} // namespace igusado::igusa
