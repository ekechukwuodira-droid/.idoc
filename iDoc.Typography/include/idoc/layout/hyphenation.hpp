// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
// Automatic hyphenation for the line breaker (LineBreakerOptions::hyphenator).
//
// Three building blocks, all implementing `Hyphenator` and all thread-safe
// once configured:
//
//   PatternHyphenator     Franklin Liang's algorithm (TeX patterns + exception
//                         list). Any language from the TeX hyph-utf8 collection
//                         can be loaded at runtime with load_tex(); American
//                         and British English are embedded.
//   IgboHyphenator        Rule-based syllabifier for Igbo (Onwu orthography:
//                         dot-below vowels, tone marks, digraphs, syllabic
//                         nasals). No pattern corpus exists for Igbo, so this
//                         encodes the phonological syllable structure. It is
//                         linguistically principled but has NOT been reviewed
//                         by a native-speaker orthography editor: treat its
//                         output as a strong default and correct it with
//                         add_exceptions().
//   HyphenationRegistry   Routes a BCP-47 language tag ("en-GB", "ig", ...) to
//                         the right hyphenator; plug this one into the breaker.
//
// Contract with the breaker: `break_points()` receives one maximal run of
// letters (UTF-8) and returns ascending byte offsets, on grapheme boundaries,
// where a hyphen may be inserted. The breaker applies its own minimum prefix /
// suffix on top of each hyphenator's language-specific minimums.

#include "idoc/layout/line_breaker.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace idoc::layout {

class PatternHyphenator final : public Hyphenator {
public:
    // left_min / right_min: fewest letters allowed before / after a hyphen
    // (TeX \lefthyphenmin / \righthyphenmin; 2/3 for English).
    explicit PatternHyphenator(std::string language_tag, uint32_t left_min = 2, uint32_t right_min = 3);
    ~PatternHyphenator() override;

    PatternHyphenator(const PatternHyphenator&) = delete;
    PatternHyphenator& operator=(const PatternHyphenator&) = delete;

    struct LoadResult {
        std::size_t patterns = 0;
        std::size_t exceptions = 0;
    };

    // Loads a hyph-utf8 style TeX file: every \patterns{...} and
    // \hyphenation{...} block (comments stripped). If the text contains
    // neither command it is treated as a bare whitespace-separated pattern list.
    LoadResult load_tex(std::string_view tex_source);

    // Bare token lists: patterns like ".ach4" / "a1b", exceptions like "as-so-ciate".
    std::size_t add_patterns(std::string_view whitespace_separated);
    std::size_t add_exceptions(std::string_view whitespace_separated);

    // Configure before sharing between threads.
    std::vector<uint32_t> break_points(std::string_view word_utf8, std::string_view language) const override;

    const std::string& language_tag() const;
    std::size_t pattern_count() const;
    std::size_t exception_count() const;

    // Debug/test helper: "hy-phen-ation".
    std::string hyphenate_for_display(std::string_view word_utf8, std::string_view separator = "-") const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class IgboHyphenator final : public Hyphenator {
public:
    explicit IgboHyphenator(uint32_t left_min = 2, uint32_t right_min = 2);
    ~IgboHyphenator() override;

    IgboHyphenator(const IgboHyphenator&) = delete;
    IgboHyphenator& operator=(const IgboHyphenator&) = delete;

    // Exact-word overrides, "a-sụ-sụ" style tokens (case-insensitive).
    // Configure before sharing between threads.
    std::size_t add_exceptions(std::string_view whitespace_separated);

    std::vector<uint32_t> break_points(std::string_view word_utf8, std::string_view language) const override;
    std::string hyphenate_for_display(std::string_view word_utf8, std::string_view separator = "-") const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class HyphenationRegistry final : public Hyphenator {
public:
    HyphenationRegistry();
    ~HyphenationRegistry() override;

    HyphenationRegistry(const HyphenationRegistry&) = delete;
    HyphenationRegistry& operator=(const HyphenationRegistry&) = delete;

    // Tags are case-insensitive; '_' and '-' are equivalent. Lookup tries the
    // full tag, then strips subtags from the right ("en-GB-oxendict" ->
    // "en-GB" -> "en"), then the default language. Thread-safe.
    void add(std::string language_tag, std::shared_ptr<const Hyphenator> hyphenator);
    void set_default_language(std::string language_tag); // used when the requested language is empty/unknown
    bool has_language(std::string_view language_tag) const;

    std::vector<uint32_t> break_points(std::string_view word_utf8, std::string_view language) const override;

private:
    const Hyphenator* resolve(std::string_view language) const;
    mutable std::shared_mutex mu_;
    std::unordered_map<std::string, std::shared_ptr<const Hyphenator>> by_tag_;
    std::string default_tag_;
};

// ---- Ready-made instances ---------------------------------------------------
std::unique_ptr<PatternHyphenator> make_english_us_hyphenator(); // embedded TeX hyph-en-us
std::unique_ptr<PatternHyphenator> make_english_gb_hyphenator(); // embedded TeX hyph-en-gb
std::unique_ptr<IgboHyphenator> make_igbo_hyphenator();

// Registry preloaded with:
//   en-US, en (-> US)                                   American English patterns
//   en-GB, en-NG, en-AU, en-NZ, en-ZA, en-IE, en-IN     British spelling patterns
//   ig, ig-NG                                           Igbo rules
// default language: none (unknown/empty language => no hyphenation).
std::shared_ptr<HyphenationRegistry> make_default_hyphenation_registry();

} // namespace idoc::layout
