// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include "idoc/model/numbering.hpp"
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include <algorithm>
namespace idoc::model {
enum class FieldType:uint8_t{kPageNumber=0,kNumPages=1,kTotalPages=1,kDate=2,kTime=3,kTableOfContents=4,kCrossReference=5,kSequence=6,kChapterNumber=7,kSectionNumber=8,kStyleRef=9,kCustom=10,kUnknown=255};
struct CustomAnchor{int32_t x=0,y=0;bool operator==(const CustomAnchor&o)const{return x==o.x&&y==o.y;}};
struct PageNumberFormat{enum class Kind:uint8_t{kDecimal=0,kLeadingZeros=1,kLowerRoman=2,kUpperRoman=3,kLowerLetter=4,kUpperLetter=5};Kind kind=Kind::kDecimal;std::optional<uint32_t> width;bool operator==(const PageNumberFormat&o)const{return kind==o.kind&&width==o.width;}};
enum class PageNumberPosition:uint8_t{kCurrent=0,kPrevious=1,kNext=2};
struct PageNumberFieldPayload{PageNumberPosition position=PageNumberPosition::kCurrent;std::optional<CustomAnchor> anchor;PageNumberFormat format{};bool include_total_pages=false,include_chapter_number=false,include_section_number=false;RestartRule restart_rule{};bool different_first_page=false,different_odd_even=false;std::optional<std::string> prefix,suffix;std::string pattern="{PAGE}";std::optional<RunProperties> number_style;};
struct SequenceFieldPayload{std::string sequence_name;std::optional<std::string> display_label;PageNumberFormat format{};RestartRule restart_rule{};std::optional<std::string> prefix,suffix;};
struct CrossReferenceFieldPayload{enum class TargetKind:uint8_t{kBookmark=0,kHeading=1,kSequence=2,kFootnote=3,kEndnote=4,kFigure=5,kTable=6,kEquation=7};enum class InsertAs:uint8_t{kParagraphText=0,kPageNumber=1,kParagraphNumber=2,kAboveBelow=3};TargetKind target_kind=TargetKind::kBookmark;std::string target_id;InsertAs insert_as=InsertAs::kParagraphText;bool insert_as_hyperlink=true;};
struct TableOfContentsFieldPayload{struct Entry{std::string text;uint32_t level=1,page_number=1;std::string target_paragraph_id;bool operator==(const Entry&o)const{return text==o.text&&level==o.level&&page_number==o.page_number&&target_paragraph_id==o.target_paragraph_id;}};uint32_t min_level=1,max_level=3;bool include_page_numbers=true,right_align_page_numbers=true,use_hyperlinks=true;std::vector<Entry> cached_entries;};
struct ChapterNumberFieldPayload{uint32_t heading_level=1;PageNumberFormat format{};std::optional<std::string> prefix,suffix;};
struct SectionNumberFieldPayload{PageNumberFormat format{};std::optional<std::string> prefix,suffix;};
struct StyleRefFieldPayload{std::string target_style_id;bool search_upward=true;};
struct CustomFieldPayload{std::string name,value;};
struct Field{std::string field_id;FieldType type=FieldType::kCustom;std::optional<PageNumberFieldPayload> page_number_payload;std::optional<SequenceFieldPayload> sequence_payload;std::optional<CrossReferenceFieldPayload> cross_reference_payload;std::optional<TableOfContentsFieldPayload> table_of_contents_payload;std::optional<ChapterNumberFieldPayload> chapter_number_payload;std::optional<SectionNumberFieldPayload> section_number_payload;std::optional<StyleRefFieldPayload> style_ref_payload;std::optional<CustomFieldPayload> custom_payload;std::optional<std::vector<uint8_t>> other_payload_raw;std::string cached_result,cached_at;bool locked=false;};
struct Fields{std::vector<Field> fields;bool operator==(const Fields&o)const{return fields.size()==o.fields.size()&&std::equal(fields.begin(),fields.end(),o.fields.begin(),[](const Field&a,const Field&b){return a.field_id==b.field_id&&a.type==b.type&&a.cached_result==b.cached_result&&a.cached_at==b.cached_at&&a.locked==b.locked;});}};

}
