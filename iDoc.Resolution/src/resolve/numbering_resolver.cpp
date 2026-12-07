// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/resolve/numbering_resolver.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>

namespace idoc::resolve {
namespace {
std::string alpha(uint32_t n, bool upper) { std::string s; if (!n) return s; while (n) { --n; s.push_back(static_cast<char>((upper ? 'A' : 'a') + (n % 26))); n /= 26; } std::reverse(s.begin(), s.end()); return s; }
std::string roman(uint32_t n, bool upper) { static const std::pair<uint32_t,const char*> a[]={{1000,"m"},{900,"cm"},{500,"d"},{400,"cd"},{100,"c"},{90,"xc"},{50,"l"},{40,"xl"},{10,"x"},{9,"ix"},{5,"v"},{4,"iv"},{1,"i"}}; std::string s; for (auto [v,c]:a) while(n>=v){s+=c;n-=v;} if(upper) for(char& c:s)c=static_cast<char>(c-'a'+'A'); return s; }
std::string format(uint32_t n, model::NumberFormat f) {
    switch(f){case model::NumberFormat::kUpperRoman:return roman(n,true);case model::NumberFormat::kLowerRoman:return roman(n,false);case model::NumberFormat::kUpperLetter:return alpha(n,true);case model::NumberFormat::kLowerLetter:return alpha(n,false);case model::NumberFormat::kOrdinal:{std::string s=std::to_string(n); return s + ((n%100>=11&&n%100<=13)?"th":(n%10==1?"st":n%10==2?"nd":n%10==3?"rd":"th"));} default:return std::to_string(n);}
}
std::string utf8(uint32_t cp) {
    if (cp <= 0x7f) return std::string(1, static_cast<char>(cp));
    std::string s; if(cp<=0x7ff){s.resize(2);s[0]=char(0xc0|(cp>>6));s[1]=char(0x80|(cp&0x3f));}
    else if(cp<=0xffff){s.resize(3);s[0]=char(0xe0|(cp>>12));s[1]=char(0x80|((cp>>6)&0x3f));s[2]=char(0x80|(cp&0x3f));}
    else {s.resize(4);s[0]=char(0xf0|(cp>>18));s[1]=char(0x80|((cp>>12)&0x3f));s[2]=char(0x80|((cp>>6)&0x3f));s[3]=char(0x80|(cp&0x3f));} return s;
}
}

std::unordered_map<std::string,ResolvedNumbering> NumberingResolver::resolve_all(const std::vector<model::Paragraph>& paragraphs) const {
    model::DocumentIndex empty;
    return resolve_all(paragraphs, empty);
}

std::unordered_map<std::string,ResolvedNumbering> NumberingResolver::resolve_all(const std::vector<model::Paragraph>& paragraphs, const model::DocumentIndex& index) const {
    std::unordered_map<std::string,ResolvedNumbering> out; if(!definitions_) return out;
    using Counters = std::array<int64_t, model::kNumberingLevelCount>;
    std::unordered_map<std::string,Counters> counters;
    std::unordered_map<std::string,std::string> last_section;
    std::unordered_map<std::string,int> last_level;
    std::unordered_map<std::string, bool> consumed_overrides;
    for(const auto& p:paragraphs){
        if(!p.list_ref) continue;
        auto ii=std::find_if(definitions_->instances.begin(),definitions_->instances.end(),[&](const auto&i){return i.instance_id==p.list_ref->instance_id;});
        if(ii==definitions_->instances.end()) continue;
        auto ai=std::find_if(definitions_->abstract_nums.begin(),definitions_->abstract_nums.end(),[&](const auto&a){return a.abstract_num_id==ii->abstract_num_id;});
        if(ai==definitions_->abstract_nums.end()) continue;
        const std::size_t level=std::min<std::size_t>(std::max<int32_t>(0,p.list_ref->level),model::kNumberingLevelCount-1);
        auto& c=counters[ii->instance_id];
        const auto* sec=index.section_of_paragraph(p.paragraph_id);
        const std::string sid=sec?sec->section_id:std::string{};
        if(ii->instance_id.empty() || last_section[ii->instance_id]!=sid) {
            const bool first = last_section.find(ii->instance_id)==last_section.end();
            if(!first && ai->levels[level].restart_rule.kind==model::RestartRule::Kind::kRestartEachSection) c.fill(0);
            last_section[ii->instance_id]=sid;
        }
        const int previous=last_level.count(ii->instance_id)?last_level[ii->instance_id]:-1;
        if(previous>=0 && level<=static_cast<std::size_t>(previous)) {
            // A new item at this level keeps its own counter and resets only
            // deeper levels. Resetting c[level] here makes peer items repeat
            // the same number instead of incrementing.
            for(std::size_t k=level+1;k<c.size();++k) c[k]=0;
        }
        const auto& l=ai->levels[level];
        if(c[level]==0) c[level]=l.start_at-1;
        // An instance override is a seed for a level, not a value to apply
        // on every paragraph. Applying it repeatedly used to pin an entire
        // list to the override start value. Consume each level override once
        // per numbering instance/restart boundary.
        const std::string override_key = ii->instance_id + ":" + std::to_string(level);
        if (ii->overrides) {
            for (const auto& o : *ii->overrides) {
                if (o.level == static_cast<int32_t>(level) && o.start_at && !consumed_overrides[override_key]) {
                    c[level] = *o.start_at - 1;
                    consumed_overrides[override_key] = true;
                    break;
                }
            }
        }
        ++c[level];
        if(l.restart_rule.kind==model::RestartRule::Kind::kRestartAfterHigherLevel && l.restart_rule.level_index && previous>=0 && level>static_cast<std::size_t>(*l.restart_rule.level_index)) {
            for(std::size_t k=level;k<c.size();++k) c[k]=l.start_at-1;
            ++c[level];
        }
        last_level[ii->instance_id]=static_cast<int>(level);
        ResolvedNumbering r; r.level=static_cast<uint32_t>(level); if(l.number_run_props) r.number_run_props=*l.number_run_props;
        if(l.format==model::NumberFormat::kBullet) r.display_text=l.bullet_glyph?utf8(*l.bullet_glyph):"•";
        else if(l.format==model::NumberFormat::kImage) r.display_text=l.bullet_image?"[image]":"";
        else {
            for(std::size_t i=0;i<l.text_pattern.size();++i){
                if(l.text_pattern[i]=='%'&&i+1<l.text_pattern.size()&&l.text_pattern[i+1]>='1'&&l.text_pattern[i+1]<='9') {const std::size_t ref=static_cast<std::size_t>(l.text_pattern[++i]-'1'); const uint32_t value=ref<c.size()?static_cast<uint32_t>(std::max<int64_t>(0,c[ref])):0; const auto rf=ref<ai->levels.size()?ai->levels[ref].format:model::NumberFormat::kDecimal; r.display_text+=format(value,rf);} else r.display_text+=l.text_pattern[i];
            }
            if(r.display_text.empty()) r.display_text=format(static_cast<uint32_t>(c[level]),l.format);
        }
        out[p.paragraph_id]=std::move(r);
    }
    return out;
}
}
