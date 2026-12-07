// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "text_metrics_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace idoc::layout {
using namespace detail;
namespace uni = unicode;

// ===========================================================================
struct WordTextMetrics::Impl {
    std::string locale;

    mutable std::mutex mu;
    mutable std::unordered_map<std::string, ShapedRun> shape_cache;
    mutable std::unordered_map<std::string, FontVerticalMetrics> vmetrics_cache;
    mutable std::size_t hits = 0;
    mutable std::size_t misses = 0;

#ifdef _WIN32
    ComPtr<IDWriteFactory> factory;
    ComPtr<IDWriteFontCollection> fonts;
    std::wstring wlocale;
    mutable std::unordered_map<std::string, std::wstring> family_cache;

    explicit Impl(std::string loc) : locale(std::move(loc)), wlocale(to_wide(locale)) {
        if (SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                          reinterpret_cast<IUnknown**>(factory.put())))) {
            if (FAILED(factory->GetSystemFontCollection(fonts.put(), FALSE))) fonts.reset();
        } else {
            factory.reset();
        }
    }

    bool real() const { return static_cast<bool>(factory) && static_cast<bool>(fonts); }

    bool family_exists(const std::wstring& name) const {
        UINT32 index = 0;
        BOOL exists = FALSE;
        return SUCCEEDED(fonts->FindFamilyName(name.c_str(), &index, &exists)) && exists;
    }

    // CreateTextFormat happily accepts unknown family names (DirectWrite then
    // substitutes silently), so the family -> fallback chain has to be walked
    // against the font collection explicitly.
    std::wstring resolve_family(const model::FontRef& font) const {
        const std::string key = font_key(font);
        {
            std::lock_guard<std::mutex> lock(mu);
            auto it = family_cache.find(key);
            if (it != family_cache.end()) return it->second;
        }
        std::wstring chosen = to_wide(font.family);
        if (!family_exists(chosen)) {
            bool found = false;
            if (font.fallback.has_value()) {
                std::wstring fb = to_wide(*font.fallback);
                if (family_exists(fb)) { chosen = std::move(fb); found = true; }
            }
            if (!found) {
                for (const wchar_t* generic : {L"Segoe UI", L"Arial", L"Times New Roman"}) {
                    if (family_exists(generic)) { chosen = generic; break; }
                }
            }
        }
        std::lock_guard<std::mutex> lock(mu);
        family_cache.emplace(key, chosen);
        return chosen;
    }

    static DWRITE_FONT_WEIGHT weight(bool bold) { return bold ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL; }
    static DWRITE_FONT_STYLE style_of(bool italic) { return italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL; }

    // One IDWriteTextLayout per run. Cluster widths come straight from the
    // shaper (kerning, ligatures, fallback fonts included) and are distributed
    // over the source graphemes they cover. Units: the layout is created with
    // size_pt DIPs, so widths are linear in size and 1 DIP == 1 pt of advance
    // at that size; twips = pt * 20.
    ShapedRun shape_directwrite(const std::vector<DisplayCluster>& dc, const model::FontRef& font,
                                const TextStyle& st) const {
        std::u16string u16;
        std::vector<std::pair<UINT32, UINT32>> range;
        range.reserve(dc.size());
        for (const auto& c : dc) {
            const UINT32 b = static_cast<UINT32>(u16.size());
            u16 += uni::u32_to_utf16(c.display);
            range.emplace_back(b, static_cast<UINT32>(u16.size()));
        }
        if (u16.empty()) return portable_shape(dc, st);

        const std::wstring family = resolve_family(font);
        ComPtr<IDWriteTextFormat> format;
        if (FAILED(factory->CreateTextFormat(family.c_str(), fonts.Get(), weight(st.bold), style_of(st.italic),
                                             DWRITE_FONT_STRETCH_NORMAL, st.size_pt, wlocale.c_str(),
                                             format.put())))
            return portable_shape(dc, st);
        format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        // shape_run() has no bidi-level parameter; keep the default reading
        // direction here. The glyph-run path applies its explicit bidi level.

        ComPtr<IDWriteTextLayout> layout;
        if (FAILED(factory->CreateTextLayout(reinterpret_cast<const WCHAR*>(u16.data()),
                                             static_cast<UINT32>(u16.size()), format.Get(), 1.0e7f, 1.0e7f,
                                             layout.put())))
            return portable_shape(dc, st);

        // Keep measurement features aligned with shape_glyph_run (1.7).
        {
            ComPtr<IDWriteTypography> typo;
            if (SUCCEEDED(factory->CreateTypography(typo.put()))) {
                auto add = [&](DWRITE_FONT_FEATURE_TAG tag, UINT32 value) {
                    DWRITE_FONT_FEATURE f{tag, value};
                    typo->AddFontFeature(f);
                };
                if (st.kern) add(DWRITE_FONT_FEATURE_TAG_KERNING, 1);
                if (st.liga) add(DWRITE_FONT_FEATURE_TAG_STANDARD_LIGATURES, 1);
                if (st.clig) add(DWRITE_FONT_FEATURE_TAG_CONTEXTUAL_LIGATURES, 1);
                if (st.calt) add(DWRITE_FONT_FEATURE_TAG_CONTEXTUAL_ALTERNATES, 1);
                if (st.small_caps && !st.all_caps)
                    add(DWRITE_FONT_FEATURE_TAG_SMALL_CAPITALS, 1);
                DWRITE_TEXT_RANGE whole{0, static_cast<UINT32>(u16.size())};
                layout->SetTypography(typo.Get(), whole);
            }
        }

        for (std::size_t i = 0; i < dc.size(); ++i) {
            if (!dc[i].small_caps_glyph) continue;
            DWRITE_TEXT_RANGE r{range[i].first, range[i].second - range[i].first};
            layout->SetFontSize(st.size_pt * kSmallCapsScale, r);
        }

        UINT32 count = 0;
        layout->GetClusterMetrics(nullptr, 0, &count); // E_NOT_SUFFICIENT_BUFFER + required count
        if (count == 0) return portable_shape(dc, st);
        std::vector<DWRITE_CLUSTER_METRICS> cm(count);
        if (FAILED(layout->GetClusterMetrics(cm.data(), count, &count))) return portable_shape(dc, st);

        std::vector<double> adv(dc.size(), 0.0);
        UINT32 pos = 0;
        std::size_t gi = 0;
        for (UINT32 k = 0; k < count; ++k) {
            const UINT32 s = pos, e = pos + cm[k].length;
            pos = e;
            if (cm[k].length == 0) continue;
            while (gi < range.size() && range[gi].second <= s) ++gi;
            for (std::size_t g = gi; g < range.size() && range[g].first < e; ++g) {
                const UINT32 ob = std::max(s, range[g].first), oe = std::min(e, range[g].second);
                if (oe > ob) adv[g] += static_cast<double>(cm[k].width) * static_cast<double>(oe - ob) / cm[k].length;
            }
        }
        return assemble(dc, adv, st.character_spacing_pt);
    }

    FontVerticalMetrics vmetrics_directwrite(const model::FontRef& font, float size_pt, bool bold,
                                             bool italic) const {
        const std::wstring family = resolve_family(font);
        UINT32 index = 0;
        BOOL exists = FALSE;
        if (FAILED(fonts->FindFamilyName(family.c_str(), &index, &exists)) || !exists) return portable_vmetrics(size_pt);
        ComPtr<IDWriteFontFamily> fam;
        if (FAILED(fonts->GetFontFamily(index, fam.put()))) return portable_vmetrics(size_pt);
        ComPtr<IDWriteFont> f;
        if (FAILED(fam->GetFirstMatchingFont(weight(bold), DWRITE_FONT_STRETCH_NORMAL, style_of(italic), f.put())))
            return portable_vmetrics(size_pt);
        DWRITE_FONT_METRICS m{};
        f->GetMetrics(&m);
        if (m.designUnitsPerEm == 0) return portable_vmetrics(size_pt);
        const double scale = static_cast<double>(size_pt) * 20.0 / m.designUnitsPerEm;
        FontVerticalMetrics out;
        out.ascent_twips = static_cast<int32_t>(std::lround(m.ascent * scale));
        out.descent_twips = static_cast<int32_t>(std::lround(m.descent * scale));
        out.line_gap_twips = static_cast<int32_t>(std::lround(std::max<int>(0, m.lineGap) * scale));
        return out;
    }
