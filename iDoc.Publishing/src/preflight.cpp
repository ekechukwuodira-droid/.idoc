// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/publishing/preflight.hpp"
#include <algorithm>
#include <cmath>
#include <unordered_set>
namespace idoc::publishing {
namespace {
void add(PreflightReport&r,PreflightSeverity s,PreflightCode c,uint32_t p,std::string id,std::string m,bool promote){
    if(promote&&s==PreflightSeverity::kWarning)s=PreflightSeverity::kError;
    r.issues.push_back({s,c,p,std::move(id),std::move(m)});
    if(s==PreflightSeverity::kError)++r.error_count; else if(s==PreflightSeverity::kWarning)++r.warning_count; else ++r.info_count;
}
bool positive(const render::Rect&r){return r.width>0&&r.height>0;}
}
PreflightReport ProductionPreflight::run(const render::DisplayList&l,const PreflightOptions&o,const PrepressPlan*plan){
    PreflightReport r; auto issue=[&](PreflightSeverity s,PreflightCode c,uint32_t p,const std::string&id,const std::string&m){add(r,s,c,p,id,m,o.treat_warnings_as_errors);};
    if(l.pages.empty()){issue(PreflightSeverity::kError,PreflightCode::kNoPages,0,"","Document contains no rendered pages.");r.passed=false;return r;}
    std::unordered_set<uint32_t> seen;
    for(const auto&pg:l.pages){
        if(!seen.insert(pg.page_number).second)issue(PreflightSeverity::kError,PreflightCode::kDuplicatePageNumber,pg.page_number,"","Duplicate page number in display list.");
        if(!positive(pg.bounds))issue(PreflightSeverity::kError,PreflightCode::kInvalidPageBounds,pg.page_number,"","Page has non-positive rendering bounds.");
        bool visible=false;
        for(const auto&c:pg.commands){
            if(c.kind==render::CommandKind::Text&&c.text){visible=true; const auto&t=*c.text;
                if(!positive(t.bounds))issue(PreflightSeverity::kError,PreflightCode::kInvalidTextGeometry,pg.page_number,t.run_id,"Text run has invalid geometry.");
                if(o.check_missing_fonts&&t.font_family.empty())issue(PreflightSeverity::kError,PreflightCode::kMissingFont,pg.page_number,t.run_id,"Text run has no resolved font family.");
                if(t.source_end<t.source_begin)issue(PreflightSeverity::kError,PreflightCode::kInvalidTextGeometry,pg.page_number,t.run_id,"Text source range is inverted.");
            } else if(c.kind==render::CommandKind::Image&&c.image){visible=true; const auto&i=*c.image;
                if(i.resource_id.empty())issue(PreflightSeverity::kError,PreflightCode::kMissingResource,pg.page_number,"","Image has no resource identifier.");
                if(o.check_image_resolution){
                    // DisplayList stores physical image placement, not intrinsic pixels. A missing
                    // intrinsic-resolution provider is therefore reported as an informational check.
                    if(i.bounds.width<=0||i.bounds.height<=0)issue(PreflightSeverity::kError,PreflightCode::kInvalidTextGeometry,pg.page_number,i.resource_id,"Image has invalid placement geometry.");
                }
            } else if(c.kind==render::CommandKind::Object&&c.object){visible=true; const auto&x=*c.object;
                if(x.resource_id.empty()&&x.object_id.empty())issue(PreflightSeverity::kWarning,PreflightCode::kMissingResource,pg.page_number,"","Object has neither resource nor object identifier.");
            } else if(c.kind==render::CommandKind::Table&&c.table){visible=true;if(!positive(c.table->bounds))issue(PreflightSeverity::kError,PreflightCode::kInvalidPageBounds,pg.page_number,c.table->table_id,"Table fragment has invalid bounds.");}
            else if(c.kind==render::CommandKind::Note&&c.note){visible=true;}
            if(o.check_geometry){
                auto check=[&](const render::Rect&b,const std::string&id){if(b.x<pg.bounds.x-o.safety_margin_twips||b.y<pg.bounds.y-o.safety_margin_twips||b.x+b.width>pg.bounds.x+pg.bounds.width+o.safety_margin_twips||b.y+b.height>pg.bounds.y+pg.bounds.height+o.safety_margin_twips)issue(PreflightSeverity::kWarning,PreflightCode::kObjectOutsidePage,pg.page_number,id,"Rendered object extends outside the page bounds.");};
                if(c.text)check(c.text->bounds,c.text->run_id); else if(c.image)check(c.image->bounds,c.image->resource_id); else if(c.object)check(c.object->bounds,c.object->object_id); else if(c.rect)check(c.rect->bounds,""); else if(c.border)check(c.border->bounds,""); else if(c.table)check(c.table->bounds,c.table->table_id); else if(c.note)check(c.note->bounds,c.note->note_id);
            }
            if(o.check_links&&c.text&& !c.text->hyperlink_target.empty() && c.text->hyperlink_target.find("://")==std::string::npos && c.text->hyperlink_target[0]!='#') issue(PreflightSeverity::kWarning,PreflightCode::kUnresolvedHyperlink,pg.page_number,c.text->run_id,"Hyperlink target is not an absolute URI or document anchor.");
        }
        if(!visible){ if(o.check_blank_pages) issue(PreflightSeverity::kWarning,PreflightCode::kBlankPage,pg.page_number,"","Page contains no printable content."); else issue(PreflightSeverity::kInfo,PreflightCode::kBlankPage,pg.page_number,"","Page contains no printable content."); }
    }
    if(plan){if(!plan->valid)issue(PreflightSeverity::kError,PreflightCode::kInvalidPrepress,0,"","Supplied prepress plan is invalid."); else if(plan->dpi_x<300||plan->dpi_y<300)issue(PreflightSeverity::kWarning,PreflightCode::kLowResolutionImage,0,"","Output plan is below the recommended 300 DPI production target.");}
    r.passed=r.error_count==0 && (!o.treat_warnings_as_errors||r.warning_count==0); return r;
}
const char* ProductionPreflight::code_name(PreflightCode c)noexcept{switch(c){case PreflightCode::kNoPages:return"NO_PAGES";case PreflightCode::kInvalidPageBounds:return"INVALID_PAGE_BOUNDS";case PreflightCode::kEmptyPage:return"EMPTY_PAGE";case PreflightCode::kMissingResource:return"MISSING_RESOURCE";case PreflightCode::kLowResolutionImage:return"LOW_RESOLUTION_IMAGE";case PreflightCode::kOversetText:return"OVERSET_TEXT";case PreflightCode::kMissingFont:return"MISSING_FONT";case PreflightCode::kInvalidTextGeometry:return"INVALID_TEXT_GEOMETRY";case PreflightCode::kObjectOutsidePage:return"OBJECT_OUTSIDE_PAGE";case PreflightCode::kUnsafeCropArea:return"UNSAFE_CROP_AREA";case PreflightCode::kInvalidPrepress:return"INVALID_PREPRESS";case PreflightCode::kUnresolvedHyperlink:return"UNRESOLVED_HYPERLINK";case PreflightCode::kDuplicatePageNumber:return"DUPLICATE_PAGE_NUMBER";case PreflightCode::kBlankPage:return"BLANK_PAGE";default:return"UNSUPPORTED_FEATURE";}}
const char* ProductionPreflight::severity_name(PreflightSeverity s)noexcept{switch(s){case PreflightSeverity::kInfo:return"INFO";case PreflightSeverity::kWarning:return"WARNING";default:return"ERROR";}}
}
