// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include "idoc/model/annotations.hpp"
#include "idoc/model/content_ref.hpp"
#include <cstdint>
#include <string>
#include <vector>
#include <unordered_map>
namespace idoc::model {
struct PageSlice { ContentRef content_ref; uint32_t column_index=0,start_line=0,end_line=0; bool operator==(const PageSlice&o)const{return content_ref==o.content_ref&&column_index==o.column_index&&start_line==o.start_line&&end_line==o.end_line;} };
struct PageNotePlacement { NoteKind kind=NoteKind::kFootnote; std::string note_id; uint32_t start_line=0,end_line=0; bool continuation=false; bool operator==(const PageNotePlacement&o)const{return kind==o.kind&&note_id==o.note_id&&start_line==o.start_line&&end_line==o.end_line&&continuation==o.continuation;} };
struct PageGeometry { uint32_t page_number=1,section_page_number=1,page_width_twips=0,page_height_twips=0,content_x_twips=0,content_y_twips=0,content_width_twips=0,content_height_twips=0,header_height_twips=0,footer_height_twips=0,column_index=0; std::string section_id; std::vector<PageSlice> slices; std::vector<PageNotePlacement> note_placements; std::vector<ContentRef> content_block_refs; std::vector<std::string> field_ids; bool operator==(const PageGeometry&o)const{return page_number==o.page_number&&section_page_number==o.section_page_number&&page_width_twips==o.page_width_twips&&page_height_twips==o.page_height_twips&&content_x_twips==o.content_x_twips&&content_y_twips==o.content_y_twips&&content_width_twips==o.content_width_twips&&content_height_twips==o.content_height_twips&&header_height_twips==o.header_height_twips&&footer_height_twips==o.footer_height_twips&&section_id==o.section_id&&slices==o.slices&&note_placements==o.note_placements&&content_block_refs==o.content_block_refs&&field_ids==o.field_ids;} };
struct LayoutCache { uint32_t generation=0; std::vector<PageGeometry> pages; std::unordered_map<std::string,std::string> field_results; bool operator==(const LayoutCache&o)const{return generation==o.generation&&pages==o.pages&&field_results==o.field_results;} };
}
