// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/ooxml/docx.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <iomanip>
#include <optional>

namespace idoc::ooxml {
namespace {

uint16_t u16(const std::vector<uint8_t>& b, std::size_t p) {
    return static_cast<uint16_t>(b[p] | (uint16_t(b[p + 1]) << 8));
}
uint32_t u32(const std::vector<uint8_t>& b, std::size_t p) {
    return uint32_t(b[p]) | (uint32_t(b[p + 1]) << 8) | (uint32_t(b[p + 2]) << 16) | (uint32_t(b[p + 3]) << 24);
}
void put16(std::vector<uint8_t>& b, uint16_t v) { b.push_back(uint8_t(v)); b.push_back(uint8_t(v >> 8)); }
void put32(std::vector<uint8_t>& b, uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (i * 8))); }

uint32_t crc32(const uint8_t* p, std::size_t n) {
    uint32_t crc = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < n; ++i) {
        crc ^= p[i];
        for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (-(int32_t)(crc & 1)));
    }
    return ~crc;
}


class BitReader final {
public:
    BitReader(const uint8_t* data, std::size_t size) : data_(data), size_(size) {}
    uint32_t bits(unsigned n) {
        while (count_ < n) {
            if (pos_ >= size_) throw std::runtime_error("deflate stream truncated");
            buffer_ |= uint32_t(data_[pos_++]) << count_; count_ += 8;
        }
        const uint32_t v = buffer_ & ((n == 32) ? 0xffffffffu : ((1u << n) - 1u));
        buffer_ >>= n; count_ -= n; return v;
    }
    void align() { buffer_ = 0; count_ = 0; }
private:
    const uint8_t* data_; std::size_t size_, pos_ = 0; uint32_t buffer_ = 0; unsigned count_ = 0;
};

struct Huffman final {
    struct Node { int child[2] = {-1,-1}; int symbol = -1; };
    std::vector<Node> nodes;
    void build(const std::vector<unsigned>& lengths) {
        nodes.clear(); nodes.push_back({});
        unsigned max_len = 0; for (unsigned n : lengths) max_len = std::max(max_len, n);
        std::vector<unsigned> count(max_len + 1, 0), next(max_len + 1, 0);
        for (unsigned n : lengths) if (n) ++count[n];
        unsigned code = 0;
        for (unsigned bits = 1; bits <= max_len; ++bits) { code = (code + count[bits - 1]) << 1; next[bits] = code; }
        auto reverse_bits = [](unsigned v, unsigned n) { unsigned r=0; while(n--) { r=(r<<1)|(v&1u); v>>=1; } return r; };
        for (std::size_t sym=0; sym<lengths.size(); ++sym) {
            const unsigned len=lengths[sym]; if(!len) continue;
            const unsigned c=reverse_bits(next[len]++, len);
            int node=0;
            for(unsigned b=0;b<len;++b){ const unsigned bit=(c>>b)&1u; if(nodes[node].child[bit]<0){nodes[node].child[bit]=int(nodes.size());nodes.push_back({});} node=nodes[node].child[bit]; }
            nodes[node].symbol=int(sym);
        }
    }
    int decode(BitReader& br) const {
        int node=0;
        for(;;){ if(node<0 || node>=int(nodes.size())) throw std::runtime_error("invalid deflate Huffman tree"); if(nodes[node].symbol>=0) return nodes[node].symbol; node=nodes[node].child[br.bits(1)]; }
    }
};

// Decodes a raw deflate stream. `expected_size` is the size declared by the ZIP
// central directory and is a hard cap: output is refused the moment it would
// exceed it, so a hostile stream cannot allocate beyond the declared size.
std::vector<uint8_t> inflate_raw(const uint8_t* data, std::size_t size, std::size_t expected_size) {
    static const unsigned len_base[] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
    static const unsigned len_extra[] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
    static const unsigned dist_base[] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
    static const unsigned dist_extra[] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
    constexpr std::size_t kMaxDeflateExpansion = 1032; // theoretical deflate ratio ceiling
    BitReader br(data,size); std::vector<uint8_t> out; out.reserve(std::min(expected_size, size * kMaxDeflateExpansion));
    auto fixed = [](){ Huffman lit,dist; std::vector<unsigned> ll(288), dd(32); for(unsigned i=0;i<=143;++i)ll[i]=8; for(unsigned i=144;i<=255;++i)ll[i]=9; for(unsigned i=256;i<=279;++i)ll[i]=7; for(unsigned i=280;i<288;++i)ll[i]=8; std::fill(dd.begin(),dd.end(),5); lit.build(ll); dist.build(dd); return std::pair<Huffman,Huffman>{std::move(lit),std::move(dist)}; };
    bool final=false;
    while(!final){
        final=br.bits(1)!=0; const unsigned type=br.bits(2);
        if(type==0){ br.align(); const unsigned len=br.bits(16), nlen=br.bits(16); if((len^0xffffu)!=nlen) throw std::runtime_error("invalid deflate stored block"); if(len > expected_size - out.size()) throw std::runtime_error("deflate output exceeds declared size"); for(unsigned i=0;i<len;++i) out.push_back(uint8_t(br.bits(8))); continue; }
        if(type==3) throw std::runtime_error("reserved deflate block type");
        Huffman lit,dist;
        if(type==1){ auto p=fixed(); lit=std::move(p.first); dist=std::move(p.second); }
        else {
            const unsigned hlit=br.bits(5)+257, hdist=br.bits(5)+1, hclen=br.bits(4)+4;
            static const unsigned order[] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
            std::vector<unsigned> cl(19); for(unsigned i=0;i<hclen;++i) cl[order[i]]=br.bits(3); Huffman ch; ch.build(cl);
            std::vector<unsigned> lengths; lengths.reserve(hlit+hdist);
            while(lengths.size()<hlit+hdist){ const int sym=ch.decode(br); if(sym<=15) lengths.push_back(unsigned(sym)); else if(sym==16){ if(lengths.empty()) throw std::runtime_error("deflate repeat with no previous length"); const unsigned rep=br.bits(2)+3, v=lengths.back(); for(unsigned i=0;i<rep && lengths.size()<hlit+hdist;++i) lengths.push_back(v); } else if(sym==17){ const unsigned rep=br.bits(3)+3; for(unsigned i=0;i<rep && lengths.size()<hlit+hdist;++i) lengths.push_back(0); } else if(sym==18){ const unsigned rep=br.bits(7)+11; for(unsigned i=0;i<rep && lengths.size()<hlit+hdist;++i) lengths.push_back(0); } else throw std::runtime_error("invalid deflate code-length symbol"); }
            std::vector<unsigned> ll(lengths.begin(),lengths.begin()+hlit), dd(lengths.begin()+hlit,lengths.end()); lit.build(ll); dist.build(dd);
        }
        for(;;){ const int sym=lit.decode(br); if(sym<256){ if(out.size()>=expected_size) throw std::runtime_error("deflate output exceeds declared size"); out.push_back(uint8_t(sym)); continue; } if(sym==256) break; if(sym<257 || sym>285) throw std::runtime_error("invalid deflate length symbol"); const unsigned li=unsigned(sym-257), length=len_base[li]+br.bits(len_extra[li]); const int dsym=dist.decode(br); if(dsym<0 || dsym>=30) throw std::runtime_error("invalid deflate distance symbol"); const unsigned distance=dist_base[dsym]+br.bits(dist_extra[dsym]); if(distance==0 || distance>out.size()) throw std::runtime_error("invalid deflate distance"); if(length > expected_size - out.size()) throw std::runtime_error("deflate output exceeds declared size"); for(unsigned i=0;i<length;++i) out.push_back(out[out.size()-distance]);
        }
    }
    if(out.size()!=expected_size) throw std::runtime_error("deflate output size mismatch");
    return out;
}

std::string xml_escape(const std::string& s) {
    std::string o; o.reserve(s.size() + 16);
    for (char c : s) {
        switch (c) {
            case '&': o += "&amp;"; break;
            case '<': o += "&lt;"; break;
            case '>': o += "&gt;"; break;
            case '"': o += "&quot;"; break;
            case '\'': o += "&apos;"; break;
            default: o += c; break;
        }
    }
    return o;
}

