// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/buffer/encodedmemorybuffer.h>

#include <memory>

namespace igusado::igusa {

class MappedFile;

/// A text buffer for editing huge files without loading them into memory.
///
/// It refers to the parts that come from the file through a memory mapped file, and holds only
/// the typed text in memory. Load and save it with MappedFileLoad and MappedFileSave. If ordinary
/// text is put in, for example with assign(), it works like EncodedMemoryBuffer.
class MappedFileBuffer final : public EncodedMemoryBuffer
{
public:
    EditResult assignEncoded(std::string bytes, const std::string &encoding,
                             std::string text) override;

    /// Whether it refers to a file. false if the text was loaded into memory.
    bool isMapped() const { return m_file != nullptr; }
    /// Whether the size or the modification time of the file has changed since it was opened, for
    /// example because another program wrote to it. false if it does not refer to a file.
    bool isFileChanged() const;

protected:
    void assigned() override;

private:
    friend class MappedFileLoad;
    friend class MappedFileSave;

    std::shared_ptr<MappedFile> m_file;
};

} // namespace igusado::igusa
