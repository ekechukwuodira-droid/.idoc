// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/layout/unicode_text.hpp"

#include <algorithm>
#include <numeric>

namespace idoc::layout::unicode {
namespace {

inline bool in(char32_t c, char32_t lo, char32_t hi) { return c >= lo && c <= hi; }

} // namespace

// ============================================================================
// UTF-8 / UTF-16
// ============================================================================

char32_t decode_next(std::string_view t, std::size_t& i, bool* valid) {
    const unsigned char c = static_cast<unsigned char>(t[i]);
    auto bad = [&]() -> char32_t {
        if (valid) *valid = false;
        ++i;
        return 0xFFFD;
    };
    if (c < 0x80) { ++i; return c; }
    std::size_t n = 0;
    char32_t cp = 0, min_cp = 0;
    if ((c & 0xE0) == 0xC0) { n = 2; cp = c & 0x1F; min_cp = 0x80; }
    else if ((c & 0xF0) == 0xE0) { n = 3; cp = c & 0x0F; min_cp = 0x800; }
    else if ((c & 0xF8) == 0xF0) { n = 4; cp = c & 0x07; min_cp = 0x10000; }
    else return bad();
    if (i + n > t.size()) return bad();
    for (std::size_t j = 1; j < n; ++j) {
        const unsigned char cc = static_cast<unsigned char>(t[i + j]);
        if ((cc & 0xC0) != 0x80) return bad();
        cp = (cp << 6) | (cc & 0x3F);
    }
    if (cp < min_cp || cp > 0x10FFFF || in(cp, 0xD800, 0xDFFF)) return bad();
    i += n;
    return cp;
}

std::u32string decode_utf8(std::string_view text, bool* valid) {
    if (valid) *valid = true;
    std::u32string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) out.push_back(decode_next(text, i, valid));
    return out;
}