std::string xml_unescape(std::string s) {
    const std::pair<const char*, const char*> repl[] = {
        {"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}
    };
    for (const auto& r : repl) {
        std::size_t p = 0;
        while ((p = s.find(r.first, p)) != std::string::npos) { s.replace(p, std::strlen(r.first), r.second); p += std::strlen(r.second); }
    }
    return s;
}

std::string local_name(const std::string& n) {
    const auto p = n.find(':');
    return p == std::string::npos ? n : n.substr(p + 1);
}

struct XmlToken { bool end=false, self=false; std::string name; std::string attrs; std::string text; };

std::vector<XmlToken> tokenize(const std::string& xml) {
    std::vector<XmlToken> out;
    std::size_t i = 0;
    while (i < xml.size()) {
        if (xml[i] != '<') {
            const auto j = xml.find('<', i);
            out.push_back({false,false,"","",xml_unescape(xml.substr(i, j == std::string::npos ? xml.size() - i : j - i))});
            if (j == std::string::npos) break;
            i = j; continue;
        }
        if (xml.compare(i, 4, "<!--") == 0) {
            const auto j = xml.find("-->", i + 4); if (j == std::string::npos) break; i = j + 3; continue;
        }
        const auto j = xml.find('>', i + 1); if (j == std::string::npos) break;
        std::string inside = xml.substr(i + 1, j - i - 1);
        if (!inside.empty() && inside[0] == '?') { i = j + 1; continue; }
        XmlToken t;
        if (!inside.empty() && inside[0] == '/') { t.end = true; inside.erase(0,1); }
        if (!inside.empty() && inside.back() == '/') { t.self = true; inside.pop_back(); }
        while (!inside.empty() && std::isspace(static_cast<unsigned char>(inside.back()))) inside.pop_back();
        std::size_t sp = inside.find_first_of(" \t\r\n");
        t.name = local_name(sp == std::string::npos ? inside : inside.substr(0, sp));
        t.attrs = sp == std::string::npos ? "" : inside.substr(sp + 1);
        out.push_back(std::move(t)); i = j + 1;
    }
    return out;
}

std::string attr(const std::string& attrs, const std::string& name) {
    std::size_t p = 0;
    while ((p = attrs.find(name, p)) != std::string::npos) {
        if (p > 0 && (std::isalnum(static_cast<unsigned char>(attrs[p-1])) || attrs[p-1] == '_' )) { p += name.size(); continue; }
        std::size_t q = p + name.size(); while (q < attrs.size() && std::isspace(static_cast<unsigned char>(attrs[q]))) ++q;
        if (q >= attrs.size() || attrs[q] != '=') { p += name.size(); continue; }
        ++q; while (q < attrs.size() && std::isspace(static_cast<unsigned char>(attrs[q]))) ++q;
        if (q >= attrs.size()) return {};
        const char quote = attrs[q]; if (quote != '\'' && quote != '"') return {};
        const auto e = attrs.find(quote, q + 1); if (e == std::string::npos) return {};
        return xml_unescape(attrs.substr(q + 1, e - q - 1));
    }
    return {};
}


std::string next_id(const char* prefix, std::size_t n) { return std::string(prefix) + std::to_string(n + 1); }

void emit_run_xml(std::ostringstream& x, const model::Run& r) {
    x << "<w:r>";
    if (r.direct_props) {
        const auto& p = *r.direct_props;
        x << "<w:rPr>";
        if (p.bold && *p.bold) x << "<w:b/>";
        if (p.italic && *p.italic) x << "<w:i/>";
        if (p.all_caps && *p.all_caps) x << "<w:caps/>";
        if (p.small_caps && *p.small_caps) x << "<w:smallCaps/>";
        if (p.strikethrough && *p.strikethrough) x << "<w:strike/>";
        if (p.underline && *p.underline) { const char* u = *p.underline == model::underline_value::kDouble ? "double" : *p.underline == model::underline_value::kDotted ? "dotted" : *p.underline == model::underline_value::kWordOnly ? "words" : "single"; x << "<w:u w:val=\"" << u << "\"/>"; }
        if (p.size_pt) x << "<w:sz w:val=\"" << std::max(1, int(*p.size_pt * 2.0f + 0.5f)) << "\"/>";
        if (p.font) x << "<w:rFonts w:ascii=\"" << xml_escape(p.font->family) << "\" w:hAnsi=\"" << xml_escape(p.font->family) << "\"/>";
        if (p.color) { x << "<w:color w:val=\"" << std::uppercase << std::hex << std::setw(2) << std::setfill('0') << int(p.color->r) << std::setw(2) << int(p.color->g) << std::setw(2) << int(p.color->b) << std::dec << std::setfill(' ') << std::nouppercase << "\"/>"; }
        if (p.highlight && p.highlight->a > 0) {
            // Word's highlight is one of 16 named colours; anything else is written as character shading.
            const auto& h = *p.highlight;
            struct Named { const char* name; int r, g, b; };
            static const Named named[] = {{"yellow",255,255,0},{"green",0,255,0},{"cyan",0,255,255},{"magenta",255,0,255},{"blue",0,0,255},
                {"red",255,0,0},{"darkBlue",0,0,128},{"darkCyan",0,128,128},{"darkGreen",0,128,0},{"darkMagenta",128,0,128},{"darkRed",128,0,0},
                {"darkYellow",128,128,0},{"darkGray",128,128,128},{"lightGray",192,192,192},{"black",0,0,0},{"white",255,255,255}};
            const char* match = nullptr;
            for (const auto& n : named) if (n.r == h.r && n.g == h.g && n.b == h.b) { match = n.name; break; }
            if (match) x << "<w:highlight w:val=\"" << match << "\"/>";
            else x << "<w:shd w:val=\"clear\" w:color=\"auto\" w:fill=\"" << std::uppercase << std::hex << std::setw(2) << std::setfill('0') << int(h.r) << std::setw(2) << int(h.g) << std::setw(2) << int(h.b) << std::dec << std::setfill(' ') << std::nouppercase << "\"/>";
        }
        if (p.vertical_align && *p.vertical_align != model::TextVerticalAlign::kBaseline)
            x << "<w:vertAlign w:val=\"" << (*p.vertical_align == model::TextVerticalAlign::kSuperscript ? "superscript" : "subscript") << "\"/>";
        x << "</w:rPr>";
    }
    if (!r.text.empty()) x << "<w:t xml:space=\"preserve\">" << xml_escape(r.text) << "</w:t>";
    x << "</w:r>";
}

} // namespace

const std::vector<uint8_t>* DocxPackage::find(const std::string& name) const {
    auto it = entries.find(name); return it == entries.end() ? nullptr : &it->second;
}

