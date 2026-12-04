#pragma once

#include <string>
#include <vector>

#include <wx/datetime.h>
#include <wx/intl.h>
#include <wx/string.h>

#include "ragtime/Translate.h"

// The operator's language: gettext catalogs (po/) through wxTranslations,
// chosen by the system or by Settings > Station > Language. Only the
// translations change: numbers, times and the C library's locale stay as
// they were, so nothing Ragtime parses or sends reads differently.

struct LanguageChoice
{
    std::string code;     // "" for the system's, else "fr" and so on
    wxString name;        // in its own language, "Français"
};

// The choices for Settings, the system's first.
std::vector<LanguageChoice> languageChoices();

// Loads the catalogs for the language saved in Settings (the system's when
// none is): Ragtime's own and wxWidgets' (OK, Cancel, the file dialogs).
// Call once, before the first window, after the settings file is known.
void setUpLanguage();

// The language Ragtime started in, such as "fr", or "" for English.
std::string uiLanguage();

// A UTF-8 literal in the operator's language, as a wxString: the same as
// _() for one with characters past ASCII ("Session · none"), which _()
// would read in the C library's encoding.
wxString wtr(const char* msgid);

// at.Format(format) with %b, the month's short name, in the operator's
// language: strftime would give the C library's English.
wxString dateText(const wxDateTime& at, const char* format);

// "ALC, SWR and power", in the operator's language.
std::string listOf(const std::vector<std::string>& items);

// Core's, for std::string: tr("...") in UTF-8, subst() for {0}.
using ragtime::subst;
using ragtime::tr;
using ragtime::colon;
using ragtime::trn;
