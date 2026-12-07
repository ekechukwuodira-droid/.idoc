// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/layout/hyphenation.hpp"

#include "hyphenation_data.hpp"
#include "idoc/layout/unicode_text.hpp"

#include <algorithm>
#include <mutex>
#include <shared_mutex>
#include <utility>

namespace idoc::layout {
namespace {

namespace uni = unicode;

constexpr std::size_t kMaxWordGraphemes = 64;
constexpr std::size_t kMaxCacheEntries = 8192;

// ---- shared text helpers -----------------------------------------------------

std::vector<std::string_view> split_ws(std::string_view s) {
    std::vector<std::string_view> out;
    std::size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i;
        std::size_t j = i;
        while (j < s.size() && !(s[j] == ' ' || s[j] == '\t' || s[j] == '\n' || s[j] == '\r')) ++j;
        if (j > i) out.push_back(s.substr(i, j - i));
        i = j;
    }
    return out;
}

std::string strip_tex_comments(std::string_view src) {
    std::string out;
    out.reserve(src.size());
    bool in_comment = false;
    for (char c : src) {
        if (c == '\n') { in_comment = false; out.push_back(c); }
        else if (!in_comment) { if (c == '%') in_comment = true; else out.push_back(c); }
    }
    return out;
}

// Every {...} following `command` (e.g. "\\patterns"), brace contents only.
std::vector<std::string> tex_blocks(const std::string& text, const char* command) {
    std::vector<std::string> out;
    std::size_t pos = 0;
    while ((pos = text.find(command, pos)) != std::string::npos) {
        const std::size_t open = text.find('{', pos);
        if (open == std::string::npos) break;
        const std::size_t close = text.find('}', open);
        if (close == std::string::npos) break;
        out.push_back(text.substr(open + 1, close - open - 1));
        pos = close + 1;
    }
    return out;
}

// Letters of a word: one lowercase base code point per grapheme, plus the
// byte offset at which each grapheme ends (hyphen positions map back to bytes).
struct WordView {
    std::u32string letters;
    std::vector<uint32_t> ends;
};

WordView view_of(std::string_view word) {
    WordView v;
    for (const auto& g : uni::split_graphemes(word)) {
        std::size_t at = g.begin;
        const char32_t cp = uni::decode_next(word, at);
        v.letters.push_back(uni::to_lower(cp));
        v.ends.push_back(g.end);
    }
    return v;
}

std::string normalise_tag(std::string_view tag) {
    std::string t;
    for (char c : tag) t.push_back(c == '_' ? '-' : static_cast<char>((c >= 'A' && c <= 'Z') ? c + 32 : c));
    return t;
}

std::string display_with_points(std::string_view word, const std::vector<uint32_t>& points, std::string_view sep) {
    std::string out;
    std::size_t prev = 0;
    for (uint32_t p : points) {
        out.append(word.substr(prev, p - prev));
        out.append(sep);
        prev = p;
    }
    out.append(word.substr(prev));
    return out;
}

// Small thread-safe memo shared by both hyphenators.
class PointCache {
public:
    bool find(const std::string& key, std::vector<uint32_t>& out) const {
        std::lock_guard<std::mutex> lock(mu_);
        auto it = map_.find(key);
        if (it == map_.end()) return false;
        out = it->second;
        return true;
    }
    void put(const std::string& key, const std::vector<uint32_t>& v) const {
        std::lock_guard<std::mutex> lock(mu_);
        if (map_.size() >= kMaxCacheEntries) map_.clear();
        map_.emplace(key, v);
    }
    void clear() const {
        std::lock_guard<std::mutex> lock(mu_);
        map_.clear();
    }
private:
    mutable std::mutex mu_;
    mutable std::unordered_map<std::string, std::vector<uint32_t>> map_;
};

// "as-so-ciate" -> letters "associate" and hyphen boundaries {2, 4}.
bool parse_exception(std::string_view token, std::u32string& letters, std::vector<uint32_t>& boundaries) {
    letters.clear();
    boundaries.clear();
    for (char32_t cp : uni::decode_utf8(token)) {
        if (cp == '-') { if (!letters.empty()) boundaries.push_back(static_cast<uint32_t>(letters.size())); }
        else letters.push_back(uni::to_lower(cp));
    }
    if (!boundaries.empty() && boundaries.back() == letters.size()) boundaries.pop_back();
    return !letters.empty();
}

} // namespace