#else
    explicit Impl(std::string loc) : locale(std::move(loc)) {}
    bool real() const { return false; }
#endif

    ShapedRun shape_uncached(const std::string& text, const model::FontRef& font, const TextStyle& st) const {
        const auto dc = build_display(text, st);
#ifdef _WIN32
        if (real()) return shape_directwrite(dc, font, st);
#endif
        (void)font;
        return portable_shape(dc, st);
    }

    FontVerticalMetrics vmetrics_uncached(const model::FontRef& font, float size_pt, bool bold, bool italic) const {
#ifdef _WIN32
        if (real()) return vmetrics_directwrite(font, size_pt, bold, italic);
#endif
        (void)font; (void)bold; (void)italic;
        return portable_vmetrics(size_pt);
    }
};



WordTextMetrics::WordTextMetrics(std::string locale_name) : impl_(std::make_unique<Impl>(std::move(locale_name))) {}
WordTextMetrics::~WordTextMetrics() = default;

ShapedRun WordTextMetrics::shape_run(const std::string& utf8_text, const model::FontRef& font,
                                     const TextStyle& style) const {
    if (utf8_text.empty() || !(style.size_pt > 0.0f)) return {};
    const std::string key = shape_key(utf8_text, font, style);
    {
        std::lock_guard<std::mutex> lock(impl_->mu);
        auto it = impl_->shape_cache.find(key);
        if (it != impl_->shape_cache.end()) { ++impl_->hits; return it->second; }
        ++impl_->misses;
    }
    ShapedRun run = impl_->shape_uncached(utf8_text, font, style); // outside the lock: shaping is the slow part
    {
        std::lock_guard<std::mutex> lock(impl_->mu);
        if (impl_->shape_cache.size() >= kMaxCacheEntries) impl_->shape_cache.clear();
        impl_->shape_cache.emplace(key, run);
    }
    return run;
}


