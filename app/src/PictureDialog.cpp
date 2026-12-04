#include "Language.h"
#include "PictureDialog.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <wx/button.h>
#include <wx/choice.h>
#include <wx/colour.h>
#include <wx/filedlg.h>
#include <wx/filename.h>
#include <wx/msgdlg.h>
#include <wx/panel.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/slider.h>
#include <wx/spinctrl.h>
#include <wx/stattext.h>
#include <wx/time.h>
#include <wx/utils.h>

#include "ArrivalBar.h"
#include "Html.h"
#include "PictureView.h"
#include "PicturePreview.h"
#include "Pictures.h"
#include "Prefs.h"
#include "ragtime/broadcast/Airtime.h"
#include "ragtime/files/FileRows.h"
#include "ragtime/gearbox/Gearbox.h"
#include "ragtime/image/CoolChic.h"

namespace picture = ragtime::picture;

namespace
{

wxString utf8(const std::string& text)
{
    return wxString::FromUTF8(text);
}

std::string bytesText(uint64_t bytes)
{
    return subst(trn("{0} byte", "{0} bytes", (unsigned long)bytes), {ragtime::files::groupedNumber(bytes)});
}

std::string secondsText(double seconds)
{
    return ragtime::gearbox::formatDuration(seconds);
}

// The preview's room: the dialog fits a 1366 × 768 screen, with the
// progress bar and its scale under the picture (224 high since the Codec
// row came, 2026-10-29).
const wxSize PREVIEW_DIP(480, 224);

} // namespace