void append_utf8(std::string& out, char32_t cp) {
    if (cp < 0x80) out.push_back(static_cast<char>(cp));
    else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

std::u16string u32_to_utf16(std::u32string_view text) {
    std::u16string out;
    out.reserve(text.size());
    for (char32_t cp : text) {
        if (cp <= 0xFFFF) out.push_back(static_cast<char16_t>(cp));
        else {
            cp -= 0x10000;
            out.push_back(static_cast<char16_t>(0xD800 + (cp >> 10)));
            out.push_back(static_cast<char16_t>(0xDC00 + (cp & 0x3FF)));
        }
    }
    return out;
}

std::u16string utf8_to_utf16(std::string_view text) { return u32_to_utf16(decode_utf8(text)); }

// ============================================================================
// Character properties
// ============================================================================

bool is_extend(char32_t c) {
    if (c < 0x300) return false;
    static constexpr char32_t kRanges[][2] = {
        {0x0300, 0x036F}, {0x0483, 0x0489}, {0x0591, 0x05BD}, {0x05BF, 0x05BF}, {0x05C1, 0x05C2},
        {0x05C4, 0x05C5}, {0x05C7, 0x05C7}, {0x0610, 0x061A}, {0x064B, 0x065F}, {0x0670, 0x0670},
        {0x06D6, 0x06DC}, {0x06DF, 0x06E4}, {0x06E7, 0x06E8}, {0x06EA, 0x06ED}, {0x0900, 0x0903},
        {0x093A, 0x094F}, {0x0951, 0x0957}, {0x0962, 0x0963}, {0x0E31, 0x0E31}, {0x0E34, 0x0E3A},
        {0x0E47, 0x0E4E}, {0x1AB0, 0x1AFF}, {0x1DC0, 0x1DFF}, {0x200C, 0x200C}, {0x20D0, 0x20FF},
        {0xFE00, 0xFE0F}, {0xFE20, 0xFE2F}, {0x1F3FB, 0x1F3FF}, {0xE0020, 0xE007F}, {0xE0100, 0xE01EF}};
    for (const auto& r : kRanges)
        if (c >= r[0] && c <= r[1]) return true;
    return false;
}

bool is_breaking_space(char32_t c) {
    return c == 0x20 || c == 0x1680 || in(c, 0x2000, 0x2006) || in(c, 0x2008, 0x200A) || c == 0x205F ||
           c == 0x3000;
}

namespace {

char32_t to_upper_simple(char32_t c) {
    if (c < 0x80) return (c >= 'a' && c <= 'z') ? c - 32 : c;
    if (c == 0xB5) return 0x39C;
    if (in(c, 0xE0, 0xFE) && c != 0xF7) return c - 0x20;
    if (c == 0xFF) return 0x178;
    if (in(c, 0x100, 0x17F)) {
        if (c == 0x131) return 'I';
        if (c == 0x17F) return 'S';
        if (in(c, 0x100, 0x137) || in(c, 0x14A, 0x177)) return (c & 1) ? c - 1 : c;
        if (in(c, 0x139, 0x148) || in(c, 0x179, 0x17E)) return (c & 1) ? c : c - 1;
        return c;
    }
    if (in(c, 0x1CD, 0x1DC)) return (c & 1) ? c : c - 1;
    if (c == 0x1F9) return 0x1F8;
    if (in(c, 0x1E00, 0x1E95) || in(c, 0x1EA0, 0x1EFF)) return (c & 1) ? c - 1 : c;
    if (in(c, 0x3B1, 0x3C1) || in(c, 0x3C3, 0x3CB)) return c - 0x20;
    if (c == 0x3C2) return 0x3A3;
    if (c == 0x3AC) return 0x386;
    if (in(c, 0x3AD, 0x3AF)) return c - 0x25;
    if (c == 0x3CC) return 0x38C;
    if (c == 0x3CD) return 0x38E;
    if (c == 0x3CE) return 0x38F;
    if (in(c, 0x430, 0x44F)) return c - 0x20;
    if (in(c, 0x450, 0x45F)) return c - 0x50;
    return c;
}

} // namespace

std::u32string to_upper_full(char32_t c) {
    if (c == 0xDF) return U"SS";
    return std::u32string(1, to_upper_simple(c));
}

char32_t to_lower(char32_t c) {
    if (c < 0x80) return (c >= 'A' && c <= 'Z') ? c + 32 : c;
    if (in(c, 0xC0, 0xDE) && c != 0xD7) return c + 0x20;
    if (c == 0x178) return 0xFF;
    if (in(c, 0x100, 0x17F)) {
        if (c == 0x130) return 'i';
        if (in(c, 0x100, 0x137) || in(c, 0x14A, 0x177)) return (c & 1) ? c : c + 1;
        if (in(c, 0x139, 0x148) || in(c, 0x179, 0x17E)) return (c & 1) ? c + 1 : c;
        return c;
    }
    if (in(c, 0x1CD, 0x1DC)) return (c & 1) ? c + 1 : c;
    if (c == 0x1F8) return 0x1F9;
    if (in(c, 0x1E00, 0x1E95) || in(c, 0x1EA0, 0x1EFF)) return (c & 1) ? c : c + 1;
    if (in(c, 0x391, 0x3A1) || in(c, 0x3A3, 0x3AB)) return c + 0x20;
    if (c == 0x386) return 0x3AC;
    if (in(c, 0x388, 0x38A)) return c + 0x25;
    if (c == 0x38C) return 0x3CC;
    if (c == 0x38E) return 0x3CD;
    if (c == 0x38F) return 0x3CE;
    if (in(c, 0x410, 0x42F)) return c + 0x20;
    if (in(c, 0x400, 0x40F)) return c + 0x50;
    return c;
}

bool is_lowercase(char32_t c) { return c == 0xDF || to_upper_simple(c) != c; }

bool is_letter(char32_t c) {
    if (c < 0x80) return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    if (in(c, 0xC0, 0xFF)) return c != 0xD7 && c != 0xF7;
    if (in(c, 0x100, 0x24F) || in(c, 0x1E00, 0x1EFF)) return true;
    if (in(c, 0x370, 0x3FF) || in(c, 0x400, 0x52F)) return true;
    return false;
}

bool is_wide(char32_t c) {
    return in(c, 0x1100, 0x115F) || in(c, 0x2329, 0x232A) || in(c, 0x2E80, 0xA4CF) ||
           in(c, 0xAC00, 0xD7A3) || in(c, 0xF900, 0xFAFF) || in(c, 0xFE10, 0xFE19) ||
           in(c, 0xFE30, 0xFE6F) || in(c, 0xFF00, 0xFF60) || in(c, 0xFFE0, 0xFFE6) ||
           in(c, 0x1F300, 0x1FAFF) || in(c, 0x20000, 0x3FFFD);
}

// ============================================================================
// Grapheme clusters
// ============================================================================

namespace {

bool is_grapheme_control(char32_t c) {
    return c < 0x20 || in(c, 0x7F, 0x9F) || c == 0xAD || c == 0x200B || c == 0x2028 || c == 0x2029 ||
           c == 0x2060 || c == 0xFEFF;
}

bool is_pictographic(char32_t c) {
    return in(c, 0x1F000, 0x1FAFF) || in(c, 0x2190, 0x21FF) || in(c, 0x2300, 0x23FF) ||
           in(c, 0x2600, 0x27BF) || in(c, 0x2B00, 0x2BFF) || c == 0xA9 || c == 0xAE || c == 0x203C ||
           c == 0x2049 || c == 0x2122 || c == 0x2139 || c == 0x3030 || c == 0x303D || c == 0x3297 ||
           c == 0x3299;
}

bool is_regional_indicator(char32_t c) { return in(c, 0x1F1E6, 0x1F1FF); }

enum class Hangul : uint8_t { kNone, kL, kV, kT, kLV, kLVT };

Hangul hangul_type(char32_t c) {
    if (in(c, 0x1100, 0x115F) || in(c, 0xA960, 0xA97C)) return Hangul::kL;
    if (in(c, 0x1160, 0x11A7) || in(c, 0xD7B0, 0xD7C6)) return Hangul::kV;
    if (in(c, 0x11A8, 0x11FF) || in(c, 0xD7CB, 0xD7FB)) return Hangul::kT;
    if (in(c, 0xAC00, 0xD7A3)) return ((c - 0xAC00) % 28 == 0) ? Hangul::kLV : Hangul::kLVT;
    return Hangul::kNone;
}

bool cluster_continues(char32_t prev, char32_t cur, std::size_t ri_in_cluster) {
    if (prev == 0x0D && cur == 0x0A) return true;
    if (is_grapheme_control(prev) || is_grapheme_control(cur)) return false;
    if (cur == 0x200D || is_extend(cur)) return true;
    if (prev == 0x200D && is_pictographic(cur)) return true;
    if (is_regional_indicator(prev) && is_regional_indicator(cur) && (ri_in_cluster % 2 == 1)) return true;
    const Hangul p = hangul_type(prev), c = hangul_type(cur);
    if (p == Hangul::kL && (c == Hangul::kL || c == Hangul::kV || c == Hangul::kLV || c == Hangul::kLVT)) return true;
    if ((p == Hangul::kLV || p == Hangul::kV) && (c == Hangul::kV || c == Hangul::kT)) return true;
    if ((p == Hangul::kLVT || p == Hangul::kT) && c == Hangul::kT) return true;
    return false;
}

} // namespace

std::vector<ByteRange> split_graphemes(std::string_view text) {
    struct Cp { char32_t cp; uint32_t b, e; };
    std::vector<Cp> cps;
    cps.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        const std::size_t b = i;
        const char32_t cp = decode_next(text, i);
        cps.push_back({cp, static_cast<uint32_t>(b), static_cast<uint32_t>(i)});
    }
    std::vector<ByteRange> out;
    for (std::size_t i = 0; i < cps.size();) {
        std::size_t j = i + 1;
        std::size_t ri = is_regional_indicator(cps[i].cp) ? 1 : 0;
        while (j < cps.size() && cluster_continues(cps[j - 1].cp, cps[j].cp, ri)) {
            if (is_regional_indicator(cps[j].cp)) ++ri;
            ++j;
        }
        out.push_back({cps[i].b, cps[j - 1].e});
        i = j;
    }
    return out;
}

