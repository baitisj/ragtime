#include "Language.h"
#include "Spelling.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include <wx/ffile.h>
#include <wx/filename.h>
#include <wx/frame.h>
#include <wx/intl.h>
#include <wx/utils.h>

#include "PhraseHighlight.h"
#include "Prefs.h"

namespace
{

enum
{
    ID_SPELL_CHECK = wxID_HIGHEST + 900,
    ID_SPELL_AUTO,
    ID_SPELL_WORDS,
    ID_SPELL_LANGUAGE,     // and MOST_LANGUAGES after it
    ID_SPELL_LANGUAGE_LAST = ID_SPELL_LANGUAGE + 39,
    ID_WORD_GUESS,         // and MOST_GUESSES after it
    ID_WORD_GUESS_LAST = ID_WORD_GUESS + 7,
    ID_WORD_NONE,
    ID_WORD_ADD,
    ID_WORD_IGNORE,
};

constexpr size_t MOST_LANGUAGES = ID_SPELL_LANGUAGE_LAST - ID_SPELL_LANGUAGE + 1;
constexpr size_t MOST_GUESSES = 6;

wxString utf8(const std::string& s)
{
    return wxString::FromUTF8(s.data(), s.size());
}

std::string toUtf8(const wxString& s)
{
    return std::string(s.utf8_str());
}

// The languages to try, best first: the one picked, else the system's,
// its language alone, then English.
[[maybe_unused]] std::vector<std::string> wantedLanguages(const std::string& chosen)
{
    std::vector<std::string> out;
    if (!chosen.empty()) out.push_back(chosen);
    const int system = wxLocale::GetSystemLanguage();
    if (system != wxLANGUAGE_UNKNOWN && system != wxLANGUAGE_DEFAULT)
    {
        std::string tag = toUtf8(wxLocale::GetLanguageCanonicalName(system));
        if (!tag.empty())
        {
            out.push_back(tag);
            out.push_back(tag.substr(0, tag.find_first_of("_-")));
        }
    }
    out.push_back("en_US");
    out.push_back("en");
    return out;
}

// A wx position (characters) as a byte offset into the line's UTF-8.
size_t byteAt(const wxString& value, long position)
{
    if (position <= 0) return 0;
    return toUtf8(value.Left((size_t)position)).size();
}

// A byte offset into the line's UTF-8 as a wx position.
long positionAt(const std::string& text, size_t byte)
{
    return (long)wxString::FromUTF8(text.data(), std::min(byte, text.size())).length();
}

} // namespace

Spelling& Spelling::get()
{
    static Spelling spelling;
    return spelling;
}

void Spelling::start()
{
    if (started_) return;
    started_ = true;
    enabled_ = loadBool(keys::SPELLING, true);
    chosen_ = loadString(keys::SPELLING_LANGUAGE, "");
    open();
    reloadOwnWords();
}

void Spelling::open()
{
#if defined(__WXOSX__)
    backend_.reset();
#else
    backend_ = openSpellBackend(wantedLanguages(chosen_));
#endif
    SpellBackend* b = backend_.get();
    if (b != nullptr)
        check_.setDictionary([b](const std::string& word) { return b->known(word); });
    else
        check_.setDictionary(nullptr);
}

bool Spelling::available() const
{
#if defined(__WXOSX__)
    return true;
#else
    return backend_ != nullptr;
#endif
}

std::string Spelling::languageInUse() const
{
    return backend_ ? backend_->language() : std::string();
}

void Spelling::setEnabled(bool on)
{
    if (on == enabled_) return;
    enabled_ = on;
    saveBool(keys::SPELLING, on);
    changed();
}

void Spelling::setLanguage(const std::string& tag)
{
    if (tag == chosen_) return;
    chosen_ = tag;
    saveString(keys::SPELLING_LANGUAGE, tag);
    open();
    changed();
}

const std::vector<std::string>& Spelling::languages()
{
    if (!languagesRead_)
    {
#if !defined(__WXOSX__)
        languages_ = spellLanguages();
#endif
        if (languages_.size() > MOST_LANGUAGES) languages_.resize(MOST_LANGUAGES);
        languagesRead_ = true;
    }
    return languages_;
}

std::vector<ragtime::text::WordSpan> Spelling::misspelled(const std::string& utf8Text, bool typing)
{
    if (!enabled_ || !backend_) return {};
    return check_.misspelled(utf8Text, typing);
}

std::string Spelling::ownWordsPath() const
{
    return spellingWordsPath();
}

