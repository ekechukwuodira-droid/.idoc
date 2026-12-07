// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
// DocumentEditor: copy, cut and paste.
// Shared helpers live in editor_internal.hpp.

#include "editor_internal.hpp"

namespace idoc::editor {
using namespace idoc::model;
using namespace detail;

ClipboardPayload DocumentEditor::copy_selection(const NormalizedSelection& selection) const {
    ClipboardPayload out;
    if (selection.collapsed() || !index_.same_story(selection.start, selection.end)) return out;
    std::size_t start_off = 0, end_off = 0;
    if (!position_to_offset(selection.start, start_off) || !position_to_offset(selection.end, end_off)) return out;
    const auto ids = paragraph_ids_in_story(selection.start.story);
    auto si = paragraph_index_in_story(selection.start.story, selection.start.paragraph_id);
    auto ei = paragraph_index_in_story(selection.end.story, selection.end.paragraph_id);
    if (!si || !ei || *si > *ei) return out;

    for (std::size_t i = *si; i <= *ei; ++i) {
        const auto* p = paragraph(ids[i]);
        if (!p) continue;
        const std::size_t begin = (i == *si) ? start_off : 0;
        const std::size_t end = (i == *ei) ? end_off : paragraph_length(*p);
        Paragraph fragment = *p;
        fragment.paragraph_id.clear();
        fragment.runs.clear();

        std::size_t consumed = 0;
        for (const auto& source_run : p->runs) {
            const std::size_t run_len = utf8_codepoint_length(source_run.text);
            const std::size_t run_start = consumed;
            const std::size_t run_end = consumed + run_len;
            const std::size_t take_start = std::max(begin, run_start);
            const std::size_t take_end = std::min(end, run_end);
            if (take_start < take_end) {
                Run fragment_run = source_run;
                fragment_run.run_id.clear();
                fragment_run.text = substr_codepoints(source_run.text, take_start - run_start, take_end - take_start);
                fragment.runs.push_back(std::move(fragment_run));
                out.plain_text += fragment.runs.back().text;
            }
            consumed = run_end;
        }
        out.paragraphs.push_back(std::move(fragment));
        if (i != *ei) out.plain_text.push_back('\n');
    }
    out.rich_text = !out.paragraphs.empty();
    return out;
}

ClipboardPayload DocumentEditor::copy() const {
    if (!cursor_.has_selection()) return {};
    return copy_selection(index_.normalize_selection(cursor_.selection()));
}

bool DocumentEditor::cut(ClipboardPayload* out) {
    return transaction([&] {
        if (!cursor_.has_selection()) return false;
        if (out) *out = copy();
        return delete_selection_internal();
    });
}

bool DocumentEditor::paste_fragment(const ClipboardPayload& payload) {
    if (payload.paragraphs.empty()) {
        if (cursor_.has_selection() && !delete_selection_internal()) return false;
        std::size_t plain_offset = 0;
        if (!position_to_offset(cursor_.position, plain_offset)) return false;
        auto* plain_p = mutable_paragraph(cursor_.position.paragraph_id);
        if (!plain_p || !insert_text_at(*plain_p, plain_offset, payload.plain_text)) return false;
        refresh_index();
        return set_cursor_offset(cursor_.position.story, plain_p->paragraph_id,
                                 plain_offset + utf8_codepoint_length(payload.plain_text), false);
    }

    if (cursor_.has_selection() && !delete_selection_internal()) return false;
    std::size_t offset = 0;
    if (!position_to_offset(cursor_.position, offset)) return false;
    auto* p = mutable_paragraph(cursor_.position.paragraph_id);
    auto* refs = mutable_story_content(cursor_.position.story);
    if (!p || !refs) return false;

    // Preserve the destination suffix. Multi-paragraph paste replaces only the
    // selected range; text after the insertion point belongs after the final
    // pasted paragraph, exactly like a normal word processor.
    std::vector<Run> suffix_runs;
    std::size_t consumed = 0;
    for (const auto& r : p->runs) {
        const std::size_t len = utf8_codepoint_length(r.text);
        if (consumed + len <= offset) {
            consumed += len;
            continue;
        }
        const std::size_t skip = offset > consumed ? offset - consumed : 0;
        Run suffix = r;
        suffix.run_id = new_id("r_");
        suffix.text = substr_codepoints(r.text, skip, len - skip);
        if (!suffix.text.empty()) suffix_runs.push_back(std::move(suffix));
        consumed += len;
    }

    // Reduce the destination paragraph to its prefix.
    std::vector<Run> prefix_runs;
    consumed = 0;
    for (const auto& r : p->runs) {
        const std::size_t len = utf8_codepoint_length(r.text);
        if (consumed >= offset) break;
        const std::size_t take = std::min(len, offset - consumed);
        if (take) {
            Run prefix = r;
            prefix.text = substr_codepoints(r.text, 0, take);
            prefix_runs.push_back(std::move(prefix));
        }
        consumed += len;
    }
    p->runs = std::move(prefix_runs);

    std::size_t inserted_end = offset;
    for (const auto& source_run : payload.paragraphs.front().runs) {
        if (!insert_run_at(*p, inserted_end, source_run)) return false;
        inserted_end += utf8_codepoint_length(source_run.text);
    }

    if (payload.paragraphs.size() == 1) {
        for (auto& r : suffix_runs) {
            if (!insert_run_at(*p, inserted_end, r)) return false;
            inserted_end += utf8_codepoint_length(r.text);
        }
        refresh_index();
        return set_cursor_offset(cursor_.position.story, p->paragraph_id, inserted_end, false, PositionAffinity::kDownstream);
    }

    const std::string first_id = p->paragraph_id;
    std::string current_id = first_id;
    for (std::size_t i = 1; i < payload.paragraphs.size(); ++i) {
        Paragraph inserted = payload.paragraphs[i];
        inserted.paragraph_id = new_id("p_");
        for (auto& r : inserted.runs) r.run_id = new_id("r_");

        if (i + 1 == payload.paragraphs.size()) {
            for (auto& r : suffix_runs) inserted.runs.push_back(std::move(r));
        }

        auto current_it = std::find_if(refs->begin(), refs->end(), [&](const ContentRef& ref) {
            return ref.type == ContentType::kParagraph && ref.content_id == current_id;
        });
        if (current_it == refs->end()) return false;
        const auto ref_pos = static_cast<std::size_t>(std::distance(refs->begin(), current_it));
        refs->insert(refs->begin() + static_cast<std::ptrdiff_t>(ref_pos + 1),
                     ContentRef{ContentType::kParagraph, inserted.paragraph_id});
        current_id = inserted.paragraph_id;
        content_.paragraphs.push_back(std::move(inserted));
    }

    refresh_index();
    const auto* last = paragraph(current_id);
    if (!last) return false;
    return set_cursor_offset(cursor_.position.story, current_id, paragraph_length(*last), false, PositionAffinity::kUpstream);
}

bool DocumentEditor::paste(const ClipboardPayload& payload) {
    return transaction([&] { return !payload.empty() && paste_fragment(payload); });
}

} // namespace idoc::editor
