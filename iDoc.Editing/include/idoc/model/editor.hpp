// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
// Framework-independent editing engine.
// Batch 1: cursor movement, selection, text editing, clipboard and undo/redo.
// No Qt/Win32/UI dependencies.

#include "idoc/model/annotations.hpp"
#include "idoc/model/document_index.hpp"
#include "idoc/model/document_graph.hpp"
#include "idoc/model/story_registry.hpp"
#include "idoc/model/document_position.hpp"
#include "idoc/model/document_state.hpp"
#include "idoc/model/paragraph.hpp"
#include "idoc/model/sections.hpp"
#include "idoc/model/styles.hpp"
#include "idoc/model/numbering.hpp"
#include "idoc/resolve/style_resolver.hpp"
#include "idoc/resolve/numbering_resolver.hpp"
#include "idoc/model/tables.hpp"
#include "idoc/model/objects.hpp"
#include "idoc/model/revision_log.hpp"
#include "idoc/layout/unicode_text.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace idoc::editor {

struct ClipboardPayload {
    std::string plain_text;
    std::vector<idoc::model::Paragraph> paragraphs;
    bool rich_text = false;
    bool empty() const { return plain_text.empty() && paragraphs.empty(); }
};

struct CaretNavigationState {
    // Preferred horizontal position used by visual-line Up/Down navigation.
    // The value is supplied by the layout layer; the editor merely preserves it
    // across consecutive vertical moves and invalidates it on horizontal moves.
    std::optional<double> preferred_x;
    std::optional<uint64_t> visual_line_id;
};

struct EditorSnapshot {
    idoc::model::DocumentContent content;
    idoc::model::Sections sections;
    std::optional<idoc::model::Styles> styles;
    std::optional<idoc::model::NumberingDefinitions> numbering;
    std::optional<idoc::model::Fields> fields;
    std::optional<idoc::model::RunProperties> pending_run_props;
    std::optional<idoc::model::Tables> tables;
    std::optional<idoc::model::DocumentObjects> objects;
    std::optional<idoc::model::FootnotesEndnotes> notes;
    std::optional<idoc::model::Comments> comments;
    std::optional<idoc::model::BookmarksHyperlinks> bookmarks_hyperlinks;
    std::optional<idoc::model::RevisionLog> revision_log;
    idoc::model::DocumentCursor cursor;
    uint64_t id_counter = 1;
};

template <typename T>
struct EditorEntityChange {
    std::string id;
    std::optional<T> before;
    std::optional<T> after;
};

// Wave 24 history record. Unlike EditorSnapshot, history stores only changed
// identity-bearing entities plus ordering and small document-level state. A
// snapshot remains available as a short-lived rollback guard, never as the
// normal undo/redo representation.
struct EditorChangeSet {
    idoc::model::DocumentChangeSet metadata;
    idoc::model::DocumentCursor cursor_before;
    idoc::model::DocumentCursor cursor_after;
    std::optional<idoc::model::RunProperties> pending_before;
    std::optional<idoc::model::RunProperties> pending_after;

    std::vector<std::string> paragraph_order_before;
    std::vector<std::string> paragraph_order_after;
    std::vector<EditorEntityChange<idoc::model::Paragraph>> paragraphs;

    std::vector<std::string> section_order_before;
    std::vector<std::string> section_order_after;
    std::vector<EditorEntityChange<idoc::model::Section>> sections;

    std::vector<std::string> table_order_before;
    std::vector<std::string> table_order_after;
    std::vector<EditorEntityChange<idoc::model::Table>> tables;

    std::vector<std::string> object_order_before;
    std::vector<std::string> object_order_after;
    std::vector<EditorEntityChange<idoc::model::DocumentObject>> objects;

