// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace idoc::recovery {

struct JournalRecord {
    uint64_t generation = 0;
    std::vector<uint8_t> document_bytes;
};

class RecoveryJournal final {
public:
    static std::filesystem::path path_for(const std::filesystem::path& document_path);
    static void append(const std::filesystem::path& journal_path, uint64_t generation,
                       const std::vector<uint8_t>& document_bytes);
    static std::optional<JournalRecord> latest(const std::filesystem::path& journal_path);
    static bool has_recovery(const std::filesystem::path& journal_path);
    static void clear(const std::filesystem::path& journal_path);
};

} // namespace idoc::recovery
