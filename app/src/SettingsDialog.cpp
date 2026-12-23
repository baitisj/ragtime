#include "Language.h"
#include "SettingsDialog.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/combobox.h>
#include <wx/filepicker.h>
#include <wx/gauge.h>
#include <wx/notebook.h>
#include <wx/panel.h>
#include <wx/radiobut.h>
#include <wx/sizer.h>
#include <wx/slider.h>
#include <wx/spinctrl.h>
#include <wx/statbox.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/tokenzr.h>

#include "GpsdClient.h"
#include "Html.h"
#include "ragtime/globus/Globe.h"
#include "ragtime/link/HostLink.h"
#include "ragtime/link/PlainKiss.h"
#include "ragtime/protocol/Fields.h"
#include "ragtime/radio/Bands.h"
#include "ragtime/voice/MicCheck.h"

using namespace ragtime;

namespace
{

std::string typed(const wxTextCtrl* control)
{
    return std::string(control->GetValue().Strip(wxString::both).utf8_str());
}

std::string typed(const wxComboBox* control)
{
    return std::string(control->GetValue().Strip(wxString::both).utf8_str());
}

wxString utf8(const std::string& text)
{
    return wxString::FromUTF8(text);
}

// The serial choices, in their menus' order, the rig's own first.
const int BAUDS[] = {0, 1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200};
const int DATA_BITS[] = {0, 7, 8};
const int STOP_BITS[] = {0, 1, 2};
const radio::Parity PARITIES[] = {radio::Parity::Default, radio::Parity::None, radio::Parity::Odd,
                                  radio::Parity::Even, radio::Parity::Mark, radio::Parity::Space};
const radio::Handshake HANDSHAKES[] = {radio::Handshake::Default, radio::Handshake::None,
                                       radio::Handshake::XonXoff, radio::Handshake::Hardware};
const radio::LineState LINES[] = {radio::LineState::Default, radio::LineState::On, radio::LineState::Off};
const radio::PttMethod PTTS[] = {radio::PttMethod::CatData, radio::PttMethod::CatMic, radio::PttMethod::Dtr,
                                 radio::PttMethod::Rts};

template <typename T, size_t N>
int indexOf(const T (&values)[N], T value)
{
    for (size_t i = 0; i < N; i++)
    {
        if (values[i] == value) return (int)i;
    }
    return 0;
}

template <typename T, size_t N>
T valueAt(const T (&values)[N], const wxChoice* choice)
{
    int i = choice->GetSelection();
    return i >= 0 && (size_t)i < N ? values[i] : values[0];
}

template <size_t N>
wxChoice* numberChoice(wxWindow* parent, const int (&values)[N], int value)
{
    auto* choice = new wxChoice(parent, wxID_ANY);
    for (int v : values) choice->Append(v == 0 ? _("Rig's own") : wxString::Format("%d", v));
    choice->SetSelection(indexOf(values, value));
    return choice;
}

int64_t steadyMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

constexpr int MIC_TEST_MS = 3000;

wxChoice* wordChoice(wxWindow* parent, const std::vector<wxString>& words, int selection)
{
    auto* choice = new wxChoice(parent, wxID_ANY);
    for (const wxString& word : words) choice->Append(word);
    choice->SetSelection(selection);
    return choice;
}

} // namespace

SettingsDialog::SettingsDialog(wxWindow* parent, const StationPrefs& prefs,
                               const std::vector<std::pair<std::string, std::string>>& gears,
                               std::function<std::string(const radio::RigSettings&)> openRig, Page page,
                               std::optional<double> txLevel, std::function<void(double)> setTxLevel,
                               std::function<void()> openPhones)
    : wxDialog(parent, wxID_ANY, _("Settings"))
    , setTxLevel_(std::move(setTxLevel))
    , txLevelTimer_(this)
    , voiceTimer_(this)
    , openRig_(std::move(openRig))
    , testTimer_(this)
    , rigctldTimer_(this)
{
    openPhones_ = std::move(openPhones);
    auto* book = new wxNotebook(this, wxID_ANY);
    book->AddPage(stationPage(book, prefs, gears, txLevel), _("Station"));
    book->AddPage(rigPage(book, prefs), _("Rig"));
    book->AddPage(voicePage(book, prefs), _("Voice"));
    book->AddPage(spottingPage(book, prefs), _("Spotting"));
    book->SetSelection(page == Page::Rig ? 1 : page == Page::Voice ? 2 : page == Page::Spotting ? 3 : 0);
    // Voice's audio opens only once its tab is looked at.
    if (page == Page::Voice) CallAfter([this] { startVoice(); });
    book->Bind(wxEVT_NOTEBOOK_PAGE_CHANGED, [this](wxBookCtrlEvent& event) {
        if (event.GetSelection() == 2) startVoice();
        event.Skip();
    });

    problem_ = new wxStaticText(this, wxID_ANY, "");
    problem_->SetForegroundColour(badText());

    // The problem line sits beside OK and Cancel, so the dialog stays short
    // enough for a 1366x768 screen.
    auto* buttons = new wxBoxSizer(wxHORIZONTAL);
    buttons->Add(problem_, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
    buttons->Add(CreateStdDialogButtonSizer(wxOK | wxCANCEL), 0, wxALIGN_CENTER_VERTICAL);
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(book, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 12);
    sizer->Add(buttons, 0, wxEXPAND | wxALL, 12);
    SetSizer(sizer);
    // Room for the longest problem line, so the dialog never jumps.
    problem_->SetMinSize(wxSize(FromDIP(380), problem_->GetCharHeight()));
    Fit();
    // GTK's notebook can give its pages a little less height than they ask
    // for, which hid the Rig page's last line: once shown, grow by that.
    CallAfter([this, book] {
        const wxWindow* shown = book->GetCurrentPage();
        if (!shown || shown->GetSize().y < 100) return;
        int shortBy = 0;
        for (std::size_t i = 0; i < book->GetPageCount(); ++i)
            shortBy = std::max(shortBy, book->GetPage(i)->GetBestSize().y - shown->GetSize().y);
        if (shortBy > 0) SetSize(GetSize() + wxSize(0, shortBy));
    });

    auto changed = [this](wxCommandEvent&) { check(); };
    callsign_->Bind(wxEVT_TEXT, changed);
    autoAccept_->Bind(wxEVT_TEXT, changed);
    locator_->Bind(wxEVT_TEXT, changed);
    gpsdPoll_->Bind(wxEVT_CHECKBOX, changed);
    for (wxTextCtrl* part : {gpsdHost_, gpsdPort_})
        part->Bind(wxEVT_TEXT, [this](wxCommandEvent&) {
            // An answer from the address before this one says nothing now.
            if (gpsd_) gpsd_->stop();
            showGpsd(wxEmptyString, secondaryText());
            check();
        });
    gpsdGet_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { askGpsd(); });
    commandPort_->Bind(wxEVT_SPINCTRL, [this](wxSpinEvent&) { check(); });
    repairCap_->Bind(wxEVT_CHECKBOX, changed);
    for (wxRadioButton* r : {noRig_, useRigctld_, useHamlib_}) r->Bind(wxEVT_RADIOBUTTON, changed);
    maker_->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
        fillModels(0);
        modelPicked();
    });
    model_->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { modelPicked(); });
    port_->Bind(wxEVT_TEXT, changed);
    port_->Bind(wxEVT_COMBOBOX, changed);
    backend_->Bind(wxEVT_TEXT, changed);
    keyRig_->Bind(wxEVT_CHECKBOX, changed);
    spotReport_->Bind(wxEVT_CHECKBOX, changed);
    spotFeed_->Bind(wxEVT_CHECKBOX, changed);
    ptt_->Bind(wxEVT_CHOICE, changed);
    pttPort_->Bind(wxEVT_TEXT, changed);
    testButton_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { test(); });
    rigctldTest_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { testRigctld(); });
    Bind(wxEVT_TIMER, &SettingsDialog::onTestTimer, this);
    modelPicked();
    if (page == Page::Station) callsign_->SetFocus();
}

SettingsDialog::~SettingsDialog()
{
    testTimer_.Stop();
    rigctldTimer_.Stop();
    txLevelTimer_.Stop();
    voiceTimer_.Stop();
    // Before the members its callbacks touch go.
    if (voice_) voice_->stop();
    voice_.reset();
    gpsd_.reset();
}

//-------------------------------------------------------------------------
// Station
//-------------------------------------------------------------------------

