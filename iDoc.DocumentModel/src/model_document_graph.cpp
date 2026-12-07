// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/model/document_graph.hpp"
#include <algorithm>

namespace idoc::model {

void DocumentGraph::add_edge(const DocumentNodeHandle& parent, const DocumentNodeHandle& child) {
    if (parent.empty() || child.empty()) return;
    auto& parents = parents_[child];
    if (std::find(parents.begin(), parents.end(), parent) == parents.end()) parents.push_back(parent);
    auto& children = children_[parent];
    if (std::find(children.begin(), children.end(), child) == children.end()) children.push_back(child);
}

void DocumentGraph::refresh() {
    index_.ensure_fresh();
    parents_.clear();
    children_.clear();
    ++generation_;
    indexed_generation_ = index_.generation();

    if (index_.sections) {
        for (const auto& section : index_.sections->sections) {
            const auto sh = section_handle(section.section_id);
            for (const auto& ref : section.content) {
                const auto child = ref.type == ContentType::kParagraph
                    ? paragraph_handle(ref.content_id) : table_handle(ref.content_id);
                add_edge(sh, child);
            }
            const auto add_header_footer = [&](const std::optional<HeaderFooterContent>& content) {
                if (!content) return;
                for (const auto& ref : content->content) {
                    const auto child = ref.type == ContentType::kParagraph
                        ? paragraph_handle(ref.content_id) : table_handle(ref.content_id);
                    add_edge(sh, child);
                }
            };
            add_header_footer(section.headers.default_);
            add_header_footer(section.headers.first);
            add_header_footer(section.headers.even);
            add_header_footer(section.footers.default_);
            add_header_footer(section.footers.first);
            add_header_footer(section.footers.even);
        }
    }

    if (index_.tables) {
        for (const auto& table : index_.tables->tables) {
            const auto th = table_handle(table.table_id);
            for (const auto& row : table.rows) {
                const auto rh = row_handle(row.row_id);
                add_edge(th, rh);
                for (const auto& cell : row.cells) {
                    const auto ch = cell_handle(cell.cell_id);
                    add_edge(rh, ch);
                    for (const auto& ref : cell.content) {
                        const auto child = ref.type == ContentType::kParagraph
                            ? paragraph_handle(ref.content_id) : table_handle(ref.content_id);
                        add_edge(ch, child);
                    }
                }
            }
        }
    }

    if (index_.document_content) {
        for (const auto& paragraph : index_.document_content->paragraphs) {
            const auto ph = paragraph_handle(paragraph.paragraph_id);
            for (const auto& run : paragraph.runs)
                add_edge(ph, {DocumentNodeKind::kRun, run.run_id});
        }
    }
    if (index_.comments) {
        for (const auto& paragraph : index_.comments->content.paragraphs) {
            const auto ph = paragraph_handle(paragraph.paragraph_id);
            for (const auto& run : paragraph.runs)
                add_edge(ph, {DocumentNodeKind::kRun, run.run_id});
        }
        for (const auto& comment : index_.comments->comments) {
            const auto ch = DocumentNodeHandle{DocumentNodeKind::kComment, comment.comment_id};
            for (const auto& ref : comment.content) {
                const auto child = ref.type == ContentType::kParagraph
                    ? paragraph_handle(ref.content_id) : table_handle(ref.content_id);
                add_edge(ch, child);
            }
        }
    }
    if (index_.notes) {
        for (const auto& note : index_.notes->footnotes) {
            const auto nh = DocumentNodeHandle{DocumentNodeKind::kFootnote, note.note_id};
            for (const auto& ref : note.content)
                add_edge(nh, ref.type == ContentType::kParagraph ? paragraph_handle(ref.content_id) : table_handle(ref.content_id));
        }
        for (const auto& note : index_.notes->endnotes) {
            const auto nh = DocumentNodeHandle{DocumentNodeKind::kEndnote, note.note_id};
            for (const auto& ref : note.content)
                add_edge(nh, ref.type == ContentType::kParagraph ? paragraph_handle(ref.content_id) : table_handle(ref.content_id));
        }
    }
}

void DocumentGraph::ensure_current() const {
    index_.ensure_fresh();
    if (indexed_generation_ != index_.generation()) const_cast<DocumentGraph*>(this)->refresh();
}

bool DocumentGraph::contains(const DocumentNodeHandle& handle) const {
    ensure_current();
    if (handle.empty()) return false;
    switch (handle.kind) {
        case DocumentNodeKind::kParagraph: return index_.find_paragraph(handle.id) != nullptr;
        case DocumentNodeKind::kRun: return index_.find_run(handle.id) != nullptr;
        case DocumentNodeKind::kTable: return index_.find_table(handle.id) != nullptr;
        case DocumentNodeKind::kRow: return index_.find_row(handle.id) != nullptr;
        case DocumentNodeKind::kCell: return index_.find_cell(handle.id) != nullptr;
        case DocumentNodeKind::kSection: return index_.find_section(handle.id) != nullptr;
        case DocumentNodeKind::kStyle: return index_.find_style(handle.id) != nullptr;
        case DocumentNodeKind::kAbstractNumbering: return index_.find_abstract_num(handle.id) != nullptr;
        case DocumentNodeKind::kNumberingInstance: return index_.find_numbering_instance(handle.id) != nullptr;
        case DocumentNodeKind::kField: return index_.find_field(handle.id) != nullptr;
        case DocumentNodeKind::kFootnote: return index_.find_footnote(handle.id) != nullptr;
        case DocumentNodeKind::kEndnote: return index_.find_endnote(handle.id) != nullptr;
        case DocumentNodeKind::kComment: return index_.find_comment(handle.id) != nullptr;
        case DocumentNodeKind::kBookmark: return index_.find_bookmark(handle.id) != nullptr;
        case DocumentNodeKind::kHyperlink: return index_.find_hyperlink(handle.id) != nullptr;
        case DocumentNodeKind::kResource: return index_.find_resource(handle.id) != nullptr;
        case DocumentNodeKind::kRevision: return index_.find_revision(handle.id) != nullptr;
        case DocumentNodeKind::kObject: return index_.find_object(handle.id) != nullptr;
    }
    return false;
}

std::optional<DocumentNodeHandle> DocumentGraph::parent_of(const DocumentNodeHandle& handle) const {
    ensure_current();
    auto it = parents_.find(handle);
    return it == parents_.end() || it->second.empty() ? std::nullopt : std::optional<DocumentNodeHandle>(it->second.front());
}

std::vector<DocumentNodeHandle> DocumentGraph::parents_of(const DocumentNodeHandle& handle) const {
    ensure_current();
    auto it = parents_.find(handle);
    return it == parents_.end() ? std::vector<DocumentNodeHandle>{} : it->second;
}

std::vector<DocumentNodeHandle> DocumentGraph::children_of(const DocumentNodeHandle& handle) const {
    ensure_current();
    auto it = children_.find(handle);
    return it == children_.end() ? std::vector<DocumentNodeHandle>{} : it->second;
}

} // namespace idoc::model
