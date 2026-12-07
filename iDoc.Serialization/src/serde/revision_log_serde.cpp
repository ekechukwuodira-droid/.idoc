// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/serde/revision_log_serde.hpp"
#include "idoc/container/tlv.hpp"
#include "idoc/container/byteorder.hpp"
#include <cstring>
#include <stdexcept>

namespace idoc::serde {

namespace revision_field {
constexpr uint32_t kRevisionId = 1;
constexpr uint32_t kAuthor = 2;
constexpr uint32_t kDateIso = 3;
constexpr uint32_t kType = 4;
constexpr uint32_t kTargetRunId = 5;
constexpr uint32_t kText = 6;
constexpr uint32_t kOffsetCodepoints = 7;
constexpr uint32_t kStatus = 8;
constexpr uint32_t kFormatBefore = 9;
constexpr uint32_t kFormatAfter = 10;
} // namespace revision_field

namespace {
std::vector<uint8_t> serialize_run_properties(const model::RunProperties& p) {
    std::vector<uint8_t> out;
    auto str = [&](uint32_t id, const std::optional<std::string>& v) {
        if (v) { std::vector<uint8_t> b; byteorder::write_string(b, *v); tlv::write_record(out, id, 1, b); }
    };
    auto boolean = [&](uint32_t id, const std::optional<bool>& v) {
        if (v) tlv::write_record(out, id, 1, std::vector<uint8_t>{static_cast<uint8_t>(*v)});
    };
    auto u8 = [&](uint32_t id, const std::optional<uint8_t>& v) {
        if (v) tlv::write_record(out, id, 1, std::vector<uint8_t>{*v});
    };
    auto floatv = [&](uint32_t id, const std::optional<float>& v) {
        if (v) {
            std::vector<uint8_t> b;
            uint32_t u = 0;
            std::memcpy(&u, &*v, sizeof(u));
            byteorder::write_u32(b, u);
            tlv::write_record(out, id, 1, b);
        }
    };
    auto color = [&](uint32_t id, const std::optional<model::Color>& v) {
        if (v) tlv::write_record(out, id, 1, std::vector<uint8_t>{v->r, v->g, v->b, v->a});
    };
    if (p.style_id) str(1, p.style_id);
    if (p.font) {
        std::vector<uint8_t> b;
        byteorder::write_string(b, p.font->family);
        byteorder::write_string(b, p.font->fallback.value_or(""));
        tlv::write_record(out, 2, 1, b);
    }
    floatv(3, p.size_pt);
    boolean(4, p.bold);
    boolean(5, p.italic);
    u8(6, p.underline);
    boolean(7, p.strikethrough);
    if (p.vertical_align) tlv::write_record(out, 8, 1, std::vector<uint8_t>{static_cast<uint8_t>(*p.vertical_align)});
    color(9, p.color);
    color(10, p.highlight);
    floatv(11, p.character_spacing_pt);
    boolean(12, p.small_caps);
    boolean(13, p.all_caps);
    return out;
}

model::RunProperties deserialize_run_properties(const std::vector<uint8_t>& payload) {
    model::RunProperties p;
    for (const auto& r : tlv::parse_records(payload)) {
        byteorder::Reader br(r.payload);
        switch (r.header.type_id) {
            case 1: p.style_id = br.read_string(); break;
            case 2: {
                model::FontRef f;
                f.family = br.read_string();
                auto fb = br.read_string();
                if (!fb.empty()) f.fallback = fb;
                p.font = f;
                break;
            }
            case 3: { uint32_t u = br.read_u32(); float f = 0; std::memcpy(&f, &u, sizeof(f)); p.size_pt = f; break; }
            case 4: p.bold = br.read_u8() != 0; break;
            case 5: p.italic = br.read_u8() != 0; break;
            case 6: p.underline = br.read_u8(); break;
            case 7: p.strikethrough = br.read_u8() != 0; break;
            case 8: p.vertical_align = static_cast<model::TextVerticalAlign>(br.read_u8()); break;
            case 9: { model::Color c{br.read_u8(), br.read_u8(), br.read_u8(), br.read_u8()}; p.color = c; break; }
            case 10: { model::Color c{br.read_u8(), br.read_u8(), br.read_u8(), br.read_u8()}; p.highlight = c; break; }
            case 11: { uint32_t u = br.read_u32(); float f = 0; std::memcpy(&f, &u, sizeof(f)); p.character_spacing_pt = f; break; }
            case 12: p.small_caps = br.read_u8() != 0; break;
            case 13: p.all_caps = br.read_u8() != 0; break;
            default: break;
        }
    }
    return p;
}
} // namespace

namespace record_type {
constexpr uint32_t kRevision = 1;
}

std::vector<uint8_t> serialize_revision_log(const model::RevisionLog& log) {
    std::vector<uint8_t> out;
    
    for (const auto& rev : log.revisions) {
        std::vector<uint8_t> rev_payload;
        
        {
            std::vector<uint8_t> p;
            byteorder::write_string(p, rev.revision_id);
            tlv::write_record(rev_payload, revision_field::kRevisionId, kRevisionLogSchemaVersion, p);
        }
        {
            std::vector<uint8_t> p;
            byteorder::write_string(p, rev.author);
            tlv::write_record(rev_payload, revision_field::kAuthor, kRevisionLogSchemaVersion, p);
        }
        {
            std::vector<uint8_t> p; byteorder::write_string(p, rev.date_iso);
            tlv::write_record(rev_payload, revision_field::kDateIso, kRevisionLogSchemaVersion, p);
        }
        tlv::write_record(rev_payload, revision_field::kType, kRevisionLogSchemaVersion, std::vector<uint8_t>{static_cast<uint8_t>(rev.type)});
        if (rev.target_run_id) { std::vector<uint8_t> p; byteorder::write_string(p,*rev.target_run_id); tlv::write_record(rev_payload, revision_field::kTargetRunId, kRevisionLogSchemaVersion, p); }
        { std::vector<uint8_t> p; byteorder::write_string(p,rev.text); tlv::write_record(rev_payload, revision_field::kText, kRevisionLogSchemaVersion, p); }
        { std::vector<uint8_t> p; byteorder::write_u64(p, rev.offset_codepoints); tlv::write_record(rev_payload, revision_field::kOffsetCodepoints, kRevisionLogSchemaVersion, p); }
        tlv::write_record(rev_payload, revision_field::kStatus, kRevisionLogSchemaVersion, std::vector<uint8_t>{static_cast<uint8_t>(rev.status)});
        if (rev.format_before) tlv::write_record(rev_payload, revision_field::kFormatBefore, kRevisionLogSchemaVersion, serialize_run_properties(*rev.format_before));
        if (rev.format_after) tlv::write_record(rev_payload, revision_field::kFormatAfter, kRevisionLogSchemaVersion, serialize_run_properties(*rev.format_after));
        
        tlv::write_record(out, record_type::kRevision, kRevisionLogSchemaVersion, rev_payload);
    }
    
    return out;
}

model::RevisionLog deserialize_revision_log(const std::vector<uint8_t>& payload) {
    model::RevisionLog log;
    
    auto records = tlv::parse_records(payload);
    for (const auto& rec : records) {
        if (rec.header.type_id == record_type::kRevision) {
            model::Revision rev;
            auto rev_records = tlv::parse_records(rec.payload);
            for (const auto& r : rev_records) {
                byteorder::Reader br(r.payload);
                switch (r.header.type_id) {
                    case revision_field::kRevisionId:
                        rev.revision_id = br.read_string();
                        break;
                    case revision_field::kAuthor:
                        rev.author = br.read_string();
                        break;
                    case revision_field::kDateIso:
                        rev.date_iso = br.read_string();
                        break;
                    case revision_field::kType:
                        rev.type = static_cast<model::RevisionType>(br.read_u8());
                        break;
                    case revision_field::kTargetRunId:
                        rev.target_run_id = br.read_string();
                        break;
                    case revision_field::kText:
                        rev.text = br.read_string();
                        break;
                    case revision_field::kOffsetCodepoints:
                        rev.offset_codepoints = br.read_u64();
                        break;
                    case revision_field::kStatus:
                        rev.status = static_cast<model::RevisionStatus>(br.read_u8());
                        break;
                    case revision_field::kFormatBefore:
                        rev.format_before = deserialize_run_properties(r.payload);
                        break;
                    case revision_field::kFormatAfter:
                        rev.format_after = deserialize_run_properties(r.payload);
                        break;
                }
            }
            log.revisions.push_back(std::move(rev));
        }
    }
    
    return log;
}

} // namespace idoc::serde
