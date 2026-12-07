// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
// Private to the typography implementation files. Not installed, not part of the public API.
#pragma once

#include "idoc/layout/text_metrics.hpp"
#include "idoc/layout/unicode_text.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dwrite.h>
#ifdef _MSC_VER
#pragma comment(lib, "dwrite.lib")
#endif
#endif

namespace idoc::layout::detail {

namespace uni = unicode;

// ---------------------------------------------------------------------------
// Display text: what is actually measured/drawn after case transformations.
// Every source grapheme maps to exactly one DisplayCluster, so advances can
// always be reported per *source* grapheme (caret positions stay correct even
// when a transformation changes the length, e.g. sharp-s -> SS).
// ---------------------------------------------------------------------------
struct DisplayCluster {
    uint32_t src_begin = 0;
    uint32_t src_end = 0;
    std::u32string display;
    bool small_caps_glyph = false; // lowercase letter rendered as a reduced capital
};

inline std::vector<DisplayCluster> build_display(const std::string& text, const TextStyle& st) {
    std::vector<DisplayCluster> out;
    const auto graphemes = uni::split_graphemes(text);
    out.reserve(graphemes.size());
    const bool upper = st.all_caps || st.small_caps;
    for (const auto& g : graphemes) {
        DisplayCluster dc;
        dc.src_begin = g.begin;
        dc.src_end = g.end;
        const std::string_view piece(text.data() + g.begin, g.end - g.begin);
        const std::u32string cps = uni::decode_utf8(piece);
        for (std::size_t k = 0; k < cps.size(); ++k) {
            if (upper) {
                if (k == 0 && st.small_caps && !st.all_caps && uni::is_lowercase(cps[k])) dc.small_caps_glyph = true;
                dc.display += uni::to_upper_full(cps[k]);
            } else {
                dc.display.push_back(cps[k]);
            }
        }
        out.push_back(std::move(dc));
    }
    return out;
}

// Cumulative rounding: the sum of the integer advances always equals the
// rounded total, so a run measured whole and the same run measured in pieces
// agree to the twip.
inline ShapedRun assemble(const std::vector<DisplayCluster>& dc, const std::vector<double>& advance_pt,
                   float spacing_pt) {
    ShapedRun run;
    run.clusters.reserve(dc.size());
    double pos = 0.0;
    int32_t prev = 0;
    for (std::size_t i = 0; i < dc.size(); ++i) {
        pos = std::max(pos, pos + advance_pt[i] + static_cast<double>(spacing_pt));
        const int32_t tw = static_cast<int32_t>(std::lround(pos * 20.0));
        ShapedCluster c;
        c.byte_begin = dc[i].src_begin;
        c.byte_end = dc[i].src_end;
        c.advance_twips = tw - prev;
        prev = tw;
        run.clusters.push_back(c);
    }
    run.width_twips = prev;
    return run;
}

// ---------------------------------------------------------------------------
// Portable proportional model (Helvetica/Arial-like advances, 1000 units/em).
// Deterministic across platforms; used off-Windows and as the Windows fallback.
// ---------------------------------------------------------------------------
constexpr int kAsciiAdvance[95] = {
    // ' ' ! " # $ % & ' ( ) * + , - . /
    278, 278, 355, 556, 556, 889, 667, 191, 333, 333, 389, 584, 278, 333, 278, 278,
    // 0-9
    556, 556, 556, 556, 556, 556, 556, 556, 556, 556,
    // : ; < = > ? @
    278, 278, 584, 584, 584, 556, 1015,
    // A-Z
    667, 667, 722, 722, 667, 611, 778, 722, 278, 500, 667, 556, 833, 722, 778, 667, 778, 722, 667, 611,
    722, 667, 944, 667, 667, 611,
    // [ \ ] ^ _ `
    278, 278, 278, 469, 556, 333,
    // a-z
    556, 556, 500, 556, 556, 278, 556, 556, 222, 222, 500, 222, 833, 556, 556, 556, 556, 333, 500, 278,
    556, 500, 722, 500, 500, 500,
    // { | } ~
    334, 260, 334, 584};

inline double portable_advance_em(char32_t c, bool bold) {
    double em;
    if (c >= 0x20 && c <= 0x7E) em = kAsciiAdvance[c - 0x20] / 1000.0;
    else if (uni::is_extend(c) || c == 0xAD || c == 0x200B || c == 0x200D || c == 0xFEFF || c == 0x2060) return 0.0;
    else if (c == 0xA0) em = 0.278;
    else if (c == 0x2002) em = 0.5;
    else if (c == 0x2003) em = 1.0;
    else if (c == 0x2009) em = 0.2;
    else if (c == 0x200A) em = 0.1;
    else if (c == 0x3000) em = 1.0;
    else if (c == 0x2013) em = 0.556;
    else if (c == 0x2014) em = 1.0;
    else if (c == 0x2018 || c == 0x2019) em = 0.222;
    else if (c == 0x201C || c == 0x201D) em = 0.333;
    else if (c == 0x2022) em = 0.35;
    else if (c == 0x2026) em = 1.0;
    else if (c == 0x20AC) em = 0.556;
    else if (uni::is_wide(c)) em = 1.0;
    else if (uni::is_letter(c)) em = uni::is_lowercase(c) ? 0.55 : 0.67;
    else em = 0.6;
    return bold ? em * 1.07 : em;
}

inline ShapedRun portable_shape(const std::vector<DisplayCluster>& dc, const TextStyle& st) {
    std::vector<double> adv(dc.size(), 0.0);
    for (std::size_t i = 0; i < dc.size(); ++i) {
        double em = 0.0;
        for (char32_t cp : dc[i].display) em += portable_advance_em(cp, st.bold);
        adv[i] = em * st.size_pt * (dc[i].small_caps_glyph ? kSmallCapsScale : 1.0f);
    }
    return assemble(dc, adv, st.character_spacing_pt);
}

// Arial-like vertical proportions (hhea ascender/descender/lineGap over em).
inline FontVerticalMetrics portable_vmetrics(float size_pt) {
    const double tw = static_cast<double>(size_pt) * 20.0;
    FontVerticalMetrics m;
    m.ascent_twips = static_cast<int32_t>(std::lround(tw * 0.905));
    m.descent_twips = static_cast<int32_t>(std::lround(tw * 0.212));
    m.line_gap_twips = static_cast<int32_t>(std::lround(tw * 0.033));
    return m;
}

// ---------------------------------------------------------------------------
// Cache keys
// ---------------------------------------------------------------------------
template <class T>
void append_pod(std::string& key, const T& v) {
    key.append(reinterpret_cast<const char*>(&v), sizeof(T));
}

inline std::string font_key(const model::FontRef& font) {
    std::string k = font.family;
    k.push_back('\x1f');
    if (font.fallback.has_value()) k += *font.fallback;
    k.push_back('\x1f');
    return k;
}

inline std::string shape_key(const std::string& text, const model::FontRef& font, const TextStyle& st) {
    std::string k = font_key(font);
    append_pod(k, st.size_pt);
    append_pod(k, st.character_spacing_pt);
    k.push_back(static_cast<char>((st.bold ? 1 : 0) | (st.italic ? 2 : 0) | (st.small_caps ? 4 : 0) |
                                  (st.all_caps ? 8 : 0)));
    k.push_back('\x1e');
    k += text;
    return k;
}

constexpr std::size_t kMaxCacheEntries = 16384;

#ifdef _WIN32
// Minimal COM smart pointer (avoids a WRL dependency).
template <class T>
class ComPtr {
public:
    ComPtr() = default;
    ~ComPtr() { reset(); }
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
    T* Get() const { return p_; }
    T* operator->() const { return p_; }
    explicit operator bool() const { return p_ != nullptr; }
    T** put() { reset(); return &p_; }
    void reset() { if (p_) { p_->Release(); p_ = nullptr; } }
private:
    T* p_ = nullptr;
};

inline std::wstring to_wide(const std::string& utf8) {
    const std::u16string u = uni::utf8_to_utf16(utf8);
    return std::wstring(reinterpret_cast<const wchar_t*>(u.data()), u.size());
}
#endif


} // namespace idoc::layout::detail
