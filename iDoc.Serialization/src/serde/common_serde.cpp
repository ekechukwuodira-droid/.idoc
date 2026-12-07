// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/serde/common_serde.hpp"
#include "idoc/container/byteorder.hpp"
#include "idoc/container/tlv.hpp"

#include <limits>
#include <stdexcept>

namespace idoc::serde::common {

namespace run_props_field {
// Fields nested within a RunProperties record's payload.
constexpr uint32_t kStyleId = 1;
constexpr uint32_t kFont = 2;
constexpr uint32_t kSizePt = 3;
constexpr uint32_t kBold = 4;
constexpr uint32_t kItalic = 5;
constexpr uint32_t kUnderline = 6;
constexpr uint32_t kStrikethrough = 7;
constexpr uint32_t kVerticalAlign = 8;
constexpr uint32_t kColor = 9;
constexpr uint32_t kHighlight = 10;
constexpr uint32_t kCharacterSpacingPt = 11;
constexpr uint32_t kSmallCaps = 12;
constexpr uint32_t kAllCaps = 13;
} // namespace run_props_field

namespace para_props_field {
// Fields nested within a ParagraphProperties record's payload.
constexpr uint32_t kAlignment = 1;
constexpr uint32_t kIndent = 2;
constexpr uint32_t kSpacing = 3;
constexpr uint32_t kKeepWithNext = 4;
constexpr uint32_t kKeepLinesTogether = 5;
constexpr uint32_t kPageBreakBefore = 6;
constexpr uint32_t kWidowLines = 13;
constexpr uint32_t kOrphanLines = 14;
constexpr uint32_t kBordersRaw = 7;   // reserved, see model/paragraph.hpp
constexpr uint32_t kShadingRaw = 8;   // reserved
constexpr uint32_t kTabStopsRaw = 9;  // legacy
constexpr uint32_t kBorders = 10;
constexpr uint32_t kShading = 11;
constexpr uint32_t kTabStops = 12;
} // namespace para_props_field

std::vector<uint8_t> encode_color(const model::Color& c) {
    std::vector<uint8_t> out;
    byteorder::write_u8(out, c.r);
    byteorder::write_u8(out, c.g);
    byteorder::write_u8(out, c.b);
    byteorder::write_u8(out, c.a);
    return out;
}

model::Color decode_color(const std::vector<uint8_t>& payload) {
    if (payload.size() != 4) throw std::out_of_range("serde::decode_color: expected 4 bytes");
    byteorder::Reader r(payload);
    model::Color c;
    c.r = r.read_u8();
    c.g = r.read_u8();
    c.b = r.read_u8();
    c.a = r.read_u8();
    return c;
}

std::vector<uint8_t> encode_font_ref(const model::FontRef& f) {
    std::vector<uint8_t> out;
    byteorder::write_string(out, f.family);
    byteorder::write_u8(out, f.fallback.has_value() ? 1 : 0);
    if (f.fallback.has_value()) byteorder::write_string(out, *f.fallback);
    return out;
}

model::FontRef decode_font_ref(const std::vector<uint8_t>& payload) {
    byteorder::Reader r(payload);
    model::FontRef f;
    f.family = r.read_string();
    if (r.read_u8() != 0) f.fallback = r.read_string();
    if (!r.at_end()) throw std::runtime_error("serde::decode_font_ref: trailing bytes");
    return f;
}

std::vector<uint8_t> encode_indent(const model::Indent& i) {
    std::vector<uint8_t> out;
    byteorder::write_u32(out, static_cast<uint32_t>(i.left));
    byteorder::write_u32(out, static_cast<uint32_t>(i.right));
    byteorder::write_u32(out, static_cast<uint32_t>(i.first_line));
    byteorder::write_u32(out, static_cast<uint32_t>(i.hanging));
    return out;
}

model::Indent decode_indent(const std::vector<uint8_t>& payload) {
    if (payload.size() != 16) throw std::out_of_range("serde::decode_indent: expected 16 bytes");
    byteorder::Reader r(payload);
    model::Indent i;
    i.left = static_cast<int32_t>(r.read_u32());
    i.right = static_cast<int32_t>(r.read_u32());
    i.first_line = static_cast<int32_t>(r.read_u32());
    i.hanging = static_cast<int32_t>(r.read_u32());
    return i;
}

std::vector<uint8_t> encode_size2d(const model::Size2D& s) {
    std::vector<uint8_t> out;
    byteorder::write_u32(out, s.width);
    byteorder::write_u32(out, s.height);
    return out;
}

model::Size2D decode_size2d(const std::vector<uint8_t>& payload) {
    if (payload.size() != 8) throw std::out_of_range("serde::decode_size2d: expected 8 bytes");
    byteorder::Reader r(payload);
    model::Size2D s;
    s.width = r.read_u32();
    s.height = r.read_u32();
    return s;
}

std::vector<uint8_t> encode_spacing(const model::Spacing& s) {
    std::vector<uint8_t> out;
    byteorder::write_u32(out, s.before);
    byteorder::write_u32(out, s.after);
    byteorder::write_u32(out, static_cast<uint32_t>(s.line));
    byteorder::write_u8(out, static_cast<uint8_t>(s.line_rule));
    return out;
}

model::Spacing decode_spacing(const std::vector<uint8_t>& payload) {
    if (payload.size() != 13) throw std::out_of_range("serde::decode_spacing: expected 13 bytes");
    byteorder::Reader r(payload);
    model::Spacing s;
    s.before = r.read_u32();
    s.after = r.read_u32();
    s.line = static_cast<int32_t>(r.read_u32());
    s.line_rule = static_cast<model::LineRule>(r.read_u8());
    return s;
}


namespace formatting_field {
constexpr uint32_t kTop = 1;
constexpr uint32_t kBottom = 2;
constexpr uint32_t kLeft = 3;
constexpr uint32_t kRight = 4;
constexpr uint32_t kInsideHorizontal = 5;
constexpr uint32_t kInsideVertical = 6;
constexpr uint32_t kBorderStyle = 1;
constexpr uint32_t kBorderWidth = 2;
constexpr uint32_t kBorderSpace = 3;
constexpr uint32_t kBorderColor = 4;
constexpr uint32_t kShadingFill = 1;
constexpr uint32_t kShadingPatternColor = 2;
constexpr uint32_t kShadingPattern = 3;
}

std::vector<uint8_t> encode_border_line(const model::BorderLine& b) {
    std::vector<uint8_t> out;
    byteorder::write_u8(out, static_cast<uint8_t>(b.style));
    byteorder::write_u32(out, b.width_twips);
    byteorder::write_u32(out, b.space_twips);
    auto c = encode_color(b.color); out.insert(out.end(), c.begin(), c.end());
    return out;
}
model::BorderLine decode_border_line(const std::vector<uint8_t>& payload) {
    if (payload.size() != 13) throw std::out_of_range("serde::decode_border_line: expected 13 bytes");
    byteorder::Reader r(payload); model::BorderLine b;
    b.style = static_cast<model::BorderStyle>(r.read_u8());
    b.width_twips = r.read_u32(); b.space_twips = r.read_u32();
    b.color = model::Color{r.read_u8(),r.read_u8(),r.read_u8(),r.read_u8()};
    return b;
}

std::vector<uint8_t> encode_border_set(const model::BorderSet& b) {
    std::vector<uint8_t> out;
    auto put=[&](uint32_t id,const model::BorderLine& line){tlv::write_record(out,id,1,encode_border_line(line));};
    put(formatting_field::kTop,b.top); put(formatting_field::kBottom,b.bottom); put(formatting_field::kLeft,b.left);
    put(formatting_field::kRight,b.right); put(formatting_field::kInsideHorizontal,b.inside_horizontal); put(formatting_field::kInsideVertical,b.inside_vertical);
    return out;
}
model::BorderSet decode_border_set(const std::vector<uint8_t>& payload) {
    model::BorderSet b;
    for(const auto& rec:tlv::parse_records(payload)){
        switch(rec.header.type_id){
            case formatting_field::kTop:b.top=decode_border_line(rec.payload);break;
            case formatting_field::kBottom:b.bottom=decode_border_line(rec.payload);break;
            case formatting_field::kLeft:b.left=decode_border_line(rec.payload);break;
            case formatting_field::kRight:b.right=decode_border_line(rec.payload);break;
            case formatting_field::kInsideHorizontal:b.inside_horizontal=decode_border_line(rec.payload);break;
            case formatting_field::kInsideVertical:b.inside_vertical=decode_border_line(rec.payload);break;
            default:break;
        }
    } return b;
}
std::vector<uint8_t> encode_shading(const model::Shading& s){
    std::vector<uint8_t> out;
    tlv::write_record(out,formatting_field::kShadingFill,1,encode_color(s.fill));
    tlv::write_record(out,formatting_field::kShadingPatternColor,1,encode_color(s.pattern_color));
    tlv::write_record(out,formatting_field::kShadingPattern,1,std::vector<uint8_t>{static_cast<uint8_t>(s.pattern)});
    return out;
}
model::Shading decode_shading(const std::vector<uint8_t>& payload){
    model::Shading s; for(const auto& rec:tlv::parse_records(payload)){byteorder::Reader r(rec.payload);switch(rec.header.type_id){
        case formatting_field::kShadingFill:s.fill=decode_color(rec.payload);break;
        case formatting_field::kShadingPatternColor:s.pattern_color=decode_color(rec.payload);break;
        case formatting_field::kShadingPattern:s.pattern=static_cast<model::ShadingPattern>(r.read_u8());break; default:break;}} return s;
}
std::vector<uint8_t> encode_tab_stops(const std::vector<model::TabStop>& stops){
    if (stops.size() > static_cast<size_t>(std::numeric_limits<uint32_t>::max()))
        throw std::length_error("serde::encode_tab_stops: too many tab stops");
    std::vector<uint8_t> out; byteorder::write_u32(out,static_cast<uint32_t>(stops.size()));
    for(const auto& t:stops){byteorder::write_u32(out,static_cast<uint32_t>(t.position_twips));byteorder::write_u8(out,static_cast<uint8_t>(t.alignment));byteorder::write_u8(out,static_cast<uint8_t>(t.leader));} return out;
}
std::vector<model::TabStop> decode_tab_stops(const std::vector<uint8_t>& payload){
    byteorder::Reader r(payload); std::vector<model::TabStop> out; const uint32_t n=r.read_u32();
    if (n > r.remaining() / 6) throw std::out_of_range("serde::decode_tab_stops: impossible item count");
    out.reserve(n);
    for(uint32_t i=0;i<n;++i){model::TabStop t;t.position_twips=static_cast<int32_t>(r.read_u32());t.alignment=static_cast<model::TabAlignment>(r.read_u8());t.leader=static_cast<model::TabLeader>(r.read_u8());out.push_back(t);} return out;
}

std::vector<uint8_t> encode_run_properties(const model::RunProperties& rp, uint16_t schema_version) {
    std::vector<uint8_t> out;

    if (rp.style_id.has_value()) {
        std::vector<uint8_t> p;
        byteorder::write_string(p, *rp.style_id);
        tlv::write_record(out, run_props_field::kStyleId, schema_version, p);
    }
    if (rp.font.has_value()) {
        tlv::write_record(out, run_props_field::kFont, schema_version, encode_font_ref(*rp.font));
    }
    if (rp.size_pt.has_value()) {
        std::vector<uint8_t> p;
        byteorder::write_f32(p, *rp.size_pt);
        tlv::write_record(out, run_props_field::kSizePt, schema_version, p);
    }
    if (rp.bold.has_value()) {
        tlv::write_record(out, run_props_field::kBold, schema_version,
                           std::vector<uint8_t>{static_cast<uint8_t>(*rp.bold ? 1 : 0)});
    }
    if (rp.italic.has_value()) {
        tlv::write_record(out, run_props_field::kItalic, schema_version,
                           std::vector<uint8_t>{static_cast<uint8_t>(*rp.italic ? 1 : 0)});
    }
    if (rp.underline.has_value()) {
        tlv::write_record(out, run_props_field::kUnderline, schema_version,
                           std::vector<uint8_t>{*rp.underline});
    }
    if (rp.strikethrough.has_value()) {
        tlv::write_record(out, run_props_field::kStrikethrough, schema_version,
                           std::vector<uint8_t>{static_cast<uint8_t>(*rp.strikethrough ? 1 : 0)});
    }
    if (rp.vertical_align.has_value()) {
        tlv::write_record(out, run_props_field::kVerticalAlign, schema_version,
                           std::vector<uint8_t>{static_cast<uint8_t>(*rp.vertical_align)});
    }
    if (rp.color.has_value()) {
        tlv::write_record(out, run_props_field::kColor, schema_version, encode_color(*rp.color));
    }
    if (rp.highlight.has_value()) {
        tlv::write_record(out, run_props_field::kHighlight, schema_version, encode_color(*rp.highlight));
    }
    if (rp.character_spacing_pt.has_value()) {
        std::vector<uint8_t> p;
        byteorder::write_f32(p, *rp.character_spacing_pt);
        tlv::write_record(out, run_props_field::kCharacterSpacingPt, schema_version, p);
    }
    if (rp.small_caps.has_value()) {
        tlv::write_record(out, run_props_field::kSmallCaps, schema_version,
                           std::vector<uint8_t>{static_cast<uint8_t>(*rp.small_caps ? 1 : 0)});
    }
    if (rp.all_caps.has_value()) {
        tlv::write_record(out, run_props_field::kAllCaps, schema_version,
                           std::vector<uint8_t>{static_cast<uint8_t>(*rp.all_caps ? 1 : 0)});
    }

    return out;
}

model::RunProperties decode_run_properties(const std::vector<uint8_t>& payload) {
    model::RunProperties rp;
    auto records = tlv::parse_records(payload);

    for (const auto& rec : records) {
        byteorder::Reader r(rec.payload);
        switch (rec.header.type_id) {
            case run_props_field::kStyleId:
                rp.style_id = r.read_string();
                break;
            case run_props_field::kFont:
                rp.font = decode_font_ref(rec.payload);
                break;
            case run_props_field::kSizePt:
                rp.size_pt = r.read_f32();
                break;
            case run_props_field::kBold:
                rp.bold = r.read_u8() != 0;
                break;
            case run_props_field::kItalic:
                rp.italic = r.read_u8() != 0;
                break;
            case run_props_field::kUnderline:
                rp.underline = r.read_u8();
                break;
            case run_props_field::kStrikethrough:
                rp.strikethrough = r.read_u8() != 0;
                break;
            case run_props_field::kVerticalAlign:
                rp.vertical_align = static_cast<model::TextVerticalAlign>(r.read_u8());
                break;
            case run_props_field::kColor:
                rp.color = decode_color(rec.payload);
                break;
            case run_props_field::kHighlight:
                rp.highlight = decode_color(rec.payload);
                break;
            case run_props_field::kCharacterSpacingPt:
                rp.character_spacing_pt = r.read_f32();
                break;
            case run_props_field::kSmallCaps:
                rp.small_caps = r.read_u8() != 0;
                break;
            case run_props_field::kAllCaps:
                rp.all_caps = r.read_u8() != 0;
                break;
            default:
                break; // unknown field: skip
        }
    }

    return rp;
}

std::vector<uint8_t> encode_restart_rule(const model::RestartRule& rr) {
    std::vector<uint8_t> out;
    byteorder::write_u8(out, static_cast<uint8_t>(rr.kind));
    byteorder::write_u8(out, rr.level_index.has_value() ? 1 : 0);
    if (rr.level_index.has_value()) byteorder::write_u32(out, static_cast<uint32_t>(*rr.level_index));
    return out;
}

model::RestartRule decode_restart_rule(const std::vector<uint8_t>& payload) {
    if (payload.size() != 2 && payload.size() != 6)
        throw std::out_of_range("serde::decode_restart_rule: invalid payload size");
    byteorder::Reader r(payload);
    model::RestartRule rr;
    rr.kind = static_cast<model::RestartRule::Kind>(r.read_u8());
    if (r.read_u8() != 0) rr.level_index = static_cast<int32_t>(r.read_u32());
    if (!r.at_end()) throw std::runtime_error("serde::decode_restart_rule: trailing bytes");
    return rr;
}

namespace {
constexpr uint32_t kContentRefRecordType = 1; // fixed record type_id within a content-ref list payload
} // namespace

std::vector<uint8_t> encode_content_ref(const model::ContentRef& ref) {
    std::vector<uint8_t> out;
    byteorder::write_u8(out, static_cast<uint8_t>(ref.type));
    byteorder::write_string(out, ref.content_id);
    return out;
}

model::ContentRef decode_content_ref(const std::vector<uint8_t>& payload) {
    byteorder::Reader r(payload);
    model::ContentRef ref;
    ref.type = static_cast<model::ContentType>(r.read_u8());
    ref.content_id = r.read_string();
    if (!r.at_end()) throw std::runtime_error("serde::decode_content_ref: trailing bytes");
    return ref;
}

std::vector<uint8_t> encode_content_refs(const std::vector<model::ContentRef>& refs) {
    std::vector<uint8_t> out;
    for (const auto& ref : refs) {
        tlv::write_record(out, kContentRefRecordType, 1, encode_content_ref(ref));
    }
    return out;
}

std::vector<model::ContentRef> decode_content_refs(const std::vector<uint8_t>& payload) {
    std::vector<model::ContentRef> refs;
    auto records = tlv::parse_records(payload);
    for (const auto& rec : records) {
        if (rec.header.type_id != kContentRefRecordType) continue; // unknown: skip
        refs.push_back(decode_content_ref(rec.payload));
    }
    return refs;
}

std::vector<uint8_t> encode_paragraph_properties(const model::ParagraphProperties& pp, uint16_t schema_version) {
    std::vector<uint8_t> out;

    if (pp.alignment.has_value()) {
        tlv::write_record(out, para_props_field::kAlignment, schema_version,
                           std::vector<uint8_t>{static_cast<uint8_t>(*pp.alignment)});
    }
    if (pp.indent.has_value()) {
        tlv::write_record(out, para_props_field::kIndent, schema_version, encode_indent(*pp.indent));
    }
    if (pp.spacing.has_value()) {
        tlv::write_record(out, para_props_field::kSpacing, schema_version, encode_spacing(*pp.spacing));
    }
    if (pp.keep_with_next.has_value()) {
        tlv::write_record(out, para_props_field::kKeepWithNext, schema_version,
                           std::vector<uint8_t>{static_cast<uint8_t>(*pp.keep_with_next ? 1 : 0)});
    }
    if (pp.keep_lines_together.has_value()) {
        tlv::write_record(out, para_props_field::kKeepLinesTogether, schema_version,
                           std::vector<uint8_t>{static_cast<uint8_t>(*pp.keep_lines_together ? 1 : 0)});
    }
    if (pp.page_break_before.has_value()) {
        tlv::write_record(out, para_props_field::kPageBreakBefore, schema_version,
                           std::vector<uint8_t>{static_cast<uint8_t>(*pp.page_break_before ? 1 : 0)});
    }
    if (pp.widow_lines.has_value()) {
        std::vector<uint8_t> v; byteorder::write_u32(v, *pp.widow_lines);
        tlv::write_record(out, para_props_field::kWidowLines, schema_version, v);
    }
    if (pp.orphan_lines.has_value()) {
        std::vector<uint8_t> v; byteorder::write_u32(v, *pp.orphan_lines);
        tlv::write_record(out, para_props_field::kOrphanLines, schema_version, v);
    }
    if (pp.borders.has_value()) tlv::write_record(out, para_props_field::kBorders, schema_version, encode_border_set(*pp.borders));
    if (pp.shading.has_value()) tlv::write_record(out, para_props_field::kShading, schema_version, encode_shading(*pp.shading));
    if (pp.tab_stops.has_value()) tlv::write_record(out, para_props_field::kTabStops, schema_version, encode_tab_stops(*pp.tab_stops));
    if (pp.borders_raw.has_value()) {
        tlv::write_record(out, para_props_field::kBordersRaw, schema_version, *pp.borders_raw);
    }
    if (pp.shading_raw.has_value()) {
        tlv::write_record(out, para_props_field::kShadingRaw, schema_version, *pp.shading_raw);
    }
    if (pp.tab_stops_raw.has_value()) {
        tlv::write_record(out, para_props_field::kTabStopsRaw, schema_version, *pp.tab_stops_raw);
    }

    return out;
}

model::ParagraphProperties decode_paragraph_properties(const std::vector<uint8_t>& payload) {
    model::ParagraphProperties pp;
    auto records = tlv::parse_records(payload);

    for (const auto& rec : records) {
        byteorder::Reader r(rec.payload);
        switch (rec.header.type_id) {
            case para_props_field::kAlignment:
                pp.alignment = static_cast<model::Alignment>(r.read_u8());
                break;
            case para_props_field::kIndent:
                pp.indent = decode_indent(rec.payload);
                break;
            case para_props_field::kSpacing:
                pp.spacing = decode_spacing(rec.payload);
                break;
            case para_props_field::kKeepWithNext:
                pp.keep_with_next = r.read_u8() != 0;
                break;
            case para_props_field::kKeepLinesTogether:
                pp.keep_lines_together = r.read_u8() != 0;
                break;
            case para_props_field::kPageBreakBefore:
                pp.page_break_before = r.read_u8() != 0;
                break;
            case para_props_field::kWidowLines:
                pp.widow_lines = r.read_u32();
                break;
            case para_props_field::kOrphanLines:
                pp.orphan_lines = r.read_u32();
                break;
            case para_props_field::kBorders: pp.borders = decode_border_set(rec.payload); break;
            case para_props_field::kShading: pp.shading = decode_shading(rec.payload); break;
            case para_props_field::kTabStops: pp.tab_stops = decode_tab_stops(rec.payload); break;
            case para_props_field::kBordersRaw:
                pp.borders_raw = rec.payload;
                break;
            case para_props_field::kShadingRaw:
                pp.shading_raw = rec.payload;
                break;
            case para_props_field::kTabStopsRaw:
                pp.tab_stops_raw = rec.payload;
                break;
            default:
                break; // unknown field: skip
        }
    }
    return pp;
}

} // namespace idoc::serde::common
