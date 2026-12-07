// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/recovery/recovery_journal.hpp"
#include <array>
#include <fstream>
#include <stdexcept>
#include <limits>
#ifdef _WIN32
#include <windows.h>
#endif

namespace idoc::recovery {
namespace {
constexpr std::array<char, 8> kMagic{{'I','W','J','R','N','L','0','1'}};
uint32_t fnv1a(const std::vector<uint8_t>& data) {
    uint32_t h = 2166136261u;
    for (uint8_t b : data) { h ^= b; h *= 16777619u; }
    return h;
}
template<class T> void write(std::ofstream& out, T v) { out.write(reinterpret_cast<const char*>(&v), sizeof(T)); }
template<class T> bool read(std::ifstream& in, T& v) { return static_cast<bool>(in.read(reinterpret_cast<char*>(&v), sizeof(T))); }
}

std::filesystem::path RecoveryJournal::path_for(const std::filesystem::path& p) {
    const std::wstring name = p.filename().wstring();
    const std::filesystem::path current = p.parent_path() / (name + L".idoc-journal");
    // Journals written before the engine and application names were separated used the
    // application's name. Keep finding them, so a crash on the old version is still
    // recoverable after upgrading. Once that journal is cleared, the new name is used.
    const std::filesystem::path legacy = p.parent_path() / (name + L".iword-journal");
    std::error_code ec;
    if (!std::filesystem::exists(current, ec) && std::filesystem::exists(legacy, ec)) return legacy;
    return current;
}

void RecoveryJournal::append(const std::filesystem::path& path, uint64_t generation,
                             const std::vector<uint8_t>& bytes) {
    if (bytes.empty()) throw std::runtime_error("RecoveryJournal: empty document snapshot");
    constexpr uint64_t kMaxSnapshotBytes = 512ull * 1024ull * 1024ull;
    if (bytes.size() > kMaxSnapshotBytes) throw std::length_error("RecoveryJournal: snapshot exceeds 512 MiB safety limit");
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::app);
    if (!out) throw std::runtime_error("RecoveryJournal: unable to open journal");
    out.write(kMagic.data(), static_cast<std::streamsize>(kMagic.size()));
    write(out, generation);
    const uint64_t size = static_cast<uint64_t>(bytes.size());
    write(out, size);
    const uint32_t checksum = fnv1a(bytes);
    write(out, checksum);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.flush();
    if (!out) throw std::runtime_error("RecoveryJournal: write failed");

}

std::optional<JournalRecord> RecoveryJournal::latest(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::optional<JournalRecord> result;
    while (true) {
        std::array<char, 8> magic{};
        if (!in.read(magic.data(), static_cast<std::streamsize>(magic.size()))) break;
        if (magic != kMagic) break;
        uint64_t generation = 0, size = 0; uint32_t checksum = 0;
        if (!read(in, generation) || !read(in, size) || !read(in, checksum) || size > (512ull * 1024ull * 1024ull)) break;
        std::vector<uint8_t> bytes(static_cast<size_t>(size));
        if (!bytes.empty() && !in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) break;
        if (fnv1a(bytes) != checksum) break;
        if (!result || generation >= result->generation) result = JournalRecord{generation, std::move(bytes)};
    }
    return result;
}

bool RecoveryJournal::has_recovery(const std::filesystem::path& path) { return latest(path).has_value(); }
void RecoveryJournal::clear(const std::filesystem::path& path) { std::error_code ec; std::filesystem::remove(path, ec); }

} // namespace idoc::recovery
