#ifndef RAGTIME_TRANSLATE_H
#define RAGTIME_TRANSLATE_H

#include <initializer_list>
#include <string>

namespace ragtime
{

// Words for the operator in their own language. Core has no wxWidgets, so
// the app hands in its translator (gettext's catalogs through wx, see
// app/src/Language.cpp) and core asks it here. With none, as in the tests,
// every string is the English it was written in.
//
// Only what the operator reads goes through tr(): the notes, statuses and
// endings shown in the window. What goes on the air, into the logs Ragtime
// reads back, the flight recorder or a plugin's JSON stays English.
//
// xgettext finds the strings by these names (po/CMakeLists.txt), so call
// them with a literal: tr("Heard {0}'s roll call"), not tr(someVariable).

using Translator = std::string (*)(const char* msgid);
using PluralTranslator = std::string (*)(const char* singular, const char* plural, unsigned long n);

void setTranslators(Translator one, PluralTranslator plural);

// msgid in the operator's language, as UTF-8.
std::string tr(const char* msgid);

// The singular or plural form for n, in the operator's language (some
// languages have more than two; the catalog knows which to pick).
std::string trn(const char* singular, const char* plural, unsigned long n);

// Puts args into pattern in place of {0}, {1}, ...: a translation may move
// them about, as French often does. "{{" is a brace of its own.
std::string subst(const std::string& pattern, std::initializer_list<std::string> args);

// ": " between a label and what it says, as the language spaces it
// (French puts a space before the colon).
std::string colon();

// A month's short name, 1 for January: "Dec" in English.
std::string shortMonth(unsigned month);

// Marks a literal for xgettext without translating it here, for a table of
// strings translated where they are shown: tr(table[i]).
#define RT_N_(s) s

} // namespace ragtime

#endif
