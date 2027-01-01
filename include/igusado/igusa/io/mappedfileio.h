// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/buffer/mappedfilebuffer.h>
#include <igusado/igusa/common/canceltoken.h>
#include <igusado/igusa/io/itextio.h>

#include <QString>

#include <cstdint>
#include <functional>
#include <memory>

class QSaveFile;

namespace igusado::igusa {

/// Reports the progress. Called on the thread that called run().
using IoProgress = std::function<void(std::int64_t done, std::int64_t total)>;

/// Loads a file into a MappedFileBuffer. Call run() on any thread, and then finish() on the
/// thread of the buffer.
///
/// The encoding is detected as in TextFileIo. A file that cannot be used in its original encoding
/// (such as one in ISO-2022-KR) is loaded into memory if it is not larger than memoryLimit.
class MappedFileLoad
{
public:
    static constexpr std::int64_t memoryLimit = 1024LL * 1024 * 1024;

    explicit MappedFileLoad(QString path, TextLoadOptions options = {});
    ~MappedFileLoad();
    MappedFileLoad(const MappedFileLoad &) = delete;
    MappedFileLoad &operator=(const MappedFileLoad &) = delete;

    TextIoResult run(const CancelToken &cancel = {}, const IoProgress &progress = {});
    /// Call only if run() succeeded.
    void finish(MappedFileBuffer &buffer);

private:
    class Scanner;
    struct State;
    TextIoResult scan(const CancelToken &cancel, const IoProgress &progress);
    TextIoResult loadIntoMemory();

    QString m_path;
    TextLoadOptions m_options;
    std::unique_ptr<State> m_state;
};

/// Saves a MappedFileBuffer to a file. The file that is open can be overwritten too.
///
/// It saves the content as it was when this object was created. Call run() on any thread; the
/// buffer can be edited meanwhile. Then call finish() on the thread of the buffer, whatever the
/// result was.
///
/// It writes a new file and then replaces the original, so the original remains if it fails on
/// the way, and the disk needs free space of the same size. On Windows a file in use cannot be
/// replaced, so it is renamed to a name with ".old-" and deleted when it is no longer referred
/// to.
class MappedFileSave
{
public:
    MappedFileSave(MappedFileBuffer &buffer, QString path, TextFormat format);
    ~MappedFileSave();
    MappedFileSave(const MappedFileSave &) = delete;
    MappedFileSave &operator=(const MappedFileSave &) = delete;

    TextIoResult run(const CancelToken &cancel = {}, const IoProgress &progress = {});
    /// Makes the buffer refer to the saved file. The text does not change, so nobody is notified.
    void finish();

private:
    struct State;
    TextIoResult write(QSaveFile &out, const CancelToken &cancel, const IoProgress &progress);

    MappedFileBuffer &m_buffer;
    QString m_path;
    TextFormat m_format;
    std::uint64_t m_revision;
    std::shared_ptr<const ITextReader> m_snapshot;
    std::unique_ptr<State> m_state;
};

} // namespace igusado::igusa
