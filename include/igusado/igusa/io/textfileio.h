// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/io/itextio.h>

#include <QString>

namespace igusado::igusa {

/// Loads text from a file and saves it. Saving writes a temporary file and then replaces the
/// original, so the original remains if it fails on the way.
class TextFileIo final : public ITextIo
{
public:
    explicit TextFileIo(QString path);

    TextIoResult load(ITextBuffer &buffer, const TextLoadOptions &options = {}) override;
    TextIoResult save(const ITextReader &reader, const TextFormat &format = {}) override;

private:
    QString m_path;
};

} // namespace igusado::igusa
