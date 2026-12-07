// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include "idoc/model/objects.hpp"
#include <cstdint>
#include <vector>
namespace idoc::serde {
constexpr uint16_t kObjectsSchemaVersion = 1;
std::vector<uint8_t> serialize_objects(const model::DocumentObjects& objects);
model::DocumentObjects deserialize_objects(const std::vector<uint8_t>& payload);
}
