#include "GlobusPanel.h"

#include <cstdint>
#include <ctime>
#include <string>

#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/tglbtn.h>

#include "GlobusToggle.h"
#include "GlobusView.h"
#include "../PathStripView.h"
#include "../Theme.h"
#include "ragtime/globus/Globe.h"
#include "ragtime/globus/Sun.h"
#include "../Language.h"

namespace
{

// The lighting follows the clock; a minute's turn of the earth is a
// quarter of a degree, so twice a minute is plenty.
constexpr int CLOCK_MILLISECONDS = 30000;

wxString utf8(const std::string& text)
{
    return wxString::FromUTF8(text.c_str());
}

} // namespace

GlobusPanel::GlobusPanel(wxWindow* parent, wxWindowID id)
    : wxPanel(parent, id)
    , clock_(this)
{
    // The pane is a surface, like the tabs' pages beside it.
    followThemeBackground(this, wxSYS_COLOUR_WINDOW);
    toggle_ = new GlobusToggle(this);
    time_ = new wxStaticText(this, wxID_ANY, "");
    time_->SetToolTip(_("The time the globe is lit for, in UTC and your local time"));
    view_ = new GlobusView(this);
    caption_ = new wxStaticText(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize,
                                wxALIGN_CENTRE_HORIZONTAL | wxST_NO_AUTORESIZE);
    caption_->SetFont(caption_->GetFont().Bold());
    details_ = new wxStaticText(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize,
                                wxALIGN_CENTRE_HORIZONTAL | wxST_NO_AUTORESIZE);
    strip_ = new PathStripView(this, 8);
    strip_->Hide();

    auto* header = new wxBoxSizer(wxHORIZONTAL);
    header->Add(toggle_, 0, wxALIGN_CENTER_VERTICAL);
    header->AddStretchSpacer();
    header->Add(time_, 0, wxALIGN_CENTER_VERTICAL);

    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(header, 0, wxEXPAND | wxALL, 6);
    // The globe fills the pane, the captions at its foot (Jeff,
    // 2026-11-02): a path framed in it uses the pane's height too.
    sizer->Add(view_, 1, wxEXPAND | wxLEFT | wxRIGHT, 6);
    sizer->Add(caption_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);
    sizer->Add(details_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);
    sizer->Add(strip_, 0, wxALIGN_CENTER_HORIZONTAL | wxLEFT | wxRIGHT | wxBOTTOM, 6);
    SetSizer(sizer);

    Bind(wxEVT_TIMER, [this](wxTimerEvent&) { updateTime(); });
    // A long caption ("VK2RT · QF56oc (last contact) · 12,477 km · 241°")
    // wraps in a narrow pane rather than running off its edge.
    Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
        event.Skip();
        if (GetClientSize().x != captionWidth_) CallAfter([this] { wrapCaption(); });
    });
    clock_.Start(CLOCK_MILLISECONDS);
    updateTime();
    updateCaption();
}

void GlobusPanel::setHome(const std::string& locator)
{
    home_ = locator;
    view_->setLocators(home_, locator_, current_, blink_);
    updateCaption();
}

void GlobusPanel::setStation(const std::string& callsign, const std::string& locator, bool current,
                             const std::string& details, bool blink)
{
    // Called once a second while a station is picked: only what changed
    // is set, as a label set anew has GTK lay the window out again.
    if (details != detailsText_)
    {
        detailsText_ = details;
        details_->SetLabel(utf8(details));
        // Fixed size (it doesn't resize itself on every new label), but as
        // tall as its lines.
        int lines = 1;
        for (char c : details) lines += c == '\n' ? 1 : 0;
        int height = details.empty() ? 0 : lines * details_->GetCharHeight();
        if (details_->GetMinSize().y != height)
        {
            details_->SetMinSize(wxSize(-1, height));
            Layout();
        }
    }
    if (callsign == callsign_ && locator == locator_ && current == current_ && blink == blink_) return;
    callsign_ = callsign;
    locator_ = locator;
    current_ = current;
    blink_ = blink;
    view_->setLocators(home_, locator_, current_, blink_);
    updateCaption();
}

void GlobusPanel::setPathStrip(const ragtime::radio::PathStrip* strip, uint64_t nowMs)
{
    stripWanted_ = strip != nullptr;
    if (strip != nullptr) strip_->setStrip(*strip, nowMs);
    bool show = stripWanted_ && view_->IsShown();
    if (strip_->IsShown() != show)
    {
        strip_->Show(show);
        Layout();
    }
}

void GlobusPanel::setStations(const std::vector<GlobusView::Dot>& stations)
{
    view_->setStations(stations);
}

void GlobusPanel::showGlobe(bool show)
{
    toggle_->setOn(show);
    time_->Show(show);
    view_->Show(show);
    caption_->Show(show);
    details_->Show(show);
    strip_->Show(show && stripWanted_);
    Layout();
}

bool GlobusPanel::globeShown() const
{
    return view_->IsShown();
}

void GlobusPanel::updateTime()
{
    std::time_t now = std::time(nullptr);
    const std::tm* localNow = std::localtime(&now);
    std::tm local = localNow ? *localNow : std::tm{};
    const std::tm* utcNow = std::gmtime(&now);
    std::tm utc = utcNow ? *utcNow : std::tm{};
    char zone[64] = "";
    if (localNow) std::strftime(zone, sizeof zone, "%Z", &local);
    int offset = localNow && utcNow ? ragtime::globus::utcOffsetSeconds(local, utc) : 0;
    time_->SetLabel(utf8(ragtime::globus::lightingTime((std::int64_t)now, offset, zone)));
    view_->setTime((std::int64_t)now);
    Layout();
}

void GlobusPanel::wrapCaption()
{
    int width = GetClientSize().x;
    if (width == captionWidth_) return;
    captionWidth_ = width;
    caption_->SetLabel(utf8(captionText_));
    if (width > 12) caption_->Wrap(width - 12);
    int lines = 1;
    for (wxUniChar c : caption_->GetLabel()) lines += c == '\n' ? 1 : 0;
    int height = lines * caption_->GetCharHeight();
    if (caption_->GetMinSize().y != height)
    {
        caption_->SetMinSize(wxSize(-1, height));
        Layout();
    }
}

void GlobusPanel::updateCaption()
{
    std::string text = ragtime::globus::caption(home_, callsign_, locator_, current_);
    if (ragtime::globus::tidyLocator(home_).empty() && callsign_.empty())
    {
        text = tr("Set your locator to see the paths");
    }
    captionText_ = text;
    captionWidth_ = -1;
    wrapCaption();
    caption_->SetForegroundColour(current_ || callsign_.empty() ? wxNullColour
                                                                 : wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
    Layout();
}
