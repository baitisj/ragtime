#include "ragtime/speech/Lexicon.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "ragtime/protocol/Fields.h"

namespace ragtime::speech
{
namespace
{
const char* const PHONETIC[26] = {"Alfa",   "Bravo",   "Charlie", "Delta",  "Echo",  "Foxtrot", "Golf",
                                  "Hotel",  "India",   "Juliett", "Kilo",   "Lima",  "Mike",    "November",
                                  "Oscar",  "Papa",    "Quebec",  "Romeo",  "Sierra", "Tango",  "Uniform",
                                  "Victor", "Whiskey", "X-ray",   "Yankee", "Zulu"};
const char* const DIGIT_WORD[10] = {"Zero", "One", "Two", "Three", "Four", "Five", "Six", "Seven", "Eight", "Nine"};

// The abbreviations a voice would otherwise spell or mangle, by their
// upper-case form. Q codes are spelled by rule, not listed here.
const std::map<std::string, std::string>& abbreviations()
{
    static const std::map<std::string, std::string> table = {
        {"73", "seventy-three"}, {"88", "eighty-eight"},   {"AGN", "again"},       {"ANT", "antenna"},
        {"BK", "back"},          {"BTU", "back to you"},   {"CU", "see you"},      {"CUL", "see you later"},
        {"DE", "from"},          {"ES", "and"},            {"FB", "fine business"}, {"FER", "for"},
        {"GA", "good afternoon"}, {"GE", "good evening"},  {"GL", "good luck"},    {"GM", "good morning"},
        {"GN", "good night"},    {"HR", "here"},           {"HW", "how"},          {"NR", "number"},
        {"OM", "old man"},       {"OP", "operator"},       {"PSE", "please"},      {"PWR", "power"},
        {"RPT", "report"},       {"RST", "R S T"},         {"SRI", "sorry"},       {"TKS", "thanks"},
        {"TNX", "thanks"},       {"TU", "thank you"},      {"UR", "your"},         {"VY", "very"},
        {"WKD", "worked"},       {"WX", "weather"},        {"XYL", "X Y L"},       {"YL", "Y L"},
    };
    return table;
}

std::string upper(const std::string& word)
{
    std::string out = word;
    for (char& c : out) c = (char)std::toupper((unsigned char)c);
    return out;
}
std::string lower(const std::string& word)
{
    std::string out = word;
    for (char& c : out) c = (char)std::tolower((unsigned char)c);
    return out;
}
bool allLetters(const std::string& word)
{
    if (word.empty()) return false;
    for (char c : word)
        if (!std::isalpha((unsigned char)c)) return false;
    return true;
}
bool allDigits(const std::string& word)
{
    if (word.empty()) return false;
    for (char c : word)
        if (!std::isdigit((unsigned char)c)) return false;
    return true;
}

// "20m", "100w", "1st", "-12dB": a number with a unit or an ordinal, not a
// callsign, though it has letters and digits.
bool numberWithSuffix(const std::string& word)
{
    size_t i = 0;
    if (i < word.size() && (word[i] == '-' || word[i] == '+')) i++;
    size_t digits = i;
    while (i < word.size() && (std::isdigit((unsigned char)word[i]) || word[i] == '.')) i++;
    if (i == digits || i == word.size()) return false;
    static const char* const suffixes[] = {"m", "cm", "w", "kw", "hz", "khz", "mhz", "db", "wpm", "st", "nd", "rd",
                                           "th", "k", "s"};
    const std::string rest = lower(word.substr(i));
    for (const char* s : suffixes)
        if (rest == s) return true;
    return false;
}

// A Q code as typed: Q and two more letters, any case ("QTH", "qsl").
bool qCode(const std::string& word)
{
    return word.size() == 3 && allLetters(word) && std::toupper((unsigned char)word[0]) == 'Q';
}

// Splits a word into what wraps it and its core: "(@KC2G)," gives "(@",
// "KC2G" and "),".
struct Parts
{
    std::string before, core, after;
};
Parts parts(const std::string& word)
{
    auto wrapping = [](unsigned char c) { return c != 0 && std::strchr("@()[]<>{}\"',.;:!?", c) != nullptr; };
    size_t begin = 0;
    size_t end = word.size();
    while (begin < end && wrapping((unsigned char)word[begin])) begin++;
    while (end > begin && wrapping((unsigned char)word[end - 1])) end--;
    // A question mark belongs to a Q code ("QRZ?") but is said as it stands.
    return {word.substr(0, begin), word.substr(begin, end - begin), word.substr(end)};
}

std::vector<std::string> words(const std::string& text)
{
    std::vector<std::string> out;
    std::string word;
    for (char c : text)
    {
        if (std::isspace((unsigned char)c))
        {
            if (!word.empty()) out.push_back(word);
            word.clear();
        }
        else word += c;
    }
    if (!word.empty()) out.push_back(word);
    return out;
}

std::string joined(const std::vector<std::string>& parts)
{
    std::string out;
    for (const auto& p : parts)
    {
        if (p.empty()) continue;
        if (!out.empty()) out += ' ';
        out += p;
    }
    return out;
}

// One word of dictation as a letter or digit of a spelled callsign, or 0.
char spelledUnit(const std::string& word)
{
    const std::string w = lower(word);
    if (w.size() == 1 && (std::isalpha((unsigned char)w[0]) || std::isdigit((unsigned char)w[0])))
        return (char)std::toupper((unsigned char)w[0]);
    for (int i = 0; i < 26; i++)
        if (w == lower(PHONETIC[i])) return (char)('A' + i);
    if (w == "alpha") return 'A';
    if (w == "juliet") return 'J';
    if (w == "xray") return 'X';
    if (w == "whisky") return 'W';
    for (int i = 0; i < 10; i++)
        if (w == lower(DIGIT_WORD[i])) return (char)('0' + i);
    if (w == "niner") return '9';
    if (w == "oh") return '0';
    if (w == "stroke" || w == "slash") return '/';
    return 0;
}
} // namespace

std::string spell(const std::string& call, bool phonetics)
{
    std::vector<std::string> out;
    for (char c : call)
    {
        const unsigned char u = (unsigned char)std::toupper((unsigned char)c);
        if (std::isalpha(u)) out.push_back(phonetics ? PHONETIC[u - 'A'] : std::string(1, (char)u));
        else if (std::isdigit(u)) out.push_back(phonetics ? DIGIT_WORD[u - '0'] : std::string(1, (char)u));
        else if (u == '/') out.push_back("stroke");
        else if (u == '-') out.push_back("dash");
    }
    return joined(out);
}

std::string speakable(const std::string& text, const SpeakOptions& options)
{
    std::vector<std::string> out;
    for (const auto& word : words(text))
    {
        const Parts p = parts(word);
        const bool to = p.before.find('@') != std::string::npos;
        std::string before = p.before;
        before.erase(std::remove(before.begin(), before.end(), '@'), before.end());
        std::string said;
        const auto found = abbreviations().find(upper(p.core));
        if (!to && found != abbreviations().end()) said = found->second;
        else if (!to && qCode(p.core)) said = spell(p.core, false);
        else if (!numberWithSuffix(p.core) && !protocol::callsignInWord(p.core).empty() && p.core.size() >= 3)
            said = (to ? "to " : "") + spell(p.core, options.phonetics);
        else
        {
            out.push_back(word);
            continue;
        }
        out.push_back(before + said + p.after);
    }
    return joined(out);
}

std::string fromDictation(const std::string& text)
{
    // Spelled runs first: letters, digits and strokes said one at a time.
    std::vector<std::string> tokens;
    const auto heard = words(text);
    for (size_t i = 0; i < heard.size();)
    {
        // Recognisers add commas between spelled letters: "K, C, 2, G".
        const Parts p = parts(heard[i]);
        std::string run;
        size_t j = i;
        std::string after;
        bool phonetic = false;
        while (j < heard.size())
        {
            const Parts q = parts(heard[j]);
            if (j > i && !q.before.empty()) break;
            char unit = spelledUnit(q.core);
            if (unit == 0) break;
            // "a" and "I" are words too: one is a letter only with more
            // spelled after it, and a run starts with one only when the
            // spelling goes letter by letter ("A A 7 X", not "a Kilo...").
            if (q.core.size() == 1 && (unit == 'A' || unit == 'I'))
            {
                const std::string next = j + 1 < heard.size() ? parts(heard[j + 1]).core : std::string();
                if (spelledUnit(next) == 0) break;
                if (j == i && next.size() > 1 && !allDigits(next) && std::isalpha((unsigned char)spelledUnit(next))) break;
            }
            if (q.core.size() > 1 && std::isalpha((unsigned char)unit) && !allDigits(q.core)) phonetic = true;
            run += unit;
            after = q.after;
            j++;
            // Punctuation other than a comma ends the run after this unit.
            if (!q.after.empty() && q.after != ",") break;
        }
        bool letter = false, digit = false;
        for (char c : run)
        {
            letter = letter || std::isalpha((unsigned char)c);
            digit = digit || std::isdigit((unsigned char)c);
        }
        const bool call = run.size() >= 3 && letter && digit;
        const bool code = run.size() == 3 && run[0] == 'Q' && !digit;
        const bool spelled = phonetic && run.size() >= 2 && run.find('/') == std::string::npos;
        if (call || code || spelled)
        {
            tokens.push_back(p.before + run + (after == "," ? "" : after));
            i = j;
            continue;
        }
        tokens.push_back(heard[i]);
        i++;
    }
    // Then the words around them.
    std::vector<std::string> out;
    for (size_t i = 0; i < tokens.size(); i++)
    {
        const std::string w = lower(parts(tokens[i]).core);
        const Parts next = i + 1 < tokens.size() ? parts(tokens[i + 1]) : Parts{};
        if (w == "at" && parts(tokens[i]).after.empty() && next.before.empty() &&
            !protocol::callsignInWord(next.core).empty() && !numberWithSuffix(next.core))
        {
            out.push_back(parts(tokens[i]).before + "@" + upper(next.core) + next.after);
            i++;
            continue;
        }
        const Parts p = parts(tokens[i]);
        const std::string n = lower(next.core);
        if ((w == "seventy" && n == "three") || (w == "eighty" && n == "eight"))
        {
            out.push_back(p.before + (w == "seventy" ? "73" : "88") + next.after);
            i++;
            continue;
        }
        if (w == "seventy-three") { out.push_back(p.before + "73" + p.after); continue; }
        if (w == "eighty-eight") { out.push_back(p.before + "88" + p.after); continue; }
        out.push_back(tokens[i]);
    }
    return joined(out);
}
} // namespace ragtime::speech