GlyphShapedRun WordTextMetrics::shape_glyph_run(const std::string& utf8_text,
                                                const std::string& source_utf8,
                                                const model::FontRef& font,
                                                const TextStyle& style,
                                                const std::string& locale,
                                                uint8_t bidi_level) const {
    // Prefer real DirectWrite glyph capture when available; otherwise fall back
    // to the base synthesizer so width stays consistent with shape_run().
#ifdef _WIN32
    if (impl_ && impl_->real() && !utf8_text.empty() && style.size_pt > 0.0f) {
        // Build display string exactly as shape_run does (case mapping).
        const auto dc = build_display(utf8_text, style);
        std::u16string u16;
        for (const auto& c : dc) u16 += uni::u32_to_utf16(c.display);
        if (u16.empty()) {
            return TextMetrics::shape_glyph_run(utf8_text, source_utf8, font, style, locale, bidi_level);
        }

        const std::wstring family = impl_->resolve_family(font);
        const std::wstring wloc = locale.empty() ? impl_->wlocale : to_wide(locale.empty() ? impl_->locale : locale);
        ComPtr<IDWriteTextFormat> format;
        if (FAILED(impl_->factory->CreateTextFormat(family.c_str(), impl_->fonts.Get(),
                Impl::weight(style.bold), Impl::style_of(style.italic),
                DWRITE_FONT_STRETCH_NORMAL, style.size_pt, wloc.c_str(), format.put()))) {
            return TextMetrics::shape_glyph_run(utf8_text, source_utf8, font, style, locale, bidi_level);
        }
        format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        format->SetReadingDirection((bidi_level & 1u)
            ? DWRITE_READING_DIRECTION_RIGHT_TO_LEFT
            : DWRITE_READING_DIRECTION_LEFT_TO_RIGHT);

        ComPtr<IDWriteTextLayout> layout;
        if (FAILED(impl_->factory->CreateTextLayout(
                reinterpret_cast<const WCHAR*>(u16.data()), static_cast<UINT32>(u16.size()),
                format.Get(), 1.0e7f, 1.0e7f, layout.put()))) {
            return TextMetrics::shape_glyph_run(utf8_text, source_utf8, font, style, locale, bidi_level);
        }

        // Wave 20 / 1.7 — explicit OpenType features via IDWriteTypography.
        {
            ComPtr<IDWriteTypography> typo;
            if (SUCCEEDED(impl_->factory->CreateTypography(typo.put()))) {
                auto add = [&](DWRITE_FONT_FEATURE_TAG tag, UINT32 value) {
                    DWRITE_FONT_FEATURE f{tag, value};
                    typo->AddFontFeature(f);
                };
                if (style.kern) add(DWRITE_FONT_FEATURE_TAG_KERNING, 1);
                if (style.liga) add(DWRITE_FONT_FEATURE_TAG_STANDARD_LIGATURES, 1);
                if (style.clig) add(DWRITE_FONT_FEATURE_TAG_CONTEXTUAL_LIGATURES, 1);
                if (style.calt) add(DWRITE_FONT_FEATURE_TAG_CONTEXTUAL_ALTERNATES, 1);
                if (style.small_caps && !style.all_caps)
                    add(DWRITE_FONT_FEATURE_TAG_SMALL_CAPITALS, 1);
                DWRITE_TEXT_RANGE whole{0, static_cast<UINT32>(u16.size())};
                layout->SetTypography(typo.Get(), whole);
            }
        }

        // Small-caps size ranges (same as shape_directwrite).
        {
            UINT32 pos = 0;
            for (const auto& c : dc) {
                const UINT32 len = static_cast<UINT32>(uni::u32_to_utf16(c.display).size());
                if (c.small_caps_glyph && len > 0) {
                    DWRITE_TEXT_RANGE r{pos, len};
                    layout->SetFontSize(style.size_pt * kSmallCapsScale, r);
                }
                pos += len;
            }
        }

        // Capture glyph runs via a minimal IDWriteTextRenderer.
        struct CaptureRenderer final : IDWriteTextRenderer {
            GlyphShapedRun* out = nullptr;
            std::string family_utf8;
            std::string locale_utf8;
            float size_pt = 11.0f;
            uint16_t weight = 400;
            uint8_t style = 0;
            uint8_t bidi = 0;
            LONG ref = 1;
            HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
                if (!ppv) return E_POINTER;
                if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWritePixelSnapping) ||
                    riid == __uuidof(IDWriteTextRenderer)) {
                    *ppv = this; AddRef(); return S_OK;
                }
                *ppv = nullptr; return E_NOINTERFACE;
            }
            ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&ref); }
            ULONG STDMETHODCALLTYPE Release() override {
                const ULONG n = InterlockedDecrement(&ref);
                // Stack-allocated — never delete.
                return n;
            }
            HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*, BOOL* disabled) override {
                if (!disabled) return E_POINTER; *disabled = FALSE; return S_OK;
            }
            HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*, DWRITE_MATRIX* t) override {
                if (!t) return E_POINTER; *t = {1,0,0,1,0,0}; return S_OK;
            }
            HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*, FLOAT* ppd) override {
                if (!ppd) return E_POINTER; *ppd = 1.0f; return S_OK;
            }
            HRESULT STDMETHODCALLTYPE DrawGlyphRun(void*, FLOAT baselineOriginX, FLOAT baselineOriginY,
                DWRITE_MEASURING_MODE, const DWRITE_GLYPH_RUN* glyphRun,
                const DWRITE_GLYPH_RUN_DESCRIPTION* runDesc, IUnknown*) override {
                if (!out || !glyphRun || glyphRun->glyphCount == 0) return S_OK;
                GlyphRun gr;
                gr.face.family = family_utf8;
                gr.face.face_name = family_utf8;
                gr.face.weight = weight;
                gr.face.style = style;
                gr.face.stretch = 5;
                gr.face.size_pt = size_pt;
                gr.face.locale = locale_utf8;
                gr.bidi_level = bidi;
                gr.is_rtl = glyphRun->isSideways ? false : ((bidi % 2) == 1);
                gr.is_sideways = glyphRun->isSideways ? true : false;
                if (runDesc) {
                    gr.display_begin = runDesc->textPosition;
                    gr.display_end = runDesc->textPosition + runDesc->stringLength;
                    gr.source_begin = gr.display_begin;
                    gr.source_end = gr.display_end;
                }
                gr.glyphs.reserve(glyphRun->glyphCount);
                int32_t sum = 0;
                for (UINT32 i = 0; i < glyphRun->glyphCount; ++i) {
                    Glyph g;
                    g.glyph_id = glyphRun->glyphIndices[i];
                    // DIPs (pt) → twips: * 20
                    const float adv = glyphRun->glyphAdvances ? glyphRun->glyphAdvances[i] : 0.f;
                    g.advance_twips = static_cast<int32_t>(std::lround(adv * 20.0));
                    if (glyphRun->glyphOffsets) {
                        g.offset_x_twips = static_cast<int32_t>(std::lround(glyphRun->glyphOffsets[i].advanceOffset * 20.0));
                        g.offset_y_twips = static_cast<int32_t>(std::lround(glyphRun->glyphOffsets[i].ascenderOffset * 20.0));
                    }
                    sum += g.advance_twips;
                    gr.glyphs.push_back(g);
                }
                // Identity cluster map when description lacks cluster data.
                gr.cluster_map.resize(gr.glyphs.size() + 1);
                for (std::size_t i = 0; i < gr.cluster_map.size(); ++i)
                    gr.cluster_map[i] = static_cast<uint16_t>(i);
                if (runDesc && runDesc->clusterMap && runDesc->stringLength > 0) {
                    // Build map from UTF-16 cluster map when present.
                    gr.cluster_map.clear();
                    gr.cluster_map.push_back(0);
                    UINT16 prev = runDesc->clusterMap[0];
                    for (UINT32 i = 1; i < runDesc->stringLength; ++i) {
                        if (runDesc->clusterMap[i] != prev) {
                            gr.cluster_map.push_back(static_cast<uint32_t>(runDesc->clusterMap[i]));
                            prev = runDesc->clusterMap[i];
                        }
                    }
                    gr.cluster_map.push_back(static_cast<uint16_t>(glyphRun->glyphCount));
                }
                out->width_twips += sum;
                out->runs.push_back(std::move(gr));
                (void)baselineOriginX; (void)baselineOriginY;
                return S_OK;
            }
            HRESULT STDMETHODCALLTYPE DrawUnderline(void*, FLOAT, FLOAT, const DWRITE_UNDERLINE*, IUnknown*) override { return S_OK; }
            HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*, FLOAT, FLOAT, const DWRITE_STRIKETHROUGH*, IUnknown*) override { return S_OK; }
            HRESULT STDMETHODCALLTYPE DrawInlineObject(void*, FLOAT, FLOAT, IDWriteInlineObject*, BOOL, BOOL, IUnknown*) override { return S_OK; }
        };

        GlyphShapedRun captured;
        CaptureRenderer renderer;
        renderer.out = &captured;
        renderer.family_utf8 = font.family.empty() ? "serif" : font.family;
        renderer.locale_utf8 = locale.empty() ? impl_->locale : locale;
        renderer.size_pt = style.size_pt;
        renderer.weight = style.bold ? 700 : 400;
        renderer.style = style.italic ? 1 : 0;
        renderer.bidi = bidi_level;

        if (SUCCEEDED(layout->Draw(nullptr, &renderer, 0.0f, 0.0f)) && !captured.runs.empty()) {
            if (captured.width_twips <= 0) {
                auto syn = TextMetrics::shape_glyph_run(utf8_text, source_utf8, font, style, locale, bidi_level);
                captured.width_twips = syn.width_twips;
            }
            // 1.7: stamp OpenType feature set, script probe, and resolved face identity.
            std::vector<OpenTypeFeature> feats;
            if (style.kern) feats.push_back({ot_tag('k','e','r','n'), 1});
            if (style.liga) feats.push_back({ot_tag('l','i','g','a'), 1});
            if (style.clig) feats.push_back({ot_tag('c','l','i','g'), 1});
            if (style.calt) feats.push_back({ot_tag('c','a','l','t'), 1});
            if (style.small_caps && !style.all_caps) feats.push_back({ot_tag('s','m','c','p'), 1});
            const uint16_t script = probe_script_id(utf8_text);
            const std::string resolved_family = font.family.empty() ? "serif" : font.family;
            const std::string resolved_fallback = font.fallback.value_or("");
            for (auto& gr : captured.runs) {
                gr.features = feats;
                if (gr.script == 0) gr.script = script;
                gr.face.family = resolved_family;
                // face_name records the DirectWrite-resolved family; keep requested family separate.
                if (gr.face.face_name.empty()) gr.face.face_name = resolved_family;
                if (!resolved_fallback.empty() && gr.face.face_name == resolved_family)
                    gr.face.face_name = resolved_family; // primary; renderer may still fallback
                gr.face.locale = locale.empty() ? impl_->locale : locale;
            }
            (void)resolved_fallback;
            return captured;
        }
        // Fall through to synthesizer on capture failure.
    }
