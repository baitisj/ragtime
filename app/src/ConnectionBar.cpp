#include "ConnectionBar.h"

#include <algorithm>

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/gauge.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/statline.h>
#include <wx/stattext.h>
#include <wx/tglbtn.h>

#include "DrawnIcon.h"
#include "Html.h"
#include "Language.h"
#include "SwrBar.h"
#include "ToggleSwitch.h"
#include "TxLamp.h"

namespace
{

wxStaticLine* divider(wxWindow* parent)
{
    return new wxStaticLine(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLI_VERTICAL);
}

} // namespace

ConnectionBar::ConnectionBar(wxWindow* parent)
    : wxPanel(parent)
{
    callsign_ = new wxStaticText(this, wxID_ANY, _("No callsign"));
    callsign_->SetFont(callsign_->GetFont().Bold());
    callsign_->SetToolTip(_("Your callsign: Settings > Station"));
    auto* group = group_ = new wxStaticText(this, wxID_ANY, _("Group D2G"));
    group->SetToolTip(_("The broadcast group Ragtime opens on data2g-host"));
    dial = new wxButton(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    dial->Hide();
    ear = new wxBitmapToggleButton(this, wxID_ANY, earIcon(wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT)),
                                   wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    ear->SetToolTip(_("The Ear: a waterfall of what the radio hears, from the sound card data2g-host records from "
                    "(View > Ear)"));
    // The tune button, between the dial and the ear: hidden until the rig says it has a
    // tuner to start (setTuner).
    tuner = new wxBitmapToggleButton(this, wxID_ANY, tunerIcon(wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT)),
                                     wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    tuner->Hide();
    Bind(wxEVT_SYS_COLOUR_CHANGED, [this](wxSysColourChangedEvent& e) {
        ear->SetBitmap(earIcon(wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT)));
        tuner->SetBitmap(tunerIcon(wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT)));
        e.Skip();
    });

    narrow = new ToggleSwitch(this, wxID_ANY, "500 Hz");
    narrow->SetToolTip(_("On: data2g-host uses only 500 Hz modes (BW500). Off: any width (BW2300)"));
    acceptSessions = new wxCheckBox(this, wxID_ANY, _("Accept sessions"));
    acceptSessions->SetToolTip(_("Whether other stations can call you (LISTEN ON or OFF)"));
    pause = new wxToggleButton(this, wxID_ANY, _("Pause sending"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    pause->SetToolTip(_("Hold new broadcasts as Queued; a burst data2g-host already has still goes"));

    // Auto ALC moves data2g-host's TX level (TXPOWER) to keep the rig's
    // ALC near 55%; the window enables it, and words its
    // tooltip, once the host takes TXPOWER and the rig reports its ALC. The
    // meter beside it shows the rig's ALC (setAlc).
    autoAlc = new wxCheckBox(this, wxID_ANY, _("Auto ALC"));
    alcMeter = new wxGauge(this, wxID_ANY, 100, wxDefaultPosition, wxSize(FromDIP(60), FromDIP(10)),
                           wxGA_HORIZONTAL | wxGA_SMOOTH);
    swrBar = new SwrBar(this);
    // The two readings, small, one beside each bar.
    wxFont small = GetFont().Smaller();
    alcReading = new wxStaticText(this, wxID_ANY, "100%", wxDefaultPosition, wxDefaultSize, wxST_NO_AUTORESIZE);
    swrReading = new wxStaticText(this, wxID_ANY, _("TRIP"), wxDefaultPosition, wxDefaultSize, wxST_NO_AUTORESIZE);
    for (wxStaticText* t : {alcReading, swrReading})
    {
        t->SetFont(small);
        t->SetMinSize(wxSize(std::max(alcReading->GetBestSize().x, swrReading->GetBestSize().x) + FromDIP(4), -1));
        t->SetLabel(wxString::FromUTF8("\xe2\x80\x94"));
    }
    autoAlc->Disable();
    setAlc(false, 0, wxString::FromUTF8("\xe2\x80\x94"),
           _("The rig's ALC while transmitting, when Ragtime opens the rig with Hamlib (Settings > Rig)."), false);
    setSwr(false, std::nullopt, wxString::FromUTF8("\xe2\x80\x94"),
           _("The rig's SWR while transmitting, when Ragtime opens the rig with Hamlib (Settings > Rig)."), false, false);
    tx = new TxLamp(this);

    left_ = new wxBoxSizer(wxHORIZONTAL);
    auto add = [this](wxSizer* to, wxWindow* w, int left) {
        to->Add(w, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(left));
    };
    add(left_, callsign_, 8);
    add(left_, group, 12);
    add(left_, dial, 12);
    add(left_, tuner, 8);
    add(left_, ear, 4);
    left_->Add(divider(this), 0, wxEXPAND | wxLEFT | wxTOP | wxBOTTOM, FromDIP(8));
    add(left_, narrow, 8);
    add(left_, acceptSessions, 14);
    add(left_, pause, 12);

    right_ = new wxBoxSizer(wxHORIZONTAL);
    add(right_, autoAlc, 8);
    // The ALC meter with the SWR bar under it, and their readings.
    auto* bars = new wxBoxSizer(wxVERTICAL);
    bars->Add(alcMeter, 0, wxEXPAND);
    bars->AddSpacer(FromDIP(3));
    bars->Add(swrBar, 0, wxEXPAND);
    auto* readings = new wxBoxSizer(wxVERTICAL);
    readings->Add(alcReading, 0);
    readings->Add(swrReading, 0);
    right_->Add(bars, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(6));
    right_->Add(readings, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(6));
    add(right_, tx, 12);
    right_->AddSpacer(FromDIP(8));

    // One row, the TX light at the right end; on a narrow window the Auto
    // ALC and TX group drops to a second row rather than off the edge.
    first_ = new wxBoxSizer(wxHORIZONTAL);
    first_->Add(left_, 0, wxEXPAND);
    first_->AddStretchSpacer();
    first_->Add(right_, 0, wxEXPAND);
    second_ = new wxBoxSizer(wxHORIZONTAL);
    auto* outer = new wxBoxSizer(wxVERTICAL);
    outer->Add(first_, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(5));
    outer->Add(second_, 0, wxEXPAND | wxBOTTOM, FromDIP(5));
    SetSizer(outer);
    Bind(wxEVT_SIZE, [this](wxSizeEvent& e) {
        arrange(e.GetSize().x);
        e.Skip();
    });

    pause->Bind(wxEVT_TOGGLEBUTTON, [this](wxCommandEvent& e) {
        lightToggle(pause);
        e.Skip();
    });
}

void ConnectionBar::arrange(int width)
{
    bool fits = left_->GetMinSize().x + right_->GetMinSize().x + FromDIP(16) <= width;
    if (fits && twoRows_)
    {
        second_->Detach(right_);
        second_->Clear();   // the spacer
        first_->Add(right_, 0, wxEXPAND);
        twoRows_ = false;
    }
    else if (!fits && !twoRows_)
    {
        first_->Detach(right_);
        second_->AddStretchSpacer();
        second_->Add(right_, 0, wxEXPAND);
        twoRows_ = true;
    }
    else
    {
        return;
    }
    GetParent()->Layout();
}

void ConnectionBar::setCallsign(const wxString& callsign)
{
    callsign_->SetLabel(callsign.empty() ? wxString(_("No callsign")) : callsign);
    Layout();
}

void ConnectionBar::setPlainKiss(bool plain)
{
    wxString label = plain ? _("KISS without extensions") : _("Group D2G");
    if (group_->GetLabel() == label) return;
    group_->SetLabel(label);
    group_->SetToolTip(plain ? _("This modem has no Data2G groups: Ragtime broadcasts KISS without extensions on its port 0, "
                               "heard only by Ragtimes on the same kind of modem")
                             : _("The broadcast group Ragtime opens on data2g-host"));
    Layout();
}

void ConnectionBar::setAlc(bool readable, int percent, const wxString& text, const wxString& tip, bool warn)
{
    for (wxWindow* w : {(wxWindow*)alcMeter, (wxWindow*)alcReading})
    {
        if (w->IsEnabled() != readable) w->Enable(readable);
        if (w->GetToolTipText() != tip) w->SetToolTip(tip);
    }
    percent = std::max(0, std::min(100, percent));
    if (alcMeter->GetValue() != percent) alcMeter->SetValue(percent);
    if (alcReading->GetLabel() != text) alcReading->SetLabel(text);
    if (warn != alcWarn_)
    {
        alcWarn_ = warn;
        alcReading->SetForegroundColour(warn ? badText() : wxNullColour);
        alcReading->Refresh();
    }
}

void ConnectionBar::setSwr(bool readable, std::optional<double> swr, const wxString& text, const wxString& tip,
                           bool warn, bool tripped)
{
    for (wxWindow* w : {(wxWindow*)swrBar, (wxWindow*)swrReading})
    {
        if (w->IsEnabled() != readable)
        {
            w->Enable(readable);
            w->Refresh();
        }
        if (w->GetToolTipText() != tip) w->SetToolTip(tip);
    }
    swrBar->setSwr(swr);
    swrBar->setTripped(tripped);
    if (swrReading->GetLabel() != text) swrReading->SetLabel(text);
    if (warn != swrWarn_)
    {
        swrWarn_ = warn;
        swrReading->SetForegroundColour(warn ? badText() : wxNullColour);
        swrReading->Refresh();
    }
}

void ConnectionBar::setEarOpen(bool open)
{
    if (ear->GetValue() != open) ear->SetValue(open);
}

void ConnectionBar::setTuner(bool shown, bool enabled, bool lit, const wxString& tip)
{
    if (tuner->GetToolTipText() != tip) tuner->SetToolTip(tip);
    if (tuner->IsEnabled() != enabled) tuner->Enable(enabled);
    if (tuner->GetValue() != lit) tuner->SetValue(lit);
    if (tuner->IsShown() == shown) return;
    tuner->Show(shown);
    Layout();
    arrange(GetSize().x);
}

void ConnectionBar::setDial(const wxString& text, const wxString& tip, bool held)
{
    if (text.empty())
    {
        if (!dial->IsShown()) return;
        dial->Hide();
        Layout();
        arrange(GetSize().x);
        return;
    }
    if (dial->GetToolTipText() != tip) dial->SetToolTip(tip);
    // A small down arrow: it drops down.
    const wxString label = text + wxString::FromUTF8("  \xe2\x96\xbe");
    if (dial->IsShown() && dial->GetLabel() == label && held_ == held) return;
    held_ = held;
    dial->SetLabel(label);
    dial->SetForegroundColour(held ? badText() : wxNullColour);
    dial->Show();
    Layout();
    arrange(GetSize().x);
    GetParent()->Layout();
}

void ConnectionBar::setNarrow(bool on)
{
    narrow->SetValue(on);
}

void ConnectionBar::setPaused(bool on)
{
    pause->SetValue(on);
    lightToggle(pause);
}

// Toggles that are on turn blue.
void ConnectionBar::lightToggle(wxToggleButton* button)
{
    if (button->GetValue())
    {
        button->SetBackgroundColour(ACCENT_BLUE);
        button->SetForegroundColour(*wxWHITE);
    }
    else
    {
        button->SetBackgroundColour(wxNullColour);
        button->SetForegroundColour(wxNullColour);
    }
    button->Refresh();
}