    // These less-frequently edited blocks are still delta-gated: a complete
    // block is retained only when that block actually changed. This avoids
    // copying unrelated blocks for ordinary text edits.
    std::optional<std::pair<std::optional<idoc::model::Styles>, std::optional<idoc::model::Styles>>> styles;
    std::optional<std::pair<std::optional<idoc::model::NumberingDefinitions>, std::optional<idoc::model::NumberingDefinitions>>> numbering;
    std::optional<std::pair<std::optional<idoc::model::Fields>, std::optional<idoc::model::Fields>>> fields;
    std::optional<std::pair<std::optional<idoc::model::FootnotesEndnotes>, std::optional<idoc::model::FootnotesEndnotes>>> notes;
    std::optional<std::pair<std::optional<idoc::model::Comments>, std::optional<idoc::model::Comments>>> comments;
    std::optional<std::pair<std::optional<idoc::model::BookmarksHyperlinks>, std::optional<idoc::model::BookmarksHyperlinks>>> bookmarks_hyperlinks;
    std::optional<std::pair<std::optional<idoc::model::RevisionLog>, std::optional<idoc::model::RevisionLog>>> revision_log;
};

class DocumentEditor {
public:
    DocumentEditor(idoc::model::DocumentContent& content,
                   idoc::model::Sections& sections,
                   idoc::model::Tables* tables = nullptr,
                   idoc::model::FootnotesEndnotes* notes = nullptr,
                   idoc::model::Comments* comments = nullptr,
                   idoc::model::Styles* styles = nullptr,
                   idoc::model::NumberingDefinitions* numbering = nullptr,
                   idoc::model::DocumentObjects* objects = nullptr,
                   idoc::model::ResourceIndex* resources = nullptr,
                   idoc::model::DocumentState* state = nullptr,
                   idoc::model::Fields* fields = nullptr,
                   idoc::model::RevisionLog* revision_log = nullptr,
                   idoc::model::BookmarksHyperlinks* bookmarks_hyperlinks = nullptr);

    idoc::model::DocumentIndex& index() { return index_; }
    const idoc::model::DocumentIndex& index() const { return index_; }
    const idoc::model::DocumentGraph& graph() const { return graph_; }
    const idoc::model::DocumentCursor& cursor() const { return cursor_; }
    void set_cursor(const idoc::model::DocumentCursor& cursor);

    static std::size_t utf8_codepoint_length(const std::string& text);
    static std::size_t byte_offset_for_codepoints(const std::string& text, std::size_t codepoints);
    static std::string substr_codepoints(const std::string& text, std::size_t start, std::size_t count);

    // Cursor movement. Returns false when movement reaches the story edge.
    bool move_left(bool extend_selection = false);
    bool move_right(bool extend_selection = false);
    bool move_word_left(bool extend_selection = false);
    bool move_word_right(bool extend_selection = false);
    bool move_sentence_left(bool extend_selection = false);
    bool move_sentence_right(bool extend_selection = false);
    bool move_home(bool extend_selection = false);
    bool move_end(bool extend_selection = false);
    bool move_document_start(bool extend_selection = false);
    bool move_document_end(bool extend_selection = false);

    // Visual-line movement is resolved by the layout layer. The callback receives
    // the current logical position, preferred X, and direction (-1/+1), and must
    // return the nearest caret position on the target visual line.
    using VerticalCaretResolver = std::function<std::optional<idoc::model::DocumentPosition>(
        const idoc::model::DocumentPosition&, double preferred_x, int direction)>;
    bool move_vertical(int direction, double current_x, const VerticalCaretResolver& resolver,
                       bool extend_selection = false);
    const CaretNavigationState& caret_navigation() const { return caret_navigation_; }
    void reset_caret_navigation();

    void select_all();
    bool select_word_at_cursor();
    bool select_sentence_at_cursor();
    bool select_paragraph_at_cursor();
    void collapse_selection_to_start();
    void collapse_selection_to_end();

    // Editing commands.
    bool insert_text(const std::string& utf8);
    bool insert_note_reference(idoc::model::NoteKind kind, const std::string& note_id, const std::string& marker);
    bool insert_newline();
    bool backspace();
    bool delete_forward();
    bool delete_selection();

    // Transaction composition. A group combines multiple successful editor
    // commands into one semantic undo/redo unit. Nested groups are supported;
    // only the outermost group commits history.
    bool begin_edit_group(idoc::model::DocumentChangeKind change_kind = idoc::model::DocumentChangeKind::kContent,
                          const std::string& change_id = "edit-group");
    bool end_edit_group();
    bool cancel_edit_group();
    bool edit_group_active() const { return edit_group_depth_ != 0; }

