#include "Language.h"
#include "PluginPermissionsDialog.h"

#include <string>
#include <vector>

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/msgdlg.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

#include "PluginHost.h"

namespace
{
wxString utf8(const std::string& s) { return wxString::FromUTF8(s); }

std::string nameOf(const PluginHost::Plugin& p) { return p.manifest.name.empty() ? p.manifest.id : p.manifest.name; }

// The labels, shared with summary().
wxString sendsLabel() { return _("May send on the air"); }
wxString unrestrictedLabel() { return _("Unrestrict airtime"); }
wxString sealsLabel() { return _("May seal"); }
wxString handsLabel() { return _("May raise hands"); }
wxString deskReadLabel() { return _("May read the station"); }
wxString locatorLabel() { return _("May set the reporting locator"); }
} // namespace

wxString PluginPermissionsDialog::summary(PluginHost& host, const std::string& id)
{
    PluginHost::Plugin* p = id.empty() ? nullptr : host.find(id);
    if (p == nullptr) return wxString();
    std::vector<std::string> on;
    auto add = [&on](const wxString& label) { on.push_back(std::string(label.utf8_str())); };
    if (!p->sends) add(_("Listens only"));
    if (p->sends) add(sendsLabel());
    if (p->unrestricted) add(unrestrictedLabel());
    if (p->manifest.seals && p->seals) add(sealsLabel());
    if (p->manifest.hands && p->hands) add(handsLabel());
    if (p->manifest.deskRead && p->deskRead) add(deskReadLabel());
    if (p->manifest.locator && p->locator) add(locatorLabel());
    // "May send on the air and May read the station", in the operator's language.
    return utf8(listOf(on));
}

PluginPermissionsDialog::PluginPermissionsDialog(wxWindow* parent, PluginHost& host, const std::string& id)
    : wxDialog(parent, wxID_ANY, wxString(), wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE),
      host_(host), id_(id)
{
    PluginHost::Plugin* p = host_.find(id_);
    const std::string name = p != nullptr ? nameOf(*p) : id_;
    SetTitle(utf8(subst(tr("Permissions for {0}"), {name})));

    auto* sizer = new wxBoxSizer(wxVERTICAL);
    auto* intro = new wxStaticText(
        this, wxID_ANY,
        utf8(subst(tr("What {0} may do beyond chat. A greyed line is one its plugin.json doesn't ask for."), {name})));
    intro->Wrap(FromDIP(480));
    sizer->Add(intro, 0, wxALL, 12);

    const bool usable = p != nullptr && p->state != PluginHost::State::Broken;
    const bool settable = usable && !p->dev;
    const wxString notAsked = _("Its plugin.json doesn't ask for this");

    heading(sizer, _("Sending"));
    sends_ = add(sizer, sendsLabel(), _("Untick to have it listen only: what it sends is held"), p != nullptr && p->sends,
                 settable, wxString());
    unrestricted_ = add(sizer, unrestrictedLabel(),
                        _("No airtime budget and no wait between bursts nobody asked for: it may key as often "
                          "and as long as it likes. Pausing, the operator being away and the other holds "
                          "still hold it. Off by default"),
                        p != nullptr && p->unrestricted, usable, wxString());

    heading(sizer, _("On D2G"));
    const bool asksSeals = p != nullptr && p->manifest.seals;
    seals_ = add(sizer, sealsLabel(),
                 _("A plugin that asks for it may send some of what it sends on D2G sealed, so stations that "
                   "miss it ask for repairs, as sealed messages are. Each seal is a transmission of its own. "
                   "Untick, and it sends nothing sealed"),
                 asksSeals && p->seals, settable && asksSeals, asksSeals ? wxString() : notAsked);
    const bool asksHands = p != nullptr && p->manifest.hands;
    hands_ = add(sizer, handsLabel(),
                 _("A plugin that asks for it may open a Hand window after what it sends on D2G, as a roll "
                   "call does, and answer other stations' windows by Hand: a poll's vote, a game's match. "
                   "Each Hand is a transmission of its own, sent by itself. Untick, and it uses no Hands"),
                 asksHands && p->hands, settable && asksHands, asksHands ? wxString() : notAsked);

    heading(sizer, _("The station"));
    const bool asksDesk = p != nullptr && p->manifest.deskRead;
    deskRead_ = add(sizer, deskReadLabel(),
                    _("A plugin that asks for it may read what the station shows: the dial and band, the gear, "
                      "Pause and receive only, the ragchew, and the stations heard. It only reads: it can't "
                      "change the frequency, the gear or anything else. Off by default"),
                    asksDesk && p->deskRead, settable && asksDesk, asksDesk ? wxString() : notAsked);
    const bool asksLocator = p != nullptr && p->manifest.locator;
    locator_ = add(sizer, locatorLabel(),
                   _("A plugin that asks for it may give the locator Ragtime's PSKReporter reports go with, as "
                     "one listening through a remote receiver does. It lasts while the plugin runs and is never "
                     "saved: Settings keeps your own. Nothing on the air changes. Off by default"),
                   asksLocator && p->locator, settable && asksLocator, asksLocator ? wxString() : notAsked);

    sizer->AddSpacer(FromDIP(6));
    sizer->Add(CreateStdDialogButtonSizer(wxOK | wxCANCEL), 0, wxEXPAND | wxALL, 12);
    SetSizerAndFit(sizer);
    Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (apply()) EndModal(wxID_OK);
    }, wxID_OK);
    CentreOnParent();
}

