// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/resolve/semantic_resolver.hpp"
#include "idoc/resolve/toc_builder.hpp"
#include "idoc/model/utf8.hpp"

#include <algorithm>
#include <unordered_set>

namespace idoc::resolve {
namespace {
void add(SemanticSnapshot& out, SemanticDiagnostic::Severity severity,
         const char* domain, const std::string& id, const std::string& message) {
    out.diagnostics.push_back({severity, domain, id, message});
}

const model::Paragraph* paragraph_for_run(const model::DocumentIndex& ix, const std::string& run_id) {
    return run_id.empty() ? nullptr : ix.paragraph_of_run(run_id);
}

void add_validation_diagnostics(SemanticSnapshot& out) {
    for (const auto& issue : out.validation) {
        add(out,
            issue.severity == model::Severity::kError ? SemanticDiagnostic::Severity::kError
                                                       : SemanticDiagnostic::Severity::kWarning,
            issue.code.c_str(), issue.subject_id, issue.message);
    }
}
}

SemanticSnapshot SemanticResolver::build() const {
    SemanticSnapshot out;
    if (!index_) {
        add(out, SemanticDiagnostic::Severity::kError, "index", {}, "SemanticResolver has no DocumentIndex");
        return out;
    }

    index_->ensure_fresh();
    out.index_generation = index_->generation();

    if (index_->styles) {
        StyleResolver resolver(*index_->styles);
        for (const auto& d : resolver.validate())
            add(out, d.error ? SemanticDiagnostic::Severity::kError : SemanticDiagnostic::Severity::kWarning,
                "style", d.style_id, d.message);

        for (const auto* p : index_->body_paragraphs_deep_in_order()) {
            out.paragraphs.emplace(p->paragraph_id, resolver.resolve_paragraph(*p));
            for (const auto& r : p->runs)
                out.runs.emplace(r.run_id, resolver.resolve_run(*p, r));
        }
    } else {
        for (const auto* p : index_->body_paragraphs_deep_in_order()) {
            out.paragraphs.emplace(p->paragraph_id, ResolvedParagraphFormat{});
            for (const auto& r : p->runs)
                out.runs.emplace(r.run_id, ResolvedRunFormat{});
        }
    }

    if (index_->numbering) {
        NumberingResolver resolver(*index_->numbering);
        const auto paragraphs = index_->body_paragraphs_deep_in_order();
        std::vector<model::Paragraph> ordered;
        ordered.reserve(paragraphs.size());
        for (const auto* p : paragraphs) ordered.push_back(*p);
        out.numbering = resolver.resolve_all(ordered, *index_);
    }

    collect_reference_diagnostics(out);
    return out;
}

SemanticSnapshot SemanticResolver::build_complete() const {
    SemanticSnapshot out = build();
    if (!index_) return out;

    index_->ensure_fresh();

    // The structural validator is the canonical integrity authority. Wave 34
    // deliberately consumes it rather than creating a second, divergent set
    // of rules for the same document domains.
    out.validation = model::validate_index(*index_);
    add_validation_diagnostics(out);

    // Complete story-wide style/run resolution. Wave 32 intentionally focused
    // on the main body; Wave 34 closes that gap by resolving every canonical
    // story through StoryRegistry.
    {
        model::Styles empty_styles;
        const model::Styles& styles = index_->styles ? *index_->styles : empty_styles;
        StyleResolver resolver(styles);
        model::StoryRegistry stories(*index_);
        for (const auto& story : stories.all()) {
            const auto paragraphs = index_->paragraphs_in_story(
                model::StoryLocation{story.id.kind, story.id.owner_id}, true);
            for (const auto* p : paragraphs) {
                out.paragraphs[p->paragraph_id] = resolver.resolve_paragraph(*p);
                for (const auto& r : p->runs)
                    out.runs[r.run_id] = resolver.resolve_run(*p, r);
            }
        }
    }

    if (index_->sections) {
        for (std::size_t i = 0; i < index_->sections->sections.size(); ++i) {
            const auto& s = index_->sections->sections[i];
            ResolvedSectionSemantics r;
            r.ordinal = i + 1;
            r.effective_page_size = model::effective_page_size(s.page_setup);
            r.has_default_header = s.headers.default_.has_value();
            r.has_first_header = s.headers.first.has_value();
            r.has_even_header = s.headers.even.has_value();
            r.has_default_footer = s.footers.default_.has_value();
            r.has_first_footer = s.footers.first.has_value();
            r.has_even_footer = s.footers.even.has_value();
            r.top_level_content_count = s.content.size();
            out.sections.emplace(s.section_id, r);
        }
    }

    if (index_->bookmarks_hyperlinks) {
        for (const auto& b : index_->bookmarks_hyperlinks->bookmarks) {
            ResolvedAnchorSemantics r;
            r.id = b.bookmark_id;
            r.start_run_id = b.start_run_id;
            r.end_run_id = b.end_run_id;
            if (const auto* p = paragraph_for_run(*index_, b.start_run_id)) r.start_paragraph_id = p->paragraph_id;
            if (const auto* p = paragraph_for_run(*index_, b.end_run_id)) r.end_paragraph_id = p->paragraph_id;
            out.bookmarks.emplace(b.bookmark_id, std::move(r));
        }
        for (const auto& h : index_->bookmarks_hyperlinks->hyperlinks) {
            ResolvedAnchorSemantics r;
            r.id = h.hyperlink_id;
            r.start_run_id = h.anchor_start_run_id.value_or("");
            r.end_run_id = h.anchor_end_run_id.value_or("");
            if (const auto* p = paragraph_for_run(*index_, r.start_run_id)) r.start_paragraph_id = p->paragraph_id;
            if (const auto* p = paragraph_for_run(*index_, r.end_run_id)) r.end_paragraph_id = p->paragraph_id;
            out.hyperlinks.emplace(h.hyperlink_id, std::move(r));
        }
    }

    if (index_->objects) {
        for (const auto& o : index_->objects->objects) {
            ResolvedObjectSemantics r;
            r.object_id = o.object_id;
            r.anchor_paragraph_id = o.anchor_paragraph_id;
            r.anchored = index_->find_paragraph(o.anchor_paragraph_id) != nullptr;
            if (const auto* section = index_->section_of_paragraph(o.anchor_paragraph_id)) r.section_id = section->section_id;
            out.objects.emplace(o.object_id, std::move(r));
        }
    }

    if (index_->comments) {
        for (const auto& c : index_->comments->comments) {
            ResolvedCommentSemantics r;
            r.comment_id = c.comment_id;
            r.parent_comment_id = c.parent_comment_id.value_or("");
            if (const auto* p = paragraph_for_run(*index_, c.anchor_run_id)) r.anchor_paragraph_id = p->paragraph_id;
            if (c.anchor_end_run_id) {
                if (const auto* p = paragraph_for_run(*index_, *c.anchor_end_run_id)) r.end_paragraph_id = p->paragraph_id;
            }
            r.resolved = !r.anchor_paragraph_id.empty() &&
                         (!c.anchor_end_run_id || !r.end_paragraph_id.empty());
            out.comments.emplace(c.comment_id, std::move(r));
        }
    }

    if (index_->notes) {
        for (const auto& n : index_->notes->footnotes)
            out.notes.emplace(n.note_id, ResolvedNoteSemantics{n.note_id, model::NoteKind::kFootnote, n.content.size()});
        for (const auto& n : index_->notes->endnotes)
            out.notes.emplace(n.note_id, ResolvedNoteSemantics{n.note_id, model::NoteKind::kEndnote, n.content.size()});
    }

    if (index_->revisions) {
        for (const auto& rev : index_->revisions->revisions) {
            ResolvedRevisionSemantics r;
            r.revision_id = rev.revision_id;
            r.target_run_id = rev.target_run_id.value_or("");
            if (const auto* p = paragraph_for_run(*index_, r.target_run_id)) {
                r.target_resolved = true;
                r.target_paragraph_id = p->paragraph_id;
            }
            out.revisions.emplace(rev.revision_id, std::move(r));
        }
    }

    // Resolve field ownership across the complete story graph. A field is
    // authored in a run; the same field may therefore live in body, header,
    // footer, table-cell, note, or comment stories. Do not assume main-body
    // traversal here.
    model::StoryRegistry stories(*index_);
    std::unordered_map<std::string, std::string> field_owners;
    for (const auto& story : stories.all()) {
        for (const auto* p : index_->paragraphs_in_story(
                 model::StoryLocation{story.id.kind, story.id.owner_id}, true)) {
            for (const auto& run : p->runs) {
                if (run.field_ref) field_owners.emplace(run.field_ref->field_id, p->paragraph_id);
            }
        }
    }
    if (index_->fields) {
        for (const auto& f : index_->fields->fields) {
            ResolvedFieldSemantics r;
            r.field_id = f.field_id;
            auto owner = field_owners.find(f.field_id);
            if (owner != field_owners.end()) r.owner_paragraph_id = owner->second;
            if (f.cross_reference_payload) r.referenced_ids.push_back(f.cross_reference_payload->target_id);
            if (f.sequence_payload && !f.sequence_payload->sequence_name.empty())
                r.referenced_ids.push_back(f.sequence_payload->sequence_name);
            if (f.style_ref_payload && !f.style_ref_payload->target_style_id.empty())
                r.referenced_ids.push_back(f.style_ref_payload->target_style_id);
            if (f.table_of_contents_payload)
                for (const auto& e : f.table_of_contents_payload->cached_entries)
                    if (!e.target_paragraph_id.empty()) r.referenced_ids.push_back(e.target_paragraph_id);
            out.fields.emplace(f.field_id, std::move(r));
        }
    }

    return out;
}

void SemanticResolver::collect_reference_diagnostics(SemanticSnapshot& out) const {
    const auto& ix = *index_;
    if (ix.document_content) {
        for (const auto& p : ix.document_content->paragraphs) {
            if (p.style_id && ix.styles && !ix.find_style(*p.style_id))
                add(out, SemanticDiagnostic::Severity::kError, "paragraph.style", p.paragraph_id, "Missing paragraph style: " + *p.style_id);
            if (p.list_ref && (!ix.numbering || !ix.find_numbering_instance(p.list_ref->instance_id)))
                add(out, SemanticDiagnostic::Severity::kError, "paragraph.numbering", p.paragraph_id, "Missing numbering instance: " + p.list_ref->instance_id);
            for (const auto& r : p.runs) {
                if (r.direct_props && r.direct_props->style_id && ix.styles && !ix.find_style(*r.direct_props->style_id))
                    add(out, SemanticDiagnostic::Severity::kError, "run.style", r.run_id, "Missing character style: " + *r.direct_props->style_id);
                if (r.field_ref && (!ix.fields || !ix.find_field(r.field_ref->field_id)))
                    add(out, SemanticDiagnostic::Severity::kError, "run.field", r.run_id, "Missing field: " + r.field_ref->field_id);
            }
        }
    }

    if (ix.fields) {
        for (const auto& f : ix.fields->fields) {
            if (f.type == model::FieldType::kCrossReference && f.cross_reference_payload) {
                const auto& p = *f.cross_reference_payload;
                bool exists = false;
                switch (p.target_kind) {
                case model::CrossReferenceFieldPayload::TargetKind::kBookmark: exists = ix.find_bookmark(p.target_id) != nullptr; break;
                case model::CrossReferenceFieldPayload::TargetKind::kHeading: exists = ix.find_paragraph(p.target_id) != nullptr; break;
                case model::CrossReferenceFieldPayload::TargetKind::kFootnote: exists = ix.find_footnote(p.target_id) != nullptr; break;
                case model::CrossReferenceFieldPayload::TargetKind::kEndnote: exists = ix.find_endnote(p.target_id) != nullptr; break;
                case model::CrossReferenceFieldPayload::TargetKind::kSequence: exists = ix.find_field(p.target_id) != nullptr; break;
                }
                if (!exists) add(out, SemanticDiagnostic::Severity::kError, "field.cross_reference", f.field_id, "Missing cross-reference target: " + p.target_id);
            }
        }
    }

    if (ix.objects) {
        for (const auto& object : ix.objects->objects) {
            if (object.anchor_paragraph_id.empty() || !ix.find_paragraph(object.anchor_paragraph_id))
                add(out, SemanticDiagnostic::Severity::kError, "object.missing_anchor", object.object_id,
                    "Missing object anchor paragraph: " + object.anchor_paragraph_id);
        }
    }

    if (ix.numbering) {
        for (const auto& inst : ix.numbering->instances) {
            if (!ix.find_abstract_num(inst.abstract_num_id))
                add(out, SemanticDiagnostic::Severity::kError, "numbering", inst.instance_id, "Missing abstract numbering: " + inst.abstract_num_id);
        }
    }
}

bool SemanticResolver::resolve_fields(model::Fields& fields, const model::LayoutCache& cache) const {
    if (!index_) return false;
    index_->ensure_fresh();
    static const model::Styles kEmptyStyles{};
    const model::Styles& source = index_->styles ? *index_->styles : kEmptyStyles;
    StyleResolver styles(source);
    return resolve_toc_and_references(fields, cache, *index_, styles);
}

} // namespace idoc::resolve
