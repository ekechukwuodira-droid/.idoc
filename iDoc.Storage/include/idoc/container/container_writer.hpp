// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include "idoc/container/file_header.hpp"
#include "idoc/container/manifest.hpp"
#include <cstdint>
#include <string>
#include <vector>
#include <stdexcept>

namespace idoc {
struct PendingBlock {
    uint32_t type_id; uint16_t schema_version; std::vector<uint8_t> payload;
    bool compress; int compression_level; std::string type_name;
};
class ContainerWriter {
public:
    void set_document_id(const std::string& id) { document_id_ = id; }
    void set_created_by(const std::string& app) { created_by_ = app; }
    void set_created_at(const std::string& iso8601) { created_at_ = iso8601; }
    void set_last_modified_by(const std::string& app) { last_modified_by_ = app; }
    void add_block(uint32_t type_id, const std::string& type_name, uint16_t schema_version,
                   const std::vector<uint8_t>& payload, bool compress = true, int compression_level = 3);
    // Raw resource/blob area. ResourceEntry::blob_offset values are relative to the
    // beginning of this area. The writer places the bytes after all logical blocks.
    void set_resource_area(const std::vector<uint8_t>& bytes) { resource_area_ = bytes; }
    void set_resource_count(uint64_t count) {
        if (count > static_cast<uint64_t>(UINT32_MAX)) {
            throw std::length_error("ContainerWriter::set_resource_count: count exceeds uint32 limit");
        }
        resource_count_ = count;
    }
    void set_incremental_save_generation(uint32_t generation) { incremental_save_generation_ = generation; }
    void set_incremental_save_pending(bool pending) { incremental_save_pending_ = pending; }
    std::vector<uint8_t> build() const;
private:
    std::string document_id_;
    std::string created_by_ = "idoc-engine";
    std::string created_at_;
    std::string last_modified_by_ = "idoc-engine";
    std::vector<PendingBlock> blocks_;
    std::vector<uint8_t> resource_area_;
    uint64_t resource_count_ = 0;
    uint32_t incremental_save_generation_ = 0;
    bool incremental_save_pending_ = false;
};
} // namespace idoc
