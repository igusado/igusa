// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/search/itextsearch.h>

namespace igusado::igusa {

/// A search that uses QRegularExpression. Plain text is searched for as a regular expression too.
class RegexTextSearch final : public ITextSearch
{
public:
    SearchResult findAll(const ITextReader &reader, const SearchQuery &query, TextRange range,
                         const CancelToken &cancel) const override;
    SearchResult findNext(const ITextReader &reader, const SearchQuery &query, TextOffset from,
                          bool wrap, const CancelToken &cancel) const override;
    SearchResult findPrevious(const ITextReader &reader, const SearchQuery &query, TextOffset from,
                              bool wrap, const CancelToken &cancel) const override;
};

} // namespace igusado::igusa