void Spelling::reloadOwnWords()
{
    wxFileName file(utf8(ownWordsPath()));
    long time = file.FileExists() ? (long)file.GetModificationTime().GetTicks() : 0;
    if (time == wordsTime_) return;
    wordsTime_ = time;
    std::vector<std::string> words;
    wxFFile in;
    if (time != 0 && in.Open(file.GetFullPath(), "rb"))
    {
        wxString text;
        if (in.ReadAll(&text, wxConvUTF8)) words = ragtime::text::parseWordList(toUtf8(text));
    }
    check_.setOwnWords(words);
    changed();
}

std::string Spelling::wordsFile()
{
    wxFileName file(utf8(ownWordsPath()));
    if (!file.FileExists())
    {
        wxFileName::Mkdir(file.GetPath(), wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);
        wxFFile out;
        if (out.Open(file.GetFullPath(), "wb"))
            out.Write(wxString(_("# Words Ragtime's spell checker takes as they are, one a line, whatever the case.\n"
                               "# Right-click a word in an entry line and pick Add to my words, or edit this file.\n")),
                      wxConvUTF8);
    }
    return toUtf8(file.GetFullPath());
}

void Spelling::addOwnWord(const std::string& word)
{
    wxFFile out;
    if (out.Open(utf8(wordsFile()), "ab"))
    {
        out.Write(utf8(word + "\n"), wxConvUTF8);
        out.Close();
    }
    // Read back whole (a second add in the same second has the same time).
    wordsTime_ = -1;
    reloadOwnWords();
}

void Spelling::ignore(const std::string& word)
{
    check_.ignore(word);
    changed();
}

void Spelling::onChange(wxWindow* owner, std::function<void()> fn)
{
    listeners_.push_back({owner, std::move(fn)});
    owner->Bind(wxEVT_DESTROY, [this, owner](wxWindowDestroyEvent& e) {
        if (e.GetEventObject() == owner)
            listeners_.erase(std::remove_if(listeners_.begin(), listeners_.end(),
                                            [owner](const Listener& l) { return l.owner == owner; }),
                             listeners_.end());
        e.Skip();
    });
}

void Spelling::changed()
{
    // A listener may add another; go by index.
    for (size_t i = 0; i < listeners_.size(); ++i)
        if (listeners_[i].fn) listeners_[i].fn();
}

void Spelling::addMenu(wxFrame* frame, wxMenu* settings)
{
    start();
    auto* menu = new wxMenu;
#if defined(__WXOSX__)
    menu->AppendCheckItem(ID_SPELL_CHECK, _("&Check spelling as I type"),
                          _("The Mac's own spell checking in the entry lines"));
#else
    const auto& langs = languages();
    if (available())
        menu->AppendCheckItem(ID_SPELL_CHECK, _("&Check spelling as I type"),
                              _("Underlines misspelled words in the entry lines; right-click one for the "
                              "dictionary's guesses. Callsigns, squares, numbers, Q-codes and ham words are "
                              "left alone."));
    else
        menu->AppendCheckItem(ID_SPELL_CHECK, _("&Check spelling (no dictionary found)"),
#if defined(__WXMSW__)
                              _("Windows 8 or later checks spelling; add a language's spelling in Windows Settings, "
                                "Time & language")
#else
                              _("Install Enchant or Hunspell and a dictionary (on Ubuntu, hunspell-en-us), "
                                "then start Ragtime again")
#endif
        );
    if (!langs.empty())
    {
        menu->AppendSeparator();
        menu->AppendRadioItem(ID_SPELL_AUTO, _("The system's &language"), _("The dictionary for your desktop's language"));
        for (size_t i = 0; i < langs.size(); ++i)
            menu->AppendRadioItem(ID_SPELL_LANGUAGE + (int)i, utf8(langs[i]));
    }
    menu->AppendSeparator();
    menu->Append(ID_SPELL_WORDS, _("Edit &my words..."),
                 _("Opens the list of words taken as they are (Add to my words), one a line, in your text editor"));
#endif
    settings->AppendSubMenu(menu, _("Spe&lling"));

    frame->Bind(wxEVT_MENU, [this](wxCommandEvent& e) { setEnabled(e.IsChecked()); }, ID_SPELL_CHECK);
    frame->Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& e) {
        e.Enable(available());
        e.Check(available() && enabled_);
    }, ID_SPELL_CHECK);
