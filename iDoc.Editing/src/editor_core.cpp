// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
// DocumentEditor: lookups, identity and cursor placement.
// Shared helpers live in editor_internal.hpp.

#include "editor_internal.hpp"

namespace idoc::editor {
using namespace idoc::model;
using namespace detail;

DocumentEditor::DocumentEditor(DocumentContent& content, Sections& sections,
                               Tables* tables, FootnotesEndnotes* notes, Comments* comments,
                               Styles* styles, NumberingDefinitions* numbering, DocumentObjects* objects, ResourceIndex* resources,
                               DocumentState* state, Fields* fields, RevisionLog* revision_log, BookmarksHyperlinks* bookmarks_hyperlinks)
    : content_(content), sections_(sections), tables_(tables), objects_(objects), resources_(resources),
      bookmarks_hyperlinks_(bookmarks_hyperlinks), state_(state), notes_(notes), comments_(comments),
      styles_(styles), numbering_(numbering), fields_(fields), revision_log_(revision_log), graph_(index_),
      stories_(sections_, tables_, notes_, comments_) {
    // Legacy DocumentContent is still accepted as a main-story source.
    // Materialize a canonical main section when callers provide paragraphs
    // without Sections, so cursor validation and story traversal use the same
    // logical-story registry as fully sectioned documents.
    if (sections_.sections.empty() && !content_.paragraphs.empty()) {
        Section main;
        main.section_id = "main";
        for (const auto& paragraph : content_.paragraphs)
            main.content.push_back(ContentRef{ContentType::kParagraph, paragraph.paragraph_id});
        sections_.sections.push_back(std::move(main));
    }
    refresh_index();
    if (!sections_.sections.empty()) {
        const auto& s = sections_.sections.front();
        StoryLocation story{StoryContainer::kSection, s.section_id};
        auto ids = paragraph_ids_in_story(story);
        if (!ids.empty()) cursor_.position = DocumentPosition::paragraph_start(story, ids.front());
    } else if (!content_.paragraphs.empty()) {
        StoryLocation story{StoryContainer::kSection, ""};
        cursor_.position = DocumentPosition::paragraph_start(story, content_.paragraphs.front().paragraph_id);
    }
}

void DocumentEditor::refresh_index() {
    index_.reset(&content_, tables_, notes_, numbering_, styles_, fields_, comments_, bookmarks_hyperlinks_, resources_, revision_log_, &sections_);
    graph_.refresh();
    if (!index_.is_valid_position(cursor_.position)) {
        if (!sections_.sections.empty()) {
            StoryLocation story{StoryContainer::kSection, sections_.sections.front().section_id};
            auto ids = paragraph_ids_in_story(story);
            if (!ids.empty()) cursor_.position = DocumentPosition::paragraph_start(story, ids.front());
        }
    } else {
        cursor_.position = index_.clamp_position(cursor_.position);
    }
    if (cursor_.anchor) {
        if (!index_.is_valid_position(*cursor_.anchor)) {
            cursor_.anchor.reset();
        } else {
            *cursor_.anchor = index_.clamp_position(*cursor_.anchor);
            if (!index_.same_story(*cursor_.anchor, cursor_.position)) cursor_.anchor.reset();
        }
    }
}

void DocumentEditor::set_cursor(const DocumentCursor& cursor) {
    cursor_ = cursor;
    cursor_.position = index_.clamp_position(cursor_.position);
    if (cursor_.anchor) *cursor_.anchor = index_.clamp_position(*cursor_.anchor);
    if (cursor_.anchor && !index_.same_story(*cursor_.anchor, cursor_.position)) cursor_.anchor.reset();
}

std::string DocumentEditor::new_id(const char* prefix) {
    for (;;) {
        std::string id = std::string(prefix) + std::to_string(id_counter_++);
        if (!index_.has_any_id(id)) return id;
    }
}

Paragraph* DocumentEditor::mutable_paragraph(const std::string& id) {
    for (auto& p : content_.paragraphs) if (p.paragraph_id == id) return &p;
    return nullptr;
}

Table* DocumentEditor::mutable_table(const std::string& id) {
    if (!tables_) return nullptr;
    for (auto& t : tables_->tables) if (t.table_id == id) return &t;
    return nullptr;
}

Cell* DocumentEditor::mutable_cell(const std::string& table_id, std::size_t row_index, std::size_t column_index) {
    auto* t = mutable_table(table_id);
    if (!t || row_index >= t->rows.size()) return nullptr;
    auto& row = t->rows[row_index];
    if (column_index >= row.cells.size()) return nullptr;
    return &row.cells[column_index];
}

DocumentObject* DocumentEditor::mutable_object(const std::string& id) {
    if (!objects_) return nullptr;
    for (auto& o : objects_->objects) if (o.object_id == id) return &o;
    return nullptr;
}

const Paragraph* DocumentEditor::paragraph(const std::string& id) const {
    for (const auto& p : content_.paragraphs) if (p.paragraph_id == id) return &p;
    return nullptr;
}

std::vector<ContentRef>* DocumentEditor::mutable_story_content(const StoryLocation& story) {
    return stories_.content(StoryId{story.container, story.owner_id}, true);
}

const std::vector<ContentRef>* DocumentEditor::story_content(const StoryLocation& story) const {
    // The mutable registry is a shared logical-story resolver; this const path
    // never requests creation and therefore cannot mutate optional stories.
    return stories_.content(StoryId{story.container, story.owner_id});
}

std::vector<std::string> DocumentEditor::paragraph_ids_in_story(const StoryLocation& story) const {
    std::vector<std::string> ids;
    const auto* refs = story_content(story);
    if (!refs) return ids;
    for (const auto& ref : *refs) if (ref.type == ContentType::kParagraph) ids.push_back(ref.content_id);
    return ids;
}

std::optional<std::size_t> DocumentEditor::paragraph_index_in_story(const StoryLocation& story,
                                                                     const std::string& paragraph_id) const {
    auto ids = paragraph_ids_in_story(story);
    for (std::size_t i = 0; i < ids.size(); ++i) if (ids[i] == paragraph_id) return i;
    return std::nullopt;
}

bool DocumentEditor::position_to_offset(const DocumentPosition& p, std::size_t& out) const {
    if (!index_.is_valid_position(p)) return false;
    const auto* para = paragraph(p.paragraph_id);
    if (!para) return false;
    if (!p.run_id) {
        out = p.affinity == PositionAffinity::kUpstream ? paragraph_length(*para) : 0;
        return true;
    }
    std::size_t total = 0;
    for (const auto& r : para->runs) {
        if (r.run_id == *p.run_id) {
            out = total + std::min(p.offset, utf8_codepoint_length(r.text));
            return true;
        }
        total += utf8_codepoint_length(r.text);
    }
    return false;
}

DocumentPosition DocumentEditor::position_at_offset(const StoryLocation& story, const Paragraph& para,
                                                     std::size_t offset, PositionAffinity affinity) const {
    const std::size_t total_len = paragraph_length(para);
    offset = std::min(offset, total_len);
    if (para.runs.empty()) return DocumentPosition::paragraph_start(story, para.paragraph_id);

    std::size_t local = 0;
    const std::size_t i = run_index_for_offset(para, offset, local, affinity);
    if (i >= para.runs.size()) return DocumentPosition::paragraph_end(story, para.paragraph_id);
    return DocumentPosition::in_run(story, para.paragraph_id, para.runs[i].run_id, local, affinity);
}

bool DocumentEditor::set_cursor_offset(const StoryLocation& story, const std::string& paragraph_id,
                                        std::size_t offset, bool extend_selection, PositionAffinity affinity) {
    const auto* p = paragraph(paragraph_id);
    if (!p) return false;
    DocumentPosition next = position_at_offset(story, *p, offset, affinity);
    if (extend_selection) cursor_.extend_to(next);
    else cursor_.set_position(next);
    return true;
}

std::size_t DocumentEditor::utf8_codepoint_length(const std::string& text) {
    std::size_t i = 0, count = 0;
    while (i < text.size()) { idoc::layout::unicode::decode_next(text, i); ++count; }
    return count;
}

} // namespace idoc::editor
