// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/resolve/numbering_resolver.hpp"
#include <algorithm>
#include <cstdint>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>
#include <unordered_map>
#include "idoc/capi/idoc_capi.h"
#include "idoc/autocorrect/autocorrect.hpp"
#include "imedia/codecs.h"
#include "idoc/model/paragraph.hpp"
#include "idoc/model/sections.hpp"
#include "idoc/model/styles.hpp"
#include "idoc/model/numbering.hpp"
#include "idoc/model/document_state.hpp"
#include "idoc/model/annotations.hpp"
#include "idoc/model/objects.hpp"
#include "idoc/model/resources.hpp"
#include "idoc/model/fields.hpp"
#include "idoc/model/theme.hpp"
#include "idoc/model/metadata.hpp"
#include "idoc/model/layout_cache.hpp"
#include "idoc/model/preserved_unknown.hpp"
#include "idoc/model/revision_log.hpp"
#include "idoc/model/document_validator.hpp"
#include "idoc/model/document_position.hpp"
#include "idoc/layout/layout_engine.hpp"
#include "idoc/layout/layout_cache_runtime.hpp"
#include "idoc/layout/layout_scheduler.hpp"
#include "idoc/recovery/recovery_journal.hpp"
#include "idoc/layout/text_metrics.hpp"
#include "idoc/render/display_list.hpp"
#include "idoc/resolve/style_resolver.hpp"
#include "idoc/resolve/toc_builder.hpp"
#include "idoc/model/editor.hpp"
#include "idoc/serde/metadata_serde.hpp"
#include "idoc/serde/paragraph_serde.hpp"
#include "idoc/serde/sections_serde.hpp"
#include "idoc/serde/styles_serde.hpp"
#include "idoc/serde/numbering_serde.hpp"
#include "idoc/serde/annotations_serde.hpp"
#include "idoc/serde/theme_serde.hpp"
#include "idoc/serde/fields_serde.hpp"
#include "idoc/serde/resources_serde.hpp"
#include "idoc/serde/preserved_unknown_serde.hpp"
#include "idoc/serde/layout_cache_serde.hpp"
#include "idoc/serde/revision_log_serde.hpp"
#include "idoc/serde/tables_serde.hpp"
#include "idoc/serde/objects_serde.hpp"
#include "idoc/container/native_file.hpp"
#include "idoc/container/container_writer.hpp"
#include "idoc/container/block_types.hpp"
#include "idoc/publishing/publishing.hpp"
#include "idoc/ooxml/docx.hpp"

#include <algorithm>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>
#include <optional>
#include <chrono>
#include <ctime>
#include <sstream>
#include <unordered_set>
#include <stdexcept>
#include <mutex>

namespace {

thread_local std::string g_last_error;

void set_error(const char* msg) {
    g_last_error = msg ? msg : "";
}


void clear_error() { g_last_error.clear(); }


static bool write_binary_file(const std::filesystem::path& path, const std::vector<uint8_t>& bytes, std::string* error) {
    try {
        if (path.empty()) { if (error) *error = "output path is empty"; return false; }
        // Built on the wide path: path.string() throws for names outside the ANSI code page (for example Igbo letters).
        std::filesystem::path tmp = path; tmp += L".tmp-idoc";
        { std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
          if (!f) { if (error) *error = "cannot create output file"; return false; }
          f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
          f.flush();
          if (!f) { if (error) *error = "failed writing output file"; return false; }
        }
        // rename replaces the target in one step; removing it first lost the old file whenever the rename then failed.
        std::error_code ec;
        std::filesystem::rename(tmp, path, ec);
        if (ec) { std::error_code ignored; std::filesystem::remove(tmp, ignored); if (error) *error = "failed committing output file: " + ec.message(); return false; }
        return true;
    } catch (const std::exception& e) { if (error) *error=e.what(); return false; }
}

class SnapshotWriter final {
public:
    void u8(uint8_t v) { data_.push_back(v); }
    void u32(uint32_t v) { for (int i=0;i<4;++i) data_.push_back(static_cast<uint8_t>(v>>(i*8))); }
    void u64(uint64_t v) { for (int i=0;i<8;++i) data_.push_back(static_cast<uint8_t>(v>>(i*8))); }
    void i32(int32_t v) { u32(static_cast<uint32_t>(v)); }
    void f32(float v) { uint32_t bits=0; std::memcpy(&bits,&v,sizeof(bits)); u32(bits); }
    void str(const std::string& v) { u32(static_cast<uint32_t>(v.size())); data_.insert(data_.end(), v.begin(), v.end()); }
    void boolean(bool v) { u8(v ? 1 : 0); }
    void bytes(const std::vector<uint8_t>& v) { u32(static_cast<uint32_t>(v.size())); data_.insert(data_.end(),v.begin(),v.end()); }
    const std::vector<uint8_t>& data() const noexcept { return data_; }
private:
    std::vector<uint8_t> data_;
};


void refresh_layout_cache_from_result(idoc::model::LayoutCache& cache,
                                      const idoc::layout::DocumentLayoutResult& result,
                                      const idoc::model::DocumentContent& content,
                                      const idoc::model::Fields& fields,
                                      uint64_t generation) {
    cache = {};
    cache.generation = static_cast<uint32_t>(generation & 0xffffffffu);
    for (const auto& page : result.pages) {
        idoc::model::PageGeometry g;
        g.page_number = page.page_number; g.section_page_number = page.section_page_number; g.page_width_twips = page.width_twips;
        g.page_height_twips = page.height_twips; g.section_id = page.section_id;
        for (const auto& line : page.lines) {
            idoc::model::ContentRef ref{idoc::model::ContentType::kParagraph, line.paragraph_id};
            g.content_block_refs.push_back(ref); g.slices.push_back({ref,0,1,line.column});
        }
        for (const auto& table : page.tables) {
            idoc::model::ContentRef ref{idoc::model::ContentType::kTable, table.table_id};
            g.content_block_refs.push_back(ref); g.slices.push_back({ref,table.fragment_index,table.fragment_index+1,0});
        }
        std::unordered_set<std::string> seen_notes;
        for (const auto& nl : page.note_lines) {
            const auto key=std::to_string(static_cast<int>(nl.kind))+":"+nl.note_id;
            if (seen_notes.insert(key).second) g.note_placements.push_back({nl.kind,nl.note_id,nl.continuation});
        }
        for (const auto& p : content.paragraphs) for (const auto& r : p.runs) if (r.field_ref &&
            std::find(g.field_ids.begin(),g.field_ids.end(),r.field_ref->field_id)==g.field_ids.end()) g.field_ids.push_back(r.field_ref->field_id);
        cache.pages.push_back(std::move(g));
    }
    for (const auto& f : fields.fields) cache.field_results[f.field_id]=f.cached_result;
}

struct BackgroundLayoutInput {
    idoc::model::Metadata metadata;
    idoc::model::DocumentContent content;
    idoc::model::Sections sections;
    idoc::model::Styles styles;
    idoc::model::NumberingDefinitions numbering;
    idoc::model::Tables tables;
    idoc::model::Fields fields;
    idoc::model::FootnotesEndnotes notes;
    idoc::model::Comments comments;
    idoc::model::BookmarksHyperlinks bookmarks_hyperlinks;
    idoc::model::ResourceIndex resources;
    idoc::model::RevisionLog revisions;
    idoc::model::DocumentObjects objects;
    idoc::model::LayoutCache layout_cache;
};

idoc::layout::DocumentLayoutResult build_background_layout(BackgroundLayoutInput input,
                                                            const std::atomic_bool& cancelled) {
    // List labels for every list paragraph (see build_layout).
    std::unordered_map<std::string, std::string> list_labels;
    try { for (auto& [id, r] : idoc::resolve::NumberingResolver(input.numbering).resolve_all(input.content.paragraphs)) list_labels[id] = r.display_text; } catch (...) {}
    idoc::resolve::StyleResolver resolver(input.styles);
    resolver.set_lists(&input.numbering, &list_labels);
    idoc::layout::LineBreakerOptions options;
    options.record_cluster_advances = true;
    options.record_glyph_runs = true;
    options.language = input.metadata.language.empty() ? "en-US" : input.metadata.language;
#ifdef _WIN32
    idoc::layout::WordTextMetrics metrics(options.language);
#else
    idoc::layout::StubTextMetrics metrics;
#endif
    idoc::layout::ParagraphLayoutCache paragraph_cache;
    idoc::layout::LayoutEngine engine(resolver, metrics, options);

    if (cancelled.load(std::memory_order_acquire)) return {};
    auto first = engine.layout(input.sections,input.content,input.tables,input.notes,&paragraph_cache,&input.objects);
    refresh_layout_cache_from_result(input.layout_cache, first, input.content, input.fields, 0);

    idoc::model::DocumentIndex::Sources sources;
    sources.document_content=&input.content; sources.tables=&input.tables; sources.notes=&input.notes; sources.numbering=&input.numbering;
    sources.styles=&input.styles; sources.fields=&input.fields; sources.comments=&input.comments; sources.bookmarks_hyperlinks=&input.bookmarks_hyperlinks;
    sources.resources=&input.resources; sources.revisions=&input.revisions; sources.sections=&input.sections; sources.objects=&input.objects;
    idoc::model::DocumentIndex index(sources);
    idoc::resolve::resolve_toc_and_references(input.fields,input.layout_cache,index,resolver);
    for (auto& p : input.content.paragraphs) for (auto& r : p.runs) if (r.field_ref) {
        auto it=std::find_if(input.fields.fields.begin(),input.fields.fields.end(),[&](const auto& f){return f.field_id==r.field_ref->field_id;});
        if (it!=input.fields.fields.end()) r.text=it->cached_result;
    }
    if (cancelled.load(std::memory_order_acquire)) return {};
    auto result=engine.layout(input.sections,input.content,input.tables,input.notes,&paragraph_cache,&input.objects);
    for (const auto& f : input.fields.fields) result.resolved_field_values[f.field_id]=f.cached_result;
    return result;
}

struct Session {
    idoc::model::Metadata metadata;
    idoc::model::Theme theme;
    idoc::model::DocumentContent content;
    idoc::model::Sections sections;
    idoc::model::Styles styles;
    idoc::model::NumberingDefinitions numbering;
    idoc::model::Tables tables;
    idoc::model::Fields fields;
    idoc::model::FootnotesEndnotes notes;
    idoc::model::Comments comments;
    idoc::model::BookmarksHyperlinks bookmarks_hyperlinks;
    idoc::model::ResourceIndex resources;
    idoc::model::PreservedUnknown preserved_unknown;
    idoc::model::LayoutCache layout_cache;
    idoc::model::RevisionLog revision_log;
    idoc::model::DocumentObjects objects;
    std::vector<uint8_t> resource_area;
    struct UnknownBlock { uint32_t type_id=0; std::string type_name; uint16_t schema_version=0; std::vector<uint8_t> payload; };
    std::vector<UnknownBlock> unknown_blocks;
    idoc::model::DocumentState state;
    mutable idoc::layout::LayoutSnapshotCache runtime_layout_cache;
    mutable idoc::layout::ParagraphLayoutCache paragraph_layout_cache;
    mutable std::shared_ptr<const idoc::layout::DocumentLayoutResult> last_layout;
    mutable uint64_t last_layout_generation = 0;
    idoc::layout::LayoutScheduler layout_scheduler;
    std::shared_ptr<const idoc::layout::DocumentLayoutResult> published_layout;
    uint64_t published_layout_generation = 0;
    uint64_t fields_resolved_generation = 0;
    std::unique_ptr<idoc::editor::DocumentEditor> editor;
    bool track_changes = false;
    std::string change_author = "User";
    uint64_t revision_counter = 1;
    mutable std::mutex mutex;

    void reset() {
        metadata = {};
        metadata.document_id = "idoc-document";
        metadata.title = std::string("Untitled document");
        metadata.language = "en-NG";
        metadata.application_version = "iDoc 1.0";
        theme = {};
        content = {};
        sections = {};
        styles = {};
        numbering = {};
        tables = {};
        fields = {};
        notes = {};
        comments = {};
        bookmarks_hyperlinks = {};
        preserved_unknown = {};
        layout_cache = {};
        revision_log = {};
        objects = {};
        resources = {};
        resource_area.clear();
        unknown_blocks.clear();
        state = {};
        runtime_layout_cache.clear();
        paragraph_layout_cache.clear();
        last_layout.reset();
        last_layout_generation = 0;
        published_layout.reset();
        published_layout_generation = 0;
        layout_scheduler.cancel();
        fields_resolved_generation = 0;
        track_changes = false;
        change_author = "User";
        revision_counter = 1;
        idoc::model::Section sec;
        sec.section_id = "section-1";
        // A new document gets Word's default 1-inch margins; zero margins put text on the page edge.
        sec.page_setup.margins.top = sec.page_setup.margins.bottom = 1440;
        sec.page_setup.margins.left = sec.page_setup.margins.right = 1440;
        sections.sections.push_back(sec);
        idoc::model::Paragraph p;
        p.paragraph_id = "paragraph-1";
        idoc::model::Run r;
        r.run_id = "run-1";
        r.text = "";
        p.runs.push_back(r);
        content.paragraphs.push_back(p);
        sections.sections[0].content.push_back({idoc::model::ContentType::kParagraph, p.paragraph_id});
        idoc::model::StyleDefinition normal;
        normal.style_id = "Normal";
        normal.display_name = "Normal";
        normal.is_default = true;
        normal.paragraph_props = idoc::model::ParagraphProperties{};
        normal.run_props = idoc::model::RunProperties{};
        normal.run_props->font = idoc::model::FontRef{"Aptos", std::nullopt};
        normal.run_props->size_pt = 11.0f;
        styles.definitions.push_back(normal);
        content.paragraphs[0].style_id = "Normal";
        editor = std::make_unique<idoc::editor::DocumentEditor>(
            content, sections, &tables, &notes, &comments, &styles, &numbering, &objects, &resources,
            &state, &fields, &revision_log, &bookmarks_hyperlinks);
    }

    template <typename Fn>
    int mutate(const char* action, Fn&& fn) {
        try {
            if (!editor) { set_error("editor unavailable"); return IDOC_ERR_STATE; }
            if (!fn()) { set_error(action); return IDOC_ERR_STATE; }
            runtime_layout_cache.clear();
            return IDOC_OK;
        } catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
        catch (...) { set_error(action); return IDOC_ERR_INTERNAL; }
    }

    std::optional<std::pair<std::string,std::string>> selection_run_ids() const {
        if (!editor) return std::nullopt;
        const auto& c = editor->cursor();
        if (!c.anchor) return std::nullopt;
        idoc::model::DocumentSelection sel{*c.anchor, c.position};
        auto n = editor->index().normalize_selection(sel);
        const auto* a = editor->index().run_for_position(n.start);
        const auto* b = editor->index().run_for_position(n.end);
        if (!a || !b) return std::nullopt;
        return std::make_pair(a->run_id, b->run_id);
    }

    bool add_annotation_change() {
        state.mark_changed(idoc::model::DocumentChangeKind::kAnnotations, "wave6-annotation");
        runtime_layout_cache.clear();
        return true;
    }

    std::string text() const {
        std::string out;
        for (size_t i = 0; i < content.paragraphs.size(); ++i) {
            if (i) out.push_back('\n');
            for (const auto& r : content.paragraphs[i].runs) out += r.text;
        }
        return out;
    }

    // Decodes one UTF-8 code point at s[i], advancing i (invalid bytes count as one code point each).
    static uint32_t next_codepoint(const std::string& s, size_t& i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        size_t n = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 1;
        if (i + n > s.size()) n = 1;
        uint32_t cp = n == 1 ? c : n == 2 ? (c & 0x1F) : n == 3 ? (c & 0x0F) : (c & 0x07);
        for (size_t k = 1; k < n; ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
        i += n;
        return cp;
    }

    // Same set as .NET char.IsWhiteSpace, so the count matches what iWord showed before.
    static bool is_space(uint32_t cp) {
        return cp == 0x20 || (cp >= 0x09 && cp <= 0x0D) || cp == 0x85 || cp == 0xA0 || cp == 0x1680 ||
               (cp >= 0x2000 && cp <= 0x200A) || cp == 0x2028 || cp == 0x2029 || cp == 0x202F || cp == 0x205F || cp == 0x3000;
    }

    // Word count of the body text without building or copying the whole document string.
    uint64_t word_count() const {
        uint64_t words = 0;
        for (const auto& p : content.paragraphs) {
            bool in_word = false;   // a paragraph break ends a word
            for (const auto& r : p.runs) {
                for (size_t i = 0; i < r.text.size();) {
                    const uint32_t cp = next_codepoint(r.text, i);
                    if (is_space(cp)) in_word = false;
                    else if (!in_word) { in_word = true; ++words; }
                }
            }
        }
        return words;
    }

    // Up to max_cps code points of body text ending at code point offset end_cp (the same offsets as
    // set_selection: paragraphs joined by '\n'). Used for autocorrect, which needs only the last word or two.
    std::string text_before(size_t end_cp, size_t max_cps) const {
        const size_t begin_cp = end_cp > max_cps ? end_cp - max_cps : 0;
        std::string out;
        size_t pos = 0;
        auto take = [&](const std::string& s) {
            for (size_t i = 0; i < s.size() && pos < end_cp;) {
                const size_t start = i;
                next_codepoint(s, i);
                if (pos >= begin_cp) out.append(s, start, i - start);
                ++pos;
            }
        };
        for (size_t pi = 0; pi < content.paragraphs.size() && pos < end_cp; ++pi) {
            if (pi) { if (pos >= begin_cp) out.push_back('\n'); ++pos; }
            for (const auto& r : content.paragraphs[pi].runs) {
                const size_t len = idoc::editor::DocumentEditor::utf8_codepoint_length(r.text);
                if (pos + len <= begin_cp) { pos += len; continue; }   // skip whole runs before the window
                take(r.text);
                if (pos >= end_cp) break;
            }
        }
        return out;
    }

    bool selection_offsets(size_t& start, size_t& end) const { return cursor_to_offsets(start, end); }

    void record_revision(idoc::model::RevisionType type, size_t offset, const std::string& text, const std::string& run_id = {}) {
        if (!track_changes || text.empty()) return;
        idoc::model::Revision r;
        r.revision_id = "revision-" + std::to_string(revision_counter++);
        r.author = change_author;
        r.date_iso = now_iso8601();
        r.type = type;
        r.offset_codepoints = static_cast<uint64_t>(offset);
        if (!run_id.empty()) r.target_run_id = run_id;
        r.text = text;
        r.status = idoc::model::RevisionStatus::kPending;
        revision_log.revisions.push_back(std::move(r));
    }

    /* Map a global code-point offset (paragraphs joined by '\n') to a DocumentPosition. */
    bool offset_to_position(size_t cp, idoc::model::DocumentPosition& out) const {
        using idoc::editor::DocumentEditor;
        size_t remaining = cp;
        idoc::model::StoryLocation story;
        story.container = idoc::model::StoryContainer::kSection;
        if (!sections.sections.empty()) story.owner_id = sections.sections[0].section_id;

        for (size_t pi = 0; pi < content.paragraphs.size(); ++pi) {
            const auto& para = content.paragraphs[pi];
            size_t para_len = 0;
            for (const auto& run : para.runs)
                para_len += DocumentEditor::utf8_codepoint_length(run.text);

            // An offset equal to para_len is the END of this paragraph (just before its '\n'), not
            // the start of the next one: "abc\ndef" offset 3 is after 'c', offset 4 is before 'd'.
            if (remaining <= para_len) {
                size_t local = remaining;
                for (const auto& run : para.runs) {
                    size_t run_len = DocumentEditor::utf8_codepoint_length(run.text);
                    if (local < run_len || (local == run_len && &run == &para.runs.back())) {
                        out.story = story;
                        out.paragraph_id = para.paragraph_id;
                        out.run_id = run.run_id;
                        out.offset = local;
                        out.affinity = idoc::model::PositionAffinity::kDownstream;
                        return true;
                    }
                    local -= run_len;
                }
                out.story = story;
                out.paragraph_id = para.paragraph_id;
                out.run_id = para.runs.empty() ? std::nullopt : std::optional<std::string>(para.runs.back().run_id);
                out.offset = para.runs.empty() ? 0 : DocumentEditor::utf8_codepoint_length(para.runs.back().text);
                out.affinity = idoc::model::PositionAffinity::kUpstream;
                return true;
            }
            remaining -= para_len;            /* remaining >= 1 here: offsets <= para_len returned above */
            if (pi + 1 < content.paragraphs.size())
                remaining -= 1;                   /* the '\n' between paragraphs; 0 now means "start of next paragraph" */
        }
        return false;
    }

    bool set_selection(size_t start, size_t end) {
        if (!editor || end < start) {
            set_error("invalid selection range");
            return false;
        }
        idoc::model::DocumentPosition p_start, p_end;
        if (!offset_to_position(start, p_start) || !offset_to_position(end, p_end)) {
            set_error("selection offset out of range");
            return false;
        }
        idoc::model::DocumentCursor cursor;
        if (start == end) {
            cursor.set_position(p_start);
        } else {
            cursor.position = p_end;
            cursor.anchor = p_start;
        }
        editor->set_cursor(cursor);
        return true;
    }

    bool set_text(const std::string& s) {
        if (!editor) return false;
        editor->select_all();
        editor->delete_selection();
        if (s.empty()) return true;
        return editor->insert_text(s);
    }

    bool apply_format(int bold, int italic, int underline, float size_pt, const char* font_utf8) {
        if (!editor) return false;
        idoc::model::RunProperties p;
        if (bold >= 0) p.bold = bold != 0;
        if (italic >= 0) p.italic = italic != 0;
        if (underline >= 0)
            p.underline = underline ? idoc::model::underline_value::kSingle
                                    : idoc::model::underline_value::kNone;
        if (size_pt > 0) p.size_pt = size_pt;
        if (font_utf8 && *font_utf8) p.font = idoc::model::FontRef{font_utf8, std::nullopt};
        return editor->apply_run_format(p);
    }

    bool apply_format_range(size_t start, size_t end, int bold, int italic, int underline,
                            float size_pt, const char* font_utf8) {
        if (!set_selection(start, end)) return false;
        return apply_format(bold, italic, underline, size_pt, font_utf8);
    }

    bool insert_text(const char* utf8) {
        if (!editor || !utf8) return false;
        return editor->insert_text(utf8);
    }

    bool delete_selection() {
        if (!editor) return false;
        return editor->delete_selection();
    }

    bool delete_range(size_t start, size_t end) {
        if (!set_selection(start, end)) return false;
        return editor->delete_selection();
    }

    bool cursor_to_offsets(size_t& start, size_t& end) const {
        if (!editor) return false;
        const auto& cursor = editor->cursor();
        auto position_to_global = [&](const idoc::model::DocumentPosition& pos, size_t& out) -> bool {
            size_t total = 0;
            for (size_t pi = 0; pi < content.paragraphs.size(); ++pi) {
                const auto& p = content.paragraphs[pi];
                if (p.paragraph_id != pos.paragraph_id) {
                    for (const auto& r : p.runs) total += idoc::editor::DocumentEditor::utf8_codepoint_length(r.text);
                    if (pi + 1 < content.paragraphs.size()) ++total;
                    continue;
                }
                size_t local = 0;
                if (pos.run_id) {
                    for (const auto& r : p.runs) {
                        if (r.run_id == *pos.run_id) {
                            local += std::min(pos.offset, idoc::editor::DocumentEditor::utf8_codepoint_length(r.text));
                            out = total + local;
                            return true;
                        }
                        local += idoc::editor::DocumentEditor::utf8_codepoint_length(r.text);
                    }
                }
                local = 0;
                for (const auto& r : p.runs) local += idoc::editor::DocumentEditor::utf8_codepoint_length(r.text);
                out = total + std::min(pos.offset, local);
                return true;
            }
            return false;
        };
        if (!position_to_global(cursor.position, end)) return false;
        if (cursor.anchor) {
            if (!position_to_global(*cursor.anchor, start)) return false;
        } else {
            start = end;
        }
        if (start > end) std::swap(start, end);
        return true;
    }

    static std::string json_escape(const std::string& s) {
        std::string o;
        o.reserve(s.size() + 8);
        for (unsigned char c : s) {
            switch (c) {
            case '\\': o += "\\\\"; break;
            case '"': o += "\\\""; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) {
                    char b[8];
                    std::snprintf(b, sizeof(b), "\\u%04x", c);
                    o += b;
                } else {
                    o.push_back(static_cast<char>(c));
                }
            }
        }
        return o;
    }