// ============================================================================
// Line breaking
// ============================================================================

LineBreakClass line_break_class(char32_t c) {
    using C = LineBreakClass;
    switch (c) {
        case 0x0A: return C::kLF;
        case 0x0D: return C::kCR;
        case 0x0B: case 0x0C: case 0x2028: case 0x2029: return C::kBK;
        case 0x85: return C::kNL;
        case 0x20: return C::kSP;
        case 0x200B: return C::kZW;
        case 0x200D: return C::kZWJ;
        case 0x2060: case 0xFEFF: return C::kWJ;
        case 0xA0: case 0x202F: case 0x2007: case 0x2011: return C::kGL;
        case 0x09: case 0xAD: case 0x2010: case 0x2012: case 0x2013: case 0x1680: case 0x205F: case 0x3000:
            return C::kBA;
        case '-': return C::kHY;
        case 0x2014: return C::kB2;
        case '(': case '[': case '{': case 0xA1: case 0xBF: case 0x201A: case 0x201E:
        case 0x3008: case 0x300A: case 0x300C: case 0x300E: case 0x3010: case 0x3014: case 0x3016:
        case 0x3018: case 0x301A: case 0x301D: case 0xFF08: case 0xFF3B: case 0xFF5B: case 0xFF62:
            return C::kOP;
        case ')': case ']': return C::kCP;
        case '}': case 0x3001: case 0x3002: case 0xFF0C: case 0xFF0E: case 0xFF09: case 0xFF3D:
        case 0xFF5D: case 0xFF63: case 0x3009: case 0x300B: case 0x300D: case 0x300F: case 0x3011:
        case 0x3015: case 0x3017: case 0x3019: case 0x301B: case 0x301E: case 0x301F: case 0xFE50:
        case 0xFE52:
            return C::kCL;
        case '!': case '?': case 0xFF01: case 0xFF1F: return C::kEX;
        case ',': case '.': case ':': case ';': case 0x37E: case 0x60C: return C::kIS;
        case '/': return C::kSY;
        case '"': case '\'': case 0xAB: case 0xBB: case 0x2018: case 0x2019: case 0x201B: case 0x201C:
        case 0x201D: case 0x201F: case 0x2039: case 0x203A:
            return C::kQU;
        case '$': case '+': case '\\': case 0xA3: case 0xA4: case 0xA5: case 0x2212:
            return C::kPR;
        case '%': case 0xA2: case 0xB0: return C::kPO;
        case 0x3005: case 0x30FB: case 0x30FC: case 0x30FD: case 0x30FE: case 0x309B: case 0x309C:
        case 0x309D: case 0x309E: case 0x3041: case 0x3043: case 0x3045: case 0x3047: case 0x3049:
        case 0x3063: case 0x3083: case 0x3085: case 0x3087: case 0x308E: case 0x30A1: case 0x30A3:
        case 0x30A5: case 0x30A7: case 0x30A9: case 0x30C3: case 0x30E3: case 0x30E5: case 0x30E7:
        case 0x30EE: case 0xFF1A: case 0xFF1B:
            return C::kNS;
        default: break;
    }
    if (in(c, 0x2000, 0x2006) || in(c, 0x2008, 0x200A)) return C::kBA;
    if (in(c, '0', '9') || in(c, 0x660, 0x669) || in(c, 0x6F0, 0x6F9) || in(c, 0x966, 0x96F) ||
        in(c, 0xFF10, 0xFF19))
        return C::kNU;
    if (in(c, 0x20A0, 0x20CF)) return C::kPR;
    if (in(c, 0x2030, 0x2037)) return C::kPO;
    if (in(c, 0x1F1E6, 0x1F1FF)) return C::kRI;
    if (in(c, 0x2E80, 0x303F) || in(c, 0x3040, 0x33FF) || in(c, 0x3400, 0x4DBF) || in(c, 0x4E00, 0x9FFF) ||
        in(c, 0xA000, 0xA4CF) || in(c, 0xF900, 0xFAFF) || in(c, 0xFE30, 0xFE4F) || in(c, 0xFF00, 0xFFEF) ||
        in(c, 0x1F000, 0x1FAFF) || in(c, 0x20000, 0x3FFFD))
        return C::kID;
    return C::kAL;
}

