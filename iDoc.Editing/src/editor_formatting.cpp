// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
// DocumentEditor: run and paragraph formatting, styles and lists.
// Shared helpers live in editor_internal.hpp.

#include "editor_internal.hpp"

namespace idoc::editor {
using namespace idoc::model;
using namespace detail;

void DocumentEditor::merge_run_properties(RunProperties& target, const RunProperties& patch) {
    if (patch.style_id.has_value()) target.style_id = patch.style_id;
    if (patch.font.has_value()) target.font = patch.font;
    if (patch.size_pt.has_value()) target.size_pt = patch.size_pt;
    if (patch.bold.has_value()) target.bold = patch.bold;
    if (patch.italic.has_value()) target.italic = patch.italic;
    if (patch.underline.has_value()) target.underline = patch.underline;
    if (patch.strikethrough.has_value()) target.strikethrough = patch.strikethrough;
    if (patch.vertical_align.has_value()) target.vertical_align = patch.vertical_align;
    if (patch.color.has_value()) target.color = patch.color;
    if (patch.highlight.has_value()) target.highlight = patch.highlight;
    if (patch.character_spacing_pt.has_value()) target.character_spacing_pt = patch.character_spacing_pt;
    if (patch.small_caps.has_value()) target.small_caps = patch.small_caps;
    if (patch.all_caps.has_value()) target.all_caps = patch.all_caps;
}

void DocumentEditor::merge_paragraph_properties(ParagraphProperties& target, const ParagraphProperties& patch) {
    if (patch.alignment.has_value()) target.alignment = patch.alignment;
    if (patch.indent.has_value()) target.indent = patch.indent;
    if (patch.spacing.has_value()) target.spacing = patch.spacing;
    if (patch.keep_with_next.has_value()) target.keep_with_next = patch.keep_with_next;
    if (patch.keep_lines_together.has_value()) target.keep_lines_together = patch.keep_lines_together;
    if (patch.page_break_before.has_value()) target.page_break_before = patch.page_break_before;
    if (patch.borders.has_value()) target.borders = patch.borders;
    if (patch.shading.has_value()) target.shading = patch.shading;
    if (patch.tab_stops.has_value()) target.tab_stops = patch.tab_stops;
    if (patch.borders_raw.has_value()) target.borders_raw = patch.borders_raw;
    if (patch.shading_raw.has_value()) target.shading_raw = patch.shading_raw;
    if (patch.tab_stops_raw.has_value()) target.tab_stops_raw = patch.tab_stops_raw;
}

bool DocumentEditor::is_empty_run_properties(const RunProperties& p) {
    return !p.style_id && !p.font && !p.size_pt && !p.bold && !p.italic && !p.underline &&
           !p.strikethrough && !p.vertical_align && !p.color && !p.highlight &&
           !p.character_spacing_pt && !p.small_caps && !p.all_caps;
}

std::vector<std::string> DocumentEditor::paragraph_ids_between(const NormalizedSelection& selection) const {
    std::vector<std::string> ids;
    const auto* refs = story_content(selection.start.story);
    if (!refs) return ids;
    bool inside = false;
    for (const auto& ref : *refs) {
        if (ref.type != ContentType::kParagraph) continue;
        if (ref.content_id == selection.start.paragraph_id) inside = true;
        if (inside) ids.push_back(ref.content_id);
        if (ref.content_id == selection.end.paragraph_id) break;
    }
    return ids;
}

bool DocumentEditor::split_run_at(Paragraph& p, std::size_t offset) {
    const std::size_t len = paragraph_length(p);
    if (offset == 0 || offset >= len) return true;
    std::size_t local = 0;
    const std::size_t idx = run_index_for_offset(p, offset, local, PositionAffinity::kDownstream);
    if (idx >= p.runs.size() || local == 0) return true;
    Run& left = p.runs[idx];
    const std::size_t run_len = utf8_codepoint_length(left.text);
    if (local >= run_len) return true;
    Run right = left;
    right.run_id = new_id("r_");
    right.text = substr_codepoints(left.text, local, run_len - local);
    left.text = substr_codepoints(left.text, 0, local);
    p.runs.insert(p.runs.begin() + static_cast<std::ptrdiff_t>(idx + 1), std::move(right));
    return true;
}

bool DocumentEditor::apply_run_format_to_selection(const NormalizedSelection& selection, const RunProperties& patch) {
    if (!index_.same_story(selection.start, selection.end)) return false;
    auto ids = paragraph_ids_between(selection);
    if (ids.empty()) return false;
    std::size_t start_off = 0, end_off = 0;
    if (!position_to_offset(selection.start, start_off) || !position_to_offset(selection.end, end_off)) return false;

    for (const auto& id : ids) {
        auto* p = mutable_paragraph(id);
        if (!p) continue;
        const std::size_t p_len = paragraph_length(*p);
        std::size_t lo = id == selection.start.paragraph_id ? start_off : 0;
        std::size_t hi = id == selection.end.paragraph_id ? end_off : p_len;
        lo = std::min(lo, p_len); hi = std::min(hi, p_len);
        if (lo >= hi) continue;
        split_run_at(*p, hi);
        split_run_at(*p, lo);
        std::size_t consumed = 0;
        for (auto& r : p->runs) {
            const std::size_t rlen = utf8_codepoint_length(r.text);
            const std::size_t rlo = consumed, rhi = consumed + rlen;
            if (rlo >= lo && rhi <= hi && rlen > 0) {
                RunProperties props = r.direct_props.value_or(RunProperties{});
                merge_run_properties(props, patch);
                r.direct_props = is_empty_run_properties(props) ? std::optional<RunProperties>{} : std::optional<RunProperties>{props};
            }
            consumed = rhi;
        }
        // Coalesce adjacent text runs with identical direct formatting and no object metadata.
        for (std::size_t i = 1; i < p->runs.size();) {
            auto& a = p->runs[i - 1]; auto& b = p->runs[i];
            if (!a.image_resource_id && !b.image_resource_id && !a.field_ref && !b.field_ref &&
                !a.note_ref && !b.note_ref && !a.hyperlink_id && !b.hyperlink_id &&
                a.comment_anchor_ids == b.comment_anchor_ids && a.direct_props == b.direct_props) {
                a.text += b.text;
                p->runs.erase(p->runs.begin() + static_cast<std::ptrdiff_t>(i));
            } else ++i;
        }
    }
    return true;
}

bool DocumentEditor::apply_paragraph_format_to_selection(const NormalizedSelection& selection, const ParagraphProperties& patch) {
    if (!index_.same_story(selection.start, selection.end)) return false;
    auto ids = paragraph_ids_between(selection);
    if (ids.empty()) return false;
    for (const auto& id : ids) {
        auto* p = mutable_paragraph(id);
        if (!p) continue;
        ParagraphProperties props = p->direct_props.value_or(ParagraphProperties{});
        merge_paragraph_properties(props, patch);
        p->direct_props = props;
    }
    return true;
}

namespace {
// A cursor end kept as (paragraph, offset): splitting and merging runs renames and resizes them, so a position
// held as (run, offset-in-run) pointed at different text afterwards (format the selection twice and the second
// change landed on the words before it).
struct HeldPosition { StoryLocation story; std::string paragraph_id; std::size_t offset = 0; PositionAffinity affinity = PositionAffinity::kDownstream; bool valid = false; };
} // namespace

bool DocumentEditor::apply_run_format(const RunProperties& patch) {
    if (cursor_.has_selection()) {
        const auto selection = index_.normalize_selection(cursor_.selection());
        return transaction([&] {
            auto hold = [&](const DocumentPosition& pos) { HeldPosition h; h.story = pos.story; h.paragraph_id = pos.paragraph_id; h.affinity = pos.affinity; h.valid = position_to_offset(pos, h.offset); return h; };
            const HeldPosition anchor = hold(*cursor_.anchor), focus = hold(cursor_.position);
            if (!apply_run_format_to_selection(selection, patch)) return false;
            auto restore = [&](const HeldPosition& h) -> std::optional<DocumentPosition> {
                if (!h.valid) return std::nullopt;
                const auto* para = mutable_paragraph(h.paragraph_id);
                if (!para) return std::nullopt;
                return position_at_offset(h.story, *para, h.offset, h.affinity);
            };
            if (auto a = restore(anchor), f = restore(focus); a && f) { cursor_.anchor = *a; cursor_.position = *f; }
            return true;
        });
    }
    return transaction([&] {
        pending_run_props_ = pending_run_props_.value_or(RunProperties{});
        merge_run_properties(*pending_run_props_, patch);
        return true;
    });
}

bool DocumentEditor::apply_paragraph_format(const ParagraphProperties& patch) {
    const auto selection = cursor_.has_selection() ? index_.normalize_selection(cursor_.selection())
                                                    : NormalizedSelection{cursor_.position, cursor_.position, true};
    return transaction([&] { return apply_paragraph_format_to_selection(selection, patch); });
}

bool DocumentEditor::set_paragraph_style(const std::string& style_id) {
    if (!styles_ || !find_style(style_id)) return false;
    const auto selection = cursor_.has_selection() ? index_.normalize_selection(cursor_.selection())
                                                    : NormalizedSelection{cursor_.position, cursor_.position, true};
    return transaction([&] {
        if (!index_.same_story(selection.start, selection.end)) return false;
        for (const auto& id : paragraph_ids_between(selection)) {
            if (auto* p = mutable_paragraph(id)) p->style_id = style_id;
        }
        return true;
    });
}

bool DocumentEditor::set_character_style(const std::string& style_id) {
    if (!styles_ || !find_style(style_id)) return false;
    RunProperties patch; patch.style_id = style_id;
    return apply_run_format(patch);
}

bool DocumentEditor::clear_direct_run_format() {
    if (cursor_.has_selection()) {
        const auto selection = index_.normalize_selection(cursor_.selection());
        return transaction([&] {
            if (!index_.same_story(selection.start, selection.end)) return false;
            auto ids = paragraph_ids_between(selection); std::size_t so=0, eo=0;
            if (!position_to_offset(selection.start, so) || !position_to_offset(selection.end, eo)) return false;
            HeldPosition anchor, focus;
            anchor.story = cursor_.anchor->story; anchor.paragraph_id = cursor_.anchor->paragraph_id; anchor.affinity = cursor_.anchor->affinity; anchor.valid = position_to_offset(*cursor_.anchor, anchor.offset);
            focus.story = cursor_.position.story; focus.paragraph_id = cursor_.position.paragraph_id; focus.affinity = cursor_.position.affinity; focus.valid = position_to_offset(cursor_.position, focus.offset);
            for (const auto& id : ids) {
                auto* p = mutable_paragraph(id); if (!p) continue;
                std::size_t lo=id==selection.start.paragraph_id?so:0, hi=id==selection.end.paragraph_id?eo:paragraph_length(*p);
                split_run_at(*p, hi); split_run_at(*p, lo);
                std::size_t at=0; for(auto& r:p->runs){auto n=utf8_codepoint_length(r.text); if(at>=lo && at+n<=hi) r.direct_props.reset(); at+=n;}
            }
            // Splitting renamed the runs the cursor pointed into: re-anchor it by paragraph offset.
            const auto* pa = anchor.valid ? mutable_paragraph(anchor.paragraph_id) : nullptr;
            const auto* pf = focus.valid ? mutable_paragraph(focus.paragraph_id) : nullptr;
            if (pa && pf) { cursor_.anchor = position_at_offset(anchor.story, *pa, anchor.offset, anchor.affinity); cursor_.position = position_at_offset(focus.story, *pf, focus.offset, focus.affinity); }
            return true;
        });
    }
    return transaction([&] { pending_run_props_.reset(); return true; });
}

bool DocumentEditor::clear_direct_paragraph_format() {
    const auto selection = cursor_.has_selection() ? index_.normalize_selection(cursor_.selection())
                                                    : NormalizedSelection{cursor_.position, cursor_.position, true};
    return transaction([&] {
        if (!index_.same_story(selection.start, selection.end)) return false;
        for (const auto& id : paragraph_ids_between(selection)) if (auto* p=mutable_paragraph(id)) p->direct_props.reset();
        return true;
    });
}

std::optional<resolve::ResolvedRunFormat> DocumentEditor::resolved_run_format() const {
    if (!styles_) return std::nullopt;
    const auto* p = index_.paragraph_for_position(cursor_.position); if (!p) return std::nullopt;
    const Run* r = index_.run_for_position(cursor_.position);
    if (!r && !p->runs.empty()) r=&p->runs.front();
    if (!r) return std::nullopt;
    return resolve::StyleResolver(*styles_).resolve_run(*p, *r);
}

std::optional<resolve::ResolvedParagraphFormat> DocumentEditor::resolved_paragraph_format() const {
    if (!styles_) return std::nullopt;
    const auto* p = index_.paragraph_for_position(cursor_.position); if (!p) return std::nullopt;
    return resolve::StyleResolver(*styles_).resolve_paragraph(*p);
}

bool DocumentEditor::set_pending_run_format(const RunProperties& props) {
    return transaction([&] { pending_run_props_ = props; return true; });
}

void DocumentEditor::clear_pending_run_format() { pending_run_props_.reset(); }

bool DocumentEditor::create_or_replace_style(const StyleDefinition& style) {
    if (!styles_ || style.style_id.empty()) return false;
    return transaction([&] {
        auto it = std::find_if(styles_->definitions.begin(), styles_->definitions.end(), [&](const auto& s){return s.style_id==style.style_id;});
        if (it == styles_->definitions.end()) styles_->definitions.push_back(style); else *it = style;
        return true;
    });
}

bool DocumentEditor::delete_style(const std::string& style_id) {
    if (!styles_) return false;
    return transaction([&] {
        for (const auto& p : content_.paragraphs) {
            if (p.style_id && *p.style_id == style_id) return false;
            for (const auto& r : p.runs) if (r.direct_props && r.direct_props->style_id && *r.direct_props->style_id == style_id) return false;
        }
        for (const auto& s : styles_->definitions) if (s.based_on && *s.based_on == style_id) return false;
        auto it=std::remove_if(styles_->definitions.begin(), styles_->definitions.end(), [&](const auto& s){return s.style_id==style_id;});
        if (it==styles_->definitions.end()) return false;
        styles_->definitions.erase(it, styles_->definitions.end()); return true;
    });
}

const StyleDefinition* DocumentEditor::find_style(const std::string& style_id) const {
    if (!styles_) return nullptr;
    for (const auto& s : styles_->definitions) if (s.style_id == style_id) return &s;
    return nullptr;
}

std::vector<resolve::StyleDiagnostic> DocumentEditor::validate_styles() const {
    if (!styles_) return {};
    return resolve::StyleResolver(*styles_).validate();
}

bool DocumentEditor::create_or_replace_numbering(const AbstractNum& abstract_num) {
    if (!numbering_ || abstract_num.abstract_num_id.empty()) return false;
    return transaction([&] {
        auto it=std::find_if(numbering_->abstract_nums.begin(),numbering_->abstract_nums.end(),[&](const auto& n){return n.abstract_num_id==abstract_num.abstract_num_id;});
        if(it==numbering_->abstract_nums.end()) numbering_->abstract_nums.push_back(abstract_num); else *it=abstract_num; return true;
    });
}

bool DocumentEditor::create_or_replace_numbering_instance(const NumberingInstance& instance) {
    if (!numbering_ || instance.instance_id.empty()) return false;
    return transaction([&] {
        auto ait=std::find_if(numbering_->abstract_nums.begin(),numbering_->abstract_nums.end(),[&](const auto& n){return n.abstract_num_id==instance.abstract_num_id;});
        if(ait==numbering_->abstract_nums.end()) return false;
        auto it=std::find_if(numbering_->instances.begin(),numbering_->instances.end(),[&](const auto& n){return n.instance_id==instance.instance_id;});
        if(it==numbering_->instances.end()) numbering_->instances.push_back(instance); else *it=instance; return true;
    });
}

bool DocumentEditor::apply_list(const std::string& instance_id, int32_t level) {
    if (!numbering_ || level < 0 || level >= kNumberingLevelCount) return false;
    const auto inst=std::find_if(numbering_->instances.begin(),numbering_->instances.end(),[&](const auto& n){return n.instance_id==instance_id;});
    if(inst==numbering_->instances.end()) return false;
    const auto selection = cursor_.has_selection() ? index_.normalize_selection(cursor_.selection()) : NormalizedSelection{cursor_.position,cursor_.position,true};
    return transaction([&] {
        if (!index_.same_story(selection.start, selection.end)) return false;
        for(const auto& id:paragraph_ids_between(selection)) if(auto* p=mutable_paragraph(id)) p->list_ref=ListRef{instance_id,level};
        return true;
    });
}

bool DocumentEditor::clear_list() {
    const auto selection = cursor_.has_selection() ? index_.normalize_selection(cursor_.selection()) : NormalizedSelection{cursor_.position,cursor_.position,true};
    return transaction([&] { if(!index_.same_story(selection.start,selection.end)) return false; for(const auto& id:paragraph_ids_between(selection)) if(auto* p=mutable_paragraph(id)) p->list_ref.reset(); return true; });
}

std::optional<resolve::ResolvedNumbering> DocumentEditor::resolved_numbering() const {
    if (!numbering_) return std::nullopt;
    const auto* p=index_.paragraph_for_position(cursor_.position); if(!p || !p->list_ref) return std::nullopt;
    auto all=resolve::NumberingResolver(*numbering_).resolve_all(content_.paragraphs, index_);
    auto it=all.find(p->paragraph_id); if(it==all.end()) return std::nullopt; return it->second;
}

} // namespace idoc::editor
