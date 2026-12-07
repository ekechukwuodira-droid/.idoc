// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/model/story_registry.hpp"
#include "idoc/model/document_index.hpp"

namespace idoc::model {
namespace {
StoryDescriptor make(StoryKind kind, const std::string& owner, const std::vector<ContentRef>* content, bool editable = true) {
    return StoryDescriptor{StoryId{kind, owner}, content, editable, content != nullptr};
}
}

std::vector<StoryDescriptor> StoryRegistry::all() const {
    std::vector<StoryDescriptor> out;
    index_.ensure_fresh();
    if (!index_.sections) return out;
    for (const auto& section : index_.sections->sections) {
        out.push_back(make(StoryKind::kSectionBody, section.section_id, &section.content));
        const auto add_hf = [&](const HeaderFooterSet& set, bool header) {
            if (set.default_) out.push_back(make(header ? StoryKind::kHeaderDefault : StoryKind::kFooterDefault,
                                                section.section_id, &set.default_->content));
            if (set.first) out.push_back(make(header ? StoryKind::kHeaderFirst : StoryKind::kFooterFirst,
                                             section.section_id, &set.first->content));
            if (set.even) out.push_back(make(header ? StoryKind::kHeaderEven : StoryKind::kFooterEven,
                                            section.section_id, &set.even->content));
        };
        add_hf(section.headers, true);
        add_hf(section.footers, false);
    }
    if (index_.tables) {
        for (const auto& table : index_.tables->tables)
            for (const auto& row : table.rows)
                for (const auto& cell : row.cells)
                    out.push_back(make(StoryKind::kTableCell, cell.cell_id, &cell.content));
    }
    if (index_.notes) {
        for (const auto& note : index_.notes->footnotes)
            out.push_back(make(StoryKind::kFootnote, note.note_id, &note.content));
        for (const auto& note : index_.notes->endnotes)
            out.push_back(make(StoryKind::kEndnote, note.note_id, &note.content));
    }
    if (index_.comments) {
        for (const auto& comment : index_.comments->comments)
            out.push_back(make(StoryKind::kComment, comment.comment_id, &comment.content));
    }
    return out;
}

std::optional<StoryDescriptor> StoryRegistry::find(const StoryId& id) const {
    for (const auto& story : all()) if (story.id == id) return story;
    return std::nullopt;
}

const std::vector<ContentRef>* StoryRegistry::content(const StoryId& id) const {
    auto found = find(id);
    return found ? found->content : nullptr;
}

std::vector<StoryDescriptor> MutableStoryRegistry::all() const {
    std::vector<StoryDescriptor> out;
    for (const auto& section : sections_.sections) {
        out.push_back(make(StoryKind::kSectionBody, section.section_id, &section.content));
        const auto add_hf = [&](const HeaderFooterSet& set, bool header) {
            if (set.default_) out.push_back(make(header ? StoryKind::kHeaderDefault : StoryKind::kFooterDefault,
                                                section.section_id, &set.default_->content));
            if (set.first) out.push_back(make(header ? StoryKind::kHeaderFirst : StoryKind::kFooterFirst,
                                             section.section_id, &set.first->content));
            if (set.even) out.push_back(make(header ? StoryKind::kHeaderEven : StoryKind::kFooterEven,
                                            section.section_id, &set.even->content));
        };
        add_hf(section.headers, true);
        add_hf(section.footers, false);
    }
    if (tables_) for (auto& table : tables_->tables) for (auto& row : table.rows) for (auto& cell : row.cells)
        out.push_back(make(StoryKind::kTableCell, cell.cell_id, &cell.content));
    if (notes_) {
        for (auto& note : notes_->footnotes) out.push_back(make(StoryKind::kFootnote, note.note_id, &note.content));
        for (auto& note : notes_->endnotes) out.push_back(make(StoryKind::kEndnote, note.note_id, &note.content));
    }
    if (comments_) for (auto& comment : comments_->comments)
        out.push_back(make(StoryKind::kComment, comment.comment_id, &comment.content));
    return out;
}

std::optional<StoryDescriptor> MutableStoryRegistry::find(const StoryId& id, bool create_optional) {
    for (const auto& story : all()) if (story.id == id) return story;
    if (!create_optional) return std::nullopt;
    if (id.owner_id.empty()) return std::nullopt;
    if (id.kind == StoryKind::kHeaderDefault || id.kind == StoryKind::kHeaderFirst || id.kind == StoryKind::kHeaderEven ||
        id.kind == StoryKind::kFooterDefault || id.kind == StoryKind::kFooterFirst || id.kind == StoryKind::kFooterEven) {
        for (auto& section : sections_.sections) if (section.section_id == id.owner_id) {
            HeaderFooterSet* set = id.kind == StoryKind::kHeaderDefault || id.kind == StoryKind::kHeaderFirst || id.kind == StoryKind::kHeaderEven ? &section.headers : &section.footers;
            std::optional<HeaderFooterContent>* slot = nullptr;
            if (id.kind == StoryKind::kHeaderDefault || id.kind == StoryKind::kFooterDefault) slot = &set->default_;
            else if (id.kind == StoryKind::kHeaderFirst || id.kind == StoryKind::kFooterFirst) slot = &set->first;
            else slot = &set->even;
            if (!*slot) *slot = HeaderFooterContent{};
            return make(id.kind, id.owner_id, &(*slot)->content);
        }
    }
    return std::nullopt;
}

std::optional<StoryDescriptor> MutableStoryRegistry::find(const StoryId& id) const {
    for (const auto& story : all()) if (story.id == id) return story;
    return std::nullopt;
}

std::vector<ContentRef>* MutableStoryRegistry::content(const StoryId& id, bool create_optional) {
    auto found = find(id, create_optional);
    return found ? const_cast<std::vector<ContentRef>*>(found->content) : nullptr;
}

const std::vector<ContentRef>* MutableStoryRegistry::content(const StoryId& id) const {
    auto found = find(id);
    return found ? found->content : nullptr;
}

} // namespace idoc::model
