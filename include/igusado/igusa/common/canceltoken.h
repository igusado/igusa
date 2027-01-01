// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <atomic>
#include <memory>

namespace igusado::igusa {

/// Cancels a long operation. Copies share the same state, and any thread may call the functions.
class CancelToken
{
public:
    void cancel() const { m_cancelled->store(true, std::memory_order_relaxed); }
    bool isCancelled() const { return m_cancelled->load(std::memory_order_relaxed); }

private:
    std::shared_ptr<std::atomic<bool>> m_cancelled = std::make_shared<std::atomic<bool>>(false);
};

} // namespace igusado::igusa
