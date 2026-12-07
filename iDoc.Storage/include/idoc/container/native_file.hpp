// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include "idoc/container/container_reader.hpp"
#include "idoc/container/integrity.hpp"
#include <string>
#include <vector>
#include <filesystem>
namespace idoc {
class NativeFile {
public:
    static constexpr const char* kExtension=".idoc";
    static ContainerReader open_bytes(const std::vector<uint8_t>& bytes);
    static ContainerReader open(const std::string& path);
    static ContainerReader open(const std::filesystem::path& path);
    static void save_atomic(const std::string& path,const std::vector<uint8_t>& bytes);
    static void save_atomic(const std::filesystem::path& path,const std::vector<uint8_t>& bytes);
    static IntegrityReport inspect(const std::vector<uint8_t>& bytes,bool deep_blocks=true);
    static IntegrityReport inspect_file(const std::string& path,bool deep_blocks=true);
    static SalvageResult recover(const std::vector<uint8_t>& bytes);
    static SalvageResult recover_file(const std::string& path);
};
}
