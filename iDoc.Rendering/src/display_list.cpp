// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/render/display_list.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <cstring>
#include <string>
#include <vector>

namespace idoc::render {
namespace {
uint64_t mix(uint64_t h, uint64_t v) { h ^= v + 0x9e3779b97f4a7c15ULL + (h<<6) + (h>>2); return h; }
bool contains(const Rect& r, int32_t x, int32_t y) { return x>=r.x && y>=r.y && x<r.x+r.width && y<r.y+r.height; }
void hash_color(uint64_t& h, const Color& c) { h=mix(h,c.r); h=mix(h,c.g); h=mix(h,c.b); h=mix(h,c.a); }
void hash_rect(uint64_t& h, const Rect& r) { h=mix(h,(uint32_t)r.x);h=mix(h,(uint32_t)r.y);h=mix(h,(uint32_t)r.width);h=mix(h,(uint32_t)r.height); }
void hash_text(uint64_t& h, const TextCommand& t) {
    for (unsigned char c:t.paragraph_id) h=mix(h,c);
    for (unsigned char c:t.run_id) h=mix(h,c);
    for (unsigned char c:t.hyperlink_target) h=mix(h,c);
    for (unsigned char c:t.text) h=mix(h,c);
    hash_rect(h,t.bounds); for(unsigned char c:t.font_family)h=mix(h,c); for(unsigned char c:t.language)h=mix(h,c);
    hash_color(h,t.foreground); hash_color(h,t.highlight); hash_color(h,t.underline_color);
    h=mix(h,(uint64_t)(uint32_t)t.size_pt); h=mix(h,(uint64_t)(uint32_t)t.character_spacing_pt); h=mix(h,(uint32_t)t.baseline_shift_twips);
    h=mix(h,t.source_begin);h=mix(h,t.source_end);h=mix(h,t.bidi_level);h=mix(h,t.bold);h=mix(h,t.italic);h=mix(h,t.underline);h=mix(h,t.strike);h=mix(h,t.all_caps);h=mix(h,t.small_caps);
    h=mix(h,t.glyph_runs.size());
    for (const auto& gr : t.glyph_runs) {
        for (unsigned char c : gr.face.family) h=mix(h,c);
        for (unsigned char c : gr.face.locale) h=mix(h,c);
        h=mix(h,gr.face.weight); h=mix(h,gr.face.style); h=mix(h,(uint32_t)gr.face.size_pt);
        h=mix(h,gr.bidi_level); h=mix(h,gr.script); h=mix(h,gr.is_rtl);
        h=mix(h,gr.features.size());
        for (const auto& f : gr.features) { h=mix(h,f.tag); h=mix(h,f.value); }
        h=mix(h,gr.glyphs.size());
        for (const auto& g : gr.glyphs) {
            h=mix(h,g.glyph_id); h=mix(h,(uint32_t)g.advance_twips);
            h=mix(h,(uint32_t)g.offset_x_twips); h=mix(h,(uint32_t)g.offset_y_twips);
        }
        h=mix(h,gr.cluster_map.size());
        for (auto cm : gr.cluster_map) h=mix(h,cm);
    }
}
uint64_t visual_hash_impl(const DisplayList& list, bool include_generation) {
    uint64_t h=1469598103934665603ULL; if(include_generation)h=mix(h,list.generation);
    for(const auto&p:list.pages){h=mix(h,p.page_number);hash_rect(h,p.bounds);for(const auto&c:p.commands){h=mix(h,(uint8_t)c.kind);h=mix(h,c.z);
        if(c.text) hash_text(h,*c.text);
        if(c.image){for(unsigned char x:c.image->resource_id)h=mix(h,x);hash_rect(h,c.image->bounds);}
        if(c.rect){hash_rect(h,c.rect->bounds);hash_color(h,c.rect->fill);hash_color(h,c.rect->stroke);h=mix(h,c.rect->stroke_width);}
        if(c.line){h=mix(h,c.line->x1);h=mix(h,c.line->y1);h=mix(h,c.line->x2);h=mix(h,c.line->y2);hash_color(h,c.line->color);h=mix(h,c.line->width);}
        if(c.border){hash_rect(h,c.border->bounds);hash_color(h,c.border->color);h=mix(h,c.border->width);h=mix(h,c.border->style);}
        if(c.table){for(unsigned char x:c.table->table_id)h=mix(h,x);hash_rect(h,c.table->bounds);h=mix(h,c.table->fragment);h=mix(h,c.table->nesting_depth);}
        if(c.note){for(unsigned char x:c.note->note_id)h=mix(h,x);for(unsigned char x:c.note->label)h=mix(h,x);hash_rect(h,c.note->bounds);}
        if(c.object){hash_rect(h,c.object->bounds);h=mix(h,static_cast<uint64_t>(c.object->wrap));for(unsigned char ch:c.object->object_id)h=mix(h,ch);} if(c.selection){hash_rect(h,c.selection->bounds);hash_color(h,c.selection->color);} if(c.caret){h=mix(h,c.caret->x);h=mix(h,c.caret->y);h=mix(h,c.caret->height);hash_color(h,c.caret->color);}
    }} return h;
}
TextCommand make_text(const layout::PositionedLine& l,const layout::InlineAtom& a,uint32_t page, const model::BookmarksHyperlinks* links = nullptr) {
    const int32_t x=l.x_twips+(int32_t)l.line.line_start_offset_twips+(int32_t)l.line.leading_indent_twips+a.x_twips;
    TextCommand t; t.paragraph_id=l.paragraph_id;t.run_id=a.run_id;
    if (links && !a.hyperlink_id.empty()) { for (const auto& h : links->hyperlinks) if (h.hyperlink_id == a.hyperlink_id) { t.hyperlink_target = h.target; break; } }
    t.text=a.display_text.empty()?a.text:a.display_text;t.source_text=a.text;t.bounds={x,(int32_t)l.y_twips,(int32_t)a.width_twips,(int32_t)l.line.height_twips};
    t.page=page;t.column=l.column;t.source_begin=a.source_begin;t.source_end=a.source_end;t.size_pt=a.effective_size_pt>0?a.effective_size_pt:11.0f;
    t.font_family=a.font_family.empty()?"Aptos":a.font_family;t.language=a.language;t.foreground={a.foreground.r,a.foreground.g,a.foreground.b,a.foreground.a};t.highlight={a.highlight.r,a.highlight.g,a.highlight.b,a.highlight.a};
    t.underline_color=t.foreground;t.character_spacing_pt=a.character_spacing_pt;t.baseline_shift_twips=a.baseline_shift_twips;t.bold=a.bold;t.italic=a.italic;t.underline=a.underline!=model::underline_value::kNone;t.underline_style=a.underline;t.strike=a.strikethrough;t.all_caps=a.all_caps;t.small_caps=a.small_caps;t.bidi_level=a.bidi_level;t.cluster_advances=a.cluster_advances;t.cluster_source_ends=a.cluster_source_ends;t.glyph_runs=a.glyph_runs;
    // 1.6: glyph runs are the authoritative geometry — derive clusters when missing.
    if (!t.glyph_runs.empty() && (t.cluster_advances.empty() || t.cluster_advances.size()!=t.cluster_source_ends.size())) {
        layout::derive_clusters_from_glyph_runs(t.glyph_runs, t.source_begin, t.source_end,
                                                t.cluster_advances, t.cluster_source_ends);
    }

    return t;
}
}

DisplayList DisplayListBuilder::build(const layout::DocumentLayoutResult& source, uint64_t generation) const { return build(source, generation, model::BookmarksHyperlinks{}); }

DisplayList DisplayListBuilder::build(const layout::DocumentLayoutResult& source, uint64_t generation, const model::BookmarksHyperlinks& links) const {
    DisplayList out; out.generation=generation; out.warnings=source.warnings; out.pages.reserve(source.pages.size()); uint32_t z=0;
    for(const auto&p:source.pages){
        PageDisplayList page;page.page_number=p.page_number;page.bounds={0,0,(int32_t)p.width_twips,(int32_t)p.height_twips};
        DisplayCommand pc;pc.kind=CommandKind::Page;pc.z=z++;pc.page=PageCommand{p.page_number,p.section_page_number,p.section_id,page.bounds};page.commands.push_back(std::move(pc));
        auto add_line=[&](const layout::PositionedLine& l){
            if(!l.line.list_label.empty()){
                // List label: styled like the first text of the line, placed in the hanging space before the text.
                layout::InlineAtom label;
                for(const auto&f:l.line.atoms) if(!f.is_image && !f.text.empty()){ label=f; break; }
                label.run_id.clear(); label.hyperlink_id.clear(); label.is_tab=false; label.is_image=false; label.is_space=false;
                label.highlight={0,0,0,0}; label.underline=model::underline_value::kNone; label.strikethrough=false; label.baseline_shift_twips=0;
                label.text=l.line.list_label; label.display_text=l.line.list_label; label.source_begin=label.source_end=0;
                label.cluster_advances.clear(); label.cluster_source_ends.clear(); label.glyph_runs.clear();
                const int32_t text_x=static_cast<int32_t>(l.line.line_start_offset_twips);
                label.width_twips=static_cast<uint32_t>(std::max<int32_t>(120, text_x-static_cast<int32_t>(l.line.list_label_x)));
                if(label.foreground.a==0) label.foreground={0,0,0,255};
                DisplayCommand c;c.kind=CommandKind::Text;c.z=z++;c.text=make_text(l,label,p.page_number,nullptr);
                c.text->bounds.x=static_cast<int32_t>(l.x_twips)+static_cast<int32_t>(l.line.list_label_x);
                page.commands.push_back(std::move(c));
            }
            for(const auto&a:l.line.atoms){if(a.is_image){DisplayCommand c;c.kind=CommandKind::Image;c.z=z++;const int32_t x=l.x_twips+(int32_t)l.line.line_start_offset_twips+(int32_t)l.line.leading_indent_twips+a.x_twips;c.image=ImageCommand{a.image_resource_id,{x,(int32_t)l.y_twips,(int32_t)a.image_width_twips,(int32_t)a.image_height_twips},p.page_number};page.commands.push_back(std::move(c));}else if(a.is_tab && a.tab_leader != model::TabLeader::kNone && a.width_twips > 20){const int32_t x=l.x_twips+(int32_t)l.line.line_start_offset_twips+(int32_t)l.line.leading_indent_twips+a.x_twips;if(a.tab_leader==model::TabLeader::kUnderline){DisplayCommand lc;lc.kind=CommandKind::Line;lc.z=z++;const int32_t ly=(int32_t)l.y_twips+(int32_t)l.line.baseline_twips;lc.line=LineCommand{x+15,ly,x+(int32_t)a.width_twips-15,ly,{a.foreground.r,a.foreground.g,a.foreground.b,a.foreground.a},12};page.commands.push_back(std::move(lc));}else{DisplayCommand c;c.kind=CommandKind::Text;c.z=z++;auto t=make_text(l,a,p.page_number,&links);const char* unit=(a.tab_leader==model::TabLeader::kDashes)?"- ":". ";const int32_t unit_w=std::max<int32_t>(40,(int32_t)(t.size_pt*10.0f));const int32_t count=std::max<int32_t>(1,(int32_t)a.width_twips/unit_w);std::string lead;lead.reserve((size_t)count*2);for(int32_t q=0;q<count;++q)lead+=unit;t.text=std::move(lead);c.text=std::move(t);page.commands.push_back(std::move(c));}}else if(!a.text.empty()){DisplayCommand c;c.kind=CommandKind::Text;c.z=z++;c.text=make_text(l,a,p.page_number,&links);page.commands.push_back(std::move(c));}}};
        for(const auto&l:p.header_lines) add_line(l);
        for(const auto&l:p.lines) add_line(l);
        if (p.columns.count > 1 && p.columns.rule_line) {
            const int32_t cw = static_cast<int32_t>(p.width_twips) - p.margins.left - p.margins.right;
            const int32_t gap = static_cast<int32_t>(p.columns.spacing ? p.columns.spacing : 720);
            const int32_t col_w = (cw - gap * (static_cast<int32_t>(p.columns.count) - 1)) / static_cast<int32_t>(p.columns.count);
            const int32_t y1 = p.margins.top;
            const int32_t y2 = static_cast<int32_t>(p.height_twips) - p.margins.bottom;
            if (col_w > 0 && y2 > y1) {
                for (uint32_t col = 1; col < p.columns.count; ++col) {
                    const int32_t x = p.margins.left + static_cast<int32_t>(col) * col_w + (static_cast<int32_t>(col) - 1) * gap + gap / 2;
                    DisplayCommand lc; lc.kind = CommandKind::Line; lc.z = z++;
                    lc.line = LineCommand{x, y1, x, y2, {180, 185, 192, 255}, 12};
                    page.commands.push_back(std::move(lc));
                }
            }
        }
        for(const auto&l:p.footer_lines) add_line(l);
        for(const auto&t:p.tables){DisplayCommand c;c.kind=CommandKind::Table;c.z=z++;c.table=TableCommand{t.table_id,{(int32_t)t.x_twips,(int32_t)t.y_twips,(int32_t)t.width_twips,(int32_t)t.height_twips},p.page_number,t.fragment_index,t.nesting_depth};page.commands.push_back(std::move(c));
            for(const auto&row:t.rows)for(const auto&cell:row.cells){if(cell.shading){DisplayCommand r;r.kind=CommandKind::Rect;r.z=z++;auto s=*cell.shading;r.rect=RectCommand{{(int32_t)cell.x_twips,(int32_t)cell.y_twips,(int32_t)cell.width_twips,(int32_t)cell.height_twips},{s.r,s.g,s.b,s.a},{0,0,0,0},0};page.commands.push_back(std::move(r));}
                if(cell.borders){auto add_border=[&](const model::BorderLine& b,int32_t x,int32_t y,int32_t w,int32_t h){if(b.width_twips==0)return;DisplayCommand bc;bc.kind=CommandKind::Border;bc.z=z++;bc.border=BorderCommand{{x,y,w,h},{b.color.r,b.color.g,b.color.b,b.color.a},std::max<uint32_t>(1,b.width_twips),0};page.commands.push_back(std::move(bc));}; add_border(cell.borders->top,cell.x_twips,cell.y_twips,cell.width_twips,0);add_border(cell.borders->bottom,cell.x_twips,cell.y_twips+(int32_t)cell.height_twips,cell.width_twips,0);add_border(cell.borders->left,cell.x_twips,cell.y_twips,0,cell.height_twips);add_border(cell.borders->right,cell.x_twips+(int32_t)cell.width_twips,cell.y_twips,0,cell.height_twips);}
                for(const auto&l:cell.lines)add_line(l);
            }
        }
        for(const auto&n:p.note_lines){DisplayCommand c;c.kind=CommandKind::Note;c.z=z++;c.note=NoteCommand{n.note_id,n.label,{(int32_t)n.x_twips,(int32_t)n.y_twips,(int32_t)n.width_twips,(int32_t)n.line.line.height_twips},p.page_number,n.kind,n.continuation};page.commands.push_back(std::move(c));add_line(n.line);}
        // Track 2.4 — floating objects. BehindText first (low z), InFrontOfText last (high z).
        {
            std::vector<const layout::PlacedObjectLayout*> behind, mid, front;
            for (const auto& o : p.objects) {
                if (o.wrap == model::WrapMode::kBehindText) behind.push_back(&o);
                else if (o.wrap == model::WrapMode::kInFrontOfText) front.push_back(&o);
                else mid.push_back(&o);
            }
            auto emit_obj = [&](const layout::PlacedObjectLayout& o, uint32_t z_value) {
                DisplayCommand c;
                c.kind = CommandKind::Object;
                c.z = z_value;
                ObjectCommand oc;
                oc.object_id = o.object_id;
                oc.resource_id = o.resource_id;
                oc.bounds = {o.x_twips, o.y_twips, static_cast<int32_t>(o.width_twips), static_cast<int32_t>(o.height_twips)};
                oc.page = p.page_number;
                oc.wrap = o.wrap;
                oc.shape_type = o.shape_type;
                c.object = std::move(oc);
                page.commands.push_back(std::move(c));
            };
            // Prepend behind at low z by emitting early in the stream... existing text already
            // has higher z. For hit-test (reverse order), behind must appear earlier.
            // Insert behind commands at the front of the command list with low z.
            std::vector<DisplayCommand> behind_cmds;
            uint32_t zb = 0;
            for (const auto* o : behind) {
                DisplayCommand c;
                c.kind = CommandKind::Object;
                c.z = zb++;
                ObjectCommand oc;
                oc.object_id = o->object_id;
                oc.resource_id = o->resource_id;
                oc.bounds = {o->x_twips, o->y_twips, static_cast<int32_t>(o->width_twips), static_cast<int32_t>(o->height_twips)};
                oc.page = p.page_number;
                oc.wrap = o->wrap;
                oc.shape_type = o->shape_type;
                c.object = std::move(oc);
                behind_cmds.push_back(std::move(c));
            }
            if (!behind_cmds.empty()) {
                page.commands.insert(page.commands.begin(),
                    std::make_move_iterator(behind_cmds.begin()),
                    std::make_move_iterator(behind_cmds.end()));
            }
            for (const auto* o : mid) emit_obj(*o, z++);
            for (const auto* o : front) emit_obj(*o, z++);
        }
        out.pages.push_back(std::move(page));
    }
    out.visual_hash=hash_display_list_visual(out);out.content_hash=hash_display_list(out);return out;
}

HitTarget DisplayListHitTester::hit_test(const DisplayList& list,uint32_t page_number,int32_t x,int32_t y) {
    for (const auto& p : list.pages) if (p.page_number == page_number) {
        for (auto it=p.commands.rbegin(); it!=p.commands.rend(); ++it) {
            const auto& c=*it;
            if (c.kind==CommandKind::Text && c.text && contains(c.text->bounds,x,y)) {
                const auto& t=*c.text; uint32_t off=t.source_begin; bool trailing=false;
                std::vector<int32_t> advances = t.cluster_advances;
                std::vector<uint32_t> ends = t.cluster_source_ends;
                if (!t.glyph_runs.empty() && (advances.empty() || advances.size()!=ends.size())) {
                    layout::derive_clusters_from_glyph_runs(t.glyph_runs, t.source_begin, t.source_end, advances, ends);
                }
                if (!advances.empty() && advances.size()==ends.size()) {
                    off = layout::hit_test_clusters(x - t.bounds.x, t.bidi_level, t.source_begin, advances, ends, &trailing);
                } else trailing = x >= t.bounds.x + t.bounds.width/2;
                HitTarget hit; hit.kind=HitTarget::Kind::Text; hit.page=p.page_number; hit.paragraph_id=t.paragraph_id; hit.run_id=t.run_id; hit.source_offset=off; hit.trailing=trailing; return hit;
            }
            if (c.kind==CommandKind::Object && c.object && contains(c.object->bounds,x,y)) {
                // BehindText never steals hits — keep searching toward text underneath.
                if (c.object->behind_text()) continue;
                HitTarget hit;
                hit.kind = HitTarget::Kind::Object;
                hit.page = p.page_number;
                hit.object_id = c.object->object_id;
                return hit;
            }
            if (c.kind==CommandKind::Image && c.image && contains(c.image->bounds,x,y)) { HitTarget hit;hit.kind=HitTarget::Kind::Image;hit.page=p.page_number;hit.object_id=c.image->resource_id;return hit; }
            // Tables may overlap geometrically because a nested table lives inside
            // an outer table's cell. Do not rely on paint/command order: choose
            // the deepest containing table, then the smallest containing area as
            // a deterministic fallback for malformed legacy geometry.
            if (c.kind==CommandKind::Table && c.table && contains(c.table->bounds,x,y)) {
                const TableCommand* best = &*c.table;
                // The reverse traversal below can encounter several containing
                // tables. Collect the complete candidate set for this page.
                for (const auto& candidate : p.commands) {
                    if (candidate.kind != CommandKind::Table || !candidate.table ||
                        !contains(candidate.table->bounds, x, y)) continue;
                    const auto& a = *candidate.table;
                    const auto area = static_cast<uint64_t>(std::max(0, a.bounds.width)) *
                                      static_cast<uint64_t>(std::max(0, a.bounds.height));
                    const auto best_area = static_cast<uint64_t>(std::max(0, best->bounds.width)) *
                                           static_cast<uint64_t>(std::max(0, best->bounds.height));
                    if (a.nesting_depth > best->nesting_depth ||
                        (a.nesting_depth == best->nesting_depth && area < best_area))
                        best = &a;
                }
                HitTarget hit;
                hit.kind=HitTarget::Kind::Table;
                hit.page=p.page_number;
                hit.object_id=best->table_id;
                return hit;
            }
            if (c.kind==CommandKind::Note && c.note && contains(c.note->bounds,x,y)) { HitTarget hit;hit.kind=HitTarget::Kind::Note;hit.page=p.page_number;hit.object_id=c.note->note_id;return hit; }
        }
    }
    return {};
}

uint64_t hash_display_list_visual(const DisplayList& list){return visual_hash_impl(list,false);}
uint64_t hash_display_list(const DisplayList& list){return visual_hash_impl(list,true);}

std::vector<Rect> compute_dirty_regions(const DisplayList* old_list,const DisplayList& now){
    if(!old_list){std::vector<Rect>r;for(const auto&p:now.pages)r.push_back(p.bounds);return r;}
    if(old_list->visual_hash==now.visual_hash)return{};
    std::vector<Rect> r;size_t count=std::max(old_list->pages.size(),now.pages.size());
    for(size_t i=0;i<count;++i){bool changed=i>=old_list->pages.size()||i>=now.pages.size();if(!changed){const auto&a=old_list->pages[i];const auto&b=now.pages[i];changed=a.page_number!=b.page_number||a.bounds.x!=b.bounds.x||a.bounds.y!=b.bounds.y||a.bounds.width!=b.bounds.width||a.bounds.height!=b.bounds.height||a.commands.size()!=b.commands.size();if(!changed)for(size_t j=0;j<a.commands.size();++j){const auto&x=a.commands[j];const auto&y=b.commands[j];if(x.kind!=y.kind||x.z!=y.z){changed=true;break;} if(x.text&&y.text){const auto&tx=*x.text;const auto&ty=*y.text;bool gdiff=tx.glyph_runs.size()!=ty.glyph_runs.size();for(size_t gi=0;!gdiff&&gi<tx.glyph_runs.size();++gi){const auto&ga=tx.glyph_runs[gi];const auto&gb=ty.glyph_runs[gi];if(ga.glyphs.size()!=gb.glyphs.size()||ga.features.size()!=gb.features.size()||ga.is_rtl!=gb.is_rtl||ga.face.face_hash!=gb.face.face_hash){gdiff=true;break;}for(size_t fi=0;!gdiff&&fi<ga.features.size();++fi)if(ga.features[fi].tag!=gb.features[fi].tag||ga.features[fi].value!=gb.features[fi].value)gdiff=true;}if(gdiff||tx.text!=ty.text||tx.bounds.x!=ty.bounds.x||tx.bounds.y!=ty.bounds.y||tx.bounds.width!=ty.bounds.width||tx.bounds.height!=ty.bounds.height||tx.foreground.a!=ty.foreground.a||tx.foreground.r!=ty.foreground.r||tx.foreground.g!=ty.foreground.g||tx.foreground.b!=ty.foreground.b||tx.highlight.a!=ty.highlight.a||tx.highlight.r!=ty.highlight.r||tx.highlight.g!=ty.highlight.g||tx.highlight.b!=ty.highlight.b||tx.bold!=ty.bold||tx.italic!=ty.italic||tx.underline!=ty.underline||tx.strike!=ty.strike||tx.all_caps!=ty.all_caps||tx.small_caps!=ty.small_caps||tx.bidi_level!=ty.bidi_level||tx.language!=ty.language||tx.size_pt!=ty.size_pt||tx.character_spacing_pt!=ty.character_spacing_pt||tx.baseline_shift_twips!=ty.baseline_shift_twips||tx.font_family!=ty.font_family){changed=true;break;}}else if((bool)x.text!=(bool)y.text){changed=true;break;}}}if(changed)r.push_back(i<now.pages.size()?now.pages[i].bounds:old_list->pages[i].bounds);}
    // Coalesce overlapping/adjacent rectangles to keep Present1's dirty list small.
    std::vector<Rect> merged;for(auto q:r){bool joined=false;for(auto&m:merged){const int32_t ax=std::max(m.x,q.x),ay=std::max(m.y,q.y),bx=std::min(m.x+m.width,q.x+q.width),by=std::min(m.y+m.height,q.y+q.height);if(ax<=bx&&ay<=by){int32_t x=std::min(m.x,q.x),y=std::min(m.y,q.y),rx=std::max(m.x+m.width,q.x+q.width),by2=std::max(m.y+m.height,q.y+q.height);m={x,y,rx-x,by2-y};joined=true;break;}}if(!joined)merged.push_back(q);}return merged;
}
} // namespace idoc::render