    std::string formatting_json() const {
        std::string o = "[";
        bool first = true;
        for (const auto& p : content.paragraphs) {
            if (!first) o += ",";
            first = false;
            {
                // Paragraph entries also carry alignment, style and list kind (fields added for iWord's RTF export;
                // older readers ignore them).
                const auto pf = idoc::resolve::StyleResolver(styles).resolve_paragraph(p);
                o += "{\"paragraph\":true,\"alignment\":" + std::to_string(static_cast<int>(pf.alignment)) +
                     ",\"style\":\"" + json_escape(p.style_id.value_or("Normal")) + "\",\"list\":" + (p.list_ref ? "true" : "false") +
                     ",\"spaceBefore\":" + std::to_string(pf.spacing.before) + ",\"spaceAfter\":" + std::to_string(pf.spacing.after) +
                     ",\"indentLeft\":" + std::to_string(pf.indent.left) + ",\"firstLine\":" + std::to_string(pf.indent.first_line) + "}";
            }
            for (const auto& r : p.runs) {
                auto f = idoc::resolve::StyleResolver(styles).resolve_run(p, r);
                const unsigned color = (static_cast<unsigned>(f.color.a) << 24) | (static_cast<unsigned>(f.color.r) << 16) | (static_cast<unsigned>(f.color.g) << 8) | f.color.b;
                const unsigned highlight = (static_cast<unsigned>(f.highlight.a) << 24) | (static_cast<unsigned>(f.highlight.r) << 16) | (static_cast<unsigned>(f.highlight.g) << 8) | f.highlight.b;
                o += ",{\"text\":\"" + json_escape(r.text) + "\",\"bold\":" + (f.bold ? "true" : "false") +
                     ",\"italic\":" + (f.italic ? "true" : "false") +
                     ",\"underline\":" + (f.underline ? "true" : "false") +
                     ",\"size\":" + std::to_string(f.size_pt) + ",\"font\":\"" + json_escape(f.font.family) +
                     "\",\"strike\":" + (f.strikethrough ? "true" : "false") +
                     ",\"valign\":" + std::to_string(static_cast<int>(f.vertical_align)) +
                     ",\"color\":" + std::to_string(color) + ",\"highlight\":" + std::to_string(highlight) + "}";
            }
        }
        o += "]";
        return o;
    }

    idoc::layout::DocumentLayoutResult build_layout() {
        const uint64_t generation = state.edit_generation();
        if (auto cached = runtime_layout_cache.get(generation)) return *cached;

        // Paint-only changes (comments, bookmarks, revision status) reuse the
        // previous immutable geometry. Layout-affecting changes invalidate only
        // the changed paragraphs when possible; structure/page-size changes clear
        // the paragraph cache because every downstream flow dependency may move.
        if (last_layout && last_layout_generation != generation) {
            const auto& change = state.last_change_set();
            if (!change.layout_affecting) {
                runtime_layout_cache.put(generation, last_layout);
                return *last_layout;
            }
            if (change.full_layout) paragraph_layout_cache.clear();
            else if (!change.affected_paragraph_ids.empty()) paragraph_layout_cache.invalidate(change.affected_paragraph_ids);
        }

        // List labels ("1.", "a)", "•") for every list paragraph, in document order; the resolver hangs them in front
        // of each item's first line and gives the item its level's indent.
        std::unordered_map<std::string, std::string> list_labels;
        try { for (auto& [id, r] : idoc::resolve::NumberingResolver(numbering).resolve_all(content.paragraphs)) list_labels[id] = r.display_text; } catch (...) {}
        idoc::resolve::StyleResolver resolver(styles);
        resolver.set_lists(&numbering, &list_labels);
        idoc::layout::LineBreakerOptions options;
        options.record_cluster_advances = true;
        options.record_glyph_runs = true;
        options.language = metadata.language.empty() ? "en-US" : metadata.language;
#ifdef _WIN32
        idoc::layout::WordTextMetrics metrics(options.language);
#else
        idoc::layout::StubTextMetrics metrics;
#endif
        idoc::layout::LayoutEngine engine(resolver, metrics, options);

        // Fields are derived inputs to layout. A cached field value is never
        // allowed to become the source of pagination. The first pass establishes
        // authoritative page/paragraph locations; those locations resolve PAGE,
        // NUMPAGES, TOC, cross-references and related fields; the second pass
        // then lays out the resolved display text.
        auto preliminary = std::make_shared<idoc::layout::DocumentLayoutResult>(
            engine.layout(sections, content, tables, notes, &paragraph_layout_cache, &objects));
        refresh_persistent_layout_cache(*preliminary);

        idoc::model::DocumentIndex::Sources sources;
        sources.document_content=&content; sources.tables=&tables; sources.notes=&notes; sources.numbering=&numbering;
        sources.styles=&styles; sources.fields=&fields; sources.comments=&comments; sources.bookmarks_hyperlinks=&bookmarks_hyperlinks;
        sources.resources=&resources; sources.revisions=&revision_log; sources.sections=&sections; sources.objects=&objects;
        idoc::model::DocumentIndex index(sources);
        const bool fields_changed = idoc::resolve::resolve_toc_and_references(fields, layout_cache, index, resolver);
        for (auto& p : content.paragraphs) for (auto& r : p.runs) if (r.field_ref) {
            auto it = std::find_if(fields.fields.begin(), fields.fields.end(), [&](const auto& f){ return f.field_id == r.field_ref->field_id; });
            if (it != fields.fields.end()) r.text = it->cached_result;
        }
        for (const auto& f : fields.fields) layout_cache.field_results[f.field_id] = f.cached_result;
        fields_resolved_generation = generation;

        if (fields_changed) {
            // Field display values are derived state, not an authored edit. Do
            // not advance DocumentState or dirty the file merely because PAGE
            // or TOC changed after pagination. The model text cache is updated
            // in-place so every subsequent editor/layout operation sees the
            // same resolved value.
            editor->refresh_index();
            paragraph_layout_cache.clear();
        }

        auto result = std::make_shared<idoc::layout::DocumentLayoutResult>(
            engine.layout(sections, content, tables, notes, &paragraph_layout_cache, &objects));
        refresh_persistent_layout_cache(*result);
        last_layout = result;
        last_layout_generation = generation;
        runtime_layout_cache.put(generation, result);
        return *result;
    }

    void refresh_persistent_layout_cache(const idoc::layout::DocumentLayoutResult& result) {
        layout_cache = {};
        auto& cache = layout_cache;
        cache.generation = static_cast<uint32_t>(state.edit_generation() & 0xffffffffu);
        for (const auto& page : result.pages) {
            idoc::model::PageGeometry g;
            g.page_number = page.page_number;
            g.section_page_number = page.section_page_number;
            g.page_width_twips = page.width_twips;
            g.page_height_twips = page.height_twips;
            g.section_id = page.section_id;
            for (const auto& line : page.lines) {
                idoc::model::ContentRef ref{idoc::model::ContentType::kParagraph, line.paragraph_id};
                g.content_block_refs.push_back(ref);
                g.slices.push_back({ref, 0, 1, line.column});
            }
            for (const auto& table : page.tables) {
                idoc::model::ContentRef ref{idoc::model::ContentType::kTable, table.table_id};
                g.content_block_refs.push_back(ref);
                g.slices.push_back({ref, table.fragment_index, table.fragment_index + 1, 0});
            }
            std::unordered_set<std::string> page_notes;
            for (const auto& nl : page.note_lines) {
                const std::string key = std::to_string(static_cast<int>(nl.kind)) + ":" + nl.note_id;
                if (page_notes.insert(key).second) {
                    idoc::model::PageNotePlacement np;
                    np.kind = nl.kind; np.note_id = nl.note_id; np.continuation = nl.continuation;
                    g.note_placements.push_back(std::move(np));
                }
            }
            for (const auto& p : content.paragraphs) for (const auto& r : p.runs)
                if (r.field_ref && std::find_if(g.field_ids.begin(), g.field_ids.end(), [&](const auto& id){ return id == r.field_ref->field_id; }) == g.field_ids.end())
                    g.field_ids.push_back(r.field_ref->field_id);
            cache.pages.push_back(std::move(g));
        }
        for (const auto& f : fields.fields) cache.field_results[f.field_id] = f.cached_result;
    }

    bool recalculate_fields() {
        idoc::resolve::StyleResolver resolver(styles);
        idoc::model::DocumentIndex::Sources sources;
        sources.document_content=&content; sources.tables=&tables; sources.notes=&notes; sources.numbering=&numbering;
        sources.styles=&styles; sources.fields=&fields; sources.comments=&comments; sources.bookmarks_hyperlinks=&bookmarks_hyperlinks;
        sources.resources=&resources; sources.revisions=&revision_log; sources.sections=&sections; sources.objects=&objects;
        idoc::model::DocumentIndex index(sources);
        // Field resolution is authoritative input to pagination. Never publish
        // a layout cache built from stale field results. Resolve first, update
        // runs, then rebuild the final layout and persistent cache.
        const bool changed = idoc::resolve::resolve_toc_and_references(fields, layout_cache, index, resolver);
        for (auto& p : content.paragraphs) for (auto& r : p.runs) if (r.field_ref) {
            auto it = std::find_if(fields.fields.begin(), fields.fields.end(), [&](const auto& f){ return f.field_id == r.field_ref->field_id; });
            if (it != fields.fields.end()) r.text = it->cached_result;
        }
        for (const auto& f : fields.fields) layout_cache.field_results[f.field_id] = f.cached_result;
        if (changed) {
            editor->refresh_index();
            state.mark_changed(idoc::model::DocumentChangeKind::kStructure, "field-resolution");
        }
        auto final_result = build_layout();
        refresh_persistent_layout_cache(final_result);
        runtime_layout_cache.clear();
        return changed;
    }

    std::string resource_bytes(const std::string& id) const {
        auto it = std::find_if(resources.entries.begin(), resources.entries.end(), [&](const auto& e) { return e.resource_id == id; });
        if (it == resources.entries.end()) throw std::out_of_range("resource not found");
        if (it->blob_offset > resource_area.size() || it->blob_length > resource_area.size() - it->blob_offset)
            throw std::out_of_range("resource range invalid");
        return std::string(reinterpret_cast<const char*>(resource_area.data() + it->blob_offset), static_cast<size_t>(it->blob_length));
    }

    std::string layout_json() {
        const auto result = build_layout();
        std::string out = "{\"pages\":[";
        bool first_page = true;
        auto append_line = [&](const idoc::layout::PositionedLine& pl) {
            std::string v = "{\"paragraph\":\"" + json_escape(pl.paragraph_id) + "\",\"page\":" +
                std::to_string(pl.page) + ",\"column\":" + std::to_string(pl.column) +
                ",\"x\":" + std::to_string(pl.x_twips) + ",\"y\":" + std::to_string(pl.y_twips) +
                ",\"height\":" + std::to_string(pl.line.height_twips) +
                ",\"baseline\":" + std::to_string(pl.line.baseline_twips) +
                ",\"rtl\":" + std::string(pl.line.paragraph_rtl ? "true" : "false") + ",\"atoms\":[";
            bool first_atom = true;
            const idoc::model::Paragraph* para = nullptr;
            size_t paragraph_base = 0;
            for (const auto& p : content.paragraphs) {
                if (p.paragraph_id == pl.paragraph_id) { para = &p; break; }
                for (const auto& r : p.runs) paragraph_base += idoc::editor::DocumentEditor::utf8_codepoint_length(r.text);
                paragraph_base += 1;
            }
            if (para) {
                for (const auto& atom : pl.line.atoms) {
                    if (!first_atom) v += ",";
                    first_atom = false;
                    std::string font = "Aptos"; float size = atom.effective_size_pt > 0 ? atom.effective_size_pt : 11.0f;
                    bool bold = false, italic = false, underline = false, strike = false, all_caps = false;
                    if (atom.run_index < para->runs.size()) {
                        const auto f = idoc::resolve::StyleResolver(styles).resolve_run(*para, para->runs[atom.run_index]);
                        font = f.font.family; size = atom.effective_size_pt > 0 ? atom.effective_size_pt : f.size_pt;
                        bold = f.bold; italic = f.italic; underline = f.underline; strike = f.strikethrough; all_caps = f.all_caps;
                    }
                    size_t begin = atom.source_begin;
                    size_t end = atom.source_end;
                    if (atom.run_index < para->runs.size()) {
                        const auto& run = para->runs[atom.run_index];
                        begin = std::min(begin, run.text.size()); end = std::min(end, run.text.size());
                    }
                    size_t atom_start = paragraph_base;
                    for (size_t ri = 0; ri < atom.run_index && ri < para->runs.size(); ++ri)
                        atom_start += idoc::editor::DocumentEditor::utf8_codepoint_length(para->runs[ri].text);
                    if (atom.run_index < para->runs.size())
                        atom_start += idoc::editor::DocumentEditor::utf8_codepoint_length(para->runs[atom.run_index].text.substr(0, begin));
                    const size_t atom_end = atom_start + (atom.run_index < para->runs.size()
                        ? idoc::editor::DocumentEditor::utf8_codepoint_length(para->runs[atom.run_index].text.substr(begin, end - begin)) : 0);
                    std::string image_id; std::string note_id; int note_kind = -1;
                    uint32_t image_w = 0, image_h = 0;
                    if (atom.run_index < para->runs.size()) {
                        const auto& rr = para->runs[atom.run_index];
                        if (rr.image_resource_id) { image_id = *rr.image_resource_id; image_w = rr.image_width_twips.value_or(atom.width_twips); image_h = rr.image_height_twips.value_or(atom.image_height_twips); }
                        if (rr.note_ref) { note_id = rr.note_ref->note_id; note_kind = rr.note_ref->kind == idoc::model::NoteKind::kFootnote ? 0 : 1; }
                    }
                    v += "{\"text\":\"" + json_escape(atom.text) + "\",\"start\":" + std::to_string(atom_start) +
                         ",\"end\":" + std::to_string(atom_end) + ",\"x\":" + std::to_string(atom.x_twips) +
                         ",\"width\":" + std::to_string(atom.width_twips) + ",\"size\":" + std::to_string(size) +
                         ",\"font\":\"" + json_escape(font) + "\",\"bold\":" + (bold ? "true" : "false") +
                         ",\"italic\":" + (italic ? "true" : "false") + ",\"underline\":" + (underline ? "true" : "false") +
                         ",\"strike\":" + (strike ? "true" : "false") + ",\"allCaps\":" + (all_caps ? "true" : "false") +
                         ",\"tab\":" + (atom.is_tab ? "true" : "false") + ",\"image\":\"" + json_escape(image_id) +
                         "\",\"imageWidth\":" + std::to_string(image_w) + ",\"imageHeight\":" + std::to_string(image_h) +
                         ",\"note\":\"" + json_escape(note_id) + "\",\"noteKind\":" + std::to_string(note_kind) + "}";
                }
            } else {
                // A malformed layout line should never make the bridge crash.
                // Keep the line but omit atoms; validation will report the source error.
            }
            v += "]}";
            return v;
        };
        for (const auto& page : result.pages) {
            if (!first_page) out += ",";
            first_page = false;
            out += "{\"number\":" + std::to_string(page.page_number) + ",\"section\":\"" + json_escape(page.section_id) +
                   "\",\"width\":" + std::to_string(page.width_twips) + ",\"height\":" + std::to_string(page.height_twips) +
                   ",\"margins\":{\"left\":" + std::to_string(page.margins.left) + ",\"top\":" + std::to_string(page.margins.top) +
                   ",\"right\":" + std::to_string(page.margins.right) + ",\"bottom\":" + std::to_string(page.margins.bottom) + "},\"headers\":[";
            bool first = true; for (const auto& l : page.header_lines) { if (!first) out += ","; first=false; out += append_line(l); }
            out += "],\"lines\":["; first = true; for (const auto& l : page.lines) { if (!first) out += ","; first=false; out += append_line(l); }
            out += "],\"footers\":["; first = true; for (const auto& l : page.footer_lines) { if (!first) out += ","; first=false; out += append_line(l); }
            out += "]}";
        }
        out += "],\"tables\":[";
        bool first_table = true;
        auto append_border_line = [&](const idoc::model::BorderLine& b) {
            std::string v = "{\"style\":" + std::to_string(static_cast<int>(b.style)) +
                            ",\"width\":" + std::to_string(b.width_twips) +
                            ",\"space\":" + std::to_string(b.space_twips) +
                            ",\"r\":" + std::to_string(b.color.r) + ",\"g\":" + std::to_string(b.color.g) +
                            ",\"b\":" + std::to_string(b.color.b) + ",\"a\":" + std::to_string(b.color.a) + "}";
            return v;
        };
        for (const auto& page : result.pages) {
            for (const auto& table : page.tables) {
                if (!first_table) out += ",";
                first_table = false;
                out += "{\"id\":\"" + json_escape(table.table_id) + "\",\"page\":" + std::to_string(page.page_number) +
                       ",\"x\":" + std::to_string(table.x_twips) + ",\"y\":" + std::to_string(table.y_twips) +
                       ",\"width\":" + std::to_string(table.width_twips) + ",\"height\":" + std::to_string(table.height_twips) +
                       ",\"fragment\":" + std::to_string(table.fragment_index) +
                       ",\"continued\":" + (table.continued_from_previous ? "true" : "false") +
                       ",\"continuesAfter\":" + (table.continues_after ? "true" : "false") + ",\"rows\":[";
                for (size_t ri = 0; ri < table.rows.size(); ++ri) {
                    if (ri) out += ",";
                    const auto& row = table.rows[ri];
                    out += "{\"id\":\"" + json_escape(row.row_id) + "\",\"header\":" + (row.header ? "true" : "false") +
                           ",\"continuation\":" + (row.continuation ? "true" : "false") +
                           ",\"x\":" + std::to_string(table.x_twips) + ",\"y\":" + std::to_string(row.y_twips) +
                           ",\"height\":" + std::to_string(row.height_twips) + ",\"cells\":[";
                    for (size_t ci = 0; ci < row.cells.size(); ++ci) {
                        if (ci) out += ",";
                        const auto& cell = row.cells[ci];
                        out += "{\"id\":\"" + json_escape(cell.cell_id) + "\",\"x\":" + std::to_string(cell.x_twips) +
                               ",\"y\":" + std::to_string(cell.y_twips) + ",\"width\":" + std::to_string(cell.width_twips) +
                               ",\"height\":" + std::to_string(cell.height_twips) + ",\"verticalAlign\":" +
                               std::to_string(static_cast<int>(cell.vertical_align)) + ",\"shading\":[";
                        if (cell.shading) out += std::to_string(cell.shading->r) + "," + std::to_string(cell.shading->g) + "," + std::to_string(cell.shading->b) + "," + std::to_string(cell.shading->a);
                        out += "],\"borders\":{";
                        if (cell.borders) {
                            out += "\"top\":" + append_border_line(cell.borders->top) + ",\"bottom\":" + append_border_line(cell.borders->bottom) +
                                   ",\"left\":" + append_border_line(cell.borders->left) + ",\"right\":" + append_border_line(cell.borders->right) +
                                   ",\"insideH\":" + append_border_line(cell.borders->inside_horizontal) + ",\"insideV\":" + append_border_line(cell.borders->inside_vertical);
                        }
                        out += "},\"lines\":[";
                        for (size_t li = 0; li < cell.lines.size(); ++li) { if (li) out += ","; out += append_line(cell.lines[li]); }
                        out += "]}";
                    }
                    out += "]}";
                }
                out += "]}";
            }
        }
        auto paragraph_position = [&](const std::string& pid, uint32_t& page_no, uint32_t& x, uint32_t& y) -> bool {
            for (const auto& pg : result.pages) for (const auto& ln : pg.lines) if (ln.paragraph_id == pid) { page_no = pg.page_number; x = ln.x_twips; y = ln.y_twips + ln.line.height_twips; return true; }
            for (const auto& pg : result.pages) for (const auto& t : pg.tables) for (const auto& r : t.rows) for (const auto& c : r.cells) for (const auto& ln : c.lines) if (ln.paragraph_id == pid) { page_no = pg.page_number; x = ln.x_twips; y = ln.y_twips + ln.line.height_twips; return true; }
            return false;
        };
        out += "],\"objects\":["; bool first_obj=true;
        for (const auto& o : objects.objects) { uint32_t pg=1,x=0,y=0; paragraph_position(o.anchor_paragraph_id,pg,x,y); if(!first_obj)out+=",";first_obj=false;out+="{\"id\":\""+json_escape(o.object_id)+"\",\"page\":"+std::to_string(pg)+",\"x\":"+std::to_string(static_cast<int64_t>(x)+o.position.x_twips)+",\"y\":"+std::to_string(static_cast<int64_t>(y)+o.position.y_twips)+",\"width\":"+std::to_string(o.size.width_twips)+",\"height\":"+std::to_string(o.size.height_twips)+",\"resource\":\""+json_escape(o.resource_id.value_or(""))+"\",\"shape\":"+std::to_string(o.shape_type?static_cast<int>(*o.shape_type):-1)+"}";}
        out += "],\"notes\":["; bool first_note=true;
        for (const auto& pg : result.pages) {
            for (const auto& nl : pg.note_lines) {
                if (!first_note) {
                    out += ",";
                }
                first_note = false;
                std::string text;
                auto find_note = [&](const auto& list) -> const idoc::model::Note* {
                    auto it = std::find_if(list.begin(), list.end(), [&](const auto& n){ return n.note_id == nl.note_id; });
                    return it == list.end() ? nullptr : &*it;
                };
                const auto* note = nl.kind == idoc::model::NoteKind::kFootnote ? find_note(notes.footnotes) : find_note(notes.endnotes);
                if (note && !nl.line.line.atoms.empty()) {
                    for (const auto& atom : nl.line.line.atoms) text += atom.text;
                }
                out += "{\"id\":\"" + json_escape(nl.note_id) + "\",\"kind\":" + std::to_string(nl.kind == idoc::model::NoteKind::kFootnote ? 0 : 1) +
                       ",\"page\":" + std::to_string(pg.page_number) + ",\"x\":" + std::to_string(nl.x_twips) +
                       ",\"y\":" + std::to_string(nl.y_twips) + ",\"width\":" + std::to_string(nl.width_twips) +
                       ",\"height\":" + std::to_string(nl.line.line.height_twips) + ",\"continuation\":" + (nl.continuation ? "true" : "false") + ",\"label\":\"" + json_escape(nl.label) +
                       "\",\"text\":\"" + json_escape(text) + "\",\"paragraph\":\"" + json_escape(nl.line.paragraph_id) + "\"}";
            }
        }
        out += "],\"warnings\":[";
        for (size_t i=0; i<result.warnings.size(); ++i) { if (i) out += ","; out += "\"" + json_escape(result.warnings[i]) + "\""; }
        out += "]}";
        return out;
    }



    uint64_t request_layout() {
        BackgroundLayoutInput input;
        input.metadata=metadata; input.content=content; input.sections=sections; input.styles=styles; input.numbering=numbering;
        input.tables=tables; input.fields=fields; input.notes=notes; input.comments=comments; input.bookmarks_hyperlinks=bookmarks_hyperlinks;
        input.resources=resources; input.revisions=revision_log; input.objects=objects; input.layout_cache=layout_cache;
        const uint64_t generation=state.edit_generation();
        return layout_scheduler.request(generation,
            [input=std::move(input)](const std::atomic_bool& cancelled) mutable {
                return build_background_layout(std::move(input),cancelled);
            },
            [this](uint64_t published_generation, idoc::layout::DocumentLayoutResult result) {
                std::lock_guard<std::mutex> lock(mutex);
                if (published_generation != state.edit_generation()) return;
                // Derived field values are synchronized without advancing the
                // authored document generation or dirty state.
                for (const auto& kv : result.resolved_field_values) {
                    auto fit=std::find_if(fields.fields.begin(),fields.fields.end(),[&](const auto& f){return f.field_id==kv.first;});
                    if (fit!=fields.fields.end()) { fit->cached_result=kv.second; fit->cached_at=now_iso8601(); }
                    for (auto& p : content.paragraphs) for (auto& r : p.runs)
                        if (r.field_ref && r.field_ref->field_id==kv.first) r.text=kv.second;
                }
                published_layout=std::make_shared<const idoc::layout::DocumentLayoutResult>(std::move(result));
                published_layout_generation=published_generation;
                last_layout=published_layout;
                last_layout_generation=published_generation;
                runtime_layout_cache.put(published_generation,published_layout);
            });
    }

    std::vector<uint8_t> display_list_binary() {
        std::shared_ptr<const idoc::layout::DocumentLayoutResult> published = published_layout;
        if (!published) {
            auto built = std::make_shared<const idoc::layout::DocumentLayoutResult>(build_layout());
            published_layout = built; published_layout_generation = state.edit_generation(); published = built;
        }
        idoc::render::DisplayListBuilder builder;
        auto list = builder.build(*published, published_layout_generation, bookmarks_hyperlinks);
        remap_text_offsets_to_document(list);
        return idoc::render::serialize_display_list(list);
    }

