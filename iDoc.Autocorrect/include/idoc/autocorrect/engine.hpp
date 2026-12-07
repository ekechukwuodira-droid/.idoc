// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
// iDoc AutoCorrect engine: what typing one character should do, shared by every iSuite app (iWord, iPage, iDraw
// text, iSheet cells ...). Apps feed it the typed key and the paragraph text before the caret and apply the answer.
#pragma once
#include <cstddef>
#include <string>
#include <unordered_map>

namespace idoc::autocorrect {

/// What typing one character should do.
struct Action {
    enum class Kind { InsertOriginal, ReplaceTyped, ReplacePreviousWord, CreateList };
    Kind kind = Kind::InsertOriginal;
    std::string output;          // what to insert (ReplacePreviousWord: after removing `backspaces` code points)
    std::size_t backspaces = 0;
    bool ordered_list = false;   // CreateList: numbered (true) or bulleted
};

/// A replacement of the text just before the caret (used at Enter, where no character is typed).
struct Result {
    bool replaced = false;
    std::size_t erase_codepoints = 0;   // code points before the caret to replace
    std::string replacement;            // UTF-8, excluding the trigger
};

class Engine {
public:
    Engine() = default;

    bool enabled = true;
    std::string language = "en";        ///< BCP-47; selects the word table (see correct_word)
    bool smart_quotes = true;           ///< "straight" -> “smart” quotes (and apostrophes in replacements: don’t)
    bool smart_dashes = true;           ///< -- -> –, --- -> —, ... -> …
    bool replace_typos = true;          ///< typos and contractions (teh -> the, thats -> that's, dont -> don't)
    bool capitalize_sentences = true;   ///< the first letter of a sentence
    bool capitalize_i = true;           ///< i, im, ive, i'll, i'd -> I, I'm, I've, I'll, I'd
    bool capitalize_names = true;       ///< days, months, languages and the suite's own names (monday, idraw -> iDraw)
    bool auto_symbols = true;           ///< (c) ©, (r) ®, (tm) ™, -> →, <- ←, 1/2 ½ ...
    bool auto_lists = true;             ///< "1. " / "* " at a paragraph's start starts a numbered / bulleted list

    /// Decides what typing `typed` (one character, UTF-8) after `preceding` (the paragraph's text before the caret)
    /// should do: smart quotes, symbols, sentence capitals, automatic lists, word replacements.
    Action process_key_input(const std::string& typed, const std::string& preceding) const;

    /// The word just before the caret, when a boundary (Enter) ends it without a typed character.
    Result on_word_boundary(const std::string& text_before_cursor) const;

    /// A typed straight quote as the opening or closing typographic quote for its context.
    std::string transform_quote(char quote_char, const std::string& text_before_cursor) const;

    /// The user's own AutoCorrect entries (checked before the built-in tables; the replacement's casing is kept).
    void add_rule(std::string from, std::string to);
    void remove_rule(const std::string& from);
    bool has_rule(const std::string& from) const;

private:
    /// The replacement for the last word of `text` (punctuation before the word stays), or nothing.
    Result replace_last_word(const std::string& text) const;
    std::unordered_map<std::string, std::string> rules_;
};

} // namespace idoc::autocorrect
