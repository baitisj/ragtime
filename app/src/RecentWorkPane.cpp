#include "Language.h"
#include "RecentWorkPane.h"

#include <string>
#include <utility>

#include <wx/choice.h>
#include <wx/font.h>
#include <wx/htmllbox.h>
#include <wx/settings.h>
#include <wx/simplebook.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

#include "DrawnIcon.h"
#include "Html.h"
#include "KeptRowsList.h"
#include "Theme.h"
#include "ragtime/broadcast/Stations.h"
#include "ragtime/gearbox/Gearbox.h"

using namespace ragtime::radio;

namespace
{

constexpr int BELL_DIP = 12;

// The choice's items, in WorkOrder's order.
constexpr WorkOrder ORDERS[] = {WorkOrder::LikelyNow, WorkOrder::MostWorked, WorkOrder::Latest};

enum Page
{
    PAGE_LIST,
    PAGE_EMPTY,
};

wxString utf8(const std::string& text)
{
    return wxString::FromUTF8(text);
}

} // namespace

//-------------------------------------------------------------------------
// The rows: two lines a station, as in the narrow station list: the call
// with its SNR and band, and under it why it is here and when it was heard.
//-------------------------------------------------------------------------

class RecentWorkList : public KeptRowsList
{
public:
    RecentWorkList(wxWindow* parent, RecentWorkPane* owner)
        : KeptRowsList(parent, wxBORDER_NONE)
        , owner_(owner)
    {
        // Cocoa can focus this page as soon as it is added to the book,
        // before any size event. Initialize wx's visible-row range even
        // though the list is empty, before focus asks it to repaint.
        SetItemCount(0);
        SetMargins(FromDIP(4), FromDIP(3));
    }

protected:
    wxString rowHtml(size_t n) const override
    {
        const WorkRow* r = owner_->rowAt(n);
        if (r == nullptr) return wxString();
        bool picked = IsSelected(n);
        wxString grey = picked ? wxString() : " color=\"" + htmlColour(secondaryText()) + "\"";
        wxString green = picked ? wxString() : " color=\"" + htmlColour(goodText()) + "\"";
        wxString bell = owner_->belled_ && owner_->belled_(r->call)
                            ? "&nbsp;" + bellHtml(this, BELL_DIP, picked ? wxSystemSettings::GetColour(
                                                                               wxSYS_COLOUR_HIGHLIGHTTEXT)
                                                                         : accentText())
                            : wxString();
        // On now, or when it was last heard (or worked, if never heard).
        std::string ago = r->onNow             ? std::string(tr("on now"))
                          : r->lastHeardMs != 0 ? ragtime::broadcast::heardAgo(r->lastHeardMs, owner_->nowMs_)
                                                : subst(tr("worked {0}"), {ragtime::broadcast::heardAgo(r->lastWorkedMs, owner_->nowMs_)});
        // The call's line: its last burst's SNR and the band it was last
        // on, as in the station list. The line under it: why it is listed,
        // and on the right when it was heard, "on now" ending with its dot.
        // The reason leaves out a band the call's line shows. A narrow pane
        // drops the band before the SNR, and the time's words before the
        // reason ("on now" keeps its dot).
        std::string snr = r->snrDb ? ragtime::gearbox::formatDb(*r->snrDb) : std::string();
        std::string band = r->lastBand;
        int room = GetClientSize().x - FromDIP(2 * 4 + 16);
        wxFont bold = GetFont().Bold();
        int call = 0, high = 0;
        GetTextExtent(utf8(r->call), &call, &high, nullptr, nullptr, &bold);
        call += bell.empty() ? 0 : FromDIP(BELL_DIP + 4);
        if (!band.empty() && call + GetTextExtent(utf8(snr + "  " + band + "  ")).x > room) band.clear();
        std::string why = workLine(*r, band);
        const std::string dot = r->onNow ? " \xe2\x97\x8f" : "";
        if (GetTextExtent(utf8(why + "  " + ago + dot)).x > room) ago.clear();

        wxString level;
        if (!snr.empty()) level = "<font" + grey + ">" + htmlEscape(snr) + "</font>";
        if (!band.empty())
            level += (level.empty() ? "" : "&nbsp;&nbsp;") + wxString("<font") + grey + ">" + htmlEscape(band) + "</font>";
        wxString when;
        if (r->onNow)
            when = "<font" + green + ">" + (ago.empty() ? wxString() : htmlEscape(ago) + " ") + utf8("\xe2\x97\x8f") + "</font>";
        else if (!ago.empty())
            when = "<font" + grey + ">" + htmlEscape(ago) + "</font>";
        wxString html;
        // A table a line, so the lines' columns don't share widths.
        const wxString line = "<table width=\"100%\" cellspacing=\"0\" cellpadding=\"1\"><tr><td nowrap>";
        html << line << "<b>" << htmlEscape(r->call) << "</b>" << bell << "</td>"
             << "<td nowrap align=\"right\">" << level << "</td></tr></table>"
             << line << "<font" << grey << ">" << htmlEscape(why) << "</font></td>"
             << "<td nowrap align=\"right\">" << when << "</td></tr></table>";
        return html;
    }

private:
    RecentWorkPane* owner_;
};