// ============================================================================
// PatternHyphenator (Liang)
// ============================================================================
struct PatternHyphenator::Impl {
    std::string tag;
    uint32_t left_min;
    uint32_t right_min;
    std::unordered_map<std::u32string, std::string> patterns; // letters (incl. '.') -> digit per boundary
    std::size_t max_len = 0;
    std::unordered_map<std::u32string, std::vector<uint32_t>> exceptions;
    PointCache cache;

    Impl(std::string t, uint32_t l, uint32_t r) : tag(std::move(t)), left_min(l), right_min(r) {}

    bool add_pattern(std::string_view token) {
        std::u32string letters;
        std::string digits(1, '\0');
        for (char32_t cp : uni::decode_utf8(token)) {
            if (cp >= '0' && cp <= '9') digits.back() = static_cast<char>(cp - '0');
            else { letters.push_back(uni::to_lower(cp)); digits.push_back('\0'); }
        }
        if (letters.empty()) return false;
        max_len = std::max(max_len, letters.size());
        auto ins = patterns.try_emplace(letters, digits);
        if (!ins.second)
            for (std::size_t k = 0; k < digits.size(); ++k)
                ins.first->second[k] = std::max(ins.first->second[k], digits[k]);
        return true;
    }

    std::vector<uint32_t> compute(std::string_view word) const {
        const WordView v = view_of(word);
        const std::size_t n = v.letters.size();
        if (n < static_cast<std::size_t>(left_min) + right_min || n > kMaxWordGraphemes) return {};

        std::vector<uint8_t> hy(n + 1, 0); // hy[j]: odd => hyphen allowed before letter j
        const auto ex = exceptions.find(v.letters);
        if (ex != exceptions.end()) {
            for (uint32_t b : ex->second)
                if (b < hy.size()) hy[b] = 1;
        } else {
            std::u32string text;
            text.reserve(n + 2);
            text.push_back('.');
            text += v.letters;
            text.push_back('.');
            const std::size_t m = text.size();
            std::vector<uint8_t> vals(m + 1, 0);
            std::u32string key;
            for (std::size_t s = 0; s < m; ++s) {
                for (std::size_t len = 1; len <= max_len && s + len <= m; ++len) {
                    key.assign(text, s, len);
                    const auto it = patterns.find(key);
                    if (it == patterns.end()) continue;
                    for (std::size_t k = 0; k <= len; ++k)
                        vals[s + k] = std::max<uint8_t>(vals[s + k], static_cast<uint8_t>(it->second[k]));
                }
            }
            for (std::size_t j = 1; j < n; ++j) hy[j] = vals[j + 1]; // text index of letter j is j+1
        }

        std::vector<uint32_t> points;
        for (std::size_t j = left_min; j + right_min <= n; ++j)
            if (j >= 1 && (hy[j] & 1)) points.push_back(v.ends[j - 1]);
        return points;
    }
};

PatternHyphenator::PatternHyphenator(std::string language_tag, uint32_t left_min, uint32_t right_min)
    : impl_(std::make_unique<Impl>(std::move(language_tag), left_min, right_min)) {}
PatternHyphenator::~PatternHyphenator() = default;

std::size_t PatternHyphenator::add_patterns(std::string_view text) {
    std::size_t added = 0;
    for (auto tok : split_ws(text)) if (impl_->add_pattern(tok)) ++added;
    impl_->cache.clear();
    return added;
}

