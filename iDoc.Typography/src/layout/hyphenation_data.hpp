// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
// Internal: embedded pattern tables (generated data lives in hyphenation_data_en.cpp).
#include <cstddef>

namespace idoc::layout::hyph_data {

struct EmbeddedPatterns {
    const char* const* pattern_chunks; // whitespace-separated Liang patterns, chunked
    std::size_t chunk_count;
    const char* exceptions;            // whitespace-separated "ex-cep-tion" tokens
};

const EmbeddedPatterns& embedded_enus();
const EmbeddedPatterns& embedded_engb();

} // namespace idoc::layout::hyph_data
