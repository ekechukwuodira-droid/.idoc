// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/resolve/style_resolver.hpp"
#include <algorithm>
#include <unordered_set>

namespace idoc::resolve {
const model::StyleDefinition* StyleResolver::find(const std::string& id) const {
    if (!styles_) return nullptr;
    for (const auto& s : styles_->definitions) if (s.style_id == id) return &s;
    return nullptr;
}
void StyleResolver::merge_run(ResolvedRunFormat& o,const model::RunProperties& p) const {
    if (p.font) o.font = *p.font;
    if (p.size_pt) o.size_pt = *p.size_pt;
    if (p.bold) o.bold = *p.bold;
    if (p.italic) o.italic = *p.italic;
    if (p.underline) o.underline = *p.underline;
    if (p.strikethrough) o.strikethrough = *p.strikethrough;
    if (p.character_spacing_pt) o.character_spacing_pt = *p.character_spacing_pt;
    if (p.small_caps) o.small_caps = *p.small_caps;
    if (p.all_caps) o.all_caps = *p.all_caps;
    if(p.vertical_align)o.vertical_align=*p.vertical_align;
    if(p.color)o.color=*p.color;
    if(p.highlight)o.highlight=*p.highlight;
}
void StyleResolver::merge_para(ResolvedParagraphFormat& o,const model::ParagraphProperties& p) const {
    if (p.indent) o.indent = *p.indent;
    if (p.spacing) o.spacing = *p.spacing;
    if (p.alignment) o.alignment = *p.alignment;
    if (p.keep_with_next) o.keep_with_next = *p.keep_with_next;
    if (p.keep_lines_together) o.keep_lines_together = *p.keep_lines_together;
    if(p.page_break_before)o.page_break_before=*p.page_break_before;
    if(p.widow_lines)o.widow_lines=std::max<uint32_t>(1,*p.widow_lines);
    if(p.orphan_lines)o.orphan_lines=std::max<uint32_t>(1,*p.orphan_lines);
    if(p.tab_stops){ std::vector<ResolvedTabStop> v; for(auto& t:*p.tab_stops)v.push_back({t.position_twips,t.alignment,t.leader}); o.tab_stops=std::move(v); }
    if(p.borders)o.borders=*p.borders;
    if(p.shading)o.shading=*p.shading;
}
ResolvedRunFormat StyleResolver::resolve_run(const model::Paragraph& p,const model::Run& r) const {
    ResolvedRunFormat o;
    std::string sid=p.style_id.value_or("");
    std::vector<const model::StyleDefinition*> chain;
    std::unordered_set<std::string> seen;
    while(!sid.empty() && seen.insert(sid).second){auto* s=find(sid); if(!s)break; chain.push_back(s); sid=s->based_on.value_or("");}
    for(auto it=chain.rbegin();it!=chain.rend();++it) if((*it)->run_props)merge_run(o,*(*it)->run_props);
    if(r.direct_props){ if(r.direct_props->style_id){ std::vector<const model::StyleDefinition*> c; std::string x=*r.direct_props->style_id; seen.clear(); while(!x.empty()&&seen.insert(x).second){auto*s=find(x);if(!s)break;c.push_back(s);x=s->based_on.value_or("");} for(auto it=c.rbegin();it!=c.rend();++it)if((*it)->run_props)merge_run(o,*(*it)->run_props); } merge_run(o,*r.direct_props); }
    return o;
}
ResolvedRunFormat StyleResolver::resolve_run(const std::optional<std::string>& sid,std::nullopt_t) const {
    model::Paragraph p; p.style_id=sid; model::Run r; r.run_id=""; return resolve_run(p,r);
}
ResolvedRunFormat StyleResolver::resolve_run(const model::Paragraph& p,const std::optional<model::RunProperties>& d) const {
    model::Run r; r.run_id=""; r.direct_props=d; return resolve_run(p,r);
}
ResolvedParagraphFormat StyleResolver::resolve_paragraph(const model::Paragraph& p) const {
    ResolvedParagraphFormat o; std::string sid=p.style_id.value_or(""); std::vector<const model::StyleDefinition*> c; std::unordered_set<std::string> seen;
    while(!sid.empty()&&seen.insert(sid).second){auto*s=find(sid);if(!s)break;c.push_back(s);sid=s->based_on.value_or("");}
    for(auto it=c.rbegin();it!=c.rend();++it)if((*it)->paragraph_props)merge_para(o,*(*it)->paragraph_props);
    if (p.direct_props) merge_para(o, *p.direct_props);
    if (labels_ && numbering_ && p.list_ref) {
        auto label = labels_->find(p.paragraph_id);
        if (label != labels_->end() && !label->second.empty()) {
            const std::size_t level = std::min<std::size_t>(std::max<int32_t>(0, p.list_ref->level), model::kNumberingLevelCount - 1);
            const model::LevelDefinition* def = nullptr;
            for (const auto& inst : numbering_->instances) {
                if (inst.instance_id != p.list_ref->instance_id) continue;
                for (const auto& a : numbering_->abstract_nums) if (a.abstract_num_id == inst.abstract_num_id) { def = &a.levels[level]; break; }
                break;
            }
            const int32_t left = def && def->indent.left > 0 ? def->indent.left : static_cast<int32_t>(720 * (level + 1));
            const int32_t hang = def && def->indent.hanging > 0 ? def->indent.hanging : 360;
            // The list level sets the indent unless the paragraph has its own (Word's precedence).
            const bool direct_indent = p.direct_props && p.direct_props->indent.has_value();
            if (!direct_indent) o.indent.left = left;
            // Text of every line starts at the left indent; the label hangs in front of the first line.
            o.indent.first_line = 0; o.indent.hanging = 0;
            o.list_label = label->second;
            o.list_label_indent = static_cast<uint32_t>(std::min<int32_t>(hang, std::max<int32_t>(0, o.indent.left)));
            // A label wider than the hanging space pushes the first line's text right, as Word's tab after the number does.
            int32_t chars = 0; for (unsigned char ch : label->second) if ((ch & 0xC0) != 0x80) ++chars;
            const int32_t estimate = chars * 130 + 90;
            if (estimate > static_cast<int32_t>(o.list_label_indent)) o.indent.first_line = estimate - static_cast<int32_t>(o.list_label_indent);
        }
    }
    return o;
}
std::vector<StyleDiagnostic> StyleResolver::validate() const {
    std::vector<StyleDiagnostic> out; if(!styles_)return out; std::unordered_set<std::string> ids;
    for(const auto&s:styles_->definitions){if(s.style_id.empty())out.push_back({"", "Style has empty ID",true}); else if(!ids.insert(s.style_id).second)out.push_back({s.style_id,"Duplicate style ID",true});
        if(s.based_on && !find(*s.based_on))out.push_back({s.style_id,"Missing based-on style: "+*s.based_on,true});
        if (s.based_on) {
            if (const auto* parent = find(*s.based_on)) {
                const bool compatible =
                    s.type == parent->type ||
                    s.type == model::StyleType::kLinked ||
                    parent->type == model::StyleType::kLinked;
                if (!compatible)
                    out.push_back({s.style_id, "Style based-on type is incompatible with parent style", true});
            }
        }
        std::unordered_set<std::string> chain; std::string x=s.style_id; while(!x.empty()&&chain.insert(x).second){auto*q=find(x);if(!q)break;x=q->based_on.value_or("");}
        if(!x.empty())out.push_back({s.style_id,"Style inheritance cycle detected",true});
    } return out;
}
}