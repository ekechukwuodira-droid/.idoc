// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once

#include "idoc/model/document_index.hpp"
#include "idoc/model/document_validator.hpp"
#include "idoc/model/story_registry.hpp"
#include "idoc/model/fields.hpp"
#include "idoc/model/layout_cache.hpp"
#include "idoc/model/paragraph.hpp"
#include "idoc/model/styles.hpp"
#include "idoc/model/numbering.hpp"
#include "idoc/resolve/numbering_resolver.hpp"
#include "idoc/resolve/style_resolver.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace idoc::resolve {

struct SemanticDiagnostic {
    enum class Severity : uint8_t { kWarning = 0, kError = 1 };
    Severity severity = Severity::kError;
    std::string domain;
    std::string id;
    std::string message;
};

struct ResolvedSectionSemantics {
    std::size_t ordinal = 0;
    model::Size2D effective_page_size;
    bool has_default_header = false;
    bool has_first_header = false;
    bool has_even_header = false;
    bool has_default_footer = false;
    bool has_first_footer = false;
    bool has_even_footer = false;
    std::size_t top_level_content_count = 0;
};

struct ResolvedAnchorSemantics {
    std::string id;
    std::string start_run_id;
    std::string end_run_id;
    std::string start_paragraph_id;
    std::string end_paragraph_id;
};

struct ResolvedObjectSemantics {
    std::string object_id;
    std::string anchor_paragraph_id;
    std::string section_id;
    bool anchored = false;
};

struct ResolvedRevisionSemantics {
    std::string revision_id;
    std::string target_run_id;
    std::string target_paragraph_id;
    bool target_resolved = false;
};

struct ResolvedFieldSemantics {
    std::string field_id;
    std::string owner_paragraph_id;
    std::vector<std::string> referenced_ids;
};

struct ResolvedCommentSemantics {
    std::string comment_id;
    std::string anchor_paragraph_id;
    std::string end_paragraph_id;
    std::string parent_comment_id;
    bool resolved = false;
};

struct ResolvedNoteSemantics {
    std::string note_id;
    model::NoteKind kind = model::NoteKind::kFootnote;
    std::size_t content_count = 0;
};

struct SemanticSnapshot {
    uint64_t index_generation = 0;
    std::unordered_map<std::string, ResolvedParagraphFormat> paragraphs;
    std::unordered_map<std::string, ResolvedRunFormat> runs;
    std::unordered_map<std::string, ResolvedNumbering> numbering;
    std::unordered_map<std::string, ResolvedSectionSemantics> sections;
    std::unordered_map<std::string, ResolvedAnchorSemantics> bookmarks;
    std::unordered_map<std::string, ResolvedAnchorSemantics> hyperlinks;
    std::unordered_map<std::string, ResolvedObjectSemantics> objects;
    std::unordered_map<std::string, ResolvedRevisionSemantics> revisions;
    std::unordered_map<std::string, ResolvedFieldSemantics> fields;
    std::unordered_map<std::string, ResolvedCommentSemantics> comments;
    std::unordered_map<std::string, ResolvedNoteSemantics> notes;
    std::vector<model::ValidationIssue> validation;
    std::vector<SemanticDiagnostic> diagnostics;

    bool valid() const {
        for (const auto& d : diagnostics) if (d.severity == SemanticDiagnostic::Severity::kError) return false;
        return true;
    }
};

// Canonical semantic pass. It resolves authored references into deterministic
// derived values without changing the document's authored model. The pass is
// safe to rerun after any mutation; callers must rebuild/refresh DocumentIndex
// through its normal freshness contract first.
class SemanticResolver {
public:
    explicit SemanticResolver(const model::DocumentIndex& index) : index_(&index) {}
    explicit SemanticResolver(model::DocumentIndex&&) = delete; // borrowed; no temporaries

    SemanticSnapshot build() const;

    // Complete document-semantic pass. This is the canonical bridge between
    // authored model objects and downstream editing/layout/persistence. It
    // includes every story-aware structural domain, not just paragraph style
    // and numbering resolution.
    SemanticSnapshot build_complete() const;

    // Refresh field cached display values from the current layout. This is a
    // derived-data operation and never changes field definitions or references.
    bool resolve_fields(model::Fields& fields, const model::LayoutCache& cache) const;

private:
    void collect_reference_diagnostics(SemanticSnapshot& out) const;
    const model::DocumentIndex* index_ = nullptr;
};

} // namespace idoc::resolve
