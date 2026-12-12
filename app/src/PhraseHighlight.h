#ifndef RAGTIME_PHRASE_HIGHLIGHT_H
#define RAGTIME_PHRASE_HIGHLIGHT_H

#include <string>
#include <vector>

#include <wx/textctrl.h>

#include "ragtime/text/HamText.h"
#include "ragtime/text/Spelling.h"

// The ham phrases text table 0 codes as one symbol each ("CQ CQ", " the",
// "73", tools/ham_table/phrases.txt) get a faint green background in an entry
// line as they are typed (Glissando's COMMS entry box uses red), so the
// operator sees what rides accelerated.
//
// utf8 is the line's text as sent and spans are byte spans of it. A GtkEntry
// takes no wx text styles, so on GTK the spans go to it as Pango attributes;
// elsewhere the line needs wxTE_RICH2 (PHRASE_ENTRY_STYLE). The words in
// misspelled (Spelling::misspelled, byte spans too) get a wavy red
// underline at the same time.
void highlightPhrases(wxTextCtrl* entry, const std::string& utf8,
                      const std::vector<ragtime::text::HamText::PhraseSpan>& spans,
                      const std::vector<ragtime::text::WordSpan>& misspelled = {});

// Keeps an entry line in the theme's colours as light and dark switch. On
// Windows the line is a rich edit control, which wxWidgets 3.3 recolours
// for dark mode only while it has no colours of its own, and the
// highlighting and the hint give it some. Elsewhere this does nothing.
// Call once, after making the line.
void followThemeEntry(wxTextCtrl* entry);

// What the operator has typed in an entry line, never its hint. On Windows
// the line is a rich edit (PHRASE_ENTRY_STYLE), which has no native hint, so
// wxWidgets shows the hint by writing its words into the line while it is
// empty and without the focus, and a rich edit's GetValue() reads them back:
// Send clicked on an empty line sent the hint (issue #253). Read the entry
// lines through this, never GetValue().
wxString typedText(const wxTextCtrl* entry);

// Sets an entry line's hint; use it for the entry lines, never SetHint().
// On Windows the rich edit reports every colour or style set on it as a
// change of text, and wxWidgets' stand-in hint takes such a report, while
// its words are up, as the operator having typed them: the line filled
// with "Message to KC2G in the session", green phrases and all, to be
// deleted by hand (issue #277). So there the line's text-changed events
// that change nothing typed (text::isEntryEcho) are dropped before anyone
// sees them. Elsewhere this is SetHint().
void setEntryHint(wxTextCtrl* entry, const wxString& hint);

// The style an entry line needs for highlightPhrases(), beside its own.
#ifdef __WXMSW__
constexpr long PHRASE_ENTRY_STYLE = wxTE_RICH2;
#else
constexpr long PHRASE_ENTRY_STYLE = 0;
#endif

#endif