    // Layout atoms address text as BYTE ranges inside one Run::text. The host (iWord) works in
    // document-wide code points -- the same space as set_selection / get_selection / hit_test --
    // so the display-list transport rewrites source_begin, source_end and cluster_source_ends of
    // body text into that space. Runs not in the body stream (headers, footers, notes, table cells
    // stored elsewhere) keep their run-local values.
    void remap_text_offsets_to_document(idoc::render::DisplayList& list) const {
        using idoc::editor::DocumentEditor;
        struct RunBase { size_t base; const std::string* text; };
        std::unordered_map<std::string, RunBase> runs;
        size_t total = 0;
        for (size_t pi = 0; pi < content.paragraphs.size(); ++pi) {
            const auto& p = content.paragraphs[pi];
            for (const auto& r : p.runs) {
                runs[p.paragraph_id + '\x1f' + r.run_id] = RunBase{total, &r.text};
                total += DocumentEditor::utf8_codepoint_length(r.text);
            }
            if (pi + 1 < content.paragraphs.size()) ++total; /* the '\n' between paragraphs */
        }
        auto cps = [](const std::string& s, size_t bytes) {
            return DocumentEditor::utf8_codepoint_length(s.substr(0, std::min(bytes, s.size())));
        };
        for (auto& page : list.pages) {
            for (auto& c : page.commands) {
                if (!c.text) continue;
                auto& t = *c.text;
                const auto it = runs.find(t.paragraph_id + '\x1f' + t.run_id);
                if (it == runs.end()) continue;
                const std::string& s = *it->second.text;
                const size_t base = it->second.base;
                t.source_begin = static_cast<uint32_t>(base + cps(s, t.source_begin));
                t.source_end = static_cast<uint32_t>(base + cps(s, t.source_end));
                for (auto& e : t.cluster_source_ends) e = static_cast<uint32_t>(base + cps(s, e));
            }
        }
    }

    std::vector<uint8_t> layout_snapshot_binary() {
        std::shared_ptr<const idoc::layout::DocumentLayoutResult> published = published_layout;
        if (!published) {
            auto built = std::make_shared<const idoc::layout::DocumentLayoutResult>(build_layout());
            published_layout = built; published_layout_generation = state.edit_generation(); published = built;
        }
        const auto result = *published;
        SnapshotWriter w;
        w.u32(0x53444F49u); // "IODS" little-endian: IDOC Layout Snapshot
        w.u32(2);           // format version (2 = glyph runs + language on atoms)
        w.u64(published_layout ? published_layout_generation : state.edit_generation());
        w.u32(static_cast<uint32_t>(result.pages.size()));
        w.u32(static_cast<uint32_t>(result.warnings.size()));
        w.u32(static_cast<uint32_t>(objects.objects.size()));

        auto write_color = [&](const idoc::model::Color& c) { w.u8(c.r); w.u8(c.g); w.u8(c.b); w.u8(c.a); };
        auto write_border = [&](const idoc::model::BorderLine& b) { w.u8(static_cast<uint8_t>(b.style)); w.u32(b.width_twips); w.u32(b.space_twips); write_color(b.color); };
        auto write_line = [&](const idoc::layout::PositionedLine& l) {
            w.str(l.paragraph_id); w.u32(l.page); w.u32(l.column); w.u32(l.x_twips); w.u32(l.y_twips);
            const auto& b = l.line;
            w.u32(b.height_twips); w.u32(b.baseline_twips); w.boolean(b.paragraph_rtl); w.u32(b.leading_indent_twips); w.u32(b.line_start_offset_twips);
            w.u32(static_cast<uint32_t>(b.atoms.size()));
            for (const auto& a : b.atoms) {
                w.str(a.run_id); w.str(a.text); w.str(a.display_text); w.u32(a.width_twips); w.u32(a.source_begin); w.u32(a.source_end); w.u32(a.x_twips);
                w.f32(a.effective_size_pt > 0 ? a.effective_size_pt : 11.0f); w.str(a.font_family); w.u32(static_cast<uint32_t>(a.foreground.r)<<24 | static_cast<uint32_t>(a.foreground.g)<<16 | static_cast<uint32_t>(a.foreground.b)<<8 | a.foreground.a);
                w.u32(static_cast<uint32_t>(a.highlight.r)<<24 | static_cast<uint32_t>(a.highlight.g)<<16 | static_cast<uint32_t>(a.highlight.b)<<8 | a.highlight.a);
                w.u8(a.underline); w.boolean(a.bold); w.boolean(a.italic); w.boolean(a.strikethrough); w.boolean(a.all_caps); w.boolean(a.small_caps);
                w.boolean(a.is_tab); w.str(a.is_image ? a.image_resource_id : std::string{}); w.u32(a.image_width_twips); w.u32(a.image_height_twips);
                w.str(a.is_note_marker ? a.note_id : std::string{}); w.u8(a.note_kind ? static_cast<uint8_t>(*a.note_kind) : 255); w.boolean(a.is_field_ref); w.str(a.field_id);
                w.i32(a.baseline_shift_twips); w.u8(a.bidi_level); w.f32(a.character_spacing_pt);
                w.u32(static_cast<uint32_t>(a.cluster_advances.size())); for (auto x : a.cluster_advances) w.i32(x);
                w.u32(static_cast<uint32_t>(a.cluster_source_ends.size())); for (auto x : a.cluster_source_ends) w.u32(x);
                // v2: language + glyph runs (Wave 20 sub-gate 1.3)
                w.str(a.language);
                w.u32(static_cast<uint32_t>(a.glyph_runs.size()));
                for (const auto& gr : a.glyph_runs) {
                    w.str(gr.face.family);
                    w.str(gr.face.face_name);
                    w.u32(gr.face.weight);
                    w.u8(gr.face.style);
                    w.u8(gr.face.stretch);
                    w.f32(gr.face.size_pt);
                    w.str(gr.face.locale);
                    w.u32(gr.face.face_index);
                    w.u64(gr.face.face_hash);
                    w.u8(gr.bidi_level);
                    w.u32(gr.script);
                    w.boolean(gr.is_rtl);
                    w.boolean(gr.is_sideways);
                    w.u32(gr.source_begin);
                    w.u32(gr.source_end);
                    w.u32(gr.display_begin);
                    w.u32(gr.display_end);
                    w.u32(static_cast<uint32_t>(gr.glyphs.size()));
                    for (const auto& g : gr.glyphs) {
                        w.u32(g.glyph_id);
                        w.i32(g.advance_twips);
                        w.i32(g.offset_x_twips);
                        w.i32(g.offset_y_twips);
                    }
                    w.u32(static_cast<uint32_t>(gr.cluster_map.size()));
                    for (auto cm : gr.cluster_map) w.u32(cm);
                }
            }
        };
        auto write_page_lines = [&](const std::vector<idoc::layout::PositionedLine>& lines) { w.u32(static_cast<uint32_t>(lines.size())); for (const auto& l : lines) write_line(l); };

        auto paragraph_position = [&](const std::string& pid, uint32_t& page_no, uint32_t& x, uint32_t& y) -> bool {
            for (const auto& pg : result.pages) for (const auto& ln : pg.lines) if (ln.paragraph_id == pid) { page_no=pg.page_number; x=ln.x_twips; y=ln.y_twips+ln.line.height_twips; return true; }
            for (const auto& pg : result.pages) for (const auto& t : pg.tables) for (const auto& r : t.rows) for (const auto& c : r.cells) for (const auto& ln : c.lines) if (ln.paragraph_id == pid) { page_no=pg.page_number; x=ln.x_twips; y=ln.y_twips+ln.line.height_twips; return true; }
            return false;
        };

        for (const auto& page : result.pages) {
            w.u32(page.page_number); w.u32(page.section_page_number); w.str(page.section_id); w.u32(page.width_twips); w.u32(page.height_twips);
            w.i32(page.margins.left); w.i32(page.margins.top); w.i32(page.margins.right); w.i32(page.margins.bottom);
            w.u32(page.columns.count); w.u32(page.columns.spacing);
            write_page_lines(page.header_lines); write_page_lines(page.lines); write_page_lines(page.footer_lines);
            w.u32(static_cast<uint32_t>(page.tables.size()));
            for (const auto& table : page.tables) {
                w.str(table.table_id); w.u32(table.x_twips); w.u32(table.y_twips); w.u32(table.width_twips); w.u32(table.height_twips); w.u32(table.fragment_index); w.boolean(table.continued_from_previous); w.boolean(table.continues_after);
                w.u32(static_cast<uint32_t>(table.rows.size()));
                for (const auto& row : table.rows) {
                    w.str(row.row_id); w.u32(row.y_twips); w.u32(row.height_twips); w.boolean(row.header); w.boolean(row.continuation); w.u32(static_cast<uint32_t>(row.cells.size()));
                    for (const auto& cell : row.cells) {
                        w.str(cell.cell_id); w.u32(cell.x_twips); w.u32(cell.y_twips); w.u32(cell.width_twips); w.u32(cell.height_twips); w.u8(static_cast<uint8_t>(cell.vertical_align));
                        w.boolean(cell.shading.has_value()); if (cell.shading) write_color(*cell.shading);
                        w.boolean(cell.borders.has_value()); if (cell.borders) { write_border(cell.borders->top); write_border(cell.borders->bottom); write_border(cell.borders->left); write_border(cell.borders->right); write_border(cell.borders->inside_horizontal); write_border(cell.borders->inside_vertical); }
                        w.u32(static_cast<uint32_t>(cell.lines.size())); for (const auto& l : cell.lines) write_line(l);
                    }
                }
            }
            w.u32(static_cast<uint32_t>(page.note_lines.size()));
            for (const auto& n : page.note_lines) {
                w.str(n.note_id); w.u8(static_cast<uint8_t>(n.kind)); w.u32(n.x_twips); w.u32(n.y_twips); w.u32(n.width_twips); w.u32(n.page); w.boolean(n.continuation); w.str(n.label); write_line(n.line);
            }
        }
        // Prefer LayoutEngine placement (Track 2.3); fall back to paragraph_position.
        {
            bool wrote_from_layout = false;
            for (const auto& pg : result.pages) {
                for (const auto& po : pg.objects) {
                    w.str(po.object_id); w.u32(po.page); w.i32(po.x_twips); w.i32(po.y_twips);
                    w.u32(po.width_twips); w.u32(po.height_twips); w.str(po.resource_id);
                    w.i32(po.shape_type ? static_cast<int>(*po.shape_type) : -1);
                    w.u8(static_cast<uint8_t>(po.wrap));
                    wrote_from_layout = true;
                }
            }
            if (!wrote_from_layout) {
                for (const auto& o : objects.objects) {
                    uint32_t pg=1,x=0,y=0; paragraph_position(o.anchor_paragraph_id,pg,x,y);
                    w.str(o.object_id); w.u32(pg); w.i32(static_cast<int32_t>(static_cast<int64_t>(x)+o.position.x_twips)); w.i32(static_cast<int32_t>(static_cast<int64_t>(y)+o.position.y_twips)); w.u32(o.size.width_twips); w.u32(o.size.height_twips); w.str(o.resource_id.value_or("")); w.i32(o.shape_type ? static_cast<int>(*o.shape_type) : -1); w.u8(static_cast<uint8_t>(o.wrap));
                }
            }
        }
        for (const auto& warning : result.warnings) w.str(warning);
        return w.data();
    }

    bool hit_test(size_t page_number, int x_twips, int y_twips, size_t& offset) {
        const auto result = build_layout();
        if (page_number == 0 || page_number > result.pages.size()) return false;
        const auto& page = result.pages[page_number - 1];
        auto paragraph_global = [&](const std::string& id) -> std::optional<size_t> {
            size_t total = 0;
            for (size_t pi=0; pi<content.paragraphs.size(); ++pi) {
                const auto& p = content.paragraphs[pi];
                if (p.paragraph_id == id) return total;
                for (const auto& r : p.runs) total += idoc::editor::DocumentEditor::utf8_codepoint_length(r.text);
                if (pi + 1 < content.paragraphs.size()) ++total;
            }
            return std::nullopt;
        };
        // Track 2.4 — floating objects capture hits (except BehindText).
        for (const auto& po : page.objects) {
            if (po.wrap == idoc::model::WrapMode::kBehindText) continue;
            const int left = po.x_twips;
            const int top = po.y_twips;
            const int right = po.x_twips + static_cast<int>(po.width_twips);
            const int bottom = po.y_twips + static_cast<int>(po.height_twips);
            if (x_twips >= left && x_twips <= right && y_twips >= top && y_twips <= bottom) {
                // Map to the start of the anchor paragraph for caret placement.
                for (const auto& mo : objects.objects) {
                    if (mo.object_id != po.object_id) continue;
                    if (auto base = paragraph_global(mo.anchor_paragraph_id)) {
                        offset = *base;
                        return true;
                    }
                }
                offset = 0;
                return true;
            }
        }
        const idoc::layout::PositionedLine* best = nullptr;
        // Track 3.4 — innermost table wins. Among cells that contain the point,
        // prefer the smallest area (nested tables sit inside a parent cell).
        const idoc::layout::PositionedLine* nested_best = nullptr;
        unsigned long long best_area = ~0ull;
        for (const auto& table : page.tables) {
            for (const auto& row : table.rows) {
                for (const auto& cell : row.cells) {
                    if (x_twips < static_cast<int>(cell.x_twips) || x_twips > static_cast<int>(cell.x_twips + cell.width_twips) ||
                        y_twips < static_cast<int>(cell.y_twips) || y_twips > static_cast<int>(cell.y_twips + cell.height_twips)) continue;
                    const auto area = static_cast<unsigned long long>(cell.width_twips) * cell.height_twips;
                    const idoc::layout::PositionedLine* cell_line = nullptr;
                    for (const auto& line : cell.lines) {
                        if (y_twips >= static_cast<int>(line.y_twips) && y_twips <= static_cast<int>(line.y_twips + line.line.height_twips)) {
                            cell_line = &line;
                            break;
                        }
                    }
                    if (!cell_line && !cell.lines.empty()) cell_line = &cell.lines.front();
                    if (cell_line && area < best_area) {
                        best_area = area;
                        nested_best = cell_line;
                    }
                }
            }
        }
        best = nested_best;
        if (best) {
            // continue through the shared atom-to-offset logic below
        }
        for (const auto& line : page.lines) {
            if (best) break;
            if (y_twips >= static_cast<int>(line.y_twips) && y_twips <= static_cast<int>(line.y_twips + line.line.height_twips)) { best = &line; break; }
            if (y_twips < static_cast<int>(line.y_twips)) { best = &line; break; }
        }
        if (!best && !page.lines.empty()) best = &page.lines.back();
        if (!best) { offset = content.paragraphs.empty() ? 0 : idoc::editor::DocumentEditor::utf8_codepoint_length(text()); return true; }
        auto base = paragraph_global(best->paragraph_id); if (!base) return false;
        const auto* para = [&]() -> const idoc::model::Paragraph* { for (const auto& p: content.paragraphs) if (p.paragraph_id==best->paragraph_id) return &p; return nullptr; }();
        bool found = false;
        for (const auto& atom : best->line.atoms) {
            int left = static_cast<int>(best->x_twips + atom.x_twips + best->line.line_start_offset_twips + best->line.leading_indent_twips);
            int right = left + static_cast<int>(atom.width_twips);
            if (x_twips <= right) {
                // Reconstruct the global position by summing prior runs in the same paragraph.
                size_t cp = 0;
                if (para) for (size_t ri=0; ri<atom.run_index && ri<para->runs.size(); ++ri) cp += idoc::editor::DocumentEditor::utf8_codepoint_length(para->runs[ri].text);
                if (para && atom.run_index < para->runs.size()) {
                    const auto& run = para->runs[atom.run_index];
                    const size_t begin = std::min<size_t>(atom.source_begin, run.text.size());
                    const size_t end = std::min<size_t>(atom.source_end, run.text.size());
                    cp += idoc::editor::DocumentEditor::utf8_codepoint_length(run.text.substr(0, begin));
                    {
                        std::vector<int32_t> advances = atom.cluster_advances;
                        std::vector<uint32_t> ends = atom.cluster_source_ends;
                        if (!atom.glyph_runs.empty() && (advances.empty() || advances.size() != ends.size())) {
                            idoc::layout::derive_clusters_from_glyph_runs(atom.glyph_runs,
                                static_cast<uint32_t>(begin), static_cast<uint32_t>(end), advances, ends);
                        }
                        if (!advances.empty() && advances.size() == ends.size()) {
                            const int local_x = std::clamp(x_twips - left, 0, static_cast<int>(atom.width_twips));
                            const uint32_t target = idoc::layout::hit_test_clusters(
                                local_x, atom.bidi_level, static_cast<uint32_t>(begin), advances, ends, nullptr);
                            const size_t t = std::min<size_t>(end, std::max<size_t>(begin, target));
                            cp += idoc::editor::DocumentEditor::utf8_codepoint_length(run.text.substr(begin, t - begin));
                        } else if (x_twips > left + static_cast<int>(atom.width_twips/2)) {
                            cp += idoc::editor::DocumentEditor::utf8_codepoint_length(run.text.substr(begin, end-begin));
                        }
                    }
                }
                offset = *base + cp; found = true; break;
            }
        }
        if (!found) {
            size_t cp = 0; if (para) for (const auto& r: para->runs) cp += idoc::editor::DocumentEditor::utf8_codepoint_length(r.text);
            offset = *base + cp;
        }
        return true;
    }

    static std::string now_iso8601() {
        const auto now = std::chrono::system_clock::now();
        const std::time_t tt = std::chrono::system_clock::to_time_t(now);
        std::tm tm{};
#ifdef _WIN32
        gmtime_s(&tm, &tt);
#else
        gmtime_r(&tt, &tm);
#endif
        char buf[32]{};
        std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
        return buf;
    }

    static bool is_known_block(uint32_t type_id) {
        using namespace idoc::block_type;
        switch (type_id) {
        case kMetadata: case kTheme: case kStyles: case kSections:
        case kNumberingDefinitions: case kDocumentContent: case kTables:
        case kFields: case kFootnotesEndnotes: case kComments:
        case kBookmarksHyperlinks: case kResourceIndex: case kPreservedUnknown:
        case kLayoutCache: case kRevisionLog: case kDocumentObjects:
            return true;
        default: return false;
        }
    }

    std::vector<unsigned char> serialize() const {
        idoc::ContainerWriter w;
        w.set_document_id(metadata.document_id.empty() ? "idoc-document" : metadata.document_id);
        w.set_created_by("iDoc");
        w.set_created_at(metadata.created_at);
        w.set_last_modified_by("iDoc");
        w.set_resource_area(resource_area);
        w.set_resource_count(resources.entries.size());
        auto add = [&](uint32_t type, const char* name, uint16_t ver, const std::vector<uint8_t>& payload) {
            w.add_block(type, name, ver, payload, true);
        };
        add(idoc::block_type::kMetadata, "metadata", idoc::serde::kMetadataSchemaVersion,
            idoc::serde::serialize_metadata(metadata));
        add(idoc::block_type::kTheme, "theme", idoc::serde::kThemeSchemaVersion,
            idoc::serde::serialize_theme(theme));
        add(idoc::block_type::kStyles, "styles", idoc::serde::kStylesSchemaVersion,
            idoc::serde::serialize_styles(styles));
        add(idoc::block_type::kSections, "sections", idoc::serde::kSectionsSchemaVersion,
            idoc::serde::serialize_sections(sections));
        add(idoc::block_type::kNumberingDefinitions, "numbering", idoc::serde::kNumberingSchemaVersion,
            idoc::serde::serialize_numbering_definitions(numbering));
        add(idoc::block_type::kDocumentContent, "content", idoc::serde::kParagraphsSchemaVersion,
            idoc::serde::serialize_document_content(content));
        add(idoc::block_type::kTables, "tables", idoc::serde::kTablesSchemaVersion,
            idoc::serde::serialize_tables(tables));
        add(idoc::block_type::kFields, "fields", idoc::serde::kFieldsSchemaVersion,
            idoc::serde::serialize_fields(fields));
        add(idoc::block_type::kFootnotesEndnotes, "footnotes-endnotes", idoc::serde::kAnnotationsSchemaVersion,
            idoc::serde::serialize_footnotes_endnotes(notes));
        add(idoc::block_type::kComments, "comments", idoc::serde::kAnnotationsSchemaVersion,
            idoc::serde::serialize_comments(comments));
        add(idoc::block_type::kBookmarksHyperlinks, "bookmarks-hyperlinks", idoc::serde::kAnnotationsSchemaVersion,
            idoc::serde::serialize_bookmarks_hyperlinks(bookmarks_hyperlinks));
        add(idoc::block_type::kResourceIndex, "resources", idoc::serde::kResourcesSchemaVersion,
            idoc::serde::serialize_resource_index(resources));
        add(idoc::block_type::kPreservedUnknown, "preserved-unknown", idoc::serde::kPreservedUnknownSchemaVersion,
            idoc::serde::serialize_preserved_unknown(preserved_unknown));
        add(idoc::block_type::kLayoutCache, "layout-cache", idoc::serde::kLayoutCacheSchemaVersion,
            idoc::serde::serialize_layout_cache(layout_cache));
        add(idoc::block_type::kRevisionLog, "revision-log", idoc::serde::kRevisionLogSchemaVersion,
            idoc::serde::serialize_revision_log(revision_log));
        add(idoc::block_type::kDocumentObjects, "objects", idoc::serde::kObjectsSchemaVersion,
            idoc::serde::serialize_objects(objects));
        for (const auto& b : unknown_blocks)
            w.add_block(b.type_id, b.type_name, b.schema_version, b.payload, true);
        return w.build();
    }

    bool validate_model() const {
        idoc::model::DocumentIndex::Sources src;
        src.document_content = &content;
        src.tables = &tables;
        src.notes = &notes;
        src.numbering = &numbering;
        src.styles = &styles;
        src.fields = &fields;
        src.comments = &comments;
        src.bookmarks_hyperlinks = &bookmarks_hyperlinks;
        src.resources = &resources;
        src.revisions = &revision_log;
        src.sections = &sections;
        src.objects = &objects;
        const auto issues = idoc::model::validate_index(idoc::model::DocumentIndex(src));
        for (const auto& issue : issues) {
            if (issue.severity == idoc::model::Severity::kError) {
                set_error(issue.message.c_str());
                return false;
            }
        }
        return true;
    }

    bool save(const std::wstring& path) {
#ifdef _WIN32
        if (!validate_model()) return false;
        const uint64_t generation = state.begin_save();
        const auto old_metadata = metadata;
        try {
            // Metadata is prospective until the atomic write succeeds. A failed
            // serialization or file replacement must never advance the in-memory
            // document revision or modified timestamp.
            metadata.modified_at = now_iso8601();
            ++metadata.revision_number;
            const auto bytes = serialize();
            idoc::NativeFile::save_atomic(std::filesystem::path(path), bytes);
        } catch (const std::exception& e) {
            metadata = old_metadata;
            set_error(e.what());
            return false;
        } catch (...) {
            metadata = old_metadata;
            set_error("atomic save failed");
            return false;
        }
        state.mark_saved_at(generation);
        try {
            idoc::recovery::RecoveryJournal::clear(idoc::recovery::RecoveryJournal::path_for(std::filesystem::path(path)));
        } catch (...) {
            // The document itself is already durably saved. Recovery cleanup is
            // secondary and must not turn a successful save into a dirty state.
        }
        return true;
#else
        (void)path;
        set_error("save is only supported on Windows");
        return false;
#endif
    }

    bool load_reader(const idoc::ContainerReader& reader) {

        const auto integrity = reader.validate(true);
        if (!integrity.valid) {
            set_error("document container integrity validation failed");
            return false;
        }

        auto read_required = [&](uint32_t type, const char* name) {
            auto payload = reader.read_block(type);
            if (!payload) throw std::runtime_error(std::string("document missing required block: ") + name);
            return *payload;
        };
        auto md = read_required(idoc::block_type::kMetadata, "metadata");
        auto th = read_required(idoc::block_type::kTheme, "theme");
        auto st = read_required(idoc::block_type::kStyles, "styles");
        auto se = read_required(idoc::block_type::kSections, "sections");
        auto ct = read_required(idoc::block_type::kDocumentContent, "content");

        metadata = idoc::serde::deserialize_metadata(md);
        theme = idoc::serde::deserialize_theme(th);
        styles = idoc::serde::deserialize_styles(st);
        sections = idoc::serde::deserialize_sections(se);
        content = idoc::serde::deserialize_document_content(ct);

        auto read_optional = [&](uint32_t type) -> std::optional<std::vector<uint8_t>> { return reader.read_block(type); };
        if (auto v = read_optional(idoc::block_type::kTables)) tables = idoc::serde::deserialize_tables(*v); else tables = {};
        if (auto v = read_optional(idoc::block_type::kFields)) fields = idoc::serde::deserialize_fields(*v); else fields = {};
        if (auto v = read_optional(idoc::block_type::kFootnotesEndnotes)) notes = idoc::serde::deserialize_footnotes_endnotes(*v); else notes = {};
        if (auto v = read_optional(idoc::block_type::kComments)) comments = idoc::serde::deserialize_comments(*v); else comments = {};
        if (auto v = read_optional(idoc::block_type::kBookmarksHyperlinks)) bookmarks_hyperlinks = idoc::serde::deserialize_bookmarks_hyperlinks(*v); else bookmarks_hyperlinks = {};
        if (auto v = read_optional(idoc::block_type::kResourceIndex)) resources = idoc::serde::deserialize_resource_index(*v); else resources = {};
        if (auto v = read_optional(idoc::block_type::kPreservedUnknown)) preserved_unknown = idoc::serde::deserialize_preserved_unknown(*v); else preserved_unknown = {};
        if (auto v = read_optional(idoc::block_type::kLayoutCache)) layout_cache = idoc::serde::deserialize_layout_cache(*v); else layout_cache = {};
        if (auto v = read_optional(idoc::block_type::kRevisionLog)) revision_log = idoc::serde::deserialize_revision_log(*v); else revision_log = {};
        migrate_legacy_comment_stories();
        if (auto v = read_optional(idoc::block_type::kDocumentObjects)) objects = idoc::serde::deserialize_objects(*v); else objects = {};
        if (auto v = read_optional(idoc::block_type::kNumberingDefinitions)) numbering = idoc::serde::deserialize_numbering_definitions(*v); else numbering = {};
        resource_area = reader.read_resource(0, reader.bytes().size() - 8 - reader.header().resource_area_offset);

        unknown_blocks.clear();
        for (const auto& e : reader.directory().entries) {
            if (is_known_block(e.type_id)) continue;
            const auto payload = reader.read_block(e.type_id);
            if (!payload) continue;
            std::string type_name;
            for (const auto& m : reader.manifest().blocks) if (m.id == e.id) { type_name = m.type; break; }
            unknown_blocks.push_back({e.type_id, type_name.empty() ? "unknown" : type_name, e.schema_version, *payload});
        }

        if (!validate_model()) return false;
        editor = std::make_unique<idoc::editor::DocumentEditor>(
            content, sections, &tables, &notes, &comments, &styles, &numbering, &objects, &resources,
            &state, &fields, &revision_log, &bookmarks_hyperlinks);
        state.reset();
        runtime_layout_cache.clear();
        paragraph_layout_cache.clear();
        last_layout.reset();
        last_layout_generation = 0;
        published_layout.reset();
        published_layout_generation = 0;
        layout_scheduler.cancel();
        fields_resolved_generation = 0;
        return true;
    }

