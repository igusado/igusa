// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/detail/piecetextbuffer.h>

namespace igusado::igusa {

/// A text buffer in memory that converts everything to UTF-8.
class Utf8MemoryBuffer final : public PieceTextBuffer
{
};

} // namespace igusado::igusa