DocxStatus DocxPackageCodec::read(const std::vector<uint8_t>& bytes, DocxPackage& out) {
    out.entries.clear();
    constexpr std::size_t kMaxPackageBytes = 1024ull * 1024ull * 1024ull;
    constexpr std::size_t kMaxEntryUncompressedBytes = 256ull * 1024ull * 1024ull;
    // Per-entry limits alone are not enough: thousands of entries could each declare
    // 256 MiB. The whole package's uncompressed total is capped as well.
    constexpr std::size_t kMaxTotalUncompressedBytes = 1024ull * 1024ull * 1024ull;
    std::size_t total_uncompressed = 0;
    if (bytes.size() > kMaxPackageBytes) return {DocxError::kInvalidPackage, "DOCX package exceeds 1 GiB safety limit"};
    if (bytes.size() < 22) return {DocxError::kInvalidPackage, "DOCX ZIP is too small"};
    std::size_t eocd = std::string::npos;
    const std::size_t start = bytes.size() > 65557 ? bytes.size() - 65557 : 0;
    for (std::size_t p = bytes.size() - 22;; --p) {
        if (u32(bytes, p) == 0x06054B50u) { eocd = p; break; }
        if (p == start) break;
    }
    if (eocd == std::string::npos) return {DocxError::kInvalidPackage, "ZIP end-of-central-directory not found"};
    const uint16_t count = u16(bytes, eocd + 10);
    const uint32_t cd_size = u32(bytes, eocd + 12), cd_off = u32(bytes, eocd + 16);
    if (std::size_t(cd_off) + cd_size > bytes.size()) return {DocxError::kInvalidPackage, "ZIP central directory is outside package"};
    std::size_t p = cd_off;
    for (uint16_t i = 0; i < count; ++i) {
        if (p + 46 > bytes.size() || u32(bytes, p) != 0x02014B50u) return {DocxError::kInvalidPackage, "invalid ZIP central-directory entry"};
        const uint16_t method = u16(bytes, p + 10), nlen = u16(bytes, p + 28), xlen = u16(bytes, p + 30), clen = u16(bytes, p + 32);
        const uint32_t expected_crc = u32(bytes, p + 16);
        const uint32_t csize = u32(bytes, p + 20), usize = u32(bytes, p + 24), local = u32(bytes, p + 42);
        if (method != 0 && method != 8) return {DocxError::kUnsupportedCompression, "DOCX entry uses an unsupported ZIP compression method"};
        if (usize > kMaxEntryUncompressedBytes) return {DocxError::kInvalidPackage, "ZIP entry exceeds 256 MiB safety limit"};
        total_uncompressed += usize;
        if (total_uncompressed > kMaxTotalUncompressedBytes) return {DocxError::kInvalidPackage, "ZIP package exceeds 1 GiB uncompressed safety limit"};
        if (p + 46 + nlen + xlen + clen > bytes.size() || std::size_t(local) + 30 > bytes.size()) return {DocxError::kInvalidPackage, "ZIP entry exceeds package bounds"};
        if (u32(bytes, local) != 0x04034B50u) return {DocxError::kInvalidPackage, "ZIP local file header signature is invalid"};
        const uint16_t ln = u16(bytes, local + 26), lx = u16(bytes, local + 28);
        const std::size_t data = std::size_t(local) + 30 + ln + lx;
        if (data + csize > bytes.size() || (method == 0 && csize != usize)) return {DocxError::kInvalidPackage, "ZIP entry has invalid size"};
        std::string name(reinterpret_cast<const char*>(bytes.data() + p + 46), nlen);
        if (name.empty()) return {DocxError::kInvalidPackage, "ZIP entry has an empty name"};
        if (out.entries.find(name) != out.entries.end()) return {DocxError::kInvalidPackage, "ZIP package contains duplicate entry: " + name};
        std::vector<uint8_t> decoded;
        try {
            if (method == 0) decoded.assign(bytes.begin() + data, bytes.begin() + data + csize);
            else decoded = inflate_raw(bytes.data() + data, csize, usize);
        } catch (const std::exception& e) { return {DocxError::kInvalidPackage, std::string("ZIP decompression failed: ") + e.what()}; }
        if (decoded.size() != usize || crc32(decoded.data(), decoded.size()) != expected_crc) return {DocxError::kInvalidPackage, "ZIP entry CRC or size validation failed"};
        out.entries[name] = std::move(decoded);
        p += 46 + nlen + xlen + clen;
    }
    if (!out.has("word/document.xml")) return {DocxError::kMissingMainDocument, "word/document.xml is missing"};
    return {};
}

DocxStatus DocxPackageCodec::write(const DocxPackage& package, std::vector<uint8_t>& out) {
    out.clear();
    struct Central { std::string name; uint32_t crc=0, size=0, offset=0; };
    std::vector<Central> central;
    for (const auto& kv : package.entries) {
        Central c; c.name = kv.first; c.size = static_cast<uint32_t>(kv.second.size()); c.offset = static_cast<uint32_t>(out.size()); c.crc = crc32(kv.second.data(), kv.second.size());
        put32(out, 0x04034B50u); put16(out, 20); put16(out, 0); put16(out, 0); put16(out, 0); put16(out, 0); put32(out, c.crc); put32(out, c.size); put32(out, c.size); put16(out, uint16_t(c.name.size())); put16(out, 0);
        out.insert(out.end(), c.name.begin(), c.name.end()); out.insert(out.end(), kv.second.begin(), kv.second.end()); central.push_back(std::move(c));
    }
    const uint32_t cd_off = static_cast<uint32_t>(out.size());
    for (const auto& c : central) {
        put32(out, 0x02014B50u); put16(out, 20); put16(out, 20); put16(out, 0); put16(out, 0); put16(out, 0); put16(out, 0); put32(out, c.crc); put32(out, c.size); put32(out, c.size); put16(out, uint16_t(c.name.size())); put16(out, 0); put16(out, 0); put16(out, 0); put16(out, 0); put32(out, 0); put32(out, c.offset); out.insert(out.end(), c.name.begin(), c.name.end());
    }
    const uint32_t cd_size = static_cast<uint32_t>(out.size()) - cd_off;
    put32(out, 0x06054B50u); put16(out, 0); put16(out, 0); put16(out, uint16_t(central.size())); put16(out, uint16_t(central.size())); put32(out, cd_size); put32(out, cd_off); put16(out, 0);
    return {};
}


std::string part_text(const DocxPackage& package, const char* name) {
    const auto* p = package.find(name);
    return p ? std::string(reinterpret_cast<const char*>(p->data()), p->size()) : std::string{};
}

model::Color parse_hex_color(const std::string& value) {
    model::Color c{};
    if (value.size() < 6) return c;
    auto h = [](char x)->int { if(x>='0'&&x<='9')return x-'0'; if(x>='a'&&x<='f')return x-'a'+10; if(x>='A'&&x<='F')return x-'A'+10; return 0; };
    c.r = uint8_t(h(value[0])*16+h(value[1])); c.g = uint8_t(h(value[2])*16+h(value[3])); c.b = uint8_t(h(value[4])*16+h(value[5]));
    return c;
}

void ensure_run_props(model::Run& r) { if (!r.direct_props) r.direct_props = model::RunProperties{}; }
void ensure_para_props(model::Paragraph& p) { if (!p.direct_props) p.direct_props = model::ParagraphProperties{}; }

void apply_run_property(const XmlToken& t, model::Run& r) {
    ensure_run_props(r); auto& p=*r.direct_props;
    if (t.name=="b") p.bold = attr(t.attrs,"val").empty() || attr(t.attrs,"val")!="0";
    else if (t.name=="i") p.italic = attr(t.attrs,"val").empty() || attr(t.attrs,"val")!="0";
    else if (t.name=="caps") p.all_caps = true;
    else if (t.name=="smallCaps") p.small_caps = true;
    else if (t.name=="strike" || t.name=="dstrike") p.strikethrough = true;
    else if (t.name=="u") { auto v=attr(t.attrs,"val"); p.underline = v=="double"?model::underline_value::kDouble:v=="dotted"?model::underline_value::kDotted:v=="words"?model::underline_value::kWordOnly:model::underline_value::kSingle; }
    else if (t.name=="sz") { auto v=attr(t.attrs,"val"); if(!v.empty()) p.size_pt=std::stof(v)/2.0f; }
    else if (t.name=="rFonts") { auto v=attr(t.attrs,"ascii"); if(v.empty()) v=attr(t.attrs,"hAnsi"); if(!v.empty()) p.font=model::FontRef{v,std::nullopt}; }
    else if (t.name=="color") { auto v=attr(t.attrs,"val"); if(v!="auto"&&!v.empty()) p.color=parse_hex_color(v); }
    else if (t.name=="highlight") { auto v=attr(t.attrs,"val"); if(v=="yellow") p.highlight=model::Color{255,255,0,255}; else if(v=="green") p.highlight=model::Color{0,255,0,255}; else if(v=="cyan") p.highlight=model::Color{0,255,255,255}; else if(v=="magenta") p.highlight=model::Color{255,0,255,255}; else if(v=="blue") p.highlight=model::Color{0,0,255,255}; }
    else if (t.name=="vertAlign") { auto v=attr(t.attrs,"val"); p.vertical_align=v=="superscript"?model::TextVerticalAlign::kSuperscript:v=="subscript"?model::TextVerticalAlign::kSubscript:model::TextVerticalAlign::kBaseline; }
    else if (t.name=="spacing") { auto v=attr(t.attrs,"val"); if(!v.empty()) p.character_spacing_pt=std::stof(v)/20.0f; }
}