    void migrate_legacy_comment_stories() {
        // Wave 6 stored comment paragraphs in the main DocumentContent block.
        // Migrate only paragraphs referenced by comments and not referenced by
        // any section/cell story, preserving ordinary body paragraphs.
        std::unordered_set<std::string> referenced;
        for (const auto& c : comments.comments)
            for (const auto& ref : c.content)
                if (ref.type == idoc::model::ContentType::kParagraph) referenced.insert(ref.content_id);
        if (referenced.empty()) return;

        std::unordered_set<std::string> body_refs;
        for (const auto& section : sections.sections)
            for (const auto& ref : section.content) if (ref.type == idoc::model::ContentType::kParagraph) body_refs.insert(ref.content_id);

        std::vector<idoc::model::Paragraph> kept;
        kept.reserve(content.paragraphs.size());
        for (auto& paragraph : content.paragraphs) {
            if (referenced.count(paragraph.paragraph_id) && !body_refs.count(paragraph.paragraph_id))
                comments.content.paragraphs.push_back(std::move(paragraph));
            else
                kept.push_back(std::move(paragraph));
        }
        content.paragraphs = std::move(kept);
    }

    bool open(const std::wstring& path) {
#ifdef _WIN32
        auto reader = idoc::NativeFile::open(std::filesystem::path(path));
        return load_reader(reader);
#else
        (void)path;
        set_error("open is only supported on Windows");
        return false;
#endif
    }

    bool recover_journal(const std::wstring& path) {
#ifdef _WIN32
        const auto journal = idoc::recovery::RecoveryJournal::path_for(std::filesystem::path(path));
        const auto record = idoc::recovery::RecoveryJournal::latest(journal);
        if (!record) { set_error("no valid recovery snapshot found"); return false; }
        auto reader = idoc::NativeFile::open_bytes(record->document_bytes);
        if (!load_reader(reader)) return false;
        return true;
#else
        (void)path;
        set_error("recovery is only supported on Windows");
        return false;
#endif
    }


    bool autosave_journal(const std::wstring& path) const {
#ifdef _WIN32
        if (!validate_model()) return false;
        const auto bytes = serialize();
        idoc::recovery::RecoveryJournal::append(
            idoc::recovery::RecoveryJournal::path_for(std::filesystem::path(path)),
            state.edit_generation(), bytes);
        return true;
#else
        (void)path;
        set_error("autosave journal is only supported on Windows");
        return false;
#endif
    }

    bool has_recovery(const std::wstring& path) const {
#ifdef _WIN32
        return idoc::recovery::RecoveryJournal::has_recovery(
            idoc::recovery::RecoveryJournal::path_for(std::filesystem::path(path)));
#else
        (void)path;
        return false;
#endif
    }

};

int copy_to_buffer(const std::string& s, char* buffer, unsigned long capacity, unsigned long* needed) {
    const unsigned long req = static_cast<unsigned long>(s.size() + 1);
    if (needed) *needed = req;
    if (!buffer || capacity < req) return IDOC_ERR_BUFFER;
    std::memcpy(buffer, s.c_str(), req);
    return IDOC_OK;
}

} // namespace

namespace {

// ---- Session registry ------------------------------------------------------
// IDocSession is an opaque handle, not a raw pointer. The high 32 bits hold a
// slot generation and the low 32 bits hold slot index + 1, so 0 is never valid.
// Destroying a session bumps its slot generation, which makes every stale copy
// of the handle fail with IDOC_ERR_ARG instead of touching freed memory, and a
// second destroy becomes a harmless error. Each API call pins its session with a
// shared_ptr for the duration of the call, so destroying a session on one thread
// while another thread is inside an API call is safe.

static_assert(sizeof(void*) == 8, "IDocSession handle encoding requires a 64-bit build");

struct SessionSlot {
    std::shared_ptr<Session> session;
    uint32_t generation = 0;
};

std::mutex g_registry_mutex;
std::vector<SessionSlot> g_slots;
std::vector<uint32_t> g_free_slots;

IDocSession encode_handle(uint32_t index, uint32_t generation) {
    const uint64_t raw = (static_cast<uint64_t>(generation) << 32) | static_cast<uint64_t>(index + 1u);
    return reinterpret_cast<IDocSession>(static_cast<uintptr_t>(raw));
}

// Index of a live handle, or -1. Caller must hold g_registry_mutex.
int64_t live_index_locked(IDocSession h) {
    const uint64_t raw = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(h));
    const uint32_t low = static_cast<uint32_t>(raw & 0xffffffffu);
    const uint32_t generation = static_cast<uint32_t>(raw >> 32);
    if (low == 0 || generation == 0 || static_cast<size_t>(low - 1u) >= g_slots.size()) return -1;
    const SessionSlot& slot = g_slots[low - 1u];
    if (!slot.session || slot.generation != generation) return -1;
    return static_cast<int64_t>(low - 1u);
}

std::shared_ptr<Session> pin_session(IDocSession h) {
    std::lock_guard<std::mutex> lock(g_registry_mutex);
    const int64_t index = live_index_locked(h);
    return index < 0 ? nullptr : g_slots[static_cast<size_t>(index)].session;
}

IDocSession register_session(std::shared_ptr<Session> session) {
    std::lock_guard<std::mutex> lock(g_registry_mutex);
    uint32_t index;
    if (!g_free_slots.empty()) {
        index = g_free_slots.back();
        g_free_slots.pop_back();
    } else {
        index = static_cast<uint32_t>(g_slots.size());
        g_slots.emplace_back();
    }
    SessionSlot& slot = g_slots[index];
    if (slot.generation == 0) slot.generation = 1;
    slot.session = std::move(session);
    return encode_handle(index, slot.generation);
}

// Returns false when the handle is not live (never issued, stale, or already destroyed).
bool unregister_session(IDocSession h) {
    std::shared_ptr<Session> doomed;  // released after the registry lock is dropped
    {
        std::lock_guard<std::mutex> lock(g_registry_mutex);
        const int64_t index = live_index_locked(h);
        if (index < 0) return false;
        SessionSlot& slot = g_slots[static_cast<size_t>(index)];
        doomed = std::move(slot.session);
        slot.generation = (slot.generation == UINT32_MAX) ? 1u : slot.generation + 1u;
        g_free_slots.push_back(static_cast<uint32_t>(index));
    }
    return true;
}

// ---- Length-checked argument handling --------------------------------------

// Strict UTF-8 check: rejects overlong forms, surrogates, and code points above U+10FFFF.
bool is_valid_utf8(const char* data, size_t n) {
    const auto* s = reinterpret_cast<const unsigned char*>(data);
    size_t i = 0;
    while (i < n) {
        const unsigned c = s[i];
        if (c < 0x80u) { ++i; continue; }
        size_t len;
        uint32_t cp;
        uint32_t min_cp;
        if (c >= 0xC2u && c <= 0xDFu) { len = 2; cp = c & 0x1Fu; min_cp = 0x80u; }
        else if (c >= 0xE0u && c <= 0xEFu) { len = 3; cp = c & 0x0Fu; min_cp = 0x800u; }
        else if (c >= 0xF0u && c <= 0xF4u) { len = 4; cp = c & 0x07u; min_cp = 0x10000u; }
        else return false;
        if (i + len > n) return false;
        for (size_t k = 1; k < len; ++k) {
            const unsigned cc = s[i + k];
            if ((cc & 0xC0u) != 0x80u) return false;
            cp = (cp << 6) | (cc & 0x3Fu);
        }
        if (cp < min_cp || cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) return false;
        i += len;
    }
    return true;
}

// Copies a length-prefixed UTF-8 argument. Rejects NULL with a length, oversize input,
// embedded NUL (which would silently truncate the value in a C-string API), and invalid UTF-8.
int copy_utf8_arg(const char* p, size_t n, size_t max_bytes, std::string& out) {
    if (n == 0) { out.clear(); return IDOC_OK; }
    if (n > max_bytes) return IDOC_ERR_RANGE;
    if (!p) return IDOC_ERR_ARG;
    if (std::memchr(p, '\0', n) != nullptr) return IDOC_ERR_ARG;
    if (!is_valid_utf8(p, n)) return IDOC_ERR_ARG;
    out.assign(p, n);
    return IDOC_OK;
}

int copy_wide_arg(const wchar_t* p, size_t n, std::wstring& out) {
    if (n == 0) { out.clear(); return IDOC_OK; }
    if (n > IDOC_MAX_PATH_CHARS) return IDOC_ERR_RANGE;
    if (!p) return IDOC_ERR_ARG;
    if (std::find(p, p + n, L'\0') != p + n) return IDOC_ERR_ARG;
    out.assign(p, n);
    return IDOC_OK;
}

} // namespace

extern "C" {

IDOC_CAPI IDocSession idoc_session_create(void) {
    clear_error();
    try {
        auto session = std::make_shared<Session>();
        session->reset();
        return register_session(std::move(session));
    } catch (...) {
        set_error("failed to create session");
        return nullptr;
    }
}

IDOC_CAPI void idoc_session_destroy(IDocSession h) {
    if (!unregister_session(h)) set_error("destroy: invalid or already destroyed session handle");
    else clear_error();
}

IDOC_CAPI int idoc_session_new_document(IDocSession h) {
    clear_error();
    if (!h) {
        set_error("null session");
        return IDOC_ERR_ARG;
    }
    auto session = pin_session(h); if (!session) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(session->mutex);
    try {
        session->reset();
        return IDOC_OK;
    } catch (...) {
        set_error("new_document failed");
        return IDOC_ERR_INTERNAL;
    }
}

IDOC_CAPI int idoc_session_open(IDocSession h, const wchar_t* p) {
    clear_error();
    if (!h || !p) {
        set_error("null session or path");
        return IDOC_ERR_ARG;
    }
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        return s->open(p) ? IDOC_OK : IDOC_ERR_INTEGRITY;
    } catch (const std::exception& e) {
        set_error(e.what());
        return IDOC_ERR_IO;
    } catch (...) {
        set_error("open failed");
        return IDOC_ERR_IO;
    }
}

IDOC_CAPI int idoc_session_open_docx(IDocSession h, const wchar_t* p) {
    clear_error();
    if (!h || !p) { set_error("null session or path"); return IDOC_ERR_ARG; }
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        std::ifstream f(std::filesystem::path(p), std::ios::binary);
        if (!f) { set_error("cannot open DOCX file"); return IDOC_ERR_IO; }
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        idoc::ooxml::DocxPackage package;
        auto zip_status = idoc::ooxml::DocxPackageCodec::read(bytes, package);
        if (!zip_status) { set_error(zip_status.message.c_str()); return IDOC_ERR_INTEGRITY; }
        auto imported = idoc::ooxml::DocxMapper::import_package(package);
        if (!imported.status) { set_error(imported.status.message.c_str()); return IDOC_ERR_INTEGRITY; }
        if (imported.content.paragraphs.empty()) {
            idoc::model::Paragraph p0; p0.paragraph_id = "paragraph-1";
            idoc::model::Run r0; r0.run_id = "run-1"; p0.runs.push_back(r0);
            imported.content.paragraphs.push_back(std::move(p0));
        }
        if (imported.sections.sections.empty()) {
            idoc::model::Section sec; sec.section_id = "section-1";
            for (const auto& p0 : imported.content.paragraphs) sec.content.push_back({idoc::model::ContentType::kParagraph, p0.paragraph_id});
            imported.sections.sections.push_back(std::move(sec));
        }
        s->metadata = std::move(imported.metadata);
        s->theme = std::move(imported.theme);
        s->content = std::move(imported.content);
        s->tables = std::move(imported.tables);
        s->sections = std::move(imported.sections);
        s->numbering = std::move(imported.numbering);
        s->styles = std::move(imported.styles);
        s->comments = std::move(imported.comments);
        s->notes = std::move(imported.notes);
        s->bookmarks_hyperlinks = std::move(imported.links);
        s->revision_log = std::move(imported.revisions);
        s->fields = std::move(imported.fields);
        s->objects = {};
        s->resources = {};
        s->layout_cache = {};
        s->state = {};
        s->resource_area.clear();
        s->unknown_blocks.clear();
        s->editor = std::make_unique<idoc::editor::DocumentEditor>(
            s->content, s->sections, &s->tables, &s->notes, &s->comments, &s->styles, &s->numbering, &s->objects, &s->resources,
            &s->state, &s->fields, &s->revision_log, &s->bookmarks_hyperlinks);
        s->runtime_layout_cache.clear();
        s->paragraph_layout_cache.clear();
        s->last_layout.reset();
        s->published_layout.reset();
        s->published_layout_generation = 0;
        s->fields_resolved_generation = 0;
        s->layout_scheduler.cancel();
        return IDOC_OK;
    } catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_IO; }
    catch (...) { set_error("DOCX import failed"); return IDOC_ERR_IO; }
}

IDOC_CAPI int idoc_session_save(IDocSession h, const wchar_t* p) {
    clear_error();
    if (!h || !p) {
        set_error("null session or path");
        return IDOC_ERR_ARG;
    }
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        return s->save(p) ? IDOC_OK : IDOC_ERR_IO;
    } catch (const std::exception& e) {
        set_error(e.what());
        return IDOC_ERR_IO;
    } catch (...) {
        set_error("save failed");
        return IDOC_ERR_IO;
    }
}

IDOC_CAPI int idoc_session_set_selection(IDocSession h, unsigned long s, unsigned long e) {
    clear_error();
    if (!h) {
        set_error("null session");
        return IDOC_ERR_ARG;
    }
    auto session = pin_session(h); if (!session) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(session->mutex);
    try {
        return session->set_selection(static_cast<size_t>(s), static_cast<size_t>(e)) ? IDOC_OK : IDOC_ERR_RANGE;
    } catch (...) {
        set_error("set_selection failed");
        return IDOC_ERR_INTERNAL;
    }
}

IDOC_CAPI int idoc_session_apply_format(IDocSession h, int b, int i, int u, float sz, const char* f) {
    clear_error();
    if (!h) {
        set_error("null session");
        return IDOC_ERR_ARG;
    }
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        return s->apply_format(b, i, u, sz, f) ? IDOC_OK : IDOC_ERR_STATE;
    } catch (...) {
        set_error("apply_format failed");
        return IDOC_ERR_INTERNAL;
    }
}

IDOC_CAPI int idoc_session_apply_format_range(IDocSession h, unsigned long start, unsigned long end,
                                             int b, int i, int u, float sz, const char* f) {
    clear_error();
    if (!h) {
        set_error("null session");
        return IDOC_ERR_ARG;
    }
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        return s->apply_format_range(start, end, b, i, u, sz, f) ? IDOC_OK
                                                                                        : IDOC_ERR_RANGE;
    } catch (...) {
        set_error("apply_format_range failed");
        return IDOC_ERR_INTERNAL;
    }
}

IDOC_CAPI int idoc_session_insert_text(IDocSession h,const char*t){clear_error();if(!h||!t)return IDOC_ERR_ARG;auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;std::lock_guard<std::mutex>g(s->mutex);try{size_t a=0,b=0;s->selection_offsets(a,b);const std::string before=s->text();const bool ok=s->editor->run_transaction([&](){if(!s->editor->insert_text(t))return false;if(s->track_changes){s->record_revision(idoc::model::RevisionType::kInsert,a,std::string(t));size_t total=idoc::editor::DocumentEditor::utf8_codepoint_length(before);if(b>a&&b<=total)s->record_revision(idoc::model::RevisionType::kDelete,a,idoc::editor::DocumentEditor::substr_codepoints(before,a,b-a));}return true;},idoc::model::DocumentChangeKind::kContent,"text-insert");return ok?IDOC_OK:IDOC_ERR_STATE;}catch(...){set_error("insert_text failed");return IDOC_ERR_INTERNAL;}}
IDOC_CAPI int idoc_session_delete_selection(IDocSession h){clear_error();if(!h)return IDOC_ERR_ARG;auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;std::lock_guard<std::mutex>g(s->mutex);try{size_t a=0,b=0;s->selection_offsets(a,b);const std::string before=s->text();const bool ok=s->editor->run_transaction([&](){if(!s->editor->delete_selection())return false;if(s->track_changes&&b>a)s->record_revision(idoc::model::RevisionType::kDelete,a,idoc::editor::DocumentEditor::substr_codepoints(before,a,b-a));return true;},idoc::model::DocumentChangeKind::kContent,"text-delete-selection");return ok?IDOC_OK:IDOC_ERR_STATE;}catch(...){set_error("delete_selection failed");return IDOC_ERR_INTERNAL;}}
IDOC_CAPI int idoc_session_delete_range(IDocSession h,unsigned long start,unsigned long end){clear_error();if(!h)return IDOC_ERR_ARG;auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;std::lock_guard<std::mutex>g(s->mutex);try{if(!s->set_selection(start,end))return IDOC_ERR_RANGE;const std::string before=s->text();const bool ok=s->editor->run_transaction([&](){if(!s->editor->delete_selection())return false;if(s->track_changes&&end>start)s->record_revision(idoc::model::RevisionType::kDelete,start,idoc::editor::DocumentEditor::substr_codepoints(before,start,end-start));return true;},idoc::model::DocumentChangeKind::kContent,"text-delete-range");return ok?IDOC_OK:IDOC_ERR_RANGE;}catch(...){set_error("delete_range failed");return IDOC_ERR_INTERNAL;}}

IDOC_CAPI int idoc_session_get_formatting_json(IDocSession h, char* b, unsigned long cap,
                                              unsigned long* needed) {
    clear_error();
    if (!h) {
        set_error("null session");
        return IDOC_ERR_ARG;
    }
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        return copy_to_buffer(s->formatting_json(), b, cap, needed);
    } catch (...) {
        set_error("get_formatting_json failed");
        return IDOC_ERR_INTERNAL;
    }
}

IDOC_CAPI int idoc_session_set_text(IDocSession h, const char* t) {
    clear_error();
    if (!h || !t) {
        set_error("null session or text");
        return IDOC_ERR_ARG;
    }
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        return s->set_text(t) ? IDOC_OK : IDOC_ERR_STATE;
    } catch (...) {
        set_error("set_text failed");
        return IDOC_ERR_INTERNAL;
    }
}

IDOC_CAPI int idoc_session_get_word_count(IDocSession h, unsigned long long* words) {
    clear_error(); if (!h || !words) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try { *words = s->word_count(); return IDOC_OK; }
    catch (...) { set_error("word count failed"); return IDOC_ERR_INTERNAL; }
}

IDOC_CAPI int idoc_session_get_text_before(IDocSession h, unsigned long end_codepoint, unsigned long max_codepoints,
                                           char* b, unsigned long cap, unsigned long* needed) {
    clear_error(); if (!h) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try { return copy_to_buffer(s->text_before(end_codepoint, max_codepoints), b, cap, needed); }
    catch (...) { set_error("get_text_before failed"); return IDOC_ERR_INTERNAL; }
}

IDOC_CAPI int idoc_session_get_text(IDocSession h, char* b, unsigned long cap, unsigned long* needed) {
    clear_error();
    if (!h) {
        set_error("null session");
        return IDOC_ERR_ARG;
    }
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        return copy_to_buffer(s->text(), b, cap, needed);
    } catch (...) {
        set_error("get_text failed");
        return IDOC_ERR_INTERNAL;
    }
}

IDOC_CAPI int idoc_session_recalculate_fields(IDocSession h) {
    clear_error(); if (!h) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try { s->recalculate_fields(); return IDOC_OK; } catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; } catch (...) { set_error("field recalculation failed"); return IDOC_ERR_INTERNAL; }
}

IDOC_CAPI int idoc_session_get_layout_json(IDocSession h, char* b, unsigned long cap, unsigned long* needed) {
    // Session handles are registry slot handles, not pointers: always resolve them with pin_session.
    clear_error(); if (!h || !needed) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        const auto json = s->layout_json();
        const unsigned long req = static_cast<unsigned long>(json.size() + 1);
        *needed = req;
        if (!b || cap < req) return IDOC_ERR_BUFFER;
        std::memcpy(b, json.c_str(), req);
        return IDOC_OK;
    } catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
}


IDOC_CAPI int idoc_session_request_layout(IDocSession h) {
    clear_error(); if (!h) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex> g(s->mutex);
    try { s->request_layout(); return IDOC_OK; }
    catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
    catch (...) { set_error("layout scheduling failed"); return IDOC_ERR_INTERNAL; }
}

IDOC_CAPI int idoc_session_get_layout_generation(IDocSession h, unsigned long long* generation) {
    clear_error(); if (!h || !generation) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex> g(s->mutex); *generation=s->state.edit_generation(); return IDOC_OK;
}

IDOC_CAPI int idoc_session_get_layout_snapshot(IDocSession h, unsigned char* b, unsigned long cap, unsigned long* needed) {
    clear_error(); if (!h || !needed) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex> g(s->mutex);
    try { const auto data=s->layout_snapshot_binary(); *needed=static_cast<unsigned long>(data.size()); if (!b || cap < data.size()) return IDOC_ERR_BUFFER; if (!data.empty()) std::memcpy(b,data.data(),data.size()); return IDOC_OK; }
    catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
    catch (...) { set_error("layout snapshot failed"); return IDOC_ERR_INTERNAL; }
}

IDOC_CAPI int idoc_session_get_display_list(IDocSession h, unsigned char* b, unsigned long cap, unsigned long* needed) {
    clear_error(); if (!h || !needed) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex> g(s->mutex);
    try { const auto data = s->display_list_binary(); *needed = static_cast<unsigned long>(data.size()); if (!b || cap < data.size()) return IDOC_ERR_BUFFER; if (!data.empty()) std::memcpy(b, data.data(), data.size()); return IDOC_OK; }
    catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
    catch (...) { set_error("display list snapshot failed"); return IDOC_ERR_INTERNAL; }
}

IDOC_CAPI int idoc_session_get_resource(IDocSession h, const char* resource_id, unsigned char* b, unsigned long cap, unsigned long* needed) {
    clear_error(); if(!h||!resource_id||!needed)return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex> guard(s->mutex);
    try { auto it=std::find_if(s->resources.entries.begin(),s->resources.entries.end(),[&](const auto&e){return e.resource_id==resource_id;}); if(it==s->resources.entries.end()) return IDOC_ERR_RANGE; if(it->blob_offset>s->resource_area.size()||it->blob_length>s->resource_area.size()-it->blob_offset)return IDOC_ERR_INTEGRITY; *needed=static_cast<unsigned long>(it->blob_length); if(!b||cap<*needed)return IDOC_ERR_BUFFER; std::memcpy(b,s->resource_area.data()+it->blob_offset,*needed); return IDOC_OK; } catch(const std::exception&e){set_error(e.what());return IDOC_ERR_INTERNAL;} catch(...){set_error("get_resource failed");return IDOC_ERR_INTERNAL;}
}

IDOC_CAPI int idoc_session_hit_test(IDocSession h, unsigned long page, int x_twips, int y_twips, unsigned long* offset) {
    // Session handles are registry slot handles, not pointers: casting the handle to Session* read
    // arbitrary memory and crashed the host on the first click in a page. Resolve with pin_session.
    clear_error(); if (!h || !offset || x_twips < 0 || y_twips < 0) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        size_t cp = 0;
        if (!s->hit_test(page, x_twips, y_twips, cp)) { set_error("hit test failed"); return IDOC_ERR_RANGE; }
        *offset = static_cast<unsigned long>(cp);
        return IDOC_OK;
    } catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
}

IDOC_CAPI int idoc_session_undo(IDocSession h) {
    clear_error();
    if (!h) return IDOC_ERR_ARG;
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    if (!s->editor) return IDOC_ERR_STATE;
    return s->editor->undo() ? IDOC_OK : IDOC_ERR_STATE;
}


