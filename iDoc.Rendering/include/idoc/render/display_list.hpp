// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include "idoc/layout/layout_engine.hpp"
#include "idoc/model/theme.hpp"
#include "idoc/model/annotations.hpp"
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace idoc::render {

enum class CommandKind : uint8_t { Page, Clip, Text, Image, Rect, Line, Border, Table, Note, Selection, Caret, Object };

struct Rect { int32_t x=0,y=0,width=0,height=0; };
struct Color { uint8_t r=0,g=0,b=0,a=255; };

struct TextCommand {
    // Resolved presentation is copied from layout atoms. The renderer must
    // never need the document model to draw a frame.

    std::string paragraph_id;
    std::string run_id;
    std::string hyperlink_target; // resolved URI/anchor for PDF and accessibility publishing
    std::string text; // exact display text after native Unicode case mapping
    std::string source_text; // canonical source text for mixed small-caps rendering and selection diagnostics
    Rect bounds{};
    uint32_t page=1;
    uint32_t column=0;
    uint32_t source_begin=0, source_end=0;
    float size_pt=11.0f;
    std::string font_family="Aptos";
    Color foreground{};
    Color highlight{};
    Color underline_color{};
    float character_spacing_pt=0.0f;
    int32_t baseline_shift_twips=0;
    std::string language;
    bool bold=false, italic=false, underline=false, strike=false, all_caps=false, small_caps=false;
    uint8_t underline_style=0;
    uint8_t bidi_level=0;
    std::vector<int32_t> cluster_advances;
    std::vector<uint32_t> cluster_source_ends;
    // Wave 20 — authoritative glyph geometry from layout (may be empty until
    // record_glyph_runs is enabled and shaping is complete). Renderer must
    // prefer these over independent CreateTextLayout reshaping when non-empty.
    std::vector<layout::GlyphRun> glyph_runs;
    bool has_glyph_runs() const { return !glyph_runs.empty(); }
};

struct ImageCommand { std::string resource_id; Rect bounds{}; uint32_t page=1; };
// Track 2.4 — floating document object (image/shape/text-box) from layout placement.
struct ObjectCommand {
    std::string object_id;
    std::string resource_id;
    Rect bounds{};
    uint32_t page = 1;
    model::WrapMode wrap = model::WrapMode::kSquare;
    std::optional<model::ShapeType> shape_type;
    // When true, the object is painted under text and must not steal hit-tests.
    bool behind_text() const { return wrap == model::WrapMode::kBehindText; }
    bool in_front_of_text() const { return wrap == model::WrapMode::kInFrontOfText; }
};
struct RectCommand { Rect bounds{}; Color fill{}; Color stroke{}; uint32_t stroke_width=0; };
struct LineCommand { int32_t x1=0,y1=0,x2=0,y2=0; Color color{}; uint32_t width=1; };
struct BorderCommand { Rect bounds{}; Color color{}; uint32_t width=1; uint8_t style=0; };
struct ClipCommand { Rect bounds{}; };
struct PageCommand { uint32_t page_number=1, section_page_number=1; std::string section_id; Rect bounds{}; };
struct TableCommand {
    std::string table_id;
    Rect bounds{};
    uint32_t page=1, fragment=0;
    uint16_t nesting_depth=0;
};
struct NoteCommand { std::string note_id; std::string label; Rect bounds{}; uint32_t page=1; model::NoteKind kind=model::NoteKind::kFootnote; bool continuation=false; };
struct SelectionCommand { Rect bounds{}; Color color{51,103,255,80}; };
struct CaretCommand { int32_t x=0,y=0,height=0; Color color{0,0,0,255}; };

struct DisplayCommand {
    CommandKind kind=CommandKind::Page;
    uint32_t z=0;
    std::optional<PageCommand> page;
    std::optional<ClipCommand> clip;
    std::optional<TextCommand> text;
    std::optional<ImageCommand> image;
    std::optional<ObjectCommand> object;
    std::optional<RectCommand> rect;
    std::optional<LineCommand> line;
    std::optional<BorderCommand> border;
    std::optional<TableCommand> table;
    std::optional<NoteCommand> note;
    std::optional<SelectionCommand> selection;
    std::optional<CaretCommand> caret;
};

struct PageDisplayList {
    uint32_t page_number=1;
    Rect bounds{};
    std::vector<DisplayCommand> commands;
};

struct DisplayList {
    uint64_t generation=0;
    uint64_t content_hash=0;
    uint64_t visual_hash=0;
    std::vector<PageDisplayList> pages;
    std::vector<std::string> warnings;
};

struct HitTarget {
    enum class Kind : uint8_t { None, Text, Image, Table, Note, Object } kind=Kind::None;
    uint32_t page=0;
    std::string object_id;
    std::string paragraph_id;
    std::string run_id;
    uint32_t source_offset=0;
    bool trailing=false;
};

struct SelectionRange { std::string paragraph_id; uint32_t begin=0,end=0; };

class DisplayListBuilder final {
public:
    DisplayList build(const layout::DocumentLayoutResult& layout, uint64_t generation=0) const;
    DisplayList build(const layout::DocumentLayoutResult& layout, uint64_t generation, const model::BookmarksHyperlinks& links) const;
};

class DisplayListHitTester final {
public:
    static HitTarget hit_test(const DisplayList& list, uint32_t page, int32_t x, int32_t y);
};

uint64_t hash_display_list(const DisplayList& list);
uint64_t hash_display_list_visual(const DisplayList& list);
std::vector<Rect> compute_dirty_regions(const DisplayList* old_list, const DisplayList& new_list);

// Wave 27: stable binary transport of the authoritative display list across
// the native/managed boundary. The renderer and UI consume the same command
// stream; neither reconstructs layout semantics from the document model.
std::vector<uint8_t> serialize_display_list(const DisplayList& list);

} // namespace idoc::render
