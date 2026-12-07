// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include "idoc/layout/layout_paginator.hpp"
#include "idoc/layout/layout_fragment.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace idoc::layout {

struct LayoutFlow {
    std::vector<LayoutObjectId> blocks;
    std::vector<LayoutObjectId> tables;
    std::vector<LayoutObjectId> objects;
    std::vector<LayoutObjectId> notes;
};

struct LayoutConstraints {
    uint32_t max_nested_depth = 8;
    bool allow_table_row_split = true;
    bool allow_object_overlap = true;
    bool enforce_keep_rules = true;
};

class FlowBuilder final {
public:
    LayoutFlow build(const model::Sections& sections,
                     const model::DocumentContent& content,
                     const model::Tables& tables,
                     const model::FootnotesEndnotes& notes,
                     const model::DocumentObjects* objects = nullptr) const;
};

class ConstraintResolver final {
public:
    LayoutConstraints resolve(const LayoutFlow& flow,
                               const model::Sections& sections,
                               std::vector<std::string>& warnings) const;
};

class LayoutPublisher final {
public:
    void publish(DocumentLayoutResult& result) const;
    static LayoutFragmentTree build_fragment_tree(const DocumentLayoutResult& result);
    static bool validate_fragment_tree(const LayoutFragmentTree& tree, std::string* error = nullptr);
    // Wave A: validates page ordering, physical containment and continuation
    // invariants before the immutable layout snapshot is published.
    static bool validate_pagination(const DocumentLayoutResult& result, std::string* error = nullptr);
};

class LayoutPipeline final {
public:
    LayoutPipeline(const resolve::StyleResolver& resolver,
                   const TextMetrics& metrics,
                   LineBreakerOptions options = {});
    // Both collaborators are borrowed. Temporaries in either position are rejected.
    LayoutPipeline(const resolve::StyleResolver&&, const TextMetrics&, LineBreakerOptions = {}) = delete;
    LayoutPipeline(const resolve::StyleResolver&, const TextMetrics&&, LineBreakerOptions = {}) = delete;

    DocumentLayoutResult run(const model::Sections& sections,
                             const model::DocumentContent& content,
                             const model::Tables& tables,
                             const model::FootnotesEndnotes& notes,
                             ParagraphLayoutCache* paragraph_cache = nullptr,
                             const model::DocumentObjects* objects = nullptr) const;

private:
    const resolve::StyleResolver* resolver_;
    const TextMetrics* metrics_;
    LineBreakerOptions options_;
};

// Public compatibility facade. All callers continue to use LayoutEngine while
// the implementation is now explicitly Flow -> Constraints -> Pagination ->
// Publication rather than one monolithic public operation.
class LayoutEngine final {
public:
    explicit LayoutEngine(const resolve::StyleResolver& resolver,
                           const TextMetrics& metrics,
                           LineBreakerOptions options = {})
        : pipeline_(resolver, metrics, std::move(options)) {}
    // Both collaborators are borrowed. Temporaries in either position are rejected.
    LayoutEngine(const resolve::StyleResolver&&, const TextMetrics&, LineBreakerOptions = {}) = delete;
    LayoutEngine(const resolve::StyleResolver&, const TextMetrics&&, LineBreakerOptions = {}) = delete;

    DocumentLayoutResult layout(const model::Sections& sections,
                                const model::DocumentContent& content,
                                const model::Tables& tables,
                                const model::FootnotesEndnotes& notes,
                                ParagraphLayoutCache* paragraph_cache = nullptr,
                                const model::DocumentObjects* objects = nullptr) const {
        return pipeline_.run(sections, content, tables, notes, paragraph_cache, objects);
    }

    DocumentLayoutResult layout(const model::Sections& sections,
                                const model::DocumentContent& content,
                                const model::Tables& tables,
                                ParagraphLayoutCache* paragraph_cache = nullptr,
                                const model::DocumentObjects* objects = nullptr) const {
        return pipeline_.run(sections, content, tables, model::FootnotesEndnotes{}, paragraph_cache, objects);
    }

    DocumentLayoutResult layout(const model::Sections& sections,
                                const model::DocumentContent& content,
                                ParagraphLayoutCache* paragraph_cache = nullptr,
                                const model::DocumentObjects* objects = nullptr) const {
        return pipeline_.run(sections, content, model::Tables{}, model::FootnotesEndnotes{}, paragraph_cache, objects);
    }

private:
    LayoutPipeline pipeline_;
};

} // namespace idoc::layout
