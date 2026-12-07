// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/serde/layout_cache_serde.hpp"
#include "idoc/container/tlv.hpp"
#include "idoc/container/byteorder.hpp"
#include "idoc/serde/common_serde.hpp"

namespace idoc::serde {

namespace top_field {
constexpr uint32_t kGeneration = 1;
constexpr uint32_t kPage = 2;         // repeated
constexpr uint32_t kFieldResult = 3;  // repeated
} // namespace top_field

namespace page_field {
constexpr uint32_t kPageNumber = 1;
constexpr uint32_t kSectionId = 2;
constexpr uint32_t kContentBlockRefs = 3; // Block[] -- see model/content_ref.hpp
constexpr uint32_t kFieldId = 4;             // repeated
constexpr uint32_t kSlice = 5;                // repeated
constexpr uint32_t kNotePlacement = 6;        // repeated
constexpr uint32_t kPageMetrics = 7;           // derived physical geometry
constexpr uint32_t kSectionPageNumber = 8; // section-local displayed page number
} // namespace page_field

namespace {

std::vector<uint8_t> encode_slice(const model::PageSlice& slice) {
    std::vector<uint8_t> out;
    tlv::write_record(out, 1, kLayoutCacheSchemaVersion, common::encode_content_refs({slice.content_ref}));
    tlv::write_record(out, 2, kLayoutCacheSchemaVersion, [&]{ std::vector<uint8_t> p; byteorder::write_u32(p,slice.start_line); return p; }());
    tlv::write_record(out, 3, kLayoutCacheSchemaVersion, [&]{ std::vector<uint8_t> p; byteorder::write_u32(p,slice.end_line); return p; }());
    tlv::write_record(out, 4, kLayoutCacheSchemaVersion, [&]{ std::vector<uint8_t> p; byteorder::write_u32(p,slice.column_index); return p; }());
    return out;
}

model::PageSlice decode_slice(const std::vector<uint8_t>& payload) {
    model::PageSlice s; auto records=tlv::parse_records(payload);
    for (const auto& rec:records) { byteorder::Reader r(rec.payload);
        if(rec.header.type_id==1){ auto refs=common::decode_content_refs(rec.payload); if(!refs.empty()) s.content_ref=refs.front(); }
        else if(rec.header.type_id==2) s.start_line=r.read_u32();
        else if(rec.header.type_id==3) s.end_line=r.read_u32();
        else if(rec.header.type_id==4) s.column_index=r.read_u32();
    }
    return s;
}

std::vector<uint8_t> encode_note_placement(const model::PageNotePlacement& placement) {
    std::vector<uint8_t> out;
    tlv::write_record(out, 1, kLayoutCacheSchemaVersion,
                      [&] { std::vector<uint8_t> p; byteorder::write_u8(p, static_cast<uint8_t>(placement.kind)); return p; }());
    tlv::write_record(out, 2, kLayoutCacheSchemaVersion,
                      [&] { std::vector<uint8_t> p; byteorder::write_string(p, placement.note_id); return p; }());
    // Field 3 added for footnote continuation support (see model/layout_cache.hpp).
    // Additive: files written before this field existed simply omit it, and
    // decode_note_placement below leaves `continuation` at its false default,
    // which is the correct reading of "this field didn't exist yet" -- no
    // migration or version bump needed (unknown/absent fields already skip
    // cleanly per this codebase's TLV convention).
    tlv::write_record(out, 3, kLayoutCacheSchemaVersion,
                      [&] { std::vector<uint8_t> p; byteorder::write_u8(p, placement.continuation ? 1 : 0); return p; }());
    // Fields 4/5 added alongside `continuation` for the same reason: the
    // [start_line,end_line) range a split chunk covers (see
    // model/layout_cache.hpp). Additive/optional exactly like field 3 --
    // absent on older files, decoding leaves both at their 0/0 "whole
    // note" sentinel default.
    tlv::write_record(out, 4, kLayoutCacheSchemaVersion,
                      [&] { std::vector<uint8_t> p; byteorder::write_u32(p, placement.start_line); return p; }());
    tlv::write_record(out, 5, kLayoutCacheSchemaVersion,
                      [&] { std::vector<uint8_t> p; byteorder::write_u32(p, placement.end_line); return p; }());
    return out;
}

model::PageNotePlacement decode_note_placement(const std::vector<uint8_t>& payload) {
    model::PageNotePlacement placement;
    for (const auto& rec : tlv::parse_records(payload)) {
        byteorder::Reader r(rec.payload);
        if (rec.header.type_id == 1) placement.kind = static_cast<model::NoteKind>(r.read_u8());
        else if (rec.header.type_id == 2) placement.note_id = r.read_string();
        else if (rec.header.type_id == 3) placement.continuation = r.read_u8() != 0;
        else if (rec.header.type_id == 4) placement.start_line = r.read_u32();
        else if (rec.header.type_id == 5) placement.end_line = r.read_u32();
    }
    return placement;
}

std::vector<uint8_t> encode_page(const model::PageGeometry& page) {
    std::vector<uint8_t> out;

    tlv::write_record(out, page_field::kPageNumber, kLayoutCacheSchemaVersion,
                       [&] { std::vector<uint8_t> p; byteorder::write_u32(p, page.page_number); return p; }());
    {
        std::vector<uint8_t> p;
        byteorder::write_u32(p, page.page_width_twips);
        byteorder::write_u32(p, page.page_height_twips);
        byteorder::write_u32(p, page.content_x_twips);
        byteorder::write_u32(p, page.content_y_twips);
        byteorder::write_u32(p, page.content_width_twips);
        byteorder::write_u32(p, page.content_height_twips);
        byteorder::write_u32(p, page.header_height_twips);
        byteorder::write_u32(p, page.footer_height_twips);
        tlv::write_record(out, page_field::kPageMetrics, kLayoutCacheSchemaVersion, p);
    }
    tlv::write_record(out, page_field::kSectionPageNumber, kLayoutCacheSchemaVersion,
                       [&] { std::vector<uint8_t> p; byteorder::write_u32(p, page.section_page_number); return p; }());

    tlv::write_record(out, page_field::kSectionId, kLayoutCacheSchemaVersion,
                       [&] { std::vector<uint8_t> p; byteorder::write_string(p, page.section_id); return p; }());

    tlv::write_record(out, page_field::kContentBlockRefs, kLayoutCacheSchemaVersion,
                       common::encode_content_refs(page.content_block_refs));

    for (const auto& slice : page.slices) {
        tlv::write_record(out, page_field::kSlice, kLayoutCacheSchemaVersion, encode_slice(slice));
    }

    for (const auto& field_id : page.field_ids) {
        std::vector<uint8_t> p;
        byteorder::write_string(p, field_id);
        tlv::write_record(out, page_field::kFieldId, kLayoutCacheSchemaVersion, p);
    }

    for (const auto& placement : page.note_placements) {
        tlv::write_record(out, page_field::kNotePlacement, kLayoutCacheSchemaVersion,
                          encode_note_placement(placement));
    }

    return out;
}

model::PageGeometry decode_page(const std::vector<uint8_t>& payload) {
    model::PageGeometry page;
    auto records = tlv::parse_records(payload);

    for (const auto& rec : records) {
        byteorder::Reader r(rec.payload);
        switch (rec.header.type_id) {
            case page_field::kPageNumber:
                page.page_number = r.read_u32();
                break;
            case page_field::kPageMetrics:
                page.page_width_twips = r.read_u32();
                page.page_height_twips = r.read_u32();
                page.content_x_twips = r.read_u32();
                page.content_y_twips = r.read_u32();
                page.content_width_twips = r.read_u32();
                page.content_height_twips = r.read_u32();
                page.header_height_twips = r.read_u32();
                page.footer_height_twips = r.read_u32();
                break;
            case page_field::kSectionPageNumber:
                page.section_page_number = r.read_u32();
                break;
            case page_field::kSectionId:
                page.section_id = r.read_string();
                break;
            case page_field::kContentBlockRefs:
                page.content_block_refs = common::decode_content_refs(rec.payload);
                break;
            case page_field::kSlice:
                page.slices.push_back(decode_slice(rec.payload));
                break;
            case page_field::kFieldId:
                page.field_ids.push_back(r.read_string());
                break;
            case page_field::kNotePlacement:
                page.note_placements.push_back(decode_note_placement(rec.payload));
                break;
            default:
                break; // unknown field: skip
        }
    }
    return page;
}

std::vector<uint8_t> encode_field_result(const std::string& field_id, const std::string& cached_result) {
    std::vector<uint8_t> p;
    byteorder::write_string(p, field_id);
    byteorder::write_string(p, cached_result);
    return p;
}

} // namespace

std::vector<uint8_t> serialize_layout_cache(const model::LayoutCache& lc) {
    std::vector<uint8_t> out;

    tlv::write_record(out, top_field::kGeneration, kLayoutCacheSchemaVersion,
                       [&] { std::vector<uint8_t> p; byteorder::write_u32(p, lc.generation); return p; }());

    for (const auto& page : lc.pages) {
        tlv::write_record(out, top_field::kPage, kLayoutCacheSchemaVersion, encode_page(page));
    }

    for (const auto& [field_id, cached_result] : lc.field_results) {
        tlv::write_record(out, top_field::kFieldResult, kLayoutCacheSchemaVersion,
                           encode_field_result(field_id, cached_result));
    }

    return out;
}

model::LayoutCache deserialize_layout_cache(const std::vector<uint8_t>& payload) {
    model::LayoutCache lc;
    auto records = tlv::parse_records(payload);

    for (const auto& rec : records) {
        byteorder::Reader r(rec.payload);
        switch (rec.header.type_id) {
            case top_field::kGeneration:
                lc.generation = r.read_u32();
                break;
            case top_field::kPage:
                lc.pages.push_back(decode_page(rec.payload));
                break;
            case top_field::kFieldResult: {
                std::string field_id = r.read_string();
                std::string cached_result = r.read_string();
                lc.field_results[field_id] = cached_result;
                break;
            }
            default:
                break; // unknown field: skip
        }
    }
    return lc;
}

} // namespace idoc::serde
