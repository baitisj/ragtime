#include "Language.h"

#include <wx/filename.h>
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
        {"en", "English"},
        {"fr", wxString::FromUTF8("Fran\xc3\xa7" "ais")},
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
    if (translations->AddCatalog("ragtime", wxLANGUAGE_ENGLISH_US))
    {
        translations->AddStdCatalog();
        inUse = std::string(translations->GetBestTranslation("ragtime", wxLANGUAGE_ENGLISH_US).utf8_str());
        // "fr_FR" and "fr" are both French.
        inUse = inUse.substr(0, inUse.find('_'));
    }
    ragtime::setTranslators(translateOne, translatePlural);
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