    // Bounds memory growth of semantic history. Zero means unlimited.
    void set_undo_limit(std::size_t maximum_entries);
    std::size_t undo_limit() const { return undo_limit_; }

    // Clipboard. The payload is framework-neutral and can be adapted to Qt,
    // Win32, Cocoa, Android, web, etc. by the UI layer.
    ClipboardPayload copy() const;
    bool cut(ClipboardPayload* out = nullptr);
    bool paste(const ClipboardPayload& payload);

    // Batch 2: formatting, styles and numbering. All mutations are transactional.
    bool apply_run_format(const idoc::model::RunProperties& patch);
    bool apply_paragraph_format(const idoc::model::ParagraphProperties& patch);
    bool set_paragraph_style(const std::string& style_id);
    bool set_character_style(const std::string& style_id);
    bool clear_direct_run_format();
    bool clear_direct_paragraph_format();
    std::optional<idoc::resolve::ResolvedRunFormat> resolved_run_format() const;
    std::optional<idoc::resolve::ResolvedParagraphFormat> resolved_paragraph_format() const;
    bool set_pending_run_format(const idoc::model::RunProperties& props);
    void clear_pending_run_format();
    const std::optional<idoc::model::RunProperties>& pending_run_format() const { return pending_run_props_; }

    bool create_or_replace_style(const idoc::model::StyleDefinition& style);
    bool delete_style(const std::string& style_id);
    const idoc::model::StyleDefinition* find_style(const std::string& style_id) const;
    std::vector<idoc::resolve::StyleDiagnostic> validate_styles() const;

    bool create_or_replace_numbering(const idoc::model::AbstractNum& abstract_num);
    bool create_or_replace_numbering_instance(const idoc::model::NumberingInstance& instance);
    bool apply_list(const std::string& instance_id, int32_t level);
    bool clear_list();
    std::optional<idoc::resolve::ResolvedNumbering> resolved_numbering() const;

    // Batch 4: tables, images and framework-independent floating objects.
    std::optional<std::string> insert_table(uint32_t rows, uint32_t columns, uint32_t preferred_width_twips = 0);
    bool add_table_row(const std::string& table_id, bool header_row = false);
    bool add_table_column(const std::string& table_id, uint32_t width_twips = 0);
    bool delete_table_row(const std::string& table_id, std::size_t row_index);
    // Removes a whole table (its anchor in the story, the table and its cell paragraphs); the caret goes to the
    // paragraph before it (or after it when the table opens the story).
    bool delete_table(const std::string& table_id);
    bool delete_table_column(const std::string& table_id, std::size_t column_index);
    bool merge_table_cells(const std::string& table_id, std::size_t row_index, std::size_t first_column, std::size_t second_column);
    bool set_table_layout(const std::string& table_id, idoc::model::LayoutAlgorithm layout);
    bool set_table_repeat_header(const std::string& table_id, bool repeat);
    bool insert_image(const std::string& resource_id, uint32_t width_twips, uint32_t height_twips);
    bool resize_inline_image(const std::string& resource_id, uint32_t width_twips, uint32_t height_twips);
    std::optional<std::string> create_floating_image(const std::string& resource_id, uint32_t width_twips, uint32_t height_twips, idoc::model::WrapMode wrap = idoc::model::WrapMode::kSquare);
    std::optional<std::string> create_shape(idoc::model::ShapeType shape, uint32_t width_twips, uint32_t height_twips);
    bool move_object(const std::string& object_id, int32_t x_twips, int32_t y_twips);
    bool resize_object(const std::string& object_id, uint32_t width_twips, uint32_t height_twips);
    bool set_object_wrap(const std::string& object_id, idoc::model::WrapMode wrap);
    bool set_object_position(const std::string& object_id, const idoc::model::ObjectPosition& position);
    bool set_object_rotation(const std::string& object_id, int32_t rotation_tenths_degree);
    bool set_object_fill(const std::string& object_id, const std::optional<idoc::model::Color>& fill);
    bool set_object_line(const std::string& object_id, const std::optional<idoc::model::Color>& line, uint32_t width_eighth_pt = 0);
    bool set_object_alt_text(const std::string& object_id, const std::optional<std::string>& alt_text);
    bool set_object_lock(const std::string& object_id, bool locked);
    bool set_object_hidden(const std::string& object_id, bool hidden);
    bool create_text_box(const std::string& text, uint32_t width_twips, uint32_t height_twips);
    bool delete_object(const std::string& object_id);

