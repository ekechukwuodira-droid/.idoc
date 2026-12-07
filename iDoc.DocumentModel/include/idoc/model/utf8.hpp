// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
// UTF-8 helpers shared by DocumentIndex and the editing layer so that both
// agree on what a "code point offset" means (see document_position.hpp).
//
// Malformed input is handled totally: every byte that does not start a
// well-formed sequence counts as exactly one code point. This keeps position
// arithmetic defined for any std::string, which is required because model
// text is not guaranteed to be validated at this layer.

#include <cstddef>
#include <string_view>

namespace idoc::model {

// Length in bytes of the well-formed UTF-8 sequence starting at s[i], or 1 if
// the bytes at i do not form one (stray continuation byte, truncated or
// invalid sequence, 0xC0/0xC1/0xF5..0xFF leads).
inline std::size_t utf8_sequence_length(std::string_view s, std::size_t i) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    std::size_t n = 1;
    if (c < 0x80u) return 1;
    if (c >= 0xC2u && c <= 0xDFu) n = 2;
    else if (c >= 0xE0u && c <= 0xEFu) n = 3;
    else if (c >= 0xF0u && c <= 0xF4u) n = 4;
    else return 1;
    if (i + n > s.size()) return 1;
    for (std::size_t k = 1; k < n; ++k) {
        if ((static_cast<unsigned char>(s[i + k]) & 0xC0u) != 0x80u) return 1;
    }
    return n;
}

inline std::size_t utf8_codepoint_length(std::string_view s) {
    std::size_t count = 0;
    for (std::size_t i = 0; i < s.size();) {
        i += utf8_sequence_length(s, i);
        ++count;
    }
    return count;
}

// Byte offset of the code point with index `codepoint_offset`. Offsets past
// the end clamp to s.size(), matching DocumentIndex::clamp_position.
inline std::size_t utf8_byte_offset(std::string_view s, std::size_t codepoint_offset) {
    std::size_t i = 0;
    while (codepoint_offset > 0 && i < s.size()) {
        i += utf8_sequence_length(s, i);
        --codepoint_offset;
    }
    return i;
}

} // namespace idoc::model
