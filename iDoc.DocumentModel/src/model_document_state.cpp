// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/model/document_state.hpp"

namespace idoc::model {

void DocumentState::mark_changed(DocumentChangeKind kind, const std::string& change_id) {
    DocumentChangeSet change;
    change.kind = kind;
    change.change_id = change_id;
    change.layout_affecting = kind == DocumentChangeKind::kContent ||
                              kind == DocumentChangeKind::kFormatting ||
                              kind == DocumentChangeKind::kStructure ||
                              kind == DocumentChangeKind::kLayout ||
                              kind == DocumentChangeKind::kMetadata;
    change.full_layout = change.layout_affecting;
    mark_changed(kind, change_id, std::move(change));
}

void DocumentState::mark_changed(DocumentChangeKind kind, const std::string& change_id,
                                 DocumentChangeSet change_set) {
    ++state_.edit_generation;
    state_.dirty = true;
    state_.last_change = kind;
    state_.last_change_id = change_id;
    change_set.generation = state_.edit_generation;
    change_set.kind = kind;
    change_set.change_id = change_id;
    last_change_set_ = std::move(change_set);
}

void DocumentState::mark_saved_at(uint64_t saved_generation) {
    // A token from the future (or from another document) must never mark
    // unwritten edits as saved.
    if (saved_generation > state_.edit_generation) saved_generation = state_.edit_generation;
    state_.saved_generation = saved_generation;
    if (state_.saved_generation == state_.edit_generation) {
        state_.dirty = false;
        state_.last_change = DocumentChangeKind::kNone;
        state_.last_change_id.clear();
    } else {
        state_.dirty = true; // edits arrived while the save was in flight
    }
}

void DocumentState::mark_saved() {
    mark_saved_at(state_.edit_generation);
}

void DocumentState::mark_clean() {
    state_.saved_generation = state_.edit_generation;
    state_.dirty = false;
}

void DocumentState::reset() {
    state_ = DocumentStateSnapshot{};
    last_change_set_ = {};
}

} // namespace idoc::model
