// KeptRowsList, the HTML list redrawn once a second: a redraw with nothing
// changed builds no row anew (it used to lay every row out again, and the
// window with it, a fifth of a core on an idle Ragtime), and a row that
// changed is built again and shown.
#include <string>
#include <vector>

#include <wx/app.h>
#include <wx/frame.h>
#include <wx/sizer.h>
#include <wx/utils.h>

#include "Check.h"
#include "KeptRowsList.h"

class KeptRowsTestApp : public wxApp
{
public:
    bool OnInit() override { return true; }
};

wxIMPLEMENT_APP_NO_MAIN(KeptRowsTestApp);

class Rows : public KeptRowsList
{
public:
    explicit Rows(wxWindow* parent)
        : KeptRowsList(parent, wxBORDER_NONE)
    {
    }

    std::vector<std::string> rows;
    mutable size_t asked = 0;

protected:
    wxString rowHtml(size_t n) const override
    {
        asked++;
        return n < rows.size() ? wxString::FromUTF8(rows[n]) : wxString();
    }
};

// The way ChatListTest settles: events and yields, never Update(), which on
// the Mac draws there and then and has hung the test now and then.
void settle(wxWindow*)
{
    for (int i = 0; i < 20; i++)
    {
        wxTheApp->ProcessPendingEvents();
        wxYield();
        wxMilliSleep(10);
    }
}

int main(int argc, char** argv)
{
    if (!wxEntryStart(argc, argv) || !wxTheApp->CallOnInit()) return 77;
    auto* frame = new wxFrame(nullptr, wxID_ANY, "Kept rows", wxDefaultPosition, wxSize(320, 240));
    auto* list = new Rows(frame);
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(list, 1, wxEXPAND);
    frame->SetSizer(sizer);
    frame->Show();
    wxYield();

    list->rows = {"<b>W1AW</b> just now", "<b>KC2G</b> 12 s ago", "<b>G4XYZ</b> 3 min ago"};
    list->showRows(list->rows.size());
    settle(list);
    CHECK_EQ(list->GetItemCount(), (size_t)3);
    CHECK(list->asked >= 3);

    // Nothing changed: each row's HTML is made to compare, and none is
    // built again.
    list->asked = 0;
    list->showRows(list->rows.size());
    settle(list);
    CHECK_EQ(list->asked, (size_t)3);

    // One row's time moved on: that row is built again.
    list->rows[1] = "<b>KC2G</b> 13 s ago";
    list->asked = 0;
    list->showRows(list->rows.size());
    settle(list);
    CHECK(list->asked > 3);
    list->asked = 0;
    list->showRows(list->rows.size());
    settle(list);
    CHECK_EQ(list->asked, (size_t)3);

    // A new count lays the list out again.
    list->rows.push_back("<b>VK2ABC</b> 1 h ago");
    list->showRows(list->rows.size());
    settle(list);
    CHECK_EQ(list->GetItemCount(), (size_t)4);
    list->rows.clear();
    list->showRows(0);
    settle(list);
    CHECK_EQ(list->GetItemCount(), (size_t)0);

    frame->Destroy();
    wxTheApp->ProcessPendingEvents();
    wxEntryCleanup();
    return ragtime_test::finish();
}