namespace {

BreakOpportunity decide_break(LineBreakClass P, LineBreakClass N, LineBreakClass L, std::size_t ri_run) {
    using C = LineBreakClass;
    // LB4/LB5: hard breaks.
    if (P == C::kBK || P == C::kLF || P == C::kNL || (P == C::kCR && N != C::kLF)) return BreakOpportunity::kMandatory;
    if (P == C::kCR) return BreakOpportunity::kNone;
    // LB6: no break before a hard break. LB7: no break before spaces / ZWSP.
    if (N == C::kBK || N == C::kCR || N == C::kLF || N == C::kNL) return BreakOpportunity::kNone;
    if (N == C::kSP || N == C::kZW) return BreakOpportunity::kNone;
    // LB8: break after ZWSP (through any spaces).
    if (L == C::kZW) return BreakOpportunity::kAllowed;
    // LB8a, LB11, LB12, LB12a.
    if (P == C::kZWJ) return BreakOpportunity::kNone;
    if (N == C::kWJ || P == C::kWJ) return BreakOpportunity::kNone;
    if (P == C::kGL) return BreakOpportunity::kNone;
    if (N == C::kGL && P != C::kSP && P != C::kBA && P != C::kHY) return BreakOpportunity::kNone;
    // LB13.
    if (N == C::kCL || N == C::kCP || N == C::kEX || N == C::kIS || N == C::kSY) return BreakOpportunity::kNone;
    // LB14-LB17.
    if (L == C::kOP) return BreakOpportunity::kNone;
    if (L == C::kQU && N == C::kOP) return BreakOpportunity::kNone;
    if ((L == C::kCL || L == C::kCP) && N == C::kNS) return BreakOpportunity::kNone;
    if (L == C::kB2 && N == C::kB2) return BreakOpportunity::kNone;
    // LB18: break after spaces.
    if (P == C::kSP) return BreakOpportunity::kAllowed;
    // LB19: quotation marks. LB21: before BA/HY/NS.
    if (N == C::kQU || P == C::kQU) return BreakOpportunity::kNone;
    if (N == C::kBA || N == C::kHY || N == C::kNS) return BreakOpportunity::kNone;
    // LB23-LB25, LB28-LB30 (letters / numbers / affixes / punctuation).
    if ((P == C::kAL && N == C::kNU) || (P == C::kNU && N == C::kAL)) return BreakOpportunity::kNone;
    if ((P == C::kPR || P == C::kPO) && N == C::kAL) return BreakOpportunity::kNone;
    if (P == C::kAL && (N == C::kPR || N == C::kPO)) return BreakOpportunity::kNone;
    if (P == C::kCL && (N == C::kPO || N == C::kPR)) return BreakOpportunity::kNone;
    if (P == C::kNU && (N == C::kPO || N == C::kPR)) return BreakOpportunity::kNone;
    if ((P == C::kPO || P == C::kPR) && (N == C::kOP || N == C::kNU)) return BreakOpportunity::kNone;
    if ((P == C::kHY || P == C::kIS || P == C::kSY || P == C::kNU) && N == C::kNU) return BreakOpportunity::kNone;
    if (P == C::kAL && N == C::kAL) return BreakOpportunity::kNone;
    if (P == C::kIS && N == C::kAL) return BreakOpportunity::kNone;
    if ((P == C::kAL || P == C::kNU) && N == C::kOP) return BreakOpportunity::kNone;
    if (P == C::kCP && (N == C::kAL || N == C::kNU)) return BreakOpportunity::kNone;
    // Ideographs: LB23a-style affix rules.
    if (P == C::kPR && N == C::kID) return BreakOpportunity::kNone;
    if (P == C::kID && N == C::kPO) return BreakOpportunity::kNone;
    // LB30a: regional indicator pairs.
    if (P == C::kRI && N == C::kRI && (ri_run % 2 == 1)) return BreakOpportunity::kNone;
    // LB31.
    return BreakOpportunity::kAllowed;
}

} // namespace

