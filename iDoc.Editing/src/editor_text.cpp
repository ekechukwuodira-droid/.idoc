// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
// DocumentEditor: inserting, splitting and deleting text.
// Shared helpers live in editor_internal.hpp.

#include "editor_internal.hpp"

namespace idoc::editor {
using namespace idoc::model;
using namespace detail;

std::size_t DocumentEditor::byte_offset_for_codepoints(const std::string& text, std::size_t codepoints) {
    std::size_t i = 0, count = 0;
    while (i < text.size() && count < codepoints) { idoc::layout::unicode::decode_next(text, i); ++count; }
    return i;
}

std::string DocumentEditor::substr_codepoints(const std::string& text, std::size_t start, std::size_t count) {
    const auto b = byte_offset_for_codepoints(text, start);
    const auto e = byte_offset_for_codepoints(text, start + count);
    return text.substr(b, e - b);
}

bool DocumentEditor::insert_text_at(Paragraph& p, std::size_t offset, const std::string& utf8) {
    if (utf8.empty()) return false;
    const std::size_t len = paragraph_length(p);
    offset = std::min(offset, len);

    std::size_t local = 0;
    const std::size_t idx = run_index_for_offset(p, offset, local, PositionAffinity::kDownstream);
    RunProperties inherited;
    bool have_props = false;
    if (pending_run_props_) {
        inherited = *pending_run_props_;
        have_props = true;
    } else if (idx < p.runs.size()) {
        if (p.runs[idx].direct_props) { inherited = *p.runs[idx].direct_props; have_props = true; }
    } else if (!p.runs.empty() && p.runs.back().direct_props) {
        inherited = *p.runs.back().direct_props; have_props = true;
    }

    Run inserted;
    inserted.run_id = new_id("r_");
    inserted.text = utf8;
    if (have_props) inserted.direct_props = inherited;

    if (idx >= p.runs.size()) {
        p.runs.push_back(std::move(inserted));
        return true;
    }

    Run& target = p.runs[idx];
    const std::size_t target_len = utf8_codepoint_length(target.text);
    if (local == 0) {
        p.runs.insert(p.runs.begin() + static_cast<std::ptrdiff_t>(idx), std::move(inserted));
        return true;
    }
    if (local >= target_len) {
        p.runs.insert(p.runs.begin() + static_cast<std::ptrdiff_t>(idx + 1), std::move(inserted));
        return true;
    }

    Run right = target;
    right.run_id = new_id("r_");
    right.text = substr_codepoints(target.text, local, target_len - local);
    target.text = substr_codepoints(target.text, 0, local);
    p.runs.insert(p.runs.begin() + static_cast<std::ptrdiff_t>(idx + 1), std::move(inserted));
    p.runs.insert(p.runs.begin() + static_cast<std::ptrdiff_t>(idx + 2), std::move(right));
    return true;
}

bool DocumentEditor::insert_note_reference(idoc::model::NoteKind kind, const std::string& note_id, const std::string& marker) {
    if (note_id.empty() || marker.empty()) return false;
    return transaction([&] {
        if (cursor_.has_selection() && !delete_selection_internal()) return false;
        std::size_t offset = 0;
        if (!position_to_offset(cursor_.position, offset)) return false;
        auto* p = mutable_paragraph(cursor_.position.paragraph_id);
        if (!p) return false;
        idoc::model::Run run;
        run.text = marker;
        run.note_ref = idoc::model::NoteRef{kind, note_id};
        if (pending_run_props_) run.direct_props = *pending_run_props_;
        if (!insert_run_at(*p, offset, run)) return false;
        refresh_index();
        return set_cursor_offset(cursor_.position.story, p->paragraph_id,
                                 offset + utf8_codepoint_length(marker), false,
                                 idoc::model::PositionAffinity::kDownstream);
    });
}

bool DocumentEditor::insert_text(const std::string& utf8) {
    return transaction([&] {
        if (cursor_.has_selection() && !delete_selection_internal()) return false;
        std::size_t offset = 0;
        if (!position_to_offset(cursor_.position, offset)) return false;
        auto* p = mutable_paragraph(cursor_.position.paragraph_id);
        if (!p || !insert_text_at(*p, offset, utf8)) return false;
        refresh_index();
        const std::size_t new_offset = offset + utf8_codepoint_length(utf8);
        return set_cursor_offset(cursor_.position.story, p->paragraph_id, new_offset, false, PositionAffinity::kDownstream);
    });
}

bool DocumentEditor::insert_run_at(Paragraph& p, std::size_t offset, const Run& source) {
    if (source.text.empty()) return true;
    const std::size_t len = paragraph_length(p);
    offset = std::min(offset, len);
    std::size_t local = 0;
    const std::size_t idx = run_index_for_offset(p, offset, local, PositionAffinity::kDownstream);

    Run inserted = source;
    inserted.run_id = new_id("r_");
    if (idx >= p.runs.size()) {
        p.runs.push_back(std::move(inserted));
        return true;
    }
    Run& target = p.runs[idx];
    const std::size_t target_len = utf8_codepoint_length(target.text);
    if (local == 0) {
        p.runs.insert(p.runs.begin() + static_cast<std::ptrdiff_t>(idx), std::move(inserted));
        return true;
    }
    if (local >= target_len) {
        p.runs.insert(p.runs.begin() + static_cast<std::ptrdiff_t>(idx + 1), std::move(inserted));
        return true;
    }

    Run right = target;
    right.run_id = new_id("r_");
    right.text = substr_codepoints(target.text, local, target_len - local);
    target.text = substr_codepoints(target.text, 0, local);
    p.runs.insert(p.runs.begin() + static_cast<std::ptrdiff_t>(idx + 1), std::move(inserted));
    p.runs.insert(p.runs.begin() + static_cast<std::ptrdiff_t>(idx + 2), std::move(right));
    return true;
}

bool DocumentEditor::split_paragraph_at(const StoryLocation& story, const std::string& paragraph_id, std::size_t offset,
                                         std::string* new_paragraph_id) {
    auto* p = mutable_paragraph(paragraph_id);
    auto* refs = mutable_story_content(story);
    if (!p || !refs) return false;
    auto ref_it = std::find_if(refs->begin(), refs->end(), [&](const ContentRef& r) {
        return r.type == ContentType::kParagraph && r.content_id == paragraph_id;
    });
    if (ref_it == refs->end()) return false;

    const Paragraph original = *p;
    offset = std::min(offset, paragraph_length(original));

    Paragraph right = original;
    right.paragraph_id = new_id("p_");
    std::vector<Run> left_runs;
    std::vector<Run> right_runs;
    std::size_t consumed = 0;

    for (const auto& original_run : original.runs) {
        const std::size_t len = utf8_codepoint_length(original_run.text);
        if (consumed + len <= offset) {
            left_runs.push_back(original_run);
        } else if (consumed >= offset) {
            Run r = original_run;
            r.run_id = new_id("r_");
            right_runs.push_back(std::move(r));
        } else {
            const std::size_t left_count = offset - consumed;
            const std::size_t right_count = len - left_count;
            Run left = original_run;
            left.text = substr_codepoints(original_run.text, 0, left_count);
            if (!left.text.empty()) left_runs.push_back(std::move(left));

            Run right_part = original_run;
            right_part.run_id = new_id("r_");
            right_part.text = substr_codepoints(original_run.text, left_count, right_count);
            if (!right_part.text.empty()) right_runs.push_back(std::move(right_part));
        }
        consumed += len;
    }

    p->runs = std::move(left_runs);
    right.runs = std::move(right_runs);

    const std::size_t ref_pos = static_cast<std::size_t>(std::distance(refs->begin(), ref_it));
    refs->insert(refs->begin() + static_cast<std::ptrdiff_t>(ref_pos + 1),
                 ContentRef{ContentType::kParagraph, right.paragraph_id});
    content_.paragraphs.push_back(std::move(right));
    if (new_paragraph_id) *new_paragraph_id = refs->at(ref_pos + 1).content_id;
    return true;
}

bool DocumentEditor::insert_newline() {
    return transaction([&] {
        if (cursor_.has_selection() && !delete_selection_internal()) return false;
        std::size_t offset = 0;
        if (!position_to_offset(cursor_.position, offset)) return false;
        std::string new_id_value;
        if (!split_paragraph_at(cursor_.position.story, cursor_.position.paragraph_id, offset, &new_id_value)) return false;
        refresh_index();
        return set_cursor_offset(cursor_.position.story, new_id_value, 0, false);
    });
}

void DocumentEditor::prune_unreferenced_paragraphs() {
    std::vector<std::string> referenced;
    auto collect = [&](const std::vector<ContentRef>& refs) {
        for (const auto& ref : refs)
            if (ref.type == ContentType::kParagraph) referenced.push_back(ref.content_id);
    };

    for (const auto& sec : sections_.sections) {
        collect(sec.content);
        if (sec.headers.default_) collect(sec.headers.default_->content);
        if (sec.headers.first) collect(sec.headers.first->content);
        if (sec.headers.even) collect(sec.headers.even->content);
        if (sec.footers.default_) collect(sec.footers.default_->content);
        if (sec.footers.first) collect(sec.footers.first->content);
        if (sec.footers.even) collect(sec.footers.even->content);
    }
    if (tables_) {
        for (const auto& table : tables_->tables)
            for (const auto& row : table.rows)
                for (const auto& cell : row.cells)
                    collect(cell.content);
    }
    if (notes_) {
        for (const auto& note : notes_->footnotes) collect(note.content);
        for (const auto& note : notes_->endnotes) collect(note.content);
    }
    if (comments_)
        for (const auto& comment : comments_->comments) collect(comment.content);

    content_.paragraphs.erase(
        std::remove_if(content_.paragraphs.begin(), content_.paragraphs.end(),
                       [&](const Paragraph& p) {
                           return std::find(referenced.begin(), referenced.end(),
                                             p.paragraph_id) == referenced.end();
                       }),
        content_.paragraphs.end());
}

bool DocumentEditor::erase_range(const NormalizedSelection& selection) {
    if (selection.collapsed() || !index_.same_story(selection.start, selection.end)) return false;

    std::size_t start_off = 0, end_off = 0;
    if (!position_to_offset(selection.start, start_off) ||
        !position_to_offset(selection.end, end_off)) return false;

    auto* start_p = mutable_paragraph(selection.start.paragraph_id);
    auto* end_p = mutable_paragraph(selection.end.paragraph_id);
    auto* refs = mutable_story_content(selection.start.story);
    if (!start_p || !end_p || !refs) return false;

    const std::string start_id = start_p->paragraph_id;
    const std::string end_id = end_p->paragraph_id;

    // Slice runs without flattening them into plain text. This preserves
    // direct formatting, fields, notes, hyperlinks, comments, and inline
    // object metadata outside the selected range.
    auto slice_runs = [&](const Paragraph& source, std::size_t begin,
                          std::size_t end, bool prefix) {
        std::vector<Run> result;
        std::size_t consumed = 0;
        for (const auto& source_run : source.runs) {
            const std::size_t run_len = utf8_codepoint_length(source_run.text);
            const std::size_t run_start = consumed;
            const std::size_t run_end = consumed + run_len;

            if (run_len == 0) {
                // Zero-width objects cannot be selected by a text range.
                // Keep them on the surviving side of the boundary.
                const bool keep = prefix ? (run_start < begin) : (run_start >= begin);
                if (keep) result.push_back(source_run);
                consumed = run_end;
                continue;
            }

            const std::size_t take_start = std::max(begin, run_start);
            const std::size_t take_end = std::min(end, run_end);
            if (take_start < take_end) {
                Run r = source_run;
                const bool whole = take_start == run_start && take_end == run_end;
                if (!whole) r.run_id = new_id("r_");
                r.text = substr_codepoints(source_run.text,
                                           take_start - run_start,
                                           take_end - take_start);
                result.push_back(std::move(r));
            }
            consumed = run_end;
        }
        return result;
    };

    if (start_id == end_id) {
        const std::size_t length = paragraph_length(*start_p);
        start_off = std::min(start_off, length);
        end_off = std::min(end_off, length);
        if (start_off >= end_off) return false;

        std::vector<Run> kept;
        auto prefix = slice_runs(*start_p, 0, start_off, true);
        auto suffix = slice_runs(*start_p, end_off, length, false);
        kept.reserve(prefix.size() + suffix.size());
        for (auto& r : prefix) kept.push_back(std::move(r));
        for (auto& r : suffix) kept.push_back(std::move(r));

        start_p->runs = std::move(kept);
        refresh_index();
        const auto* updated = paragraph(start_id);
        if (!updated) return false;
        cursor_.set_position(position_at_offset(selection.start.story, *updated, start_off));
        return true;
    }

    const std::size_t start_length = paragraph_length(*start_p);
    const std::size_t end_length = paragraph_length(*end_p);
    start_off = std::min(start_off, start_length);
    end_off = std::min(end_off, end_length);

    auto prefix = slice_runs(*start_p, 0, start_off, true);
    auto suffix = slice_runs(*end_p, end_off, end_length, false);
    prefix.reserve(prefix.size() + suffix.size());
    for (auto& r : suffix) prefix.push_back(std::move(r));
    start_p->runs = std::move(prefix);

    auto start_it = std::find_if(refs->begin(), refs->end(), [&](const ContentRef& r) {
        return r.type == ContentType::kParagraph && r.content_id == start_id;
    });
    auto end_it = std::find_if(refs->begin(), refs->end(), [&](const ContentRef& r) {
        return r.type == ContentType::kParagraph && r.content_id == end_id;
    });
    if (start_it == refs->end() || end_it == refs->end()) return false;

    const auto first = std::distance(refs->begin(), start_it);
    const auto last = std::distance(refs->begin(), end_it);
    if (first >= last) return false;

    // Remove only paragraph references inside the selected range. Non-text
    // blocks such as tables remain in place; this editor's selection model is
    // paragraph/text based and does not yet expose block-range selection.
    refs->erase(std::remove_if(refs->begin() + first + 1,
                               refs->begin() + last + 1,
                               [](const ContentRef& r) {
                                   return r.type == ContentType::kParagraph;
                               }),
                refs->begin() + last + 1);

    // Paragraphs are globally owned by DocumentContent. Reclaim paragraphs
    // that are no longer referenced by any story or table/note/comment cell.
    prune_unreferenced_paragraphs();

    refresh_index();
    const auto* updated = paragraph(start_id);
    if (!updated) return false;
    cursor_.set_position(position_at_offset(selection.start.story, *updated, start_off));
    return true;
}

bool DocumentEditor::delete_selection_internal() {
    if (!cursor_.has_selection()) return false;
    const auto n = index_.normalize_selection(cursor_.selection());
    // A selection that normalises to nothing (for example select-all on an empty
    // document, whose anchor and caret differ only in affinity) has nothing to
    // remove. Dropping it is a successful no-op; reporting failure here would make
    // every insert that follows a select-all fail.
    // Positions can differ only in affinity while covering the same characters, so
    // compare offsets as well as positions.
    std::size_t start_off = 0, end_off = 0;
    const bool same_offset = n.collapsed() ||
        (index_.same_story(n.start, n.end) && position_to_offset(n.start, start_off) &&
         position_to_offset(n.end, end_off) && start_off == end_off);
    if (same_offset) {
        cursor_.anchor.reset();
        return true;
    }
    return erase_range(n);
}

bool DocumentEditor::delete_selection() {
    return transaction([&] { return delete_selection_internal(); });
}

bool DocumentEditor::backspace() {
    return transaction([&] {
        if (cursor_.has_selection()) return delete_selection_internal();
        DocumentCursor saved = cursor_;
        if (!move_left(true)) return false;
        const bool ok = delete_selection_internal();
        if (!ok) cursor_ = saved;
        return ok;
    });
}

bool DocumentEditor::delete_forward() {
    return transaction([&] {
        if (cursor_.has_selection()) return delete_selection_internal();
        DocumentCursor saved = cursor_;
        if (!move_right(true)) { cursor_ = saved; return false; }
        const bool ok = delete_selection_internal();
        if (!ok) cursor_ = saved;
        return ok;
    });
}

} // namespace idoc::editor
