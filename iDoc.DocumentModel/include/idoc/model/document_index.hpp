// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include "idoc/model/paragraph.hpp"
#include "idoc/model/sections.hpp"
#include "idoc/model/tables.hpp"
#include "idoc/model/annotations.hpp"
#include "idoc/model/numbering.hpp"
#include "idoc/model/styles.hpp"
#include "idoc/model/fields.hpp"
#include "idoc/model/resources.hpp"
#include "idoc/model/revision_log.hpp"
#include "idoc/model/objects.hpp"
#include "idoc/model/document_position.hpp"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
namespace idoc::model {
class DocumentIndex {
public:
 struct Counts {size_t paragraphs=0,comment_paragraphs=0,tables=0,sections=0,footnotes=0,endnotes=0,comments=0,styles=0,fields=0,objects=0; bool operator==(const Counts&o)const{return paragraphs==o.paragraphs&&comment_paragraphs==o.comment_paragraphs&&tables==o.tables&&sections==o.sections&&footnotes==o.footnotes&&endnotes==o.endnotes&&comments==o.comments&&styles==o.styles&&fields==o.fields&&objects==o.objects;}};
 struct DuplicateId{std::string domain,id;};
 struct ContentLocation{ using Container = StoryKind; Container container=Container::kSection; std::string owner_id; size_t outer_index=0,inner_index=0,content_index=0; std::string parent_id; };
 struct Sources {const DocumentContent* document_content=nullptr;const Tables* tables=nullptr;const FootnotesEndnotes* notes=nullptr;const NumberingDefinitions* numbering=nullptr;const Styles* styles=nullptr;const Fields* fields=nullptr;const Comments* comments=nullptr;const BookmarksHyperlinks* bookmarks_hyperlinks=nullptr;const ResourceIndex* resources=nullptr;const RevisionLog* revisions=nullptr;const Sections* sections=nullptr;const DocumentObjects* objects=nullptr;};
 explicit DocumentIndex()=default; explicit DocumentIndex(const Sources& s){reset(s);}
 explicit DocumentIndex(const DocumentContent* dc,const Tables* ts,const FootnotesEndnotes* ns,const NumberingDefinitions* nums,const Styles* st,const Fields* fs,const Comments* cs,const BookmarksHyperlinks* bh,const ResourceIndex* rs,const RevisionLog* revs,const Sections* secs){reset(dc,ts,ns,nums,st,fs,cs,bh,rs,revs,secs);}
 const DocumentContent* document_content=nullptr; const Tables* tables=nullptr; const FootnotesEndnotes* notes=nullptr; const NumberingDefinitions* numbering=nullptr; const Styles* styles=nullptr; const Fields* fields=nullptr; const Comments* comments=nullptr; const BookmarksHyperlinks* bookmarks_hyperlinks=nullptr; const ResourceIndex* resources=nullptr; const RevisionLog* revisions=nullptr; const Sections* sections=nullptr; const DocumentObjects* objects=nullptr;
 void clear(); void reset(const Sources&); void reset(const DocumentContent*,const Tables*,const FootnotesEndnotes*,const NumberingDefinitions*,const Styles*,const Fields*,const Comments*,const BookmarksHyperlinks*,const ResourceIndex*,const RevisionLog*,const Sections*); void rebuild(); void ensure_fresh() const; bool looks_stale() const; uint64_t generation()const{return generation_;}
 const Paragraph* find_paragraph(const std::string&)const; const Run* find_run(const std::string&)const; const Paragraph* paragraph_of_run(const std::string&)const; const Table* find_table(const std::string&)const; const Row* find_row(const std::string&)const; const Cell* find_cell(const std::string&)const; const Section* find_section(const std::string&)const; const StyleDefinition* find_style(const std::string&)const; const AbstractNum* find_abstract_num(const std::string&)const; const NumberingInstance* find_numbering_instance(const std::string&)const; const Field* find_field(const std::string&)const; const Note* find_note(NoteKind,const std::string&)const; const Note* find_footnote(const std::string&id)const{return find_note(NoteKind::kFootnote,id);} const Note* find_endnote(const std::string&id)const{return find_note(NoteKind::kEndnote,id);} const Comment* find_comment(const std::string&)const; const Bookmark* find_bookmark(const std::string&)const; const Hyperlink* find_hyperlink(const std::string&)const; const ResourceEntry* find_resource(const std::string&)const; const Revision* find_revision(const std::string&)const; const DocumentObject* find_object(const std::string&)const;
 const std::vector<const DocumentObject*>& objects_anchored_to(const std::string&)const; const std::vector<ContentLocation>& locations_of(const ContentRef&)const; const std::vector<ContentLocation>& locations_of(ContentType,const std::string&)const; const std::vector<ContentLocation>& locations_of_paragraph(const std::string&)const; const std::vector<ContentLocation>& locations_of_table(const std::string&)const; const Section* section_of_paragraph(const std::string&)const; const Section* section_of_table(const std::string&)const; const ContentLocation* find_location(const StoryLocation&,const std::string&)const; const std::vector<ContentRef>* story_refs(const StoryLocation&)const; std::vector<const Paragraph*> body_paragraphs_in_order()const; std::vector<const Table*> body_tables_in_order()const; std::vector<const Paragraph*> body_paragraphs_deep_in_order()const; std::vector<const Paragraph*> paragraphs_in_story(const StoryLocation&,bool deep)const; bool has_any_id(const std::string&)const;
 bool is_valid_position(const DocumentPosition&)const; const Paragraph* paragraph_for_position(const DocumentPosition&)const; const Run* run_for_position(const DocumentPosition&)const; size_t run_codepoint_length(const DocumentPosition&)const; DocumentPosition clamp_position(const DocumentPosition&)const; bool same_story(const DocumentPosition&,const DocumentPosition&)const; int compare_positions(const DocumentPosition&,const DocumentPosition&)const; NormalizedSelection normalize_selection(const DocumentSelection&)const;
private:
 template<class T> using PtrMap=std::unordered_map<std::string,const T*>; template<class T> bool put(PtrMap<T>&,const char*,const std::string&,const T*);
 Counts current_counts()const; uint64_t current_identity_hash()const; void propagate_section(const std::vector<ContentRef>&,const Section*,std::vector<const Table*>&); void collect_deep(const std::vector<ContentRef>&,std::vector<const Paragraph*>&,std::vector<const Table*>&)const;
 PtrMap<Paragraph> paragraphs_,run_paragraphs_; PtrMap<Run> runs_; PtrMap<Table> tables_by_id_; PtrMap<Row> rows_; PtrMap<Cell> cells_; PtrMap<Section> sections_by_id_; PtrMap<StyleDefinition> styles_by_id_; PtrMap<AbstractNum> abstract_nums_by_id_; PtrMap<NumberingInstance> numbering_instances_by_id_; PtrMap<Field> fields_by_id_; PtrMap<Note> footnotes_by_id_,endnotes_by_id_; PtrMap<Comment> comments_by_id_; PtrMap<Bookmark> bookmarks_by_id_; PtrMap<Hyperlink> hyperlinks_by_id_; PtrMap<ResourceEntry> resources_by_id_; PtrMap<Revision> revisions_by_id_; PtrMap<DocumentObject> objects_by_id_; std::unordered_map<std::string,std::vector<const DocumentObject*>> objects_by_paragraph_; std::unordered_map<std::string,std::vector<ContentLocation>> paragraph_locations_,table_locations_; PtrMap<Section> paragraph_sections_,table_sections_; std::vector<DuplicateId> duplicates_; Counts built_counts_{}; uint64_t built_identity_hash_=0,generation_=0;
};
}