std::vector<BreakOpportunity> compute_line_breaks(const std::vector<char32_t>& cps) {
    std::vector<BreakOpportunity> out(cps.size(), BreakOpportunity::kNone);
    if (cps.empty()) return out;
    std::vector<LineBreakClass> cls(cps.size());
    for (std::size_t i = 0; i < cps.size(); ++i) cls[i] = line_break_class(cps[i]);
    LineBreakClass last_non_sp = LineBreakClass::kAL;
    std::size_t ri_run = 0;
    for (std::size_t i = 0; i < cps.size(); ++i) {
        const LineBreakClass P = cls[i];
        if (P != LineBreakClass::kSP) last_non_sp = P;
        ri_run = (P == LineBreakClass::kRI) ? ri_run + 1 : 0;
        if (i + 1 == cps.size()) { out[i] = BreakOpportunity::kMandatory; break; }
        out[i] = decide_break(P, cls[i + 1], last_non_sp, ri_run);
    }
    return out;
}

// ============================================================================
// Bidi
// ============================================================================

BidiClass bidi_class(char32_t c) {
    if (c == 0x200F) return BidiClass::kR;
    if (c == 0x200E) return BidiClass::kL;
    if (in(c, '0', '9') || in(c, 0x6F0, 0x6F9) || in(c, 0xFF10, 0xFF19)) return BidiClass::kEN;
    if (in(c, 0x660, 0x669) || c == 0x66B || c == 0x66C) return BidiClass::kAN;
    if (in(c, 0x0590, 0x08FF) || in(c, 0xFB1D, 0xFDFF) || in(c, 0xFE70, 0xFEFC) || in(c, 0x10800, 0x10FFF) ||
        in(c, 0x1E800, 0x1EFFF))
        return BidiClass::kR;
    if (c < 0x30) return BidiClass::kNeutral;
    if (in(c, 0x3A, 0x40) || in(c, 0x5B, 0x60) || in(c, 0x7B, 0xBF)) {
        if (c == 0xAA || c == 0xB5 || c == 0xBA) return BidiClass::kL;
        return BidiClass::kNeutral;
    }
    if (in(c, 0x2000, 0x206F) || c == 0xFFFC || c == 0xFEFF) return BidiClass::kNeutral;
    return BidiClass::kL;
}