namespace {
int copy_id_result(const std::optional<std::string>& id, char* buffer, unsigned long capacity, unsigned long* needed) {
    if (!id) return IDOC_ERR_STATE;
    return copy_to_buffer(*id, buffer, capacity, needed);
}
}

IDOC_CAPI int idoc_session_insert_table(IDocSession h, unsigned long rows, unsigned long columns,
                                       unsigned long width, char* b, unsigned long cap, unsigned long* needed) {
    clear_error(); if (!h || !needed) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> g(s->mutex);
    try { return copy_id_result(s->editor->insert_table((uint32_t)rows,(uint32_t)columns,(uint32_t)width),b,cap,needed); }
    catch (...) { set_error("insert_table failed"); return IDOC_ERR_INTERNAL; }
}
IDOC_CAPI int idoc_session_add_table_row(IDocSession h,const char* id,int header) { clear_error(); if(!h||!id)return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;std::lock_guard<std::mutex>g(s->mutex);return s->editor->add_table_row(id,header!=0)?IDOC_OK:IDOC_ERR_STATE; }
IDOC_CAPI int idoc_session_add_table_column(IDocSession h,const char* id,unsigned long w) { clear_error(); if(!h||!id)return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;std::lock_guard<std::mutex>g(s->mutex);return s->editor->add_table_column(id,(uint32_t)w)?IDOC_OK:IDOC_ERR_STATE; }
IDOC_CAPI int idoc_session_delete_table_row(IDocSession h,const char* id,unsigned long i) { clear_error(); if(!h||!id)return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;std::lock_guard<std::mutex>g(s->mutex);return s->editor->delete_table_row(id,(size_t)i)?IDOC_OK:IDOC_ERR_STATE; }
IDOC_CAPI int idoc_session_delete_table_column(IDocSession h,const char* id,unsigned long i) { clear_error(); if(!h||!id)return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;std::lock_guard<std::mutex>g(s->mutex);return s->editor->delete_table_column(id,(size_t)i)?IDOC_OK:IDOC_ERR_STATE; }
IDOC_CAPI int idoc_session_merge_table_cells(IDocSession h,const char* id,unsigned long r,unsigned long a,unsigned long b) { clear_error(); if(!h||!id)return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;std::lock_guard<std::mutex>g(s->mutex);return s->editor->merge_table_cells(id,(size_t)r,(size_t)a,(size_t)b)?IDOC_OK:IDOC_ERR_STATE; }
IDOC_CAPI int idoc_session_set_table_repeat_header(IDocSession h,const char* id,int repeat) { clear_error(); if(!h||!id)return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;std::lock_guard<std::mutex>g(s->mutex);return s->editor->set_table_repeat_header(id,repeat!=0)?IDOC_OK:IDOC_ERR_STATE; }
IDOC_CAPI int idoc_session_set_table_autofit(IDocSession h,const char* id,int autofit) { clear_error(); if(!h||!id)return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;std::lock_guard<std::mutex>g(s->mutex);return s->editor->set_table_layout(id,autofit?idoc::model::LayoutAlgorithm::kAutoFit:idoc::model::LayoutAlgorithm::kFixed)?IDOC_OK:IDOC_ERR_STATE; }
IDOC_CAPI int idoc_session_insert_inline_image(IDocSession h,const char* r,unsigned long w,unsigned long ht) { clear_error(); if(!h||!r)return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;std::lock_guard<std::mutex>g(s->mutex);return s->editor->insert_image(r,(uint32_t)w,(uint32_t)ht)?IDOC_OK:IDOC_ERR_STATE; }
IDOC_CAPI int idoc_session_create_floating_image(IDocSession h,const char*r,unsigned long w,unsigned long ht,int wrap,char*b,unsigned long cap,unsigned long*needed) { clear_error();if(!h||!r||!needed)return IDOC_ERR_ARG;auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;std::lock_guard<std::mutex>g(s->mutex);try{return copy_id_result(s->editor->create_floating_image(r,(uint32_t)w,(uint32_t)ht,(idoc::model::WrapMode)wrap),b,cap,needed);}catch(...){set_error("create_floating_image failed");return IDOC_ERR_INTERNAL;} }
IDOC_CAPI int idoc_session_create_shape(IDocSession h,int shape,unsigned long w,unsigned long ht,char*b,unsigned long cap,unsigned long*needed) { clear_error();if(!h||!needed)return IDOC_ERR_ARG;auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;std::lock_guard<std::mutex>g(s->mutex);try{return copy_id_result(s->editor->create_shape((idoc::model::ShapeType)shape,(uint32_t)w,(uint32_t)ht),b,cap,needed);}catch(...){set_error("create_shape failed");return IDOC_ERR_INTERNAL;} }
IDOC_CAPI int idoc_session_move_object(IDocSession h,const char*id,int x,int y){clear_error();if(!h||!id)return IDOC_ERR_ARG;auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;std::lock_guard<std::mutex>g(s->mutex);return s->editor->move_object(id,x,y)?IDOC_OK:IDOC_ERR_STATE;}
IDOC_CAPI int idoc_session_resize_object(IDocSession h,const char*id,unsigned long w,unsigned long ht){clear_error();if(!h||!id)return IDOC_ERR_ARG;auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;std::lock_guard<std::mutex>g(s->mutex);return s->editor->resize_object(id,(uint32_t)w,(uint32_t)ht)?IDOC_OK:IDOC_ERR_STATE;}
IDOC_CAPI int idoc_session_set_object_wrap(IDocSession h,const char*id,int wrap){clear_error();if(!h||!id)return IDOC_ERR_ARG;auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;std::lock_guard<std::mutex>g(s->mutex);return s->editor->set_object_wrap(id,(idoc::model::WrapMode)wrap)?IDOC_OK:IDOC_ERR_STATE;}
IDOC_CAPI int idoc_session_delete_object(IDocSession h,const char*id){clear_error();if(!h||!id)return IDOC_ERR_ARG;auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;std::lock_guard<std::mutex>g(s->mutex);return s->editor->delete_object(id)?IDOC_OK:IDOC_ERR_STATE;}

IDOC_CAPI int idoc_session_create_bookmark(IDocSession h,const char*name,char*b,unsigned long cap,unsigned long*needed){
    clear_error(); if(!h||!name||!needed)return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex>g(s->mutex);
    auto ids=s->selection_run_ids(); if(!ids){set_error("bookmark requires selection");return IDOC_ERR_STATE;}
    std::string result; const bool committed=s->editor->run_transaction([&](){ idoc::model::Bookmark x; x.bookmark_id="bookmark-"+std::to_string(s->bookmarks_hyperlinks.bookmarks.size()+1); x.name=name; x.start_run_id=ids->first; x.end_run_id=ids->second; result=x.bookmark_id; s->bookmarks_hyperlinks.bookmarks.push_back(std::move(x)); return true; }, idoc::model::DocumentChangeKind::kAnnotations, "bookmark-create");
    if(!committed){set_error("bookmark transaction failed");return IDOC_ERR_STATE;} s->runtime_layout_cache.clear(); return copy_to_buffer(result,b,cap,needed);
}
IDOC_CAPI int idoc_session_create_hyperlink(IDocSession h,const char*target,const char*tooltip,char*b,unsigned long cap,unsigned long*needed){
    clear_error(); if(!h||!target||!needed)return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex>g(s->mutex);
    auto ids=s->selection_run_ids(); if(!ids){set_error("hyperlink requires selection");return IDOC_ERR_STATE;}
    std::string result; const bool committed=s->editor->run_transaction([&](){ idoc::model::Hyperlink x; x.hyperlink_id="hyperlink-"+std::to_string(s->bookmarks_hyperlinks.hyperlinks.size()+1); x.target=target; if(tooltip&&*tooltip)x.tooltip=tooltip; x.anchor_start_run_id=ids->first; x.anchor_end_run_id=ids->second; result=x.hyperlink_id;
        /* Tag the anchored runs: layout and the display list read run.hyperlink_id, so a link recorded only in the
           hyperlink table was never shown or clickable. */
        size_t sel_a=0, sel_b=0; s->selection_offsets(sel_a, sel_b); size_t total=0;
        for(size_t pi=0; pi<s->content.paragraphs.size(); ++pi){ auto& para=s->content.paragraphs[pi];
            for(auto& run : para.runs){ const size_t len=idoc::editor::DocumentEditor::utf8_codepoint_length(run.text); if(len>0 && total>=sel_a && total+len<=sel_b) run.hyperlink_id=x.hyperlink_id; total+=len; }
            if(pi+1<s->content.paragraphs.size()) ++total; if(total>sel_b) break; }
        s->bookmarks_hyperlinks.hyperlinks.push_back(std::move(x)); return true; }, idoc::model::DocumentChangeKind::kAnnotations, "hyperlink-create");
    if(!committed){set_error("hyperlink transaction failed");return IDOC_ERR_STATE;} s->runtime_layout_cache.clear(); return copy_to_buffer(result,b,cap,needed);
}
IDOC_CAPI int idoc_session_create_comment(IDocSession h,const char*author,const char*text,char*b,unsigned long cap,unsigned long*needed){
    clear_error(); if(!h||!author||!text||!needed)return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex>g(s->mutex);
    auto ids=s->selection_run_ids(); if(!ids){set_error("comment requires selection");return IDOC_ERR_STATE;}
    std::string result; const bool committed=s->editor->run_transaction([&](){ auto n=s->comments.comments.size()+1; /* ids stay unique after deletions: size()+1 could name an existing comment */ auto taken=[&](size_t k){const std::string cid="comment-"+std::to_string(k), pid="comment-p-"+std::to_string(k); for(const auto& c:s->comments.comments) if(c.comment_id==cid) return true; for(const auto& q:s->comments.content.paragraphs) if(q.paragraph_id==pid) return true; return false;}; while(taken(n)) ++n; idoc::model::Comment x; x.comment_id="comment-"+std::to_string(n); x.author=author; x.created_at=s->now_iso8601(); x.anchor_run_id=ids->first; x.anchor_end_run_id=ids->second; idoc::model::Paragraph p; p.paragraph_id="comment-p-"+std::to_string(n); idoc::model::Run r; r.run_id="comment-r-"+std::to_string(n); r.text=text; p.runs.push_back(std::move(r)); s->comments.content.paragraphs.push_back(std::move(p)); x.content.push_back({idoc::model::ContentType::kParagraph,"comment-p-"+std::to_string(n)}); result=x.comment_id; s->comments.comments.push_back(std::move(x)); return true; }, idoc::model::DocumentChangeKind::kAnnotations, "comment-create");
    if(!committed){set_error("comment transaction failed");return IDOC_ERR_STATE;} s->runtime_layout_cache.clear(); return copy_to_buffer(result,b,cap,needed);
}
IDOC_CAPI int idoc_session_set_comment_resolved(IDocSession h,const char*id,int resolved){
    clear_error(); if(!h||!id)return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex>g(s->mutex);
    const bool committed=s->editor->run_transaction([&](){auto it=std::find_if(s->comments.comments.begin(),s->comments.comments.end(),[&](const auto&x){return x.comment_id==id;}); if(it==s->comments.comments.end())return false; it->resolved=resolved!=0; return true;}, idoc::model::DocumentChangeKind::kAnnotations, "comment-resolve");
    if(!committed)return IDOC_ERR_RANGE;
    s->runtime_layout_cache.clear();
    return IDOC_OK;
}
IDOC_CAPI int idoc_session_delete_comment(IDocSession h,const char*id){
    clear_error(); if(!h||!id)return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex>g(s->mutex);
    const bool committed=s->editor->run_transaction([&](){auto it=std::find_if(s->comments.comments.begin(),s->comments.comments.end(),[&](const auto&x){return x.comment_id==id;}); if(it==s->comments.comments.end())return false; const auto refs=it->content; s->comments.comments.erase(it); for(const auto& ref: refs) if(ref.type==idoc::model::ContentType::kParagraph) s->comments.content.paragraphs.erase(std::remove_if(s->comments.content.paragraphs.begin(),s->comments.content.paragraphs.end(),[&](const auto&p){return p.paragraph_id==ref.content_id;}), s->comments.content.paragraphs.end()); return true;}, idoc::model::DocumentChangeKind::kAnnotations, "comment-delete");
    if(!committed)return IDOC_ERR_RANGE;
    s->runtime_layout_cache.clear();
    return IDOC_OK;
}

IDOC_CAPI int idoc_session_insert_note(IDocSession h, int endnote, const char* text, char* b, unsigned long cap, unsigned long* needed) {
    clear_error();
    if (!h || !text || !needed) return IDOC_ERR_ARG;
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> g(s->mutex);
    if (!s->editor) return IDOC_ERR_STATE;
    const auto kind = endnote ? idoc::model::NoteKind::kEndnote : idoc::model::NoteKind::kFootnote;
    const std::string prefix = endnote ? "endnote-" : "footnote-";
    const std::string id = prefix + std::to_string(s->revision_counter++);
    const std::string marker = endnote ? "[e]" : "[f]";
    const std::string paragraph_id = id + "-paragraph";
    const std::string run_id = id + "-run";
    const bool committed = s->editor->run_transaction([&]() {
        idoc::model::Paragraph np; np.paragraph_id = paragraph_id;
        idoc::model::Run nr; nr.run_id = run_id; nr.text = text; np.runs.push_back(std::move(nr));
        s->content.paragraphs.push_back(std::move(np));
        idoc::model::Note note; note.note_id = id;
        note.content.push_back({idoc::model::ContentType::kParagraph, paragraph_id});
        if (kind == idoc::model::NoteKind::kFootnote) s->notes.footnotes.push_back(std::move(note));
        else s->notes.endnotes.push_back(std::move(note));
        return s->editor->insert_note_reference(kind, id, marker);
    }, idoc::model::DocumentChangeKind::kAnnotations, endnote ? "endnote-insert" : "footnote-insert");
    if (!committed) { set_error("note insertion transaction failed"); return IDOC_ERR_STATE; }
    s->runtime_layout_cache.clear();
    return copy_to_buffer(id, b, cap, needed);
}

IDOC_CAPI int idoc_session_insert_page_number_field(IDocSession h,int total,char*b,unsigned long cap,unsigned long*needed){
    clear_error(); if(!h||!needed)return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex>g(s->mutex);
    auto* p=s->editor->index().paragraph_for_position(s->editor->cursor().position); if(!p){set_error("no current paragraph");return IDOC_ERR_STATE;}
    std::string result; const bool committed=s->editor->run_transaction([&](){ auto it=std::find_if(s->content.paragraphs.begin(),s->content.paragraphs.end(),[&](const auto&x){return x.paragraph_id==p->paragraph_id;}); if(it==s->content.paragraphs.end())return false; auto field_id="field-"+std::to_string(s->fields.fields.size()+1); idoc::model::Field f; f.field_id=field_id; f.type=idoc::model::FieldType::kPageNumber; f.page_number_payload=idoc::model::PageNumberFieldPayload{}; f.page_number_payload->include_total_pages=total!=0; f.cached_result="1"; f.cached_at=s->now_iso8601(); s->fields.fields.push_back(f); idoc::model::Run r; r.run_id="run-field-"+std::to_string(s->fields.fields.size()); r.field_ref=idoc::model::FieldRef{field_id}; r.text=f.cached_result; it->runs.push_back(std::move(r)); result=field_id; return true;}, idoc::model::DocumentChangeKind::kStructure, "field-page-number-insert");
    if(!committed){set_error("page number field transaction failed");return IDOC_ERR_STATE;} s->runtime_layout_cache.clear(); return copy_to_buffer(result,b,cap,needed);
}
IDOC_CAPI int idoc_session_insert_toc_field(IDocSession h, unsigned long min_level, unsigned long max_level, char* b, unsigned long cap, unsigned long* needed) {
    clear_error();
    if (!h || !needed) return IDOC_ERR_ARG;
    if (min_level < 1 || max_level < min_level || max_level > 9) { set_error("invalid TOC levels"); return IDOC_ERR_RANGE; }
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> g(s->mutex);
    auto* p = s->editor ? s->editor->index().paragraph_for_position(s->editor->cursor().position) : nullptr;
    if (!p) return IDOC_ERR_STATE;
    std::string result;
    const bool committed = s->editor->run_transaction([&]() {
        auto it = std::find_if(s->content.paragraphs.begin(), s->content.paragraphs.end(), [&](const auto& x) { return x.paragraph_id == p->paragraph_id; });
        if (it == s->content.paragraphs.end()) return false;
        auto field_id = "toc-" + std::to_string(s->revision_counter++);
        idoc::model::Field f; f.field_id = field_id; f.type = idoc::model::FieldType::kTableOfContents;
        f.table_of_contents_payload = idoc::model::TableOfContentsFieldPayload{};
        f.table_of_contents_payload->min_level = static_cast<uint32_t>(min_level);
        f.table_of_contents_payload->max_level = static_cast<uint32_t>(max_level);
        f.table_of_contents_payload->include_page_numbers = true;
        f.table_of_contents_payload->right_align_page_numbers = true;
        f.table_of_contents_payload->use_hyperlinks = true;
        s->fields.fields.push_back(f);
        idoc::model::Run r; r.run_id = "run-" + field_id; r.field_ref = idoc::model::FieldRef{field_id};
        r.text = ""; it->runs.push_back(std::move(r)); result = field_id; return true;
    }, idoc::model::DocumentChangeKind::kStructure, "toc-field-insert");
    if (!committed) { set_error("TOC insertion transaction failed"); return IDOC_ERR_STATE; }
    s->recalculate_fields();
    s->runtime_layout_cache.clear();
    return copy_to_buffer(result, b, cap, needed);
}

IDOC_CAPI int idoc_session_insert_custom_field(IDocSession h,const char*name,const char*value,char*b,unsigned long cap,unsigned long*needed){
    clear_error(); if(!h||!name||!value||!needed)return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex>g(s->mutex);
    auto* p=s->editor->index().paragraph_for_position(s->editor->cursor().position); if(!p)return IDOC_ERR_STATE;
    std::string result; const bool committed=s->editor->run_transaction([&](){ auto it=std::find_if(s->content.paragraphs.begin(),s->content.paragraphs.end(),[&](const auto&x){return x.paragraph_id==p->paragraph_id;}); if(it==s->content.paragraphs.end())return false; auto field_id="field-"+std::to_string(s->fields.fields.size()+1); idoc::model::Field f; f.field_id=field_id; f.type=idoc::model::FieldType::kCustom; f.custom_payload=idoc::model::CustomFieldPayload{std::string(name),std::string(value)}; f.cached_result=value; f.cached_at=s->now_iso8601(); s->fields.fields.push_back(f); idoc::model::Run r; r.run_id="run-field-"+std::to_string(s->fields.fields.size()); r.field_ref=idoc::model::FieldRef{field_id}; r.text=value; it->runs.push_back(std::move(r)); result=field_id; return true;}, idoc::model::DocumentChangeKind::kStructure, "field-custom-insert");
    if(!committed){set_error("custom field transaction failed");return IDOC_ERR_STATE;} s->runtime_layout_cache.clear(); return copy_to_buffer(result,b,cap,needed);
}

IDOC_CAPI int idoc_session_redo(IDocSession h) {
    clear_error();
    if (!h) return IDOC_ERR_ARG;
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    if (!s->editor) return IDOC_ERR_STATE;
    return s->editor->redo() ? IDOC_OK : IDOC_ERR_STATE;
}

#define IDOC_EDITOR_MOVE_API(name, method) \
IDOC_CAPI int name(IDocSession h, int extend_selection) { \
    clear_error(); \
    if (!h) return IDOC_ERR_ARG; \
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; \
    std::lock_guard<std::mutex> guard(s->mutex); \
    if (!s->editor) return IDOC_ERR_STATE; \
    return s->editor->method(extend_selection != 0) ? IDOC_OK : IDOC_ERR_STATE; \
}

IDOC_EDITOR_MOVE_API(idoc_session_move_left, move_left)
IDOC_EDITOR_MOVE_API(idoc_session_move_right, move_right)
IDOC_EDITOR_MOVE_API(idoc_session_move_word_left, move_word_left)
IDOC_EDITOR_MOVE_API(idoc_session_move_word_right, move_word_right)
IDOC_EDITOR_MOVE_API(idoc_session_move_home, move_home)
IDOC_EDITOR_MOVE_API(idoc_session_move_end, move_end)
IDOC_EDITOR_MOVE_API(idoc_session_move_document_start, move_document_start)
IDOC_EDITOR_MOVE_API(idoc_session_move_document_end, move_document_end)
#undef IDOC_EDITOR_MOVE_API

IDOC_CAPI int idoc_session_select_all(IDocSession h) {
    clear_error(); if (!h) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    if (!s->editor) return IDOC_ERR_STATE;
    s->editor->select_all();
    return IDOC_OK;
}

IDOC_CAPI int idoc_session_insert_newline(IDocSession h){clear_error();if(!h)return IDOC_ERR_ARG;auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;std::lock_guard<std::mutex>g(s->mutex);return s->editor&&s->editor->insert_newline()?IDOC_OK:IDOC_ERR_STATE;}
IDOC_CAPI int idoc_session_backspace(IDocSession h){clear_error();if(!h)return IDOC_ERR_ARG;auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;std::lock_guard<std::mutex>g(s->mutex);if(!s->editor)return IDOC_ERR_STATE;size_t a=0,b=0;s->selection_offsets(a,b);if(a==b&&a>0)--a;const std::string before=s->text();const bool ok=s->editor->run_transaction([&](){if(!s->editor->backspace())return false;if(s->track_changes){size_t end=std::min(b,idoc::editor::DocumentEditor::utf8_codepoint_length(before));if(end>a)s->record_revision(idoc::model::RevisionType::kDelete,a,idoc::editor::DocumentEditor::substr_codepoints(before,a,end-a));}return true;},idoc::model::DocumentChangeKind::kContent,"text-backspace");return ok?IDOC_OK:IDOC_ERR_STATE;}
IDOC_CAPI int idoc_session_delete_forward(IDocSession h){clear_error();if(!h)return IDOC_ERR_ARG;auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;std::lock_guard<std::mutex>g(s->mutex);if(!s->editor)return IDOC_ERR_STATE;size_t a=0,b=0;s->selection_offsets(a,b);const std::string before=s->text();const bool ok=s->editor->run_transaction([&](){if(!s->editor->delete_forward())return false;size_t total=idoc::editor::DocumentEditor::utf8_codepoint_length(before);size_t end=(b>a)?b:std::min(a+1,total);if(s->track_changes&&end>a)s->record_revision(idoc::model::RevisionType::kDelete,a,idoc::editor::DocumentEditor::substr_codepoints(before,a,end-a));return true;},idoc::model::DocumentChangeKind::kContent,"text-delete-forward");return ok?IDOC_OK:IDOC_ERR_STATE;}

IDOC_CAPI int idoc_session_begin_edit_group(IDocSession h,const char* change_id){clear_error();if(!h)return IDOC_ERR_ARG;auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;std::lock_guard<std::mutex>g(s->mutex);if(!s->editor)return IDOC_ERR_STATE;return s->editor->begin_edit_group(idoc::model::DocumentChangeKind::kContent,change_id&&change_id[0]?change_id:"edit-group")?IDOC_OK:IDOC_ERR_STATE;}
IDOC_CAPI int idoc_session_end_edit_group(IDocSession h){clear_error();if(!h)return IDOC_ERR_ARG;auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;std::lock_guard<std::mutex>g(s->mutex);if(!s->editor)return IDOC_ERR_STATE;return s->editor->end_edit_group()?IDOC_OK:IDOC_ERR_STATE;}
IDOC_CAPI int idoc_session_cancel_edit_group(IDocSession h){clear_error();if(!h)return IDOC_ERR_ARG;auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;std::lock_guard<std::mutex>g(s->mutex);if(!s->editor)return IDOC_ERR_STATE;return s->editor->cancel_edit_group()?IDOC_OK:IDOC_ERR_STATE;}

IDOC_CAPI int idoc_session_accept_revision(IDocSession h,const char*revision_id){clear_error();if(!h||!revision_id)return IDOC_ERR_ARG;auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;std::lock_guard<std::mutex>g(s->mutex);const bool ok=s->editor->run_transaction([&](){auto it=std::find_if(s->revision_log.revisions.begin(),s->revision_log.revisions.end(),[&](const auto&r){return r.revision_id==revision_id;});if(it==s->revision_log.revisions.end())return false;it->status=idoc::model::RevisionStatus::kAccepted;return true;},idoc::model::DocumentChangeKind::kRevisions,"revision-accept");return ok?IDOC_OK:IDOC_ERR_RANGE;}
IDOC_CAPI int idoc_session_reject_revision(IDocSession h,const char*revision_id){clear_error();if(!h||!revision_id)return IDOC_ERR_ARG;auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;std::lock_guard<std::mutex>g(s->mutex);const bool ok=s->editor->run_transaction([&](){auto it=std::find_if(s->revision_log.revisions.begin(),s->revision_log.revisions.end(),[&](const auto&r){return r.revision_id==revision_id;});if(it==s->revision_log.revisions.end())return false;it->status=idoc::model::RevisionStatus::kRejected;return true;},idoc::model::DocumentChangeKind::kRevisions,"revision-reject");return ok?IDOC_OK:IDOC_ERR_RANGE;}