void apply_para_property(const XmlToken& t, model::Paragraph& p) {
    ensure_para_props(p); auto& q=*p.direct_props;
    if(t.name=="jc") { auto v=attr(t.attrs,"val"); q.alignment=v=="center"?model::Alignment::kCenter:v=="right"?model::Alignment::kRight:v=="both"?model::Alignment::kJustify:v=="distribute"?model::Alignment::kDistribute:model::Alignment::kLeft; }
    else if(t.name=="keepNext") q.keep_with_next=true;
    else if(t.name=="keepLines") q.keep_lines_together=true;
    else if(t.name=="pageBreakBefore") q.page_break_before=true;
    else if(t.name=="ind") { model::Indent i{}; auto v=attr(t.attrs,"left"); if(!v.empty())i.left=std::stoi(v); v=attr(t.attrs,"right");if(!v.empty())i.right=std::stoi(v);v=attr(t.attrs,"firstLine");if(!v.empty())i.first_line=std::stoi(v);v=attr(t.attrs,"hanging");if(!v.empty())i.hanging=std::stoi(v);q.indent=i; }
    else if(t.name=="spacing") { model::Spacing sp{}; auto v=attr(t.attrs,"before");if(!v.empty())sp.before=uint32_t(std::stoul(v));v=attr(t.attrs,"after");if(!v.empty())sp.after=uint32_t(std::stoul(v));v=attr(t.attrs,"line");if(!v.empty())sp.line=std::stoi(v);auto rule=attr(t.attrs,"lineRule");sp.line_rule=rule=="exact"?model::LineRule::kExact:rule=="atLeast"?model::LineRule::kAtLeast:rule=="auto"?model::LineRule::kMultiple:model::LineRule::kSingle;q.spacing=sp; }
    else if(t.name=="widowControl") q.widow_lines=2;
}

std::optional<int32_t> parse_i32(const std::string& s) {
    if (s.empty()) return std::nullopt;
    try { return static_cast<int32_t>(std::stol(s)); } catch (...) { return std::nullopt; }
}

std::optional<uint32_t> parse_u32(const std::string& s) {
    if (s.empty()) return std::nullopt;
    try {
        const long long v = std::stoll(s);
        return v >= 0 ? std::optional<uint32_t>(static_cast<uint32_t>(v)) : std::nullopt;
    } catch (...) { return std::nullopt; }
}

bool parse_ooxml_flag(const std::string& v) {
    return v != "0" && v != "false";
}

model::Section make_default_docx_section() {
    model::Section s;
    s.page_setup.page_size = {12240, 15840};
    s.page_setup.margins = {1440, 1440, 1440, 1440, 0};
    return s;
}

void apply_sect_property(const XmlToken& t, model::Section& sec) {
    auto& ps = sec.page_setup;
    if (t.name == "pgSz") {
        const auto w = parse_u32(attr(t.attrs, "w"));
        const auto h = parse_u32(attr(t.attrs, "h"));
        const std::string orient = attr(t.attrs, "orient");
        if (orient == "landscape") {
            ps.orientation = model::Orientation::kLandscape;
            if (w && h && *w > 0 && *h > 0) ps.page_size = {std::min(*w, *h), std::max(*w, *h)};
        } else {
            if (!orient.empty()) ps.orientation = model::Orientation::kPortrait;
            if (w && h && *w > 0 && *h > 0) ps.page_size = {*w, *h};
        }
    } else if (t.name == "pgMar") {
        if (const auto v = parse_i32(attr(t.attrs, "top"))) ps.margins.top = *v;
        if (const auto v = parse_i32(attr(t.attrs, "right"))) ps.margins.right = *v;
        if (const auto v = parse_i32(attr(t.attrs, "bottom"))) ps.margins.bottom = *v;
        if (const auto v = parse_i32(attr(t.attrs, "left"))) ps.margins.left = *v;
        if (const auto v = parse_u32(attr(t.attrs, "gutter"))) ps.margins.gutter = *v;
    } else if (t.name == "cols") {
        if (const auto v = parse_u32(attr(t.attrs, "num"))) ps.columns.count = std::max<uint32_t>(1, *v);
        if (const auto v = parse_u32(attr(t.attrs, "space"))) ps.columns.spacing = *v;
        const std::string eq = attr(t.attrs, "equalWidth");
        if (!eq.empty()) ps.columns.equal_width = parse_ooxml_flag(eq);
        const std::string sep = attr(t.attrs, "sep");
        if (!sep.empty()) ps.columns.rule_line = parse_ooxml_flag(sep);
    } else if (t.name == "vAlign") {
        const std::string v = attr(t.attrs, "val");
        ps.vertical_alignment = v == "center" ? model::VerticalAlignment::kCenter
                              : v == "bottom" ? model::VerticalAlignment::kBottom
                                              : model::VerticalAlignment::kTop;
    } else if (t.name == "mirrorMargins") {
        ps.mirror_margins = parse_ooxml_flag(attr(t.attrs, "val"));
    } else if (t.name == "titlePg") {
        ps.different_first_page = parse_ooxml_flag(attr(t.attrs, "val"));
    } else if (t.name == "evenAndOddHeaders") {
        ps.different_odd_even = parse_ooxml_flag(attr(t.attrs, "val"));
    } else if (t.name == "pgNumType") {
        if (const auto v = parse_u32(attr(t.attrs, "start"))) sec.page_number_restart = model::NumberingRestart{true, *v};
    }
}

void parse_styles_part(const std::string& xml, model::Styles& out) {
    auto toks=tokenize(xml); model::StyleDefinition* cur=nullptr;
    for(const auto& t:toks){
        if(!t.end&&t.name=="style"){out.definitions.push_back({});cur=&out.definitions.back();cur->style_id=attr(t.attrs,"styleId");auto ty=attr(t.attrs,"type");cur->type=ty=="character"?model::StyleType::kCharacter:ty=="table"?model::StyleType::kTable:ty=="numbering"?model::StyleType::kNumbering:model::StyleType::kParagraph;cur->is_default=attr(t.attrs,"default")=="1";}
        else if(!t.end&&t.name=="name"&&cur)cur->display_name=attr(t.attrs,"val");
        else if(!t.end&&t.name=="basedOn"&&cur)cur->based_on=attr(t.attrs,"val");
        else if(!t.end&&t.name=="next"&&cur)cur->next_style=attr(t.attrs,"val");
        else if(!t.end&&t.name=="qFormat"&&cur)cur->quick_style=true;
        else if(!t.end&&t.name=="pPr"&&cur&&!cur->paragraph_props)cur->paragraph_props=model::ParagraphProperties{};
        else if(!t.end&&t.name=="rPr"&&cur&&!cur->run_props)cur->run_props=model::RunProperties{};
        else if(!t.end&&cur&&cur->run_props&&(t.name=="b"||t.name=="i"||t.name=="u"||t.name=="sz"||t.name=="rFonts"||t.name=="color"||t.name=="caps"||t.name=="smallCaps"||t.name=="strike"||t.name=="vertAlign")) { model::Run dummy; dummy.direct_props=cur->run_props; apply_run_property(t,dummy); cur->run_props=dummy.direct_props; }
        else if(!t.end&&cur&&cur->paragraph_props&&(t.name=="jc"||t.name=="ind"||t.name=="spacing"||t.name=="keepNext"||t.name=="keepLines"||t.name=="pageBreakBefore")) { model::Paragraph dummy; dummy.direct_props=cur->paragraph_props; apply_para_property(t,dummy); cur->paragraph_props=dummy.direct_props; }
        else if(t.end&&t.name=="style")cur=nullptr;
    }
}

void parse_numbering_part(const std::string& xml, model::NumberingDefinitions& out) {
    auto toks=tokenize(xml); model::AbstractNum* abs=nullptr; model::LevelDefinition* lev=nullptr;
    for(const auto& t:toks){
        if(!t.end&&t.name=="abstractNum"){out.abstract_nums.emplace_back();abs=&out.abstract_nums.back();abs->abstract_num_id=attr(t.attrs,"abstractNumId");}
        else if(!t.end&&t.name=="lvl"&&abs){int n=std::stoi(attr(t.attrs,"ilvl").empty()?"0":attr(t.attrs,"ilvl"));if(n>=0&&n<model::kNumberingLevelCount){lev=&abs->levels[size_t(n)];lev->level=n;}}
        else if(!t.end&&t.name=="numFmt"&&lev){auto v=attr(t.attrs,"val");lev->format=v=="upperRoman"?model::NumberFormat::kUpperRoman:v=="lowerRoman"?model::NumberFormat::kLowerRoman:v=="upperLetter"?model::NumberFormat::kUpperLetter:v=="lowerLetter"?model::NumberFormat::kLowerLetter:v=="bullet"?model::NumberFormat::kBullet:model::NumberFormat::kDecimal;}
        else if(!t.end&&t.name=="lvlText"&&lev)lev->text_pattern=attr(t.attrs,"val");
        else if(!t.end&&t.name=="start"&&lev){auto v=attr(t.attrs,"val");if(!v.empty())lev->start_at=std::stoi(v);}
        else if(t.end&&t.name=="lvl")lev=nullptr;
        else if(t.end&&t.name=="abstractNum")abs=nullptr;
        else if(!t.end&&t.name=="num"){model::NumberingInstance n;n.instance_id=attr(t.attrs,"numId");out.instances.push_back(std::move(n));}
        else if(!t.end&&t.name=="abstractNumId"&&!out.instances.empty())out.instances.back().abstract_num_id=attr(t.attrs,"val");
    }
}