PictureDialog::PictureDialog(wxWindow* parent, const PictureTarget& target, const std::string& path, bool onTop,
                             std::function<void(PictureDialog&)> onSend, std::function<void()> onClosed)
    // A frame, not a modal dialog (Jeff, 2026-11-15): the main window
    // stays in use while a picture is made, Cool-chic's minutes included.
    // Above the main window only with View > Keep tool windows on top, as
    // the other tool windows.
    : wxFrame(parent, wxID_ANY,
              // What the preview shows (Jeff, 2026-10-29).
              _("Reception Preview"),
              wxDefaultPosition, wxDefaultSize, wxDEFAULT_FRAME_STYLE | (onTop ? wxFRAME_FLOAT_ON_PARENT : 0))
    , target_(target)
    , onSend_(std::move(onSend))
    , onClosed_(std::move(onClosed))
    , timer_(this)
    , play_(this)
    , watch_(this)
{
    if (!target_.gears.empty()) gear_ = target_.gears.front();
    panel_ = new wxPanel(this);
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    view_ = new PictureView(panel_, FromDIP(PREVIEW_DIP), false);
    view_->setNote(_("Reading the picture..."));
    sizer->Add(view_, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 12);
    // Under it, how much has come of the whole as it plays: a bar with
    // the picture's size on a scale, and "1.2k / 4.0k" (Jeff, 2026-10-29).
    arrival_ = new ArrivalBar(panel_);
    // Over the bar the preview stops for the operator to drag through it,
    // and plays on from there once the pointer leaves (Jeff, 2026-10-29).
    arrival_->onHover = [this](bool over) {
        paused_ = over;
        if (over)
            play_.Stop();
        else if (!steps_.empty())
            play_.StartOnce(stepMs());
    };
    arrival_->onSeek = [this](uint64_t bytes) { seek(bytes); };
    // Over the axes' largest figures, the two settings that make them
    // light up with them (Jeff, 2026-10-29).
    arrival_->onLimits = [this](bool lit) {
        for (wxStaticText* heading : {sideLabel_, airLabel_})
        {
            if (!heading) continue;
            heading->SetForegroundColour(lit ? accentText() : wxNullColour);
            wxFont font = heading->GetFont();
            font.SetUnderlined(lit);
            heading->SetFont(font);
            heading->Refresh();
        }
    };
    sizer->Add(arrival_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 12);
    sizeText_ = new wxStaticText(panel_, wxID_ANY, "", wxDefaultPosition, wxDefaultSize,
                                 wxALIGN_CENTRE_HORIZONTAL | wxST_NO_AUTORESIZE);
    sizeText_->SetFont(sizeText_->GetFont().Bold());
    // Beside it while Cool-chic fits, Cancel; once stopped, Encode. Its
    // room is kept either side, so the count stays in the middle.
    stop_ = new wxButton(panel_, wxID_ANY, _("Encode"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    stop_->SetFont(stop_->GetFont().Smaller());
    const int stopWide = std::max(stop_->GetBestSize().x, stop_->GetSizeFromTextSize(stop_->GetTextExtent(_("Cancel"))).x);
    stop_->SetMinSize(wxSize(stopWide, -1));
    auto* countRow = new wxBoxSizer(wxHORIZONTAL);
    countRow->AddSpacer(stopWide);
    countRow->Add(sizeText_, 1, wxALIGN_CENTER_VERTICAL);
    countRow->Add(stop_, 0, wxALIGN_CENTER_VERTICAL | wxRESERVE_SPACE_EVEN_IF_HIDDEN);
    stop_->Hide();
    sizer->AddSpacer(4);
    sizer->Add(countRow, 0, wxEXPAND | wxLEFT | wxRIGHT, 12);

    // The preview plays the picture arriving, each burst's end and steps
    // of a few percent between, as the far end sees it build up (the
    // codestream is progressive: each step the whole picture, sharper),
    // holds on the whole and goes round again (Jeff, 2026-10-27). The
    // slider sets how fast.
    auto* speedRow = new wxBoxSizer(wxHORIZONTAL);
    speedRow->Add(new wxStaticText(panel_, wxID_ANY, _("Simulation speed:")), 0, wxALIGN_CENTER_VERTICAL);
    // 8× to start with, always (Jeff, 2026-10-29).
    speed_ = new wxSlider(panel_, wxID_ANY, DEFAULT_SPEED_STEP, 0, MAX_SPEED_STEP);
    speed_->SetToolTip(_("How fast the preview plays the picture arriving: from real time to 64 times as fast. "
                       "Only the preview: it changes nothing that is sent"));
    speedRow->Add(speed_, 1, wxALIGN_CENTER_VERTICAL | wxLEFT, 6);
    speedText_ = new wxStaticText(panel_, wxID_ANY, wxString::FromUTF8("64\xc3\x97"), wxDefaultPosition, wxDefaultSize, wxALIGN_RIGHT);
    speedText_->SetMinSize(wxSize(speedText_->GetTextExtent(wxString::FromUTF8("64\xc3\x97")).x + FromDIP(4), -1));
    speedRow->Add(speedText_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 4);
    showSpeed();
    sizer->Add(speedRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 12);

    auto* fileRow = new wxBoxSizer(wxHORIZONTAL);
    file_ = new wxStaticText(panel_, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_MIDDLE);
    fileRow->Add(file_, 1, wxALIGN_CENTER_VERTICAL);
    another_ = new wxButton(panel_, wxID_ANY, _("Open..."));
    another_->SetToolTip(_("Pick another picture to send"));
    fileRow->Add(another_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 8);
    sizer->Add(fileRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 12);

    auto* grid = new wxFlexGridSizer(2, FromDIP(4), FromDIP(8));
    side_ = new wxSpinCtrl(panel_, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, picture::MIN_SIDE,
                           picture::MAX_SIDE, loadInt(keys::PICTURE_SIDE, picture::DEFAULT_MAX_SIDE));
    side_->SetToolTip(_("The most pixels across or down, whichever is longer; a smaller picture keeps its own size"));
    seconds_ = new wxSpinCtrl(panel_, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS,
                              picture::MIN_SECONDS, picture::MAX_SECONDS,
                              loadInt(keys::PICTURE_SECONDS, picture::DEFAULT_SECONDS));
    seconds_->SetToolTip(_("The most airtime the picture may take in the gear it goes in. It is coded to fit, and "
                         "goes in less when it needs less"));
    // Each field with its unit right beside it (Jeff, 2026-10-29).
    auto withUnit = [this](wxWindow* field, const char* unit) {
        auto* row = new wxBoxSizer(wxHORIZONTAL);
        row->Add(field, 0, wxALIGN_CENTER_VERTICAL);
        row->Add(new wxStaticText(panel_, wxID_ANY, unit), 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(6));
        return row;
    };
    sideLabel_ = new wxStaticText(panel_, wxID_ANY, _("Longest side:"));
    grid->Add(sideLabel_, 0, wxALIGN_CENTER_VERTICAL);
    grid->Add(withUnit(side_, "pixels"), 0, wxALIGN_CENTER_VERTICAL);
    airLabel_ = new wxStaticText(panel_, wxID_ANY, _("Max airtime:"));
    grid->Add(airLabel_, 0, wxALIGN_CENTER_VERTICAL);
    grid->Add(withUnit(seconds_, "seconds"), 0, wxALIGN_CENTER_VERTICAL);
    // The gear: on D2G the one it goes in; in a session only what it is
    // planned for, as Data2G picks the session's gear burst by burst.
    gears_ = new wxChoice(panel_, wxID_ANY);
    for (const PictureGear& g : target_.gears) gears_->Append(utf8(g.label));
    if (!target_.gears.empty()) gears_->SetSelection(0);
    gears_->Enable(target_.gears.size() > 1);
    gears_->SetToolTip(target_.broadcast
                           ? wxString(_("The gear the picture goes in. The first is the one in effect; another "
                                      "sends this picture in that gear"))
                           : wxString::Format(_("The gear the picture is planned for. Data2G picks the session's gear "
                                                "burst by burst, from how each end hears the other, so this only sizes the "
                                                "picture: the first is from how we have heard %s over the last few "
                                                "minutes, the path back being much the same"),
                                              utf8(target_.peer)));
    gearLabel_ = new wxStaticText(panel_, wxID_ANY, target_.broadcast ? _("Gear:") : _("Plan for:"));
    grid->Add(gearLabel_, 0, wxALIGN_CENTER_VERTICAL);
    grid->Add(gears_, 0, wxALIGN_CENTER_VERTICAL);
    // The codec (Jeff, 2026-10-29): JPEG 2000 at once, or Cool-chic,
    // sharper for its bytes but minutes in the making.
    codec_ = new wxChoice(panel_, wxID_ANY);
    codec_->Append(_("JPEG 2000 (made at once)"));
    codec_->Append(_("Cool-chic (sharper, takes minutes)"));
    codec_->SetSelection(loadInt(keys::PICTURE_CODEC, JPEG2000) == COOLCHIC ? COOLCHIC : JPEG2000);
    codec_->SetToolTip(_("How the picture is coded. JPEG 2000 is made at once. Cool-chic fits a small network to "
                       "this one picture, which takes this computer a few minutes, and sends the network with "
                       "it: about 2 dB sharper for the same bytes. Ragtime 0.2 and older can't show a Cool-chic "
                       "picture, only save it as a file"));
    grid->Add(new wxStaticText(panel_, wxID_ANY, _("Codec:")), 0, wxALIGN_CENTER_VERTICAL);
    grid->Add(codec_, 0, wxALIGN_CENTER_VERTICAL);
    sizer->Add(grid, 0, wxLEFT | wxRIGHT | wxTOP, 12);

    air_ = new wxStaticText(panel_, wxID_ANY, "");
    seal_ = new wxStaticText(panel_, wxID_ANY, "");
    seal_->SetForegroundColour(secondaryText());
    sizer->Add(air_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 12);
    // A sizer's border is the same on every side flagged: the 4 px over
    // the next line goes in as a spacer, so it keeps the 12 px margin the
    // rows above have (Jeff, 2026-10-29).
    sizer->AddSpacer(4);
    sizer->Add(seal_, 0, wxEXPAND | wxLEFT | wxRIGHT, 12);

    auto* buttons = new wxBoxSizer(wxHORIZONTAL);
    buttons->AddStretchSpacer();
    auto* cancel = new wxButton(panel_, wxID_CANCEL, _("Cancel"));
    send_ = new wxButton(panel_, wxID_OK, target_.broadcast ? _("Broadcast") : _("Send"));
    send_->SetDefault();
    buttons->Add(cancel, 0);
    buttons->Add(send_, 0, wxLEFT, 8);
    sizer->Add(buttons, 0, wxEXPAND | wxALL, 12);
    panel_->SetSizer(sizer);

    another_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { choose(); });
    codec_->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { later(); });
    stop_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (fitting())
        {
            if (!askStop(false) || !fitting()) return;
            stopFit();
            cancelled_ = true;
        }
        else
            cancelled_ = false;     // Encode: fit it again
        remake();
    });
    // Closing the window throws a fit away too: asked first.
    cancel->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (fitting() && !askStop(true)) return;
        finish(false);
    });
    Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent& event) {
        if (fitting() && event.CanVeto() && !askStop(true))
        {
            event.Veto();
            return;
        }
        finish(false);
    });
    // Escape is Cancel, as it was in the dialog.
    Bind(wxEVT_CHAR_HOOK, [cancel](wxKeyEvent& event) {
        if (event.GetKeyCode() != WXK_ESCAPE || event.HasAnyModifiers())
        {
            event.Skip();
            return;
        }
        wxCommandEvent click(wxEVT_BUTTON, cancel->GetId());
        click.SetEventObject(cancel);
        cancel->GetEventHandler()->ProcessEvent(click);
    });
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) { watchFit(); }, watch_.GetId());
    side_->Bind(wxEVT_SPINCTRL, [this](wxSpinEvent&) { later(); });
    side_->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { later(); });
    seconds_->Bind(wxEVT_SPINCTRL, [this](wxSpinEvent&) { later(); });
    seconds_->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { later(); });
    speed_->Bind(wxEVT_SLIDER, [this](wxCommandEvent&) {
        showSpeed();
        // The step on screen waits the new speed's time.
        if (!steps_.empty() && !paused_) play_.StartOnce(stepMs());
    });
    gears_->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
        int n = gears_->GetSelection();
        if (n < 0 || n >= (int)target_.gears.size()) return;
        gear_ = target_.gears[(size_t)n];
        later();
    });
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) { remake(); }, timer_.GetId());
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) { nextStep(); }, play_.GetId());
    send_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        timer_.Stop();
        play_.Stop();
        remake();
        if (coded_.bytes.empty() || fitting()) return;
        saveInt(keys::PICTURE_SIDE, side_->GetValue());
        saveInt(keys::PICTURE_SECONDS, seconds_->GetValue());
        saveInt(keys::PICTURE_CODEC, codec());
        sentAs_ = sentName();
        finish(true);
    });

    auto* frameSizer = new wxBoxSizer(wxVERTICAL);
    frameSizer->Add(panel_, 1, wxEXPAND);
    SetSizerAndFit(frameSizer);
    // Every dialog fits a 1366 × 768 screen.
    SetMinSize(GetSize());
    CentreOnParent();
    if (load(path)) remake();
}

