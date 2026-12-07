// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
// Canonical logical-story registry and mutable story gateway. Wave 31.
// All logical story kinds resolve through this service; callers do not need
// per-container switch statements.

#include "idoc/model/story.hpp"
#include "idoc/model/sections.hpp"
#include "idoc/model/annotations.hpp"
#include "idoc/model/tables.hpp"

#include <optional>
#include <vector>

namespace idoc::model {

class DocumentIndex;

class StoryRegistry {
public:
    explicit StoryRegistry(const DocumentIndex& index) : index_(index) {}

    std::vector<StoryDescriptor> all() const;
    std::optional<StoryDescriptor> find(const StoryId& id) const;
    const std::vector<ContentRef>* content(const StoryId& id) const;

    static StoryId section_body(const std::string& id) { return {StoryKind::kSectionBody, id}; }
    static StoryId header_default(const std::string& id) { return {StoryKind::kHeaderDefault, id}; }
    static StoryId header_first(const std::string& id) { return {StoryKind::kHeaderFirst, id}; }
    static StoryId header_even(const std::string& id) { return {StoryKind::kHeaderEven, id}; }
    static StoryId footer_default(const std::string& id) { return {StoryKind::kFooterDefault, id}; }
    static StoryId footer_first(const std::string& id) { return {StoryKind::kFooterFirst, id}; }
    static StoryId footer_even(const std::string& id) { return {StoryKind::kFooterEven, id}; }
    static StoryId table_cell(const std::string& id) { return {StoryKind::kTableCell, id}; }
    static StoryId footnote(const std::string& id) { return {StoryKind::kFootnote, id}; }
    static StoryId endnote(const std::string& id) { return {StoryKind::kEndnote, id}; }
    static StoryId comment(const std::string& id) { return {StoryKind::kComment, id}; }

private:
    const DocumentIndex& index_;
};

// Mutable counterpart used by editing/document services. Optional headers and
// footers are created only when a mutation explicitly requests them.
class MutableStoryRegistry {
public:
    MutableStoryRegistry(Sections& sections, Tables* tables, FootnotesEndnotes* notes,
                         Comments* comments)
        : sections_(sections), tables_(tables), notes_(notes), comments_(comments) {}

    std::vector<StoryDescriptor> all() const;
    std::optional<StoryDescriptor> find(const StoryId& id, bool create_optional = false);
    std::optional<StoryDescriptor> find(const StoryId& id) const;
    std::vector<ContentRef>* content(const StoryId& id, bool create_optional = false);
    const std::vector<ContentRef>* content(const StoryId& id) const;

private:
    Sections& sections_;
    Tables* tables_ = nullptr;
    FootnotesEndnotes* notes_ = nullptr;
    Comments* comments_ = nullptr;
};

} // namespace idoc::model