void parse_core_props(const std::string& xml, model::Metadata& m) {
    for(const auto&t:tokenize(xml)){ if(t.end||t.name.empty())continue; auto v=attr(t.attrs,"val"); if(v.empty()){} }
    auto text_of=[&](const char* n)->std::string{auto ts=tokenize(xml);for(size_t i=0;i<ts.size();++i)if(!ts[i].end&&ts[i].name==n){std::string v;for(size_t j=i+1;j<ts.size()&&! (ts[j].end&&ts[j].name==n);++j)if(ts[j].name.empty())v+=ts[j].text;return v;}return{};};
    auto title=text_of("title"),author=text_of("creator"),subject=text_of("subject"),keywords=text_of("keywords"),lang=text_of("language"),created=text_of("created"),modified=text_of("modified");
    if (!title.empty()) m.title = title;
    if (!author.empty()) m.author = author;
    if (!subject.empty()) m.subject = subject;
    if (!keywords.empty()) m.keywords.push_back(keywords);
    if (!lang.empty()) m.language = lang;
    if (!created.empty()) m.created_at = created;
    if (!modified.empty()) m.modified_at = modified;
}

DocxImportResult DocxMapper::import_package(const DocxPackage& package) {
    DocxImportResult r;
    const auto* xml=package.find("word/document.xml"); if(!xml){r.status={DocxError::kMissingMainDocument,"word/document.xml is missing"};return r;}
    r=import_document_xml(std::string(reinterpret_cast<const char*>(xml->data()),xml->size()));
    parse_styles_part(part_text(package,"word/styles.xml"),r.styles);
    parse_numbering_part(part_text(package,"word/numbering.xml"),r.numbering);
    parse_core_props(part_text(package,"docProps/core.xml"),r.metadata);
    // Resolve external hyperlink relationship IDs to their real targets.
    const auto rels_xml = part_text(package, "word/_rels/document.xml.rels");
    if (!rels_xml.empty()) {
        const auto rel_tokens = tokenize(rels_xml);
        std::unordered_map<std::string, std::string> hyperlink_targets;
        for (const auto& token : rel_tokens) {
            if (token.end || token.name != "Relationship") continue;
            const auto type = attr(token.attrs, "Type");
            const auto mode = attr(token.attrs, "TargetMode");
            if (type.find("/hyperlink") != std::string::npos && mode == "External")
                hyperlink_targets[attr(token.attrs, "Id")] = attr(token.attrs, "Target");
        }
        for (auto& link : r.links.hyperlinks) {
            const auto it = hyperlink_targets.find(link.hyperlink_id);
            if (it != hyperlink_targets.end()) link.target = it->second;
        }
    }
    const auto settings_xml = part_text(package, "word/settings.xml");
    if (!settings_xml.empty()) {
        bool mirror = false, odd_even = false;
        for (const auto& t : tokenize(settings_xml)) {
            if (t.end) continue;
            if (t.name == "mirrorMargins" && parse_ooxml_flag(attr(t.attrs, "val"))) mirror = true;
            else if (t.name == "evenAndOddHeaders" && parse_ooxml_flag(attr(t.attrs, "val"))) odd_even = true;
        }
        if (mirror || odd_even) {
            for (auto& sec : r.sections.sections) {
                if (mirror) sec.page_setup.mirror_margins = true;
                if (odd_even) sec.page_setup.different_odd_even = true;
            }
        }
    }
    return r;
}