    // Table/cell formatting. All mutations are transactional and address cells by stable IDs.
    bool set_table_properties(const std::string& table_id, const idoc::model::TableProperties& properties);
    bool set_table_cell_format(const std::string& table_id, std::size_t row_index, std::size_t column_index,
                               const std::optional<idoc::model::Shading>& shading,
                               const std::optional<idoc::model::BorderSet>& borders,
                               idoc::model::CellVerticalAlign vertical_align);
    bool set_table_cell_margins(const std::string& table_id, std::size_t row_index, std::size_t column_index,
                                uint32_t top, uint32_t right, uint32_t bottom, uint32_t left);
    bool set_table_row_properties(const std::string& table_id, std::size_t row_index,
                                  bool cant_split, std::optional<uint32_t> height_twips, bool exact_height);
    const idoc::model::DocumentObjects* objects() const { return objects_; }
    const idoc::model::Styles* styles() const { return styles_; }
    const idoc::model::NumberingDefinitions* numbering() const { return numbering_; }

    // Transactional undo/redo. Each public mutation is one undo unit.
    bool undo();
    bool redo();
    void clear_history();
    /// Combines the newest `count` undo steps into one (e.g. the keystrokes of a typed word), so a single Undo
    /// reverts them all. Returns false (and changes nothing) inside an edit group or with fewer steps.
    bool merge_undo_steps(std::size_t count, const std::string& change_id = "typing");
    std::size_t undo_count() const { return undo_stack_.size(); }
    std::size_t redo_count() const { return redo_stack_.size(); }

    // Rebuild stable-ID lookup after external document mutations.
    void refresh_index();

    // Public transaction gateway for mutations implemented outside the core
    // editor command set (annotations, fields, and future document services).
    // Every mutation entering through this gateway receives the same atomic
    // undo/redo, rollback, generation, and invalidation semantics as native
    // editing commands.
    bool run_transaction(const std::function<bool()>& operation,
                         idoc::model::DocumentChangeKind change_kind = idoc::model::DocumentChangeKind::kContent,
                         const std::string& change_id = {});

private:
    idoc::model::DocumentContent& content_;
    idoc::model::Sections& sections_;
    idoc::model::Tables* tables_ = nullptr;
    idoc::model::DocumentObjects* objects_ = nullptr;
    idoc::model::ResourceIndex* resources_ = nullptr;
    idoc::model::BookmarksHyperlinks* bookmarks_hyperlinks_ = nullptr;
    idoc::model::DocumentState* state_ = nullptr;
    idoc::model::FootnotesEndnotes* notes_ = nullptr;
    idoc::model::Comments* comments_ = nullptr;
    idoc::model::Styles* styles_ = nullptr;
    idoc::model::NumberingDefinitions* numbering_ = nullptr;
    idoc::model::Fields* fields_ = nullptr;
    idoc::model::RevisionLog* revision_log_ = nullptr;
    std::optional<idoc::model::RunProperties> pending_run_props_;
    idoc::model::DocumentIndex index_;
    idoc::model::DocumentCursor cursor_;
    CaretNavigationState caret_navigation_;
    uint64_t id_counter_ = 1;
    std::vector<EditorChangeSet> undo_stack_;
    std::vector<EditorChangeSet> redo_stack_;
    std::size_t undo_limit_ = 0;

    // Active composite transaction state. The snapshot is a rollback boundary
    // only; it is converted into one delta when the outermost group commits.
    std::size_t edit_group_depth_ = 0;
    std::optional<EditorSnapshot> edit_group_before_;
    idoc::model::DocumentChangeKind edit_group_change_kind_ = idoc::model::DocumentChangeKind::kContent;
    std::string edit_group_change_id_;
    bool edit_group_changed_ = false;
    idoc::model::DocumentGraph graph_;
    idoc::model::MutableStoryRegistry stories_;

