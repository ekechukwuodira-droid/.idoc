// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/serde/fields_serde.hpp"
#include "idoc/container/tlv.hpp"
#include "idoc/container/byteorder.hpp"
#include "idoc/serde/common_serde.hpp"

namespace idoc::serde {

namespace record_type {
constexpr uint32_t kField = 1; // only repeated record type at the block's top level
} // namespace record_type

namespace anchor_field {
constexpr uint32_t kX = 1;
constexpr uint32_t kY = 2;
} // namespace anchor_field

namespace format_field {
constexpr uint32_t kKind = 1;
constexpr uint32_t kWidth = 2;
} // namespace format_field

namespace payload_field {
// Fields nested within a PageNumberFieldPayload record's payload.
constexpr uint32_t kPosition = 1;
constexpr uint32_t kAnchor = 2;
constexpr uint32_t kFormat = 3;
constexpr uint32_t kIncludeTotalPages = 4;
constexpr uint32_t kIncludeChapterNumber = 5;
constexpr uint32_t kIncludeSectionNumber = 6;
constexpr uint32_t kRestartRule = 7;
constexpr uint32_t kDifferentFirstPage = 8;
constexpr uint32_t kDifferentOddEven = 9;
constexpr uint32_t kPrefix = 10;
constexpr uint32_t kSuffix = 11;
constexpr uint32_t kPattern = 12;
constexpr uint32_t kNumberStyle = 13;
} // namespace payload_field

namespace sequence_payload_field {
constexpr uint32_t kSequenceName = 1;
constexpr uint32_t kDisplayLabel = 2;
constexpr uint32_t kFormat = 3;
constexpr uint32_t kRestartRule = 4;
constexpr uint32_t kPrefix = 5;
constexpr uint32_t kSuffix = 6;
} // namespace sequence_payload_field

namespace xref_payload_field {
constexpr uint32_t kTargetKind = 1;
constexpr uint32_t kTargetId = 2;
constexpr uint32_t kInsertAs = 3;
constexpr uint32_t kInsertAsHyperlink = 4;
} // namespace xref_payload_field

namespace toc_payload_field {
constexpr uint32_t kMinLevel = 1;
constexpr uint32_t kMaxLevel = 2;
constexpr uint32_t kIncludePageNumbers = 3;
constexpr uint32_t kRightAlignPageNumbers = 4;
constexpr uint32_t kUseHyperlinks = 5;
constexpr uint32_t kEntry = 6; // repeated
} // namespace toc_payload_field

namespace toc_entry_field {
constexpr uint32_t kText = 1;
constexpr uint32_t kLevel = 2;
constexpr uint32_t kPageNumber = 3;
constexpr uint32_t kTargetParagraphId = 4;
} // namespace toc_entry_field

namespace field_field {
constexpr uint32_t kFieldId = 1;
constexpr uint32_t kType = 2;
constexpr uint32_t kPageNumberPayload = 3;
constexpr uint32_t kOtherPayloadRaw = 4;
constexpr uint32_t kCachedResult = 5;
constexpr uint32_t kCachedAt = 6;
constexpr uint32_t kLocked = 7;
constexpr uint32_t kSequencePayload = 8;
constexpr uint32_t kCrossReferencePayload = 9;
constexpr uint32_t kTableOfContentsPayload = 10;
constexpr uint32_t kChapterNumberPayload = 11;
constexpr uint32_t kSectionNumberPayload = 12;
constexpr uint32_t kStyleRefPayload = 13;
constexpr uint32_t kCustomPayload = 14;
} // namespace field_field

namespace chapter_payload_field {
constexpr uint32_t kHeadingLevel = 1;
constexpr uint32_t kFormat = 2;
constexpr uint32_t kPrefix = 3;
constexpr uint32_t kSuffix = 4;
} // namespace chapter_payload_field

namespace section_number_payload_field {
constexpr uint32_t kFormat = 1;
constexpr uint32_t kPrefix = 2;
constexpr uint32_t kSuffix = 3;
} // namespace section_number_payload_field

namespace style_ref_payload_field {
constexpr uint32_t kTargetStyleId = 1;
constexpr uint32_t kSearchUpward = 2;
} // namespace style_ref_payload_field

namespace custom_payload_field {
constexpr uint32_t kName = 1;
constexpr uint32_t kValue = 2;
} // namespace custom_payload_field

namespace {

std::vector<uint8_t> encode_anchor(const model::CustomAnchor& a) {
    std::vector<uint8_t> out;
    tlv::write_record(out, anchor_field::kX, kFieldsSchemaVersion,
                       [&] { std::vector<uint8_t> p; byteorder::write_u32(p, static_cast<uint32_t>(a.x)); return p; }());
    tlv::write_record(out, anchor_field::kY, kFieldsSchemaVersion,
                       [&] { std::vector<uint8_t> p; byteorder::write_u32(p, static_cast<uint32_t>(a.y)); return p; }());
    return out;
}

model::CustomAnchor decode_anchor(const std::vector<uint8_t>& payload) {
    model::CustomAnchor a;
    auto records = tlv::parse_records(payload);
    for (const auto& rec : records) {
        byteorder::Reader r(rec.payload);
        if (rec.header.type_id == anchor_field::kX) a.x = static_cast<int32_t>(r.read_u32());
        else if (rec.header.type_id == anchor_field::kY) a.y = static_cast<int32_t>(r.read_u32());
        // unknown field: skip
    }
    return a;
}

std::vector<uint8_t> encode_format(const model::PageNumberFormat& f) {
    std::vector<uint8_t> out;
    tlv::write_record(out, format_field::kKind, kFieldsSchemaVersion,
                       std::vector<uint8_t>{static_cast<uint8_t>(f.kind)});
    if (f.width.has_value()) {
        std::vector<uint8_t> p;
        byteorder::write_u32(p, *f.width);
        tlv::write_record(out, format_field::kWidth, kFieldsSchemaVersion, p);
    }
    return out;
}

model::PageNumberFormat decode_format(const std::vector<uint8_t>& payload) {
    model::PageNumberFormat f;
    auto records = tlv::parse_records(payload);
    for (const auto& rec : records) {
        byteorder::Reader r(rec.payload);
        if (rec.header.type_id == format_field::kKind) {
            f.kind = static_cast<model::PageNumberFormat::Kind>(r.read_u8());
        } else if (rec.header.type_id == format_field::kWidth) {
            f.width = r.read_u32();
        }
        // unknown field: skip
    }
    return f;
}

std::vector<uint8_t> encode_page_number_payload(const model::PageNumberFieldPayload& p) {
    std::vector<uint8_t> out;

    tlv::write_record(out, payload_field::kPosition, kFieldsSchemaVersion,
                       std::vector<uint8_t>{static_cast<uint8_t>(p.position)});
    if (p.anchor.has_value()) {
        tlv::write_record(out, payload_field::kAnchor, kFieldsSchemaVersion, encode_anchor(*p.anchor));
    }
    tlv::write_record(out, payload_field::kFormat, kFieldsSchemaVersion, encode_format(p.format));
    tlv::write_record(out, payload_field::kIncludeTotalPages, kFieldsSchemaVersion,
                       std::vector<uint8_t>{static_cast<uint8_t>(p.include_total_pages ? 1 : 0)});
    tlv::write_record(out, payload_field::kIncludeChapterNumber, kFieldsSchemaVersion,
                       std::vector<uint8_t>{static_cast<uint8_t>(p.include_chapter_number ? 1 : 0)});
    tlv::write_record(out, payload_field::kIncludeSectionNumber, kFieldsSchemaVersion,
                       std::vector<uint8_t>{static_cast<uint8_t>(p.include_section_number ? 1 : 0)});
    tlv::write_record(out, payload_field::kRestartRule, kFieldsSchemaVersion,
                       common::encode_restart_rule(p.restart_rule));
    tlv::write_record(out, payload_field::kDifferentFirstPage, kFieldsSchemaVersion,
                       std::vector<uint8_t>{static_cast<uint8_t>(p.different_first_page ? 1 : 0)});
    tlv::write_record(out, payload_field::kDifferentOddEven, kFieldsSchemaVersion,
                       std::vector<uint8_t>{static_cast<uint8_t>(p.different_odd_even ? 1 : 0)});

    if (p.prefix.has_value()) {
        std::vector<uint8_t> pp;
        byteorder::write_string(pp, *p.prefix);
        tlv::write_record(out, payload_field::kPrefix, kFieldsSchemaVersion, pp);
    }
    if (p.suffix.has_value()) {
        std::vector<uint8_t> pp;
        byteorder::write_string(pp, *p.suffix);
        tlv::write_record(out, payload_field::kSuffix, kFieldsSchemaVersion, pp);
    }
    {
        std::vector<uint8_t> pp;
        byteorder::write_string(pp, p.pattern);
        tlv::write_record(out, payload_field::kPattern, kFieldsSchemaVersion, pp);
    }
    if (p.number_style.has_value()) {
        tlv::write_record(out, payload_field::kNumberStyle, kFieldsSchemaVersion,
                           common::encode_run_properties(*p.number_style, kFieldsSchemaVersion));
    }

    return out;
}

model::PageNumberFieldPayload decode_page_number_payload(const std::vector<uint8_t>& payload) {
    model::PageNumberFieldPayload p;
    auto records = tlv::parse_records(payload);

    for (const auto& rec : records) {
        byteorder::Reader r(rec.payload);
        switch (rec.header.type_id) {
            case payload_field::kPosition:
                p.position = static_cast<model::PageNumberPosition>(r.read_u8());
                break;
            case payload_field::kAnchor:
                p.anchor = decode_anchor(rec.payload);
                break;
            case payload_field::kFormat:
                p.format = decode_format(rec.payload);
                break;
            case payload_field::kIncludeTotalPages:
                p.include_total_pages = r.read_u8() != 0;
                break;
            case payload_field::kIncludeChapterNumber:
                p.include_chapter_number = r.read_u8() != 0;
                break;
            case payload_field::kIncludeSectionNumber:
                p.include_section_number = r.read_u8() != 0;
                break;
            case payload_field::kRestartRule:
                p.restart_rule = common::decode_restart_rule(rec.payload);
                break;
            case payload_field::kDifferentFirstPage:
                p.different_first_page = r.read_u8() != 0;
                break;
            case payload_field::kDifferentOddEven:
                p.different_odd_even = r.read_u8() != 0;
                break;
            case payload_field::kPrefix:
                p.prefix = r.read_string();
                break;
            case payload_field::kSuffix:
                p.suffix = r.read_string();
                break;
            case payload_field::kPattern:
                p.pattern = r.read_string();
                break;
            case payload_field::kNumberStyle:
                p.number_style = common::decode_run_properties(rec.payload);
                break;
            default:
                break; // unknown field: skip
        }
    }
    return p;
}

std::vector<uint8_t> encode_sequence_payload(const model::SequenceFieldPayload& p) {
    std::vector<uint8_t> out;
    {
        std::vector<uint8_t> pp; byteorder::write_string(pp, p.sequence_name);
        tlv::write_record(out, sequence_payload_field::kSequenceName, kFieldsSchemaVersion, pp);
    }
    if (p.display_label.has_value()) {
        std::vector<uint8_t> pp; byteorder::write_string(pp, *p.display_label);
        tlv::write_record(out, sequence_payload_field::kDisplayLabel, kFieldsSchemaVersion, pp);
    }
    tlv::write_record(out, sequence_payload_field::kFormat, kFieldsSchemaVersion, encode_format(p.format));
    tlv::write_record(out, sequence_payload_field::kRestartRule, kFieldsSchemaVersion,
                       common::encode_restart_rule(p.restart_rule));
    if (p.prefix.has_value()) {
        std::vector<uint8_t> pp; byteorder::write_string(pp, *p.prefix);
        tlv::write_record(out, sequence_payload_field::kPrefix, kFieldsSchemaVersion, pp);
    }
    if (p.suffix.has_value()) {
        std::vector<uint8_t> pp; byteorder::write_string(pp, *p.suffix);
        tlv::write_record(out, sequence_payload_field::kSuffix, kFieldsSchemaVersion, pp);
    }
    return out;
}

model::SequenceFieldPayload decode_sequence_payload(const std::vector<uint8_t>& payload) {
    model::SequenceFieldPayload p;
    for (const auto& rec : tlv::parse_records(payload)) {
        byteorder::Reader r(rec.payload);
        switch (rec.header.type_id) {
            case sequence_payload_field::kSequenceName: p.sequence_name = r.read_string(); break;
            case sequence_payload_field::kDisplayLabel: p.display_label = r.read_string(); break;
            case sequence_payload_field::kFormat: p.format = decode_format(rec.payload); break;
            case sequence_payload_field::kRestartRule: p.restart_rule = common::decode_restart_rule(rec.payload); break;
            case sequence_payload_field::kPrefix: p.prefix = r.read_string(); break;
            case sequence_payload_field::kSuffix: p.suffix = r.read_string(); break;
            default: break; // unknown field: skip
        }
    }
    return p;
}

std::vector<uint8_t> encode_xref_payload(const model::CrossReferenceFieldPayload& p) {
    std::vector<uint8_t> out;
    tlv::write_record(out, xref_payload_field::kTargetKind, kFieldsSchemaVersion,
                       std::vector<uint8_t>{static_cast<uint8_t>(p.target_kind)});
    {
        std::vector<uint8_t> pp; byteorder::write_string(pp, p.target_id);
        tlv::write_record(out, xref_payload_field::kTargetId, kFieldsSchemaVersion, pp);
    }
    tlv::write_record(out, xref_payload_field::kInsertAs, kFieldsSchemaVersion,
                       std::vector<uint8_t>{static_cast<uint8_t>(p.insert_as)});
    tlv::write_record(out, xref_payload_field::kInsertAsHyperlink, kFieldsSchemaVersion,
                       std::vector<uint8_t>{static_cast<uint8_t>(p.insert_as_hyperlink ? 1 : 0)});
    return out;
}

model::CrossReferenceFieldPayload decode_xref_payload(const std::vector<uint8_t>& payload) {
    model::CrossReferenceFieldPayload p;
    for (const auto& rec : tlv::parse_records(payload)) {
        byteorder::Reader r(rec.payload);
        switch (rec.header.type_id) {
            case xref_payload_field::kTargetKind:
                p.target_kind = static_cast<model::CrossReferenceFieldPayload::TargetKind>(r.read_u8());
                break;
            case xref_payload_field::kTargetId: p.target_id = r.read_string(); break;
            case xref_payload_field::kInsertAs:
                p.insert_as = static_cast<model::CrossReferenceFieldPayload::InsertAs>(r.read_u8());
                break;
            case xref_payload_field::kInsertAsHyperlink: p.insert_as_hyperlink = r.read_u8() != 0; break;
            default: break; // unknown field: skip
        }
    }
    return p;
}

std::vector<uint8_t> encode_toc_entry(const model::TableOfContentsFieldPayload::Entry& e) {
    std::vector<uint8_t> out;
    { std::vector<uint8_t> p; byteorder::write_string(p, e.text); tlv::write_record(out, toc_entry_field::kText, kFieldsSchemaVersion, p); }
    tlv::write_record(out, toc_entry_field::kLevel, kFieldsSchemaVersion,
                       [&]{ std::vector<uint8_t> p; byteorder::write_u32(p, e.level); return p; }());
    tlv::write_record(out, toc_entry_field::kPageNumber, kFieldsSchemaVersion,
                       [&]{ std::vector<uint8_t> p; byteorder::write_u32(p, e.page_number); return p; }());
    { std::vector<uint8_t> p; byteorder::write_string(p, e.target_paragraph_id); tlv::write_record(out, toc_entry_field::kTargetParagraphId, kFieldsSchemaVersion, p); }
    return out;
}

model::TableOfContentsFieldPayload::Entry decode_toc_entry(const std::vector<uint8_t>& payload) {
    model::TableOfContentsFieldPayload::Entry e;
    for (const auto& rec : tlv::parse_records(payload)) {
        byteorder::Reader r(rec.payload);
        switch (rec.header.type_id) {
            case toc_entry_field::kText: e.text = r.read_string(); break;
            case toc_entry_field::kLevel: e.level = r.read_u32(); break;
            case toc_entry_field::kPageNumber: e.page_number = r.read_u32(); break;
            case toc_entry_field::kTargetParagraphId: e.target_paragraph_id = r.read_string(); break;
            default: break; // unknown field: skip
        }
    }
    return e;
}

std::vector<uint8_t> encode_toc_payload(const model::TableOfContentsFieldPayload& p) {
    std::vector<uint8_t> out;
    tlv::write_record(out, toc_payload_field::kMinLevel, kFieldsSchemaVersion,
                       [&]{ std::vector<uint8_t> b; byteorder::write_u32(b, p.min_level); return b; }());
    tlv::write_record(out, toc_payload_field::kMaxLevel, kFieldsSchemaVersion,
                       [&]{ std::vector<uint8_t> b; byteorder::write_u32(b, p.max_level); return b; }());
    tlv::write_record(out, toc_payload_field::kIncludePageNumbers, kFieldsSchemaVersion,
                       std::vector<uint8_t>{static_cast<uint8_t>(p.include_page_numbers ? 1 : 0)});
    tlv::write_record(out, toc_payload_field::kRightAlignPageNumbers, kFieldsSchemaVersion,
                       std::vector<uint8_t>{static_cast<uint8_t>(p.right_align_page_numbers ? 1 : 0)});
    tlv::write_record(out, toc_payload_field::kUseHyperlinks, kFieldsSchemaVersion,
                       std::vector<uint8_t>{static_cast<uint8_t>(p.use_hyperlinks ? 1 : 0)});
    for (const auto& entry : p.cached_entries)
        tlv::write_record(out, toc_payload_field::kEntry, kFieldsSchemaVersion, encode_toc_entry(entry));
    return out;
}

model::TableOfContentsFieldPayload decode_toc_payload(const std::vector<uint8_t>& payload) {
    model::TableOfContentsFieldPayload p;
    for (const auto& rec : tlv::parse_records(payload)) {
        byteorder::Reader r(rec.payload);
        switch (rec.header.type_id) {
            case toc_payload_field::kMinLevel: p.min_level = r.read_u32(); break;
            case toc_payload_field::kMaxLevel: p.max_level = r.read_u32(); break;
            case toc_payload_field::kIncludePageNumbers: p.include_page_numbers = r.read_u8() != 0; break;
            case toc_payload_field::kRightAlignPageNumbers: p.right_align_page_numbers = r.read_u8() != 0; break;
            case toc_payload_field::kUseHyperlinks: p.use_hyperlinks = r.read_u8() != 0; break;
            case toc_payload_field::kEntry: p.cached_entries.push_back(decode_toc_entry(rec.payload)); break;
            default: break; // unknown field: skip
        }
    }
    return p;
}

std::vector<uint8_t> encode_chapter_number_payload(const model::ChapterNumberFieldPayload& p) {
    std::vector<uint8_t> out;
    tlv::write_record(out, chapter_payload_field::kHeadingLevel, kFieldsSchemaVersion,
                       [&]{ std::vector<uint8_t> b; byteorder::write_u32(b, p.heading_level); return b; }());
    tlv::write_record(out, chapter_payload_field::kFormat, kFieldsSchemaVersion, encode_format(p.format));
    if (p.prefix.has_value()) {
        std::vector<uint8_t> b; byteorder::write_string(b, *p.prefix);
        tlv::write_record(out, chapter_payload_field::kPrefix, kFieldsSchemaVersion, b);
    }
    if (p.suffix.has_value()) {
        std::vector<uint8_t> b; byteorder::write_string(b, *p.suffix);
        tlv::write_record(out, chapter_payload_field::kSuffix, kFieldsSchemaVersion, b);
    }
    return out;
}

model::ChapterNumberFieldPayload decode_chapter_number_payload(const std::vector<uint8_t>& payload) {
    model::ChapterNumberFieldPayload p;
    for (const auto& rec : tlv::parse_records(payload)) {
        byteorder::Reader r(rec.payload);
        switch (rec.header.type_id) {
            case chapter_payload_field::kHeadingLevel: p.heading_level = r.read_u32(); break;
            case chapter_payload_field::kFormat: p.format = decode_format(rec.payload); break;
            case chapter_payload_field::kPrefix: p.prefix = r.read_string(); break;
            case chapter_payload_field::kSuffix: p.suffix = r.read_string(); break;
            default: break; // unknown field: skip
        }
    }
    return p;
}

std::vector<uint8_t> encode_section_number_payload(const model::SectionNumberFieldPayload& p) {
    std::vector<uint8_t> out;
    tlv::write_record(out, section_number_payload_field::kFormat, kFieldsSchemaVersion, encode_format(p.format));
    if (p.prefix.has_value()) {
        std::vector<uint8_t> b; byteorder::write_string(b, *p.prefix);
        tlv::write_record(out, section_number_payload_field::kPrefix, kFieldsSchemaVersion, b);
    }
    if (p.suffix.has_value()) {
        std::vector<uint8_t> b; byteorder::write_string(b, *p.suffix);
        tlv::write_record(out, section_number_payload_field::kSuffix, kFieldsSchemaVersion, b);
    }
    return out;
}

model::SectionNumberFieldPayload decode_section_number_payload(const std::vector<uint8_t>& payload) {
    model::SectionNumberFieldPayload p;
    for (const auto& rec : tlv::parse_records(payload)) {
        byteorder::Reader r(rec.payload);
        switch (rec.header.type_id) {
            case section_number_payload_field::kFormat: p.format = decode_format(rec.payload); break;
            case section_number_payload_field::kPrefix: p.prefix = r.read_string(); break;
            case section_number_payload_field::kSuffix: p.suffix = r.read_string(); break;
            default: break; // unknown field: skip
        }
    }
    return p;
}

std::vector<uint8_t> encode_style_ref_payload(const model::StyleRefFieldPayload& p) {
    std::vector<uint8_t> out;
    { std::vector<uint8_t> b; byteorder::write_string(b, p.target_style_id); tlv::write_record(out, style_ref_payload_field::kTargetStyleId, kFieldsSchemaVersion, b); }
    tlv::write_record(out, style_ref_payload_field::kSearchUpward, kFieldsSchemaVersion,
                       std::vector<uint8_t>{static_cast<uint8_t>(p.search_upward ? 1 : 0)});
    return out;
}

model::StyleRefFieldPayload decode_style_ref_payload(const std::vector<uint8_t>& payload) {
    model::StyleRefFieldPayload p;
    for (const auto& rec : tlv::parse_records(payload)) {
        byteorder::Reader r(rec.payload);
        switch (rec.header.type_id) {
            case style_ref_payload_field::kTargetStyleId: p.target_style_id = r.read_string(); break;
            case style_ref_payload_field::kSearchUpward: p.search_upward = r.read_u8() != 0; break;
            default: break; // unknown field: skip
        }
    }
    return p;
}

std::vector<uint8_t> encode_custom_payload(const model::CustomFieldPayload& p) {
    std::vector<uint8_t> out;
    { std::vector<uint8_t> b; byteorder::write_string(b, p.name); tlv::write_record(out, custom_payload_field::kName, kFieldsSchemaVersion, b); }
    { std::vector<uint8_t> b; byteorder::write_string(b, p.value); tlv::write_record(out, custom_payload_field::kValue, kFieldsSchemaVersion, b); }
    return out;
}

model::CustomFieldPayload decode_custom_payload(const std::vector<uint8_t>& payload) {
    model::CustomFieldPayload p;
    for (const auto& rec : tlv::parse_records(payload)) {
        byteorder::Reader r(rec.payload);
        switch (rec.header.type_id) {
            case custom_payload_field::kName: p.name = r.read_string(); break;
            case custom_payload_field::kValue: p.value = r.read_string(); break;
            default: break; // unknown field: skip
        }
    }
    return p;
}

std::vector<uint8_t> encode_field(const model::Field& field) {
    std::vector<uint8_t> out;

    {
        std::vector<uint8_t> p;
        byteorder::write_string(p, field.field_id);
        tlv::write_record(out, field_field::kFieldId, kFieldsSchemaVersion, p);
    }
    tlv::write_record(out, field_field::kType, kFieldsSchemaVersion,
                       std::vector<uint8_t>{static_cast<uint8_t>(field.type)});

    if (field.page_number_payload.has_value()) {
        tlv::write_record(out, field_field::kPageNumberPayload, kFieldsSchemaVersion,
                           encode_page_number_payload(*field.page_number_payload));
    }
    if (field.sequence_payload.has_value()) {
        tlv::write_record(out, field_field::kSequencePayload, kFieldsSchemaVersion,
                           encode_sequence_payload(*field.sequence_payload));
    }
    if (field.cross_reference_payload.has_value()) {
        tlv::write_record(out, field_field::kCrossReferencePayload, kFieldsSchemaVersion,
                           encode_xref_payload(*field.cross_reference_payload));
    }
    if (field.table_of_contents_payload.has_value()) {
        tlv::write_record(out, field_field::kTableOfContentsPayload, kFieldsSchemaVersion,
                           encode_toc_payload(*field.table_of_contents_payload));
    }
    if (field.chapter_number_payload.has_value()) {
        tlv::write_record(out, field_field::kChapterNumberPayload, kFieldsSchemaVersion,
                           encode_chapter_number_payload(*field.chapter_number_payload));
    }
    if (field.section_number_payload.has_value()) {
        tlv::write_record(out, field_field::kSectionNumberPayload, kFieldsSchemaVersion,
                           encode_section_number_payload(*field.section_number_payload));
    }
    if (field.style_ref_payload.has_value()) {
        tlv::write_record(out, field_field::kStyleRefPayload, kFieldsSchemaVersion,
                           encode_style_ref_payload(*field.style_ref_payload));
    }
    if (field.custom_payload.has_value()) {
        tlv::write_record(out, field_field::kCustomPayload, kFieldsSchemaVersion,
                           encode_custom_payload(*field.custom_payload));
    }
    if (field.other_payload_raw.has_value()) {
        tlv::write_record(out, field_field::kOtherPayloadRaw, kFieldsSchemaVersion, *field.other_payload_raw);
    }

    {
        std::vector<uint8_t> p;
        byteorder::write_string(p, field.cached_result);
        tlv::write_record(out, field_field::kCachedResult, kFieldsSchemaVersion, p);
    }
    {
        std::vector<uint8_t> p;
        byteorder::write_string(p, field.cached_at);
        tlv::write_record(out, field_field::kCachedAt, kFieldsSchemaVersion, p);
    }
    tlv::write_record(out, field_field::kLocked, kFieldsSchemaVersion,
                       std::vector<uint8_t>{static_cast<uint8_t>(field.locked ? 1 : 0)});

    return out;
}

model::Field decode_field(const std::vector<uint8_t>& payload) {
    model::Field field;
    auto records = tlv::parse_records(payload);

    for (const auto& rec : records) {
        byteorder::Reader r(rec.payload);
        switch (rec.header.type_id) {
            case field_field::kFieldId:
                field.field_id = r.read_string();
                break;
            case field_field::kType:
                field.type = static_cast<model::FieldType>(r.read_u8());
                break;
            case field_field::kPageNumberPayload:
                field.page_number_payload = decode_page_number_payload(rec.payload);
                break;
            case field_field::kSequencePayload:
                field.sequence_payload = decode_sequence_payload(rec.payload);
                break;
            case field_field::kCrossReferencePayload:
                field.cross_reference_payload = decode_xref_payload(rec.payload);
                break;
            case field_field::kTableOfContentsPayload:
                field.table_of_contents_payload = decode_toc_payload(rec.payload);
                break;
            case field_field::kChapterNumberPayload:
                field.chapter_number_payload = decode_chapter_number_payload(rec.payload);
                break;
            case field_field::kSectionNumberPayload:
                field.section_number_payload = decode_section_number_payload(rec.payload);
                break;
            case field_field::kStyleRefPayload:
                field.style_ref_payload = decode_style_ref_payload(rec.payload);
                break;
            case field_field::kCustomPayload:
                field.custom_payload = decode_custom_payload(rec.payload);
                break;
            case field_field::kOtherPayloadRaw:
                field.other_payload_raw = rec.payload;
                break;
            case field_field::kCachedResult:
                field.cached_result = r.read_string();
                break;
            case field_field::kCachedAt:
                field.cached_at = r.read_string();
                break;
            case field_field::kLocked:
                field.locked = r.read_u8() != 0;
                break;
            default:
                break; // unknown field: skip
        }
    }
    return field;
}

} // namespace

std::vector<uint8_t> serialize_fields(const model::Fields& fields) {
    std::vector<uint8_t> out;
    for (const auto& f : fields.fields) {
        tlv::write_record(out, record_type::kField, kFieldsSchemaVersion, encode_field(f));
    }
    return out;
}

model::Fields deserialize_fields(const std::vector<uint8_t>& payload) {
    model::Fields fields;
    auto records = tlv::parse_records(payload);
    for (const auto& rec : records) {
        if (rec.header.type_id != record_type::kField) continue; // unknown top-level record: skip
        fields.fields.push_back(decode_field(rec.payload));
    }
    return fields;
}

} // namespace idoc::serde