DocxImportResult DocxMapper::import_document_xml(const std::string& xml) {
    DocxImportResult result; auto toks=tokenize(xml); std::size_t pc=0,rc=0,tc=0;
    model::Paragraph* p=nullptr; model::Run* run=nullptr; model::Table* table=nullptr; model::Row* row=nullptr; model::Cell* cell=nullptr; bool in_ppr=false,in_rpr=false,in_sectpr=false; std::string current_hyperlink;
    model::Section cur_sec = make_default_docx_section();
    std::size_t sec_p_start = 0, sec_t_start = 0;
    auto flush_section = [&]() {
        cur_sec.section_id = next_id("section", result.sections.sections.size());
        cur_sec.content.clear();
        for (std::size_t pi = sec_p_start; pi < result.content.paragraphs.size(); ++pi)
            cur_sec.content.push_back({model::ContentType::kParagraph, result.content.paragraphs[pi].paragraph_id});
        for (std::size_t ti = sec_t_start; ti < result.tables.tables.size(); ++ti)
            cur_sec.content.push_back({model::ContentType::kTable, result.tables.tables[ti].table_id});
        result.sections.sections.push_back(std::move(cur_sec));
        sec_p_start = result.content.paragraphs.size();
        sec_t_start = result.tables.tables.size();
        cur_sec = make_default_docx_section();
    };
    bool in_complex_field=false, complex_field_result=false;
    std::string complex_field_instruction;
    std::optional<std::size_t> complex_field_index;
    std::optional<std::string> simple_field_id;
    auto make_field = [&](const std::string& instruction) {
        std::string normalized = instruction;
        std::transform(normalized.begin(), normalized.end(), normalized.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        while (!normalized.empty() && std::isspace(static_cast<unsigned char>(normalized.front()))) normalized.erase(normalized.begin());
        const auto end = normalized.find_first_of(" \t\r\n");
        const std::string code = normalized.substr(0, end);
        model::Field f; f.field_id = "field" + std::to_string(result.content.paragraphs.size()) + "_" + std::to_string(result.fields.fields.size() + 1);
        if (code == "NUMPAGES") f.type = model::FieldType::kTotalPages;
        else if (code == "PAGE") f.type = model::FieldType::kPageNumber;
        else if (code == "TIME") f.type = model::FieldType::kTime;
        else if (code == "DATE" || code == "CREATEDATE" || code == "SAVEDATE") f.type = model::FieldType::kDate;
        else if (code == "SECTION" || code == "SECTIONPAGES") f.type = model::FieldType::kSectionNumber;
        else if (code == "TOC") f.type = model::FieldType::kTableOfContents;
        else if (code == "STYLEREF") f.type = model::FieldType::kStyleRef;
        else if (code == "SEQ") f.type = model::FieldType::kSequence;
        else if (code == "REF" || code == "PAGEREF" || code == "NOTEREF") f.type = model::FieldType::kCrossReference;
        else { f.type = model::FieldType::kCustom; model::CustomFieldPayload payload; payload.name = instruction; f.custom_payload = std::move(payload); }
        result.fields.fields.push_back(std::move(f));
        return result.fields.fields.size() - 1;
    };
    for(size_t i=0;i<toks.size();++i){const auto&t=toks[i];
        if(!t.end&&t.name=="p"){result.content.paragraphs.push_back({});p=&result.content.paragraphs.back();p->paragraph_id=next_id("p",pc++);}
        else if(t.end&&t.name=="p"){p=nullptr;run=nullptr;}
        else if(!t.end&&t.name=="pPr"&&p)in_ppr=true;
        else if(t.end&&t.name=="pPr")in_ppr=false;
        else if(!t.end&&in_ppr&&p&&t.name=="pStyle") p->style_id=attr(t.attrs,"val");
        else if(!t.end&&in_ppr&&p&&(t.name=="jc"||t.name=="ind"||t.name=="spacing"||t.name=="keepNext"||t.name=="keepLines"||t.name=="pageBreakBefore"||t.name=="widowControl")){apply_para_property(t,*p);}
        else if(!t.end&&t.name=="r"&&p){p->runs.push_back({});run=&p->runs.back();run->run_id=next_id("r",rc++);if(!current_hyperlink.empty())run->hyperlink_id=current_hyperlink;if(in_complex_field&&complex_field_result&&complex_field_index)run->field_ref=model::FieldRef{result.fields.fields[*complex_field_index].field_id};else if(simple_field_id){run->field_ref=model::FieldRef{*simple_field_id};simple_field_id.reset();}}
        else if(t.end&&t.name=="r")run=nullptr;
        else if(!t.end&&t.name=="rPr"&&run)in_rpr=true;
        else if(t.end&&t.name=="rPr")in_rpr=false;
        else if(!t.end&&in_rpr&&run)apply_run_property(t,*run);
        else if(!t.end&&t.name=="t"&&run){std::string txt;for(++i;i<toks.size()&&!(toks[i].end&&toks[i].name=="t");++i)if(toks[i].name.empty())txt+=toks[i].text;run->text=txt;if(in_complex_field&&complex_field_result&&complex_field_index)result.fields.fields[*complex_field_index].cached_result+=txt;else if(run->field_ref){auto fi=std::find_if(result.fields.fields.begin(),result.fields.fields.end(),[&](const auto& f){return f.field_id==run->field_ref->field_id;});if(fi!=result.fields.fields.end())fi->cached_result=txt;}}
        else if(!t.end&&t.name=="tab"&&run){run->text+="\t";if(in_complex_field&&complex_field_result&&complex_field_index)result.fields.fields[*complex_field_index].cached_result+="\t";}
        else if(!t.end&&t.name=="br"&&run){run->text+="\n";if(in_complex_field&&complex_field_result&&complex_field_index)result.fields.fields[*complex_field_index].cached_result+="\n";}
        else if(!t.end&&t.name=="hyperlink"&&p){current_hyperlink=attr(t.attrs,"id");if(current_hyperlink.empty())current_hyperlink="hyperlink"+std::to_string(result.links.hyperlinks.size()+1);model::Hyperlink h;h.hyperlink_id=current_hyperlink;h.target=attr(t.attrs,"anchor").empty()?"#"+current_hyperlink:"#"+attr(t.attrs,"anchor");result.links.hyperlinks.push_back(std::move(h));}
        else if(t.end&&t.name=="hyperlink")current_hyperlink.clear();
        else if(!t.end&&t.name=="bookmarkStart"&&p){model::Bookmark b;b.bookmark_id=attr(t.attrs,"id");b.name=attr(t.attrs,"name");if(run)b.start_run_id=run->run_id;result.links.bookmarks.push_back(std::move(b));}
        else if(!t.end&&t.name=="bookmarkEnd"&&!result.links.bookmarks.empty()){if(run)result.links.bookmarks.back().end_run_id=run->run_id;}
        else if(!t.end&&t.name=="fldChar") {
            const std::string kind = attr(t.attrs, "fldCharType");
            if (kind == "begin") { in_complex_field=true; complex_field_result=false; complex_field_instruction.clear(); complex_field_index.reset(); }
            else if (kind == "separate" && in_complex_field) {
                complex_field_index = make_field(complex_field_instruction);
                if (run) run->field_ref = model::FieldRef{result.fields.fields[*complex_field_index].field_id};
                complex_field_result = true;
            } else if (kind == "end" && in_complex_field) {
                in_complex_field=false; complex_field_result=false; complex_field_instruction.clear(); complex_field_index.reset();
            }
        }
        else if(!t.end&&t.name=="instrText"&&in_complex_field) {
            for (++i; i<toks.size() && !(toks[i].end && toks[i].name=="instrText"); ++i)
                if (toks[i].name.empty()) complex_field_instruction += toks[i].text;
        }
        else if(!t.end&&t.name=="fldSimple"&&p){
            const std::string instr=attr(t.attrs,"instr");
            const auto fi = make_field(instr);
            simple_field_id=result.fields.fields[fi].field_id;
            if(run) { run->field_ref=model::FieldRef{*simple_field_id}; simple_field_id.reset(); }
        }
        else if(t.end&&t.name=="fldSimple") simple_field_id.reset();
        
        else if(!t.end&&t.name=="tbl"){result.tables.tables.push_back({});table=&result.tables.tables.back();table->table_id=next_id("tbl",tc++);}
        else if(t.end&&t.name=="tbl")table=nullptr;
        else if(!t.end&&t.name=="tr"&&table){table->rows.push_back({});row=&table->rows.back();row->row_id=next_id("row",table->rows.size()-1);}
        else if(t.end&&t.name=="tr")row=nullptr;
        else if(!t.end&&t.name=="tc"&&row){row->cells.push_back({});cell=&row->cells.back();cell->cell_id=next_id("cell",row->cells.size()-1);}
        else if(t.end&&t.name=="tc")cell=nullptr;
        else if(!t.end&&t.name=="sectPr"){ if(t.self) flush_section(); else in_sectpr=true; }
        else if(t.end&&t.name=="sectPr"){ in_sectpr=false; flush_section(); }
        else if(in_sectpr&&!t.end) apply_sect_property(t,cur_sec);
    }
    if(result.content.paragraphs.empty())result.content.paragraphs.push_back(model::Paragraph{"p1",std::nullopt,std::nullopt,std::nullopt,{}});
    if(result.sections.sections.empty() || sec_p_start < result.content.paragraphs.size() || sec_t_start < result.tables.tables.size()) flush_section();
    return result;
}

std::string field_instruction(const model::Field& f) {
    switch (f.type) {
        case model::FieldType::kPageNumber: return "PAGE";
        case model::FieldType::kTotalPages: return "NUMPAGES";
        case model::FieldType::kSequence: return "SEQ";
        case model::FieldType::kCrossReference: return f.cross_reference_payload ? "REF " + f.cross_reference_payload->target_id : "REF";
        case model::FieldType::kTableOfContents: return "TOC";
        case model::FieldType::kChapterNumber: return "STYLEREF Heading1 \n";
        case model::FieldType::kSectionNumber: return "SECTION";
        case model::FieldType::kStyleRef: return f.style_ref_payload ? "STYLEREF " + f.style_ref_payload->target_style_id : "STYLEREF";
        case model::FieldType::kCustom: return f.custom_payload ? f.custom_payload->name : "DOCVARIABLE";
        default: return "";
    }
}

void emit_run_xml_with_fields(std::ostringstream& x,const model::Run& r,const model::Fields* fields, const model::BookmarksHyperlinks* links = nullptr, const model::ResourceIndex* resources = nullptr) {
    if (r.field_ref && fields) {
        auto it=std::find_if(fields->fields.begin(),fields->fields.end(),[&](const auto& f){return f.field_id==r.field_ref->field_id;});
        if (it!=fields->fields.end()) { x<<"<w:r><w:fldChar w:fldCharType=\"begin\"/><w:instrText xml:space=\"preserve\"> "<<xml_escape(field_instruction(*it))<<" </w:instrText><w:fldChar w:fldCharType=\"separate\"/><w:t xml:space=\"preserve\">"<<xml_escape(r.text)<<"</w:t><w:fldChar w:fldCharType=\"end\"/></w:r>"; return; }
    }
    if (r.image_resource_id && resources) {
        auto rit = std::find_if(resources->entries.begin(), resources->entries.end(), [&](const auto& e){ return e.resource_id == *r.image_resource_id; });
        if (rit != resources->entries.end()) {
            const auto ri = static_cast<std::size_t>(std::distance(resources->entries.begin(), rit));
            const auto ext = rit->mime_type == "image/png" ? "png" : rit->mime_type == "image/gif" ? "gif" : "jpg";
            const auto cx = r.image_width_twips.value_or(2400u) * 635;
            const auto cy = r.image_height_twips.value_or(1800u) * 635;
            x << "<w:r><w:drawing><wp:inline xmlns:wp=\"http://schemas.openxmlformats.org/drawingml/2006/wordprocessingDrawing\"><wp:extent cx=\"" << cx << "\" cy=\"" << cy << "\"/><wp:docPr id=\"" << (ri+1) << "\" name=\"iDoc Image " << (ri+1) << "\"/><a:graphic xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\"><a:graphicData uri=\"http://schemas.openxmlformats.org/drawingml/2006/picture\"><pic:pic xmlns:pic=\"http://schemas.openxmlformats.org/drawingml/2006/picture\"><pic:blipFill><a:blip r:embed=\"rId" << (100+ri) << "\"/><a:stretch><a:fillRect/></a:stretch></pic:blipFill><pic:spPr><a:xfrm><a:off x=\"0\" y=\"0\"/><a:ext cx=\"" << cx << "\" cy=\"" << cy << "\"/></a:xfrm><a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom></pic:spPr></pic:pic></a:graphicData></a:graphic></wp:inline></w:drawing></w:r>";
            return;
        }
    }
    if (r.hyperlink_id && links) {
        auto it = std::find_if(links->hyperlinks.begin(), links->hyperlinks.end(), [&](const auto& h){ return h.hyperlink_id == *r.hyperlink_id; });
        if (it != links->hyperlinks.end()) {
            const auto hyperlink_index = static_cast<std::size_t>(std::distance(links->hyperlinks.begin(), it));
            const auto& target = it->target;
            if (!target.empty() && target[0] == '#') {
                x << "<w:hyperlink w:anchor=\"" << xml_escape(target.substr(1)) << "\">";
                emit_run_xml(x, r);
                x << "</w:hyperlink>";
            } else {
                x << "<w:hyperlink r:id=\"rId" << (2 + hyperlink_index) << "\">";
                emit_run_xml(x, r);
                x << "</w:hyperlink>";
            }
            return;
        }
    }
    emit_run_xml(x,r);
}

void emit_para_xml(std::ostringstream& x,const model::Paragraph&p,const model::Fields* fields, const model::BookmarksHyperlinks* links = nullptr, const model::ResourceIndex* resources = nullptr){
    x << "<w:p>";
    const bool has_ppr = p.style_id.has_value() || p.direct_props.has_value();
    if (has_ppr) {
        x << "<w:pPr>";
        if (p.style_id) x << "<w:pStyle w:val=\"" << xml_escape(*p.style_id) << "\"/>";
        if (p.direct_props) {
            const auto& q=*p.direct_props;
            if(q.alignment)x<<"<w:jc w:val=\""<<(*q.alignment==model::Alignment::kCenter?"center":*q.alignment==model::Alignment::kRight?"right":*q.alignment==model::Alignment::kJustify?"both":*q.alignment==model::Alignment::kDistribute?"distribute":"left")<<"\"/>";
            if(q.indent)x<<"<w:ind w:left=\""<<q.indent->left<<"\" w:right=\""<<q.indent->right<<"\" w:firstLine=\""<<q.indent->first_line<<"\" w:hanging=\""<<q.indent->hanging<<"\"/>";
            if(q.spacing)x<<"<w:spacing w:before=\""<<q.spacing->before<<"\" w:after=\""<<q.spacing->after<<"\" w:line=\""<<q.spacing->line<<"\"/>";
            if(q.keep_with_next&&*q.keep_with_next)x<<"<w:keepNext/>";
            if(q.keep_lines_together&&*q.keep_lines_together)x<<"<w:keepLines/>";
            if(q.page_break_before&&*q.page_break_before)x<<"<w:pageBreakBefore/>";
            if(q.widow_lines)x<<"<w:widowControl/>";
        }
        x << "</w:pPr>";
    }
    for(const auto&r:p.runs) emit_run_xml_with_fields(x,r,fields,links,resources);
    x << "</w:p>";
}

std::string DocxMapper::export_document_xml(const DocxExportInput& input){
    std::ostringstream x;
    x<<R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?><w:document xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main" xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships"><w:body>)";
    if(input.content) for(const auto&p:input.content->paragraphs) emit_para_xml(x,p,input.fields,input.links,input.resources);
    if(input.tables) for(const auto&t:input.tables->tables){
        x<<"<w:tbl><w:tblPr>";
        if(t.props.preferred_width_twips) x<<"<w:tblW w:w=\""<<t.props.preferred_width_twips<<"\" w:type=\"dxa\"/>";
        if(t.props.indent_twips) x<<"<w:tblInd w:w=\""<<t.props.indent_twips<<"\" w:type=\"dxa\"/>";
        x<<"<w:tblLayout w:type=\""<<(t.props.layout==model::LayoutAlgorithm::kAutoFit?"autofit":"fixed")<<"\"/>";
        if(t.props.repeat_header_rows) x<<"<w:tblHeader/>";
        x<<"</w:tblPr>";
        for(const auto&row:t.rows){
            x<<"<w:tr>";
            if(row.cant_split||row.height_twips){x<<"<w:trPr>";if(row.cant_split)x<<"<w:cantSplit/>";if(row.height_twips)x<<"<w:trHeight w:val=\""<<*row.height_twips<<"\" w:hRule=\""<<(row.exact_height?"exact":"atLeast")<<"\"/>";x<<"</w:trPr>";}
            for(const auto&c:row.cells){
                x<<"<w:tc><w:tcPr>";
                if(c.col_span>1) x<<"<w:gridSpan w:val=\""<<c.col_span<<"\"/>";
                if(c.row_span>1) x<<"<w:vMerge w:val=\"restart\"/>"; else if(c.merge_role==model::MergeRole::kContinuation) x<<"<w:vMerge/>";
                if(c.shading_color) x<<"<w:shd w:val=\"clear\" w:fill=\""<<std::hex<<int(c.shading_color->r)*65536+int(c.shading_color->g)*256+int(c.shading_color->b)<<std::dec<<"\"/>";
                if(c.vertical_align==model::CellVerticalAlign::kCenter) x<<"<w:vAlign w:val=\"center\"/>"; else if(c.vertical_align==model::CellVerticalAlign::kBottom) x<<"<w:vAlign w:val=\"bottom\"/>";
                if(c.margin_top_twips||c.margin_bottom_twips||c.margin_left_twips||c.margin_right_twips) x<<"<w:tcMar><w:top w:w=\""<<c.margin_top_twips<<"\" w:type=\"dxa\"/><w:bottom w:w=\""<<c.margin_bottom_twips<<"\" w:type=\"dxa\"/><w:start w:w=\""<<c.margin_left_twips<<"\" w:type=\"dxa\"/><w:end w:w=\""<<c.margin_right_twips<<"\" w:type=\"dxa\"/></w:tcMar>";
                x<<"</w:tcPr>";
                if(input.content) for(const auto&ref:c.content) if(ref.type==model::ContentType::kParagraph) for(const auto&p:input.content->paragraphs) if(p.paragraph_id==ref.content_id) emit_para_xml(x,p,input.fields,input.links,input.resources);
                x<<"</w:tc>";
            }
            x<<"</w:tr>";
        }
        x<<"</w:tbl>";
    }
    
    // Preserve the canonical first-section page setup in OOXML.
    model::Section fallback;
    const model::Section* sec = (input.sections && !input.sections->sections.empty()) ? &input.sections->sections.front() : &fallback;
    const auto size = model::effective_page_size(sec->page_setup);
    const auto& m = sec->page_setup.margins;
    x << "<w:sectPr>";
    x << "<w:pgSz w:w=\"" << size.width << "\" w:h=\"" << size.height << "\"";
    if (sec->page_setup.orientation == model::Orientation::kLandscape) x << " w:orient=\"landscape\"";
    x << "/>";
    x << "<w:pgMar w:top=\"" << m.top << "\" w:right=\"" << m.right << "\" w:bottom=\"" << m.bottom << "\" w:left=\"" << m.left << "\"";
    if (m.gutter > 0) x << " w:gutter=\"" << m.gutter << "\"";
    x << "/>";
    x << "<w:cols w:num=\"" << std::max<uint32_t>(1, sec->page_setup.columns.count) << "\"";
    if (sec->page_setup.columns.spacing) x << " w:space=\"" << sec->page_setup.columns.spacing << "\"";
    if (sec->page_setup.columns.rule_line) x << " w:sep=\"1\"";
    x << "/>";
    if (sec->page_setup.vertical_alignment == model::VerticalAlignment::kCenter) x << "<w:vAlign w:val=\"center\"/>";
    else if (sec->page_setup.vertical_alignment == model::VerticalAlignment::kBottom) x << "<w:vAlign w:val=\"bottom\"/>";
    if (sec->page_setup.mirror_margins) x << "<w:mirrorMargins/>";
    if (sec->page_setup.different_first_page) x << "<w:titlePg/>";
    if (sec->page_setup.different_odd_even) x << "<w:evenAndOddHeaders/>";
    if (sec->page_number_restart && sec->page_number_restart->restart) x << "<w:pgNumType w:start=\"" << sec->page_number_restart->start_at.value_or(1) << "\"/>";
    x << "</w:sectPr></w:body></w:document>";
    return x.str();
}

