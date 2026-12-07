// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/publishing/publishing.hpp"
#include <algorithm>
#include <cmath>
#include <sstream>
#include <iomanip>
#include <unordered_map>
#include <limits>
#include <set>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winspool.h>
#pragma comment(lib, "winspool.lib")
#endif

namespace idoc::publishing {
namespace {
std::string pdf_escape(const std::string& s) { std::string o; for(unsigned char c:s){ if(c=='('||c==')'||c=='\\'){o+='\\';o+=char(c);} else if(c>=32&&c<127)o+=char(c); else o+='?'; } return o; }
std::string pdf_num(double v){ std::ostringstream x;x<<std::fixed<<std::setprecision(2)<<v;return x.str(); }
void put_obj(std::ostringstream& x,int id,const std::string& body,std::vector<long>& offs){ if (offs.size() <= static_cast<std::size_t>(id)) offs.resize(static_cast<std::size_t>(id)+1,0); offs[static_cast<std::size_t>(id)]=long(x.tellp()); x<<id<<" 0 obj\n"<<body<<"\nendobj\n";}
int utf8_codepoint_count(const std::string& s){int n=0;for(std::size_t i=0;i<s.size();){unsigned char c=s[i];std::size_t k=(c<0x80)?1:(c<0xE0?2:(c<0xF0?3:4));if(k==0||i+k>s.size())return n;i+=k;++n;}return n;}
bool erase_codepoints(std::string& s,uint64_t off,uint64_t count){std::size_t begin=0,end=0;uint64_t cp=0;while(begin<s.size()&&cp<off){unsigned char c=s[begin];begin+=(c<0x80)?1:(c<0xE0?2:(c<0xF0?3:4));++cp;}end=begin;while(end<s.size()&&cp<off+count){unsigned char c=s[end];end+=(c<0x80)?1:(c<0xE0?2:(c<0xF0?3:4));++cp;}if(cp<off)return false;s.erase(begin,end-begin);return true;}
bool jpeg_size(const std::vector<uint8_t>& b,int& w,int& h){
    if(b.size()<4||b[0]!=0xFF||b[1]!=0xD8)return false;
    std::size_t p=2;
    while(p+9<b.size()){
        if(b[p]!=0xFF){++p;continue;} while(p<b.size()&&b[p]==0xFF)++p; if(p>=b.size())break;
        const uint8_t marker=b[p++]; if(marker==0xD9||marker==0xDA)break;
        if(marker>=0xD0&&marker<=0xD7)continue; if(p+2>b.size())break;
        const uint16_t len=uint16_t(b[p]<<8|b[p+1]); if(len<2||p+len>b.size())break;
        const bool sof=(marker>=0xC0&&marker<=0xC3)||(marker>=0xC5&&marker<=0xC7)||(marker>=0xC9&&marker<=0xCB)||(marker>=0xCD&&marker<=0xCF);
        if(sof&&len>=7){h=int(b[p+3]<<8|b[p+4]);w=int(b[p+5]<<8|b[p+6]);return w>0&&h>0;}
        p+=len;
    } return false;
}


std::vector<uint8_t> pdf_utf16be(const std::string& s) {
    std::vector<uint8_t> out{0xFE,0xFF};
    for (std::size_t i=0;i<s.size();) {
        uint32_t cp=0; unsigned char c=s[i]; std::size_t n=1;
        if(c<0x80) cp=c;
        else if((c&0xE0)==0xC0 && i+1<s.size()){cp=((c&0x1F)<<6)|(s[i+1]&0x3F);n=2;}
        else if((c&0xF0)==0xE0 && i+2<s.size()){cp=((c&0x0F)<<12)|((s[i+1]&0x3F)<<6)|(s[i+2]&0x3F);n=3;}
        else if((c&0xF8)==0xF0 && i+3<s.size()){cp=((c&0x07)<<18)|((s[i+1]&0x3F)<<12)|((s[i+2]&0x3F)<<6)|(s[i+3]&0x3F);n=4;}
        else { cp=0xFFFD; }
        i+=n;
        if(cp<=0xFFFF){out.push_back(uint8_t(cp>>8));out.push_back(uint8_t(cp));}
        else {cp-=0x10000;uint16_t hi=uint16_t(0xD800|(cp>>10)),lo=uint16_t(0xDC00|(cp&0x3FF));out.push_back(uint8_t(hi>>8));out.push_back(uint8_t(hi));out.push_back(uint8_t(lo>>8));out.push_back(uint8_t(lo));}
    }
    return out;
}
bool needs_unicode_pdf_font(const std::string& s){for(std::size_t i=0;i<s.size();){unsigned char c=s[i];if(c<0x80){++i;continue;}if((c&0xE0)==0xC0&&i+1<s.size()){uint32_t cp=((c&0x1F)<<6)|(s[i+1]&0x3F);if(cp>=0xA0&&cp<=0xFF){i+=2;continue;}}return true;}return false;}
std::string pdf_winansi_escape(const std::string& s){std::string o;for(std::size_t i=0;i<s.size();){unsigned char c=s[i];uint32_t cp=c;if(c<0x80){++i;}else if((c&0xE0)==0xC0&&i+1<s.size()){cp=((c&0x1F)<<6)|(s[i+1]&0x3F);i+=2;}else{cp='?';++i;}if(cp=='('||cp==')'||cp=='\\'){o+='\\';o+=char(cp);}else if(cp>=32&&cp<127){o+=char(cp);}else if(cp>=0xA0&&cp<=0xFF){char oct[8];std::snprintf(oct,sizeof(oct),"\\%03o",unsigned(cp));o+=oct;}else{o+='?';}}return o;}
std::string pdf_hex(const std::vector<uint8_t>& b){static const char* h="0123456789ABCDEF";std::string o="<";for(auto c:b){o+=h[c>>4];o+=h[c&15];}o+='>';return o;}

bool insert_at_codepoint(std::string& s,uint64_t off,const std::string& text){std::size_t pos=0;uint64_t cp=0;while(pos<s.size()&&cp<off){unsigned char c=s[pos];pos+=(c<0x80)?1:(c<0xE0?2:(c<0xF0?3:4));++cp;}if(cp<off)return false;s.insert(pos,text);return true;}
}

PdfStatus PdfWriter::write(const render::DisplayList& list,const PdfOptions& options,std::vector<uint8_t>& out,const ResourceProvider& resources){
    if(list.pages.empty()) return {PdfError::kInvalidDisplayList,"display list has no pages"};
    std::set<std::string> image_ids;
    for(const auto& p:list.pages) for(const auto& c:p.commands)
        if(c.kind==render::CommandKind::Image && c.image && !c.image->resource_id.empty()) image_ids.insert(c.image->resource_id);
    struct ImageRes { std::string id, name, subtype; std::vector<uint8_t> data; int width=1,height=1; int obj=0; };
    std::vector<ImageRes> images;
    for(const auto& id:image_ids){
        if(!resources) return {PdfError::kUnsupportedResource,"PDF contains images but no resource provider was supplied"};
        std::vector<uint8_t> bytes; std::string mime;
        if(!resources(id,bytes,mime)) return {PdfError::kUnsupportedResource,"image resource unavailable: "+id};
        if(mime!="image/jpeg" && mime!="image/jpg") return {PdfError::kUnsupportedResource,"PDF image export currently requires JPEG resources: "+id};
        ImageRes r; r.id=id;
        if(!jpeg_size(bytes,r.width,r.height)) return {PdfError::kUnsupportedResource,"invalid JPEG resource: "+id}; r.name="Im"+std::to_string(images.size()+1); r.subtype="DCTDecode"; r.data=std::move(bytes); images.push_back(std::move(r));
    }
    std::ostringstream x; x<<"%PDF-1.4\n%\xE2\xE3\xCF\xD3\n"; std::vector<long> off(1,0);
    const int pages_id=2,catalog_id=1; std::vector<int> page_ids,content_ids;
    int next=3; for(std::size_t i=0;i<list.pages.size();++i){page_ids.push_back(next++);content_ids.push_back(next++);}
    const int font_id=next++;
    const int font_bold_id=next++;
    const int font_italic_id=next++;
    const int font_bi_id=next++;
    const int unicode_font_id=next++;
    for(auto& im:images) im.obj=next++;
    struct LinkAnnot { std::size_t page=0; render::Rect bounds{}; std::string target; int obj=0; };
    std::vector<LinkAnnot> links;
    if(options.include_annotations) for(std::size_t pi=0;pi<list.pages.size();++pi) for(const auto& c:list.pages[pi].commands) if(c.kind==render::CommandKind::Text && c.text && !c.text->hyperlink_target.empty() && c.text->hyperlink_target.rfind("#",0)!=0) links.push_back({pi,c.text->bounds,c.text->hyperlink_target,0});
    for(auto& l:links) l.obj=next++;
    const int info_id=next++,names_id=next++;
    std::ostringstream kids; for(int id:page_ids)kids<<id<<" 0 R ";
    put_obj(x,catalog_id,"<< /Type /Catalog /Pages 2 0 R /PageMode /UseNone >>",off);
    put_obj(x,pages_id,"<< /Type /Pages /Count "+std::to_string(page_ids.size())+" /Kids [ "+kids.str()+"] >>",off);
    auto image_obj=[&](const std::string& id)->int { for(const auto& im:images) if(im.id==id) return im.obj; return 0; };
    for(std::size_t i=0;i<list.pages.size();++i){
        const auto&p=list.pages[i]; std::ostringstream content; content<<"q\n";
        double w=p.bounds.width?p.bounds.width*72.0/1440.0:612.0,h=p.bounds.height?p.bounds.height*72.0/1440.0:792.0;
        for(const auto&cmd:p.commands){
            if(cmd.kind==render::CommandKind::Text&&cmd.text){const auto&t=*cmd.text;double fs=std::max(1.0,double(t.size_pt));double px=t.bounds.x*72.0/1440.0,py=h-(t.bounds.y+t.bounds.height)*72.0/1440.0+t.baseline_shift_twips*72.0/1440.0;
                if(t.highlight.a) content<<pdf_num(t.highlight.r/255.0)<<" "<<pdf_num(t.highlight.g/255.0)<<" "<<pdf_num(t.highlight.b/255.0)<<" rg "<<pdf_num(px)<<" "<<pdf_num(py)<<" "<<pdf_num(t.bounds.width*72.0/1440.0)<<" "<<pdf_num(t.bounds.height*72.0/1440.0)<<" re f\n";
                const bool uni = needs_unicode_pdf_font(t.text);
                const char* fname = uni ? "F2" : (t.bold && t.italic ? "F1BI" : t.bold ? "F1B" : t.italic ? "F1I" : "F1");
                content<<"BT /"<<fname<<" "<<pdf_num(fs)<<" Tf ";
                if(std::fabs(t.character_spacing_pt)>1e-4) content<<pdf_num(t.character_spacing_pt)<<" Tc ";
                content<<pdf_num(t.foreground.r/255.0)<<" "<<pdf_num(t.foreground.g/255.0)<<" "<<pdf_num(t.foreground.b/255.0)<<" rg 1 0 0 1 "<<pdf_num(px)<<" "<<pdf_num(py)<<" Tm "<<(uni?pdf_hex(pdf_utf16be(t.text)):"("+pdf_winansi_escape(t.text)+")")<<" Tj";
                if(std::fabs(t.character_spacing_pt)>1e-4) content<<" 0 Tc";
                content<<" ET\n";
                if(t.underline) content<<pdf_num(t.underline_color.r/255.0)<<" "<<pdf_num(t.underline_color.g/255.0)<<" "<<pdf_num(t.underline_color.b/255.0)<<" RG 0.6 w "<<pdf_num(px)<<" "<<pdf_num(py-1.5)<<" m "<<pdf_num(px+t.bounds.width*72.0/1440.0)<<" "<<pdf_num(py-1.5)<<" l S\n";
                if(t.strike) content<<pdf_num(t.foreground.r/255.0)<<" "<<pdf_num(t.foreground.g/255.0)<<" "<<pdf_num(t.foreground.b/255.0)<<" RG 0.6 w "<<pdf_num(px)<<" "<<pdf_num(py+t.bounds.height*0.45*72.0/1440.0)<<" m "<<pdf_num(px+t.bounds.width*72.0/1440.0)<<" "<<pdf_num(py+t.bounds.height*0.45*72.0/1440.0)<<" l S\n";
            } else if(cmd.kind==render::CommandKind::Image&&cmd.image){
                const auto& im=*cmd.image; const int oid=image_obj(im.resource_id); if(!oid) return {PdfError::kUnsupportedResource,"image object mapping failed"};
                double xx=im.bounds.x*72.0/1440.0, yy=h-(im.bounds.y+im.bounds.height)*72.0/1440.0, rw=im.bounds.width*72.0/1440.0, rh=im.bounds.height*72.0/1440.0;
                content<<"q "<<pdf_num(rw)<<" 0 0 "<<pdf_num(rh)<<" "<<pdf_num(xx)<<" "<<pdf_num(yy)<<" cm /Im"<<std::distance(images.begin(),std::find_if(images.begin(),images.end(),[&](const ImageRes& r){return r.obj==oid;}))+1<<" Do Q\n";
            } else if(cmd.kind==render::CommandKind::Rect&&cmd.rect){auto&r=*cmd.rect;double xx=r.bounds.x*72.0/1440.0,yy=h-(r.bounds.y+r.bounds.height)*72.0/1440.0,rw=r.bounds.width*72.0/1440.0,rh=r.bounds.height*72.0/1440.0;content<<pdf_num(r.fill.r/255.0)<<" "<<pdf_num(r.fill.g/255.0)<<" "<<pdf_num(r.fill.b/255.0)<<" rg "<<pdf_num(xx)<<" "<<pdf_num(yy)<<" "<<pdf_num(rw)<<" "<<pdf_num(rh)<<" re f\n";}
            else if(cmd.kind==render::CommandKind::Line&&cmd.line){auto&l=*cmd.line;content<<pdf_num(l.color.r/255.0)<<" "<<pdf_num(l.color.g/255.0)<<" "<<pdf_num(l.color.b/255.0)<<" RG "<<l.width*72.0/1440.0<<" w "<<l.x1*72.0/1440.0<<" "<<h-l.y1*72.0/1440.0<<" m "<<l.x2*72.0/1440.0<<" "<<h-l.y2*72.0/1440.0<<" l S\n";}
            else if(cmd.kind==render::CommandKind::Border&&cmd.border){auto&b=*cmd.border;double xx=b.bounds.x*72.0/1440.0,yy=h-(b.bounds.y+b.bounds.height)*72.0/1440.0;content<<pdf_num(b.color.r/255.0)<<" "<<pdf_num(b.color.g/255.0)<<" "<<pdf_num(b.color.b/255.0)<<" RG "<<b.width*72.0/1440.0<<" w "<<pdf_num(xx)<<" "<<pdf_num(yy)<<" "<<pdf_num(b.bounds.width*72.0/1440.0)<<" "<<pdf_num(b.bounds.height*72.0/1440.0)<<" re S\n";}
        }
        if(options.include_page_numbers){content<<"BT /F1 8 Tf 0 0 0 rg 1 0 0 1 "<<pdf_num(w/2.0-12)<<" 18 Tm ("<<p.page_number<<") Tj ET\n";}
        content<<"Q\n"; std::string cs=content.str(); std::ostringstream body;body<<"<< /Length "<<cs.size()<<" >>\nstream\n"<<cs<<"endstream";put_obj(x,content_ids[i],body.str(),off);
        std::ostringstream res; res<<"<< /Font << /F1 "<<font_id<<" 0 R /F1B "<<font_bold_id<<" 0 R /F1I "<<font_italic_id<<" 0 R /F1BI "<<font_bi_id<<" 0 R /F2 "<<unicode_font_id<<" 0 R >>"; if(!images.empty()){res<<" /XObject << ";for(const auto&im:images)res<<"/Im"<<(&im-&images[0]+1)<<" "<<im.obj<<" 0 R ";res<<">>";}res<<" >>";
        std::ostringstream page;page<<"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 "<<pdf_num(w)<<" "<<pdf_num(h)<<"] /Resources "<<res.str()<<" /Contents "<<content_ids[i]<<" 0 R"; { bool any=false; for(const auto& a:links) if(a.page==i){ if(!any){page<<" /Annots [";any=true;} page<<a.obj<<" 0 R ";} if(any) page<<"]"; } page<<" >>";put_obj(x,page_ids[i],page.str(),off);
    }
    put_obj(x,font_id,"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>",off);
    put_obj(x,font_bold_id,"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold /Encoding /WinAnsiEncoding >>",off);
    put_obj(x,font_italic_id,"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Oblique /Encoding /WinAnsiEncoding >>",off);
    put_obj(x,font_bi_id,"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica-BoldOblique /Encoding /WinAnsiEncoding >>",off);
    put_obj(x,unicode_font_id,"<< /Type /Font /Subtype /Type0 /BaseFont /STSong-Light /Encoding /UniGB-UCS2-H /DescendantFonts [ << /Type /Font /Subtype /CIDFontType0 /BaseFont /STSong-Light /CIDSystemInfo << /Registry (Adobe) /Ordering (GB1) /Supplement 4 >> /DW 1000 >> ] >>",off);
    for(const auto& a:links){ const auto& p=list.pages[a.page]; double w=p.bounds.width?p.bounds.width*72.0/1440.0:612.0,h=p.bounds.height?p.bounds.height*72.0/1440.0:792.0; double x0=a.bounds.x*72.0/1440.0,y0=h-(a.bounds.y+a.bounds.height)*72.0/1440.0,x1=(a.bounds.x+a.bounds.width)*72.0/1440.0,y1=h-a.bounds.y*72.0/1440.0; std::ostringstream body; body<<"<< /Type /Annot /Subtype /Link /Rect ["<<pdf_num(x0)<<" "<<pdf_num(y0)<<" "<<pdf_num(x1)<<" "<<pdf_num(y1)<<"] /Border [0 0 0] /A << /S /URI /URI ("<<pdf_escape(a.target)<<") >> >>"; put_obj(x,a.obj,body.str(),off); }
    for(const auto&im:images){std::ostringstream body;body<<"<< /Type /XObject /Subtype /Image /Width "<<im.width<<" /Height "<<im.height<<" /ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /DCTDecode /Length "<<im.data.size()<<" >>\nstream\n";std::string prefix=body.str();prefix.append(reinterpret_cast<const char*>(im.data.data()),im.data.size());prefix+="\nendstream";put_obj(x,im.obj,prefix,off);}
    std::ostringstream info;info<<"<<";if(!options.title.empty())info<<" /Title ("<<pdf_escape(options.title)<<")";if(!options.author.empty())info<<" /Author ("<<pdf_escape(options.author)<<")";info<<" /Creator ("<<pdf_escape(options.creator.empty()?std::string("iDoc"):options.creator)<<") /Producer (iDoc Publishing)"; if(!options.subject.empty()) info<<" /Subject ("<<pdf_escape(options.subject)<<")"; if(!options.keywords.empty()) info<<" /Keywords ("<<pdf_escape(options.keywords)<<")"; info<<" >>";put_obj(x,info_id,info.str(),off);put_obj(x,names_id,"<< /Dests << >> >>",off);
    long start=x.tellp();x<<"xref\n0 "<<next<<"\n0000000000 65535 f \n";for(int i=1;i<next;++i)x<<std::setw(10)<<std::setfill('0')<<off[i]<<" 00000 n \n";x<<"trailer\n<< /Size "<<next<<" /Root 1 0 R /Info "<<info_id<<" 0 R >>\nstartxref\n"<<start<<"\n%%EOF\n";auto s=x.str();out.assign(s.begin(),s.end());return{};
}

std::vector<uint32_t> PrintPlanner::selected_pages(const render::DisplayList& list,const PrintSettings& settings){std::vector<uint32_t> out;uint32_t last=settings.last_page?settings.last_page:std::numeric_limits<uint32_t>::max();for(const auto&p:list.pages)if(p.page_number>=settings.first_page&&p.page_number<=last)out.push_back(p.page_number);return out;}
bool PrintPlanner::validate(const PrintSettings&s,std::string*e){if(s.printer_name.size()>512){if(e)*e="printer name is too long";return false;}if(s.paper_width_twips<=0||s.paper_height_twips<=0){if(e)*e="paper dimensions must be positive";return false;}if(s.copies<1||s.copies>999){if(e)*e="copies must be between 1 and 999";return false;}if(!std::isfinite(s.scale)||s.scale<=0||s.scale>10){if(e)*e="scale must be finite and between 0 and 10";return false;}if(s.last_page&&s.last_page<s.first_page){if(e)*e="last page precedes first page";return false;}return true;}
bool PrintPlanner::build_job(const render::DisplayList& list,const PrintSettings&settings,PrintJob&job,std::string*e){if(!validate(settings,e)||list.pages.empty()){if(e&&e->empty())*e="display list has no pages";return false;}job.settings=settings;job.display_list.pages.clear();auto selected=selected_pages(list,settings);for(const auto n:selected)for(const auto&p:list.pages)if(p.page_number==n)job.display_list.pages.push_back(p);job.display_list.generation=list.generation;job.display_list.content_hash=list.content_hash;job.display_list.visual_hash=list.visual_hash;return !job.display_list.pages.empty();}

bool ReviewEngine::apply(model::RevisionLog&log,model::DocumentContent&content,const std::string&id,ReviewAction action){auto it=std::find_if(log.revisions.begin(),log.revisions.end(),[&](const auto&r){return r.revision_id==id;});if(it==log.revisions.end()||it->status!=model::RevisionStatus::kPending)return false;if(it->type==model::RevisionType::kFormatChange){it->status=action==ReviewAction::kAccept?model::RevisionStatus::kAccepted:model::RevisionStatus::kRejected;return true;}if(!it->target_run_id)return false;for(auto&p:content.paragraphs)for(auto&r:p.runs)if(r.run_id==*it->target_run_id){bool ok=true;if(it->type==model::RevisionType::kInsert){if(action==ReviewAction::kAccept)ok=insert_at_codepoint(r.text,it->offset_codepoints,it->text);}else if(it->type==model::RevisionType::kDelete){if(action==ReviewAction::kAccept)ok=erase_codepoints(r.text,it->offset_codepoints,uint64_t(utf8_codepoint_count(it->text)));else ok=insert_at_codepoint(r.text,it->offset_codepoints,it->text);}if(!ok)return false;it->status=action==ReviewAction::kAccept?model::RevisionStatus::kAccepted:model::RevisionStatus::kRejected;return true;}return false;}
bool ReviewEngine::apply_all(model::RevisionLog&log,model::DocumentContent&content,ReviewAction action){auto backup=content;auto statuses=log.revisions;for(auto&r:log.revisions)if(r.status==model::RevisionStatus::kPending&&!apply(log,content,r.revision_id,action)){content=std::move(backup);log.revisions=std::move(statuses);return false;}return true;}
#ifdef _WIN32
static std::wstring utf8_to_wide_print(const std::string& text){int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),int(text.size()),nullptr,0);if(n<=0)return std::wstring();std::wstring w(n,L'\0');MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),int(text.size()),w.data(),n);return w;}
#endif
bool PrintExecutor::print(const PrintJob& job,std::string* error){
#ifdef _WIN32
    if(job.display_list.pages.empty()){if(error)*error="print job contains no selected pages";return false;}
    if(!PrintPlanner::validate(job.settings,error)) return false;

    wchar_t default_name[512]{}; DWORD default_len=512; GetDefaultPrinterW(default_name,&default_len);
    std::wstring printer;
    if(!job.settings.printer_name.empty()) printer.assign(job.settings.printer_name.begin(),job.settings.printer_name.end());
    else printer=default_name;
    if(printer.empty()){if(error)*error="no printer is configured";return false;}

    HANDLE hPrinter=nullptr;
    DEVMODEW* dm=nullptr;
    if(OpenPrinterW(const_cast<LPWSTR>(printer.c_str()),&hPrinter,nullptr)) {
        LONG bytes=DocumentPropertiesW(nullptr,hPrinter,const_cast<LPWSTR>(printer.c_str()),nullptr,nullptr,0);
        if(bytes>0) {
            dm=static_cast<DEVMODEW*>(GlobalAlloc(GPTR,static_cast<SIZE_T>(bytes)));
            if(dm && DocumentPropertiesW(nullptr,hPrinter,const_cast<LPWSTR>(printer.c_str()),dm,nullptr,DM_OUT_BUFFER)>0) {
                dm->dmFields |= DM_ORIENTATION|DM_PAPERSIZE|DM_COPIES|DM_COLLATE|DM_DUPLEX;
                dm->dmOrientation = job.settings.landscape ? DMORIENT_LANDSCAPE : DMORIENT_PORTRAIT;
                dm->dmCopies = static_cast<SHORT>(std::min(job.settings.copies,32767));
                dm->dmCollate = job.settings.collate ? DMCOLLATE_TRUE : DMCOLLATE_FALSE;
                dm->dmDuplex = job.settings.duplex==PrintDuplex::kLongEdge ? DMDUP_VERTICAL :
                               (job.settings.duplex==PrintDuplex::kShortEdge ? DMDUP_HORIZONTAL : DMDUP_SIMPLEX);
            }
        }
    }
    HDC dc=CreateDCW(L"WINSPOOL",printer.c_str(),nullptr,dm);
    if(dm) GlobalFree(dm);
    if(hPrinter) ClosePrinter(hPrinter);
    if(!dc){if(error)*error="CreateDCW failed for selected printer";return false;}

    DOCINFOW di{};di.cbSize=sizeof(di);di.lpszDocName=L"iDoc document";
    const int dpi_x=std::max(1,GetDeviceCaps(dc,LOGPIXELSX)),dpi_y=std::max(1,GetDeviceCaps(dc,LOGPIXELSY));
    const int printable_w=std::max(1,GetDeviceCaps(dc,HORZRES)), printable_h=std::max(1,GetDeviceCaps(dc,VERTRES));
    bool ok=StartDocW(dc,&di)>0;
    for(int copy=0;ok&&copy<job.settings.copies;++copy){
        for(const auto&page:job.display_list.pages){
            if(!StartPage(dc)){ok=false;break;}
            SetBkMode(dc,TRANSPARENT);
            const double page_w_px=std::max(1.0,double(page.bounds.width)*dpi_x/1440.0);
            const double page_h_px=std::max(1.0,double(page.bounds.height)*dpi_y/1440.0);
            double effective_scale=job.settings.scale;
            if(job.settings.fit_to_page) {
                const double fit_x=double(printable_w)/page_w_px, fit_y=double(printable_h)/page_h_px;
                effective_scale*=std::max(0.01,std::min(fit_x,fit_y));
            }
            auto to_x=[&](int32_t tw){return int(std::lround(double(tw)*dpi_x/1440.0*effective_scale));};
            auto to_y=[&](int32_t tw){return int(std::lround(double(tw)*dpi_y/1440.0*effective_scale));};
            for(const auto&cmd:page.commands){
                if(cmd.kind==render::CommandKind::Text&&cmd.text){
                    const auto&t=*cmd.text;
                    if(t.highlight.a>0){HBRUSH hb=CreateSolidBrush(RGB(t.highlight.r,t.highlight.g,t.highlight.b));RECT hr{to_x(t.bounds.x),to_y(t.bounds.y),to_x(t.bounds.x+t.bounds.width),to_y(t.bounds.y+t.bounds.height)};FillRect(dc,&hr,hb);DeleteObject(hb);}
                    HFONT font=CreateFontW(-std::max(1,int(std::lround(t.size_pt*dpi_y/72.0*effective_scale))),0,0,0,t.bold?FW_BOLD:FW_NORMAL,t.italic?TRUE:FALSE,t.underline?TRUE:FALSE,t.strike?TRUE:FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH|FF_DONTCARE,utf8_to_wide_print(t.font_family).c_str());
                    HGDIOBJ old=SelectObject(dc,font);SetTextColor(dc,RGB(t.foreground.r,t.foreground.g,t.foreground.b));
                    const int extra_px=int(std::lround(t.character_spacing_pt*dpi_x/72.0*effective_scale));
                    const int old_extra=SetTextCharacterExtra(dc,extra_px);
                    auto w=utf8_to_wide_print(t.text);
                    const UINT eto_flags=(t.bidi_level&1u)?ETO_RTLREADING:0u;
                    ExtTextOutW(dc,to_x(t.bounds.x),to_y(t.bounds.y-t.baseline_shift_twips),eto_flags,nullptr,w.c_str(),UINT(w.size()),nullptr);
                    SetTextCharacterExtra(dc,old_extra);
                    SelectObject(dc,old);DeleteObject(font);
                } else if(cmd.kind==render::CommandKind::Rect&&cmd.rect){auto&r=*cmd.rect;HBRUSH b=CreateSolidBrush(RGB(r.fill.r,r.fill.g,r.fill.b));HGDIOBJ old=SelectObject(dc,b);Rectangle(dc,to_x(r.bounds.x),to_y(r.bounds.y),to_x(r.bounds.x+r.bounds.width),to_y(r.bounds.y+r.bounds.height));SelectObject(dc,old);DeleteObject(b);
                } else if(cmd.kind==render::CommandKind::Line&&cmd.line){auto&l=*cmd.line;HPEN pen=CreatePen(PS_SOLID,std::max(1,int(std::lround(l.width*effective_scale))),RGB(l.color.r,l.color.g,l.color.b));HGDIOBJ old=SelectObject(dc,pen);MoveToEx(dc,to_x(l.x1),to_y(l.y1),nullptr);LineTo(dc,to_x(l.x2),to_y(l.y2));SelectObject(dc,old);DeleteObject(pen);
                } else if(cmd.kind==render::CommandKind::Border&&cmd.border){auto&b=*cmd.border;HPEN pen=CreatePen(PS_SOLID,std::max(1,int(std::lround(b.width*effective_scale))),RGB(b.color.r,b.color.g,b.color.b));HGDIOBJ old=SelectObject(dc,pen);HGDIOBJ oldb=SelectObject(dc,GetStockObject(NULL_BRUSH));Rectangle(dc,to_x(b.bounds.x),to_y(b.bounds.y),to_x(b.bounds.x+b.bounds.width),to_y(b.bounds.y+b.bounds.height));SelectObject(dc,oldb);SelectObject(dc,old);DeleteObject(pen);}
            }
            if(EndPage(dc)<=0){ok=false;break;}
        }
    }
    if(ok)EndDoc(dc);else AbortDoc(dc);DeleteDC(dc);if(!ok&&error)*error="Windows GDI print job failed";return ok;
#else
    (void)job;if(error)*error="native Windows printing is unavailable on this host";return false;
#endif
}
std::size_t ReviewEngine::pending_count(const model::RevisionLog&log){return std::count_if(log.revisions.begin(),log.revisions.end(),[](const auto&r){return r.status==model::RevisionStatus::kPending;});}
} // namespace idoc::publishing
