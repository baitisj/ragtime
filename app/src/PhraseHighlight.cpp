#include "PhraseHighlight.h"

#include <wx/settings.h>

#if defined(__WXGTK3__)
#include <gtk/gtk.h>
#endif

#include "Html.h"

namespace
{

// The faint green: speedy and good (Chris's suggestion, 2026-10-27; it was
// Glissando's red), as a tint of the line's own background so it reads in
// light and dark themes.
wxColour phraseColour(const wxColour& background)
{
    return blendColour(background, wxColour(0x2e, 0xa0, 0x4a), 0.22);
}

#if defined(__WXMSW__)
// While the line is empty wx shows its hint as grey text (a rich edit has no
// native hint): nothing typed, though the control holds text.
bool showingHint(wxTextCtrl* entry)
{
    return typedText(entry).empty() && entry->GetLastPosition() > 0;
}

// The theme's colours for the line, and for its text unless the hint is up.
void themeColours(wxTextCtrl* entry)
{
    const wxColour background = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW);
    const wxColour text = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT);
    if (entry->GetBackgroundColour() != background) entry->SetBackgroundColour(background);
    if (!showingHint(entry) && entry->GetForegroundColour() != text) entry->SetForegroundColour(text);
}
#endif

} // namespace

wxString typedText(const wxTextCtrl* entry)
{
#if defined(__WXMSW__)
    // wx's stand-in hint keeps the real text beside the hint's words, and
    // wxTextEntryBase::GetValue() gives it, as a plain edit's GetValue() does;
    // a rich edit's own GetValue() reads the control.
    return entry->wxTextEntryBase::GetValue();
#else
    return entry->GetValue();
#endif
}

void followThemeEntry(wxTextCtrl* entry)
{
#if !defined(__WXMSW__)
    (void)entry;
#else
    themeColours(entry);
    entry->Bind(wxEVT_SYS_COLOUR_CHANGED, [entry](wxSysColourChangedEvent& e) {
        e.Skip();
        // After wx has had its turn with the control.
        entry->CallAfter([entry]() {
            themeColours(entry);
            if (showingHint(entry)) return;
            // The phrase tints come back with the next key; until then the
            // whole line in the new colours rather than the old tints.
            wxTextAttr plain;
            plain.SetBackgroundColour(entry->GetBackgroundColour());
            plain.SetTextColour(entry->GetForegroundColour());
            entry->SetStyle(0, entry->GetLastPosition(), plain);
            entry->Refresh();
        });
    });
#endif
}

void highlightPhrases(wxTextCtrl* entry, const std::string& utf8,
                      const std::vector<ragtime::text::HamText::PhraseSpan>& spans,
                      const std::vector<ragtime::text::WordSpan>& misspelled)
{
    const wxColour red = badText();
#if defined(__WXMSW__)
    // The line's colours first, so plain text and tints are of one theme.
    themeColours(entry);
#endif
    const wxColour tint = phraseColour(wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW));
#if defined(__WXGTK3__)
    // A single-line wxTextCtrl is a GtkEntry. Pango counts in bytes of the
    // UTF-8 text, as the spans do.
    GtkEntry* gtkEntry = reinterpret_cast<GtkEntry*>(entry->GetHandle());
    if (gtkEntry == nullptr || !GTK_IS_ENTRY(gtkEntry)) return;
    PangoAttrList* list = pango_attr_list_new();
    for (const auto& span : spans)
    {
        if (span.start + span.length > utf8.size()) continue;
        PangoAttribute* attr = pango_attr_background_new((guint16)(tint.Red() * 257), (guint16)(tint.Green() * 257),
                                                         (guint16)(tint.Blue() * 257));
        attr->start_index = (guint)span.start;
        attr->end_index = (guint)(span.start + span.length);
        pango_attr_list_insert(list, attr);
    }
    for (const auto& word : misspelled)
    {
        if (word.start + word.length > utf8.size()) continue;
        PangoAttribute* wave = pango_attr_underline_new(PANGO_UNDERLINE_ERROR);
        wave->start_index = (guint)word.start;
        wave->end_index = (guint)(word.start + word.length);
        pango_attr_list_insert(list, wave);
        PangoAttribute* colour =
            pango_attr_underline_color_new((guint16)(red.Red() * 257), (guint16)(red.Green() * 257), (guint16)(red.Blue() * 257));
        colour->start_index = wave->start_index;
        colour->end_index = wave->end_index;
        pango_attr_list_insert(list, colour);
    }
    gtk_entry_set_attributes(gtkEntry, list);
    pango_attr_list_unref(list);
#else
    // Positions count the line's own characters, not bytes.
    auto position = [&utf8](size_t byte) { return (long)wxString::FromUTF8(utf8.data(), byte).length(); };
#if defined(__WXMSW__)
    // Nothing to style while the hint is up: it is the control's own text.
    if (showingHint(entry)) return;
#endif
    wxTextAttr plain;
    plain.SetBackgroundColour(entry->GetBackgroundColour());
#if defined(__WXMSW__)
    plain.SetTextColour(entry->GetForegroundColour());
#endif
    plain.SetFontUnderlined(wxTEXT_ATTR_UNDERLINE_NONE);
    entry->SetStyle(0, entry->GetLastPosition(), plain);
    wxTextAttr phrase;
    phrase.SetBackgroundColour(tint);
    for (const auto& span : spans)
    {
        if (span.start + span.length > utf8.size()) continue;
        entry->SetStyle(position(span.start), position(span.start + span.length), phrase);
    }
    wxTextAttr wrong;
    wrong.SetFontUnderlined(wxTEXT_ATTR_UNDERLINE_SPECIAL, red);
    for (const auto& word : misspelled)
    {
        if (word.start + word.length > utf8.size()) continue;
        entry->SetStyle(position(word.start), position(word.start + word.length), wrong);
    }
#endif
}
