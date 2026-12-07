// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>
namespace idoc::model { enum class DocumentChangeKind:uint8_t{kNone,kContent,kFormatting,kStructure,kLayout,kMetadata,kSelection,kObject,kComment,kRevision,kAnnotations,kRevisions}; struct DocumentChangeSet{uint64_t generation=0;DocumentChangeKind kind=DocumentChangeKind::kNone;std::string change_id;bool layout_affecting=false,full_layout=false; std::vector<std::string> affected_paragraph_ids,affected_table_ids,affected_object_ids;}; struct DocumentStateSnapshot{uint64_t edit_generation=0,saved_generation=0;bool dirty=false;DocumentChangeKind last_change=DocumentChangeKind::kNone;std::string last_change_id;}; class DocumentState{public:const DocumentStateSnapshot& snapshot()const{return state_;} bool dirty()const{return state_.dirty;} bool needs_save()const{return state_.dirty;} uint64_t begin_save()const{return state_.edit_generation;} uint64_t edit_generation()const{return state_.edit_generation;} const DocumentChangeSet& last_change_set()const{return last_change_set_;} void mark_changed(DocumentChangeKind,const std::string&); void mark_changed(DocumentChangeKind,const std::string&,DocumentChangeSet); void mark_saved_at(uint64_t);void mark_saved();void mark_clean();void reset(); private:DocumentStateSnapshot state_{};DocumentChangeSet last_change_set_{};}; }
