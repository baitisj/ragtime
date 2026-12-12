#ifndef RAGTIME_TEXT_ENTRY_ECHO_H
#define RAGTIME_TEXT_ENTRY_ECHO_H

#include <set>
#include <string>

namespace ragtime
{
namespace text
{

// Whether a "text changed" notice from an entry line is only an echo, not
// the operator typing. On Windows the entry lines are rich edit controls,
// which report a change of colour or style as a change of text, and the
// hint is wxWidgets' stand-in: its words written into the line while
// nothing is typed. Taken as typing, an echo while the hint is up makes the
// hint's words the line's text, to be deleted by hand (issue #277).
//
// shown is what the control holds, typed what has been typed (wx's record,
// the hint's words never in it) and hints every hint set on the line: as a
// session starts its hint changes, and a colour can be set while the old
// one's words are still up.
inline bool isEntryEcho(const std::string& shown, const std::string& typed, const std::set<std::string>& hints)
{
    // Nothing changed: a colour or a style was set.
    if (shown == typed) return true;
    // A hint's own words, with nothing typed.
    return typed.empty() && !shown.empty() && hints.count(shown) > 0;
}

} // namespace text
} // namespace ragtime

#endif
