// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/resolve/toc_builder.hpp"
#include "idoc/resolve/numbering_resolver.hpp"
#include "idoc/model/story_registry.hpp"
#include <cstdlib>
#include <algorithm>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <cctype>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace idoc::resolve {
namespace {
std::string paragraph_text(const model::Paragraph& p) {
    std::string out;
    for (const auto& r : p.runs) out += r.text;
    return out;
}

std::string format_number(uint32_t n, const model::PageNumberFormat& f) {
    if (f.kind == model::PageNumberFormat::Kind::kDecimal) return std::to_string(n);
    if (f.kind == model::PageNumberFormat::Kind::kLeadingZeros) {
        std::string s = std::to_string(n);
        const auto width = f.width.value_or(1u);
        if (s.size() < width) s.insert(s.begin(), width - s.size(), '0');
        return s;
    }
    if (n == 0) return "0";
    if (f.kind == model::PageNumberFormat::Kind::kUpperLetter || f.kind == model::PageNumberFormat::Kind::kLowerLetter) {
        std::string s;
        for (uint32_t v = n; v; v = (v - 1) / 26) s.push_back(static_cast<char>('A' + ((v - 1) % 26)));
        std::reverse(s.begin(), s.end());
        if (f.kind == model::PageNumberFormat::Kind::kLowerLetter)
            for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }
    static const std::pair<uint32_t,const char*> roman[] = {{1000,"M"},{900,"CM"},{500,"D"},{400,"CD"},{100,"C"},{90,"XC"},{50,"L"},{40,"XL"},{10,"X"},{9,"IX"},{5,"V"},{4,"IV"},{1,"I"}};
    std::string s;
    for (auto [v, glyph] : roman) while (n >= v) { s += glyph; n -= v; }
    if (f.kind == model::PageNumberFormat::Kind::kLowerRoman)
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

uint32_t page_for_paragraph(const model::LayoutCache& cache, const std::string& paragraph_id) {
    for (const auto& page : cache.pages) {
        for (const auto& slice : page.slices)
            if (slice.content_ref.type == model::ContentType::kParagraph && slice.content_ref.content_id == paragraph_id) return page.page_number;
    }
    return 0;
}

uint32_t section_page_for_paragraph(const model::LayoutCache& cache, const std::string& paragraph_id) {
    for (const auto& page : cache.pages) {
        for (const auto& slice : page.slices)
            if (slice.content_ref.type == model::ContentType::kParagraph && slice.content_ref.content_id == paragraph_id)
                return page.section_page_number ? page.section_page_number : page.page_number;
    }
    return 0;
}

std::string current_iso_date_utc() {
    const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm tm{};
#if defined(_WIN32)
    gmtime_s(&tm, &now);
#else
    gmtime_r(&now, &tm);
#endif
    std::ostringstream out;
    out << std::setfill('0') << std::setw(4) << (tm.tm_year + 1900) << '-'
        << std::setw(2) << (tm.tm_mon + 1) << '-'
        << std::setw(2) << tm.tm_mday;
    return out.str();
}

const model::Paragraph* paragraph_for_field(const model::Field& field, const model::DocumentIndex& index) {
    model::StoryRegistry stories(index);
    for (const auto& story : stories.all()) {
        const auto paragraphs = index.paragraphs_in_story(
            model::StoryLocation{story.id.kind, story.id.owner_id}, true);
        for (const auto* p : paragraphs)
            for (const auto& r : p->runs)
                if (r.field_ref && r.field_ref->field_id == field.field_id) return p;
    }
    return nullptr;
}

std::string wrap(const std::string& value, const std::optional<std::string>& prefix, const std::optional<std::string>& suffix) {
    return prefix.value_or("") + value + suffix.value_or("");
}
} // namespace

bool resolve_toc_and_references(model::Fields& fields, const model::LayoutCache& cache,
                                const model::DocumentIndex& index, const StyleResolver& /*resolver*/) {
    bool changed = false;
    std::unordered_map<std::string, uint32_t> sequence_counts;
    std::unordered_map<std::string, std::string> sequence_sections;
    const auto paragraphs = index.body_paragraphs_deep_in_order();
    std::vector<model::Paragraph> numbering_paragraphs;
    numbering_paragraphs.reserve(paragraphs.size());
    for (const auto* p : paragraphs) if (p) numbering_paragraphs.push_back(*p);
    const auto numbering = index.numbering ? NumberingResolver(*index.numbering).resolve_all(numbering_paragraphs, index)
                                           : std::unordered_map<std::string, ResolvedNumbering>{};
    std::unordered_map<std::string, uint32_t> heading_numbers;
    std::unordered_map<std::string, uint32_t> paragraph_pages;
    std::unordered_map<std::string, uint32_t> paragraph_section_pages;
    for (const auto* p : paragraphs) {
        paragraph_pages[p->paragraph_id] = page_for_paragraph(cache, p->paragraph_id);
        paragraph_section_pages[p->paragraph_id] = section_page_for_paragraph(cache, p->paragraph_id);
    }

    for (auto& f : fields.fields) {
        const auto* owner = paragraph_for_field(f, index);
        const uint32_t page = owner ? paragraph_pages[owner->paragraph_id] : 0;
        std::string result = f.cached_result;
        switch (f.type) {
        case model::FieldType::kPageNumber:
            if (f.page_number_payload) {
                const uint32_t displayed_page = owner ? paragraph_section_pages[owner->paragraph_id] : page;
                auto v = format_number(displayed_page, f.page_number_payload->format);
                if (f.page_number_payload->include_chapter_number && owner) {
                    uint32_t chapter = 0;
                    for (const auto* p : paragraphs) {
                        if (p == owner) break;
                        if (p->style_id && p->style_id->rfind("Heading", 0) == 0) {
                            const auto level = static_cast<uint32_t>(std::strtoul(p->style_id->c_str() + 7, nullptr, 10));
                            if (level == 1) ++chapter;
                        }
                    }
                    v = std::to_string(chapter) + "-" + v;
                }
                if (f.page_number_payload->include_section_number && owner) {
                    uint32_t section = 0;
                    if (const auto* sec = index.section_of_paragraph(owner->paragraph_id)) {
                        if (index.sections) for (std::size_t i = 0; i < index.sections->sections.size(); ++i)
                            if (index.sections->sections[i].section_id == sec->section_id) { section = static_cast<uint32_t>(i + 1); break; }
                    }
                    v = std::to_string(section) + "-" + v;
                }
                if (f.page_number_payload->include_total_pages) v += " / " + format_number(static_cast<uint32_t>(cache.pages.size()), f.page_number_payload->format);
                result = wrap(v, f.page_number_payload->prefix, f.page_number_payload->suffix);
            }
            break;
        case model::FieldType::kTotalPages:
            result = std::to_string(cache.pages.size());
            break;
        case model::FieldType::kDate:
            result = current_iso_date_utc();
            break;
        case model::FieldType::kSectionNumber:
            if (owner) {
                const auto* section = index.section_of_paragraph(owner->paragraph_id);
                uint32_t number = 0;
                if (section) for (size_t i=0;i<index.sections->sections.size();++i) if (index.sections->sections[i].section_id==section->section_id) { number=static_cast<uint32_t>(i+1); break; }
                if (f.section_number_payload) result = wrap(format_number(number, f.section_number_payload->format), f.section_number_payload->prefix, f.section_number_payload->suffix);
                else result = std::to_string(number);
            }
            break;
        case model::FieldType::kChapterNumber:
            if (f.chapter_number_payload && owner) {
                uint32_t last = 0;
                for (const auto* p : paragraphs) {
                    if (p == owner) break;
                    if (p->style_id && p->style_id->rfind("Heading",0)==0) {
                        const auto level = static_cast<uint32_t>(std::strtoul(p->style_id->c_str()+7,nullptr,10));
                        if (level == f.chapter_number_payload->heading_level) ++last;
                    }
                }
                result = wrap(format_number(last, f.chapter_number_payload->format), f.chapter_number_payload->prefix, f.chapter_number_payload->suffix);
            }
            break;
        case model::FieldType::kSequence:
            if (f.sequence_payload) {
                const auto key = f.sequence_payload->sequence_name;
                std::string section_id;
                if (owner) { if (const auto* sec = index.section_of_paragraph(owner->paragraph_id)) section_id = sec->section_id; }
                auto& last_section = sequence_sections[key];
                if (f.sequence_payload->restart_rule.kind == model::RestartRule::Kind::kRestartEachSection &&
                    !last_section.empty() && last_section != section_id) sequence_counts[key] = 0;
                last_section = section_id;
                const uint32_t n = ++sequence_counts[key];
                std::string label = f.sequence_payload->display_label.value_or(key);
                result = f.sequence_payload->prefix.value_or("") + label + " " + format_number(n, f.sequence_payload->format) + f.sequence_payload->suffix.value_or("");
            }
            break;
        case model::FieldType::kCustom:
            if (f.custom_payload) result = f.custom_payload->value;
            break;
        case model::FieldType::kStyleRef:
            if (f.style_ref_payload && owner) {
                auto it = std::find(paragraphs.begin(), paragraphs.end(), owner);
                if (it != paragraphs.end()) {
                    if (f.style_ref_payload->search_upward) {
                        for (auto jt = it;;) {
                            if (jt[0]->style_id && *jt[0]->style_id == f.style_ref_payload->target_style_id) { result = paragraph_text(*jt[0]); break; }
                            if (jt == paragraphs.begin()) break;
                            --jt;
                        }
                    } else {
                        for (auto jt = it; jt != paragraphs.end(); ++jt) if (jt[0]->style_id && *jt[0]->style_id == f.style_ref_payload->target_style_id) { result = paragraph_text(*jt[0]); break; }
                    }
                }
            }
            break;
        case model::FieldType::kCrossReference:
            if (f.cross_reference_payload) {
                const auto& p = *f.cross_reference_payload;
                const model::Paragraph* target = nullptr;
                if (p.target_kind == model::CrossReferenceFieldPayload::TargetKind::kBookmark) {
                    if (const auto* b = index.find_bookmark(p.target_id)) target = index.paragraph_of_run(b->start_run_id);
                } else if (p.target_kind == model::CrossReferenceFieldPayload::TargetKind::kHeading) {
                    target = index.find_paragraph(p.target_id);
                } else if (p.target_kind == model::CrossReferenceFieldPayload::TargetKind::kSequence) {
                    // Sequence fields are resolved by their own cached result;
                    // locate the field's owning paragraph for navigation/page data.
                    if (const auto* sf = index.find_field(p.target_id)) {
                        for (const auto* q : paragraphs) for (const auto& rr : q->runs) if (rr.field_ref && rr.field_ref->field_id == sf->field_id) { target = q; break; }
                        if (target && !sf->cached_result.empty() && p.insert_as == model::CrossReferenceFieldPayload::InsertAs::kParagraphText) result = sf->cached_result;
                    }
                } else if (p.target_kind == model::CrossReferenceFieldPayload::TargetKind::kFootnote) {
                    if (index.find_footnote(p.target_id)) result = p.insert_as == model::CrossReferenceFieldPayload::InsertAs::kParagraphText ? p.target_id : result;
                } else if (p.target_kind == model::CrossReferenceFieldPayload::TargetKind::kEndnote) {
                    if (index.find_endnote(p.target_id)) result = p.insert_as == model::CrossReferenceFieldPayload::InsertAs::kParagraphText ? p.target_id : result;
                }
                if (target) {
                    switch (p.insert_as) {
                    case model::CrossReferenceFieldPayload::InsertAs::kParagraphText: result = paragraph_text(*target); break;
                    case model::CrossReferenceFieldPayload::InsertAs::kPageNumber: result = std::to_string(paragraph_section_pages[target->paragraph_id]); break;
                    case model::CrossReferenceFieldPayload::InsertAs::kParagraphNumber: {
                        auto ni = numbering.find(target->paragraph_id);
                        result = ni != numbering.end() ? ni->second.display_text : std::to_string(paragraph_pages[target->paragraph_id]);
                        break;
                    }
                    case model::CrossReferenceFieldPayload::InsertAs::kAboveBelow:
                        if (owner) {
                            const auto op = paragraph_pages[owner->paragraph_id];
                            const auto tp = paragraph_pages[target->paragraph_id];
                            result = tp < op ? "above" : (tp > op ? "below" : "above");
                        }
                        break;
                    }
                }
            }
            break;
        case model::FieldType::kTableOfContents:
            if (f.table_of_contents_payload) {
                auto& payload = *f.table_of_contents_payload;
                payload.cached_entries.clear();
                std::ostringstream toc;
                for (const auto* p : paragraphs) {
                    if (!p->style_id || p->style_id->rfind("Heading",0)!=0) continue;
                    const auto level = static_cast<uint32_t>(std::strtoul(p->style_id->c_str()+7,nullptr,10));
                    if (level < payload.min_level || level > payload.max_level) continue;
                    model::TableOfContentsFieldPayload::Entry e;
                    e.text = paragraph_text(*p); e.level = level; e.page_number = paragraph_pages[p->paragraph_id]; e.target_paragraph_id = p->paragraph_id;
                    payload.cached_entries.push_back(e);
                    if (toc.tellp() > 0) toc << "\n";
                    toc << std::string((level-1)*2, ' ') << e.text;
                    if (payload.include_page_numbers) toc << "\t" << e.page_number;
                }
                result = toc.str();
            }
            break;
        default: break;
        }
        if (result != f.cached_result) { f.cached_result = result; changed = true; }
    }
    return changed;
}
} // namespace idoc::resolve