void PluginPermissionsDialog::heading(wxSizer* sizer, const wxString& text)
{
    auto* label = new wxStaticText(this, wxID_ANY, text);
    label->SetFont(label->GetFont().Bold());
    sizer->Add(label, 0, wxLEFT | wxRIGHT | wxTOP, 12);
}

wxCheckBox* PluginPermissionsDialog::add(wxSizer* sizer, const wxString& label, const wxString& what, bool value,
                                         bool enabled, const wxString& why)
{
    auto* box = new wxCheckBox(this, wxID_ANY, label);
    box->SetValue(value);
    box->Enable(enabled);
    sizer->Add(box, 0, wxLEFT | wxRIGHT | wxTOP, 12);
    // What it allows, lined up under the label's text, not the box.
    const int indent = FromDIP(12) + wxSystemSettings::GetMetric(wxSYS_SMALLICON_X, this) + FromDIP(4);
    auto* text = new wxStaticText(this, wxID_ANY, what + (why.empty() ? wxString() : "\n" + why));
    text->Wrap(FromDIP(480) - indent + FromDIP(12));
    text->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
    sizer->Add(text, 0, wxLEFT | wxRIGHT, indent);
    return box;
}

bool PluginPermissionsDialog::apply()
{
    PluginHost::Plugin* p = host_.find(id_);
    if (p == nullptr) return true;
    // Unrestricting asks first, as the tick always has.
    if (unrestricted_->GetValue() && !p->unrestricted)
    {
        wxMessageDialog ask(this,
                            utf8(subst(tr("Let {0} send with no airtime budget?\n\nIt may then key as often "
                                          "and for as long as it likes, and keep the channel busy for everyone. "
                                          "Pausing, being away and the other holds still stop it.\n\nUntick this "
                                          "at any time to put its budget back."),
                                       {nameOf(*p)})),
                            _("Unrestrict airtime"), wxYES_NO | wxNO_DEFAULT | wxICON_WARNING);
        ask.SetYesNoLabels(_("Unrestrict"), _("Cancel"));
        if (ask.ShowModal() != wxID_YES) return false;
    }
    if (sends_->IsEnabled() && sends_->GetValue() != p->sends) host_.setSends(id_, sends_->GetValue());
    if (unrestricted_->IsEnabled() && unrestricted_->GetValue() != p->unrestricted)
        host_.setUnrestricted(id_, unrestricted_->GetValue());
    if (seals_->IsEnabled() && seals_->GetValue() != p->seals) host_.setSeals(id_, seals_->GetValue());
    if (hands_->IsEnabled() && hands_->GetValue() != p->hands) host_.setHands(id_, hands_->GetValue());
    if (deskRead_->IsEnabled() && deskRead_->GetValue() != p->deskRead) host_.setDeskRead(id_, deskRead_->GetValue());
    if (locator_->IsEnabled() && locator_->GetValue() != p->locator) host_.setLocator(id_, locator_->GetValue());
    return true;
}
