// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include "idoc/model/paragraph.hpp"

namespace idoc::model {

enum class RevisionType : uint8_t {
    kInsert = 0,
    kDelete = 1,
    kFormatChange = 2,
};

enum class RevisionStatus : uint8_t {
    kPending = 0,
    kAccepted = 1,
    kRejected = 2,
};

struct Revision {
    std::string revision_id;
    std::string author;
    std::string date_iso;
    RevisionType type = RevisionType::kInsert;
    std::optional<std::string> target_run_id;
    std::string text;

    // Batch 6: enough location/state information to implement deterministic
    // accept/reject for text revisions while retaining compatibility with the
    // original six-field revision record.
    uint64_t offset_codepoints = 0;
    RevisionStatus status = RevisionStatus::kPending;

    // Format revisions retain the exact before/after run properties so accept/reject
    // can be deterministic instead of being metadata-only.
    std::optional<RunProperties> format_before;
    std::optional<RunProperties> format_after;

    bool operator==(const Revision& other) const {
        return revision_id == other.revision_id && author == other.author &&
               date_iso == other.date_iso && type == other.type &&
               target_run_id == other.target_run_id && text == other.text &&
               offset_codepoints == other.offset_codepoints && status == other.status &&
               format_before == other.format_before && format_after == other.format_after;
    }
};

struct RevisionLog {
    std::vector<Revision> revisions;

    bool operator==(const RevisionLog& other) const {
        return revisions == other.revisions;
    }
};

} // namespace idoc::model