//-------------------------------------------------------------------------
// The pane
//-------------------------------------------------------------------------

RecentWorkPane::RecentWorkPane(wxWindow* parent)
    : wxPanel(parent)
{
    followThemeBackground(this, wxSYS_COLOUR_LISTBOX);

    auto* title = new wxStaticText(this, wxID_ANY, _("Recent work"));
    title->SetFont(title->GetFont().Bold());
    followThemeText(title, []() { return wxSystemSettings::GetColour(wxSYS_COLOUR_LISTBOXTEXT); });
    wxString why = _("Stations you work often, likely ones first: the friends to look for at this hour, "
                   "from the path log's last two weeks.");
    title->SetToolTip(why);

    orderChoice_ = new wxChoice(this, wxID_ANY);
    for (WorkOrder o : ORDERS) orderChoice_->Append(wxGetTranslation(workOrderLabel(o)));
    orderChoice_->SetSelection(0);
    orderChoice_->SetToolTip(utf8(tr("Likely now: (1 + days worked) \xc3\x97 (1 + days heard at this hour, on this band).\n"
                                  "Most worked: the most days with a session or a message.\n"
                                  "Latest: heard or worked most lately.")));

    auto* header = new wxBoxSizer(wxHORIZONTAL);
    header->Add(title, 1, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(6));
    header->Add(orderChoice_, 0, wxALIGN_CENTER_VERTICAL | wxALL, FromDIP(3));

    book_ = new wxSimplebook(this);
    list_ = new RecentWorkList(book_, this);
    followThemeBackground(list_, wxSYS_COLOUR_LISTBOX);
    scrollbarBeside(list_);
    auto* empty = new wxPanel(book_);
    followThemeBackground(empty, wxSYS_COLOUR_LISTBOX);
    auto* hint = new wxStaticText(empty, wxID_ANY,
                                  _("Nobody yet. The stations you hear and work gather here, the ones likely "
                                  "around at this hour first."),
                                  wxDefaultPosition, wxDefaultSize, wxALIGN_CENTRE_HORIZONTAL);
    followThemeText(hint, secondaryText);
    hint->Wrap(FromDIP(200));
    auto* emptySizer = new wxBoxSizer(wxVERTICAL);
    emptySizer->Add(hint, 0, wxEXPAND | wxALL, 12);
    empty->SetSizer(emptySizer);
    book_->AddPage(list_, "list");
    book_->AddPage(empty, "empty");
    book_->ChangeSelection(PAGE_EMPTY);

    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(header, 0, wxEXPAND);
    sizer->Add(book_, 1, wxEXPAND);
    SetSizer(sizer);

    orderChoice_->Bind(wxEVT_CHOICE, [this](wxCommandEvent& e) {
        int i = e.GetSelection();
        if (i < 0 || i >= (int)(sizeof(ORDERS) / sizeof(ORDERS[0]))) return;
        order_ = ORDERS[i];
        if (onOrder_) onOrder_(order_);
    });
    // What a row drops depends on the width: lay the rows out again when it
    // changes (wxHtmlListBox keeps them).
    list_->Bind(wxEVT_SIZE, [this](wxSizeEvent& e) {
        e.Skip();
        int width = list_->GetClientSize().x;
        if (width == listWidth_) return;
        listWidth_ = width;
        list_->RefreshAll();
    });
    list_->Bind(wxEVT_LISTBOX, [this](wxCommandEvent& e) { picked(e.GetSelection()); });
    // As in the station list: the row under the mouse is what counts.
    list_->Bind(wxEVT_LEFT_DCLICK, [this](wxMouseEvent& e) {
        int row = list_->VirtualHitTest(e.GetPosition().y);
        if (row == wxNOT_FOUND) return;
        unpickClick_.cancel();
        list_->SetSelection(row);
        picked(row);
        if (onActivate_ && !selected_.empty()) onActivate_(selected_);
    });
    // A second click on the row picked lets the station go.
    unpickClick_.attach(
        list_,
        [this](wxWindow*, const wxPoint& at) {
            int row = list_->VirtualHitTest(at.y);
            const WorkRow* r = row >= 0 ? rowAt((size_t)row) : nullptr;
            return r != nullptr ? r->call : std::string();
        },
        [this] { return selected_; }, [this] { unpick(); });
    list_->Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& e) {
        if ((e.GetKeyCode() == WXK_RETURN || e.GetKeyCode() == WXK_NUMPAD_ENTER) && onActivate_ && !selected_.empty())
            onActivate_(selected_);
        else
            e.Skip();
    });
    list_->Bind(wxEVT_CONTEXT_MENU, [this](wxContextMenuEvent& e) {
        wxPoint at = list_->ScreenToClient(e.GetPosition());
        int row = e.GetPosition() == wxDefaultPosition ? list_->GetSelection() : list_->VirtualHitTest(at.y);
        if (row != wxNOT_FOUND)
        {
            list_->SetSelection(row);
            picked(row);
        }
        // The row's tooltip would sit over the menu.
        list_->UnsetToolTip();
        if (onMenu_ && !selected_.empty()) onMenu_(selected_);
    });
    list_->Bind(wxEVT_MOTION, [this](wxMouseEvent& e) {
        list_->SetToolTip(tooltip(list_->VirtualHitTest(e.GetPosition().y)));
        e.Skip();
    });
}

