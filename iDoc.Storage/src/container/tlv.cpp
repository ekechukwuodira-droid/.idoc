// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/container/tlv.hpp"
#include "idoc/container/byteorder.hpp"

#include <limits>
#include <stdexcept>

namespace idoc::tlv {

void write_record(std::vector<uint8_t>& out, uint32_t type_id, uint16_t schema_version,
                   const std::vector<uint8_t>& payload) {
    if (payload.size() > static_cast<size_t>(std::numeric_limits<uint32_t>::max())) {
        throw std::length_error("idoc::tlv::write_record: payload exceeds uint32 length limit");
    }
    byteorder::write_u32(out, type_id);
    byteorder::write_u16(out, schema_version);
    byteorder::write_u32(out, static_cast<uint32_t>(payload.size()));
    byteorder::write_bytes(out, payload);
}

std::vector<Record> parse_records(const std::vector<uint8_t>& buf) {
    std::vector<Record> records;
    byteorder::Reader r(buf);

    while (!r.at_end()) {
        if (r.remaining() < kHeaderSize) {
            throw std::out_of_range(
                "idoc::tlv::parse_records: truncated record header");
        }

        Record rec;
        rec.header.type_id = r.read_u32();
        rec.header.schema_version = r.read_u16();
        rec.header.length = r.read_u32();

        if (rec.header.length > r.remaining()) {
            throw std::out_of_range(
                "idoc::tlv::parse_records: record payload extends past buffer");
        }
        rec.payload = r.read_bytes(rec.header.length);
        records.push_back(std::move(rec));
    }
    return records;
}

const Record* find_record(const std::vector<Record>& records, uint32_t type_id) {
    for (const auto& rec : records) {
        if (rec.header.type_id == type_id) return &rec;
    }
    return nullptr;
}

} // namespace idoc::tlv
