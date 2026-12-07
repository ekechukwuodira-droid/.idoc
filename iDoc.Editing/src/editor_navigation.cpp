// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
// DocumentEditor: caret movement and selection.
// Shared helpers live in editor_internal.hpp.

#include "editor_internal.hpp"

namespace idoc::editor {
using namespace idoc::model;
using namespace detail;

bool DocumentEditor::move_left(bool extend_selection) {
    reset_caret_navigation();
    if (cursor_.has_selection() && !extend_selection) { collapse_selection_to_start(); return true; }
    std::size_t offset = 0;
    if (!position_to_offset(cursor_.position, offset)) return false;
    if (offset > 0) {
        const auto* p = paragraph(cursor_.position.paragraph_id);
        if (!p) return false;
        const std::string text = join_runs(*p);
        const std::size_t byte = byte_offset_for_codepoints(text, offset);
        const std::size_t prev = previous_grapheme_boundary(text, byte);
        const std::size_t target = byte_to_codepoint_offset(text, prev);
        reset_caret_navigation();
        return set_cursor_offset(cursor_.position.story, cursor_.position.paragraph_id, target, extend_selection, PositionAffinity::kUpstream);
    }
    auto idx = paragraph_index_in_story(cursor_.position.story, cursor_.position.paragraph_id);
    if (!idx || *idx == 0) return false;
    const auto ids = paragraph_ids_in_story(cursor_.position.story);
    const auto* prev = paragraph(ids[*idx - 1]);
    return prev && set_cursor_offset(cursor_.position.story, prev->paragraph_id, paragraph_length(*prev), extend_selection, PositionAffinity::kUpstream);
}

bool DocumentEditor::move_right(bool extend_selection) {
    reset_caret_navigation();
    if (cursor_.has_selection() && !extend_selection) { collapse_selection_to_end(); return true; }
    std::size_t offset = 0;
    if (!position_to_offset(cursor_.position, offset)) return false;
    const auto* p = paragraph(cursor_.position.paragraph_id);
    if (!p) return false;
    const std::string text = join_runs(*p);
    const std::size_t len = paragraph_length(*p);
    if (offset < len) {
        const std::size_t byte = byte_offset_for_codepoints(text, offset);
        const std::size_t next = next_grapheme_boundary(text, byte);
        const std::size_t target = byte_to_codepoint_offset(text, next);
        reset_caret_navigation();
        return set_cursor_offset(cursor_.position.story, p->paragraph_id, target, extend_selection, PositionAffinity::kDownstream);
    }
    auto idx = paragraph_index_in_story(cursor_.position.story, p->paragraph_id);
    if (!idx) return false;
    const auto ids = paragraph_ids_in_story(cursor_.position.story);
    if (*idx + 1 >= ids.size()) return false;
    return set_cursor_offset(cursor_.position.story, ids[*idx + 1], 0, extend_selection, PositionAffinity::kDownstream);
}

bool DocumentEditor::is_word_char(unsigned char c) {
    return std::isalnum(c) || c == '_' || c >= 0x80;
}

std::string DocumentEditor::trim_word_left(const std::string& text, std::size_t offset, std::size_t* start) {
    std::size_t i = std::min(offset, text.size());
    while (i > 0 && !is_word_char(static_cast<unsigned char>(text[i - 1]))) --i;
    while (i > 0 && is_word_char(static_cast<unsigned char>(text[i - 1]))) --i;
    if (start) *start = i;
    return text.substr(i, offset - i);
}

bool DocumentEditor::move_word_left(bool extend_selection) {
    reset_caret_navigation();
    std::size_t off = 0;
    if (!position_to_offset(cursor_.position, off)) return false;
    const auto* p = paragraph(cursor_.position.paragraph_id);
    if (!p) return false;
    const std::string text = join_runs(*p);
    const auto words = word_tokens(text);
    const std::size_t byte = byte_offset_for_codepoints(text, off);
    std::size_t target_byte = 0;
    bool found = false;
    for (const auto& w : words) {
        if (w.end < byte) { target_byte = w.begin; found = true; continue; }
        if (w.begin < byte && byte <= w.end) { target_byte = w.begin; found = true; break; }
        if (w.begin >= byte) break;
    }
    if (found) {
        const auto target = byte_to_codepoint_offset(text, target_byte);
        return set_cursor_offset(cursor_.position.story, p->paragraph_id, target, extend_selection, PositionAffinity::kDownstream);
    }
    if (off > 0) return set_cursor_offset(cursor_.position.story, p->paragraph_id, 0, extend_selection, PositionAffinity::kDownstream);
    auto idx = paragraph_index_in_story(cursor_.position.story, p->paragraph_id);
    if (!idx || *idx == 0) return false;
    const auto ids = paragraph_ids_in_story(cursor_.position.story);
    const auto* prev = paragraph(ids[*idx - 1]);
    return prev && set_cursor_offset(cursor_.position.story, prev->paragraph_id, paragraph_length(*prev), extend_selection, PositionAffinity::kUpstream);
}

bool DocumentEditor::move_word_right(bool extend_selection) {
    reset_caret_navigation();
    std::size_t off = 0;
    if (!position_to_offset(cursor_.position, off)) return false;
    const auto* p = paragraph(cursor_.position.paragraph_id);
    if (!p) return false;
    const std::string text = join_runs(*p);
    const auto words = word_tokens(text);
    const std::size_t byte = byte_offset_for_codepoints(text, off);
    const WordToken* containing = nullptr;
    const WordToken* next = nullptr;
    for (const auto& w : words) {
        if (w.begin <= byte && byte < w.end) { containing = &w; break; }
        if (w.begin > byte) { next = &w; break; }
    }
    if (containing) {
        const auto target = byte_to_codepoint_offset(text, containing->end);
        return set_cursor_offset(cursor_.position.story, p->paragraph_id, target, extend_selection, PositionAffinity::kUpstream);
    }
    if (next) {
        // Ctrl+Shift+Right extends through the separator and the next word;
        // ordinary Ctrl+Right stops at the next word's start.
        const auto target_byte = extend_selection ? next->end : next->begin;
        const auto target = byte_to_codepoint_offset(text, target_byte);
        return set_cursor_offset(cursor_.position.story, p->paragraph_id, target, extend_selection,
                                 extend_selection ? PositionAffinity::kUpstream : PositionAffinity::kDownstream);
    }
    auto idx = paragraph_index_in_story(cursor_.position.story, p->paragraph_id);
    if (!idx) return false;
    const auto ids = paragraph_ids_in_story(cursor_.position.story);
    if (*idx + 1 >= ids.size()) return false;
    return set_cursor_offset(cursor_.position.story, ids[*idx + 1], 0, extend_selection, PositionAffinity::kDownstream);
}

bool DocumentEditor::move_sentence_left(bool extend_selection) {
    reset_caret_navigation();
    std::size_t off = 0;
    if (!position_to_offset(cursor_.position, off)) return false;
    const auto* p = paragraph(cursor_.position.paragraph_id);
    if (!p) return false;
    const std::string text = join_runs(*p);
    const auto ranges = idoc::layout::unicode::split_graphemes(text);
    const std::size_t byte = byte_offset_for_codepoints(text, off);
    std::size_t target = 0;
    for (const auto& r : ranges) {
        if (r.end >= byte) break;
        std::size_t i = r.begin;
        const char32_t cp = idoc::layout::unicode::decode_next(text, i);
        if (sentence_terminator(cp)) target = r.end;
    }
    while (target < byte && target < text.size()) {
        std::size_t i = target;
        const char32_t cp = idoc::layout::unicode::decode_next(text, i);
        if (cp == U' ' || cp == U'\t' || cp == U'\n' || cp == U'\r') target = i;
        else break;
    }
    return set_cursor_offset(cursor_.position.story, p->paragraph_id, byte_to_codepoint_offset(text, target), extend_selection, PositionAffinity::kDownstream);
}

bool DocumentEditor::move_sentence_right(bool extend_selection) {
    reset_caret_navigation();
    std::size_t off = 0;
    if (!position_to_offset(cursor_.position, off)) return false;
    const auto* p = paragraph(cursor_.position.paragraph_id);
    if (!p) return false;
    const std::string text = join_runs(*p);
    const auto ranges = idoc::layout::unicode::split_graphemes(text);
    const std::size_t byte = byte_offset_for_codepoints(text, off);
    for (const auto& r : ranges) {
        if (r.begin < byte) continue;
        std::size_t i = r.begin;
        const char32_t cp = idoc::layout::unicode::decode_next(text, i);
        if (sentence_terminator(cp)) {
            std::size_t target = r.end;
            while (target < text.size()) {
                std::size_t j = target;
                const char32_t next = idoc::layout::unicode::decode_next(text, j);
                if (next == U' ' || next == U'\t') target = j; else break;
            }
            return set_cursor_offset(cursor_.position.story, p->paragraph_id, byte_to_codepoint_offset(text, target), extend_selection, PositionAffinity::kDownstream);
        }
    }
    return set_cursor_offset(cursor_.position.story, p->paragraph_id, paragraph_length(*p), extend_selection, PositionAffinity::kUpstream);
}

bool DocumentEditor::move_home(bool extend_selection) {
    reset_caret_navigation();
    return set_cursor_offset(cursor_.position.story, cursor_.position.paragraph_id, 0, extend_selection, PositionAffinity::kDownstream);
}

bool DocumentEditor::move_end(bool extend_selection) {
    reset_caret_navigation();
    const auto* p = paragraph(cursor_.position.paragraph_id);
    return p && set_cursor_offset(cursor_.position.story, p->paragraph_id, paragraph_length(*p), extend_selection, PositionAffinity::kUpstream);
}

bool DocumentEditor::move_document_start(bool extend_selection) {
    reset_caret_navigation();
    auto ids = paragraph_ids_in_story(cursor_.position.story);
    return !ids.empty() && set_cursor_offset(cursor_.position.story, ids.front(), 0, extend_selection);
}

bool DocumentEditor::move_document_end(bool extend_selection) {
    reset_caret_navigation();
    auto ids = paragraph_ids_in_story(cursor_.position.story);
    if (ids.empty()) return false;
    const auto* p = paragraph(ids.back());
    return p && set_cursor_offset(cursor_.position.story, p->paragraph_id, paragraph_length(*p), extend_selection, PositionAffinity::kUpstream);
}

std::vector<idoc::layout::unicode::ByteRange> DocumentEditor::grapheme_ranges(const std::string& text) {
    return idoc::layout::unicode::split_graphemes(text);
}

bool DocumentEditor::is_word_codepoint(char32_t cp) { return codepoint_is_word(cp); }
bool DocumentEditor::is_sentence_terminator(char32_t cp) { return sentence_terminator(cp); }

std::size_t DocumentEditor::byte_to_codepoint_offset(const std::string& text, std::size_t byte_offset) {
    byte_offset = std::min(byte_offset, text.size());
    std::size_t i = 0, count = 0;
    while (i < byte_offset) {
        idoc::layout::unicode::decode_next(text, i);
        ++count;
    }
    return count;
}

void DocumentEditor::reset_caret_navigation() {
    caret_navigation_.preferred_x.reset();
    caret_navigation_.visual_line_id.reset();
}

bool DocumentEditor::move_vertical(int direction, double current_x, const VerticalCaretResolver& resolver,
                                   bool extend_selection) {
    if ((direction != -1 && direction != 1) || !resolver) return false;
    if (!caret_navigation_.preferred_x) caret_navigation_.preferred_x = current_x;
    const auto next = resolver(cursor_.position, *caret_navigation_.preferred_x, direction);
    if (!next) return false;
    if (extend_selection) cursor_.extend_to(*next); else cursor_.set_position(*next);
    caret_navigation_.visual_line_id.reset();
    return true;
}

void DocumentEditor::select_all() {
    auto ids = paragraph_ids_in_story(cursor_.position.story);
    if (ids.empty()) return;
    const auto* first = paragraph(ids.front());
    const auto* last = paragraph(ids.back());
    if (!first || !last) return;
    cursor_.position = position_at_offset(cursor_.position.story, *last, paragraph_length(*last), PositionAffinity::kUpstream);
    cursor_.anchor = position_at_offset(cursor_.position.story, *first, 0);
}

bool DocumentEditor::select_word_at_cursor() {
    const auto* p = paragraph(cursor_.position.paragraph_id);
    if (!p) return false;
    std::size_t off = 0;
    if (!position_to_offset(cursor_.position, off)) return false;
    const std::string text = join_runs(*p);
    const auto words = word_tokens(text);
    const std::size_t byte = byte_offset_for_codepoints(text, off);
    for (const auto& w : words) {
        if (byte >= w.begin && byte <= w.end) {
            const std::size_t a = byte_to_codepoint_offset(text, w.begin);
            const std::size_t b = byte_to_codepoint_offset(text, w.end);
            cursor_.anchor = position_at_offset(cursor_.position.story, *p, a);
            cursor_.position = position_at_offset(cursor_.position.story, *p, b, PositionAffinity::kUpstream);
            reset_caret_navigation();
            return a != b;
        }
    }
    return false;
}

bool DocumentEditor::select_sentence_at_cursor() {
    const auto* p = paragraph(cursor_.position.paragraph_id);
    if (!p) return false;
    std::size_t off = 0;
    if (!position_to_offset(cursor_.position, off)) return false;
    const std::string text = join_runs(*p);
    const auto ranges = idoc::layout::unicode::split_graphemes(text);
    const std::size_t byte = byte_offset_for_codepoints(text, off);
    std::size_t begin = 0, end = text.size();
    for (const auto& r : ranges) {
        if (r.end < byte || (byte == text.size() && r.end == byte)) {
            std::size_t i = r.begin;
            const auto cp = idoc::layout::unicode::decode_next(text, i);
            if (sentence_terminator(cp)) begin = r.end;
        }
        if (r.begin >= byte) {
            std::size_t i = r.begin;
            const auto cp = idoc::layout::unicode::decode_next(text, i);
            if (sentence_terminator(cp)) { end = r.end; break; }
        }
    }
    while (begin < end) {
        std::size_t i = begin;
        const auto cp = idoc::layout::unicode::decode_next(text, i);
        if (cp == U' ' || cp == U'\t' || cp == U'\n' || cp == U'\r') begin = i; else break;
    }
    cursor_.anchor = position_at_offset(cursor_.position.story, *p, byte_to_codepoint_offset(text, begin));
    cursor_.position = position_at_offset(cursor_.position.story, *p, byte_to_codepoint_offset(text, end), PositionAffinity::kUpstream);
    reset_caret_navigation();
    return begin != end;
}

bool DocumentEditor::select_paragraph_at_cursor() {
    const auto* p = paragraph(cursor_.position.paragraph_id);
    if (!p) return false;
    cursor_.anchor = position_at_offset(cursor_.position.story, *p, 0);
    cursor_.position = position_at_offset(cursor_.position.story, *p, paragraph_length(*p), PositionAffinity::kUpstream);
    return true;
}

void DocumentEditor::collapse_selection_to_start() {
    if (!cursor_.has_selection()) return;
    auto n = index_.normalize_selection(cursor_.selection());
    cursor_.set_position(n.start);
}

void DocumentEditor::collapse_selection_to_end() {
    if (!cursor_.has_selection()) return;
    auto n = index_.normalize_selection(cursor_.selection());
    cursor_.set_position(n.end);
}

} // namespace idoc::editor
