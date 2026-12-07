// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/autocorrect/autocorrect.hpp"
#include <cctype>
#include <unordered_map>
#include <vector>

namespace idoc::autocorrect {
namespace {

using Table = std::unordered_map<std::string, std::string>;

std::string lower_ascii(std::string_view s) {
    std::string r(s);
    for (auto& c : r) c = (char)std::tolower((unsigned char)c);
    return r;
}

// Typed words are lower-case keys; values carry their final casing when it is fixed
// (I'm, I'll ...). Values starting with '=' are "fixed casing, never re-case".
const Table& english() {
    static const Table t = [] {
        Table m;
        auto add = [&](const char* k, const char* v) { m[k] = v; };
        // Pronoun I and its contractions: always capital, whatever was typed.
        add("i", "=I");
        add("im", "=I'm"); add("i'm", "=I'm");
        add("ive", "=I've"); add("i've", "=I've");
        add("i'll", "=I'll");
        add("i'd", "=I'd");
        // Contractions that are not ordinary words without the apostrophe.
        const char* pairs[][2] = {
            {"thats","that's"},{"whats","what's"},{"theres","there's"},{"heres","here's"},
            {"wheres","where's"},{"whos","who's"},{"hows","how's"},{"whens","when's"},
            {"youre","you're"},{"theyre","they're"},{"youve","you've"},{"youll","you'll"},
            {"youd","you'd"},{"theyve","they've"},{"theyll","they'll"},{"theyd","they'd"},
            {"weve","we've"},{"itll","it'll"},{"thatll","that'll"},{"wouldve","would've"},
            {"couldve","could've"},{"shouldve","should've"},{"mightve","might've"},
            {"hes","he's"},{"shes","she's"},{"letss","let's"},
            {"dont","don't"},{"doesnt","doesn't"},{"didnt","didn't"},{"cant","can't"},
            {"wont","won't"},{"isnt","isn't"},{"arent","aren't"},{"wasnt","wasn't"},
            {"werent","weren't"},{"hasnt","hasn't"},{"havent","haven't"},{"hadnt","hadn't"},
            {"couldnt","couldn't"},{"shouldnt","shouldn't"},{"wouldnt","wouldn't"},
            {"mustnt","mustn't"},{"neednt","needn't"},{"aint","ain't"},{"ive","I've"},
            // Common typos
            {"teh","the"},{"adn","and"},{"waht","what"},{"taht","that"},{"thsi","this"},
            {"hte","the"},{"nad","and"},{"wiht","with"},{"yuo","you"},
            {"recieve","receive"},{"recieved","received"},{"recieving","receiving"},
            {"seperate","separate"},{"seperated","separated"},{"definately","definitely"},
            {"definatly","definitely"},{"occured","occurred"},{"untill","until"},{"alot","a lot"},
            {"truely","truly"},{"goverment","government"},{"enviroment","environment"},
            {"beleive","believe"},{"cheif","chief"},{"accomodate","accommodate"},
            {"acheive","achieve"},{"accross","across"},{"agressive","aggressive"},
            {"appearence","appearance"},{"arguement","argument"},{"basicly","basically"},
            {"begining","beginning"},{"calender","calendar"},{"collegue","colleague"},
            {"commitee","committee"},{"completly","completely"},{"concious","conscious"},
            {"curiousity","curiosity"},{"embarass","embarrass"},{"existance","existence"},
            {"familar","familiar"},{"finaly","finally"},{"foriegn","foreign"},{"fourty","forty"},
            {"garantee","guarantee"},{"happend","happened"},{"immediatly","immediately"},
            {"incidently","incidentally"},{"independant","independent"},{"intrest","interest"},
            {"knowlege","knowledge"},{"neccessary","necessary"},{"necesary","necessary"},
            {"noticable","noticeable"},{"ocasion","occasion"},{"occurance","occurrence"},
            {"paralell","parallel"},{"peice","piece"},{"prefered","preferred"},
            {"publically","publicly"},{"realy","really"},{"refered","referred"},
            {"rember","remember"},{"sence","sense"},{"succesful","successful"},
            {"suprise","surprise"},{"tommorow","tomorrow"},{"tomorow","tomorrow"},
            {"unfortunatly","unfortunately"},{"wierd","weird"},{"writting","writing"},
            {"becuase","because"},{"becasue","because"},{"thier","their"},{"freind","friend"},
            {"wich","which"},{"whcih","which"},{"adress","address"},{"buisness","business"},
            {"comming","coming"},{"diffrent","different"},
            {"excercise","exercise"},{"gaurd","guard"},{"harrass","harass"},{"humourous","humorous"},
            {"lenght","length"},{"mispell","misspell"},{"persistant","persistent"},
            {"possesion","possession"},{"reccomend","recommend"},{"recomend","recommend"},
            {"relevent","relevant"},{"restaraunt","restaurant"},{"scedule","schedule"},
            {"tounge","tongue"},{"tyrany","tyranny"},{"wensday","Wednesday"},
        };
        for (auto& p : pairs) m[p[0]] = p[1];
        m["ive"] = "=I've";
        return m;
    }();
    return t;
}

// Words English always capitalizes. "march", "may" and "august" are ordinary words too and are left alone.
const Table& english_proper() {
    static const Table t = [] {
        Table m;
        const char* words[] = {
            "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday",
            "January", "February", "April", "June", "July", "September", "October", "November", "December",
            "English", "French", "German", "Spanish", "Italian", "Portuguese", "Dutch", "Russian", "Chinese",
            "Japanese", "Korean", "Arabic", "Hindi", "Swahili", "Igbo", "Yoruba", "Hausa", "Fulani", "Latin",
            "Greek", "Hebrew", "Turkish", "Persian",
            "Nigeria", "Nigerian", "Ghana", "Ghanaian", "Kenya", "Kenyan", "Africa", "African", "Europe",
            "European", "America", "American", "British", "Canadian", "Lagos", "Abuja", "Christmas", "Easter",
        };
        for (const char* w : words) {
            std::string k(w);
            for (auto& c : k) c = (char)std::tolower((unsigned char)c);
            m[k] = std::string("=") + w;
        }
        return m;
    }();
    return t;
}

const Table& suite_table() {
    static const Table t = [] {
        Table m;
        for (const auto& n : suite_names()) {
            std::string k(n);
            for (auto& c : k) c = (char)std::tolower((unsigned char)c);
            m[k] = "=" + n;
        }
        return m;
    }();
    return t;
}

bool is_pronoun_key(const std::string& k) {
    return k == "i" || k == "im" || k == "i'm" || k == "ive" || k == "i've" || k == "i'll" || k == "i'd";
}

const Table* table_for(std::string_view lang) {
    std::string l = lower_ascii(lang);
    if (l == "en" || l.rfind("en-", 0) == 0 || l.rfind("en_", 0) == 0) return &english();
    return nullptr;
}

} // namespace

bool language_supported(std::string_view lang) { return table_for(lang) != nullptr; }

const std::vector<std::string>& suite_names() {
    static const std::vector<std::string> names = {
        "Luminiz", "Veloxiti", "Zuria",
        "iSuite", "iDraw", "iWord", "iPage", "iPaint", "iNimate", "iPhoto", "iMedia", "iAudio", "iVideo",
        "iSheet", "iSheets", "iDoc", "iUI",
    };
    return names;
}

bool is_suite_name(std::string_view word) {
    std::string k = lower_ascii(word);
    // A possessive: iDraw's / iDraw’s.
    if (k.size() > 2 && k.compare(k.size() - 2, 2, "'s") == 0) k.resize(k.size() - 2);
    else if (k.size() > 4 && k.compare(k.size() - 4, 4, "\xE2\x80\x99s") == 0) k.resize(k.size() - 4);
    return suite_table().count(k) != 0;
}

bool correct_word(std::string_view lang, std::string_view word, std::string& out) {
    CorrectionKind kind;
    return correct_word(lang, word, out, kind);
}

bool correct_word(std::string_view lang, std::string_view word, std::string& out, CorrectionKind& kind) {
    const Table* t = table_for(lang);
    if (word.empty() || word.size() > 40) return false;

    // Only plain ASCII letters / apostrophes are candidates.
    size_t upper = 0;
    for (char ch : word) {
        unsigned char c = (unsigned char)ch;
        if (c >= 0x80) return false;
        if (!std::isalpha(c) && c != '\'') return false;
        if (std::isupper(c)) ++upper;
    }
    // ALL-CAPS words of 2+ letters, or mixed-case like "iPhone", are left alone.
    const bool first_upper = std::isupper((unsigned char)word[0]) != 0;
    if (upper > 1) return false;
    if (upper == 1 && !first_upper) return false;

    // Our names in every language; then the language's typos, pronouns and proper names.
    const std::string key = lower_ascii(word);
    const Table* tables[] = {&suite_table(), t, t == &english() ? &english_proper() : nullptr};
    const Table* found_in = nullptr;
    Table::const_iterator it;
    for (const Table* tb : tables) {
        if (!tb) continue;
        it = tb->find(key);
        if (it != tb->end()) { found_in = tb; break; }
    }
    if (!found_in) return false;
    kind = found_in == &suite_table() ? CorrectionKind::SuiteName
         : found_in == &english_proper() ? CorrectionKind::ProperName
         : is_pronoun_key(key) ? CorrectionKind::Pronoun : CorrectionKind::Typo;
    std::string fix = it->second;
    if (!fix.empty() && fix[0] == '=') { fix.erase(0, 1); }
    else if (first_upper && !fix.empty()) fix[0] = (char)std::toupper((unsigned char)fix[0]);

    if (fix == word) return false;  // already correct (e.g. "I", "I'm")
    out = std::move(fix);
    return true;
}

} // namespace idoc::autocorrect