PictureDialog::~PictureDialog()
{
    watch_.Stop();
    timer_.Stop();
    play_.Stop();
    if (fit_)
    {
        fit_->cancel = true;
        stopped_.push_back(std::move(fit_));
    }
    for (std::unique_ptr<Fit>& f : stopped_)
    {
        f->cancel = true;
        if (f->thread.joinable()) f->thread.join();
    }
}

void PictureDialog::choose()
{
    wxFileDialog pick(this, _("Pick a picture"), wxFileName(utf8(path_)).GetPath(), "", pictureWildcard(),
                      wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    PicturePreview preview(pick);
    if (pick.ShowModal() != wxID_OK) return;
    if (load(std::string(pick.GetPath().utf8_str()))) remake();
}

bool PictureDialog::load(const std::string& path)
{
    picture::Image image;
    std::string error;
    {
        wxBusyCursor busy;
        if (!loadPicture(path, image, error))
        {
            wxMessageBox(wxFileName(utf8(path)).GetFullName() + wxString::FromUTF8(colon()) + utf8(error), GetTitle(),
                         wxOK | wxICON_INFORMATION, this);
            if (picked_.empty())
            {
                view_->setNote(_("No picture"));
                send_->Enable(false);
            }
            return false;
        }
    }
    path_ = path;
    picked_ = std::move(image);
    fits_.clear();
    cancelled_ = false;
    shrunk_ = picture::Image();
    shrunkSide_ = 0;
    name_ = picture::pictureName(path);
    file_->SetLabel(wxString::Format(wxString::FromUTF8("%s, %d \xc3\x97 %d"), wxFileName(utf8(path)).GetFullName(), picked_.width,
                                     picked_.height));
    file_->SetToolTip(utf8(path));
    return true;
}

void PictureDialog::later()
{
    // A setting moved: a fit stopped for the old ones doesn't hold.
    cancelled_ = false;
    timer_.StartOnce(350);
}

PictureDialog::Codec PictureDialog::codec() const
{
    return codec_->GetSelection() == COOLCHIC ? COOLCHIC : JPEG2000;
}

std::string PictureDialog::sentName() const
{
    if (codec() != COOLCHIC) return name_;
    std::string name = name_;
    size_t dot = name.find_last_of('.');
    if (dot != std::string::npos) name.erase(dot);
    return name + ".rcc";
}

uint64_t PictureDialog::budget(double seconds) const
{
    if (!gear_.mode.valid()) return 0;
    if (target_.broadcast) return picture::broadcastBytesFor(seconds, sentName(), target_.callsign, gear_.mode);
    return picture::sessionBytesFor(seconds, picture::sessionBytesPerSecond(gear_.mode, 0.0));
}

double PictureDialog::airSeconds(uint64_t bytes) const
{
    if (!gear_.mode.valid()) return 0.0;
    if (target_.broadcast)
        return ragtime::broadcast::estimateFile(bytes, sentName(), target_.callsign, gear_.mode).airSeconds;
    double rate = picture::sessionBytesPerSecond(gear_.mode, 0.0);
    return rate > 0 ? ((double)bytes * (256.0 + 18.0) / 256.0 + 40.0) / rate : 0.0;
}

void PictureDialog::remake()
{
    // While Cool-chic fits, the settings are held; the fit's end calls
    // again.
    if (picked_.empty() || fitting()) return;
    wxBusyCursor busy;
    int side = std::max(picture::MIN_SIDE, std::min(picture::MAX_SIDE, side_->GetValue()));
    if (shrunk_.empty() || shrunkSide_ != side)
    {
        int w = 0, h = 0;
        picture::fitWithin(picked_.width, picked_.height, side, w, h);
        shrunk_ = picture::downscale(picked_, w, h);
        if (shrunk_.channels == 3 && picture::isGrey(shrunk_)) shrunk_ = picture::toGrey(shrunk_);
        shrunkSide_ = side;
    }
    // The size it goes at, on the file's line (its own line went to make
    // room for the Codec row).
    const wxString colour = shrunk_.channels == 1 ? "grey" : "colour";
    const wxString name = wxFileName(utf8(path_)).GetFullName();
    if (shrunk_.width == picked_.width && shrunk_.height == picked_.height)
        file_->SetLabel(wxString::Format(wxString::FromUTF8("%s, %d \xc3\x97 %d, %s"), name, shrunk_.width,
                                         shrunk_.height, colour));
    else
        file_->SetLabel(wxString::Format(wxString::FromUTF8(tr("%s, %d \xc3\x97 %d, sent at %d \xc3\x97 %d, %s")), name,
                                         picked_.width, picked_.height, shrunk_.width, shrunk_.height, colour));

    coded_ = ragtime::image::Coded();
    whole_ = wxImage();
    double seconds = seconds_->GetValue();
    uint64_t most = budget(seconds);
    // A gear too slow for the time is red, light on a dark theme and dark
    // on a light one (Jeff, 2026-10-29).
    showGearTooSlow(gear_.mode.valid() && most == 0);
    if (!gear_.mode.valid())
    {
        air_->SetLabel(_("data2g-host hasn't listed its gears yet: connect, then try again."));
        air_->SetForegroundColour(badText());
    }
    else if (most == 0)
    {
        wxString gear = gear_.words.empty() ? wxString(_("this gear")) : utf8(gear_.words);
        air_->SetLabel(wxString::Format(_("Too slow: in %s not even a small picture fits in %s. Allow more time, "
                                        "or pick a faster gear."),
                                        gear, utf8(secondsText(seconds))));
        air_->SetForegroundColour(badText());
    }
    else if (codec() == COOLCHIC)
        makeCoolChic(most);
    else
        makeJpeg2000(most);
    if (target_.broadcast)
    {
        double seal = gear_.mode.valid() ? picture::sealSeconds(target_.callsign, gear_.mode) : 0.0;
        seal_->SetLabel(seal > 0 ? wxString::Format(_("Then its seal: about %s more, then repairs for stations that "
                                                    "miss pieces, which take airtime too."),
                                                    utf8(secondsText(seal)))
                                 : wxString(_("Then its seal, and repairs for stations that miss pieces.")));
    }
    else
    {
        seal_->SetLabel(wxString::Format(_("%s sees it as it comes, and can stop it with the stop sign once "
                                           "they have enough."),
                                         utf8(target_.peer)));
    }
    send_->Enable(!coded_.bytes.empty() && !fitting());
    play_.Stop();
    steps_.clear();
    frames_.clear();
    stepper_.reset();
    stop_->Show(fitting() || (codec() == COOLCHIC && cancelled_ && most > 0));
    if (!fitting())
    {
        stop_->SetLabel(_("Encode"));
        stop_->SetToolTip(_("Fit the picture with Cool-chic again"));
    }
    if (whole_.IsOk())
        showCoded();
    else if (fitting())
    {
        // The fit's own pictures show as they come; till the first, a
        // blank the picture's size (the fit starts from nothing).
        view_->setImage(blank(shrunk_.width, shrunk_.height), false);
    }
    else
    {
        sizeText_->SetLabel(codec() == COOLCHIC && cancelled_ && most > 0 ? _("Stopped") : wxString());
        if (gear_.mode.valid() && most == 0)
        {
            // Too slow: the picture torn, its left third all that would
            // get through (Jeff, 2026-10-29).
            view_->setImage(torn(toWxImage(shrunk_)), false);
            arrival_->setTooSlow(seconds);
        }
        else
        {
            view_->setImage(toWxImage(shrunk_), false);
            arrival_->setWhole(0, {}, 0.0);
        }
    }
    // Long lines wrap at the preview's width, and the dialog grows to fit
    // them.
    for (wxStaticText* line : {air_, seal_}) line->Wrap(view_->GetSize().x);
    panel_->Layout();
    const wxSize room = panel_->GetSizer()->GetMinSize();
    const wxSize has = panel_->GetClientSize();
    if (room.y > has.y) SetClientSize(GetClientSize().x, GetClientSize().y + room.y - has.y);
}

wxString PictureDialog::onTheAir(uint64_t bytes) const
{
    wxString gear = gear_.words.empty() ? wxString(_("this gear")) : utf8(gear_.words);
    double air = airSeconds(bytes);
    return target_.broadcast ? wxString::Format(_("about %s on the air in %s"), utf8(secondsText(air)), gear)
                             : wxString::Format(_("about %s in the session in %s"), utf8(secondsText(air)), gear);
}

bool PictureDialog::makeJpeg2000(uint64_t most)
{
    std::string error;
    if (!ragtime::image::encode(shrunk_, most, coded_, error))
    {
        coded_ = ragtime::image::Coded();
        air_->SetLabel(utf8(error) + " " + _("Allow more time, or a smaller side."));
        air_->SetForegroundColour(badText());
        return false;
    }
    picture::Image decoded;
    if (decodePicture(coded_.bytes.data(), coded_.bytes.size(), decoded, error)) whole_ = toWxImage(decoded);
    air_->SetLabel(wxString::Format(wxPLURAL("%s in %d quality layer: %s", "%s in %d quality layers: %s", coded_.layers),
                                    utf8(bytesText(coded_.bytes.size())), coded_.layers, onTheAir(coded_.bytes.size())));
    air_->SetForegroundColour(GetForegroundColour());
    return true;
}

bool PictureDialog::makeCoolChic(uint64_t most)
{
    auto made = fits_.find({shrunkSide_, most});
    if (made != fits_.end())
    {
        const ragtime::image::CoolChicResult& fit = made->second;
        if (!fit.stream.empty())
        {
            coded_.bytes = fit.stream;
            std::string error;
            picture::Image decoded;
            if (decodePicture(coded_.bytes.data(), coded_.bytes.size(), decoded, error)) whole_ = toWxImage(decoded);
            air_->SetLabel(wxString::Format(_("%s, fitted in %s: %s"), utf8(bytesText(coded_.bytes.size())),
                                            utf8(secondsText(fit.seconds)), onTheAir(coded_.bytes.size())));
            air_->SetForegroundColour(GetForegroundColour());
            return true;
        }
        // It couldn't be made in these bytes: said till a setting moves.
        if (!cancelled_)
        {
            air_->SetLabel(fitError_);
            air_->SetForegroundColour(badText());
            return false;
        }
    }
    if (cancelled_)
    {
        air_->SetLabel(_("Cool-chic stopped. Encode fits it again; so does changing a setting."));
        air_->SetForegroundColour(GetForegroundColour());
        return false;
    }
    startFit(most);
    air_->SetLabel(wxString::Format(_("Fitting to at most %s: %s"), utf8(bytesText(most)), onTheAir(most)));
    air_->SetForegroundColour(GetForegroundColour());
    return false;
}

void PictureDialog::startFit(uint64_t most)
{
    auto fit = std::make_unique<Fit>();
    fit->side = shrunkSide_;
    fit->budget = most;
    Fit* f = fit.get();
    // The fit's own thread, with the picture as it is now; the dialog
    // only reads what it hands over, under its lock.
    fit->thread = std::thread([f, image = shrunk_]() {
        ragtime::image::CoolChicOptions options;
        options.maxBytes = f->budget;
        ragtime::image::CoolChicResult result;
        std::string error;
        const bool ok = ragtime::image::coolchicEncode(
            image, options,
            [f](double done) {
                f->done = done;
                return !f->cancel;
            },
            result, error,
            [f](const picture::Image& now) {
                std::lock_guard<std::mutex> hold(f->lock);
                f->preview = now;
                f->fresh = true;
            });
        {
            std::lock_guard<std::mutex> hold(f->lock);
            f->ok = ok;
            f->result = std::move(result);
            f->error = error;
        }
        f->finished = true;
    });
    fit_ = std::move(fit);
    fitStartMs_ = (uint64_t)wxGetLocalTimeMillis().GetValue();
    holdSettings(true);
    showFitting(0.0);
    watch_.Start(WATCH_MS);
}

void PictureDialog::stopFit()
{
    if (!fit_) return;
    fit_->cancel = true;
    stopped_.push_back(std::move(fit_));
    holdSettings(false);
}

void PictureDialog::holdSettings(bool hold)
{
    for (wxWindow* w : {static_cast<wxWindow*>(side_), static_cast<wxWindow*>(seconds_),
                        static_cast<wxWindow*>(codec_), static_cast<wxWindow*>(another_)})
        w->Enable(!hold);
    gears_->Enable(!hold && target_.gears.size() > 1);
    if (hold) send_->Enable(false);
}

void PictureDialog::showFitting(double done)
{
    arrival_->setEncoding(done);
    // How far, and a guess at how long is left once it has got going.
    wxString words = wxString::Format(_("Encoding: %d%%"), (int)std::floor(done * 100.0));
    const double elapsed = (double)((uint64_t)wxGetLocalTimeMillis().GetValue() - fitStartMs_) / 1000.0;
    if (done > 0.03 && elapsed > 5.0)
        words += wxString::Format(_(", about %s left"), utf8(secondsText(elapsed * (1.0 - done) / done)));
    sizeText_->SetLabel(words);
    if (stop_->GetLabel() != _("Cancel"))
    {
        stop_->SetLabel(_("Cancel"));
        stop_->SetToolTip(_("Stop Cool-chic fitting the picture (it asks first)"));
    }
    if (!stop_->IsShown())
    {
        stop_->Show();
        panel_->Layout();
    }
}

void PictureDialog::watchFit()
{
    // Stopped fits finish on their own (a step or two) and are joined here.
    for (size_t i = 0; i < stopped_.size();)
    {
        if (stopped_[i]->finished)
        {
            stopped_[i]->thread.join();
            stopped_.erase(stopped_.begin() + (std::ptrdiff_t)i);
        }
        else
            i++;
    }
    if (!fit_)
    {
        if (stopped_.empty()) watch_.Stop();
        return;
    }
    Fit& f = *fit_;
    picture::Image now;
    {
        std::lock_guard<std::mutex> hold(f.lock);
        if (f.fresh)
        {
            now = std::move(f.preview);
            f.fresh = false;
        }
    }
    if (!now.empty()) view_->setImage(toWxImage(now));
    if (!f.finished)
    {
        showFitting(f.done);
        return;
    }
    f.thread.join();
    std::unique_ptr<Fit> ended = std::move(fit_);
    holdSettings(false);
    if (ended->ok)
        fits_[{ended->side, ended->budget}] = std::move(ended->result);
    else
    {
        // Kept as an empty stream, so it isn't fitted again and again.
        fits_[{ended->side, ended->budget}] = ragtime::image::CoolChicResult();
        fitError_ = wxString::Format(_("Cool-chic couldn't make it: %s. Allow more time, or a smaller side."), utf8(ended->error));
    }
    if (stopped_.empty()) watch_.Stop();
    // The picture made: the lines, Send, and the preview playing it in.
    remake();
}

void PictureDialog::finish(bool sent)
{
    if (finished_) return;
    finished_ = true;
    Hide();
    if (sent && onSend_) onSend_(*this);
    if (onClosed_) onClosed_();
    // A fit still going is stopped and joined as the window goes.
    Destroy();
}

bool PictureDialog::askStop(bool closing)
{
    if (!fitting()) return true;
    const int done = (int)std::floor(fit_->done * 100.0);
    wxMessageDialog ask(this, closing ? _("Stop encoding and close?") : _("Stop encoding?"), GetTitle(),
                        wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION);
    ask.SetExtendedMessage(wxString::Format(_("Cool-chic is %d%% of the way through fitting this picture. "
                                            "Stopping throws that work away."),
                                            done));
    ask.SetYesNoLabels(_("Stop encoding"), _("Keep encoding"));
    return ask.ShowModal() == wxID_YES;
}

void PictureDialog::showCoded()
{
    steps_ = target_.broadcast
                 ? picture::broadcastArrival(coded_.bytes.size(), sentName(), target_.callsign, gear_.mode)
                 : picture::sessionArrival(coded_.bytes.size(), gear_.mode);
    frames_.resize(steps_.size());
    std::vector<uint64_t> ends;
    for (const picture::ArrivalStep& at : steps_)
        if (at.burst != 0) ends.push_back(at.bytes);
    arrival_->setWhole(coded_.bytes.size(), ends, steps_.empty() ? 0.0 : steps_.back().seconds);
    showSpeed();
    step_ = 0;
    showStep();
}

void PictureDialog::showGearTooSlow(bool slow)
{
    for (wxWindow* w : {static_cast<wxWindow*>(gearLabel_), static_cast<wxWindow*>(gears_)})
    {
        w->SetForegroundColour(slow ? badText() : wxNullColour);
        w->Refresh();
    }
}

wxImage PictureDialog::torn(const wxImage& picture) const
{
    wxImage image = picture.Copy();
    const int w = image.GetWidth(), h = image.GetHeight();
    if (w < 6 || h < 1) return image;
    wxColour face = wxSystemSettings::GetColour(wxSYS_COLOUR_BTNFACE);
    unsigned char* rgb = image.GetData();
    // A ragged edge about a third of the way across: a wander that drifts
    // a few pixels at a time and is pulled back to the third, with fine
    // fibres of a pixel or two on top and now and then a sharper jag. The
    // same every time, so the tear doesn't move as the dialog redraws.
    uint32_t seed = 0x9e3779b9u;
    auto next = [&seed]() {
        seed = seed * 1664525u + 1013904223u;
        return (int)(seed >> 16);
    };
    const int third = w / 3, reach = std::max(2, w / 22), fibre = std::max(1, w / 120);
    double wander = 0.0, drift = 0.0;
    for (int y = 0; y < h; y++)
    {
        drift = 0.9 * drift + 0.3 * (double)(next() % 9 - 4) - 0.01 * wander;
        wander = std::max(-(double)reach, std::min((double)reach, wander + drift));
        int jag = next() % 17 == 0 ? next() % (2 * fibre + 3) : 0;
        int edge = third + (int)std::lround(wander) + next() % (fibre + 2) - jag;
        for (int x = std::max(0, edge - fibre - 1); x < w; x++)
        {
            unsigned char* p = rgb + 3 * ((size_t)y * (size_t)w + (size_t)x);
            if (x < edge)
            {
                // The paper's torn fibres: pale along the edge.
                for (int c = 0; c < 3; c++) p[c] = (unsigned char)(p[c] + (255 - p[c]) * 3 / 4);
            }
            else
            {
                // Beyond it, nothing: a faint shadow just past the edge.
                int shade = x - edge < 3 ? 18 - 6 * (x - edge) : 0;
                p[0] = (unsigned char)std::max(0, face.Red() - shade);
                p[1] = (unsigned char)std::max(0, face.Green() - shade);
                p[2] = (unsigned char)std::max(0, face.Blue() - shade);
            }
        }
    }
    return image;
}

wxImage PictureDialog::blank(int width, int height) const
{
    wxImage image(std::max(1, width), std::max(1, height));
    wxColour face = wxSystemSettings::GetColour(wxSYS_COLOUR_BTNFACE);
    image.SetRGB(wxRect(0, 0, image.GetWidth(), image.GetHeight()), face.Red(), face.Green(), face.Blue());
    return image;
}

void PictureDialog::showSpeed()
{
    speedText_->SetLabel(wxString::Format(wxString::FromUTF8("%d\xc3\x97"), 1 << speed_->GetValue()));
}

int PictureDialog::stepMs() const
{
    if (steps_.empty()) return 1000;
    // At the whole picture, a pause before it goes round again.
    if (step_ + 1 >= steps_.size()) return HOLD_MS;
    double seconds = (steps_[step_ + 1].seconds - steps_[step_].seconds) / (double)(1 << speed_->GetValue());
    return std::max(MIN_STEP_MS, std::min(MAX_STEP_MS, (int)std::lround(seconds * 1000.0)));
}

void PictureDialog::nextStep()
{
    if (steps_.empty()) return;
    step_ = step_ + 1 >= steps_.size() ? 0 : step_ + 1;
    showStep();
}

void PictureDialog::showStep()
{
    if (step_ >= steps_.size()) return;
    const picture::ArrivalStep& at = steps_[step_];
    bool whole = step_ + 1 == steps_.size();
    if (!frames_[step_].IsOk())
    {
        if (whole)
            frames_[step_] = whole_;
        else if (!ragtime::picture::isCodestream(coded_.bytes.data(), coded_.bytes.size()))
        {
            // Cool-chic: one decoder fed more each step, so each decodes
            // only the latents new since the last; anew when going back.
            if (!stepper_ || at.bytes < stepperBytes_) stepper_ = std::make_unique<ragtime::image::coolchic::Decoder>();
            stepper_->feed(coded_.bytes.data(), (size_t)at.bytes);
            stepperBytes_ = at.bytes;
            picture::Image decoded;
            if (stepper_->picture(decoded)) frames_[step_] = toWxImage(decoded);
        }
        else
        {
            picture::Image decoded;
            std::string error;
            if (decodePicture(coded_.bytes.data(), (size_t)at.bytes, decoded, error))
                frames_[step_] = toWxImage(decoded);
        }
    }
    // How much has come shows on the bar and in the count under it
    // (Jeff, 2026-10-29: no line of words beside them).
    sizeText_->SetLabel(utf8(picture::comeText(at.bytes, coded_.bytes.size())));
    arrival_->setDone(at.bytes);
    // Nothing to show yet: a blank the picture's size, not the last frame
    // left standing (the whole picture, when it goes round again).
    if (frames_[step_].IsOk())
        view_->setImage(frames_[step_]);
    else if (whole_.IsOk())
        view_->setImage(blank(whole_.GetWidth(), whole_.GetHeight()));
    if (!paused_) play_.StartOnce(stepMs());
}

void PictureDialog::seek(uint64_t bytes)
{
    if (steps_.empty()) return;
    // The step nearest, and the bar right at the point dragged to.
    size_t best = 0;
    for (size_t i = 1; i < steps_.size(); i++)
    {
        uint64_t gap = steps_[i].bytes > bytes ? steps_[i].bytes - bytes : bytes - steps_[i].bytes;
        uint64_t bestGap = steps_[best].bytes > bytes ? steps_[best].bytes - bytes : bytes - steps_[best].bytes;
        if (gap < bestGap) best = i;
    }
    if (best == step_) return;
    step_ = best;
    showStep();
}
