// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/search/searchjob.h>

#include <QMetaObject>
#include <QThreadPool>

#include <mutex>
#include <utility>

namespace igusado::igusa {

// ジョブの本体と検索スレッドで共有する。ジョブが先に破棄されても安全なように、通知先を守る
struct SearchJob::Shared
{
    std::mutex mutex;
    SearchJob *receiver = nullptr;
    Callback finished;
};

SearchJob::SearchJob(std::shared_ptr<const ITextSearch> search,
                     std::shared_ptr<const ITextReader> text, Operation operation,
                     Callback finished)
    : m_shared(std::make_shared<Shared>())
{
    m_shared->receiver = this;
    m_shared->finished = std::move(finished);
    QThreadPool::globalInstance()->start(
        [search = std::move(search), text = std::move(text), operation = std::move(operation),
         cancel = m_cancel, shared = m_shared] {
            auto result = std::make_shared<SearchResult>();
            if (cancel.isCancelled())
                result->status = SearchStatus::Cancelled;
            else
                *result = operation(*search, *text, cancel);
            const std::lock_guard<std::mutex> lock(shared->mutex);
            if (!shared->receiver)
                return;
            QMetaObject::invokeMethod(
                shared->receiver,
                [shared, result] {
                    // 通知の中でジョブが破棄されてもよいように、移してから呼ぶ
                    const Callback callback = std::move(shared->finished);
                    if (callback)
                        callback(std::move(*result));
                },
                Qt::QueuedConnection);
        });
}

SearchJob::~SearchJob()
{
    m_cancel.cancel();
    const std::lock_guard<std::mutex> lock(m_shared->mutex);
    m_shared->receiver = nullptr;
}

} // namespace igusado::igusa