void emit_rpr_xml(std::ostringstream& x,const model::RunProperties& p) {
    if(p.style_id)x<<"<w:rStyle w:val=\""<<xml_escape(*p.style_id)<<"\"/>";
    if(p.bold&&*p.bold) x<<"<w:b/>";
    if(p.italic&&*p.italic) x<<"<w:i/>";
    if(p.underline&&*p.underline){const char* u=*p.underline==model::underline_value::kDouble?"double":*p.underline==model::underline_value::kDotted?"dotted":*p.underline==model::underline_value::kWordOnly?"words":"single";x<<"<w:u w:val=\""<<u<<"\"/>";}
    if(p.strikethrough&&*p.strikethrough) x<<"<w:strike/>";
    if(p.all_caps&&*p.all_caps) x<<"<w:caps/>";
    if(p.small_caps&&*p.small_caps) x<<"<w:smallCaps/>";
    if(p.size_pt)x<<"<w:sz w:val=\""<<std::max(1,int(*p.size_pt*2.0f+0.5f))<<"\"/>";
    if(p.font)x<<"<w:rFonts w:ascii=\""<<xml_escape(p.font->family)<<"\" w:hAnsi=\""<<xml_escape(p.font->family)<<"\"/>";
    if(p.color){std::ostringstream c;c<<std::hex<<std::setw(6)<<std::setfill('0')<<(int(p.color->r)<<16|int(p.color->g)<<8|int(p.color->b));x<<"<w:color w:val=\""<<c.str()<<"\"/>";}
}

