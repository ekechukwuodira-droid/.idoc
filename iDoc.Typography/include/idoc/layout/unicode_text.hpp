// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
// Unicode services for the typography engine.
//
// Everything in here is pure, platform-independent and deterministic, so the
// same paragraph breaks at the same places on Windows, macOS and Linux. Only
// glyph *advances* come from the platform text stack (see text_metrics.hpp);
// *where a line may break* and *in which visual order text is shown* are
// decided here.
//
// Coverage note: keep Unicode support boundaries explicit and testable.
//   * UTF-8 decoding with strict validation (overlongs, surrogates, > U+10FFFF).
//   * Grapheme clusters: combining marks, variation selectors, ZWJ emoji
//     sequences, skin-tone modifiers, regional-indicator pairs, Hangul jamo,
//     CR LF. (A practical subset of UAX #29; no Indic conjunct rules.)
//   * Line breaking: UAX #14 rules LB4-LB31 for the classes that matter in
//     real documents (spaces, hyphens, NBSP/word-joiner, ZWSP, soft hyphen,
//     quotes, brackets, numeric sequences, CJK ideographs/kana, emoji,
//     regional indicators). Dictionary-based scripts (Thai, Lao, Khmer,
//     Myanmar) are treated as letters; the breaker's emergency break still
//     prevents overflow.
//   * Bidi: UAX #9 subset - first-strong paragraph direction, strong/weak/
//     neutral resolution (W2/W7/N1/N2 equivalents), implicit levels, L1 and L2
//     reordering. No explicit embeddings/overrides/isolates, no bracket
//     pairing, no mirroring.
//   * Case mapping: ASCII, Latin-1, Latin Extended-A/B (common), Latin
//     Extended Additional (Vietnamese, Igbo dot-below letters), Greek,
//     Cyrillic, and sharp-s.

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace idoc::layout::unicode {

struct ByteRange {
    uint32_t begin = 0;
    uint32_t end = 0;
};

// ---- UTF-8 / UTF-16 --------------------------------------------------------

// Decodes one code point at `index` and advances it. Invalid input yields
// U+FFFD and consumes exactly one byte (so decoding always makes progress).
char32_t decode_next(std::string_view text, std::size_t& index, bool* valid = nullptr);
std::u32string decode_utf8(std::string_view text, bool* valid = nullptr);
void append_utf8(std::string& out, char32_t cp);
std::u16string utf8_to_utf16(std::string_view text);
std::u16string u32_to_utf16(std::u32string_view text);

// ---- Character properties --------------------------------------------------

bool is_extend(char32_t cp);         // combining / variation selector / tag characters
bool is_breaking_space(char32_t cp); // spaces that hang at a wrapped line end (not NBSP)
bool is_letter(char32_t cp);         // conservative "alphabetic" test (hyphenation, words)
bool is_lowercase(char32_t cp);
bool is_wide(char32_t cp);           // East-Asian wide / emoji (portable metrics)
std::u32string to_upper_full(char32_t cp);
char32_t to_lower(char32_t cp); // simple 1:1 lowercase over the same coverage as to_upper_full

// ---- Grapheme clusters -----------------------------------------------------

// Byte ranges of the user-perceived characters of `utf8`, in order, covering
// the whole string with no gaps.
std::vector<ByteRange> split_graphemes(std::string_view utf8);

// ---- Line breaking (UAX #14 subset) ----------------------------------------

enum class LineBreakClass : uint8_t {
    kBK, kCR, kLF, kNL, kSP, kZW, kZWJ, kWJ, kGL, kBA, kHY, kB2, kOP, kCL, kCP,
    kEX, kIS, kSY, kQU, kPR, kPO, kNU, kNS, kID, kRI, kAL
};

enum class BreakOpportunity : uint8_t { kNone, kAllowed, kMandatory };

LineBreakClass line_break_class(char32_t cp);

// `base_cps[i]` is the base code point of the i-th unit (grapheme cluster or
// inline object). Result[i] describes the boundary AFTER unit i; the boundary
// after the last unit is always kMandatory.
std::vector<BreakOpportunity> compute_line_breaks(const std::vector<char32_t>& base_cps);

// ---- Bidi (UAX #9 subset) --------------------------------------------------

enum class BidiClass : uint8_t { kL, kR, kEN, kAN, kNeutral };

BidiClass bidi_class(char32_t cp);
bool detect_base_rtl(const std::vector<char32_t>& cps);
bool has_rtl_content(const std::vector<char32_t>& cps);

// Embedding level per unit (0 = LTR base, 1 = RTL base, higher = nested).
std::vector<uint8_t> resolve_bidi_levels(const std::vector<char32_t>& cps, bool base_rtl);

// Rule L2: returns the visual order of `levels` (order[k] = logical index shown
// at visual position k).
std::vector<uint32_t> reorder_visual(const std::vector<uint8_t>& levels);

} // namespace idoc::layout::unicode
