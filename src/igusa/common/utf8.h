// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
// Internal header: not part of the public API. It may change without notice.
#pragma once

#include <string_view>

namespace igusado::igusa::utf8 {

// 継続バイト (10xxxxxx) かどうか
inline bool isContinuation(char c)
{
    return (static_cast<unsigned char>(c) & 0xC0) == 0x80;
}

// 正しい UTF-8 かどうか (冗長表現・サロゲート・U+10FFFF 超・途中切れは不正とする)
bool isValid(std::string_view text);

} // namespace igusado::igusa::utf8