#if !defined(__WXOSX__)
    frame->Bind(wxEVT_MENU, [this](wxCommandEvent&) { setLanguage(""); }, ID_SPELL_AUTO);
    frame->Bind(wxEVT_MENU, [this](wxCommandEvent& e) {
        size_t i = (size_t)(e.GetId() - ID_SPELL_LANGUAGE);
        if (i < languages_.size()) setLanguage(languages_[i]);
    }, ID_SPELL_LANGUAGE, ID_SPELL_LANGUAGE_LAST);
    frame->Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& e) {
        e.Enable(enabled_);
        const bool picked = std::find(languages_.begin(), languages_.end(), chosen_) != languages_.end();
        if (e.GetId() == ID_SPELL_AUTO)
        {
            e.Check(!picked);
            e.SetText(picked || languageInUse().empty() ? wxString(_("The system's &language"))
                                                        : wxString::Format(_("The system's &language (%s)"), utf8(languageInUse())));
            return;
        }
        size_t i = (size_t)(e.GetId() - ID_SPELL_LANGUAGE);
        e.Check(picked && i < languages_.size() && languages_[i] == chosen_);
    }, ID_SPELL_AUTO, ID_SPELL_LANGUAGE_LAST);
    frame->Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        wxLaunchDefaultApplication(utf8(wordsFile()));
    }, ID_SPELL_WORDS);
    frame->Bind(wxEVT_ACTIVATE, [this](wxActivateEvent& e) {
        if (e.GetActive()) reloadOwnWords();
        e.Skip();
    });
#endif
}

void Spelling::attach(wxTextCtrl* entry, std::function<void()> remark)
{
    start();
#if defined(__WXOSX__)
    auto apply = [this, entry]() {
#if wxUSE_SPELLCHECK
        entry->EnableProofCheck(enabled_ ? wxTextProofOptions::Default() : wxTextProofOptions::Disable());
#else
        (void)this;
        (void)entry;
#endif
    };
    apply();
    onChange(entry, apply);
    (void)remark;
#else
    onChange(entry, remark);
    entry->Bind(wxEVT_CONTEXT_MENU, [this, entry](wxContextMenuEvent& e) {
        if (!showWordMenu(entry, e.GetPosition())) e.Skip();
    });
    // The last word is checked once the caret leaves it.
    entry->Bind(wxEVT_KILL_FOCUS, [entry, remark](wxFocusEvent& e) {
        if (remark) entry->CallAfter(remark);
        e.Skip();
    });
#endif
}

bool Spelling::showWordMenu(wxTextCtrl* entry, wxPoint where)
{
    if (!enabled_ || !backend_ || !entry->IsEditable()) return false;
    long position = entry->GetInsertionPoint();
    wxPoint at = where == wxDefaultPosition ? wxDefaultPosition : entry->ScreenToClient(where);
    if (at != wxDefaultPosition && entry->HitTest(at, &position) == wxTE_HT_UNKNOWN) return false;
    const wxString value = typedText(entry);
    const std::string text = toUtf8(value);
    ragtime::text::WordSpan w = check_.flaggedAt(text, byteAt(value, position));
    if (w.length == 0) return false;
    const std::string word = text.substr(w.start, w.length);
    const std::vector<std::string> guesses = backend_->suggest(word, MOST_GUESSES);

    wxMenu menu;
    for (size_t i = 0; i < guesses.size(); ++i) menu.Append(ID_WORD_GUESS + (int)i, utf8(guesses[i]));
    if (guesses.empty()) menu.Append(ID_WORD_NONE, _("(no guesses)"))->Enable(false);
    menu.AppendSeparator();
    const wxString quoted = wxString(L"\u201c") + utf8(word) + wxString(L"\u201d");
    menu.Append(ID_WORD_ADD, wxString::Format(_("&Add %s to my words"), quoted));
    menu.Append(ID_WORD_IGNORE, wxString::Format(_("&Ignore %s until Ragtime closes"), quoted));
    menu.AppendSeparator();
    menu.Append(wxID_CUT)->Enable(entry->CanCut());
    menu.Append(wxID_COPY)->Enable(entry->CanCopy());
    menu.Append(wxID_PASTE)->Enable(entry->CanPaste());
    menu.Append(wxID_SELECTALL);

    const int id = entry->GetPopupMenuSelectionFromUser(menu, at);
    if (id >= ID_WORD_GUESS && id < ID_WORD_GUESS + (int)guesses.size())
    {
        const wxString guess = utf8(guesses[(size_t)(id - ID_WORD_GUESS)]);
        const long from = positionAt(text, w.start);
        const long to = positionAt(text, w.start + w.length);
        entry->Replace(from, to, guess);
        entry->SetInsertionPoint(from + (long)guess.length());
    }
    else if (id == ID_WORD_ADD)
        addOwnWord(word);
    else if (id == ID_WORD_IGNORE)
        ignore(word);
    else if (id == wxID_CUT)
        entry->Cut();
    else if (id == wxID_COPY)
        entry->Copy();
    else if (id == wxID_PASTE)
        entry->Paste();
    else if (id == wxID_SELECTALL)
        entry->SelectAll();
    return true;
}

bool typingAtEnd(const wxTextCtrl* entry)
{
    return entry->HasFocus() && entry->GetInsertionPoint() == entry->GetLastPosition();
}
