#include "Language.h"

#include <clocale>
#include <string>
#include <vector>

#include <wx/filename.h>
#include <wx/utils.h>
#include <wx/intl.h>
#include <wx/stdpaths.h>
#include <wx/translation.h>

#include "Prefs.h"
#include "ragtime/Translate.h"

namespace
{

std::string inUse;

std::string translateOne(const char* msgid)
{
    wxString s = wxGetTranslation(wxString::FromUTF8(msgid));
    return std::string(s.utf8_str());
}

std::string translatePlural(const char* singular, const char* plural, unsigned long n)
{
    wxString s = wxGetTranslation(wxString::FromUTF8(singular), wxString::FromUTF8(plural), (unsigned)n);
    return std::string(s.utf8_str());
}

} // namespace

std::vector<LanguageChoice> languageChoices()
{
    return {
        {"", _("The system's")},
        {"de", "Deutsch"},
        {"en", "English"},
        {"es", wxString::FromUTF8("Espa\xc3\xb1ol")},
        {"fr", wxString::FromUTF8("Fran\xc3\xa7" "ais")},
        {"ru", wxString::FromUTF8("\xd0\xa0\xd1\x83\xd1\x81\xd1\x81\xd0\xba\xd0\xb8\xd0\xb9")},
    };
}

void setUpLanguage()
{
    // Where the catalogs are: beside the program in locale/ (the build tree
    // and the Windows zip), or in share/locale above its bin/ (the AppImage
    // and an installed copy). On the Mac, wx looks in the bundle's
    // Resources/<lang>.lproj by itself.
    wxFileName exe(wxStandardPaths::Get().GetExecutablePath());
    wxFileTranslationsLoader::AddCatalogLookupPathPrefix(exe.GetPath() + wxFILE_SEP_PATH + "locale");
    wxFileName share(exe.GetPath(), "");
    share.RemoveLastDir();
    share.AppendDir("share");
    share.AppendDir("locale");
    wxFileTranslationsLoader::AddCatalogLookupPathPrefix(share.GetPath());

    auto* translations = new wxTranslations();
    wxTranslations::Set(translations);
    std::string saved = loadString(keys::LANGUAGE, "");
    if (saved.empty())
        translations->SetLanguage(wxLANGUAGE_DEFAULT);
    else
        translations->SetLanguage(wxString::FromUTF8(saved));
    // Written in English, so an English operator loads no catalog at all.
    // wx searches the catalog added last first: Ragtime's goes after
    // wxWidgets' own, so its words win where both have one ("Search").
    const wxString best = translations->GetBestTranslation("ragtime", wxLANGUAGE_ENGLISH_US);
    if (!best.empty())
    {
        translations->AddStdCatalog();
        translations->AddCatalog("ragtime", wxLANGUAGE_ENGLISH_US);
        inUse = std::string(best.utf8_str());
        // "fr_FR" and "fr" are both French.
        inUse = inUse.substr(0, inUse.find('_'));
    }
    ragtime::setTranslators(translateOne, translatePlural);
#ifdef __WXGTK__
    // GTK words its own buttons and dialogs (OK, Cancel, the file
    // chooser) from its catalog, by LC_MESSAGES alone: numbers and times
    // stay in the C locale. LANGUAGE picks the language over the system's.
    if (!saved.empty()) wxSetEnv("LANGUAGE", wxString::FromUTF8(saved));
    const char* messages = std::setlocale(LC_MESSAGES, "");
    const std::string now = messages != nullptr ? messages : "C";
    if (!saved.empty() && (now == "C" || now == "POSIX" || now.rfind("C.", 0) == 0))
    {
        // gettext ignores LANGUAGE in the C locale: try the language's own.
        if (const wxLanguageInfo* info = wxLocale::FindLanguageInfo(wxString::FromUTF8(saved)))
        {
            // "fr" alone is no locale name; "fr_FR" is.
            const std::string name(info->CanonicalName.utf8_str());
            std::vector<std::string> tries = {name + ".UTF-8"};
            if (name.find('_') == std::string::npos)
                tries.push_back(name + "_" + std::string(wxString::FromUTF8(name).Upper().utf8_str()) + ".UTF-8");
            bool set = false;
            for (const std::string& own : tries)
                if (!set && std::setlocale(LC_MESSAGES, own.c_str()) != nullptr) set = true;
            if (!set) std::setlocale(LC_MESSAGES, now.c_str());
        }
    }
#endif
}

std::string uiLanguage()
{
    return inUse;
}

std::string listOf(const std::vector<std::string>& items)
{
    std::string out;
    for (size_t i = 0; i < items.size(); i++)
    {
        if (i == 0)
            out = items[i];
        else if (i + 1 == items.size())
            out = ragtime::subst(ragtime::tr("{0} and {1}"), {out, items[i]});
        else
            out += ", " + items[i];
    }
    return out;
}

wxString wtr(const char* msgid)
{
    return wxGetTranslation(wxString::FromUTF8(msgid));
}

wxString dateText(const wxDateTime& at, const char* format)
{
    wxString f = wxString::FromUTF8(format);
    f.Replace("%b", wxString::FromUTF8(ragtime::shortMonth((unsigned)at.GetMonth() + 1)));
    return at.Format(f);
}
