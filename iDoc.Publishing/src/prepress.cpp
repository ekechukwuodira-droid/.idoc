// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/publishing/prepress.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winspool.h>
#endif

namespace idoc::publishing {
namespace {
constexpr int32_t kMaxDpi=2400;
constexpr int32_t kMaxSheetTwips=200000;
bool finite_pos(float v){return std::isfinite(v)&&v>0.0f;}
std::vector<uint32_t> pages_for(const render::DisplayList& list,const PrepressSettings&s){
    std::vector<uint32_t> p; uint32_t last=s.last_page?s.last_page:std::numeric_limits<uint32_t>::max();
    for(const auto&pg:list.pages) if(pg.page_number>=s.first_page&&pg.page_number<=last) p.push_back(pg.page_number);
    return p;
}
void add_marks(std::vector<CropMark>& out,float x,float y,float w,float h,int32_t len,int32_t off){
    const float l=float(len),o=float(off);
    out.push_back({x-o-l,y,x-o,y}); out.push_back({x,y-o-l,x,y-o});
    out.push_back({x+w+o,y,x+w+o+l,y}); out.push_back({x+w,y-o-l,x+w,y-o});
    out.push_back({x-o-l,y+h,x-o,y+h}); out.push_back({x,y+h+o,x,y+h+o+l});
    out.push_back({x+w+o,y+h,x+w+o+l,y+h}); out.push_back({x+w,y+h+o,x+w,y+h+o+l});
}
}
bool PrepressPlanner::validate(const PrepressSettings&s,std::string*e){
    auto fail=[&](const char*m){if(e)*e=m;return false;};
    if(s.first_page==0) return fail("first page must be at least 1");
    if(s.last_page&&s.last_page<s.first_page) return fail("last page precedes first page");
    if(!finite_pos(s.scale)||s.scale>10.0f) return fail("scale must be finite and between 0 and 10");
    if(s.bleed_twips<0||s.bleed_twips>7200) return fail("bleed must be between 0 and 5 inches");
    if(s.crop_mark_length_twips<0||s.crop_mark_offset_twips<0) return fail("crop mark dimensions cannot be negative");
    if(s.sheet_width_twips<=0||s.sheet_height_twips<=0||s.sheet_width_twips>kMaxSheetTwips||s.sheet_height_twips>kMaxSheetTwips) return fail("sheet dimensions are invalid");
    if(s.printable_width_twips<0||s.printable_height_twips<0) return fail("printable dimensions cannot be negative");
    if(s.dpi_x<72||s.dpi_y<72||s.dpi_x>kMaxDpi||s.dpi_y>kMaxDpi) return fail("DPI must be between 72 and 2400");
    if(s.imposition==ImpositionKind::kBooklet && s.signature_pages && (s.signature_pages<4||s.signature_pages%4)) return fail("booklet signature size must be a multiple of 4");
    return true;
}
std::vector<uint32_t> PrepressPlanner::select_pages(const render::DisplayList&l,const PrepressSettings&s){return pages_for(l,s);}
std::vector<CropMark> PrepressPlanner::make_crop_marks(float x,float y,float w,float h,int32_t len,int32_t off){std::vector<CropMark> r;if(len>0)add_marks(r,x,y,w,h,len,off);return r;}
std::vector<SeparationPlate> PrepressPlanner::make_separations(bool enabled){if(!enabled)return {{ColorChannel::kComposite,"Composite"}};return {{ColorChannel::kCyan,"Cyan"},{ColorChannel::kMagenta,"Magenta"},{ColorChannel::kYellow,"Yellow"},{ColorChannel::kBlack,"Black"}};}
bool PrepressPlanner::build_plan(const render::DisplayList&l,const PrepressSettings&s,PrepressPlan&p,std::string*e){
    p=PrepressPlan{}; if(!validate(s,e))return false; if(l.pages.empty()){if(e)*e="display list has no pages";return false;}
    p.source_pages=pages_for(l,s); if(p.source_pages.empty()){if(e)*e="no pages selected";return false;}
    p.effective_scale=s.scale;p.dpi_x=s.dpi_x;p.dpi_y=s.dpi_y;p.mirrored=s.mirror;p.inverted=s.inverse;p.separations=make_separations(s.color_separations);
    const float sw=float(s.sheet_width_twips),sh=float(s.sheet_height_twips),usable_w=float(s.printable_width_twips?s.printable_width_twips:s.sheet_width_twips),usable_h=float(s.printable_height_twips?s.printable_height_twips:s.sheet_height_twips);
    auto page_by_number=[&](uint32_t n)->const render::PageDisplayList*{for(const auto&pg:l.pages)if(pg.page_number==n)return &pg;return nullptr;};
    if(s.imposition==ImpositionKind::kNone){for(uint32_t n:p.source_pages){auto*pg=page_by_number(n);if(!pg)continue;float w=float(pg->bounds.width),h=float(pg->bounds.height);float sc=s.scale;if(s.fit_to_page&&w>0&&h>0)sc*=std::min(usable_w/w,usable_h/h);float x=(sw-w*sc)/2.0f,y=(sh-h*sc)/2.0f;PrintSheet sheet;sheet.sheet_number=uint32_t(p.sheets.size()+1);sheet.front=true;sheet.placements.push_back({n,false,s.mirror,x,y,w*sc,h*sc,0,sc});if(s.crop_marks)sheet.crop_marks=make_crop_marks(x,y,w*sc,h*sc,s.crop_mark_length_twips,s.crop_mark_offset_twips);p.sheets.push_back(std::move(sheet));}}
    else {
        std::vector<uint32_t> order=p.source_pages;uint32_t sig=s.signature_pages?s.signature_pages:uint32_t(((order.size()+3)/4)*4);for(std::size_t base=0;base<order.size();base+=sig){std::size_t count=std::min<std::size_t>(sig,order.size()-base);std::size_t padded=((count+3)/4)*4;std::vector<uint32_t> v(order.begin()+base,order.begin()+base+count);while(v.size()<padded)v.push_back(0);for(std::size_t sheet=0;sheet<padded/4;++sheet){uint32_t left=v[padded-1-sheet*2],right=v[sheet*2],back_left=v[sheet*2+1],back_right=v[padded-2-sheet*2];for(int side=0;side<2;++side){PrintSheet shh;shh.sheet_number=uint32_t(p.sheets.size()+1);shh.front=side==0;float half=sw/2.0f;auto place=[&](uint32_t n,float x){if(n==0){shh.placements.push_back({0,true,s.mirror,x,(sh-sh*0.9f)/2.0f,half*0.9f,sh*0.9f,0,s.scale});return;}auto*pg=page_by_number(n);if(!pg)return;float w=float(pg->bounds.width),h=float(pg->bounds.height),sc=s.scale;if(s.fit_to_page&&w>0&&h>0)sc*=std::min((half)/w,usable_h/h);float yy=(sh-h*sc)/2.0f;shh.placements.push_back({n,false,s.mirror,x+(half-w*sc)/2.0f,yy,w*sc,h*sc,0,sc});};if(side==0){place(left,0);place(right,half);}else{place(back_left,0);place(back_right,half);}if(s.crop_marks)for(const auto&q:shh.placements){auto marks=make_crop_marks(q.x,q.y,q.width,q.height,s.crop_mark_length_twips,s.crop_mark_offset_twips);shh.crop_marks.insert(shh.crop_marks.end(),marks.begin(),marks.end());}p.sheets.push_back(std::move(shh));}}}
    }
    p.valid=!p.sheets.empty();if(!p.valid&&e)*e="prepress plan contains no sheets";return p.valid;
}

PrinterCapabilities PrinterCapabilityQuery::query(const std::string&name){
    PrinterCapabilities c;c.printer_name=name;
#ifdef _WIN32
    wchar_t default_name[512]{};DWORD len=512;if(c.printer_name.empty()&&GetDefaultPrinterW(default_name,&len))c.printer_name=std::string(default_name,default_name+len-1);
    if(c.printer_name.empty()){c.diagnostic="no printer selected";return c;}
    std::wstring w(c.printer_name.begin(),c.printer_name.end());HANDLE h=nullptr;if(!OpenPrinterW(const_cast<LPWSTR>(w.c_str()),&h,nullptr)){c.diagnostic="OpenPrinter failed";return c;}
    LONG bytes=DocumentPropertiesW(nullptr,h,const_cast<LPWSTR>(w.c_str()),nullptr,nullptr,0);if(bytes>0){auto*dm=static_cast<DEVMODEW*>(GlobalAlloc(GPTR,bytes));if(dm&&DocumentPropertiesW(nullptr,h,const_cast<LPWSTR>(w.c_str()),dm,nullptr,DM_OUT_BUFFER)>0){HDC dc=CreateDCW(L"WINSPOOL",w.c_str(),nullptr,dm);if(dc){c.available=true;c.dpi_x=GetDeviceCaps(dc,LOGPIXELSX);c.dpi_y=GetDeviceCaps(dc,LOGPIXELSY);c.printable_width_px=GetDeviceCaps(dc,HORZRES);c.printable_height_px=GetDeviceCaps(dc,VERTRES);c.color=GetDeviceCaps(dc,NUMCOLORS)>2;c.duplex=(dm->dmFields&DM_DUPLEX)!=0;c.collate=(dm->dmFields&DM_COLLATE)!=0;DeleteDC(dc);}}if(dm)GlobalFree(dm);}ClosePrinter(h);if(!c.available)c.diagnostic="printer device context unavailable";
#else
    c.diagnostic="native printer capability query is available on Windows only";
#endif
    return c;
}
} // namespace idoc::publishing