wxWindow* SettingsDialog::stationPage(wxNotebook* book, const StationPrefs& prefs,
                                      const std::vector<std::pair<std::string, std::string>>& gears,
                                      std::optional<double> txLevel)
{
    auto* page = new wxPanel(book);
    // Controls go inside their static boxes, as wx wants them.
    auto* station = new wxStaticBoxSizer(wxVERTICAL, page, _("Station"));
    wxWindow* box = station->GetStaticBox();
    callsign_ = new wxTextCtrl(box, wxID_ANY, wxString::FromUTF8(prefs.callsign));
    callsign_->SetHint("AG7EW");
    callsign_->SetToolTip(_("Sent in every record, and to data2g-host as MYCALL"));
    locator_ = new wxTextCtrl(box, wxID_ANY, wxString::FromUTF8(prefs.locator));
    locator_->SetHint("CN87ux");
    locator_->SetToolTip(_("Your Maidenhead locator, 4 or 6 characters: sent in your check-ins, and the "
                         "start of every path on Globus"));
    givenLocator_ = globus::tidyLocator(prefs.locator);
    // The position from gpsd (SpudGunMan's idea, PR #300): polled, or fetched once.
    gpsdPoll_ = new wxCheckBox(box, wxID_ANY, _("Poll gpsd at"));
    gpsdPoll_->SetValue(prefs.gpsdPoll);
    const radio::GpsdAddress gpsd = radio::gpsdAddress(prefs.gpsdAddress).value_or(radio::GpsdAddress{radio::GPSD_HOST});
    gpsdHost_ = new wxTextCtrl(box, wxID_ANY, wxString::FromUTF8(gpsd.host));
    gpsdHost_->SetHint(radio::GPSD_HOST);
    gpsdHost_->SetToolTip(_("The computer gpsd runs on, a name or an address. Ragtime never starts gpsd: you run it."));
    // No spin buttons: they would make the line too long for the box.
    gpsdPort_ = new wxTextCtrl(box, wxID_ANY, wxString::Format("%d", gpsd.port));
    gpsdPort_->SetMaxLength(5);
    gpsdPort_->SetHint(wxString::Format("%d", radio::GPSD_PORT));
    gpsdPort_->SetMinSize(gpsdPort_->GetSizeFromTextSize(gpsdPort_->GetTextExtent("65535")));
    gpsdPort_->SetToolTip(_("The TCP port gpsd listens on: 2947 unless it was started with another"));
    gpsdMinutes_ = new wxSpinCtrl(box, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS,
                                  radio::GPSD_MIN_MINUTES, radio::GPSD_MAX_MINUTES, prefs.gpsdMinutes);
    const wxString pollTip = _("For a station on the move: Ragtime asks gpsd where it is as it starts and then this "
                               "often, and your locator follows. Nothing is sent for it: the new locator goes with "
                               "your next check-in. With no position, the last locator stays.");
    gpsdPoll_->SetToolTip(pollTip);
    gpsdMinutes_->SetToolTip(pollTip);
    gpsdGet_ = new wxButton(box, wxID_ANY, _("Get position"));
    gpsdGet_->SetToolTip(_("Asks gpsd once, now, and fills in the locator"));
    gpsdStatus_ = new wxStaticText(box, wxID_ANY, "", wxDefaultPosition, wxDefaultSize,
                                   wxST_ELLIPSIZE_END | wxST_NO_AUTORESIZE);
    gpsdStatus_->SetForegroundColour(secondaryText());
    auto* stationGrid = new wxFlexGridSizer(2, 6, 10);
    stationGrid->AddGrowableCol(1);
    auto* callsignLabel = new wxStaticText(box, wxID_ANY, _("Callsign"));
    auto* locatorLabel = new wxStaticText(box, wxID_ANY, _("Locator"));
    stationGrid->Add(callsignLabel, 0, wxALIGN_CENTER_VERTICAL);
    stationGrid->Add(callsign_, 1, wxEXPAND);
    stationGrid->Add(locatorLabel, 0, wxALIGN_CENTER_VERTICAL);
    stationGrid->Add(locator_, 1, wxEXPAND);
    station->Add(stationGrid, 0, wxEXPAND | wxALL, 6);
    // The box's whole width: the words are long in some languages.
    auto* pollRow = new wxBoxSizer(wxHORIZONTAL);
    pollRow->Add(gpsdPoll_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    pollRow->Add(gpsdHost_, 1, wxALIGN_CENTER_VERTICAL);
    pollRow->Add(new wxStaticText(box, wxID_ANY, ":"), 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, 3);
    pollRow->Add(gpsdPort_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    pollRow->Add(new wxStaticText(box, wxID_ANY, _("for position every")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    pollRow->Add(gpsdMinutes_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    pollRow->Add(new wxStaticText(box, wxID_ANY, _("minutes")), 0, wxALIGN_CENTER_VERTICAL);
    station->Add(pollRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);
    auto* getRow = new wxBoxSizer(wxHORIZONTAL);
    getRow->Add(gpsdGet_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    getRow->Add(gpsdStatus_, 1, wxALIGN_CENTER_VERTICAL);
    station->Add(getRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);
    // The window's language, from the next start. Only the screen: what
    // goes on the air is the same in every language.
    language_ = new wxChoice(box, wxID_ANY);
    const std::string savedLanguage = loadString(keys::LANGUAGE, "");
    int pickLanguage = 0;
    const std::vector<LanguageChoice> languages = languageChoices();
    for (size_t i = 0; i < languages.size(); i++)
    {
        language_->Append(languages[i].name);
        if (languages[i].code == savedLanguage) pickLanguage = (int)i;
    }
    language_->SetSelection(pickLanguage);
    language_->SetToolTip(_("The language of Ragtime's windows, from its next start. What goes on the air "
                            "is the same in every language."));
    auto* languageLabel = new wxStaticText(box, wxID_ANY, _("Language"));
    // One column of labels, above gpsd's rows and below them.
    int labels = 0;
    for (wxStaticText* label : {callsignLabel, locatorLabel, languageLabel})
        labels = std::max(labels, label->GetBestSize().x);
    for (wxStaticText* label : {callsignLabel, languageLabel}) label->SetMinSize(wxSize(labels, -1));
    auto* languageRow = new wxBoxSizer(wxHORIZONTAL);
    languageRow->Add(languageLabel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10);
    languageRow->Add(language_, 0, wxALIGN_CENTER_VERTICAL);
    station->Add(languageRow, 0, wxLEFT | wxRIGHT | wxBOTTOM, 6);

    auto* host = new wxStaticBoxSizer(wxVERTICAL, page, "data2g-host");
    box = host->GetStaticBox();
    host_ = new wxTextCtrl(box, wxID_ANY, wxString::FromUTF8(prefs.host));
    host_->SetToolTip(_("The computer data2g-host runs on. Ragtime never starts it: you run it."));
    kissPort_ = new wxSpinCtrl(box, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 1, 65535,
                               prefs.kissPort);
    commandPort_ = new wxSpinCtrl(box, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 1, 65534,
                                  prefs.commandPort);
    dataPort_ = new wxStaticText(box, wxID_ANY, "");
    dataPort_->SetForegroundColour(secondaryText());
    auto* hostGrid = new wxFlexGridSizer(2, 6, 10);
    hostGrid->AddGrowableCol(1);
    hostGrid->Add(new wxStaticText(box, wxID_ANY, _("Address")), 0, wxALIGN_CENTER_VERTICAL);
    hostGrid->Add(host_, 1, wxEXPAND);
    hostGrid->Add(new wxStaticText(box, wxID_ANY, _("KISS port")), 0, wxALIGN_CENTER_VERTICAL);
    hostGrid->Add(kissPort_, 0);
    hostGrid->Add(new wxStaticText(box, wxID_ANY, _("Command port")), 0, wxALIGN_CENTER_VERTICAL);
    hostGrid->Add(commandPort_, 0);
    hostGrid->AddSpacer(0);
    hostGrid->Add(dataPort_, 0);
    // The host's transmit level (TXPOWER, Data2G PR #122): read from the
    // host as the dialog opens, set on it as the knob turns, put back on
    // Cancel, never kept here.
    hostTxLevel_ = sentTxLevel_ = txLevel;
    txLevel_ = new wxSpinCtrlDouble(box, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS,
                                    link::HostLink::TX_POWER_MIN_DB, link::HostLink::TX_POWER_MAX_DB,
                                    txLevel ? *txLevel : 0.0, 0.5);
    txLevel_->SetDigits(1);
    txLevel_->Enable(txLevel.has_value());
    txLevel_->SetToolTip(txLevel ? _("data2g-host's transmit audio level (TXPOWER), in dB: 0 puts a burst's peak at "
                                   "full scale. It is data2g-host's own, as it answered just now. Turning it sets "
                                   "it there at once, so you can watch the ALC meter as you go; Cancel puts back "
                                   "the level it had, and data2g-host keeps it after Ragtime quits. With Auto "
                                   "ALC on, it moves the level from here to keep the ALC near 55%: up to 6 dB "
                                   "over it, up to 20 dB under.")
                                 : _("data2g-host's transmit audio level (TXPOWER). It needs data2g-host connected, "
                                   "and one from Data2G PR #122 on; until then set its --output-volume."));
    // Sent a few times a second at most while it turns, and the last turn
    // always.
    txLevel_->Bind(wxEVT_SPINCTRLDOUBLE, [this](wxSpinDoubleEvent&) {
        if (!txLevelTimer_.IsRunning()) txLevelTimer_.StartOnce(150);
    });
    auto* txRow = new wxBoxSizer(wxHORIZONTAL);
    txRow->Add(txLevel_, 0, wxALIGN_CENTER_VERTICAL);
    auto* txNote = new wxStaticText(box, wxID_ANY, txLevel ? _("dB, data2g-host's own") : _("dB (data2g-host can't say)"));
    txNote->SetForegroundColour(secondaryText());
    txRow->Add(txNote, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 6);
    hostGrid->Add(new wxStaticText(box, wxID_ANY, _("TX level")), 0, wxALIGN_CENTER_VERTICAL);
    hostGrid->Add(txRow, 0);
    // A KISS modem that isn't Data2G (Mercury, say) has no groups: Ragtime
    // then broadcasts KISS without extensions on port 0, cut to the modem's
    // frame.
    plainBytes_ = new wxSpinCtrl(box, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS,
                                 link::PLAIN_FRAME_BYTES_MIN, link::PLAIN_FRAME_BYTES_MAX, prefs.plainFrameBytes);
    plainSeconds_ = new wxSpinCtrlDouble(box, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS,
                                         link::PLAIN_FRAME_SECONDS_MIN, link::PLAIN_FRAME_SECONDS_MAX,
                                         prefs.plainFrameSeconds, 0.5);
    plainSeconds_->SetDigits(1);
    const wxString plainTip =
        _("Only for a KISS modem that isn't Data2G, such as Mercury: one with no D2G groups (it answers BCAST OPEN "
        "with WRONG). Ragtime then broadcasts KISS without extensions on its port 0, each message cut into frames of at most "
        "this many bytes, and reckons each frame's airtime as these seconds. The frame must fit the modem's: "
        "Mercury cuts a longer one short and it is lost. 120 bytes and 4 s fit Mercury's DATAC3. There are no "
        "Hands, gearshift or SNRs there, and only Ragtimes on the same kind of modem hear you.");
    plainBytes_->SetToolTip(plainTip);
    plainSeconds_->SetToolTip(plainTip);
    auto* plainRow = new wxBoxSizer(wxHORIZONTAL);
    plainRow->Add(plainBytes_, 0, wxALIGN_CENTER_VERTICAL);
    plainRow->Add(new wxStaticText(box, wxID_ANY, _("bytes a frame,")), 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, 6);
    plainRow->Add(plainSeconds_, 0, wxALIGN_CENTER_VERTICAL);
    plainRow->Add(new wxStaticText(box, wxID_ANY, _("s each")), 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 6);
    hostGrid->Add(new wxStaticText(box, wxID_ANY, _("KISS without extensions")), 0, wxALIGN_CENTER_VERTICAL);
    hostGrid->Add(plainRow, 0);
    host->Add(hostGrid, 0, wxEXPAND | wxALL, 6);

    auto* files = new wxStaticBoxSizer(wxVERTICAL, page, _("Files"));
    box = files->GetStaticBox();
    received_ = new wxDirPickerCtrl(box, wxID_ANY, wxString::FromUTF8(prefs.receivedFolder), _("Where received files go"),
                                    wxDefaultPosition, wxDefaultSize, wxDIRP_USE_TEXTCTRL);
    received_->SetToolTip(_("Save puts a file offered in a session here; a part file waits beside it while it comes"));
    wxString calls;
    for (const std::string& call : prefs.autoAccept) calls << (calls.empty() ? "" : " ") << wxString::FromUTF8(call);
    autoAccept_ = new wxTextCtrl(box, wxID_ANY, calls);
    autoAccept_->SetHint(_("W1AW KC2G"));
    autoAccept_->SetToolTip(_("Files these stations offer in a session are saved in the received folder without "
                            "asking, under the name offered (numbered if it's taken). Callsigns, separated by spaces"));
    auto* filesGrid = new wxFlexGridSizer(2, 6, 10);
    filesGrid->AddGrowableCol(1);
    filesGrid->Add(new wxStaticText(box, wxID_ANY, _("Received files")), 0, wxALIGN_CENTER_VERTICAL);
    filesGrid->Add(received_, 1, wxEXPAND);
    filesGrid->Add(new wxStaticText(box, wxID_ANY, _("Save without asking from")), 0, wxALIGN_CENTER_VERTICAL);
    filesGrid->Add(autoAccept_, 1, wxEXPAND);
    files->Add(filesGrid, 0, wxEXPAND | wxALL, 6);
    pictures_ = new wxCheckBox(box, wxID_ANY, _("Show pictures as they come (up to 64 KB, from anyone)"));
    pictures_->SetValue(prefs.picturesAsTheyCome);
    pictures_->SetToolTip(_("A picture sent in a session or broadcast on D2G is received without asking and shows "
                          "among the messages, sharper as more of it comes; it is saved in the received folder. "
                          "Bigger ones wait for Save or Receive, like other files. Pictures come only as JPEG 2000 or Cool-chic."));
    files->Add(pictures_, 0, wxLEFT | wxRIGHT | wxBOTTOM, 6);

    auto* broadcast = new wxStaticBoxSizer(wxVERTICAL, page, _("Broadcast"));
    box = broadcast->GetStaticBox();
    // "Seal my broadcast messages" is on the Settings menu (Jeff, 2026-12-01).
    sealChat_ = prefs.sealChat;
    answerRollCalls_ = new wxCheckBox(box, wxID_ANY, _("Check in by Hand when a station calls the roll"));
    answerRollCalls_->SetValue(prefs.answerRollCalls);
    answerRollCalls_->SetToolTip(_("A station's check-in calls the roll: every Ragtime that hears it answers with a Hand, "
                                 "10.6 s of narrow tones carrying your callsign, locator and whether you take "
                                 "sessions, all stations at once. Not while you ragchew. Needs data2g-host with "
                                 "Hands (Data2G PR #146)."));
    broadcast->Add(answerRollCalls_, 0, wxLEFT | wxRIGHT | wxBOTTOM, 6);
    qrtOnClose_ = new wxCheckBox(box, wxID_ANY, _("Offer to send a QRT when Ragtime closes"));
    qrtOnClose_->SetValue(prefs.qrtOnClose);
    qrtOnClose_->SetToolTip(_("Closing Ragtime asks whether to broadcast a QRT first, so other stations show you as "
                            "closing down. It waits up to 20 s for it to go; close again to quit at once. Off, "
                            "Ragtime closes without asking or sending one."));
    broadcast->Add(qrtOnClose_, 0, wxLEFT | wxRIGHT | wxBOTTOM, 6);
    askQsy_ = new wxCheckBox(box, wxID_ANY, _("Offer to send a QSY when I pick a frequency"));
    askQsy_->SetValue(prefs.askQsy);
    askQsy_->SetToolTip(_("Picking a frequency from the dial's list, or Custom..., asks whether to tell the net where "
                        "you are going. The QSY goes on the old frequency, and the rig changes frequency once it has "
                        "gone."));
    broadcast->Add(askQsy_, 0, wxLEFT | wxRIGHT | wxBOTTOM, 6);
    notifyBroadcast_ = new wxCheckBox(box, wxID_ANY, _("A notification for each message heard on D2G"));
    notifyBroadcast_->SetValue(prefs.notifyBroadcast);
    notifyBroadcast_->SetToolTip(_("While Ragtime is in the background, a desktop notification says who sent a message "
                                 "on D2G and what it says. Unticked, only messages addressed to you (@ your callsign) "
                                 "make one. Messages in a session always do."));
    broadcast->Add(notifyBroadcast_, 0, wxLEFT | wxRIGHT | wxBOTTOM, 6);
    slowRepair_ = new wxSpinCtrl(box, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS,
                                 SLOW_REPAIR_MIN_MINUTES, SLOW_REPAIR_MAX_MINUTES, prefs.slowRepairMinutes);
    const wxString slowTip = _("A station that asks for repairs says how well it hears you, and what it lacks goes again "
                          "in a gear it can copy. Repairs in gears slower than the round's own take at most this much "
                          "airtime a round; the rest goes in the next round, so others get a word in between.");
    slowRepair_->SetToolTip(slowTip);
    auto* slowRow = new wxBoxSizer(wxHORIZONTAL);
    auto* slowLabel = new wxStaticText(box, wxID_ANY, _("Maximum time spent in repairs per round:"));
    slowLabel->SetToolTip(slowTip);
    slowRow->Add(slowLabel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    slowRow->Add(slowRepair_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    slowRow->Add(new wxStaticText(box, wxID_ANY, _("minutes")), 0, wxALIGN_CENTER_VERTICAL);
    broadcast->Add(slowRow, 0, wxLEFT | wxRIGHT | wxBOTTOM, 6);

    // Andrew's floor and cap (2026-10-25).
    repairFloor_ = new wxChoice(box, wxID_ANY);
    repairFloor_->Append(_("None: as slow as a station needs"));
    floorModes_.push_back("");
    bool listed = prefs.repairFloor.empty();
    for (const auto& gear : gears)
    {
        repairFloor_->Append(wxString::FromUTF8(gear.second));
        floorModes_.push_back(gear.first);
        listed = listed || gear.first == prefs.repairFloor;
    }
    // Chosen at another width: kept, under its own name.
    if (!listed)
    {
        repairFloor_->Append(wxString::FromUTF8(prefs.repairFloor));
        floorModes_.push_back(prefs.repairFloor);
    }
    for (size_t i = 0; i < floorModes_.size(); i++)
    {
        if (floorModes_[i] == prefs.repairFloor) repairFloor_->SetSelection((int)i);
    }
    const wxString floorTip = _("Repairs never go in a slower gear than this, even for a station that says it hears "
                           "you worse: it still gains from what it copies, and the rest of the net isn't held up "
                           "by the slowest gear. A file's own Repair gear (its right-click menu) goes before this.");
    repairFloor_->SetToolTip(floorTip);
    auto* floorRow = new wxBoxSizer(wxHORIZONTAL);
    auto* floorLabel = new wxStaticText(box, wxID_ANY, _("Slowest repair gear:"));
    floorLabel->SetToolTip(floorTip);
    floorRow->Add(floorLabel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    floorRow->Add(repairFloor_, 1, wxALIGN_CENTER_VERTICAL);
    broadcast->Add(floorRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);

    repairCap_ = new wxCheckBox(box, wxID_ANY, _("Close a file's repairs after"));
    repairCap_->SetValue(prefs.repairCap);
    repairCapMinutes_ = new wxSpinCtrl(box, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize,
                                       wxSP_ARROW_KEYS, REPAIR_CAP_MIN_MINUTES, REPAIR_CAP_MAX_MINUTES,
                                       prefs.repairCapMinutes);
    const wxString capTip = _("Once a file's repairs have taken this much airtime in all, they close, and stations "
                         "that ask hear that they have. Re-open repairs on its right-click menu gives it as much "
                         "again.");
    repairCap_->SetToolTip(capTip);
    repairCapMinutes_->SetToolTip(capTip);
    auto* capRow = new wxBoxSizer(wxHORIZONTAL);
    capRow->Add(repairCap_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    capRow->Add(repairCapMinutes_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    capRow->Add(new wxStaticText(box, wxID_ANY, _("minutes of repair airtime")), 0, wxALIGN_CENTER_VERTICAL);
    broadcast->Add(capRow, 0, wxLEFT | wxRIGHT | wxBOTTOM, 6);

    // The desktop seat: Raggety on a phone, sitting at this station.
    auto* phones = new wxStaticBoxSizer(wxVERTICAL, page, _("Phones and ragtimectl"));
    box = phones->GetStaticBox();
    seatOn_ = new wxCheckBox(box, wxID_ANY, _("Let phones sit at this station"));
    seatOn_->SetValue(prefs.seatOn);
    seatOn_->SetToolTip(_("A phone running Raggety, paired with a code in Phones..., shows this station's chat, "
                          "ragchews and files and sends through it, over your own network: this Ragtime keeps "
                          "data2g-host and the radio. Nothing is encrypted, so only on a network you trust."));
    seatPort_ = new wxSpinCtrl(box, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 1024, 65535,
                               prefs.seatPort);
    seatPort_->SetToolTip(_("The TCP port phones connect to. Raggety finds it by itself on the network (mDNS)."));
    auto* phonesButton = new wxButton(box, wxID_ANY, _("Phones..."));
    phonesButton->SetToolTip(_("Pair a phone with a code, and see or forget the phones paired"));
    phonesButton->Enable(openPhones_ != nullptr);
    phonesButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (openPhones_) openPhones_();
    });
    auto* seatRow = new wxBoxSizer(wxHORIZONTAL);
    seatRow->Add(seatOn_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
    seatRow->Add(new wxStaticText(box, wxID_ANY, _("Port")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    seatRow->Add(seatPort_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
    seatRow->AddStretchSpacer();
    seatRow->Add(phonesButton, 0, wxALIGN_CENTER_VERTICAL);
    phones->Add(seatRow, 0, wxEXPAND | wxALL, 6);
#ifndef _WIN32
    // ragtimectl's socket (docs/CONTROL_SOCKET.md): Unix only.
    controlOn_ = new wxCheckBox(box, wxID_ANY, _("Let programs on this computer drive Ragtime (ragtimectl)"));
    controlOn_->SetValue(prefs.controlSocketOn);
    controlOn_->SetToolTip(_("A local socket only you can open: scripts and ragtimectl can read the station and "
                             "do what a seated phone can, sending included. RAGTIME_CONTROL_SOCKET overrides this."));
    phones->Add(controlOn_, 0, wxLEFT | wxRIGHT | wxBOTTOM, 6);
#endif

    // Two columns, so it stays short enough for a 1366x768 screen: the
    // station and its connection on the left, what it sends on the right.
    auto* left = new wxBoxSizer(wxVERTICAL);
    left->Add(station, 0, wxEXPAND | wxTOP, 12);
    left->Add(host, 0, wxEXPAND | wxTOP, 12);
    left->Add(phones, 0, wxEXPAND | wxTOP, 12);
    auto* right = new wxBoxSizer(wxVERTICAL);
    right->Add(files, 0, wxEXPAND | wxTOP, 12);
    right->Add(broadcast, 0, wxEXPAND | wxTOP, 12);
    auto* columns = new wxBoxSizer(wxHORIZONTAL);
    columns->Add(left, 1, wxEXPAND | wxLEFT, 12);
    columns->Add(right, 1, wxEXPAND | wxLEFT | wxRIGHT, 12);
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(columns, 0, wxEXPAND | wxBOTTOM, 12);
    page->SetSizer(sizer);
    return page;
}

//-------------------------------------------------------------------------
// Rig
//-------------------------------------------------------------------------

wxWindow* SettingsDialog::rigPage(wxNotebook* book, const StationPrefs& prefs)
{
    const radio::RigSettings& r = prefs.rig;
    auto* page = new wxPanel(book);

    // How Ragtime knows the radio.
    noRig_ = new wxRadioButton(page, wxID_ANY, _("No rig: Ragtime doesn't know the band"), wxDefaultPosition,
                               wxDefaultSize, wxRB_GROUP);
    useRigctld_ = new wxRadioButton(page, wxID_ANY, _("Read the dial from rigctld, already running"));
    useRigctld_->SetToolTip(_("Every 2 seconds Ragtime asks rigctld the radio's frequency, and while data2g-host "
                            "transmits the rig's ALC, SWR and power. It never keys the radio, and changes its "
                            "frequency only when you pick one on the dial, since rigctld is often shared (fldigi). "
                            "Ragtime never starts rigctld: you run it."));
    rigctldHost_ = new wxTextCtrl(page, wxID_ANY, utf8(r.rigctldHost), wxDefaultPosition, wxSize(FromDIP(120), -1));
    rigctldHost_->SetToolTip(_("The computer rigctld runs on"));
    rigctldPort_ = new wxSpinCtrl(page, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 1, 65535,
                                  r.rigctldPort);
    rigctldPort_->SetToolTip(_("rigctld's port, 4532 unless you started it with another"));
    rigctldTest_ = new wxButton(page, wxID_ANY, _("Test"));
    rigctldTest_->SetToolTip(_("Connects to rigctld as Ragtime would, trying IPv4 and IPv6, asks which transmit "
                             "meters the rig reports, and asks the dial frequency once. It sets nothing."));
    rigctldResult_ = new wxStaticText(page, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
    useHamlib_ = new wxRadioButton(page, wxID_ANY, wxString::Format(_("Open the rig with Hamlib (%s)"), utf8(rig::hamlibVersion())));
    useHamlib_->SetToolTip(_("Ragtime opens the rig itself, as other ham programs do, and reads its dial. It keys the "
                           "rig only if you tick Key the rig below. Nothing else may hold the rig's port meanwhile, "
                           "unless its driver can be opened twice."));
    noRig_->SetValue(r.source == radio::RigSource::None);
    useRigctld_->SetValue(r.source == radio::RigSource::Rigctld);
    useHamlib_->SetValue(r.source == radio::RigSource::Hamlib && rig::available());
    if (!rig::available())
    {
        useHamlib_->Disable();
        if (r.source == radio::RigSource::Hamlib) noRig_->SetValue(true);
    }

    auto* rigctldRow = new wxBoxSizer(wxHORIZONTAL);
    rigctldRow->Add(useRigctld_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
    rigctldRow->Add(new wxStaticText(page, wxID_ANY, _("at")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    rigctldRow->Add(rigctldHost_, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    rigctldRow->Add(new wxStaticText(page, wxID_ANY, _("port")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    rigctldRow->Add(rigctldPort_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
    rigctldRow->Add(rigctldTest_, 0, wxALIGN_CENTER_VERTICAL);
    // The test's answer, under the row, lined up with the radio button's text.
    auto* rigctldResultRow = new wxBoxSizer(wxHORIZONTAL);
    rigctldResultRow->AddSpacer(FromDIP(22));
    rigctldResultRow->Add(rigctldResult_, 1, wxALIGN_CENTER_VERTICAL | wxTOP, 4);

    // Hamlib: the rig, its port, the serial settings, the backend's own.
    auto* hamlib = new wxStaticBoxSizer(wxVERTICAL, page, _("Hamlib"));
    wxWindow* box = hamlib->GetStaticBox();
    models_ = rig::models();
    for (const rig::Model& m : models_)
    {
        if (makers_.empty() || makers_.back() != m.maker) makers_.push_back(m.maker);
    }
    maker_ = new wxChoice(box, wxID_ANY);
    for (const std::string& maker : makers_) maker_->Append(utf8(maker));
    model_ = new wxChoice(box, wxID_ANY);
    model_->SetMinSize(wxSize(FromDIP(220), -1));
    // The saved model's maker, or the first.
    int makerAt = 0;
    for (const rig::Model& m : models_)
    {
        if (m.id != r.model) continue;
        for (size_t i = 0; i < makers_.size(); i++)
        {
            if (makers_[i] == m.maker) makerAt = (int)i;
        }
    }
    if (!makers_.empty()) maker_->SetSelection(makerAt);
    if (r.model != 0 && !rig::model(r.model)) unknownModel_ = r.model;
    fillModels(r.model);

    port_ = new wxComboBox(box, wxID_ANY, utf8(r.port));
    for (const std::string& p : rig::serialPorts()) port_->Append(utf8(p));
    port_->SetMinSize(wxSize(FromDIP(260), -1));

    baud_ = numberChoice(box, BAUDS, r.baud);
    dataBits_ = numberChoice(box, DATA_BITS, r.dataBits);
    stopBits_ = numberChoice(box, STOP_BITS, r.stopBits);
    parity_ = wordChoice(box, {_("Rig's own"), _("None"), _("Odd"), _("Even"), _("Mark"), _("Space")}, indexOf(PARITIES, r.parity));
    handshake_ = wordChoice(box, {_("Rig's own"), _("None"), "XON/XOFF", _("Hardware")}, indexOf(HANDSHAKES, r.handshake));
    dtr_ = wordChoice(box, {_("Left alone"), _("On"), _("Off")}, indexOf(LINES, r.dtr));
    rts_ = wordChoice(box, {_("Left alone"), _("On"), _("Off")}, indexOf(LINES, r.rts));
    dtr_->SetToolTip(_("Held on or off while the rig is open: some CAT interfaces draw their power from it"));
    rts_->SetToolTip(dtr_->GetToolTipText());
    backend_ = new wxTextCtrl(box, wxID_ANY, utf8(r.backendConf));
    backend_->SetHint("civaddr=0x88");
    poll_ = new wxSpinCtrl(box, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS,
                           radio::POLL_MIN_SECONDS, radio::POLL_MAX_SECONDS, r.pollSeconds);
    poll_->SetToolTip(_("Never while keyed: some radios answer CAT slowly while they transmit"));
    testButton_ = new wxButton(box, wxID_ANY, _("Test"));
    testButton_->SetToolTip(_("Opens the rig with these settings and reads its dial. It never keys the rig."));
    testResult_ = new wxStaticText(box, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);

    // Rows 6 apart, not 10, so the page fits a 1366x768 screen.
    auto* grid = new wxFlexGridSizer(2, 6, 6);
    grid->AddGrowableCol(1);
    auto* rigRow = new wxBoxSizer(wxHORIZONTAL);
    rigRow->Add(maker_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    rigRow->Add(model_, 1, wxALIGN_CENTER_VERTICAL);
    grid->Add(new wxStaticText(box, wxID_ANY, _("Rig")), 0, wxALIGN_CENTER_VERTICAL);
    grid->Add(rigRow, 1, wxEXPAND);
    grid->Add(new wxStaticText(box, wxID_ANY, _("Port")), 0, wxALIGN_CENTER_VERTICAL);
    grid->Add(port_, 1, wxEXPAND);
    grid->Add(new wxStaticText(box, wxID_ANY, _("Serial")), 0, wxALIGN_TOP | wxTOP, 4);
    auto* serial = new wxFlexGridSizer(8, 6, 6);
    auto addSerial = [&](const wxString& label, wxWindow* control) {
        auto* text = new wxStaticText(box, wxID_ANY, label);
        serial->Add(text, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, serial->GetItemCount() % 8 == 0 ? 0 : 6);
        serial->Add(control, 0, wxALIGN_CENTER_VERTICAL);
        serial_.push_back(text);
        serial_.push_back(control);
    };
    addSerial(_("Baud"), baud_);
    addSerial(_("Data bits"), dataBits_);
    addSerial(_("Stop bits"), stopBits_);
    addSerial(_("Parity"), parity_);
    addSerial(_("Handshake"), handshake_);
    addSerial("DTR", dtr_);
    addSerial("RTS", rts_);
    grid->Add(serial, 0);
    grid->Add(new wxStaticText(box, wxID_ANY, _("Backend settings")), 0, wxALIGN_CENTER_VERTICAL);
    grid->Add(backend_, 1, wxEXPAND);
    auto* pollRow = new wxBoxSizer(wxHORIZONTAL);
    pollRow->Add(poll_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    pollRow->Add(new wxStaticText(box, wxID_ANY, "s"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 18);
    pollRow->Add(testButton_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 8);
    pollRow->Add(testResult_, 1, wxALIGN_CENTER_VERTICAL);
    grid->Add(new wxStaticText(box, wxID_ANY, _("Read the dial every")), 0, wxALIGN_CENTER_VERTICAL);
    grid->Add(pollRow, 1, wxEXPAND);
    hamlib->Add(grid, 0, wxEXPAND | wxALL, 6);

    // Keying, off by default: Andrew's suggestion (2026-10-26) for rigs
    // whose drivers can't be opened by two programs.
    keyRig_ = new wxCheckBox(box, wxID_ANY, _("Key the rig when data2g-host keys"));
    keyRig_->SetValue(r.keyRig);
    keyRig_->SetToolTip(_("data2g-host says PTT ON on its command port when it starts a burst and PTT OFF when it "
                        "ends, even when it keys nothing itself. With this ticked Ragtime keys the rig at PTT ON "
                        "and unkeys it at PTT OFF."));
    ptt_ = new wxChoice(box, wxID_ANY);
    for (radio::PttMethod m : PTTS) ptt_->Append(wxGetTranslation(radio::pttLabel(m)));
    ptt_->SetSelection(indexOf(PTTS, r.ptt));
    ptt_->SetToolTip(_("CAT keys the rig by a command on its port; data audio takes the sound from the rear data "
                     "port (USB on most rigs). DTR and RTS key it with a line of a serial port, the rig's own or "
                     "another."));
    pttPort_ = new wxComboBox(box, wxID_ANY, utf8(r.pttPort));
    for (const std::string& p : rig::serialPorts()) pttPort_->Append(utf8(p));
    pttPort_->SetHint(_("the rig's port"));
    pttPort_->SetToolTip(_("The serial port whose DTR or RTS line keys the rig. Empty: the rig's own port."));
    auto* pttText = new wxStaticText(box, wxID_ANY, _("PTT by"));
    auto* pttPortText = new wxStaticText(box, wxID_ANY, _("on"));
    auto* hint = new wxStaticText(box, wxID_ANY,
                                  _("Start data2g-host with --no-rig, so it leaves the rig to Ragtime, and "
                                  "--ptt-on-delay-ms 300, so the rig is keyed before its audio starts. Ragtime "
                                  "unkeys at PTT OFF, if the link to data2g-host drops, if the rig fails, when it "
                                  "closes, and after 180 s keyed in any case."));
    hint->SetForegroundColour(secondaryText());
    hint->Wrap(FromDIP(860));
    keying_ = {ptt_, pttPort_, pttText, pttPortText, hint};
    auto* pttRow = new wxBoxSizer(wxHORIZONTAL);
    pttRow->Add(pttText, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    pttRow->Add(ptt_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
    pttRow->Add(pttPortText, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    pttRow->Add(pttPort_, 1, wxALIGN_CENTER_VERTICAL);
    auto* checks = new wxBoxSizer(wxHORIZONTAL);
    checks->Add(keyRig_, 0, wxALIGN_CENTER_VERTICAL);
    hamlib->Add(checks, 0, wxLEFT | wxRIGHT | wxTOP, 6);
    hamlib->AddSpacer(4);
    hamlib->Add(pttRow, 0, wxEXPAND | wxLEFT | wxRIGHT, 30);
    hamlib->AddSpacer(4);
    hamlib->Add(hint, 0, wxLEFT | wxRIGHT, 30);

    // The SWR trip, off by default (Jeff, 2026-10-26), for rigctld and
    // Hamlib alike; only Hamlib, where Ragtime opens the rig, may unkey and
    // turn down.
    swrTrip_ = new wxCheckBox(page, wxID_ANY, _("Over 3:1 SWR, stop data2g-host; with Hamlib also unkey the rig "
                                              "and turn its power to 0"));
    swrTrip_->SetValue(r.swrTrip);
    swrTrip_->SetToolTip(_("While data2g-host transmits, Ragtime reads the rig's SWR, through rigctld or Hamlib. "
                         "With this ticked, two readings in a row over 3:1 and Ragtime tells data2g-host to stop "
                         "(ABORT, which also ends a session) and holds sending until you clear the trip "
                         "(Settings > Clear the SWR trip, or click the SWR bar). With Hamlib it also unkeys the "
                         "rig, whoever keyed it, and sets its power to 0, and never puts the power back: turn it "
                         "up on the rig. Through rigctld it sets nothing, since rigctld is often shared. For rigs "
                         "that report their SWR."));
    hamlib->AddSpacer(6);

    usSegmentsOnly_ = new wxCheckBox(page, wxID_ANY, _("Receive only outside the US data segments"));
    usSegmentsOnly_->SetValue(prefs.usSegmentsOnly);
    usSegmentsOnly_->SetToolTip(_("Data2G bursts are data, and US rules allow data only in parts of each band "
                                "(47 CFR 97.305). While this is ticked Ragtime hands data2g-host nothing to send, "
                                "and takes no calls, unless the dial is at least 3 kHz inside a data segment, or "
                                "on 60 m exactly 1.5 kHz below a channel's centre (97.303(h)); nor while it "
                                "doesn't know the dial. It still receives. A session already up keeps "
                                "its link: data2g-host still acknowledges what it hears."));

    // The Ear's filter handles, off by default, for rigctld and Hamlib
    // alike (Jeff, 2026-10-26), on a line of its own.
    earFilters_ = new wxCheckBox(page, wxID_ANY, _("Let the Ear change the rig's filters"));
    earFilters_->SetValue(r.earFilters);
    earFilters_->SetToolTip(_("With this ticked, dragging the filter's edges in the Ear sets the rig's filter width and "
                            "twin PBT, between bursts and never while data2g-host transmits, and puts it back after "
                            "15 s unless you press Keep. Quitting puts the filter back as Ragtime found it. A width "
                            "rewrites the rig's filter memory. Through rigctld this sends it set commands (M and L "
                            "PBT_IN, PBT_OUT), which every program sharing it will see."));

    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(noRig_, 0, wxLEFT | wxRIGHT | wxTOP, 12);
    sizer->Add(rigctldRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 12);
    sizer->Add(rigctldResultRow, 0, wxEXPAND | wxLEFT | wxRIGHT, 12);
    sizer->Add(useHamlib_, 0, wxLEFT | wxRIGHT | wxTOP, 12);
    sizer->Add(hamlib, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 12);
    // The three boxes sit closer than the rest, for the same screen.
    sizer->Add(swrTrip_, 0, wxLEFT | wxRIGHT | wxTOP, 12);
    sizer->AddSpacer(6);
    sizer->Add(usSegmentsOnly_, 0, wxLEFT | wxRIGHT, 12);
    sizer->AddSpacer(6);
    sizer->Add(earFilters_, 0, wxLEFT | wxRIGHT | wxBOTTOM, 12);
    page->SetSizer(sizer);
    return page;
}

void SettingsDialog::fillModels(int pick)
{
    model_->Clear();
    shown_.clear();
    int maker = maker_->GetSelection();
    int selection = -1;
    if (unknownModel_ != 0)
    {
        // Saved by a Ragtime whose Hamlib knew it: kept, by number.
        model_->Append(wxString::Format(_("Model %d (not in this Hamlib)"), unknownModel_));
        shown_.push_back(models_.size());
        if (pick == unknownModel_) selection = 0;
    }
    for (size_t i = 0; maker >= 0 && i < models_.size(); i++)
    {
        const rig::Model& m = models_[i];
        if (m.maker != makers_[(size_t)maker]) continue;
        wxString label = utf8(m.name);
        if (m.status != "Stable") label << "  (" << utf8(m.status) << ")";
        if (m.id == pick) selection = (int)shown_.size();
        model_->Append(label);
        shown_.push_back(i);
    }
    // Otherwise the maker's first rig.
    if (selection < 0) selection = std::min((int)shown_.size() - 1, unknownModel_ != 0 ? 1 : 0);
    if (!shown_.empty()) model_->SetSelection(selection);
}

const rig::Model* SettingsDialog::pickedModel() const
{
    int i = model_->GetSelection();
    if (i < 0 || (size_t)i >= shown_.size() || shown_[(size_t)i] >= models_.size()) return nullptr;
    return &models_[shown_[(size_t)i]];
}

void SettingsDialog::modelPicked()
{
    // Another rig: the earlier one wasn't kept.
    if (unknownModel_ != 0 && pickedModel() != nullptr) unknownModel_ = 0;
    const rig::Model* m = pickedModel();
    wxString tip = _("The backend's own settings, as name=value separated by spaces, as rigctl -C takes them.");
    if (m != nullptr)
    {
        std::vector<rig::BackendParam> params = rig::backendParams(m->id);
        if (!params.empty()) tip << "\n\n" << wxString::Format(_("The %s's:"), utf8(m->name));
        for (const rig::BackendParam& p : params)
        {
            tip << "\n" << utf8(p.name) << ": " << utf8(p.label);
            if (!p.fallback.empty()) tip << " (" << utf8(p.fallback) << ")";
        }
        model_->SetToolTip(wxString::Format(_("Hamlib model %d"), m->id));
    }
    backend_->SetToolTip(tip);
    check();
}

radio::RigSettings SettingsDialog::rig() const
{
    radio::RigSettings r;
    r.source = useHamlib_->GetValue()    ? radio::RigSource::Hamlib
               : useRigctld_->GetValue() ? radio::RigSource::Rigctld
                                         : radio::RigSource::None;
    r.rigctldHost = typed(rigctldHost_);
    if (r.rigctldHost.empty()) r.rigctldHost = "127.0.0.1";
    r.rigctldPort = rigctldPort_->GetValue();
    const rig::Model* m = pickedModel();
    r.model = m != nullptr ? m->id : unknownModel_;
    r.port = typed(port_);
    r.baud = BAUDS[std::max(0, baud_->GetSelection())];
    r.dataBits = DATA_BITS[std::max(0, dataBits_->GetSelection())];
    r.stopBits = STOP_BITS[std::max(0, stopBits_->GetSelection())];
    r.parity = valueAt(PARITIES, parity_);
    r.handshake = valueAt(HANDSHAKES, handshake_);
    r.dtr = valueAt(LINES, dtr_);
    r.rts = valueAt(LINES, rts_);
    r.backendConf = std::string(backend_->GetValue().Strip(wxString::both).utf8_str());
    r.pollSeconds = poll_->GetValue();
    r.keyRig = keyRig_->GetValue();
    r.swrTrip = swrTrip_->GetValue();
    r.earFilters = earFilters_->GetValue();
    r.ptt = valueAt(PTTS, ptt_);
    r.pttPort = typed(pttPort_);
    return r;
}

void SettingsDialog::test()
{
    radio::RigSettings r = rig();
    std::string open = openRig_ ? openRig_(r) : std::string();
    if (!open.empty())
    {
        testResult_->SetLabel(utf8(open.substr(0, open.find('\n'))));
        testResult_->SetToolTip(utf8(open));
        return;
    }
    // A test only reads: it never keys, and names no PTT line.
    r.keyRig = false;
    testRig_ = std::make_unique<rig::HamlibRig>();
    testRig_->start(r);
    testTicks_ = 0;
    testResult_->SetForegroundColour(secondaryText());
    testResult_->SetLabel(_("Opening the rig..."));
    testResult_->SetToolTip(wxString());
    testButton_->Disable();
    testTimer_.Start(200);
}

void SettingsDialog::onTestTimer(wxTimerEvent& event)
{
    if (&event.GetTimer() == &rigctldTimer_)
    {
        onRigctldTimer();
        return;
    }
    if (&event.GetTimer() == &txLevelTimer_)
    {
        sendTxLevel();
        return;
    }
    if (&event.GetTimer() == &voiceTimer_)
    {
        onVoiceTimer();
        return;
    }
    if (!testRig_) return;
    rig::HamlibRig::Status s = testRig_->status();
    bool done = false;
    wxString result;
    if (s.open && s.hz)
    {
        std::string band = radio::bandOf(*s.hz);
        result = utf8(subst(tr("{0} answered: {1}"), {s.rig, radio::formatMHz(*s.hz) + (band.empty() ? "" : ", " + band)}));
        testResult_->SetForegroundColour(goodText());
        done = true;
    }
    else if (!s.open && !s.problem.empty())
    {
        result = utf8(s.problem.substr(0, s.problem.find(tr("; trying again"))));
        testResult_->SetForegroundColour(badText());
        done = true;
    }
    else if (++testTicks_ > 75)
    {
        result = _("No answer in 15 s");
        testResult_->SetForegroundColour(badText());
        done = true;
    }
    if (!done) return;
    testTimer_.Stop();
    testRig_->stop();
    testRig_.reset();
    testResult_->SetLabel(result);
    testResult_->SetToolTip(result);
    testButton_->Enable(useHamlib_->GetValue());
}

void SettingsDialog::testRigctld()
{
    radio::RigSettings r = rig();
    // A connection of its own, as the window's is: rigctld takes several.
    rigctldProbe_ = std::make_unique<RigConnection>(nullptr);
    rigctldProbe_->start(r.rigctldHost, r.rigctldPort);
    rigctldTicks_ = 0;
    rigctldResult_->SetForegroundColour(secondaryText());
    rigctldResult_->SetLabel(wxString::Format(_("Connecting to rigctld at %s..."), utf8(rigctldProbe_->address())));
    rigctldResult_->SetToolTip(wxString());
    rigctldTest_->Disable();
    rigctldTimer_.Start(200);
}

void SettingsDialog::onRigctldTimer()
{
    if (!rigctldProbe_) return;
    RigConnection& probe = *rigctldProbe_;
    std::string result;
    bool good = false;
    if (probe.up() && probe.dialHz())
    {
        uint64_t hz = *probe.dialHz();
        std::string band = radio::bandOf(hz);
        std::vector<std::string> meters;
        if (probe.readsAlc()) meters.push_back("ALC");
        if (probe.readsSwr()) meters.push_back("SWR");
        if (probe.readsPower()) meters.push_back(tr("power"));
        std::string reports = meters.empty() ? tr("no transmit meters") : listOf(meters);
        result = subst(tr("rigctld at {0} answered: {1}; the rig reports {2}"),
                       {probe.connectedTo(), radio::formatMHz(hz) + (band.empty() ? "" : ", " + band), reports})
                 + (probe.vfoMode() ? tr(" (rigctld started with --vfo)") : std::string());
        good = true;
    }
    else if (probe.up() && !probe.problem().empty())
    {
        result = subst(tr("Connected to {0}, but {1}"), {probe.connectedTo(), probe.problem()});
    }
    else if (probe.failed())
    {
        result = probe.error();
        if (!result.empty()) result[0] = (char)std::toupper((unsigned char)result[0]);
    }
    else if (++rigctldTicks_ > 50)
    {
        result = probe.up() ? subst(tr("Connected to {0}, but rigctld didn't tell the frequency in 10 s"), {probe.connectedTo()})
                            : tr("No answer from rigctld in 10 s");
    }
    else
    {
        return;
    }
    rigctldTimer_.Stop();
    rigctldProbe_.reset();
    rigctldResult_->SetForegroundColour(good ? goodText() : badText());
    rigctldResult_->SetLabel(utf8(result));
    rigctldResult_->SetToolTip(utf8(result));
    rigctldTest_->Enable(useRigctld_->GetValue());
}

//-------------------------------------------------------------------------
// Voice
//-------------------------------------------------------------------------

//-------------------------------------------------------------------------
// Spotting
//-------------------------------------------------------------------------

wxWindow* SettingsDialog::spottingPage(wxNotebook* book, const StationPrefs& prefs)
{
    auto* page = new wxPanel(book);
    auto quiet = [this](wxWindow* parent, const wxString& text) {
        auto* t = new wxStaticText(parent, wxID_ANY, text);
        t->SetForegroundColour(secondaryText());
        t->Wrap(FromDIP(560));
        return t;
    };

    auto* report = new wxStaticBoxSizer(wxVERTICAL, page, "PSKReporter");
    wxWindow* box = report->GetStaticBox();
    spotReport_ = new wxCheckBox(box, wxID_ANY, _("Report the stations I hear to PSKReporter"));
    spotReport_->SetValue(prefs.spotReport);
    spotReport_->SetToolTip(_("Every Data2G station Ragtime decodes is reported to pskreporter.info, at most once an "
                            "hour per band, in one batch every 5 to 6 minutes, as WSJT-X and fldigi do. The mode "
                            "shows as DATA2G, and Ragtime as the software."));
    report->Add(spotReport_, 0, wxALL, 6);
    report->Add(quiet(box, _("Your callsign, your locator and the stations you hear, with their frequency, S/N and "
                           "square, are published on pskreporter.info for anyone to see. Never what anyone said.")),
                0, wxLEFT | wxRIGHT | wxBOTTOM, 6);
    spotFourChar_ = new wxCheckBox(box, wxID_ANY, _("Send only the first four characters of my locator"));
    spotFourChar_->SetValue(prefs.spotFourCharLocator);
    spotFourChar_->SetToolTip(_("CN87 instead of CN87ux: about 100 by 200 km instead of 5 by 10. Other stations' "
                              "locators are always sent as four characters."));
    report->Add(spotFourChar_, 0, wxLEFT | wxRIGHT | wxBOTTOM, 6);
    auto* antennaRow = new wxBoxSizer(wxHORIZONTAL);
    antennaRow->Add(new wxStaticText(box, wxID_ANY, _("Antenna")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    spotAntenna_ = new wxTextCtrl(box, wxID_ANY, wxString::FromUTF8(prefs.spotAntenna));
    spotAntenna_->SetHint(_("optional, such as EFHW at 30 ft"));
    spotAntenna_->SetMaxLength(64);
    antennaRow->Add(spotAntenna_, 1, wxALIGN_CENTER_VERTICAL);
    report->Add(antennaRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);

    auto* feed = new wxStaticBoxSizer(wxVERTICAL, page, _("Who hears me"));
    box = feed->GetStaticBox();
    spotFeed_ = new wxCheckBox(box, wxID_ANY, _("Show who hears me, from PSKReporter's live feed"));
    spotFeed_->SetValue(prefs.spotFeed);
    spotFeed_->SetToolTip(_("Ragtime listens to mqtt.pskreporter.info for spots of your callsign. A station that "
                          "reports hearing your Data2G bursts goes into the path log and Recent work, even if it "
                          "never sends a burst back. The feed learns your callsign and address from the "
                          "subscription."));
    feed->Add(spotFeed_, 0, wxALL, 6);
    feed->Add(quiet(box, _("Data from PSK Reporter by Philip Gladstone. Live spots from mqtt.pskreporter.info by "
                         "Tom Fanning M0LTE.")),
              0, wxLEFT | wxRIGHT | wxBOTTOM, 6);

    spotNeeds_ = new wxStaticText(page, wxID_ANY, "");
    spotNeeds_->SetForegroundColour(badText());
    spotStatus_ = new wxStaticText(page, wxID_ANY, "");
    spotStatus_->SetForegroundColour(secondaryText());

    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(report, 0, wxEXPAND | wxALL, 6);
    sizer->Add(feed, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);
    sizer->Add(spotNeeds_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);
    sizer->Add(spotStatus_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);
    page->SetSizer(sizer);
    return page;
}

void SettingsDialog::setSpotStatus(const std::string& status)
{
    spotStatus_->SetLabel(wxString::FromUTF8(status));
    spotStatus_->Wrap(FromDIP(560));
    spotStatus_->GetParent()->Layout();
}

wxWindow* SettingsDialog::voicePage(wxNotebook* book, const StationPrefs& prefs)
{
    auto* page = new wxPanel(book);
    rememberedRadio_ = loadVoiceRadioCards();
    // The saved picks, until the audio says what is there.
    microphoneNames_ = {""};
    speakerNames_ = {""};
    if (!prefs.voice.microphone.empty()) microphoneNames_.push_back(prefs.voice.microphone);
    if (!prefs.voice.speaker.empty()) speakerNames_.push_back(prefs.voice.speaker);

    auto* mic = new wxStaticBoxSizer(wxVERTICAL, page, _("Microphone"));
    wxWindow* box = mic->GetStaticBox();
    microphone_ = new wxChoice(box, wxID_ANY);
    microphone_->Append(_("System default"));
    if (!prefs.voice.microphone.empty()) microphone_->Append(utf8(prefs.voice.microphone));
    microphone_->SetSelection(microphone_->GetCount() - 1);
    microphone_->SetMinSize(wxSize(FromDIP(340), -1));
    microphone_->SetToolTip(_("Your microphone, for voice messages. The radio's sound card is never offered: Ragtime "
                            "never records the band as your voice."));
    microphoneTest_ = new wxButton(box, wxID_ANY, _("Test"));
    microphoneTest_->SetToolTip(_("Records three seconds, says how the level suits sotto, and plays them back on the "
                                "speaker below. Say a sentence as you would on the air."));
    level_ = new wxGauge(box, wxID_ANY, 60, wxDefaultPosition, wxSize(-1, FromDIP(10)));
    level_->SetToolTip(_("The microphone's loudest 10 ms, from -60 to 0 dBFS, while it tests"));
    microphoneStatus_ = new wxStaticText(box, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
    auto* micRow = new wxBoxSizer(wxHORIZONTAL);
    micRow->Add(microphone_, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    micRow->Add(microphoneTest_, 0, wxALIGN_CENTER_VERTICAL);
    mic->Add(micRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);
    mic->Add(level_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);
    mic->Add(microphoneStatus_, 0, wxEXPAND | wxALL, 6);

    auto* spk = new wxStaticBoxSizer(wxVERTICAL, page, _("Speaker"));
    box = spk->GetStaticBox();
    speaker_ = new wxChoice(box, wxID_ANY);
    speaker_->Append(_("System default"));
    if (!prefs.voice.speaker.empty()) speaker_->Append(utf8(prefs.voice.speaker));
    speaker_->SetSelection(speaker_->GetCount() - 1);
    speaker_->SetMinSize(wxSize(FromDIP(340), -1));
    speaker_->SetToolTip(_("Where voice messages play. The radio's sound card is never offered: Ragtime never plays "
                         "to the radio."));
    speakerTest_ = new wxButton(box, wxID_ANY, _("Test"));
    speakerTest_->SetToolTip(_("Plays a short chime"));
    volume_ = new wxSlider(box, wxID_ANY, (int)std::lround(prefs.voice.volumeDb), (int)VOICE_VOLUME_MIN_DB,
                           (int)VOICE_VOLUME_MAX_DB);
    volume_->SetToolTip(_("The voice messages' volume, in dB; 0 plays them as they came"));
    volumeLabel_ = new wxStaticText(box, wxID_ANY, "+00 dB");
    volumeLabel_->SetMinSize(volumeLabel_->GetBestSize());
    speakerStatus_ = new wxStaticText(box, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
    auto* spkRow = new wxBoxSizer(wxHORIZONTAL);
    spkRow->Add(speaker_, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    spkRow->Add(speakerTest_, 0, wxALIGN_CENTER_VERTICAL);
    auto* volumeRow = new wxBoxSizer(wxHORIZONTAL);
    volumeRow->Add(new wxStaticText(box, wxID_ANY, _("Volume")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    volumeRow->Add(volume_, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    volumeRow->Add(volumeLabel_, 0, wxALIGN_CENTER_VERTICAL);
    spk->Add(spkRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);
    spk->Add(volumeRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);
    spk->Add(speakerStatus_, 0, wxEXPAND | wxALL, 6);

    auto* radio = new wxStaticBoxSizer(wxVERTICAL, page, _("Left out: the radio's sound card"));
    box = radio->GetStaticBox();
    auto* why = new wxStaticText(box, wxID_ANY,
                                 _("Every card data2g-host records from or plays to is the radio's, with its other "
                                 "half, and is remembered for when data2g-host isn't running."));
    why->SetForegroundColour(secondaryText());
    why->Wrap(FromDIP(460));
    radioCards_ = new wxStaticText(box, wxID_ANY, "");
    forgetRadio_ = new wxButton(box, wxID_ANY, _("Forget"));
    forgetRadio_->SetToolTip(_("Forgets the cards remembered from before, for a radio you no longer use. The ones "
                             "data2g-host uses now stay left out."));
    auto* cardsRow = new wxBoxSizer(wxHORIZONTAL);
    cardsRow->Add(radioCards_, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    cardsRow->Add(forgetRadio_, 0, wxALIGN_TOP);
    radio->Add(why, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);
    radio->Add(cardsRow, 0, wxEXPAND | wxALL, 6);

    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(mic, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 12);
    sizer->Add(spk, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 12);
    sizer->Add(radio, 0, wxEXPAND | wxALL, 12);
    page->SetSizer(sizer);

    auto showVolume = [this] {
        const int dB = volume_->GetValue();
        volumeLabel_->SetLabel(wxString::Format("%+d dB", dB));
        if (voice_) voice_->setVolume(voiceGain(dB));
    };
    showVolume();
    volume_->Bind(wxEVT_SLIDER, [showVolume](wxCommandEvent&) { showVolume(); });
    microphone_->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
        if (voice_) voice_->chooseMicrophone(pickedMicrophone());
    });
    speaker_->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
        if (voice_) voice_->chooseSpeaker(pickedSpeaker());
    });
    microphoneTest_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { testMicrophone(); });
    speakerTest_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { testSpeaker(); });
    forgetRadio_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        rememberedRadio_.clear();
        saveVoiceRadioCards(rememberedRadio_);
        if (voice_) voice_->forgetRadio();
    });
    microphoneTest_->Disable();
    speakerTest_->Disable();
    forgetRadio_->Disable();
    microphoneStatus_->SetForegroundColour(secondaryText());
    microphoneStatus_->SetLabel(_("Looking for the sound cards..."));
    return page;
}

void SettingsDialog::startVoice()
{
    if (voice_) return;
    voice_ = audio::makeVoiceAudio();
    voice_->start(nullptr, rememberedRadio_);
    voice_->chooseMicrophone(pickedMicrophone());
    voice_->chooseSpeaker(pickedSpeaker());
    voice_->setVolume(voiceGain(volume_->GetValue()));
    voiceTimer_.Start(100);
}

std::string SettingsDialog::pickedMicrophone() const
{
    const int i = microphone_->GetSelection();
    return i >= 0 && (size_t)i < microphoneNames_.size() ? microphoneNames_[(size_t)i] : std::string();
}

std::string SettingsDialog::pickedSpeaker() const
{
    const int i = speaker_->GetSelection();
    return i >= 0 && (size_t)i < speakerNames_.size() ? speakerNames_[(size_t)i] : std::string();
}

namespace
{

// A dropdown's entries: the default, the devices, and the pick if it is
// gone or the radio's, so it is never lost by opening Settings.
void fillDevices(wxChoice* choice, std::vector<std::string>& names, const std::vector<ear::GraphNode>& devices,
                 const voice::Devices& all, const std::string& picked)
{
    choice->Freeze();
    choice->Clear();
    names.clear();
    choice->Append(_("System default"));
    names.push_back("");
    int selection = 0;
    for (const ear::GraphNode& n : devices)
    {
        if (n.name == picked) selection = (int)names.size();
        choice->Append(utf8(voice::label(n)));
        names.push_back(n.name);
    }
    if (!picked.empty() && selection == 0)
    {
        wxString text = wxString::Format(_("%s  (not plugged in)"), utf8(picked));
        for (const voice::RadioCard& r : all.radio)
            if (r.node.name == picked) text = wxString::Format(_("%s  (the radio's: refused)"), utf8(voice::label(r.node)));
        selection = (int)names.size();
        choice->Append(text);
        names.push_back(picked);
    }
    choice->SetSelection(selection);
    choice->Thaw();
}

std::string radioLine(const voice::RadioCard& r)
{
    std::string why;
    if (r.inUse)
        why = r.input ? tr("data2g-host records from it") : tr("data2g-host plays to it");
    else if (r.sameCard)
        why = tr("on the card data2g-host uses");
    else if (r.remembered)
        why = tr("data2g-host used it before");
    else
        why = tr("the other half of data2g-host's card");
    return subst(r.input ? tr("{0}, input: {1}") : tr("{0}, output: {1}"), {voice::label(r.node), why});
}

} // namespace

void SettingsDialog::showVoiceDevices(const audio::VoiceStatus& status)
{
    // Refilled only when what they show changes, so an open list stays put.
    std::string key;
    for (const ear::GraphNode& n : status.devices.microphones) key += "m" + n.name + "\n";
    for (const ear::GraphNode& n : status.devices.speakers) key += "s" + n.name + "\n";
    for (const voice::RadioCard& r : status.devices.radio)
        key += "r" + r.node.name + (r.inUse ? "1" : "0") + (r.remembered ? "1" : "0") + "\n";
    if (key == shownDevices_) return;
    shownDevices_ = key;
    fillDevices(microphone_, microphoneNames_, status.devices.microphones, status.devices, pickedMicrophone());
    fillDevices(speaker_, speakerNames_, status.devices.speakers, status.devices, pickedSpeaker());
    std::string lines;
    bool remembered = false;
    for (const voice::RadioCard& r : status.devices.radio)
    {
        lines += (lines.empty() ? "" : "\n") + radioLine(r);
        remembered = remembered || (r.remembered && !r.inUse && !r.sameCard);
    }
    if (lines.empty()) lines = tr("None seen yet: start data2g-host and it is found");
    radioCards_->SetLabel(utf8(lines));
    radioCards_->SetForegroundColour(status.devices.radio.empty() ? secondaryText() : GetForegroundColour());
    forgetRadio_->Enable(remembered || !rememberedRadio_.empty());
    radioCards_->GetParent()->GetParent()->Layout();
    Layout();
}

void SettingsDialog::onVoiceTimer()
{
    if (!voice_) return;
    const audio::VoiceStatus status = voice_->status();
    if (!status.available)
    {
        microphoneStatus_->SetForegroundColour(badText());
        microphoneStatus_->SetLabel(utf8(status.problem.empty() ? tr("Connecting...") : status.problem));
        speakerStatus_->SetLabel("");
        microphoneTest_->Disable();
        speakerTest_->Disable();
        return;
    }
    showVoiceDevices(status);
    const std::vector<std::string> remembered = voice::rememberRadio(rememberedRadio_, status.devices.radioNow);
    if (remembered != rememberedRadio_)
    {
        rememberedRadio_ = remembered;
        saveVoiceRadioCards(rememberedRadio_);
    }

    if (voiceTest_ == VoiceTest::Recording)
    {
        if (status.microphonePermissionPending)
        {
            // The OS prompt can stay open indefinitely. Count the test
            // from approval rather than expiring while the user reads it.
            voiceTestMs_ = steadyMs();
            microphoneTest_->SetLabel(_("Waiting for permission"));
            microphoneStatus_->SetLabel(_("Allow microphone access in the macOS prompt to begin the test"));
            return;
        }
        // The meter: the loudest 10 ms since it last looked.
        double loudest = -120.0;
        bool done = steadyMs() - voiceTestMs_ >= MIC_TEST_MS;
        {
            std::lock_guard<std::mutex> lock(testMutex_);
            const std::size_t step = testRate_ > 0 ? (std::size_t)testRate_ / 100 : 0;
            for (std::size_t at = testLevelFrom_; step > 0 && at + step <= testSamples_.size(); at += step)
            {
                double sum = 0;
                for (std::size_t i = at; i < at + step; i++) sum += (double)testSamples_[i] * testSamples_[i];
                loudest = std::max(loudest, sum > 1e-12 ? 10.0 * std::log10(sum / (double)step) : -120.0);
                testLevelFrom_ = at + step;
            }
        }
        if (loudest > -120.0) level_->SetValue(std::max(0, std::min(60, (int)std::lround(loudest + 60.0))));
        const int left = (int)((MIC_TEST_MS - (steadyMs() - voiceTestMs_) + 999) / 1000);
        microphoneTest_->SetLabel(wxString::Format(_("Recording %d"), std::max(1, left)));
        if (!status.microphoneProblem.empty())
        {
            voiceTestResult_ = status.microphoneProblem;
            done = true;
        }
        if (done) finishVoiceTest();
    }
    else if (voiceTest_ == VoiceTest::Playing)
    {
        const int finished = testFinished_.load();
        if (finished >= 0)
        {
            voiceTest_ = VoiceTest::None;
            microphoneTest_->SetLabel(_("Test"));
            const audio::VoiceStatus after = voice_->status();
            if (finished == 0 && !after.speakerProblem.empty())
            {
                speakerStatus_->SetForegroundColour(badText());
                speakerStatus_->SetLabel(utf8(after.speakerProblem));
            }
        }
    }

    if (voiceTest_ == VoiceTest::None)
    {
        level_->SetValue(0);
        microphoneTest_->SetLabel(_("Test"));
        if (!voiceTestResult_.empty())
        {
            microphoneStatus_->SetLabel(utf8(voiceTestResult_));
        }
        else
        {
            microphoneStatus_->SetForegroundColour(status.microphone.usable() ? secondaryText() : badText());
            microphoneStatus_->SetLabel(utf8(voice::describe(status.microphone, true)));
        }
        if (speakerStatus_->GetForegroundColour() != badText() || status.speaker.usable())
        {
            speakerStatus_->SetForegroundColour(status.speaker.usable() ? secondaryText() : badText());
            speakerStatus_->SetLabel(utf8(voice::describe(status.speaker, false)));
        }
    }
    microphoneTest_->Enable(voiceTest_ == VoiceTest::None && status.microphone.usable() && status.speaker.usable());
    speakerTest_->Enable(voiceTest_ == VoiceTest::None && status.speaker.usable());
    microphone_->Enable(voiceTest_ == VoiceTest::None);
    speaker_->Enable(voiceTest_ == VoiceTest::None);
}

void SettingsDialog::testMicrophone()
{
    if (!voice_ || voiceTest_ != VoiceTest::None) return;
    {
        std::lock_guard<std::mutex> lock(testMutex_);
        testSamples_.clear();
        testRate_ = 0;
        testLevelFrom_ = 0;
    }
    voiceTestResult_.clear();
    voice_->listen([this](const float* samples, std::size_t n, int rate) {
        std::lock_guard<std::mutex> lock(testMutex_);
        // Three seconds and a little, never more.
        if (testSamples_.size() > (std::size_t)rate * 4) return;
        testSamples_.insert(testSamples_.end(), samples, samples + n);
        testRate_ = rate;
    });
    voiceTest_ = VoiceTest::Recording;
    voiceTestMs_ = steadyMs();
    microphoneStatus_->SetForegroundColour(secondaryText());
    microphoneStatus_->SetLabel(_("Say a sentence, as you would on the air..."));
    onVoiceTimer();
}

void SettingsDialog::finishVoiceTest()
{
    voice_->stopListening();
    std::vector<float> samples;
    int rate = 0;
    {
        std::lock_guard<std::mutex> lock(testMutex_);
        samples.swap(testSamples_);
        rate = testRate_;
    }
    if (rate <= 0 || samples.empty())
    {
        if (voiceTestResult_.empty()) voiceTestResult_ = tr("Nothing came from the microphone");
        microphoneStatus_->SetForegroundColour(badText());
        voiceTest_ = VoiceTest::None;
        return;
    }
    const voice::MicCheck check = voice::checkMicrophone(samples.data(), samples.size(), rate);
    voiceTestResult_ = check.summary();
    const bool good = check.verdict == voice::MicCheck::Verdict::Good && !check.noisy;
    const bool bad = check.verdict == voice::MicCheck::Verdict::Silent ||
                     check.verdict == voice::MicCheck::Verdict::TooQuiet ||
                     check.verdict == voice::MicCheck::Verdict::TooLoud;
    microphoneStatus_->SetForegroundColour(good ? goodText() : bad ? badText() : GetForegroundColour());
    microphoneStatus_->SetLabel(utf8(voiceTestResult_));
    microphoneTest_->SetLabel(_("Playing back"));
    testFinished_ = -1;
    voiceTest_ = VoiceTest::Playing;
    voice_->play(std::move(samples), rate, [this](bool played) { testFinished_ = played ? 1 : 0; });
}

void SettingsDialog::testSpeaker()
{
    if (!voice_ || voiceTest_ != VoiceTest::None) return;
    testFinished_ = -1;
    voiceTest_ = VoiceTest::Playing;
    speakerStatus_->SetForegroundColour(secondaryText());
    voice_->play(voice::testChime(8000), 8000, [this](bool played) { testFinished_ = played ? 1 : 0; });
    onVoiceTimer();
}

//-------------------------------------------------------------------------
// Both
//-------------------------------------------------------------------------

void SettingsDialog::sendTxLevel()
{
    if (!sentTxLevel_ || !setTxLevel_ || !txLevel_->IsEnabled()) return;
    double dB = txLevel_->GetValue();
    if (std::fabs(dB - *sentTxLevel_) < 0.05) return;
    sentTxLevel_ = dB;
    setTxLevel_(dB);
}

void SettingsDialog::finishTxLevel(bool ok)
{
    txLevelTimer_.Stop();
    if (ok)
    {
        sendTxLevel();
        return;
    }
    if (!hostTxLevel_ || !sentTxLevel_ || !setTxLevel_ || std::fabs(*sentTxLevel_ - *hostTxLevel_) < 0.05) return;
    sentTxLevel_ = hostTxLevel_;
    setTxLevel_(*hostTxLevel_);
}

bool SettingsDialog::saveLanguage() const
{
    const std::vector<LanguageChoice> languages = languageChoices();
    const int picked = language_->GetSelection();
    if (picked < 0 || (size_t)picked >= languages.size()) return false;
    const std::string code = languages[(size_t)picked].code;
    if (code == loadString(keys::LANGUAGE, "")) return false;
    saveString(keys::LANGUAGE, code);
    return true;
}

StationPrefs SettingsDialog::prefs() const
{
    StationPrefs p;
    p.callsign = protocol::normalCallsign(typed(callsign_));
    p.locator = globus::tidyLocator(typed(locator_));
    p.gpsdPoll = gpsdPoll_->GetValue();
    // Half typed and then left to gpsd: the one there was.
    if (p.gpsdPoll && p.locator.empty()) p.locator = givenLocator_;
    // Not polling, boxes that make no address aren't refused: gpsd's own.
    p.gpsdAddress = gpsdAddress().value_or(radio::GpsdAddress{radio::GPSD_HOST}).name();
    p.gpsdMinutes = gpsdMinutes_->GetValue();
    p.host = typed(host_);
    if (p.host.empty()) p.host = "127.0.0.1";
    p.kissPort = kissPort_->GetValue();
    p.commandPort = commandPort_->GetValue();
    p.plainFrameBytes = plainBytes_->GetValue();
    p.plainFrameSeconds = plainSeconds_->GetValue();
    p.receivedFolder = std::string(received_->GetPath().Strip(wxString::both).utf8_str());
    wxStringTokenizer words(autoAccept_->GetValue(), ", ;");
    while (words.HasMoreTokens())
    {
        std::string call = protocol::normalCallsign(std::string(words.GetNextToken().utf8_str()));
        if (!call.empty()) p.autoAccept.push_back(call);
    }
    p.sealChat = sealChat_;
    p.answerRollCalls = answerRollCalls_->GetValue();
    p.qrtOnClose = qrtOnClose_->GetValue();
    p.askQsy = askQsy_->GetValue();
    p.notifyBroadcast = notifyBroadcast_->GetValue();
    p.picturesAsTheyCome = pictures_->GetValue();
    p.slowRepairMinutes = slowRepair_->GetValue();
    int floor = repairFloor_->GetSelection();
    p.repairFloor = floor > 0 && (size_t)floor < floorModes_.size() ? floorModes_[(size_t)floor] : std::string();
    p.repairCap = repairCap_->GetValue();
    p.repairCapMinutes = repairCapMinutes_->GetValue();
    p.seatOn = seatOn_->GetValue();
    p.seatPort = seatPort_->GetValue();
    if (controlOn_ != nullptr) p.controlSocketOn = controlOn_->GetValue();
    p.rig = rig();
    p.usSegmentsOnly = p.readsDial() && usSegmentsOnly_->GetValue();
    p.voice.microphone = pickedMicrophone();
    p.voice.speaker = pickedSpeaker();
    p.voice.volumeDb = volume_->GetValue();
    p.spotReport = spotReport_->GetValue();
    p.spotFeed = spotFeed_->GetValue();
    p.spotFourCharLocator = spotFourChar_->GetValue();
    p.spotAntenna = typed(spotAntenna_);
    return p;
}

void SettingsDialog::check()
{
    dataPort_->SetLabel(wxString::Format(_("Session data on %d"), commandPort_->GetValue() + 1));
    repairCapMinutes_->Enable(repairCap_->GetValue());

    bool rigctld = useRigctld_->GetValue();
    bool hamlib = useHamlib_->GetValue();
    rigctldHost_->Enable(rigctld);
    rigctldPort_->Enable(rigctld);
    rigctldTest_->Enable(rigctld && !rigctldProbe_);
    const rig::Model* m = pickedModel();
    radio::PortType port = m != nullptr ? m->port : radio::PortType::Serial;
    maker_->Enable(hamlib);
    model_->Enable(hamlib);
    port_->Enable(hamlib && port != radio::PortType::None);
    port_->SetHint(port == radio::PortType::Network ? "host:port" : port == radio::PortType::None ? "" : "/dev/ttyUSB0");
    for (wxWindow* w : serial_) w->Enable(hamlib && port == radio::PortType::Serial);
    backend_->Enable(hamlib);
    poll_->Enable(hamlib);
    testButton_->Enable(hamlib && !testRig_);
    keyRig_->Enable(hamlib);
    earFilters_->Enable(hamlib || rigctld);
    swrTrip_->Enable(hamlib || rigctld);
    bool keying = hamlib && keyRig_->GetValue();
    for (wxWindow* w : keying_) w->Enable(keying);
    radio::PttMethod ptt = valueAt(PTTS, ptt_);
    pttPort_->Enable(keying && (ptt == radio::PttMethod::Dtr || ptt == radio::PttMethod::Rts));
    // The segment check needs the dial.
    usSegmentsOnly_->Enable(rigctld || hamlib);
    // gpsd has the locator while it is polled.
    const bool polling = gpsdPoll_->GetValue();
    const bool gpsdFound = gpsdAddress().has_value();
    locator_->Enable(!polling);
    gpsdMinutes_->Enable(polling);
    gpsdGet_->Enable(gpsdFound && !(gpsd_ && gpsd_->asking()));
    // Spotting needs the callsign, the locator and the dial.
    bool reporting = spotReport_->GetValue();
    spotFourChar_->Enable(reporting);
    spotAntenna_->Enable(reporting);
    std::string needs;
    if (reporting || spotFeed_->GetValue())
    {
        std::vector<std::string> missing;
        if (protocol::normalCallsign(typed(callsign_)).empty()) missing.push_back(tr("your callsign (Station)"));
        if (globus::tidyLocator(typed(locator_)).empty())
            missing.push_back(polling ? tr("your position from gpsd (Station)") : tr("your locator (Station)"));
        if (reporting && !rigctld && !hamlib) missing.push_back(tr("the dial, from rigctld or Hamlib (Rig)"));
        if (!missing.empty()) needs = subst(tr("Waiting for {0}."), {listOf(missing)});
    }
    if (spotNeeds_->GetLabel() != wxString::FromUTF8(needs))
    {
        spotNeeds_->SetLabel(wxString::FromUTF8(needs));
        spotNeeds_->Wrap(FromDIP(560));
        spotNeeds_->GetParent()->Layout();
    }

    wxString problem;
    std::string call = typed(callsign_);
    std::string locator = typed(locator_);
    if (!call.empty() && protocol::normalCallsign(call).empty())
        problem = _("A callsign is letters, digits, / and -, at most 10 characters.");
    else if (!polling && !locator.empty() && globus::tidyLocator(locator).empty())
        problem = _("A locator is 4 or 6 characters, such as CN87 or CN87ux.");
    else if (polling && !gpsdFound)
        problem = _("gpsd's address is a name or an address, such as 127.0.0.1, and its port a number, such as 2947.");
    wxStringTokenizer words(autoAccept_->GetValue(), ", ;");
    while (problem.empty() && words.HasMoreTokens())
    {
        wxString word = words.GetNextToken();
        if (protocol::normalCallsign(std::string(word.utf8_str())).empty())
            problem = wxString::Format(_("\"%s\" isn't a callsign: list the stations separated by spaces."), word);
    }
    if (problem.empty() && hamlib)
    {
        std::string why;
        if (m == nullptr && unknownModel_ == 0)
            why = tr("Pick the rig.");
        else
            radio::hamlibConf(rig(), port, why);
        problem = utf8(why);
    }
    problem_->SetLabel(problem);
    if (wxWindow* ok = FindWindow(wxID_OK)) ok->Enable(problem.empty());
    Layout();
}

std::optional<radio::GpsdAddress> SettingsDialog::gpsdAddress() const
{
    return radio::gpsdAddress(typed(gpsdHost_), typed(gpsdPort_));
}

void SettingsDialog::askGpsd()
{
    std::optional<radio::GpsdAddress> address = gpsdAddress();
    if (!address) return;
    if (!gpsd_)
        gpsd_ = std::make_unique<GpsdClient>(
            [this](const std::optional<globus::LatLon>& fix, const std::string& why) { onGpsd(fix, why); });
    gpsd_->start(*address);
    gpsdGet_->Disable();
    showGpsd(utf8(subst(tr("Asking gpsd at {0}..."), {address->name()})), secondaryText());
}

void SettingsDialog::onGpsd(const std::optional<globus::LatLon>& fix, const std::string& why)
{
    if (fix)
    {
        std::string locator = radio::locatorAt(*fix, typed(locator_));
        locator_->SetValue(utf8(locator));
        showGpsd(utf8(subst(tr("gpsd answered: {0}"), {locator})), goodText());
    }
    else
    {
        std::string said = why;
        if (!said.empty()) said[0] = (char)std::toupper((unsigned char)said[0]);
        showGpsd(utf8(said), badText());
    }
    check();
}

void SettingsDialog::setGpsdStatus(const std::string& status, bool good)
{
    showGpsd(utf8(status), good ? secondaryText() : badText());
}

void SettingsDialog::showGpsd(const wxString& text, const wxColour& colour)
{
    gpsdStatus_->SetForegroundColour(colour);
    gpsdStatus_->SetLabel(text);
    // Cut short when it is longer than the line has room for.
    gpsdStatus_->SetToolTip(text);
}

bool SettingsDialog::TransferDataFromWindow()
{
    return problem_->GetLabel().empty();
}