IDOC_CAPI int idoc_session_get_selection(IDocSession h, unsigned long* start, unsigned long* end) {
    clear_error(); if (!h || !start || !end) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    size_t a=0,b=0; if (!s->cursor_to_offsets(a,b)) return IDOC_ERR_STATE;
    *start = static_cast<unsigned long>(a); *end = static_cast<unsigned long>(b); return IDOC_OK;
}


IDOC_CAPI int idoc_session_apply_paragraph_alignment(IDocSession h, int alignment) {
    clear_error();
    if (!h) { set_error("null session"); return IDOC_ERR_ARG; }
    if (alignment < 0 || alignment > 4) { set_error("alignment out of range"); return IDOC_ERR_ARG; }
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        idoc::model::ParagraphProperties patch;
        patch.alignment = static_cast<idoc::model::Alignment>(alignment);
        if (!s->editor->apply_paragraph_format(patch)) {
            set_error("apply_paragraph_format failed");
            return IDOC_ERR_STATE;
        }
        return IDOC_OK;
    } catch (...) {
        set_error("apply_paragraph_alignment failed");
        return IDOC_ERR_INTERNAL;
    }
}

IDOC_CAPI int idoc_session_ensure_builtin_styles(IDocSession h) {
    clear_error();
    if (!h) { set_error("null session"); return IDOC_ERR_ARG; }
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        // after/before in twips, colour 0 = automatic. Existing styles with these ids are left as they are.
        struct Builtin { const char* id; const char* name; float size; bool bold; bool italic; unsigned before; unsigned after; unsigned int color; };
        const Builtin builtins[] = {
            {"Normal", "Normal", 11.f, false, false, 0, 0, 0},
            {"Title", "Title", 28.f, true, false, 0, 240, 0},
            {"Subtitle", "Subtitle", 15.f, false, false, 0, 240, 0xFF595959u},
            {"Heading1", "Heading 1", 18.f, true, false, 360, 120, 0xFF2F5496u},
            {"Heading2", "Heading 2", 14.f, true, false, 240, 80, 0xFF2F5496u},
            {"Heading3", "Heading 3", 12.f, true, false, 200, 60, 0xFF1F3763u},
            {"Quote", "Quote", 11.f, false, true, 120, 120, 0xFF404040u},
        };
        for (const auto& b : builtins) {
            if (s->editor->find_style(b.id)) continue;
            idoc::model::StyleDefinition style;
            style.style_id = b.id;
            style.display_name = b.name;
            style.type = idoc::model::StyleType::kParagraph;
            style.quick_style = true;
            idoc::model::RunProperties run;
            run.size_pt = b.size;
            run.bold = b.bold;
            if (b.italic) run.italic = true;
            if (b.color) run.color = idoc::model::Color{static_cast<uint8_t>((b.color >> 16) & 255), static_cast<uint8_t>((b.color >> 8) & 255), static_cast<uint8_t>(b.color & 255), 255};
            style.run_props = run;
            style.based_on = std::string(b.id) == "Normal" ? std::optional<std::string>() : std::optional<std::string>("Normal");
            style.next_style = std::string("Normal");
            if (b.before || b.after) {
                idoc::model::ParagraphProperties para;
                idoc::model::Spacing sp; sp.before = b.before; sp.after = b.after;
                para.spacing = sp;
                if (std::string(b.id).rfind("Heading", 0) == 0 || std::string(b.id) == "Title") para.keep_with_next = true;
                style.paragraph_props = para;
            }
            if (!s->editor->create_or_replace_style(style)) {
                set_error("create builtin style failed");
                return IDOC_ERR_STATE;
            }
        }
        return IDOC_OK;
    } catch (...) {
        set_error("ensure_builtin_styles failed");
        return IDOC_ERR_INTERNAL;
    }
}

IDOC_CAPI int idoc_session_apply_paragraph_indent(IDocSession h,int left,int right,int first_line,int hanging){
    clear_error(); if(!h)return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex> guard(s->mutex); try {
        idoc::model::ParagraphProperties patch; idoc::model::Indent i; i.left=left;i.right=right;i.first_line=first_line;i.hanging=hanging; patch.indent=i;
        return s->editor&&s->editor->apply_paragraph_format(patch)?IDOC_OK:IDOC_ERR_STATE;
    } catch (...) { set_error("apply_paragraph_indent failed"); return IDOC_ERR_INTERNAL; }
}
IDOC_CAPI int idoc_session_adjust_paragraph_indent(IDocSession h,int delta){
    clear_error(); if(!h)return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex> guard(s->mutex); try {
        if(!s->editor)return IDOC_ERR_STATE;
        const auto resolved=s->editor->resolved_paragraph_format();
        if(!resolved)return IDOC_ERR_STATE;
        const int64_t next=static_cast<int64_t>(resolved->indent.left)+delta;
        const int clamped=static_cast<int>(std::max<int64_t>(0,next));
        idoc::model::ParagraphProperties patch; idoc::model::Indent i=resolved->indent; i.left=clamped; patch.indent=i;
        return s->editor->apply_paragraph_format(patch)?IDOC_OK:IDOC_ERR_STATE;
    } catch (...) { set_error("adjust_paragraph_indent failed"); return IDOC_ERR_INTERNAL; }
}
IDOC_CAPI int idoc_session_apply_paragraph_spacing(IDocSession h,unsigned int before,unsigned int after,int line,int line_rule){
    clear_error(); if(!h)return IDOC_ERR_ARG; if(line_rule<0||line_rule>5)return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex> guard(s->mutex); try {
        idoc::model::ParagraphProperties patch; idoc::model::Spacing sp; sp.before=before;sp.after=after;sp.line=line;sp.line_rule=static_cast<idoc::model::LineRule>(line_rule); patch.spacing=sp;
        return s->editor&&s->editor->apply_paragraph_format(patch)?IDOC_OK:IDOC_ERR_STATE;
    } catch (...) { set_error("apply_paragraph_spacing failed"); return IDOC_ERR_INTERNAL; }
}
IDOC_CAPI int idoc_session_apply_list(IDocSession h,int ordered,int level){
    clear_error(); if(!h)return IDOC_ERR_ARG; if(level<0||level>=static_cast<int>(idoc::model::kNumberingLevelCount))return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex> guard(s->mutex); try {
        const std::string prefix=ordered?"idoc-numbered":"idoc-bulleted"; const std::string aid=prefix+"-abstract"; const std::string iid=prefix+"-instance";
        idoc::model::AbstractNum a; a.abstract_num_id=aid; for(int i=0;i<static_cast<int>(idoc::model::kNumberingLevelCount);++i){auto& l=a.levels[i];l.level=i;l.format=ordered?idoc::model::NumberFormat::kDecimal:idoc::model::NumberFormat::kBullet;l.text_pattern=ordered?"%1.":"•";l.start_at=1;l.indent.left=720*(i+1);l.indent.hanging=360;}
        if(!s->editor->create_or_replace_numbering(a))return IDOC_ERR_STATE; idoc::model::NumberingInstance n; n.instance_id=iid;n.abstract_num_id=aid; if(!s->editor->create_or_replace_numbering_instance(n))return IDOC_ERR_STATE;
        return s->editor->apply_list(iid,level)?IDOC_OK:IDOC_ERR_STATE;
    } catch (...) { set_error("apply_list failed"); return IDOC_ERR_INTERNAL; }
}
IDOC_CAPI int idoc_session_clear_list(IDocSession h){
    clear_error(); if(!h)return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex> guard(s->mutex); try{return s->editor&&s->editor->clear_list()?IDOC_OK:IDOC_ERR_STATE;}catch(...){set_error("clear_list failed");return IDOC_ERR_INTERNAL;}
}

IDOC_CAPI int idoc_session_apply_paragraph_style(IDocSession h, const char* style_id) {
    clear_error();
    if (!h || !style_id || !style_id[0]) { set_error("style id required"); return IDOC_ERR_ARG; }
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        if (!s->editor->find_style(style_id)) {
            set_error("unknown style");
            return IDOC_ERR_STATE;
        }
        if (!s->editor->set_paragraph_style(style_id)) {
            set_error("set_paragraph_style failed");
            return IDOC_ERR_STATE;
        }
        return IDOC_OK;
    } catch (...) {
        set_error("apply_paragraph_style failed");
        return IDOC_ERR_INTERNAL;
    }
}

IDOC_CAPI int idoc_session_validate(IDocSession h) {
    clear_error();
    if (!h) return IDOC_ERR_ARG;
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        return s->validate_model() ? IDOC_OK : IDOC_ERR_STATE;
    } catch (const std::exception& e) {
        set_error(e.what());
        return IDOC_ERR_INTERNAL;
    } catch (...) {
        set_error("document validation failed");
        return IDOC_ERR_INTERNAL;
    }
}

IDOC_CAPI unsigned long idoc_session_paragraph_count(IDocSession h) {
    if (!h) return 0;
    auto s = pin_session(h); if (!s) return 0;
    std::lock_guard<std::mutex> guard(s->mutex);
    return static_cast<unsigned long>(s->content.paragraphs.size());
}

IDOC_CAPI unsigned long idoc_session_undo_count(IDocSession h) {
    if (!h) return 0;
    auto s = pin_session(h); if (!s) return 0;
    std::lock_guard<std::mutex> guard(s->mutex);
    return s->editor ? static_cast<unsigned long>(s->editor->undo_count()) : 0;
}

IDOC_CAPI unsigned long idoc_session_redo_count(IDocSession h) {
    if (!h) return 0;
    auto s = pin_session(h); if (!s) return 0;
    std::lock_guard<std::mutex> guard(s->mutex);
    return s->editor ? static_cast<unsigned long>(s->editor->redo_count()) : 0;
}


IDOC_CAPI int idoc_session_needs_save(IDocSession h) {
    clear_error(); if (!h) return IDOC_ERR_ARG;
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex> guard(s->mutex);
    return s->state.needs_save() ? 1 : 0;
}

IDOC_CAPI int idoc_session_autosave_journal(IDocSession h, const wchar_t* p) {
    clear_error(); if (!h || !p) return IDOC_ERR_ARG;
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex> guard(s->mutex);
    try { return s->autosave_journal(p) ? IDOC_OK : IDOC_ERR_IO; }
    catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_IO; }
    catch (...) { set_error("autosave journal failed"); return IDOC_ERR_IO; }
}

IDOC_CAPI int idoc_session_has_recovery(IDocSession h, const wchar_t* p) {
    clear_error(); if (!h || !p) return IDOC_ERR_ARG;
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex> guard(s->mutex);
    try { return s->has_recovery(p) ? 1 : 0; }
    catch (...) { return 0; }
}

IDOC_CAPI int idoc_session_recover_journal(IDocSession h, const wchar_t* p) {
    clear_error(); if (!h || !p) return IDOC_ERR_ARG;
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex> guard(s->mutex);
    try { return s->recover_journal(p) ? IDOC_OK : IDOC_ERR_IO; }
    catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_IO; }
    catch (...) { set_error("recovery failed"); return IDOC_ERR_IO; }
}

IDOC_CAPI int idoc_session_clear_recovery(IDocSession h, const wchar_t* p) {
    clear_error(); if (!h || !p) return IDOC_ERR_ARG;
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex> guard(s->mutex);
#ifdef _WIN32
    try { idoc::recovery::RecoveryJournal::clear(idoc::recovery::RecoveryJournal::path_for(std::filesystem::path(p))); return IDOC_OK; }
    catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_IO; }
#else
    (void)s; return IDOC_OK;
#endif
}

IDOC_CAPI int idoc_session_set_page_setup(IDocSession h, int orientation, int top, int right, int bottom, int left,
                                               unsigned int gutter, unsigned int columns, unsigned int column_spacing,
                                               int mirror_margins, int different_first_page, int different_odd_even,
                                               unsigned int width_twips, unsigned int height_twips) {
    clear_error(); if (!h) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex> g(s->mutex);
    return s->mutate("set page setup", [&](){
        if (s->sections.sections.empty() || columns < 1 || columns > 32 || width_twips < 100 || height_twips < 100) return false;
        auto& ps=s->sections.sections.front().page_setup;
        ps.orientation = orientation ? idoc::model::Orientation::kLandscape : idoc::model::Orientation::kPortrait;
        ps.margins.top=top; ps.margins.right=right; ps.margins.bottom=bottom; ps.margins.left=left; ps.margins.gutter=gutter;
        ps.columns.count=columns; ps.columns.spacing=column_spacing; ps.columns.equal_width=true;
        ps.mirror_margins=mirror_margins!=0; ps.different_first_page=different_first_page!=0; ps.different_odd_even=different_odd_even!=0;
        ps.page_size={width_twips,height_twips};
        return true;
    });
}

IDOC_CAPI int idoc_session_set_vertical_alignment(IDocSession h, int alignment) {
    clear_error(); if (!h) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex> g(s->mutex);
    return s->mutate("set vertical alignment", [&](){
        if (s->sections.sections.empty() || alignment < 0 || alignment > 2) return false;
        s->sections.sections.front().page_setup.vertical_alignment=static_cast<idoc::model::VerticalAlignment>(alignment); return true;
    });
}

IDOC_CAPI int idoc_session_set_page_number_restart(IDocSession h, int restart, unsigned int start_at) {
    clear_error(); if (!h) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex> g(s->mutex);
    return s->mutate("set page number restart", [&](){
        if (s->sections.sections.empty()) return false;
        if (!restart) { s->sections.sections.front().page_number_restart.reset(); return true; }
        s->sections.sections.front().page_number_restart=idoc::model::NumberingRestart{true, start_at ? std::optional<uint32_t>(start_at) : std::optional<uint32_t>(1)}; return true;
    });
}

IDOC_CAPI int idoc_session_export_pdf(IDocSession h, const wchar_t* path) {
    clear_error(); if (!h || !path) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex> g(s->mutex);
    try {
        auto published=s->published_layout; if (!published) { auto built=std::make_shared<const idoc::layout::DocumentLayoutResult>(s->build_layout()); s->published_layout=built; s->published_layout_generation=s->state.edit_generation(); published=built; }
        idoc::render::DisplayListBuilder builder; auto list=builder.build(*published,s->published_layout_generation,s->bookmarks_hyperlinks); std::vector<uint8_t> out;
        idoc::publishing::PdfOptions options; options.title=s->metadata.title.value_or("iDoc Document"); options.author=s->metadata.author.value_or("iDoc");
        const idoc::publishing::ResourceProvider provider = [s](const std::string& id, std::vector<uint8_t>& bytes, std::string& mime) -> bool { auto it=std::find_if(s->resources.entries.begin(),s->resources.entries.end(),[&](const auto& e){return e.resource_id==id;}); if(it==s->resources.entries.end()) return false; if(it->blob_offset>s->resource_area.size()||it->blob_length>s->resource_area.size()-it->blob_offset) return false; bytes.assign(s->resource_area.begin()+static_cast<std::ptrdiff_t>(it->blob_offset),s->resource_area.begin()+static_cast<std::ptrdiff_t>(it->blob_offset+it->blob_length)); mime=it->mime_type; return true; };
        const auto status=idoc::publishing::PdfWriter::write(list,options,out,provider); if (!status) { set_error(status.message.c_str()); return IDOC_ERR_STATE; }
        std::string error; if (!write_binary_file(std::filesystem::path(path),out,&error)) { set_error(error.c_str()); return IDOC_ERR_IO; } return IDOC_OK;
    } catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
}

IDOC_CAPI int idoc_session_export_docx(IDocSession h, const wchar_t* path) {
    clear_error(); if (!h || !path) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG; std::lock_guard<std::mutex> g(s->mutex);
    try {
        idoc::ooxml::DocxPackage pkg; idoc::ooxml::DocxExportInput input; input.content=&s->content; input.tables=&s->tables; input.sections=&s->sections; input.metadata=&s->metadata; input.numbering=&s->numbering; input.styles=&s->styles; input.comments=&s->comments; input.notes=&s->notes; input.links=&s->bookmarks_hyperlinks; input.revisions=&s->revision_log; input.fields=&s->fields; input.theme=&s->theme; input.resources=&s->resources; input.resource_bytes=[s](const std::string& id, std::vector<uint8_t>& bytes)->bool { try { const auto raw=s->resource_bytes(id); bytes.assign(raw.begin(), raw.end()); return true; } catch (...) { return false; } };
        const auto status=idoc::ooxml::DocxMapper::export_package(input,pkg); if (!status) { set_error(status.message.c_str()); return IDOC_ERR_STATE; }
        std::vector<uint8_t> out; const auto zip=idoc::ooxml::DocxPackageCodec::write(pkg,out); if (!zip) { set_error(zip.message.c_str()); return IDOC_ERR_STATE; }
        std::string error; if (!write_binary_file(std::filesystem::path(path),out,&error)) { set_error(error.c_str()); return IDOC_ERR_IO; } return IDOC_OK;
    } catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
}

IDOC_CAPI int idoc_session_save_docx(IDocSession h, const wchar_t* path) {
    clear_error(); if (!h || !path) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    uint64_t generation = 0;
    { std::lock_guard<std::mutex> g(s->mutex); generation = s->state.begin_save(); }
    const int status = idoc_session_export_docx(h, path);   // takes the session lock itself
    if (status != IDOC_OK) return status;
    std::lock_guard<std::mutex> g(s->mutex);
    s->state.mark_saved_at(generation);   // edits made while exporting keep the document dirty
#ifdef _WIN32
    try { idoc::recovery::RecoveryJournal::clear(idoc::recovery::RecoveryJournal::path_for(std::filesystem::path(path))); } catch (...) {}
#endif
    return IDOC_OK;
}

IDOC_CAPI int idoc_session_print(IDocSession h, const char* printer_name_utf8, unsigned long first_page, unsigned long last_page, int copies, int collate, int duplex, float scale, int fit_to_page, int selection_only, int landscape) {
    clear_error();
    if (!h) return IDOC_ERR_ARG;
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> g(s->mutex);
    try {
        auto published=s->published_layout;
        if (!published) { auto built=std::make_shared<const idoc::layout::DocumentLayoutResult>(s->build_layout()); s->published_layout=built; s->published_layout_generation=s->state.edit_generation(); published=built; }
        idoc::render::DisplayListBuilder builder;
        auto list=builder.build(*published,s->published_layout_generation);
        idoc::publishing::PrintSettings settings;
        settings.printer_name = printer_name_utf8 ? printer_name_utf8 : "";
        settings.first_page = first_page ? first_page : 1;
        settings.last_page = last_page;
        settings.copies = copies > 0 ? copies : 1;
        settings.collate = collate != 0;
        settings.duplex = duplex == 1 ? idoc::publishing::PrintDuplex::kLongEdge : (duplex == 2 ? idoc::publishing::PrintDuplex::kShortEdge : idoc::publishing::PrintDuplex::kSimplex);
        settings.scale = scale > 0 ? scale : 1.0f;
        settings.fit_to_page = fit_to_page != 0;
        settings.selection_only = selection_only != 0;
        if (!s->sections.sections.empty()) {
            const auto& ps = s->sections.sections.front().page_setup;
            settings.landscape = ps.orientation == idoc::model::Orientation::kLandscape;
            settings.paper_width_twips = static_cast<int32_t>(ps.page_size.width);
            settings.paper_height_twips = static_cast<int32_t>(ps.page_size.height);
        } else {
            settings.landscape = landscape != 0;
        }
        idoc::publishing::PrintJob job; std::string error;
        if (!idoc::publishing::PrintPlanner::build_job(list, settings, job, &error)) { set_error(error.c_str()); return IDOC_ERR_STATE; }
        if (!idoc::publishing::PrintExecutor::print(job, &error)) { set_error(error.c_str()); return IDOC_ERR_IO; }
        return IDOC_OK;
    } catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
}

// ---- Length-prefixed entry points -----------------------------------------
// These take an explicit byte (or wide-character) count instead of relying on a
// NUL terminator. They validate the argument, then delegate to the established
// implementation, so valid input behaves exactly as the NUL-terminated variant.

#define IDOC_ARG_OR_FAIL(expr, what)                                       \
    do { const int rc_ = (expr); if (rc_ != IDOC_OK) { set_error(what); return rc_; } } while (0)

IDOC_CAPI int idoc_session_set_text_n(IDocSession h, const char* utf8, size_t length) {
    clear_error();
    std::string text;
    IDOC_ARG_OR_FAIL(copy_utf8_arg(utf8, length, IDOC_MAX_TEXT_BYTES, text), "set_text: invalid argument");
    return idoc_session_set_text(h, text.c_str());
}

IDOC_CAPI int idoc_session_insert_text_n(IDocSession h, const char* utf8, size_t length) {
    clear_error();
    std::string text;
    IDOC_ARG_OR_FAIL(copy_utf8_arg(utf8, length, IDOC_MAX_TEXT_BYTES, text), "insert_text: invalid argument");
    return idoc_session_insert_text(h, text.c_str());
}

IDOC_CAPI int idoc_session_open_n(IDocSession h, const wchar_t* path, size_t path_chars) {
    clear_error();
    std::wstring p;
    IDOC_ARG_OR_FAIL(copy_wide_arg(path, path_chars, p), "open: invalid path argument");
    return idoc_session_open(h, p.c_str());
}

IDOC_CAPI int idoc_session_open_docx_n(IDocSession h, const wchar_t* path, size_t path_chars) {
    clear_error();
    std::wstring p;
    IDOC_ARG_OR_FAIL(copy_wide_arg(path, path_chars, p), "open_docx: invalid path argument");
    return idoc_session_open_docx(h, p.c_str());
}

IDOC_CAPI int idoc_session_save_n(IDocSession h, const wchar_t* path, size_t path_chars) {
    clear_error();
    std::wstring p;
    IDOC_ARG_OR_FAIL(copy_wide_arg(path, path_chars, p), "save: invalid path argument");
    return idoc_session_save(h, p.c_str());
}

IDOC_CAPI int idoc_session_export_pdf_n(IDocSession h, const wchar_t* path, size_t path_chars) {
    clear_error();
    std::wstring p;
    IDOC_ARG_OR_FAIL(copy_wide_arg(path, path_chars, p), "export_pdf: invalid path argument");
    return idoc_session_export_pdf(h, p.c_str());
}

IDOC_CAPI int idoc_session_export_docx_n(IDocSession h, const wchar_t* path, size_t path_chars) {
    clear_error();
    std::wstring p;
    IDOC_ARG_OR_FAIL(copy_wide_arg(path, path_chars, p), "export_docx: invalid path argument");
    return idoc_session_export_docx(h, p.c_str());
}

IDOC_CAPI int idoc_session_create_hyperlink_n(IDocSession h, const char* target, size_t target_len,
                                              const char* tooltip, size_t tooltip_len,
                                              char* id_buffer, unsigned long id_capacity, unsigned long* id_needed) {
    clear_error();
    std::string t, tip;
    IDOC_ARG_OR_FAIL(copy_utf8_arg(target, target_len, IDOC_MAX_LABEL_BYTES, t), "create_hyperlink: invalid target");
    IDOC_ARG_OR_FAIL(copy_utf8_arg(tooltip, tooltip_len, IDOC_MAX_TEXT_BYTES, tip), "create_hyperlink: invalid tooltip");
    return idoc_session_create_hyperlink(h, t.c_str(), tip.c_str(), id_buffer, id_capacity, id_needed);
}

IDOC_CAPI int idoc_session_create_comment_n(IDocSession h, const char* author, size_t author_len,
                                            const char* text, size_t text_len,
                                            char* id_buffer, unsigned long id_capacity, unsigned long* id_needed) {
    clear_error();
    std::string a, t;
    IDOC_ARG_OR_FAIL(copy_utf8_arg(author, author_len, IDOC_MAX_LABEL_BYTES, a), "create_comment: invalid author");
    IDOC_ARG_OR_FAIL(copy_utf8_arg(text, text_len, IDOC_MAX_TEXT_BYTES, t), "create_comment: invalid text");
    return idoc_session_create_comment(h, a.c_str(), t.c_str(), id_buffer, id_capacity, id_needed);
}

IDOC_CAPI int idoc_session_insert_note_n(IDocSession h, int endnote, const char* text, size_t text_len,
                                         char* id_buffer, unsigned long id_capacity, unsigned long* id_needed) {
    clear_error();
    std::string t;
    IDOC_ARG_OR_FAIL(copy_utf8_arg(text, text_len, IDOC_MAX_TEXT_BYTES, t), "insert_note: invalid text");
    return idoc_session_insert_note(h, endnote, t.c_str(), id_buffer, id_capacity, id_needed);
}

IDOC_CAPI int idoc_session_insert_custom_field_n(IDocSession h, const char* name, size_t name_len,
                                                 const char* value, size_t value_len,
                                                 char* id_buffer, unsigned long id_capacity, unsigned long* id_needed) {
    clear_error();
    std::string n, v;
    IDOC_ARG_OR_FAIL(copy_utf8_arg(name, name_len, IDOC_MAX_LABEL_BYTES, n), "insert_custom_field: invalid name");
    IDOC_ARG_OR_FAIL(copy_utf8_arg(value, value_len, IDOC_MAX_TEXT_BYTES, v), "insert_custom_field: invalid value");
    return idoc_session_insert_custom_field(h, n.c_str(), v.c_str(), id_buffer, id_capacity, id_needed);
}


