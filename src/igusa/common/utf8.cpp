// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "common/utf8.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace igusado::igusa::utf8 {

bool isValid(std::string_view text)
{
    const std::size_t n = text.size();
    std::size_t i = 0;
    while (i < n) {
        const auto lead = static_cast<unsigned char>(text[i]);
        if (lead < 0x80) {
            ++i;
            // ASCII が続く所は8バイトずつ進める
            std::uint64_t word;
            while (i + sizeof word <= n) {
                std::memcpy(&word, text.data() + i, sizeof word);
                if (word & 0x8080808080808080u)
                    break;
                i += sizeof word;
            }
            continue;
        }
        std::size_t length = 0;
        // 2バイト目に許される範囲。冗長表現とサロゲートはここで除く
        unsigned char low = 0x80;
        unsigned char high = 0xBF;
        if (lead >= 0xC2 && lead <= 0xDF) {
            length = 2;
        } else if (lead >= 0xE0 && lead <= 0xEF) {
            length = 3;
            if (lead == 0xE0)
                low = 0xA0;
            else if (lead == 0xED)
                high = 0x9F;
        } else if (lead >= 0xF0 && lead <= 0xF4) {
            length = 4;
            if (lead == 0xF0)
                low = 0x90;
            else if (lead == 0xF4)
                high = 0x8F;
        } else {
            return false;
        }
        if (n - i < length)
            return false;
        const auto second = static_cast<unsigned char>(text[i + 1]);
        if (second < low || second > high)
            return false;
        for (std::size_t k = 2; k < length; ++k) {
            if (!isContinuation(text[i + k]))
                return false;
        }
        i += length;
    }
    return true;
}

} // namespace igusado::igusa::utf8
