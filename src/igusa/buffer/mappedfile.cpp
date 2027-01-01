// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "buffer/mappedfile.h"

#include <QDir>
#include <QFileInfo>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace igusado::igusa {

MappedFile::MappedFile(const QString &path)
    : m_file(path)
    , m_path(QFileInfo(path).canonicalFilePath())
{
}

std::shared_ptr<MappedFile> MappedFile::open(const QString &path, QString &error)
{
    std::shared_ptr<MappedFile> result(new MappedFile(path));
    QFile &file = result->m_file;
    if (!file.open(QIODevice::ReadOnly)) {
        error = file.errorString();
        return nullptr;
    }
#ifdef _WIN32
    // 書き込みは禁止し、名前の変更は許す。すでに書き込み中のプログラムがあれば禁止できない
    const QString native = QDir::toNativeSeparators(result->m_path);
    const HANDLE lock = CreateFileW(reinterpret_cast<const wchar_t *>(native.utf16()), GENERIC_READ,
                                    FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (lock != INVALID_HANDLE_VALUE)
        result->m_lock = lock;
#endif
    const qint64 size = file.size();
    result->m_modified = file.fileTime(QFileDevice::FileModificationTime);
    if (size > 0) {
        result->m_map = file.map(0, size);
        if (!result->m_map) {
            error = file.errorString();
            return nullptr;
        }
        result->m_bytes = {reinterpret_cast<const char *>(result->m_map),
                           static_cast<std::size_t>(size)};
    }
    file.close(); // 割り当ては残る
    return result;
}

MappedFile::~MappedFile()
{
    if (m_map)
        m_file.unmap(m_map);
#ifdef _WIN32
    if (m_lock)
        CloseHandle(m_lock);
#endif
    for (const QString &path : m_removePaths)
        QFile::remove(path);
}

bool MappedFile::isChanged() const
{
    const QFileInfo info(m_path);
    return !info.exists() || info.size() != static_cast<qint64>(m_bytes.size())
        || info.lastModified() != m_modified;
}

} // namespace igusado::igusa