// ============================================================================================
// iWord shell support (additive: no existing export changes behaviour).
//   - apply_run_format_ex: the run properties apply_format cannot reach (strike, super/subscript,
//     caps, underline style, colour, highlight, character spacing)
//   - clear_run_formatting: removes direct character formatting from the selection
//   - get_selection_format_json: the formatting the ribbon shows for the selection or caret
//   - get_page_setup_json / list_styles_json: current page setup and the style gallery
//   - apply_paragraph_flags: keep-with-next, keep-lines-together, page-break-before, widow control
// ============================================================================================
namespace {
std::string iword_argb_hex(const idoc::model::Color& c) {
    char buf[16]; std::snprintf(buf, sizeof buf, "%u", (static_cast<unsigned>(c.a) << 24) | (static_cast<unsigned>(c.r) << 16) | (static_cast<unsigned>(c.g) << 8) | c.b);
    return buf;
}
idoc::model::Color iword_color_from_argb(unsigned int argb) {
    return idoc::model::Color{static_cast<uint8_t>((argb >> 16) & 255), static_cast<uint8_t>((argb >> 8) & 255), static_cast<uint8_t>(argb & 255), static_cast<uint8_t>(argb >> 24)};
}
std::string iword_num(double v) { char buf[48]; std::snprintf(buf, sizeof buf, "%.2f", v); return buf; }
std::string iword_json_escape(const std::string& s) {
    std::string o; o.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"': o += "\\\""; break; case '\\': o += "\\\\"; break; case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break; case '\t': o += "\\t"; break;
            default: if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); o += b; } else o += static_cast<char>(c);
        }
    }
    return o;
}
} // namespace

IDOC_CAPI int idoc_session_apply_run_format_ex(IDocSession h, unsigned int mask, int strike, int vertical_align, int all_caps,
                                               int small_caps, int underline_style, unsigned int color_argb,
                                               unsigned int highlight_argb, float character_spacing_pt) {
    clear_error(); if (!h) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        if (!s->editor) { set_error("editor unavailable"); return IDOC_ERR_STATE; }
        if (mask == 0) return IDOC_OK;
        idoc::model::RunProperties p;
        if (mask & IDOC_RUNFMT_STRIKE) p.strikethrough = strike != 0;
        if (mask & IDOC_RUNFMT_VERTICAL_ALIGN) {
            if (vertical_align < 0 || vertical_align > 2) { set_error("vertical_align must be 0, 1 or 2"); return IDOC_ERR_ARG; }
            p.vertical_align = static_cast<idoc::model::TextVerticalAlign>(vertical_align);
        }
        if (mask & IDOC_RUNFMT_ALL_CAPS) p.all_caps = all_caps != 0;
        if (mask & IDOC_RUNFMT_SMALL_CAPS) p.small_caps = small_caps != 0;
        if (mask & IDOC_RUNFMT_UNDERLINE) {
            if (underline_style < 0 || underline_style > 255) { set_error("underline style out of range"); return IDOC_ERR_ARG; }
            p.underline = static_cast<uint8_t>(underline_style);
        }
        // Colour alpha 0 means "Automatic": stored as opaque black, the resolver's default text colour.
        if (mask & IDOC_RUNFMT_COLOR) { auto c = iword_color_from_argb(color_argb); if (c.a == 0) c = idoc::model::Color{0, 0, 0, 255}; p.color = c; }
        // Highlight alpha 0 means "No colour": renderers, PDF and print skip a transparent highlight.
        if (mask & IDOC_RUNFMT_HIGHLIGHT) p.highlight = iword_color_from_argb(highlight_argb);
        if (mask & IDOC_RUNFMT_CHAR_SPACING) {
            if (!(character_spacing_pt > -50.f && character_spacing_pt < 200.f)) { set_error("character spacing out of range"); return IDOC_ERR_ARG; }
            p.character_spacing_pt = character_spacing_pt;
        }
        if (!s->editor->apply_run_format(p)) { set_error("apply_run_format_ex failed"); return IDOC_ERR_STATE; }
        s->runtime_layout_cache.clear();
        return IDOC_OK;
    } catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
    catch (...) { set_error("apply_run_format_ex failed"); return IDOC_ERR_INTERNAL; }
}

IDOC_CAPI int idoc_session_clear_run_formatting(IDocSession h) {
    clear_error(); if (!h) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        if (!s->editor) { set_error("editor unavailable"); return IDOC_ERR_STATE; }
        s->editor->clear_pending_run_format();
        size_t a = 0, b = 0; s->selection_offsets(a, b);
        if (b > a && !s->editor->clear_direct_run_format()) { set_error("clear_direct_run_format failed"); return IDOC_ERR_STATE; }
        s->runtime_layout_cache.clear();
        return IDOC_OK;
    } catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
    catch (...) { set_error("clear_run_formatting failed"); return IDOC_ERR_INTERNAL; }
}

IDOC_CAPI int idoc_session_get_selection_format_json(IDocSession h, char* buffer, unsigned long capacity, unsigned long* needed) {
    clear_error(); if (!h || !needed) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        if (!s->editor) { set_error("editor unavailable"); return IDOC_ERR_STATE; }
        using idoc::editor::DocumentEditor;
        size_t sel_a = 0, sel_b = 0; s->selection_offsets(sel_a, sel_b);
        idoc::resolve::StyleResolver resolver(s->styles);

        // Character formatting: every run the selection touches must agree for a toggle to show "on";
        // font and size are reported only when they are the same throughout (Word's blank box otherwise).
        bool any = false, bold = true, italic = true, strike = true, caps = true, small = true, sup = true, sub = true;
        uint8_t underline = 0; bool underline_all = true;
        std::string font; bool font_mixed = false; float size = 0; bool size_mixed = false;
        idoc::model::Color color{0, 0, 0, 255}, highlight{0, 0, 0, 0}; bool color_mixed = false, highlight_mixed = false;
        auto take = [&](const idoc::resolve::ResolvedRunFormat& f) {
            const bool first = !any; any = true;
            bold &= f.bold; italic &= f.italic; strike &= f.strikethrough; caps &= f.all_caps; small &= f.small_caps;
            sup &= f.vertical_align == idoc::model::TextVerticalAlign::kSuperscript;
            sub &= f.vertical_align == idoc::model::TextVerticalAlign::kSubscript;
            if (first) { underline = f.underline; font = f.font.family; size = f.size_pt; color = f.color; highlight = f.highlight; }
            else {
                if (f.underline == 0 || underline == 0) underline_all = underline_all && f.underline != 0 && underline != 0;
                if (f.font.family != font) font_mixed = true;
                if (std::fabs(f.size_pt - size) > 0.01f) size_mixed = true;
                if (!(f.color == color)) color_mixed = true;
                if (!(f.highlight == highlight)) highlight_mixed = true;
            }
        };
        if (sel_b > sel_a) {
            size_t total = 0;
            for (size_t pi = 0; pi < s->content.paragraphs.size(); ++pi) {
                const auto& para = s->content.paragraphs[pi];
                for (const auto& run : para.runs) {
                    const size_t len = DocumentEditor::utf8_codepoint_length(run.text);
                    const size_t r0 = total, r1 = total + len;
                    if (len > 0 && r0 < sel_b && r1 > sel_a) take(resolver.resolve_run(para, run));
                    total = r1;
                }
                if (pi + 1 < s->content.paragraphs.size()) ++total;
                if (total > sel_b) break;
            }
        }
        if (!any) {
            auto f = s->editor->resolved_run_format();
            idoc::resolve::ResolvedRunFormat r = f ? *f : idoc::resolve::ResolvedRunFormat{};
            if (const auto& pending = s->editor->pending_run_format()) {   // formatting chosen at the caret, applied to the next typing
                const auto& p = *pending;
                if (p.bold) r.bold = *p.bold;
                if (p.italic) r.italic = *p.italic;
                if (p.underline) r.underline = *p.underline;
                if (p.strikethrough) r.strikethrough = *p.strikethrough;
                if (p.vertical_align) r.vertical_align = *p.vertical_align;
                if (p.all_caps) r.all_caps = *p.all_caps;
                if (p.small_caps) r.small_caps = *p.small_caps;
                if (p.size_pt) r.size_pt = *p.size_pt;
                if (p.font) r.font = *p.font;
                if (p.color) r.color = *p.color;
                if (p.highlight) r.highlight = *p.highlight;
            }
            take(r);
        }
        if (!underline_all) underline = 0;

        // Paragraph formatting at the caret (the selection's end, as Word shows it).
        const auto& cursor = s->editor->cursor();
        const auto* para = s->editor->index().paragraph_for_position(cursor.position);
        idoc::resolve::ResolvedParagraphFormat pf = para ? resolver.resolve_paragraph(*para) : idoc::resolve::ResolvedParagraphFormat{};
        std::string style = para && para->style_id ? *para->style_id : std::string("Normal");
        std::string list = "none"; int list_level = 0;
        if (para && para->list_ref) {
            list_level = para->list_ref->level;
            list = "number";
            const auto& iid = para->list_ref->instance_id;
            auto inst = std::find_if(s->numbering.instances.begin(), s->numbering.instances.end(), [&](const auto& n) { return n.instance_id == iid; });
            if (inst != s->numbering.instances.end()) {
                auto abstract_it = std::find_if(s->numbering.abstract_nums.begin(), s->numbering.abstract_nums.end(), [&](const auto& a) { return a.abstract_num_id == inst->abstract_num_id; });
                if (abstract_it != s->numbering.abstract_nums.end() && list_level >= 0 && list_level < static_cast<int>(idoc::model::kNumberingLevelCount)
                    && abstract_it->levels[static_cast<size_t>(list_level)].format == idoc::model::NumberFormat::kBullet) list = "bullet";
            } else if (iid.find("bullet") != std::string::npos) list = "bullet";
        }
        auto b2s = [](bool v) { return v ? "true" : "false"; };
        std::string o = "{";
        o += "\"selectionStart\":" + std::to_string(sel_a) + ",\"selectionEnd\":" + std::to_string(sel_b);
        o += std::string(",\"bold\":") + b2s(bold) + ",\"italic\":" + b2s(italic) + ",\"underline\":" + std::to_string(underline);
        o += std::string(",\"strike\":") + b2s(strike) + ",\"superscript\":" + b2s(sup) + ",\"subscript\":" + b2s(sub);
        o += std::string(",\"allCaps\":") + b2s(caps) + ",\"smallCaps\":" + b2s(small);
        o += ",\"font\":\"" + (font_mixed ? std::string() : iword_json_escape(font)) + "\",\"size\":" + (size_mixed ? std::string("0") : iword_num(size));
        o += ",\"color\":" + (color_mixed ? std::string("0") : iword_argb_hex(color)) + ",\"highlight\":" + (highlight_mixed ? std::string("0") : iword_argb_hex(highlight));
        o += ",\"alignment\":" + std::to_string(static_cast<int>(pf.alignment));
        o += ",\"indentLeft\":" + std::to_string(pf.indent.left) + ",\"indentRight\":" + std::to_string(pf.indent.right);
        o += ",\"firstLine\":" + std::to_string(pf.indent.first_line) + ",\"hanging\":" + std::to_string(pf.indent.hanging);
        o += ",\"spaceBefore\":" + std::to_string(pf.spacing.before) + ",\"spaceAfter\":" + std::to_string(pf.spacing.after);
        o += ",\"line\":" + std::to_string(pf.spacing.line) + ",\"lineRule\":" + std::to_string(static_cast<int>(pf.spacing.line_rule));
        o += std::string(",\"keepWithNext\":") + b2s(pf.keep_with_next) + ",\"keepLines\":" + b2s(pf.keep_lines_together) + ",\"pageBreakBefore\":" + b2s(pf.page_break_before);
        o += std::string(",\"widowControl\":") + b2s(pf.widow_lines > 1 || pf.orphan_lines > 1);
        o += ",\"style\":\"" + iword_json_escape(style) + "\",\"list\":\"" + list + "\",\"listLevel\":" + std::to_string(list_level);
        o += std::string(",\"trackChanges\":") + b2s(s->track_changes);
        o += ",\"paragraphId\":\"" + iword_json_escape(para ? para->paragraph_id : std::string()) + "\"";
        // The table cell holding the caret paragraph, so the Table tab knows what to act on.
        if (para) {
            bool found = false;
            for (const auto& t : s->tables.tables) {
                for (size_t ri = 0; ri < t.rows.size() && !found; ++ri)
                    for (size_t ci = 0; ci < t.rows[ri].cells.size() && !found; ++ci)
                        for (const auto& ref : t.rows[ri].cells[ci].content)
                            if (ref.type == idoc::model::ContentType::kParagraph && ref.content_id == para->paragraph_id) {
                                size_t cols = 0; for (const auto& r : t.rows) cols = std::max(cols, r.cells.size());
                                o += ",\"tableId\":\"" + iword_json_escape(t.table_id) + "\",\"tableRow\":" + std::to_string(ri) + ",\"tableColumn\":" + std::to_string(ci);
                                o += ",\"tableRows\":" + std::to_string(t.rows.size()) + ",\"tableColumns\":" + std::to_string(cols);
                                o += std::string(",\"headerRow\":") + b2s(!t.rows.empty() && t.rows.front().is_header_row);
                                found = true; break;
                            }
                if (found) break;
            }
        }
        o += "}";
        return copy_to_buffer(o, buffer, capacity, needed);
    } catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
    catch (...) { set_error("get_selection_format_json failed"); return IDOC_ERR_INTERNAL; }
}

IDOC_CAPI int idoc_session_get_page_setup_json(IDocSession h, char* buffer, unsigned long capacity, unsigned long* needed) {
    clear_error(); if (!h || !needed) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        if (s->sections.sections.empty()) { set_error("document has no section"); return IDOC_ERR_STATE; }
        const auto& ps = s->sections.sections.front().page_setup;
        auto b2s = [](bool v) { return v ? "true" : "false"; };
        std::string o = "{";
        // A zero size means "not set": the paginator uses US Letter then, so report what is actually laid out.
        const unsigned page_w = ps.page_size.width ? ps.page_size.width : 12240u, page_h = ps.page_size.height ? ps.page_size.height : 15840u;
        o += "\"width\":" + std::to_string(page_w) + ",\"height\":" + std::to_string(page_h);
        o += std::string(",\"landscape\":") + b2s(ps.orientation == idoc::model::Orientation::kLandscape);
        o += ",\"top\":" + std::to_string(ps.margins.top) + ",\"bottom\":" + std::to_string(ps.margins.bottom);
        o += ",\"left\":" + std::to_string(ps.margins.left) + ",\"right\":" + std::to_string(ps.margins.right) + ",\"gutter\":" + std::to_string(ps.margins.gutter);
        o += ",\"columns\":" + std::to_string(ps.columns.count) + ",\"columnSpacing\":" + std::to_string(ps.columns.spacing);
        o += std::string(",\"columnRule\":") + b2s(ps.columns.rule_line);
        o += std::string(",\"mirrorMargins\":") + b2s(ps.mirror_margins) + ",\"differentFirstPage\":" + b2s(ps.different_first_page) + ",\"differentOddEven\":" + b2s(ps.different_odd_even);
        o += ",\"verticalAlignment\":" + std::to_string(static_cast<int>(ps.vertical_alignment));
        o += ",\"sections\":" + std::to_string(s->sections.sections.size());
        o += "}";
        return copy_to_buffer(o, buffer, capacity, needed);
    } catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
    catch (...) { set_error("get_page_setup_json failed"); return IDOC_ERR_INTERNAL; }
}

IDOC_CAPI int idoc_session_list_styles_json(IDocSession h, char* buffer, unsigned long capacity, unsigned long* needed) {
    clear_error(); if (!h || !needed) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        std::string o = "[";
        bool first = true;
        for (const auto& st : s->styles.definitions) {
            if (st.type != idoc::model::StyleType::kParagraph && st.type != idoc::model::StyleType::kCharacter) continue;
            if (!first) o += ",";
            first = false;
            o += "{\"id\":\"" + iword_json_escape(st.style_id) + "\",\"name\":\"" + iword_json_escape(st.display_name.empty() ? st.style_id : st.display_name) + "\"";
            o += std::string(",\"character\":") + (st.type == idoc::model::StyleType::kCharacter ? "true" : "false");
            o += std::string(",\"quick\":") + (st.quick_style ? "true" : "false") + "}";
        }
        o += "]";
        return copy_to_buffer(o, buffer, capacity, needed);
    } catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
    catch (...) { set_error("list_styles_json failed"); return IDOC_ERR_INTERNAL; }
}

IDOC_CAPI int idoc_session_apply_paragraph_flags(IDocSession h, unsigned int mask, int keep_with_next, int keep_lines_together,
                                                 int page_break_before, int widow_control) {
    clear_error(); if (!h) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        if (!s->editor) { set_error("editor unavailable"); return IDOC_ERR_STATE; }
        if (mask == 0) return IDOC_OK;
        idoc::model::ParagraphProperties patch;
        if (mask & IDOC_PARAFLAG_KEEP_WITH_NEXT) patch.keep_with_next = keep_with_next != 0;
        if (mask & IDOC_PARAFLAG_KEEP_LINES) patch.keep_lines_together = keep_lines_together != 0;
        if (mask & IDOC_PARAFLAG_PAGE_BREAK_BEFORE) patch.page_break_before = page_break_before != 0;
        if (mask & IDOC_PARAFLAG_WIDOW_CONTROL) { patch.widow_lines = widow_control ? 2u : 1u; patch.orphan_lines = widow_control ? 2u : 1u; }
        if (!s->editor->apply_paragraph_format(patch)) { set_error("apply_paragraph_flags failed"); return IDOC_ERR_STATE; }
        s->runtime_layout_cache.clear();
        return IDOC_OK;
    } catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
    catch (...) { set_error("apply_paragraph_flags failed"); return IDOC_ERR_INTERNAL; }
}


namespace {
// Global code-point offset of the start of each body paragraph and of each run (by "paragraph\x1frun" id).
struct IWordOffsets {
    std::unordered_map<std::string, size_t> paragraph_start;
    std::unordered_map<std::string, std::pair<size_t, size_t>> run_range;
};
IWordOffsets iword_offsets(const idoc::model::DocumentContent& content) {
    IWordOffsets o; size_t total = 0;
    for (size_t pi = 0; pi < content.paragraphs.size(); ++pi) {
        const auto& p = content.paragraphs[pi];
        o.paragraph_start[p.paragraph_id] = total;
        for (const auto& r : p.runs) {
            const size_t len = idoc::editor::DocumentEditor::utf8_codepoint_length(r.text);
            o.run_range[r.run_id] = {total, total + len};
            total += len;
        }
        if (pi + 1 < content.paragraphs.size()) ++total;
    }
    return o;
}
} // namespace

/* JSON array of the document's headings in order: [{"level":1,"style":"Heading1","text":"...","offset":n}] where
   offset is the code point where the heading paragraph starts (for set_selection). Title counts as level 0. */
IDOC_CAPI int idoc_session_list_headings_json(IDocSession h, char* buffer, unsigned long capacity, unsigned long* needed) {
    clear_error(); if (!h || !needed) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        const auto offsets = iword_offsets(s->content);
        std::string o = "["; bool first = true;
        for (const auto& p : s->content.paragraphs) {
            if (!p.style_id) continue;
            const std::string& style = *p.style_id;
            int level = -1;
            if (style == "Title") level = 0;
            else if (style.rfind("Heading", 0) == 0) {
                const std::string digits = style.substr(7);
                level = (!digits.empty() && std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; })) ? std::atoi(digits.c_str()) : 1;
            }
            if (level < 0) continue;
            std::string text; for (const auto& r : p.runs) text += r.text;
            if (text.empty()) continue;
            if (text.size() > 200) { text.resize(200); while (!text.empty() && (static_cast<unsigned char>(text.back()) & 0xC0) == 0x80) text.pop_back(); if (!text.empty() && static_cast<unsigned char>(text.back()) >= 0xC0) text.pop_back(); }
            if (!first) o += ",";
            first = false;
            const auto it = offsets.paragraph_start.find(p.paragraph_id);
            o += "{\"level\":" + std::to_string(level) + ",\"style\":\"" + iword_json_escape(style) + "\",\"text\":\"" + iword_json_escape(text) + "\",\"offset\":" + std::to_string(it == offsets.paragraph_start.end() ? 0 : it->second) + "}";
        }
        o += "]";
        return copy_to_buffer(o, buffer, capacity, needed);
    } catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
    catch (...) { set_error("list_headings_json failed"); return IDOC_ERR_INTERNAL; }
}

/* JSON array of comments: [{"id","author","created","resolved","text","start","end"}]; start/end are the code-point
   range of the anchored text (-1 when the anchor is outside the body, such as in a table cell). */
IDOC_CAPI int idoc_session_list_comments_json(IDocSession h, char* buffer, unsigned long capacity, unsigned long* needed) {
    clear_error(); if (!h || !needed) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        const auto offsets = iword_offsets(s->content);
        std::string o = "["; bool first = true;
        for (const auto& c : s->comments.comments) {
            std::string text;
            for (const auto& ref : c.content) {
                for (const auto& p : s->comments.content.paragraphs) {
                    if (p.paragraph_id != ref.content_id) continue;
                    if (!text.empty()) text += "\n";
                    for (const auto& r : p.runs) text += r.text;
                }
            }
            long long start = -1, end = -1;
            if (auto a = offsets.run_range.find(c.anchor_run_id); a != offsets.run_range.end()) { start = static_cast<long long>(a->second.first); end = static_cast<long long>(a->second.second); }
            if (c.anchor_end_run_id) if (auto b = offsets.run_range.find(*c.anchor_end_run_id); b != offsets.run_range.end()) end = static_cast<long long>(b->second.second);
            if (!first) o += ",";
            first = false;
            o += "{\"id\":\"" + iword_json_escape(c.comment_id) + "\",\"author\":\"" + iword_json_escape(c.author) + "\",\"created\":\"" + iword_json_escape(c.created_at) + "\"";
            o += std::string(",\"resolved\":") + (c.resolved ? "true" : "false") + ",\"text\":\"" + iword_json_escape(text) + "\",\"start\":" + std::to_string(start) + ",\"end\":" + std::to_string(end) + "}";
        }
        o += "]";
        return copy_to_buffer(o, buffer, capacity, needed);
    } catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
    catch (...) { set_error("list_comments_json failed"); return IDOC_ERR_INTERNAL; }
}

/* JSON array of bookmarks: [{"id","name","start","end"}] (code points; -1 when not in the body). */
IDOC_CAPI int idoc_session_list_bookmarks_json(IDocSession h, char* buffer, unsigned long capacity, unsigned long* needed) {
    clear_error(); if (!h || !needed) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        const auto offsets = iword_offsets(s->content);
        std::string o = "["; bool first = true;
        for (const auto& b : s->bookmarks_hyperlinks.bookmarks) {
            long long start = -1, end = -1;
            if (auto a = offsets.run_range.find(b.start_run_id); a != offsets.run_range.end()) { start = static_cast<long long>(a->second.first); end = static_cast<long long>(a->second.second); }
            if (auto e = offsets.run_range.find(b.end_run_id); e != offsets.run_range.end()) end = static_cast<long long>(e->second.second);
            if (!first) o += ",";
            first = false;
            o += "{\"id\":\"" + iword_json_escape(b.bookmark_id) + "\",\"name\":\"" + iword_json_escape(b.name) + "\",\"start\":" + std::to_string(start) + ",\"end\":" + std::to_string(end) + "}";
        }
        o += "]";
        return copy_to_buffer(o, buffer, capacity, needed);
    } catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
    catch (...) { set_error("list_bookmarks_json failed"); return IDOC_ERR_INTERNAL; }
}

/* Drops undo/redo history (after a document was built by an importer, so Undo cannot take it apart) and, when
   mark_clean is set, marks the document unmodified. */
IDOC_CAPI int idoc_session_reset_history(IDocSession h, int mark_clean) {
    clear_error(); if (!h) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        if (!s->editor) { set_error("editor unavailable"); return IDOC_ERR_STATE; }
        s->editor->clear_history();
        if (mark_clean) s->state.mark_saved_at(s->state.edit_generation());
        return IDOC_OK;
    } catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
    catch (...) { set_error("reset_history failed"); return IDOC_ERR_INTERNAL; }
}

