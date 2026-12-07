// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include "idoc/container/block_directory.hpp"
#include "idoc/container/file_header.hpp"
#include "idoc/container/integrity.hpp"
#include "idoc/container/manifest.hpp"
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
namespace idoc {
struct SalvagedBlock { BlockDirectoryEntry directory_entry; std::vector<uint8_t> payload; bool payload_valid=false; bool decompressed=false; std::string error; };
struct SalvageResult { bool header_valid=false, checksum_valid=false; std::optional<FileHeader> header; std::optional<Manifest> manifest; BlockDirectory directory; std::vector<SalvagedBlock> blocks; std::vector<uint8_t> resource_area; std::vector<std::string> warnings; };
class ContainerReader {
public:
    static ContainerReader open(const std::vector<uint8_t>& file_bytes);
    static SalvageResult salvage(const std::vector<uint8_t>& file_bytes);
    const FileHeader& header() const { return header_; }
    const Manifest& manifest() const { return manifest_; }
    const BlockDirectory& directory() const { return directory_; }
    const std::vector<uint8_t>& bytes() const { return file_bytes_; }
    std::optional<std::vector<uint8_t>> read_block(uint32_t type_id) const;
    std::vector<uint8_t> read_resource(uint64_t offset,uint64_t length) const;
    IntegrityReport validate(bool deep_blocks=true) const;
private:
    FileHeader header_; Manifest manifest_; BlockDirectory directory_; std::vector<uint8_t> file_bytes_;
};
}