    EditorSnapshot snapshot() const;
    void restore(const EditorSnapshot& snapshot);
    static EditorChangeSet build_editor_change_set(const EditorSnapshot& before, const EditorSnapshot& after,
                                                   const idoc::model::DocumentChangeSet& metadata);
    bool apply_change_set(const EditorChangeSet& change, bool forward);
    bool transaction(const std::function<bool()>& operation);
    void trim_history();
    bool commit_edit_group();

    static std::vector<idoc::layout::unicode::ByteRange> grapheme_ranges(const std::string& text);
    static bool is_word_codepoint(char32_t cp);
    static bool is_sentence_terminator(char32_t cp);
    static std::size_t byte_to_codepoint_offset(const std::string& text, std::size_t byte_offset);

    std::string new_id(const char* prefix);
    idoc::model::Table* mutable_table(const std::string& id);
    idoc::model::Cell* mutable_cell(const std::string& table_id, std::size_t row_index, std::size_t column_index);
    idoc::model::DocumentObject* mutable_object(const std::string& id);
    idoc::model::Paragraph* mutable_paragraph(const std::string& id);
    const idoc::model::Paragraph* paragraph(const std::string& id) const;
    std::vector<idoc::model::ContentRef>* mutable_story_content(const idoc::model::StoryLocation& story);
    const std::vector<idoc::model::ContentRef>* story_content(const idoc::model::StoryLocation& story) const;

    bool position_to_offset(const idoc::model::DocumentPosition& p, std::size_t& out) const;
    idoc::model::DocumentPosition position_at_offset(const idoc::model::StoryLocation& story,
                                                     const idoc::model::Paragraph& paragraph,
                                                     std::size_t offset,
                                                     idoc::model::PositionAffinity affinity = idoc::model::PositionAffinity::kDownstream) const;
    std::vector<std::string> paragraph_ids_in_story(const idoc::model::StoryLocation& story) const;
    std::optional<std::size_t> paragraph_index_in_story(const idoc::model::StoryLocation& story,
                                                         const std::string& paragraph_id) const;
    bool set_cursor_offset(const idoc::model::StoryLocation& story, const std::string& paragraph_id,
                           std::size_t offset, bool extend_selection, idoc::model::PositionAffinity affinity = idoc::model::PositionAffinity::kDownstream);

    bool insert_text_at(idoc::model::Paragraph& paragraph, std::size_t offset, const std::string& utf8);
    bool insert_run_at(idoc::model::Paragraph& paragraph, std::size_t offset, const idoc::model::Run& source);
    bool split_paragraph_at(const idoc::model::StoryLocation& story, const std::string& paragraph_id, std::size_t offset,
                            std::string* new_paragraph_id = nullptr);
    bool erase_range(const idoc::model::NormalizedSelection& selection);
    bool delete_selection_internal();
    ClipboardPayload copy_selection(const idoc::model::NormalizedSelection& selection) const;
    bool paste_fragment(const ClipboardPayload& payload);
    bool apply_run_format_to_selection(const idoc::model::NormalizedSelection& selection, const idoc::model::RunProperties& patch);
    bool apply_paragraph_format_to_selection(const idoc::model::NormalizedSelection& selection, const idoc::model::ParagraphProperties& patch);
    bool split_run_at(idoc::model::Paragraph& paragraph, std::size_t offset);
    std::vector<std::string> paragraph_ids_between(const idoc::model::NormalizedSelection& selection) const;
    void prune_unreferenced_paragraphs();
    static void merge_run_properties(idoc::model::RunProperties& target, const idoc::model::RunProperties& patch);
    static void merge_paragraph_properties(idoc::model::ParagraphProperties& target, const idoc::model::ParagraphProperties& patch);
    static bool is_empty_run_properties(const idoc::model::RunProperties& props);

    static std::string trim_word_left(const std::string& text, std::size_t offset, std::size_t* start);
    static bool is_word_char(unsigned char c);
};

} // namespace idoc::editor