/* JSON array of tracked changes: [{"id","type":"insert"|"delete"|"format","author","date","text","offset","status":"pending"|"accepted"|"rejected"}]. */
IDOC_CAPI int idoc_session_list_revisions_json(IDocSession h, char* buffer, unsigned long capacity, unsigned long* needed) {
    clear_error(); if (!h || !needed) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        std::string o = "["; bool first = true;
        for (const auto& r : s->revision_log.revisions) {
            if (!first) o += ",";
            first = false;
            const char* type = r.type == idoc::model::RevisionType::kInsert ? "insert" : r.type == idoc::model::RevisionType::kDelete ? "delete" : "format";
            const char* status = r.status == idoc::model::RevisionStatus::kAccepted ? "accepted" : r.status == idoc::model::RevisionStatus::kRejected ? "rejected" : "pending";
            o += "{\"id\":\"" + iword_json_escape(r.revision_id) + "\",\"type\":\"" + type + "\",\"author\":\"" + iword_json_escape(r.author) + "\",\"date\":\"" + iword_json_escape(r.date_iso) + "\"";
            o += ",\"text\":\"" + iword_json_escape(r.text) + "\",\"offset\":" + std::to_string(r.offset_codepoints) + ",\"status\":\"" + status + "\"}";
        }
        o += "]";
        return copy_to_buffer(o, buffer, capacity, needed);
    } catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
    catch (...) { set_error("list_revisions_json failed"); return IDOC_ERR_INTERNAL; }
}

/* Rejects a tracked change and undoes it in the text: an insertion is removed (when the inserted text is still where
   it was put), a deletion is put back at its offset. Marks the revision rejected. Undoable as one step. */
IDOC_CAPI int idoc_session_reject_revision_revert(IDocSession h, const char* revision_id) {
    clear_error(); if (!h || !revision_id) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        if (!s->editor) { set_error("editor unavailable"); return IDOC_ERR_STATE; }
        auto it = std::find_if(s->revision_log.revisions.begin(), s->revision_log.revisions.end(), [&](const auto& r) { return r.revision_id == revision_id; });
        if (it == s->revision_log.revisions.end()) { set_error("unknown revision"); return IDOC_ERR_RANGE; }
        if (it->status != idoc::model::RevisionStatus::kPending) return IDOC_OK;
        const auto offset = static_cast<size_t>(it->offset_codepoints);
        const std::string text = it->text;
        const auto type = it->type;
        const bool ok = s->editor->run_transaction([&]() {
            using idoc::editor::DocumentEditor;
            if (type == idoc::model::RevisionType::kInsert && !text.empty()) {
                const size_t len = DocumentEditor::utf8_codepoint_length(text);
                const std::string now = s->text();
                if (DocumentEditor::utf8_codepoint_length(now) >= offset + len && DocumentEditor::substr_codepoints(now, offset, len) == text) {
                    if (!s->set_selection(offset, offset + len) || !s->editor->delete_selection()) return false;
                }
            } else if (type == idoc::model::RevisionType::kDelete && !text.empty()) {
                if (!s->set_selection(offset, offset) || !s->editor->insert_text(text)) return false;
            }
            auto again = std::find_if(s->revision_log.revisions.begin(), s->revision_log.revisions.end(), [&](const auto& r) { return r.revision_id == revision_id; });
            if (again != s->revision_log.revisions.end()) again->status = idoc::model::RevisionStatus::kRejected;
            return true;
        }, idoc::model::DocumentChangeKind::kRevisions, "revision-reject-revert");
        if (!ok) { set_error("could not revert the change"); return IDOC_ERR_STATE; }
        s->runtime_layout_cache.clear();
        return IDOC_OK;
    } catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
    catch (...) { set_error("reject_revision_revert failed"); return IDOC_ERR_INTERNAL; }
}

/* Track changes on or off. Declared in idoc_capi.h since the revision log landed but never defined, so hosts that
   called it failed to load the entry point. */
IDOC_CAPI int idoc_session_set_track_changes(IDocSession h, int enabled, const char* author_utf8) {
    clear_error(); if (!h) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    s->track_changes = enabled != 0;
    if (author_utf8 && *author_utf8) s->change_author = author_utf8;
    return IDOC_OK;
}

IDOC_CAPI int idoc_session_get_track_changes(IDocSession h, int* enabled) {
    clear_error(); if (!h || !enabled) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    *enabled = s->track_changes ? 1 : 0;
    return IDOC_OK;
}

/* Fills one table cell (row, column; 0-based) with a colour (0xAARRGGBB; alpha 0 clears the fill). */
IDOC_CAPI int idoc_session_set_table_cell_shading(IDocSession h, const char* table_id, unsigned int row, unsigned int column, unsigned int argb) {
    clear_error(); if (!h || !table_id) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        const bool ok = s->editor->run_transaction([&]() {
            auto t = std::find_if(s->tables.tables.begin(), s->tables.tables.end(), [&](const auto& x) { return x.table_id == table_id; });
            if (t == s->tables.tables.end() || row >= t->rows.size() || column >= t->rows[row].cells.size()) return false;
            auto& cell = t->rows[row].cells[column];
            if ((argb >> 24) == 0) { cell.shading.reset(); cell.shading_color.reset(); }
            else {
                const idoc::model::Color c = iword_color_from_argb(argb);
                idoc::model::Shading sh; sh.fill = c; sh.pattern = idoc::model::ShadingPattern::kClear;
                cell.shading = sh; cell.shading_color = c;
            }
            return true;
        }, idoc::model::DocumentChangeKind::kStructure, "table-cell-shading");
        if (!ok) { set_error("table cell not found"); return IDOC_ERR_RANGE; }
        s->runtime_layout_cache.clear();
        return IDOC_OK;
    } catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
    catch (...) { set_error("set_table_cell_shading failed"); return IDOC_ERR_INTERNAL; }
}

/* Sets every cell border of a table: style 0 none, 1 single, 2 double, 3 dotted, 4 dashed, 5 thick; width in
   twips (eighths of a point * 2.5); colour 0xAARRGGBB. */
IDOC_CAPI int idoc_session_set_table_borders(IDocSession h, const char* table_id, int style, unsigned int width_twips, unsigned int argb) {
    clear_error(); if (!h || !table_id || style < 0 || style > 6) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        const bool ok = s->editor->run_transaction([&]() {
            auto t = std::find_if(s->tables.tables.begin(), s->tables.tables.end(), [&](const auto& x) { return x.table_id == table_id; });
            if (t == s->tables.tables.end()) return false;
            idoc::model::BorderLine line; line.style = static_cast<idoc::model::BorderStyle>(style); line.width_twips = style == 0 ? 0 : std::max(1u, width_twips); line.color = iword_color_from_argb(argb == 0 ? 0xFF000000u : argb);
            idoc::model::BorderSet set; set.top = set.bottom = set.left = set.right = set.inside_horizontal = set.inside_vertical = line;
            for (auto& r : t->rows) for (auto& c : r.cells) { c.borders = set; c.borders_raw.reset(); }
            return true;
        }, idoc::model::DocumentChangeKind::kStructure, "table-borders");
        if (!ok) { set_error("table not found"); return IDOC_ERR_RANGE; }
        s->runtime_layout_cache.clear();
        return IDOC_OK;
    } catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
    catch (...) { set_error("set_table_borders failed"); return IDOC_ERR_INTERNAL; }
}

/* Sets the selection by anchor and focus in either order (set_selection needs start <= end, so a selection dragged
   backwards could not be made); the caret is at focus. */
IDOC_CAPI int idoc_session_set_cursor(IDocSession h, unsigned long anchor, unsigned long focus) {
    clear_error(); if (!h) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        if (!s->editor) { set_error("editor unavailable"); return IDOC_ERR_STATE; }
        if (anchor <= focus) return s->set_selection(anchor, focus) ? IDOC_OK : IDOC_ERR_RANGE;
        idoc::model::DocumentPosition a, f;
        if (!s->offset_to_position(anchor, a) || !s->offset_to_position(focus, f)) { set_error("selection offset out of range"); return IDOC_ERR_RANGE; }
        idoc::model::DocumentCursor cursor; cursor.position = f; cursor.anchor = a;
        s->editor->set_cursor(cursor);
        return IDOC_OK;
    } catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
    catch (...) { set_error("set_cursor failed"); return IDOC_ERR_INTERNAL; }
}

/* The selection as anchor and focus (get_selection returns it ordered, losing which end moves). */
IDOC_CAPI int idoc_session_get_cursor(IDocSession h, unsigned long* anchor, unsigned long* focus) {
    clear_error(); if (!h || !anchor || !focus) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        size_t a = 0, b = 0;
        if (!s->cursor_to_offsets(a, b)) return IDOC_ERR_STATE;
        const auto& c = s->editor->cursor();
        const bool backwards = c.anchor && s->editor->index().compare_positions(*c.anchor, c.position) > 0;
        *anchor = static_cast<unsigned long>(backwards ? b : a);
        *focus = static_cast<unsigned long>(backwards ? a : b);
        return IDOC_OK;
    } catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
    catch (...) { set_error("get_cursor failed"); return IDOC_ERR_INTERNAL; }
}

/* Deletes a whole table; the caret moves to the paragraph before it. */
IDOC_CAPI int idoc_session_delete_table(IDocSession h, const char* table_id) {
    clear_error(); if (!h || !table_id) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try { if (!s->editor->delete_table(table_id)) { set_error("table not found"); return IDOC_ERR_RANGE; } s->runtime_layout_cache.clear(); return IDOC_OK; }
    catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
    catch (...) { set_error("delete_table failed"); return IDOC_ERR_INTERNAL; }
}

/* Code-point offset where a table cell's text starts (row, column 0-based), for moving the caret into a cell. */
IDOC_CAPI int idoc_session_get_table_cell_offset(IDocSession h, const char* table_id, unsigned int row, unsigned int column, unsigned long* offset) {
    clear_error(); if (!h || !table_id || !offset) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        auto t = std::find_if(s->tables.tables.begin(), s->tables.tables.end(), [&](const auto& x) { return x.table_id == table_id; });
        if (t == s->tables.tables.end() || row >= t->rows.size() || column >= t->rows[row].cells.size()) { set_error("no such cell"); return IDOC_ERR_RANGE; }
        const auto& refs = t->rows[row].cells[column].content;
        auto first = std::find_if(refs.begin(), refs.end(), [](const auto& r) { return r.type == idoc::model::ContentType::kParagraph; });
        if (first == refs.end()) { set_error("cell has no paragraph"); return IDOC_ERR_STATE; }
        const auto offsets = iword_offsets(s->content);
        auto it = offsets.paragraph_start.find(first->content_id);
        if (it == offsets.paragraph_start.end()) { set_error("cell paragraph not in the body"); return IDOC_ERR_STATE; }
        *offset = static_cast<unsigned long>(it->second);
        return IDOC_OK;
    } catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
    catch (...) { set_error("get_table_cell_offset failed"); return IDOC_ERR_INTERNAL; }
}

/* Geometry the display list does not carry, from the same published layout:
   {"generation":n,
    "emptyLines":[{"page":1,"offset":n,"x":t,"y":t,"height":t}],   lines with no text (empty paragraphs, empty cells),
                                                                     so the caret can be drawn and moved onto them;
    "tables":[{"id":"...","page":1,"x":t,"y":t,"width":t,"height":t,
               "rows":[{"header":false,"cells":[{"x":t,"y":t,"width":t,"height":t,"shading":argb|0,
                                                 "top":[w,argb],"bottom":[w,argb],"left":[w,argb],"right":[w,argb]}]}]}]}
   Lengths are twips; a border [0,0] is not drawn. */
IDOC_CAPI int idoc_session_get_layout_extras_json(IDocSession h, char* buffer, unsigned long capacity, unsigned long* needed) {
    clear_error(); if (!h || !needed) return IDOC_ERR_ARG; auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        std::shared_ptr<const idoc::layout::DocumentLayoutResult> published = s->published_layout;
        if (!published) {
            auto built = std::make_shared<const idoc::layout::DocumentLayoutResult>(s->build_layout());
            s->published_layout = built; s->published_layout_generation = s->state.edit_generation(); published = built;
        }
        const auto offsets = iword_offsets(s->content);
        std::string o = "{\"generation\":" + std::to_string(s->published_layout_generation) + ",\"emptyLines\":[";
        bool first = true;
        auto add_line = [&](const idoc::layout::PositionedLine& l, uint32_t page) {
            for (const auto& a : l.line.atoms) if (!a.text.empty() || a.is_image) return;
            auto it = offsets.paragraph_start.find(l.paragraph_id);
            if (it == offsets.paragraph_start.end()) return;
            const auto x = static_cast<long long>(l.x_twips) + l.line.line_start_offset_twips + l.line.leading_indent_twips;
            if (!first) o += ','; first = false;
            o += "{\"page\":" + std::to_string(page) + ",\"offset\":" + std::to_string(it->second) + ",\"x\":" + std::to_string(x) +
                 ",\"y\":" + std::to_string(l.y_twips) + ",\"height\":" + std::to_string(std::max<uint32_t>(1, l.line.height_twips)) + "}";
        };
        for (const auto& page : published->pages) {
            for (const auto& l : page.lines) add_line(l, page.page_number);
            for (const auto& t : page.tables) for (const auto& r : t.rows) for (const auto& c : r.cells) for (const auto& l : c.lines) add_line(l, page.page_number);
        }
        o += "],\"tables\":[";
        auto border = [](const std::optional<idoc::model::BorderSet>& set, int side) {
            if (!set) return std::string("[0,0]");
            const idoc::model::BorderLine& b = side == 0 ? set->top : side == 1 ? set->bottom : side == 2 ? set->left : set->right;
            if (b.style == idoc::model::BorderStyle::kNone || b.width_twips == 0) return std::string("[0,0]");
            return "[" + std::to_string(b.width_twips) + "," + iword_argb_hex(b.color) + "]";
        };
        first = true;
        for (const auto& page : published->pages) for (const auto& t : page.tables) {
            if (!first) o += ','; first = false;
            o += "{\"id\":\"" + iword_json_escape(t.table_id) + "\",\"page\":" + std::to_string(page.page_number) + ",\"x\":" + std::to_string(t.x_twips) +
                 ",\"y\":" + std::to_string(t.y_twips) + ",\"width\":" + std::to_string(t.width_twips) + ",\"height\":" + std::to_string(t.height_twips) + ",\"rows\":[";
            for (size_t ri = 0; ri < t.rows.size(); ++ri) {
                const auto& r = t.rows[ri];
                if (ri) o += ',';
                o += std::string("{\"header\":") + (r.header ? "true" : "false") + ",\"cells\":[";
                for (size_t ci = 0; ci < r.cells.size(); ++ci) {
                    const auto& c = r.cells[ci];
                    if (ci) o += ',';
                    o += "{\"x\":" + std::to_string(c.x_twips) + ",\"y\":" + std::to_string(c.y_twips) + ",\"width\":" + std::to_string(c.width_twips) +
                         ",\"height\":" + std::to_string(c.height_twips) + ",\"shading\":" + (c.shading && c.shading->a ? iword_argb_hex(*c.shading) : std::string("0")) +
                         ",\"top\":" + border(c.borders, 0) + ",\"bottom\":" + border(c.borders, 1) + ",\"left\":" + border(c.borders, 2) + ",\"right\":" + border(c.borders, 3) + "}";
                }
                o += "]}";
            }
            o += "]}";
        }
        o += "]}";
        return copy_to_buffer(o, buffer, capacity, needed);
    } catch (const std::exception& e) { set_error(e.what()); return IDOC_ERR_INTERNAL; }
    catch (...) { set_error("get_layout_extras_json failed"); return IDOC_ERR_INTERNAL; }
}

#undef IDOC_ARG_OR_FAIL

IDOC_CAPI const char* idoc_last_error(void) { return g_last_error.c_str(); }

} // extern "C"

IDOC_CAPI int idoc_session_insert_image_bytes(IDocSession h, const char* resource_id, const unsigned char* bytes, unsigned long length, unsigned long width_twips, unsigned long height_twips) {
    clear_error();
    constexpr uint64_t kMaxResourceBytes = 256ull * 1024ull * 1024ull;
    if (!h || !resource_id || !resource_id[0] || !bytes || length == 0) { set_error("image bytes required"); return IDOC_ERR_ARG; }
    if (static_cast<uint64_t>(length) > kMaxResourceBytes) { set_error("image resource exceeds 256 MiB limit"); return IDOC_ERR_RANGE; }
    if (width_twips > UINT32_MAX || height_twips > UINT32_MAX) { set_error("image dimensions out of range"); return IDOC_ERR_RANGE; }
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    // Pictures go through the shared iMedia engine: the stored bytes get their real type (so .docx export names
    // them .png/.jpg/.gif correctly), formats Word cannot embed (BMP) become PNG, and camera photos are turned
    // upright (EXIF orientation) because most renderers ignore that tag.
    std::vector<uint8_t> converted;
    const imedia::Format format = imedia::sniff(bytes, length);
    int pixel_w = 0, pixel_h = 0;
    try {
        switch (format) {
        case imedia::Format::Png:
        case imedia::Format::Gif:
            if (!imedia::probeSize(bytes, length, pixel_w, pixel_h)) { set_error("the picture is damaged"); return IDOC_ERR_ARG; }
            break;
        case imedia::Format::Jpeg:
            if (imedia::jpegOrientation(bytes, length) != 1) {
                imedia::Bitmap bm; std::string why;
                if (!imedia::decodeOriented(bytes, length, bm, &why)) { set_error(why.empty() ? "the picture is damaged" : why.c_str()); return IDOC_ERR_ARG; }
                converted = imedia::encodeJpeg(bm, 92);
                if (converted.empty()) { set_error("the picture is too large"); return IDOC_ERR_RANGE; }
                pixel_w = bm.width; pixel_h = bm.height;
            } else if (!imedia::probeSize(bytes, length, pixel_w, pixel_h)) { set_error("the picture is damaged"); return IDOC_ERR_ARG; }
            break;
        case imedia::Format::Bmp: {
            imedia::Bitmap bm; std::string why;
            if (!imedia::decodeBmp(bytes, length, bm, false, &why)) { set_error(why.empty() ? "the picture is damaged" : why.c_str()); return IDOC_ERR_ARG; }
            converted = imedia::encodePng(bm);
            pixel_w = bm.width; pixel_h = bm.height;
            break; }
        case imedia::Format::WebP:
        case imedia::Format::Tiff:
            set_error("WebP and TIFF pictures cannot be inserted yet: save them as PNG or JPEG first"); return IDOC_ERR_ARG;
        default:
            set_error("not a picture iWord can insert (PNG, JPEG, GIF or BMP)"); return IDOC_ERR_ARG;
        }
    } catch (const std::bad_alloc&) { set_error("insufficient memory for image"); return IDOC_ERR_INTERNAL; }
    if (!converted.empty()) {
        if (converted.size() > kMaxResourceBytes) { set_error("image resource exceeds 256 MiB limit"); return IDOC_ERR_RANGE; }
        bytes = converted.data(); length = static_cast<unsigned long>(converted.size());
    }
    const imedia::Format stored = converted.empty() ? format : (format == imedia::Format::Bmp ? imedia::Format::Png : format);
    if (width_twips == 0 || height_twips == 0) {
        // Natural size: 96 pixels to the inch (15 twips a pixel), shrunk to fit 6.5 x 9 inches, aspect kept.
        if (pixel_w <= 0 || pixel_h <= 0) { set_error("image dimensions out of range"); return IDOC_ERR_RANGE; }
        constexpr double kMaxW = 9360.0, kMaxH = 12960.0;
        double tw = pixel_w * 15.0, th = pixel_h * 15.0;
        const double scale = std::min({1.0, kMaxW / tw, kMaxH / th});
        if (width_twips == 0 && height_twips == 0) { tw *= scale; th *= scale; }
        else if (width_twips == 0) { th = double(height_twips); tw = th * pixel_w / pixel_h; }
        else { tw = double(width_twips); th = tw * pixel_h / pixel_w; }
        width_twips = static_cast<unsigned long>(std::max(1.0, std::round(tw)));
        height_twips = static_cast<unsigned long>(std::max(1.0, std::round(th)));
    }
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        if (std::any_of(s->resources.entries.begin(), s->resources.entries.end(), [&](const auto& e) { return e.resource_id == resource_id; })) {
            set_error("resource id already exists");
            return IDOC_ERR_STATE;
        }
        if (s->resource_area.size() > kMaxResourceBytes - static_cast<uint64_t>(length)) {
            set_error("document resource area exceeds 256 MiB limit");
            return IDOC_ERR_RANGE;
        }
        const auto old_size = s->resource_area.size();
        const auto old_count = s->resources.entries.size();
        idoc::model::ResourceEntry entry;
        entry.resource_id = resource_id;
        entry.mime_type = imedia::mimeOf(stored);
        entry.blob_offset = old_size;
        entry.blob_length = length;
        s->resource_area.insert(s->resource_area.end(), bytes, bytes + length);
        s->resources.entries.push_back(entry);
        if (!s->editor->insert_image(resource_id, static_cast<uint32_t>(width_twips), static_cast<uint32_t>(height_twips))) {
            s->resource_area.resize(old_size);
            s->resources.entries.resize(old_count);
            set_error("insert_image failed");
            return IDOC_ERR_STATE;
        }
        return IDOC_OK;
    } catch (const std::bad_alloc&) {
        set_error("insufficient memory for image resource");
        return IDOC_ERR_INTERNAL;
    } catch (...) { set_error("insert_image_bytes failed"); return IDOC_ERR_INTERNAL; }
}

IDOC_CAPI int idoc_session_create_style(IDocSession h, const char* style_id, const char* display_name, float size_pt, int bold) {
    clear_error();
    if (!h || !style_id || !style_id[0]) { set_error("style id required"); return IDOC_ERR_ARG; }
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        idoc::model::StyleDefinition style;
        style.style_id = style_id;
        style.display_name = display_name && display_name[0] ? display_name : style_id;
        style.type = idoc::model::StyleType::kParagraph;
        style.quick_style = true;
        idoc::model::RunProperties run;
        run.size_pt = size_pt > 0 ? size_pt : 11.f;
        run.bold = bold != 0;
        style.run_props = run;
        if (!s->editor->create_or_replace_style(style)) { set_error("create_style failed"); return IDOC_ERR_STATE; }
        return IDOC_OK;
    } catch (...) { set_error("create_style failed"); return IDOC_ERR_INTERNAL; }
}

IDOC_CAPI int idoc_session_outline_text(IDocSession h, char* buffer, unsigned long capacity, unsigned long* needed) {
    clear_error();
    if (!h || !needed) return IDOC_ERR_ARG;
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        std::string out;
        for (const auto& p : s->content.paragraphs) {
            const std::string style = p.style_id.value_or("Normal");
            if (style.find("Heading") == std::string::npos && style != "Title") continue;
            std::string text;
            for (const auto& run : p.runs) text += run.text;
            if (text.size() > 80) text.resize(80);
            out += style + "\t" + text + "\n";
        }
        *needed = (unsigned long)out.size() + 1;
        if (!buffer || capacity < *needed) return IDOC_ERR_BUFFER;
        std::memcpy(buffer, out.c_str(), *needed);
        return IDOC_OK;
    } catch (...) { set_error("outline failed"); return IDOC_ERR_INTERNAL; }
}

IDOC_CAPI int idoc_session_list_comments(IDocSession h, char* buffer, unsigned long capacity, unsigned long* needed) {
    clear_error();
    if (!h || !needed) return IDOC_ERR_ARG;
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        std::string out;
        for (const auto& cmt : s->comments.comments) {
            out += cmt.comment_id + "\t" + cmt.author + "\t" + (cmt.resolved ? "resolved" : "open") + "\n";
        }
        *needed = (unsigned long)out.size() + 1;
        if (!buffer || capacity < *needed) return IDOC_ERR_BUFFER;
        std::memcpy(buffer, out.c_str(), *needed);
        return IDOC_OK;
    } catch (...) { set_error("list_comments failed"); return IDOC_ERR_INTERNAL; }
}


IDOC_CAPI int idoc_session_insert_page_break(IDocSession h) {
    clear_error();
    if (!h) return IDOC_ERR_ARG;
    auto s = pin_session(h); if (!s) return IDOC_ERR_ARG;
    std::lock_guard<std::mutex> guard(s->mutex);
    try {
        idoc::model::ParagraphProperties patch;
        patch.page_break_before = true;
        if (!s->editor->insert_newline()) { set_error("page break newline failed"); return IDOC_ERR_STATE; }
        if (!s->editor->apply_paragraph_format(patch)) { set_error("page break format failed"); return IDOC_ERR_STATE; }
        return IDOC_OK;
    } catch (...) { set_error("insert_page_break failed"); return IDOC_ERR_INTERNAL; }
}

IDOC_CAPI int idoc_autocorrect_word(const char* lang, const char* word, char* buffer, unsigned long capacity, unsigned long* needed) {
    clear_error();
    if (!lang || !word || !needed) return IDOC_ERR_ARG;
    try {
        std::string out;
        if (!idoc::autocorrect::correct_word(lang, word, out)) { *needed = 0; return 1; }
        *needed = (unsigned long)out.size() + 1;
        if (!buffer || capacity < *needed) return IDOC_ERR_BUFFER;
        std::memcpy(buffer, out.c_str(), *needed);
        return IDOC_OK;
    } catch (...) { set_error("autocorrect failed"); return IDOC_ERR_INTERNAL; }
}

IDOC_CAPI int idoc_autocorrect_language_supported(const char* lang) {
    if (!lang) return 0;
    try { return idoc::autocorrect::language_supported(lang) ? 1 : 0; } catch (...) { return 0; }
}
