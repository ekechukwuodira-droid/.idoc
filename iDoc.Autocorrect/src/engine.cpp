// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/autocorrect/engine.hpp"

#include <cctype>
#include <cstring>
#include "idoc/autocorrect/autocorrect.hpp"

namespace idoc::autocorrect {
namespace {

const char* const kRightQuote = "\xE2\x80\x99";   // ’ (also the typographic apostrophe)

std::size_t codepoints(const std::string& s) {
    std::size_t n = 0;
    for (unsigned char c : s) if ((c & 0xC0u) != 0x80u) ++n;
    return n;
}

std::string lower_ascii(const std::string& s) {
    std::string out = s;
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool ends_with(const std::string& text, const char* suffix) {
    const std::size_t n = std::strlen(suffix);
    return text.size() >= n && text.compare(text.size() - n, n, suffix) == 0;
}

bool ieq_ascii(const std::string& a, const char* b) {
    const std::size_t n = std::strlen(b);
    if (a.size() != n) return false;
    for (std::size_t i = 0; i < n; ++i)
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
    return true;
}

bool iends_with(const std::string& s, const char* suffix) {
    const std::size_t n = std::strlen(suffix);
    return s.size() >= n && ieq_ascii(s.substr(s.size() - n), suffix);
}

std::string last_token(const std::string& text) {
    std::size_t i = text.size();
    while (i > 0 && std::isspace(static_cast<unsigned char>(text[i - 1]))) --i;
    const std::size_t end = i;
    while (i > 0 && !std::isspace(static_cast<unsigned char>(text[i - 1]))) --i;
    return text.substr(i, end - i);
}

std::string trim(const std::string& s) {
    std::size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

bool start_of_sentence(const std::string& preceding) {
    std::size_t i = preceding.size();
    while (i > 0 && std::isspace(static_cast<unsigned char>(preceding[i - 1]))) --i;
    if (i == 0) return true;
    // Only after whitespace: "e.g" or "3.5" mid-word must not capitalize the next letter.
    if (i == preceding.size()) return false;
    const char last = preceding[i - 1];
    return last == '.' || last == '?' || last == '!' || last == '\n' || last == '\r';
}

Action replace_word(std::size_t backspaces, std::string output) {
    Action a;
    a.kind = Action::Kind::ReplacePreviousWord;
    a.backspaces = backspaces;
    a.output = std::move(output);
    return a;
}

/// Typographic apostrophes back to ASCII for the table lookup (smart quotes turn i'm into i’m while typing).
std::string ascii_apostrophes(const std::string& s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s.compare(i, 3, kRightQuote) == 0) { out += '\''; i += 2; }
        else out += s[i];
    }
    return out;
}

std::string smart_apostrophes(const std::string& s) {
    std::string out;
    for (char c : s) { if (c == '\'') out += kRightQuote; else out += c; }
    return out;
}

} // namespace

void Engine::add_rule(std::string from, std::string to) {
    if (!from.empty()) rules_[lower_ascii(from)] = std::move(to);
}
void Engine::remove_rule(const std::string& from) { rules_.erase(lower_ascii(from)); }
bool Engine::has_rule(const std::string& from) const { return rules_.count(lower_ascii(from)) != 0; }

Result Engine::replace_last_word(const std::string& text) const {
    Result res;
    if (text.empty() || std::isspace(static_cast<unsigned char>(text.back()))) return res;
    const std::string token = last_token(text);
    // Opening punctuation and quotes before the word stay: “thats -> “that’s, (teh -> (the.
    std::size_t lead = 0;
    while (lead < token.size()) {
        const unsigned char c = static_cast<unsigned char>(token[lead]);
        if (std::isalnum(c) || c >= 0x80u) {
            if (c >= 0x80u && (token.compare(lead, 3, "\xE2\x80\x9C") == 0 || token.compare(lead, 3, "\xE2\x80\x98") == 0)) { lead += 3; continue; }
            break;
        }
        ++lead;
    }
    const std::string core = token.substr(lead);
    if (core.empty()) return res;

    std::string fix;
    if (replace_typos) {
        auto it = rules_.find(lower_ascii(core));
        if (it != rules_.end()) {
            fix = it->second;
            if (std::isupper(static_cast<unsigned char>(core[0])) && !fix.empty() && std::islower(static_cast<unsigned char>(fix[0])))
                fix[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(fix[0])));
        }
    }
    if (fix.empty()) {
        CorrectionKind kind = CorrectionKind::Typo;
        std::string out;
        if (!correct_word(language, ascii_apostrophes(core), out, kind)) return res;
        const bool allowed = kind == CorrectionKind::Typo ? replace_typos
                           : kind == CorrectionKind::Pronoun ? capitalize_i
                                                             : capitalize_names;
        if (!allowed) return res;
        fix = std::move(out);
    }
    if (smart_quotes) fix = smart_apostrophes(fix);
    if (fix == core) return res;
    res.replaced = true;
    res.erase_codepoints = codepoints(core);
    res.replacement = std::move(fix);
    return res;
}