namespace idoc::render {
namespace {
class DisplayListWriter final {
public:
    void u8(uint8_t v) { data_.push_back(v); }
    void u32(uint32_t v) { for (int i=0;i<4;++i) data_.push_back(static_cast<uint8_t>(v>>(i*8))); }
    void u64(uint64_t v) { for (int i=0;i<8;++i) data_.push_back(static_cast<uint8_t>(v>>(i*8))); }
    void i32(int32_t v) { u32(static_cast<uint32_t>(v)); }
    void f32(float v) { uint32_t bits=0; std::memcpy(&bits,&v,sizeof(bits)); u32(bits); }
    void str(const std::string& v) { u32(static_cast<uint32_t>(v.size())); data_.insert(data_.end(),v.begin(),v.end()); }
    void boolean(bool v) { u8(v ? 1 : 0); }
    void color(const Color& c) { u8(c.r);u8(c.g);u8(c.b);u8(c.a); }
    void rect(const Rect& r) { i32(r.x);i32(r.y);i32(r.width);i32(r.height); }
    void vec_i32(const std::vector<int32_t>& v) { u32(static_cast<uint32_t>(v.size())); for (auto x:v) i32(x); }
    void vec_u32(const std::vector<uint32_t>& v) { u32(static_cast<uint32_t>(v.size())); for (auto x:v) u32(x); }
    const std::vector<uint8_t>& data() const noexcept { return data_; }
private:
    std::vector<uint8_t> data_;
};

void write_glyph_runs(DisplayListWriter& w, const TextCommand& t) {
    w.u32(static_cast<uint32_t>(t.glyph_runs.size()));
    for (const auto& gr : t.glyph_runs) {
        w.str(gr.face.family); w.str(gr.face.face_name); w.u32(gr.face.weight); w.u8(gr.face.style); w.u8(gr.face.stretch);
        w.f32(gr.face.size_pt); w.str(gr.face.locale); w.u32(gr.face.face_index); w.u64(gr.face.face_hash);
        w.u8(gr.bidi_level); w.u32(gr.script); w.boolean(gr.is_rtl); w.boolean(gr.is_sideways);
        w.u32(gr.source_begin); w.u32(gr.source_end); w.u32(gr.display_begin); w.u32(gr.display_end);
        w.u32(static_cast<uint32_t>(gr.features.size()));
        for (const auto& f : gr.features) { w.u32(f.tag); w.u32(f.value); }
        w.u32(static_cast<uint32_t>(gr.glyphs.size()));
        for (const auto& g : gr.glyphs) { w.u32(g.glyph_id); w.i32(g.advance_twips); w.i32(g.offset_x_twips); w.i32(g.offset_y_twips); }
        w.u32(static_cast<uint32_t>(gr.cluster_map.size())); for (auto x : gr.cluster_map) w.u32(x);
    }
}
}

std::vector<uint8_t> serialize_display_list(const DisplayList& list) {
    DisplayListWriter w;
    w.u32(0x53444F44u); // "DODS" — Display Object/Display Stream
    w.u32(1);
    w.u64(list.generation); w.u64(list.content_hash); w.u64(list.visual_hash);
    w.u32(static_cast<uint32_t>(list.pages.size()));
    w.u32(static_cast<uint32_t>(list.warnings.size()));
    for (const auto& warning : list.warnings) w.str(warning);
    for (const auto& page : list.pages) {
        w.u32(page.page_number); w.rect(page.bounds); w.u32(static_cast<uint32_t>(page.commands.size()));
        for (const auto& c : page.commands) {
            w.u8(static_cast<uint8_t>(c.kind)); w.u32(c.z);
            switch (c.kind) {
            case CommandKind::Page:
                w.u32(c.page->page_number); w.u32(c.page->section_page_number); w.str(c.page->section_id); w.rect(c.page->bounds); break;
            case CommandKind::Text: {
                const auto& t=*c.text; w.str(t.paragraph_id);w.str(t.run_id);w.str(t.hyperlink_target);w.str(t.text);w.str(t.source_text);w.rect(t.bounds);w.u32(t.page);w.u32(t.column);w.u32(t.source_begin);w.u32(t.source_end);w.f32(t.size_pt);w.str(t.font_family);w.color(t.foreground);w.color(t.highlight);w.color(t.underline_color);w.f32(t.character_spacing_pt);w.i32(t.baseline_shift_twips);w.str(t.language);
                uint32_t flags=(t.bold?1u:0u)|(t.italic?2u:0u)|(t.underline?4u:0u)|(t.strike?8u:0u)|(t.all_caps?16u:0u)|(t.small_caps?32u:0u);w.u32(flags);w.u8(t.bidi_level);w.vec_i32(t.cluster_advances);w.vec_u32(t.cluster_source_ends);write_glyph_runs(w,t);break; }
            case CommandKind::Image: w.str(c.image->resource_id);w.rect(c.image->bounds);w.u32(c.image->page);break;
            case CommandKind::Object: w.str(c.object->object_id);w.str(c.object->resource_id);w.rect(c.object->bounds);w.u32(c.object->page);w.u8(static_cast<uint8_t>(c.object->wrap));w.i32(c.object->shape_type ? static_cast<int32_t>(*c.object->shape_type) : -1);break;
            case CommandKind::Rect: w.rect(c.rect->bounds);w.color(c.rect->fill);w.color(c.rect->stroke);w.u32(c.rect->stroke_width);break;
            case CommandKind::Line: w.i32(c.line->x1);w.i32(c.line->y1);w.i32(c.line->x2);w.i32(c.line->y2);w.color(c.line->color);w.u32(c.line->width);break;
            case CommandKind::Border: w.rect(c.border->bounds);w.color(c.border->color);w.u32(c.border->width);w.u8(c.border->style);break;
            case CommandKind::Clip: w.rect(c.clip->bounds);break;
            case CommandKind::Table: w.str(c.table->table_id);w.rect(c.table->bounds);w.u32(c.table->page);w.u32(c.table->fragment);w.u32(c.table->nesting_depth);break;
            case CommandKind::Note: w.str(c.note->note_id);w.str(c.note->label);w.rect(c.note->bounds);w.u32(c.note->page);w.u8(static_cast<uint8_t>(c.note->kind));w.boolean(c.note->continuation);break;
            case CommandKind::Selection: w.rect(c.selection->bounds);w.color(c.selection->color);break;
            case CommandKind::Caret: w.i32(c.caret->x);w.i32(c.caret->y);w.i32(c.caret->height);w.color(c.caret->color);break;
            }
        }
    }
    return w.data();
}
} // namespace idoc::render
