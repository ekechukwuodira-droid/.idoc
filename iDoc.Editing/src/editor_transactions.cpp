// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
// DocumentEditor: snapshots, transactions, edit groups, undo and redo.
// Shared helpers live in editor_internal.hpp.

#include "editor_internal.hpp"

namespace idoc::editor {
using namespace idoc::model;
using namespace detail;

EditorSnapshot DocumentEditor::snapshot() const {
    EditorSnapshot s;
    s.content = content_;
    s.sections = sections_;
    s.pending_run_props = pending_run_props_;
    s.cursor = cursor_;
    s.id_counter = id_counter_;
    if (tables_) s.tables = *tables_;
    if (objects_) s.objects = *objects_;
    if (notes_) s.notes = *notes_;
    if (comments_) s.comments = *comments_;
    if (bookmarks_hyperlinks_) s.bookmarks_hyperlinks = *bookmarks_hyperlinks_;
    if (styles_) s.styles = *styles_;
    if (numbering_) s.numbering = *numbering_;
    if (fields_) s.fields = *fields_;
    if (revision_log_) s.revision_log = *revision_log_;
    return s;
}

void DocumentEditor::restore(const EditorSnapshot& s) {
    content_ = s.content;
    sections_ = s.sections;
    if (tables_ && s.tables) *tables_ = *s.tables;
    if (objects_ && s.objects) *objects_ = *s.objects;
    if (notes_ && s.notes) *notes_ = *s.notes;
    if (comments_ && s.comments) *comments_ = *s.comments;
    if (bookmarks_hyperlinks_ && s.bookmarks_hyperlinks) *bookmarks_hyperlinks_ = *s.bookmarks_hyperlinks;
    if (styles_ && s.styles) *styles_ = *s.styles;
    if (numbering_ && s.numbering) *numbering_ = *s.numbering;
    if (fields_ && s.fields) *fields_ = *s.fields;
    if (revision_log_ && s.revision_log) *revision_log_ = *s.revision_log;
    pending_run_props_ = s.pending_run_props;
    cursor_ = s.cursor;
    id_counter_ = s.id_counter;
    refresh_index();
}

bool DocumentEditor::run_transaction(const std::function<bool()>& operation,
                                      DocumentChangeKind change_kind,
                                      const std::string& change_id) {
    const EditorSnapshot before = snapshot();
    try {
        if (!operation()) { restore(before); return false; }
    } catch (...) { restore(before); throw; }

    refresh_index();
    const EditorSnapshot after = snapshot();
    const auto metadata = build_change_set(before, after.content,
                                           after.tables ? &*after.tables : nullptr,
                                           after.objects ? &*after.objects : nullptr,
                                           change_kind, change_id);
    EditorChangeSet delta = build_editor_delta(before, after, metadata);
    const bool changed = changed_entity_count(delta) != 0 ||
                          !cursors_equal(delta.cursor_before, delta.cursor_after) ||
                          delta.pending_before.has_value() != delta.pending_after.has_value() ||
                          (delta.pending_before && delta.pending_after && !(*delta.pending_before == *delta.pending_after));
    if (!changed) return true;

    if (edit_group_depth_ != 0) {
        edit_group_changed_ = true;
        return true;
    }

    undo_stack_.push_back(std::move(delta));
    redo_stack_.clear();
    trim_history();
    if (state_) state_->mark_changed(change_kind, change_id, metadata);
    return true;
}

bool DocumentEditor::transaction(const std::function<bool()>& operation) {
    return run_transaction(operation, DocumentChangeKind::kContent);
}

bool DocumentEditor::begin_edit_group(DocumentChangeKind change_kind, const std::string& change_id) {
    if (edit_group_depth_ == 0) {
        edit_group_before_ = snapshot();
        edit_group_change_kind_ = change_kind;
        edit_group_change_id_ = change_id;
        edit_group_changed_ = false;
    }
    ++edit_group_depth_;
    return true;
}

bool DocumentEditor::commit_edit_group() {
    if (!edit_group_before_) return false;
    const EditorSnapshot before = *edit_group_before_;
    refresh_index();
    const EditorSnapshot after = snapshot();
    const auto metadata = build_change_set(before, after.content,
                                           after.tables ? &*after.tables : nullptr,
                                           after.objects ? &*after.objects : nullptr,
                                           edit_group_change_kind_, edit_group_change_id_);
    EditorChangeSet delta = build_editor_delta(before, after, metadata);
    const bool changed = changed_entity_count(delta) != 0 ||
                          !cursors_equal(delta.cursor_before, delta.cursor_after) ||
                          delta.pending_before.has_value() != delta.pending_after.has_value() ||
                          (delta.pending_before && delta.pending_after && !(*delta.pending_before == *delta.pending_after));
    if (changed) {
        undo_stack_.push_back(std::move(delta));
        redo_stack_.clear();
        trim_history();
        if (state_) state_->mark_changed(edit_group_change_kind_, edit_group_change_id_, metadata);
    }
    edit_group_before_.reset();
    edit_group_change_id_.clear();
    edit_group_changed_ = false;
    return true;
}

bool DocumentEditor::end_edit_group() {
    if (edit_group_depth_ == 0) return false;
    --edit_group_depth_;
    if (edit_group_depth_ != 0) return true;
    return commit_edit_group();
}

bool DocumentEditor::cancel_edit_group() {
    if (edit_group_depth_ == 0 || !edit_group_before_) return false;
    restore(*edit_group_before_);
    edit_group_depth_ = 0;
    edit_group_before_.reset();
    edit_group_change_id_.clear();
    edit_group_changed_ = false;
    return true;
}

void DocumentEditor::set_undo_limit(std::size_t maximum_entries) {
    undo_limit_ = maximum_entries;
    trim_history();
}

void DocumentEditor::trim_history() {
    if (undo_limit_ == 0) return;
    if (undo_stack_.size() > undo_limit_) {
        const auto excess = undo_stack_.size() - undo_limit_;
        undo_stack_.erase(undo_stack_.begin(),
                          undo_stack_.begin() + static_cast<std::ptrdiff_t>(excess));
    }
    if (redo_stack_.size() > undo_limit_) {
        const auto excess = redo_stack_.size() - undo_limit_;
        redo_stack_.erase(redo_stack_.begin(),
                          redo_stack_.begin() + static_cast<std::ptrdiff_t>(excess));
    }
}

bool DocumentEditor::apply_change_set(const EditorChangeSet& change, bool forward) {
    const EditorSnapshot guard = snapshot();
    try {
    const auto& paragraph_order = forward ? change.paragraph_order_after : change.paragraph_order_before;
    const auto& section_order = forward ? change.section_order_after : change.section_order_before;
    if (!apply_ordered_entities(content_.paragraphs, paragraph_order, change.paragraphs, forward,
                                [](const Paragraph& p) { return p.paragraph_id; })) { restore(guard); return false; }
    if (!apply_ordered_entities(sections_.sections, section_order, change.sections, forward,
                                [](const Section& x) { return x.section_id; })) { restore(guard); return false; }

    if (tables_) {
        const auto& order = forward ? change.table_order_after : change.table_order_before;
        if (!apply_ordered_entities(tables_->tables, order, change.tables, forward,
                                    [](const Table& x) { return x.table_id; })) { restore(guard); return false; }
    }
    if (objects_) {
        const auto& order = forward ? change.object_order_after : change.object_order_before;
        if (!apply_ordered_entities(objects_->objects, order, change.objects, forward,
                                    [](const DocumentObject& x) { return x.object_id; })) { restore(guard); return false; }
    }

    const auto assign_optional = [forward](auto* destination, const auto& delta) -> bool {
        if (!delta) return true;
        if (!destination) return false;
        const auto& selected = forward ? delta->second : delta->first;
        if (!selected) return false;
        *destination = *selected;
        return true;
    };
    if (!assign_optional(styles_, change.styles) || !assign_optional(numbering_, change.numbering) ||
        !assign_optional(fields_, change.fields) || !assign_optional(notes_, change.notes) ||
        !assign_optional(comments_, change.comments) || !assign_optional(bookmarks_hyperlinks_, change.bookmarks_hyperlinks) ||
        !assign_optional(revision_log_, change.revision_log)) { restore(guard); return false; }

    pending_run_props_ = forward ? change.pending_after : change.pending_before;
    cursor_ = forward ? change.cursor_after : change.cursor_before;
    refresh_index();
    return true;
    } catch (...) {
        restore(guard);
        throw;
    }
}

bool DocumentEditor::undo() {
    if (edit_group_depth_ != 0 || undo_stack_.empty()) return false;
    EditorChangeSet change = std::move(undo_stack_.back());
    undo_stack_.pop_back();

    // External revision-log changes are part of the same user-visible editing
    // history. If collaboration/track-changes code appended revisions after
    // the command was recorded, preserve that state as the redo target while
    // still restoring the transaction's original revision state on undo.
    if (revision_log_ && change.revision_log &&
        change.revision_log->second && !(*revision_log_ == *change.revision_log->second)) {
        change.revision_log->second = *revision_log_;
    }

    if (!apply_change_set(change, false)) {
        // Restore history ownership if the target could not be applied.
        undo_stack_.push_back(std::move(change));
        return false;
    }
    if (state_) {
        auto metadata = change.metadata;
        state_->mark_changed(DocumentChangeKind::kContent, "undo", std::move(metadata));
    }
    redo_stack_.push_back(std::move(change));
    return true;
}

bool DocumentEditor::redo() {
    if (edit_group_depth_ != 0 || redo_stack_.empty()) return false;
    EditorChangeSet change = std::move(redo_stack_.back());
    redo_stack_.pop_back();
    if (!apply_change_set(change, true)) {
        redo_stack_.push_back(std::move(change));
        return false;
    }
    if (state_) {
        auto metadata = change.metadata;
        state_->mark_changed(DocumentChangeKind::kContent, "redo", std::move(metadata));
    }
    undo_stack_.push_back(std::move(change));
    return true;
}

bool DocumentEditor::merge_undo_steps(std::size_t count, const std::string& change_id) {
    if (edit_group_depth_ != 0 || count < 2 || undo_stack_.size() < count) return false;
    // Walk the document back through the steps to the state before the first one, then build one delta from there
    // to now (the live state is restored either way).
    const EditorSnapshot after = snapshot();
    for (std::size_t i = 0; i < count; ++i) {
        if (!apply_change_set(undo_stack_[undo_stack_.size() - 1 - i], false)) { restore(after); return false; }
    }
    refresh_index();
    const EditorSnapshot before = snapshot();
    restore(after);
    const auto metadata = build_change_set(before, after.content,
                                           after.tables ? &*after.tables : nullptr,
                                           after.objects ? &*after.objects : nullptr,
                                           DocumentChangeKind::kContent, change_id);
    EditorChangeSet delta = build_editor_delta(before, after, metadata);
    undo_stack_.erase(undo_stack_.end() - static_cast<std::ptrdiff_t>(count), undo_stack_.end());
    undo_stack_.push_back(std::move(delta));
    return true;
}

void DocumentEditor::clear_history() {
    undo_stack_.clear();
    redo_stack_.clear();
}

} // namespace idoc::editor