std::size_t PatternHyphenator::add_exceptions(std::string_view text) {
    std::size_t added = 0;
    std::u32string letters;
    std::vector<uint32_t> boundaries;
    for (auto tok : split_ws(text)) {
        if (!parse_exception(tok, letters, boundaries)) continue;
        impl_->exceptions[letters] = boundaries;
        ++added;
    }
    impl_->cache.clear();
    return added;
}

PatternHyphenator::LoadResult PatternHyphenator::load_tex(std::string_view tex_source) {
    const std::string text = strip_tex_comments(tex_source);
    LoadResult r;
    const auto pattern_blocks = tex_blocks(text, "\\patterns");
    const auto exception_blocks = tex_blocks(text, "\\hyphenation");
    if (pattern_blocks.empty() && exception_blocks.empty()) {
        r.patterns = add_patterns(text);
        return r;
    }
    for (const auto& b : pattern_blocks) r.patterns += add_patterns(b);
    for (const auto& b : exception_blocks) r.exceptions += add_exceptions(b);
    return r;
}

std::vector<uint32_t> PatternHyphenator::break_points(std::string_view word_utf8, std::string_view) const {
    if (word_utf8.empty() || word_utf8.size() > 4 * kMaxWordGraphemes) return {};
    const std::string key(word_utf8);
    std::vector<uint32_t> out;
    if (impl_->cache.find(key, out)) return out;
    out = impl_->compute(word_utf8);
    impl_->cache.put(key, out);
    return out;
}

const std::string& PatternHyphenator::language_tag() const { return impl_->tag; }
std::size_t PatternHyphenator::pattern_count() const { return impl_->patterns.size(); }
std::size_t PatternHyphenator::exception_count() const { return impl_->exceptions.size(); }

std::string PatternHyphenator::hyphenate_for_display(std::string_view w, std::string_view sep) const {
    return display_with_points(w, break_points(w, {}), sep);
}

// ============================================================================
// IgboHyphenator
// ============================================================================
namespace {

enum class IgKind : uint8_t { kVowel, kNasal, kConsonant, kOther };

// Lowercase and strip tone/diacritics so classification works on the base letter
// (dot-below vowels fold to their plain vowel; syllabic-nasal accents fold to n/m).
char32_t igbo_fold(char32_t c) {
    c = uni::to_lower(c);
    if (c >= 0xE0 && c <= 0xE5) return 'a';
    if (c >= 0xE8 && c <= 0xEB) return 'e';
    if (c >= 0xEC && c <= 0xEF) return 'i';
    if ((c >= 0xF2 && c <= 0xF6)) return 'o';
    if (c >= 0xF9 && c <= 0xFC) return 'u';
    switch (c) {
        case 0x101: return 'a';
        case 0x113: return 'e';
        case 0x12B: case 0x1ECB: return 'i';
        case 0x14D: case 0x1ECD: return 'o';
        case 0x16B: case 0x1EE5: return 'u';
        case 0x144: case 0x1F9: case 0x1E45: return 'n';
        case 0x1E3F: return 'm';
        default: return c;
    }
}

IgKind igbo_kind(char32_t folded) {
    switch (folded) {
        case 'a': case 'e': case 'i': case 'o': case 'u': return IgKind::kVowel;
        case 'n': case 'm': return IgKind::kNasal;
        default: return uni::is_letter(folded) ? IgKind::kConsonant : IgKind::kOther;
    }
}

bool igbo_digraph(char32_t a, char32_t b, bool followed_by_vowel) {
    // ch gb gh gw kp kw sh are always single consonants; nw / ny only as an onset (before a vowel).
    if (a == 'c' && b == 'h') return true;
    if (a == 'g' && (b == 'b' || b == 'h' || b == 'w')) return true;
    if (a == 'k' && (b == 'p' || b == 'w')) return true;
    if (a == 's' && b == 'h') return true;
    if (a == 'n' && (b == 'w' || b == 'y')) return followed_by_vowel;
    return false;
}

} // namespace

struct IgboHyphenator::Impl {
    uint32_t left_min, right_min;
    std::unordered_map<std::u32string, std::vector<uint32_t>> exceptions;
    PointCache cache;

