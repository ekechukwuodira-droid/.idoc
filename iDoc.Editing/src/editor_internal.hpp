// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
// Private to the DocumentEditor implementation files. Not installed, not part of the public API.
#pragma once

#include "idoc/model/editor.hpp"
#include "idoc/resolve/style_resolver.hpp"
#include "idoc/resolve/numbering_resolver.hpp"
#include <algorithm>
#include <cctype>
#include <limits>
#include <stdexcept>
#include <utility>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

namespace idoc::editor::detail {
using namespace idoc::model;


inline std::size_t paragraph_length(const Paragraph& p) {
    std::size_t n = 0;
    for (const auto& r : p.runs) {
        n += DocumentEditor::utf8_codepoint_length(r.text);
    }
    return n;
}

inline std::size_t run_index_for_offset(const Paragraph& p, std::size_t offset, std::size_t& local,
                                 PositionAffinity affinity) {
    std::size_t total = 0;
    for (std::size_t i = 0; i < p.runs.size(); ++i) {
        const std::size_t len = DocumentEditor::utf8_codepoint_length(p.runs[i].text);
        if (offset < total + len) {
            local = offset - total;
            return i;
        }
        if (offset == total + len) {
            if (affinity == PositionAffinity::kUpstream) {
                local = len;
                return i;
            }
            if (i + 1 < p.runs.size()) {
                local = 0;
                return i + 1;
            }
            local = len;
            return i;
        }
        total += len;
    }
    local = 0;
    return p.runs.size();
}

inline std::string join_runs(const Paragraph& p) {
    std::string result;
    for (const auto& r : p.runs) result += r.text;
    return result;
}


inline bool codepoint_is_word(char32_t cp) {
    using namespace idoc::layout::unicode;
    if (cp == U'_') return true;
    if (is_extend(cp) || is_letter(cp)) return true;
    if ((cp >= U'0' && cp <= U'9') || (cp >= 0x0660 && cp <= 0x0669) ||
        (cp >= 0x06F0 && cp <= 0x06F9) || (cp >= 0x0966 && cp <= 0x096F) ||
        (cp >= 0xFF10 && cp <= 0xFF19)) return true;
    return false;
}

inline bool apostrophe_like(char32_t cp) {
    return cp == U'\'' || cp == 0x2019 || cp == 0x02BC;
}

inline bool hyphen_like(char32_t cp) {
    return cp == U'-' || cp == 0x2010 || cp == 0x2011 || cp == 0x2012 || cp == 0x2013;
}

struct WordToken {
    std::size_t begin = 0;
    std::size_t end = 0;
};

inline std::vector<WordToken> word_tokens(const std::string& text) {
    using namespace idoc::layout::unicode;
    const auto ranges = split_graphemes(text);
    std::vector<char32_t> base;
    base.reserve(ranges.size());
    for (const auto& r : ranges) {
        std::size_t i = r.begin;
        base.push_back(decode_next(text, i));
    }
    std::vector<WordToken> out;
    std::size_t i = 0;
    while (i < ranges.size()) {
        if (!codepoint_is_word(base[i])) { ++i; continue; }
        const std::size_t begin = ranges[i].begin;
        std::size_t j = i + 1;
        while (j < ranges.size()) {
            if (codepoint_is_word(base[j])) { ++j; continue; }
            if ((apostrophe_like(base[j]) || hyphen_like(base[j])) && j + 1 < ranges.size() &&
                codepoint_is_word(base[j + 1])) {
                j += 2;
                while (j < ranges.size() && codepoint_is_word(base[j])) ++j;
                continue;
            }
            break;
        }
        out.push_back({begin, ranges[j - 1].end});
        i = j;
    }
    return out;
}

inline bool sentence_terminator(char32_t cp) {
    return cp == U'.' || cp == U'!' || cp == U'?' || cp == 0x0964 || cp == 0x0965 ||
           cp == 0x3002 || cp == 0xFF01 || cp == 0xFF1F;
}

inline std::size_t previous_grapheme_boundary(const std::string& text, std::size_t byte) {
    if (byte == 0) return 0;
    const auto ranges = idoc::layout::unicode::split_graphemes(text);
    for (auto it = ranges.rbegin(); it != ranges.rend(); ++it) {
        if (it->end == byte) return it->begin;
        if (it->begin < byte && byte < it->end) return it->begin;
        if (it->end < byte) return it->begin;
    }
    return 0;
}

inline idoc::model::DocumentChangeSet build_change_set(const EditorSnapshot& before,
                                                    const DocumentContent& after_content,
                                                    const Tables* after_tables,
                                                    const DocumentObjects* after_objects,
                                                    DocumentChangeKind kind,
                                                    const std::string& change_id) {
    DocumentChangeSet change;
    change.kind = kind;
    change.change_id = change_id;
    change.layout_affecting = kind == DocumentChangeKind::kContent ||
                              kind == DocumentChangeKind::kFormatting ||
                              kind == DocumentChangeKind::kStructure ||
                              kind == DocumentChangeKind::kLayout ||
                              kind == DocumentChangeKind::kMetadata;
    change.full_layout = kind == DocumentChangeKind::kStructure ||
                         kind == DocumentChangeKind::kLayout ||
                         kind == DocumentChangeKind::kMetadata;

    if (change.full_layout) return change;

    std::unordered_map<std::string, const Paragraph*> old_paragraphs;
    std::unordered_map<std::string, const Paragraph*> new_paragraphs;
    for (const auto& p : before.content.paragraphs) old_paragraphs[p.paragraph_id] = &p;
    for (const auto& p : after_content.paragraphs) new_paragraphs[p.paragraph_id] = &p;
    std::unordered_set<std::string> ids;
    ids.reserve(old_paragraphs.size() + new_paragraphs.size());
    for (const auto& kv : old_paragraphs) ids.insert(kv.first);
    for (const auto& kv : new_paragraphs) ids.insert(kv.first);
    for (const auto& id : ids) {
        const auto old_it = old_paragraphs.find(id);
        const auto new_it = new_paragraphs.find(id);
        if (old_it == old_paragraphs.end() || new_it == new_paragraphs.end() ||
            !(*old_it->second == *new_it->second)) {
            change.affected_paragraph_ids.push_back(id);
        }
    }

    if (before.tables && after_tables && !(*before.tables == *after_tables)) {
        change.layout_affecting = true;
        change.affected_table_ids.reserve(after_tables->tables.size());
        for (const auto& table : after_tables->tables) change.affected_table_ids.push_back(table.table_id);
        if (before.tables) for (const auto& table : before.tables->tables) {
            if (std::find_if(after_tables->tables.begin(), after_tables->tables.end(),
                             [&](const auto& t) { return t.table_id == table.table_id; }) == after_tables->tables.end())
                change.affected_table_ids.push_back(table.table_id);
        }
    }
    if (before.objects && after_objects && !(*before.objects == *after_objects)) {
        change.layout_affecting = true;
        for (const auto& object : after_objects->objects) change.affected_object_ids.push_back(object.object_id);
        if (before.objects) for (const auto& object : before.objects->objects) {
            if (std::find_if(after_objects->objects.begin(), after_objects->objects.end(),
                             [&](const auto& o) { return o.object_id == object.object_id; }) == after_objects->objects.end())
                change.affected_object_ids.push_back(object.object_id);
        }
    }

    // Annotation/revision mutations are paint-only unless the document model
    // itself changed. Content/formatting mutations with no detectable paragraph
    // diff are conservatively promoted to a full layout invalidation.
    if (change.layout_affecting && change.affected_paragraph_ids.empty() &&
        change.affected_table_ids.empty() && change.affected_object_ids.empty()) {
        change.full_layout = true;
    }
    return change;
}

template <typename T, typename GetId>
std::vector<EditorEntityChange<T>> diff_entities(const std::vector<T>& before,
                                                  const std::vector<T>& after,
                                                  GetId get_id) {
    std::unordered_map<std::string, const T*> old_map;
    std::unordered_map<std::string, const T*> new_map;
    for (const auto& x : before) old_map[get_id(x)] = &x;
    for (const auto& x : after) new_map[get_id(x)] = &x;
    std::unordered_set<std::string> ids;
    ids.reserve(old_map.size() + new_map.size());
    for (const auto& [id, _] : old_map) ids.insert(id);
    for (const auto& [id, _] : new_map) ids.insert(id);

    std::vector<EditorEntityChange<T>> out;
    for (const auto& id : ids) {
        const auto oi = old_map.find(id);
        const auto ni = new_map.find(id);
        const bool changed = oi == old_map.end() || ni == new_map.end() || !(*oi->second == *ni->second);
        if (!changed) continue;
        EditorEntityChange<T> c;
        c.id = id;
        if (oi != old_map.end()) c.before = *oi->second;
        if (ni != new_map.end()) c.after = *ni->second;
        out.push_back(std::move(c));
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
    return out;
}

template <typename T, typename GetId>
std::vector<std::string> entity_order(const std::vector<T>& values, GetId get_id) {
    std::vector<std::string> out;
    out.reserve(values.size());
    for (const auto& value : values) out.push_back(get_id(value));
    return out;
}

inline EditorChangeSet build_editor_delta(const EditorSnapshot& before, const EditorSnapshot& after,
                                   const DocumentChangeSet& metadata) {
    EditorChangeSet out;
    out.metadata = metadata;
    out.cursor_before = before.cursor;
    out.cursor_after = after.cursor;
    out.pending_before = before.pending_run_props;
    out.pending_after = after.pending_run_props;

    out.paragraph_order_before = entity_order(before.content.paragraphs, [](const Paragraph& p) { return p.paragraph_id; });
    out.paragraph_order_after = entity_order(after.content.paragraphs, [](const Paragraph& p) { return p.paragraph_id; });
    out.paragraphs = diff_entities(before.content.paragraphs, after.content.paragraphs, [](const Paragraph& p) { return p.paragraph_id; });

    out.section_order_before = entity_order(before.sections.sections, [](const Section& x) { return x.section_id; });
    out.section_order_after = entity_order(after.sections.sections, [](const Section& x) { return x.section_id; });
    out.sections = diff_entities(before.sections.sections, after.sections.sections, [](const Section& x) { return x.section_id; });

    if (before.tables || after.tables) {
        const auto& b = before.tables ? before.tables->tables : std::vector<Table>{};
        const auto& a = after.tables ? after.tables->tables : std::vector<Table>{};
        out.table_order_before = entity_order(b, [](const Table& x) { return x.table_id; });
        out.table_order_after = entity_order(a, [](const Table& x) { return x.table_id; });
        out.tables = diff_entities(b, a, [](const Table& x) { return x.table_id; });
    }
    if (before.objects || after.objects) {
        const auto& b = before.objects ? before.objects->objects : std::vector<DocumentObject>{};
        const auto& a = after.objects ? after.objects->objects : std::vector<DocumentObject>{};
        out.object_order_before = entity_order(b, [](const DocumentObject& x) { return x.object_id; });
        out.object_order_after = entity_order(a, [](const DocumentObject& x) { return x.object_id; });
        out.objects = diff_entities(b, a, [](const DocumentObject& x) { return x.object_id; });
    }

    if (!(before.styles == after.styles)) out.styles = std::make_pair(before.styles, after.styles);
    if (!(before.numbering == after.numbering)) out.numbering = std::make_pair(before.numbering, after.numbering);
    if (!(before.fields == after.fields)) out.fields = std::make_pair(before.fields, after.fields);
    if (!(before.notes == after.notes)) out.notes = std::make_pair(before.notes, after.notes);
    if (!(before.comments == after.comments)) out.comments = std::make_pair(before.comments, after.comments);
    if (!(before.bookmarks_hyperlinks == after.bookmarks_hyperlinks))
        out.bookmarks_hyperlinks = std::make_pair(before.bookmarks_hyperlinks, after.bookmarks_hyperlinks);
    // Revision history is externally observable (for example Track Changes and
    // collaboration services may append revisions between editor commands). Keep
    // a baseline on every undo record so an external revision mutation can be
    // folded into the current undo unit instead of being silently lost.
    if (before.revision_log || after.revision_log)
        out.revision_log = std::make_pair(before.revision_log, after.revision_log);
    return out;
}

template <typename T, typename GetId>
bool apply_ordered_entities(std::vector<T>& target, const std::vector<std::string>& order,
                            const std::vector<EditorEntityChange<T>>& changes, bool forward, GetId get_id) {
    std::unordered_map<std::string, T> current;
    current.reserve(target.size());
    for (const auto& x : target) current.emplace(get_id(x), x);
    std::unordered_map<std::string, const EditorEntityChange<T>*> changed;
    changed.reserve(changes.size());
    for (const auto& c : changes) changed.emplace(c.id, &c);

    std::vector<T> rebuilt;
    rebuilt.reserve(order.size());
    for (const auto& id : order) {
        auto ci = changed.find(id);
        if (ci != changed.end()) {
            const auto& c = *ci->second;
            const auto& selected = forward ? c.after : c.before;
            if (!selected) return false; // target state says this entity must be absent
            rebuilt.push_back(*selected);
            continue;
        }
        auto cur = current.find(id);
        if (cur == current.end()) return false;
        rebuilt.push_back(cur->second);
    }
    target = std::move(rebuilt);
    return true;
}

inline bool cursors_equal(const DocumentCursor& a, const DocumentCursor& b) {
    return a.position == b.position && a.anchor == b.anchor;
}

inline std::size_t changed_entity_count(const EditorChangeSet& c) {
    return c.paragraphs.size() + c.sections.size() + c.tables.size() + c.objects.size() +
           (c.styles ? 1u : 0u) + (c.numbering ? 1u : 0u) + (c.fields ? 1u : 0u) +
           (c.notes ? 1u : 0u) + (c.comments ? 1u : 0u) + (c.bookmarks_hyperlinks ? 1u : 0u) +
           (c.revision_log ? 1u : 0u);
}

inline std::size_t next_grapheme_boundary(const std::string& text, std::size_t byte) {
    if (byte >= text.size()) return text.size();
    const auto ranges = idoc::layout::unicode::split_graphemes(text);
    for (const auto& r : ranges) {
        if (r.begin <= byte && byte < r.end) return r.end;
        if (r.begin > byte) return r.end;
    }
    return text.size();
}


} // namespace idoc::editor::detail
