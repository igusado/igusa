// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/buffer/mappedfilebuffer.h>

#include "buffer/mappedfile.h"
#include "buffer/piecetree.h"

#include <utility>

namespace igusado::igusa {

EditResult MappedFileBuffer::assignEncoded(std::string bytes, const std::string &encoding,
                                           std::string text)
{
    std::shared_ptr<MappedFile> old = std::exchange(m_file, nullptr);
    const EditResult result
        = EncodedMemoryBuffer::assignEncoded(std::move(bytes), encoding, std::move(text));
    if (result != EditResult::Ok)
        m_file = std::move(old);
    return result;
}

bool MappedFileBuffer::isFileChanged() const
{
    return m_file && m_file->isChanged();
}

void MappedFileBuffer::assigned()
{
    EncodedMemoryBuffer::assigned();
    m_file.reset();
}

} // namespace igusado::igusa