    Impl(uint32_t l, uint32_t r) : left_min(l), right_min(r) {}

    // Syllable structure: (C|N)? V  |  syllabic N.   Boundaries fall between syllables.
    std::vector<uint32_t> compute(std::string_view word) const {
        const WordView v = view_of(word);
        const std::size_t n = v.letters.size();
        if (n < static_cast<std::size_t>(left_min) + right_min || n > kMaxWordGraphemes) return {};

        std::vector<char32_t> folded(n);
        std::vector<IgKind> kind(n);
        for (std::size_t i = 0; i < n; ++i) {
            folded[i] = igbo_fold(v.letters[i]);
            kind[i] = igbo_kind(folded[i]);
            if (kind[i] == IgKind::kOther) return {};
        }

        struct Unit { std::size_t g; IgKind kind; };
        std::vector<Unit> units;
        for (std::size_t i = 0; i < n;) {
            if (i + 1 < n) {
                const bool vowel_after = i + 2 < n && kind[i + 2] == IgKind::kVowel;
                if (igbo_digraph(folded[i], folded[i + 1], vowel_after)) {
                    units.push_back({i, IgKind::kConsonant});
                    i += 2;
                    continue;
                }
            }
            units.push_back({i, kind[i]});
            ++i;
        }

        std::vector<std::size_t> starts; // grapheme index where each syllable begins
        for (std::size_t u = 0; u < units.size();) {
            starts.push_back(units[u].g);
            if (units[u].kind == IgKind::kVowel) { ++u; continue; }
            if (units[u].kind == IgKind::kNasal && !(u + 1 < units.size() && units[u + 1].kind == IgKind::kVowel)) {
                // Syllabic nasal: n / m before a consonant or at the end. A geminate (nn, mm) splits
                // BETWEEN the two letters ("nwan-ne"), so the first nasal joins the previous syllable.
                const bool geminate = u + 1 < units.size() && units[u + 1].kind == IgKind::kNasal &&
                                      folded[units[u + 1].g] == folded[units[u].g];
                if (geminate && starts.size() > 1) starts.pop_back();
                ++u;
                continue;
            }
            std::size_t j = u + 1;
            while (j < units.size() && units[j].kind != IgKind::kVowel) ++j;
            if (j < units.size()) u = j + 1; // consonant cluster + vowel
            else { // trailing consonants (loanwords) belong to the previous syllable
                if (starts.size() > 1) starts.pop_back();
                u = units.size();
            }
        }

        std::vector<uint32_t> points;
        for (std::size_t k = 1; k < starts.size(); ++k) {
            const std::size_t s = starts[k];
            if (s >= left_min && n - s >= right_min) points.push_back(v.ends[s - 1]);
        }

        const auto ex = exceptions.find(v.letters);
        if (ex != exceptions.end()) {
            points.clear();
            for (uint32_t b : ex->second)
                if (b >= left_min && b < n && n - b >= right_min) points.push_back(v.ends[b - 1]);
        }
        return points;
    }
};

IgboHyphenator::IgboHyphenator(uint32_t left_min, uint32_t right_min)
    : impl_(std::make_unique<Impl>(left_min, right_min)) {}
IgboHyphenator::~IgboHyphenator() = default;

std::size_t IgboHyphenator::add_exceptions(std::string_view text) {
    std::size_t added = 0;
    std::u32string letters;
    std::vector<uint32_t> boundaries;
    for (auto tok : split_ws(text)) {
        if (!parse_exception(tok, letters, boundaries)) continue;
        impl_->exceptions[letters] = boundaries;
        ++added;
    }
    impl_->cache.clear();
    return added;
}

std::vector<uint32_t> IgboHyphenator::break_points(std::string_view word_utf8, std::string_view) const {
    if (word_utf8.empty() || word_utf8.size() > 4 * kMaxWordGraphemes) return {};
    const std::string key(word_utf8);
    std::vector<uint32_t> out;
    if (impl_->cache.find(key, out)) return out;
    out = impl_->compute(word_utf8);
    impl_->cache.put(key, out);
    return out;
}