void RecentWorkPane::setOrder(WorkOrder order)
{
    order_ = order;
    for (size_t i = 0; i < sizeof(ORDERS) / sizeof(ORDERS[0]); i++)
    {
        if (ORDERS[i] == order) orderChoice_->SetSelection((int)i);
    }
}

void RecentWorkPane::setWork(RecentWork work, uint64_t nowMs)
{
    work_ = std::move(work);
    nowMs_ = nowMs;
    bool listed = false;
    for (const WorkRow& r : work_.rows)
    {
        if (r.call == selected_) listed = true;
    }
    if (!selected_.empty() && !listed)
    {
        selected_.clear();
        if (onSelect_) onSelect_(selected_);
    }
    updating_ = true;
    book_->ChangeSelection(work_.rows.empty() ? PAGE_EMPTY : PAGE_LIST);
    list_->showRows(work_.rows.size());
    showSelection();
    updating_ = false;
}

void RecentWorkPane::redraw()
{
    list_->showRows(work_.rows.size());
}

void RecentWorkPane::unpick()
{
    if (selected_.empty()) return;
    clearSelection();
    if (onSelect_) onSelect_(selected_);
}

void RecentWorkPane::clearSelection()
{
    selected_.clear();
    updating_ = true;
    showSelection();
    updating_ = false;
}

const WorkRow* RecentWorkPane::rowAt(size_t row) const
{
    return row < work_.rows.size() ? &work_.rows[row] : nullptr;
}

void RecentWorkPane::picked(int row)
{
    if (updating_) return;
    std::string call;
    if (const WorkRow* r = row >= 0 ? rowAt((size_t)row) : nullptr) call = r->call;
    if (call == selected_) return;
    selected_ = call;
    if (onSelect_) onSelect_(selected_);
}

void RecentWorkPane::showSelection()
{
    int row = wxNOT_FOUND;
    for (size_t i = 0; i < work_.rows.size(); i++)
    {
        if (work_.rows[i].call == selected_) row = (int)i;
    }
    if (list_->GetSelection() != row) list_->SetSelection(row);
}

wxString RecentWorkPane::tooltip(int row) const
{
    const WorkRow* r = row >= 0 ? rowAt((size_t)row) : nullptr;
    if (r == nullptr) return wxString();
    return utf8(workTip(*r, work_, nowMs_, home_));
}
