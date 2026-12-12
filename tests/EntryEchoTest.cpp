// An entry line's text-changed notices that are only echoes of a colour,
// a style or the hint, never typing (text::isEntryEcho, issue #277).
#include <set>
#include <string>

#include "Check.h"
#include "ragtime/text/EntryEcho.h"

using ragtime::text::isEntryEcho;

int main()
{
    const std::string hint = "Message to KC2G in the session";
    const std::string before = "No session: nothing to type into";
    const std::set<std::string> hints = {before, hint};

    // A style or colour set on what is there already, typed or not.
    CHECK(isEntryEcho("", "", hints));
    CHECK(isEntryEcho("CQ CQ", "CQ CQ", hints));
    CHECK(isEntryEcho("", "", {}));

    // The hint greyed (or the colour put back) while it is up.
    CHECK(isEntryEcho(hint, "", hints));

    // Typing: the first letter, more letters, deleting, clearing after Send.
    CHECK(!isEntryEcho("M", "", hints));
    CHECK(!isEntryEcho("Me", "M", hints));
    CHECK(!isEntryEcho("M", "Me", hints));
    CHECK(!isEntryEcho("", "CQ CQ", hints));

    // The hint's words typed to the end are typing: something was typed
    // before the last letter.
    CHECK(!isEntryEcho(hint, hint.substr(0, hint.size() - 1), hints));

    // With no hint set, nothing is taken for one.
    CHECK(!isEntryEcho("Message", "", {}));

    // An earlier hint's words, still up as the hint changes.
    CHECK(isEntryEcho(before, "", hints));
    CHECK(!isEntryEcho(before, "", {hint}));

    return ragtime_test::finish();
}
