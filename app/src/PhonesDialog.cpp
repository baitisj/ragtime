#include "PhonesDialog.h"

#include <ctime>

#include <wx/button.h>
#include <wx/listbox.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

#include "Html.h"
#include "SeatServer.h"
#include "ragtime/Translate.h"

using ragtime::subst;
using ragtime::tr;

namespace
{
wxString utf8(const std::string& text) { return wxString::FromUTF8(text); }

std::string lastHere(uint64_t ms)
{
    if (ms == 0) return tr("never seated yet");
    const std::time_t seconds = (std::time_t)(ms / 1000);
    std::tm when{};
#ifdef _WIN32
    gmtime_s(&when, &seconds);
#else
    gmtime_r(&seconds, &when);
#endif
    char text[40];
    std::strftime(text, sizeof text, "%Y-%m-%d %H:%M", &when);
    return subst(tr("last here {0} UTC"), {text});
}
} // namespace

PhonesDialog::PhonesDialog(wxWindow* parent, SeatServer* seat)
    : wxDialog(parent, wxID_ANY, _("Phones")), seat_(seat), timer_(this)
{
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    where_ = new wxStaticText(this, wxID_ANY, "");
    sizer->Add(where_, 0, wxEXPAND | wxALL, 12);

    auto* codeLabel = new wxStaticText(this, wxID_ANY, _("Pairing code"));
    codeLabel->SetForegroundColour(secondaryText());
    sizer->Add(codeLabel, 0, wxLEFT | wxRIGHT, 12);
    code_ = new wxStaticText(this, wxID_ANY, "--- ---");
    wxFont big = code_->GetFont();
    big.SetPointSize(big.GetPointSize() * 3);
    big.SetWeight(wxFONTWEIGHT_BOLD);
    big.SetFamily(wxFONTFAMILY_TELETYPE);
    code_->SetFont(big);
    sizer->Add(code_, 0, wxLEFT | wxRIGHT | wxBOTTOM, 12);
    auto* how = new wxStaticText(this, wxID_ANY,
                                 _("In Raggety, pick \"A Ragtime on a computer\" in Settings, pick this computer "
                                   "(or type its address) and type the code. It works only while this window is open, "
                                   "and a new one comes after each phone pairs. Pair on a network you trust: nothing "
                                   "between the phone and Ragtime is encrypted."));
    how->Wrap(FromDIP(440));
    sizer->Add(how, 0, wxLEFT | wxRIGHT | wxBOTTOM, 12);

    seated_ = new wxStaticText(this, wxID_ANY, "");
    sizer->Add(seated_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 12);
    sizer->Add(new wxStaticText(this, wxID_ANY, _("Paired phones")), 0, wxLEFT | wxRIGHT, 12);
    phones_ = new wxListBox(this, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(440, 120)));
    sizer->Add(phones_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 12);
    forget_ = new wxButton(this, wxID_ANY, _("Forget"));
    forget_->SetToolTip(_("The phone must pair again with a code before it can sit here"));
    sizer->Add(forget_, 0, wxLEFT | wxTOP, 12);
    sizer->Add(CreateStdDialogButtonSizer(wxCLOSE), 0, wxEXPAND | wxALL, 12);
    SetSizerAndFit(sizer);
    SetEscapeId(wxID_CLOSE);
    SetAffirmativeId(wxID_CLOSE);

    forget_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        const int row = phones_->GetSelection();
        if (seat_ == nullptr || row < 0 || (size_t)row >= ids_.size()) return;
        seat_->pairing().forget(ids_[(size_t)row]);
        refresh();
    });
    phones_->Bind(wxEVT_LISTBOX, [this](wxCommandEvent&) { forget_->Enable(phones_->GetSelection() >= 0); });
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) { refresh(); });

    if (seat_ != nullptr && seat_->running()) seat_->pairing().open(ragtime::client::wire::newCode());
    refresh();
    timer_.Start(500);
    CentreOnParent();
}

PhonesDialog::~PhonesDialog()
{
    timer_.Stop();
    if (seat_ != nullptr) seat_->pairing().close();
}

void PhonesDialog::refresh()
{
    std::string where, code = "--- ---", seated;
    std::vector<std::string> rows;
    std::vector<std::string> ids;
    if (seat_ == nullptr || !seat_->running())
        where = tr("Phones can't sit here: tick \"Let phones sit at this station\" in Settings > Station, press OK, "
                   "and open Phones again.");
    else
    {
        where = subst(tr("Phones sit here at {0}, port {1}."), {seat_->address(), std::to_string(seat_->port())}) + " " +
                (seat_->announced() ? tr("Raggety finds it on the network by itself.")
                                    : subst(tr("Raggety can't find it by itself ({0}): type the address."),
                                            {seat_->mdnsWhy()}));
        if (seat_->pairing().isOpen())
        {
            const std::string& c = seat_->pairing().code();
            code = c.substr(0, 3) + " " + c.substr(3);
        }
        else
            code = tr("closed");
        const auto now = seat_->seated();
        if (now.empty()) seated = tr("No phone is seated now.");
        else
        {
            std::string names;
            for (size_t i = 0; i < now.size(); i++) names += (i ? ", " : "") + now[i];
            seated = subst(tr("Seated now: {0}"), {names});
        }
        for (const auto& p : seat_->pairing().phones())
        {
            rows.push_back(p.name + " (" + lastHere(p.lastSeenMs) + ")");
            ids.push_back(p.id);
        }
    }
    std::string all = where + '\n' + code + '\n' + seated;
    for (const auto& r : rows) all += '\n' + r;
    if (all == shown_) return;
    shown_ = all;
    where_->SetLabel(utf8(where));
    where_->Wrap(FromDIP(440));
    code_->SetLabel(utf8(code));
    seated_->SetLabel(utf8(seated));
    const int picked = phones_->GetSelection();
    const std::string pickedId = picked >= 0 && (size_t)picked < ids_.size() ? ids_[(size_t)picked] : std::string();
    phones_->Clear();
    ids_ = ids;
    for (size_t i = 0; i < rows.size(); i++)
    {
        phones_->Append(utf8(rows[i]));
        if (ids[i] == pickedId) phones_->SetSelection((int)i);
    }
    forget_->Enable(phones_->GetSelection() >= 0);
    Layout();
    Fit();
}
