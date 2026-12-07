// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once

#include "idoc/model/revision_log.hpp"
#include <cstdint>
#include <vector>

namespace idoc::serde {

constexpr uint16_t kRevisionLogSchemaVersion = 3;

std::vector<uint8_t> serialize_revision_log(const model::RevisionLog& log);
model::RevisionLog deserialize_revision_log(const std::vector<uint8_t>& payload);

} // namespace idoc::serde