std::string export_styles_xml(const model::Styles* styles){
    std::ostringstream x;x<<R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?><w:styles xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main">)";
    if(styles) for(const auto&s:styles->definitions){
        x<<"<w:style w:type=\""<<(s.type==model::StyleType::kCharacter?"character":s.type==model::StyleType::kTable?"table":s.type==model::StyleType::kNumbering?"numbering":"paragraph")<<"\" w:styleId=\""<<xml_escape(s.style_id)<<"\""<<(s.is_default?" w:default=\"1\"":"")<<">";
        x<<"<w:name w:val=\""<<xml_escape(s.display_name)<<"\"/>"; if(s.based_on)x<<"<w:basedOn w:val=\""<<xml_escape(*s.based_on)<<"\"/>"; if(s.next_style)x<<"<w:next w:val=\""<<xml_escape(*s.next_style)<<"\"/>"; if(s.quick_style)x<<"<w:qFormat/>";
        if(s.run_props){x<<"<w:rPr>";emit_rpr_xml(x,*s.run_props);x<<"</w:rPr>";} x<<"</w:style>";
    }
    x<<"</w:styles>";return x.str();
}

std::string export_numbering_xml(const model::NumberingDefinitions* n){std::ostringstream x;x<<R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?><w:numbering xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main">)";if(n)for(const auto&a:n->abstract_nums){x<<"<w:abstractNum w:abstractNumId=\""<<xml_escape(a.abstract_num_id)<<"\">";for(const auto&l:a.levels){const char* fmt=l.format==model::NumberFormat::kBullet?"bullet":l.format==model::NumberFormat::kLowerLetter?"lowerLetter":l.format==model::NumberFormat::kUpperLetter?"upperLetter":l.format==model::NumberFormat::kLowerRoman?"lowerRoman":l.format==model::NumberFormat::kUpperRoman?"upperRoman":"decimal";x<<"<w:lvl w:ilvl=\""<<l.level<<"\"><w:start w:val=\""<<l.start_at<<"\"/><w:numFmt w:val=\""<<fmt<<"\"/><w:lvlText w:val=\""<<xml_escape(l.text_pattern)<<"\"/></w:lvl>";}x<<"</w:abstractNum>";}if(n)for(const auto&i:n->instances)x<<"<w:num w:numId=\""<<xml_escape(i.instance_id)<<"\"><w:abstractNumId w:val=\""<<xml_escape(i.abstract_num_id)<<"\"/></w:num>";x<<"</w:numbering>";return x.str();}

DocxStatus DocxMapper::export_package(const DocxExportInput& input,DocxPackage& package){package.entries.clear();auto document=export_document_xml(input);std::string ct=R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?><Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types"><Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/><Default Extension="xml" ContentType="application/xml"/><Default Extension="jpg" ContentType="image/jpeg"/><Default Extension="jpeg" ContentType="image/jpeg"/><Default Extension="png" ContentType="image/png"/><Default Extension="gif" ContentType="image/gif"/><Override PartName="/word/document.xml" ContentType="application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml"/><Override PartName="/docProps/core.xml" ContentType="application/vnd.openxmlformats-package.core-properties+xml"/></Types>)";const char*rels=R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?><Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships"><Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument" Target="word/document.xml"/></Relationships>)";std::ostringstream dro;
    dro << R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?><Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">)";
    if (input.links) for (std::size_t i = 0; i < input.links->hyperlinks.size(); ++i) {
        const auto& h = input.links->hyperlinks[i];
        if (!h.target.empty() && h.target[0] != '#')
            dro << "<Relationship Id=\"rId" << (2 + i) << "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/hyperlink\" Target=\"" << xml_escape(h.target) << "\" TargetMode=\"External\"/>";
    }
    dro << "</Relationships>";
    const auto dr = dro.str();package.entries["[Content_Types].xml"]={ct.begin(),ct.end()};package.entries["_rels/.rels"]={rels,rels+std::strlen(rels)};package.entries["word/document.xml"]={document.begin(),document.end()};package.entries["word/_rels/document.xml.rels"]={dr.begin(),dr.end()};if(input.styles) {auto v=export_styles_xml(input.styles);package.entries["word/styles.xml"]={v.begin(),v.end()};}if(input.numbering){auto v=export_numbering_xml(input.numbering);package.entries["word/numbering.xml"]={v.begin(),v.end()};}if(input.metadata){std::ostringstream c;c<<R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?><cp:coreProperties xmlns:cp="http://schemas.openxmlformats.org/package/2006/metadata/core-properties" xmlns:dc="http://purl.org/dc/elements/1.1/" xmlns:dcterms="http://purl.org/dc/terms/")"<<R"( xmlns:dcmitype="http://purl.org/dc/dcmitype/" xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance">)";if(input.metadata->title)c<<"<dc:title>"<<xml_escape(*input.metadata->title)<<"</dc:title>";if(input.metadata->author)c<<"<dc:creator>"<<xml_escape(*input.metadata->author)<<"</dc:creator>";if(input.metadata->subject)c<<"<dc:subject>"<<xml_escape(*input.metadata->subject)<<"</dc:subject>";if(!input.metadata->language.empty())c<<"<dc:language>"<<xml_escape(input.metadata->language)<<"</dc:language>";if(!input.metadata->created_at.empty())c<<"<dcterms:created>"<<xml_escape(input.metadata->created_at)<<"</dcterms:created>";if(!input.metadata->modified_at.empty())c<<"<dcterms:modified>"<<xml_escape(input.metadata->modified_at)<<"</dcterms:modified>";c<<"</cp:coreProperties>";auto v=c.str();package.entries["docProps/core.xml"]={v.begin(),v.end()};}
    if(input.resources){
        std::ostringstream rels2; rels2 << R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?><Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">)";
        // Rebuild document relationships so image rIds are deterministic and coexist with hyperlinks.
        if (input.links) for (std::size_t i=0;i<input.links->hyperlinks.size();++i) { const auto& h=input.links->hyperlinks[i]; if(!h.target.empty()&&h.target[0]!='#') rels2<<"<Relationship Id=\"rId"<<(2+i)<<"\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/hyperlink\" Target=\""<<xml_escape(h.target)<<"\" TargetMode=\"External\"/>"; }
        for(std::size_t i=0;i<input.resources->entries.size();++i){ const auto& e=input.resources->entries[i]; if(e.mime_type.rfind("image/",0)!=0) continue; const auto ext=e.mime_type=="image/png"?"png":e.mime_type=="image/gif"?"gif":"jpg"; rels2<<"<Relationship Id=\"rId"<<(100+i)<<"\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/image\" Target=\"media/"<<e.resource_id<<"."<<ext<<"\"/>"; }
        rels2<<"</Relationships>"; auto rv=rels2.str(); package.entries["word/_rels/document.xml.rels"]={rv.begin(),rv.end()};
        for(const auto& e:input.resources->entries){ if(e.mime_type.rfind("image/",0)!=0) continue; const auto ext=e.mime_type=="image/png"?"png":e.mime_type=="image/gif"?"gif":"jpg"; /* Blob bytes are supplied by the host through the package extension hook below. */ if(input.resource_bytes){ std::vector<uint8_t> bytes; if(input.resource_bytes(e.resource_id,bytes)) package.entries["word/media/"+e.resource_id+"."+ext] = std::move(bytes); } }
    }
    return{};}

} // namespace idoc::ooxml
