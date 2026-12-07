// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
// iDoc autocorrect: language rule tables shared by every iSuite app.
#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace idoc::autocorrect {

// Returns true and fills `out` when `word` (a bare token typed before a space or
// punctuation mark, no surrounding whitespace) should be replaced.
// `lang` is a BCP-47 style tag ("en", "en-GB", "en-US"); unknown languages fall
// back to no correction. Casing of the typed word is respected:
//   "teh" -> "the", "Teh" -> "The", "TEH" is left alone (probably an acronym),
//   "im"/"Im" -> "I'm", "i" -> "I".
bool correct_word(std::string_view lang, std::string_view word, std::string& out);

// What kind of correction correct_word made (so each AutoCorrect option can switch its own kind off).
enum class CorrectionKind {
    Typo,         // teh -> the, thats -> that's, dont -> don't
    Pronoun,      // i, im, ive, i'll, i'd -> I, I'm, I've, I'll, I'd
    ProperName,   // days, months, languages and nationalities: monday -> Monday, english -> English
    SuiteName,    // our own names in their exact casing: idraw -> iDraw, luminiz -> Luminiz
};
bool correct_word(std::string_view lang, std::string_view word, std::string& out, CorrectionKind& kind);

// The organisation's and the suite's own names in their exact casing (Luminiz, Veloxiti, Zuria, iSuite, iDraw ...).
// Spelling never flags them and AutoCorrect restores their casing, in every language.
const std::vector<std::string>& suite_names();
// True when `word` is one of suite_names() in any casing, with or without a possessive 's ("iDraw's").
bool is_suite_name(std::string_view word);

// True when the language has a rule table.
bool language_supported(std::string_view lang);

} // namespace idoc::autocorrect