std::string IgboHyphenator::hyphenate_for_display(std::string_view w, std::string_view sep) const {
    return display_with_points(w, break_points(w, {}), sep);
}

// ============================================================================
// HyphenationRegistry
// ============================================================================
HyphenationRegistry::HyphenationRegistry() = default;
HyphenationRegistry::~HyphenationRegistry() = default;

void HyphenationRegistry::add(std::string language_tag, std::shared_ptr<const Hyphenator> hyphenator) {
    std::unique_lock<std::shared_mutex> lock(mu_);
    by_tag_[normalise_tag(language_tag)] = std::move(hyphenator);
}

void HyphenationRegistry::set_default_language(std::string language_tag) {
    std::unique_lock<std::shared_mutex> lock(mu_);
    default_tag_ = normalise_tag(language_tag);
}

bool HyphenationRegistry::has_language(std::string_view language_tag) const {
    std::shared_lock<std::shared_mutex> lock(mu_);
    std::string t = normalise_tag(language_tag);
    while (!t.empty()) {
        if (by_tag_.count(t)) return true;
        const std::size_t dash = t.find_last_of('-');
        if (dash == std::string::npos) break;
        t.resize(dash);
    }
    return false;
}

const Hyphenator* HyphenationRegistry::resolve(std::string_view language) const {
    auto lookup = [&](std::string t) -> const Hyphenator* {
        while (!t.empty()) {
            const auto it = by_tag_.find(t);
            if (it != by_tag_.end()) return it->second.get();
            const std::size_t dash = t.find_last_of('-');
            if (dash == std::string::npos) break;
            t.resize(dash);
        }
        return nullptr;
    };
    if (const Hyphenator* h = lookup(normalise_tag(language))) return h;
    return default_tag_.empty() ? nullptr : lookup(default_tag_);
}

std::vector<uint32_t> HyphenationRegistry::break_points(std::string_view word_utf8, std::string_view language) const {
    // Hyphenators are immutable once registered; holding the shared lock across the call
    // keeps the entry alive without copying the shared_ptr per word.
    std::shared_lock<std::shared_mutex> lock(mu_);
    const Hyphenator* h = resolve(language);
    return h ? h->break_points(word_utf8, language) : std::vector<uint32_t>{};
}

// ============================================================================
// Factories
// ============================================================================
namespace {
std::unique_ptr<PatternHyphenator> make_from_embedded(const char* tag, const hyph_data::EmbeddedPatterns& d) {
    auto h = std::make_unique<PatternHyphenator>(tag, 2, 3);
    for (std::size_t i = 0; i < d.chunk_count; ++i) h->add_patterns(d.pattern_chunks[i]);
    h->add_exceptions(d.exceptions);
    return h;
}
} // namespace

std::unique_ptr<PatternHyphenator> make_english_us_hyphenator() { return make_from_embedded("en-US", hyph_data::embedded_enus()); }
std::unique_ptr<PatternHyphenator> make_english_gb_hyphenator() { return make_from_embedded("en-GB", hyph_data::embedded_engb()); }
std::unique_ptr<IgboHyphenator> make_igbo_hyphenator() { return std::make_unique<IgboHyphenator>(); }

std::shared_ptr<HyphenationRegistry> make_default_hyphenation_registry() {
    auto reg = std::make_shared<HyphenationRegistry>();
    std::shared_ptr<const Hyphenator> us = make_english_us_hyphenator();
    std::shared_ptr<const Hyphenator> gb = make_english_gb_hyphenator();
    std::shared_ptr<const Hyphenator> ig = make_igbo_hyphenator();
    for (const char* t : {"en-US", "en"}) reg->add(t, us);
    for (const char* t : {"en-GB", "en-NG", "en-AU", "en-NZ", "en-ZA", "en-IE", "en-IN"}) reg->add(t, gb);
    for (const char* t : {"ig", "ig-NG"}) reg->add(t, ig);
    return reg;
}

} // namespace idoc::layout