Result Engine::on_word_boundary(const std::string& text_before_cursor) const {
    Result res;
    if (!enabled || text_before_cursor.empty()) return res;
    if (smart_dashes) {
        if (ends_with(text_before_cursor, "---")) return {true, 3, "\xE2\x80\x94"};   // —
        if (ends_with(text_before_cursor, "--")) return {true, 2, "\xE2\x80\x93"};    // –
        if (ends_with(text_before_cursor, "...")) return {true, 3, "\xE2\x80\xA6"};   // …
    }
    return replace_last_word(text_before_cursor);
}

Action Engine::process_key_input(const std::string& typed, const std::string& preceding) const {
    Action keep;
    keep.output = typed;
    if (!enabled || typed.empty()) return keep;

    // 1. Smart quotes.
    if (smart_quotes && (typed == "\"" || typed == "'")) {
        Action a;
        a.kind = Action::Kind::ReplaceTyped;
        a.output = transform_quote(typed[0], preceding);
        return a;
    }
    // 1b. Symbols completed by the typed key: "--" + "-" -> em dash, "-" + ">" -> arrow, "(c" + ")" -> ©.
    if (auto_symbols) {
        if (typed == "-" && !preceding.empty() && preceding.back() == '-') return replace_word(1, "\xE2\x80\x94");
        if (typed == ">" && !preceding.empty() && preceding.back() == '-') return replace_word(1, "\xE2\x86\x92");
        if (typed == ")") {
            if (iends_with(preceding, "(c")) return replace_word(2, "\xC2\xA9");
            if (iends_with(preceding, "(r")) return replace_word(2, "\xC2\xAE");
            if (iends_with(preceding, "(tm")) return replace_word(3, "\xE2\x84\xA2");
        }
    }
    // 2. Capitalize the first letter of a sentence.
    if (capitalize_sentences && typed.size() == 1 && std::islower(static_cast<unsigned char>(typed[0])) && start_of_sentence(preceding)) {
        Action a;
        a.kind = Action::Kind::ReplaceTyped;
        a.output = std::string(1, static_cast<char>(std::toupper(static_cast<unsigned char>(typed[0]))));
        return a;
    }
    // 3. Space and punctuation end a word.
    const bool boundary = typed == " " || typed == "." || typed == "," || typed == ";" || typed == ":" || typed == "!" || typed == "?" ||
                          typed == ")" || typed == "\t";
    if (!boundary) return keep;
    if (auto_lists && typed == " ") {
        const std::string line = trim(preceding);
        if (line == preceding && (line == "1." || line == "1)" || line == "a." || line == "i.")) {
            Action a;
            a.kind = Action::Kind::CreateList;
            a.backspaces = line.size();
            a.ordered_list = true;
            return a;
        }
        if (line == preceding && (line == "*" || line == "-" || line == "\xE2\x80\xA2")) {
            Action a;
            a.kind = Action::Kind::CreateList;
            a.backspaces = codepoints(line);
            return a;
        }
    }
    const std::string token = last_token(preceding);
    if (token.empty() || std::isspace(static_cast<unsigned char>(preceding.back()))) return keep;
    if (auto_symbols) {
        struct Sym { const char* from; const char* to; };
        static const Sym syms[] = {{"(c)", "\xC2\xA9"}, {"(r)", "\xC2\xAE"}, {"(tm)", "\xE2\x84\xA2"}, {"->", "\xE2\x86\x92"}, {"<-", "\xE2\x86\x90"},
                                   {"!=", "\xE2\x89\xA0"}, {">=", "\xE2\x89\xA5"}, {"<=", "\xE2\x89\xA4"}, {"1/2", "\xC2\xBD"}, {"1/4", "\xC2\xBC"},
                                   {"3/4", "\xC2\xBE"}, {"...", "\xE2\x80\xA6"}};
        for (const auto& sy : syms)
            if (ieq_ascii(token, sy.from)) return replace_word(token.size(), std::string(sy.to) + typed);
        if (token == "--") return replace_word(2, std::string("\xE2\x80\x94") + (typed == " " ? "" : typed));
    }
    const Result r = replace_last_word(preceding);
    if (r.replaced) return replace_word(r.erase_codepoints, r.replacement + typed);
    return keep;
}

std::string Engine::transform_quote(char quote_char, const std::string& text_before_cursor) const {
    if (!enabled || !smart_quotes || (quote_char != '"' && quote_char != '\'')) return std::string(1, quote_char);
    const bool opening = text_before_cursor.empty() || std::isspace(static_cast<unsigned char>(text_before_cursor.back())) ||
                         text_before_cursor.back() == '(' || text_before_cursor.back() == '[' || text_before_cursor.back() == '{';
    if (quote_char == '"') return opening ? "\xE2\x80\x9C" : "\xE2\x80\x9D";   // “ / ”
    return opening ? "\xE2\x80\x98" : kRightQuote;                              // ‘ / ’
}

} // namespace idoc::autocorrect
