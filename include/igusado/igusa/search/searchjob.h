// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/search/itextsearch.h>

#include <QObject>

#include <functional>
#include <memory>

namespace igusado::igusa {

/// Runs a search on another thread. The result arrives on the thread that created this object.
/// Destroying it cancels the search, and no result arrives after that.
class SearchJob final : public QObject
{
    Q_OBJECT

public:
    using Operation = std::function<SearchResult(const ITextSearch &, const ITextReader &,
                                                 const CancelToken &)>;
    using Callback = std::function<void(SearchResult)>;

    /// Pass a snapshot as text.
    SearchJob(std::shared_ptr<const ITextSearch> search, std::shared_ptr<const ITextReader> text,
              Operation operation, Callback finished);
    ~SearchJob() override;

    /// Any thread may call this. A result (Cancelled) arrives after cancelling too.
    void cancel() { m_cancel.cancel(); }

private:
    struct Shared;

    CancelToken m_cancel;
    std::shared_ptr<Shared> m_shared;
};

} // namespace igusado::igusa
