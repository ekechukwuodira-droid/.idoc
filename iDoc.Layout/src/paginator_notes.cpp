// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
// Footnote and endnote layout for the paginator.
// Shared types live in paginator_internal.hpp.

#include "paginator_internal.hpp"

namespace idoc::layout::detail {

void layout_footnotes(const PhaseContext& ctx, const model::FootnotesEndnotes& notes, DocumentLayoutResult& out, NoteState& st) {
    // Populate authoritative footnote geometry after pagination.  Footnotes are
    // resolved from the actual body marker order, not note IDs.  A continuation
    // is inserted immediately after the page on which the note starts, so it
    // can never be silently appended to the end of an otherwise unrelated
    // document.  This pass also owns the authoritative visible marker labels.
    {
        LineBreaker note_breaker(ctx.metrics, ctx.options);
        auto break_note_cached = [&](const model::Paragraph& paragraph, const auto& paragraph_format, uint32_t width) -> std::vector<LineBox> {
            const uint64_t context_key = paragraph_layout_context_key(paragraph_format, ctx.options);
            if (ctx.paragraph_cache) { if (auto cached = ctx.paragraph_cache->get(paragraph, width, context_key)) return *cached; }
            auto lines = note_breaker.break_paragraph(paragraph, paragraph_format, ctx.resolver, width);
            if (ctx.paragraph_cache) ctx.paragraph_cache->put(paragraph, width, lines, context_key);
            return lines;
        };
        std::unordered_map<std::string, std::vector<PositionedLine>> note_lines;
        std::unordered_map<std::string, const model::Note*> note_defs;
        for (const auto& note : notes.footnotes) {
            note_defs[note.note_id] = &note;
            auto& dst = note_lines[note.note_id];
            uint32_t yy = 0;
            for (const auto& ref : note.content) {
                if (ref.type != model::ContentType::kParagraph) {
                    out.warnings.push_back("Footnote table content requires recursive note-flow support: " + note.note_id);
                    continue;
                }
                auto it = ctx.by_id.find(ref.content_id);
                if (it == ctx.by_id.end()) {
                    out.warnings.push_back("Footnote references missing paragraph: " + note.note_id + ": " + ref.content_id);
                    continue;
                }
                const auto pf = ctx.resolver.resolve_paragraph(*it->second);
                const uint32_t width = out.pages.empty()
                    ? kDefaultPageWidth
                    : std::max<uint32_t>(1, out.pages.front().width_twips -
                        clamp_margin(out.pages.front().margins.left) - clamp_margin(out.pages.front().margins.right));
                auto lines = break_note_cached(*it->second, pf, width);
                for (auto& line : lines) {
                    PositionedLine pl;
                    pl.paragraph_id = it->second->paragraph_id;
                    pl.page = 1;
                    pl.column = 0;
                    pl.x_twips = 0;
                    pl.y_twips = yy;
                    pl.line = std::move(line);
                    yy += pl.line.height_twips;
                    dst.push_back(std::move(pl));
                }
            }
        }

        // Collect marker references in visual document order.  Never sort by
        // note_id: identifiers are storage keys, not numbering order.
        auto collect_refs = [](const PageLayout& page) {
            std::vector<std::string> refs;
            auto collect_line = [&](const PositionedLine& pl) {
                for (const auto& atom : pl.line.atoms) {
                    if (atom.is_note_marker && atom.note_kind &&
                        *atom.note_kind == model::NoteKind::kFootnote && !atom.note_id.empty()) {
                        if (std::find(refs.begin(), refs.end(), atom.note_id) == refs.end()) refs.push_back(atom.note_id);
                    }
                }
            };
            for (const auto& line : page.lines) collect_line(line);
            for (const auto& table : page.tables)
                for (const auto& row : table.rows)
                    for (const auto& cell : row.cells)
                        for (const auto& line : cell.lines) collect_line(line);
            return refs;
        };
        auto collect_endnote_refs = [](const PageLayout& page) {
            std::vector<std::string> refs;
            auto collect_line = [&](const PositionedLine& pl) {
                for (const auto& atom : pl.line.atoms) {
                    if (atom.is_note_marker && atom.note_kind &&
                        *atom.note_kind == model::NoteKind::kEndnote && !atom.note_id.empty()) {
                        if (std::find(refs.begin(), refs.end(), atom.note_id) == refs.end()) refs.push_back(atom.note_id);
                    }
                }
            };
            for (const auto& line : page.lines) collect_line(line);
            for (const auto& table : page.tables)
                for (const auto& row : table.rows)
                    for (const auto& cell : row.cells)
                        for (const auto& line : cell.lines) collect_line(line);
            return refs;
        };

        // Assign labels page-by-page. Continuous notes continue through a
        // section; per-section notes restart on the section boundary; per-page
        // notes increment within the page instead of incorrectly assigning 1 to
        // every marker on the same page.
        uint32_t continuous_number = 0;
        std::string numbering_section;
        for (auto& page : out.pages) {
            const auto refs = collect_refs(page);
            const auto end_refs = collect_endnote_refs(page);
            if (numbering_section != page.section_id) {
                continuous_number = 0;
                numbering_section = page.section_id;
            }
            uint32_t page_number = 0;
            for (const auto& id : refs) {
                auto it = note_defs.find(id);
                if (it == note_defs.end()) continue;
                const auto& note = *it->second;
                const uint32_t number = note.restart_rule == model::NoteRestartRule::kPerPage
                    ? ++page_number : ++continuous_number;
                st.labels_by_note[note_key(model::NoteKind::kFootnote, id)] = note_label(note, number);
            }
            for (const auto& id : end_refs) {
                if (st.seen_endnotes.insert(id).second) st.ordered_endnotes.push_back(id);
            }
        }

        uint32_t endnote_continuous = 0;
        std::string endnote_section;
        for (const auto& page : out.pages) {
            const auto refs = collect_endnote_refs(page);
            if (refs.empty()) continue;
            if (endnote_section != page.section_id) {
                endnote_continuous = 0;
                endnote_section = page.section_id;
            }
            uint32_t page_number = 0;
            for (const auto& id : refs) {
                const auto it = std::find_if(notes.endnotes.begin(), notes.endnotes.end(),
                    [&](const auto& n) { return n.note_id == id; });
                if (it == notes.endnotes.end()) continue;
                const uint32_t number = it->restart_rule == model::NoteRestartRule::kPerPage
                    ? ++page_number : ++endnote_continuous;
                st.labels_by_note[note_key(model::NoteKind::kEndnote, id)] = note_label(*it, number);
            }
        }
        for (const auto& note : notes.endnotes) {
            if (st.seen_endnotes.insert(note.note_id).second) st.ordered_endnotes.push_back(note.note_id);
        }

        // Synchronize the visible body marker with the authoritative label.
        // The source marker remains available through source_begin/source_end,
        // but renderers must draw the computed label, not the stale cached glyph.
        for (auto& page : out.pages) {
            auto patch_line = [&](PositionedLine& line) {
                for (auto& atom : line.line.atoms) {
                    if (!atom.is_note_marker || atom.note_id.empty()) continue;
                    const auto it = st.labels_by_note.find(note_key(*atom.note_kind, atom.note_id));
                    if (it == st.labels_by_note.end()) continue;
                    atom.text = it->second;
                }
            };
            for (auto& line : page.lines) patch_line(line);
            for (auto& table : page.tables)
                for (auto& row : table.rows)
                    for (auto& cell : row.cells)
                        for (auto& line : cell.lines) patch_line(line);
        }

        // Place the first part of every note on its marker page.  Remaining
        // lines are packed into continuation pages immediately following that
        // page.  This guarantees page locality and makes multi-page notes
        // deterministic even when later body pages already exist.
        std::vector<PageLayout> final_pages;
        final_pages.reserve(out.pages.size() + note_lines.size());
        for (std::size_t pi = 0; pi < out.pages.size(); ++pi) {
            PageLayout page = std::move(out.pages[pi]);
            const auto refs = collect_refs(page);
            std::unordered_map<std::string, std::size_t> cursors;

            const uint32_t footer_reserve = clamp_margin(page.margins.bottom) / 2;
            const uint32_t body_bottom = page.height_twips > clamp_margin(page.margins.bottom) + footer_reserve
                ? page.height_twips - clamp_margin(page.margins.bottom) - footer_reserve
                : page.height_twips;
            uint64_t requested_note_area = 120;
            for (const auto& id : refs) { auto it = note_lines.find(id); if (it != note_lines.end()) for (const auto& line : it->second) requested_note_area += line.line.height_twips; }
            const uint32_t page_note_area = static_cast<uint32_t>(std::min<uint64_t>(requested_note_area, body_bottom > clamp_margin(page.margins.top) ? body_bottom - clamp_margin(page.margins.top) : 0));
            const uint32_t top = std::max<uint32_t>(clamp_margin(page.margins.top), body_bottom > page_note_area ? body_bottom - page_note_area : clamp_margin(page.margins.top));
            uint32_t y_note = body_bottom;

            for (const auto& id : refs) {
                auto it = note_lines.find(id);
                if (it == note_lines.end()) continue;
                auto& pos = cursors[id];
                uint32_t available = y_note > top ? y_note - top : 0;
                while (pos < it->second.size() && available > 0) {
                    const auto& src = it->second[pos];
                    if (src.line.height_twips > available) break;
                    NoteLineLayout nl;
                    nl.note_id = id;
                    nl.kind = model::NoteKind::kFootnote;
                    nl.page = page.page_number;
                    nl.x_twips = clamp_margin(page.margins.left);
                    nl.width_twips = page.width_twips > clamp_margin(page.margins.left) + clamp_margin(page.margins.right)
                        ? page.width_twips - clamp_margin(page.margins.left) - clamp_margin(page.margins.right) : 1;
                    nl.y_twips = y_note - src.line.height_twips;
                    nl.continuation = pos > 0;
                    nl.label = st.labels_by_note[note_key(model::NoteKind::kFootnote, id)];
                    nl.line = src;
                    nl.line.page = page.page_number;
                    nl.line.x_twips = nl.x_twips;
                    nl.line.y_twips = nl.y_twips;
                    page.note_lines.push_back(std::move(nl));
                    y_note -= src.line.height_twips;
                    available = y_note > top ? y_note - top : 0;
                    ++pos;
                }
            }

            final_pages.push_back(std::move(page));

            // Pack all overflow from this page into one or more immediate
            // continuation pages.  Each continuation page retains the section
            // identity and header/footer geometry of the originating page.
            std::vector<std::pair<std::string, std::size_t>> overflow;
            for (const auto& id : refs) {
                auto it = note_lines.find(id);
                if (it != note_lines.end() && cursors[id] < it->second.size()) overflow.emplace_back(id, cursors[id]);
            }
            if (overflow.empty()) continue;

            std::size_t continuation_index = 0;
            while (!overflow.empty()) {
                ++continuation_index;
                PageLayout cont = final_pages.back();
                cont.lines.clear();
                cont.tables.clear();
                cont.note_lines.clear();
                cont.page_number = static_cast<uint32_t>(final_pages.size() + 1);
                cont.section_page_number = page.section_page_number +
                    static_cast<uint32_t>(continuation_index);
                cont.note_lines.reserve(overflow.size() * 2);

                const uint32_t cfooter_reserve = clamp_margin(cont.margins.bottom) / 2;
                const uint32_t cbottom = cont.height_twips > clamp_margin(cont.margins.bottom) + cfooter_reserve
                    ? cont.height_twips - clamp_margin(cont.margins.bottom) - cfooter_reserve : cont.height_twips;
                const uint32_t ctop = clamp_margin(cont.margins.top);
                uint32_t cy = cbottom;
                std::vector<std::pair<std::string, std::size_t>> next;

                // Render overflow in document marker order.  A note's first
                // continuation line is flagged; subsequent lines remain part
                // of the same continuation run.
                for (const auto& entry : overflow) {
                    const auto& id = entry.first;
                    auto& pos = cursors[id];
                    const auto& lines = note_lines[id];
                    while (pos < lines.size()) {
                        const auto& src = lines[pos];
                        if (src.line.height_twips > (cy > ctop ? cy - ctop : 0)) break;
                        cy -= src.line.height_twips;
                        NoteLineLayout nl;
                        nl.note_id = id;
                        nl.kind = model::NoteKind::kFootnote;
                        nl.page = cont.page_number;
                        nl.x_twips = clamp_margin(cont.margins.left);
                        nl.width_twips = cont.width_twips > clamp_margin(cont.margins.left) + clamp_margin(cont.margins.right)
                            ? cont.width_twips - clamp_margin(cont.margins.left) - clamp_margin(cont.margins.right) : 1;
                        nl.y_twips = cy;
                        nl.continuation = true;
                        nl.label = st.labels_by_note[note_key(model::NoteKind::kFootnote, id)];
                        nl.line = src;
                        nl.line.page = cont.page_number;
                        nl.line.x_twips = nl.x_twips;
                        nl.line.y_twips = cy;
                        cont.note_lines.push_back(std::move(nl));
                        ++pos;
                    }
                    if (pos < lines.size()) next.emplace_back(id, pos);
                }
                final_pages.push_back(std::move(cont));
                overflow = std::move(next);
            }
        }
        out.pages = std::move(final_pages);
    }
}

void layout_endnotes(const PhaseContext& ctx, const model::FootnotesEndnotes& notes, DocumentLayoutResult& out, NoteState& st) {
    // Endnotes are a terminal story: they never consume a body page's footnote
    // area. They are paginated after the last section page using the same
    // typography and canonical note content.
    if (!notes.endnotes.empty()) {
        idoc::layout::LineBreaker end_breaker(ctx.metrics, ctx.options);
        auto break_end_cached = [&](const model::Paragraph& paragraph, const auto& paragraph_format, uint32_t width) -> std::vector<LineBox> {
            const uint64_t context_key = paragraph_layout_context_key(paragraph_format, ctx.options);
            if (ctx.paragraph_cache) { if (auto cached = ctx.paragraph_cache->get(paragraph, width, context_key)) return *cached; }
            auto lines = end_breaker.break_paragraph(paragraph, paragraph_format, ctx.resolver, width);
            if (ctx.paragraph_cache) ctx.paragraph_cache->put(paragraph, width, lines, context_key);
            return lines;
        };
        const auto& last_section = *ctx.section_list.back();
        const auto esize = model::effective_page_size(last_section.page_setup);
        const uint32_t ew = esize.width ? esize.width : kDefaultPageWidth;
        const uint32_t eh = esize.height ? esize.height : kDefaultPageHeight;
        const uint32_t ml = clamp_margin(last_section.page_setup.margins.left) + last_section.page_setup.margins.gutter;
        const uint32_t mt = clamp_margin(last_section.page_setup.margins.top);
        const uint32_t mr = clamp_margin(last_section.page_setup.margins.right);
        const uint32_t mb = clamp_margin(last_section.page_setup.margins.bottom);
        const uint32_t bw = ew > ml + mr ? ew - ml - mr : 1;
        const uint32_t bb = eh > mb ? eh - mb : eh;
        PageLayout ep; ep.page_number = static_cast<uint32_t>(out.pages.size() + 1); ep.section_page_number = 1; ep.section_id = "__endnotes"; ep.width_twips=ew; ep.height_twips=eh; ep.margins=last_section.page_setup.margins;
        uint32_t ey = mt;
        auto reset_end_page = [&]() {
            ep = PageLayout{}; ep.page_number=static_cast<uint32_t>(out.pages.size()+1); ep.section_page_number=1; ep.section_id="__endnotes"; ep.width_twips=ew; ep.height_twips=eh; ep.margins=last_section.page_setup.margins; ey=mt;
        };
        for (const auto& endnote_id : st.ordered_endnotes) {
            auto note_it = std::find_if(notes.endnotes.begin(), notes.endnotes.end(),
                [&](const auto& n) { return n.note_id == endnote_id; });
            if (note_it == notes.endnotes.end()) continue;
            const auto& note = *note_it;
            const std::string end_label = st.labels_by_note.count(note_key(model::NoteKind::kEndnote, note.note_id))
                ? st.labels_by_note.at(note_key(model::NoteKind::kEndnote, note.note_id))
                : note_label(note, static_cast<uint32_t>(st.ordered_endnotes.size() + 1));
            for (const auto& ref : note.content) {
                if (ref.type != model::ContentType::kParagraph) {
                    out.warnings.push_back("Endnote contains unsupported table content in note " + note.note_id);
                    continue;
                }
                auto it = ctx.by_id.find(ref.content_id);
                if (it == ctx.by_id.end()) { out.warnings.push_back("Endnote references missing paragraph: " + ref.content_id); continue; }
                const auto pf = ctx.resolver.resolve_paragraph(*it->second);
                auto lines = break_end_cached(*it->second, pf, bw);
                for (auto& line : lines) {
                    if (ey + line.height_twips > bb && !ep.note_lines.empty()) { out.pages.push_back(std::move(ep)); reset_end_page(); }
                    NoteLineLayout nl; nl.note_id=note.note_id; nl.kind=model::NoteKind::kEndnote; nl.page=ep.page_number; nl.x_twips=ml; nl.y_twips=ey; nl.width_twips=bw; nl.label=end_label; nl.line.paragraph_id=it->second->paragraph_id; nl.line.page=ep.page_number; nl.line.column=0; nl.line.x_twips=ml; nl.line.y_twips=ey; nl.line.line=std::move(line);
                    ep.note_lines.push_back(std::move(nl)); ey += ep.note_lines.back().line.line.height_twips;
                }
            }
        }
        if (!ep.note_lines.empty()) out.pages.push_back(std::move(ep));
    }
}

} // namespace idoc::layout::detail