bool detect_base_rtl(const std::vector<char32_t>& cps) {
    for (char32_t c : cps) {
        const BidiClass b = bidi_class(c);
        if (b == BidiClass::kL) return false;
        if (b == BidiClass::kR) return true;
    }
    return false;
}

bool has_rtl_content(const std::vector<char32_t>& cps) {
    for (char32_t c : cps) {
        const BidiClass b = bidi_class(c);
        if (b == BidiClass::kR || b == BidiClass::kAN) return true;
    }
    return false;
}

std::vector<uint8_t> resolve_bidi_levels(const std::vector<char32_t>& cps, bool base_rtl) {
    const std::size_t n = cps.size();
    const uint8_t base = base_rtl ? 1 : 0;
    std::vector<BidiClass> t(n);
    for (std::size_t i = 0; i < n; ++i) t[i] = bidi_class(cps[i]);

    // W7: European numbers after a strong L behave as L.
    BidiClass last_strong = base_rtl ? BidiClass::kR : BidiClass::kL;
    for (std::size_t i = 0; i < n; ++i) {
        if (t[i] == BidiClass::kL || t[i] == BidiClass::kR) last_strong = t[i];
        else if (t[i] == BidiClass::kEN && last_strong == BidiClass::kL) t[i] = BidiClass::kL;
    }

    // N1/N2: neutrals take the direction of their neighbours when both agree,
    // otherwise the embedding direction. EN/AN count as R for this purpose.
    auto dir_of = [](BidiClass b) { return b == BidiClass::kL ? BidiClass::kL : BidiClass::kR; };
    const BidiClass embedding = base_rtl ? BidiClass::kR : BidiClass::kL;
    for (std::size_t i = 0; i < n;) {
        if (t[i] != BidiClass::kNeutral) { ++i; continue; }
        std::size_t j = i;
        while (j < n && t[j] == BidiClass::kNeutral) ++j;
        const BidiClass left = i == 0 ? embedding : dir_of(t[i - 1]);
        const BidiClass right = j == n ? embedding : dir_of(t[j]);
        const BidiClass resolved = (left == right) ? left : embedding;
        for (std::size_t k = i; k < j; ++k) t[k] = resolved;
        i = j;
    }

    std::vector<uint8_t> levels(n);
    for (std::size_t i = 0; i < n; ++i) {
        switch (t[i]) {
            case BidiClass::kL: levels[i] = (base % 2 == 0) ? base : base + 1; break;
            case BidiClass::kR: levels[i] = (base % 2 == 0) ? base + 1 : base; break;
            default: levels[i] = (base % 2 == 0) ? base + 2 : base + 1; break; // EN, AN
        }
    }
    return levels;
}

std::vector<uint32_t> reorder_visual(const std::vector<uint8_t>& levels) {
    const std::size_t n = levels.size();
    std::vector<uint32_t> order(n);
    std::iota(order.begin(), order.end(), 0u);
    if (n == 0) return order;
    uint8_t max_level = 0, min_odd = 255;
    for (uint8_t l : levels) {
        max_level = std::max(max_level, l);
        if ((l & 1) && l < min_odd) min_odd = l;
    }
    if (min_odd == 255) return order; // no RTL at all
    for (int lvl = max_level; lvl >= min_odd; --lvl) {
        for (std::size_t k = 0; k < n;) {
            if (levels[order[k]] >= lvl) {
                std::size_t j = k;
                while (j < n && levels[order[j]] >= lvl) ++j;
                std::reverse(order.begin() + static_cast<std::ptrdiff_t>(k), order.begin() + static_cast<std::ptrdiff_t>(j));
                k = j;
            } else {
                ++k;
            }
        }
    }
    return order;
}

} // namespace idoc::layout::unicode