#endif
    return TextMetrics::shape_glyph_run(utf8_text, source_utf8, font, style, locale, bidi_level);
}

FontVerticalMetrics WordTextMetrics::font_vertical_metrics(const model::FontRef& font, float size_pt, bool bold,
                                                           bool italic) const {
    if (!(size_pt > 0.0f)) return {};
    std::string key = font_key(font);
    append_pod(key, size_pt);
    key.push_back(static_cast<char>((bold ? 1 : 0) | (italic ? 2 : 0)));
    {
        std::lock_guard<std::mutex> lock(impl_->mu);
        auto it = impl_->vmetrics_cache.find(key);
        if (it != impl_->vmetrics_cache.end()) return it->second;
    }
    const FontVerticalMetrics m = impl_->vmetrics_uncached(font, size_pt, bold, italic);
    std::lock_guard<std::mutex> lock(impl_->mu);
    if (impl_->vmetrics_cache.size() >= kMaxCacheEntries) impl_->vmetrics_cache.clear();
    impl_->vmetrics_cache.emplace(std::move(key), m);
    return m;
}

uint32_t WordTextMetrics::text_width_twips(const std::string& utf8_text, const model::FontRef& font, float size_pt,
                                           bool bold) const {
    return formatted_text_width_twips(utf8_text, font, size_pt, bold, false, 0.0f, false, false);
}

uint32_t WordTextMetrics::formatted_text_width_twips(const std::string& utf8_text, const model::FontRef& font,
                                                     float size_pt, bool bold, bool italic,
                                                     float character_spacing_pt, bool small_caps,
                                                     bool all_caps) const {
    TextStyle st;
    st.size_pt = size_pt;
    st.bold = bold;
    st.italic = italic;
    st.character_spacing_pt = character_spacing_pt;
    st.small_caps = small_caps;
    st.all_caps = all_caps;
    return static_cast<uint32_t>(std::max<int32_t>(0, shape_run(utf8_text, font, st).width_twips));
}

uint32_t WordTextMetrics::line_height_twips(const model::FontRef& font, float size_pt) const {
    return static_cast<uint32_t>(std::max<int32_t>(1, font_vertical_metrics(font, size_pt, false, false).height_twips()));
}

bool WordTextMetrics::has_real_typography_backend() const noexcept { return impl_ && impl_->real(); }

void WordTextMetrics::clear_caches() const {
    std::lock_guard<std::mutex> lock(impl_->mu);
    impl_->shape_cache.clear();
    impl_->vmetrics_cache.clear();
#ifdef _WIN32
    impl_->family_cache.clear();
#endif
}

WordTextMetrics::CacheStats WordTextMetrics::cache_stats() const {
    std::lock_guard<std::mutex> lock(impl_->mu);
    return {impl_->shape_cache.size(), impl_->hits, impl_->misses};
}


} // namespace idoc::layout
