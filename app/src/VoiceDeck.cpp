// The microphone processor deck: see VoiceDeck.h.
#include "Language.h"
#include "VoiceDeck.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <limits>

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/display.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/slider.h>
#include <wx/statbmp.h>
#include <wx/statline.h>
#include <wx/stattext.h>
#include <wx/tglbtn.h>
#include <wx/app.h>
#include <wx/arrstr.h>

#include "DeckParts.h"
#include "DrawnIcon.h"
#include "Prefs.h"
#include "Theme.h"
#include "ragtime/audio/VoiceAudio.h"
#include "ragtime/denoise/RnNoise.h"
#include "ragtime/voice/Voice.h"

using namespace ragtime;

namespace
{

constexpr int TICK_MS = 33;
// The Coding lamp stays lit at least this long, so it can be seen.
constexpr uint64_t CODING_LAMP_MS = 300;
// The Clip lamp stays lit this many ticks after the mic hits full scale.
constexpr int CLIP_HOLD_TICKS = 30;

const wxString DOT = wxString::FromUTF8(" \xc2\xb7 ");
const wxString MINUS = wxString::FromUTF8("\xe2\x88\x92");

wxString utf8(const std::string& s)
{
    return wxString::FromUTF8(s);
}

uint64_t nowMs()
{
    return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

// "−26", "+12", "0" with a true minus.
wxString signedDb(double db, const char* format = "%.0f")
{
    double r = std::fabs(db) < 0.05 ? 0.0 : db;
    wxString n = wxString::Format(format, std::fabs(r));
    if (r < 0) return MINUS + n;
    if (r > 0) return "+" + n;
    return n;
}

deck::KnobSpec spec(double lo, double hi, double step, double def, double plain, double shift, double control)
{
    deck::KnobSpec s;
    s.minimum = lo;
    s.maximum = hi;
    s.step = step;
    s.defaultValue = def;
    s.wheelPlain = plain;
    s.wheelShift = shift;
    s.wheelControl = control;
    return s;
}

DeckLamp::Colour lampColour(voice::Lamp lamp)
{
    switch (lamp)
    {
    case voice::Lamp::Green: return DeckLamp::Colour::Green;
    case voice::Lamp::Amber: return DeckLamp::Colour::Amber;
    case voice::Lamp::Red: break;
    }
    return DeckLamp::Colour::Red;
}

// "sotto v3.8, shape 9-9-8-8" gives "v3.8".
std::string versionOf(const std::string& format)
{
    size_t v = format.find(" v");
    if (v == std::string::npos) return format;
    size_t end = format.find_first_of(", ", v + 1);
    return format.substr(v + 1, end == std::string::npos ? std::string::npos : end - v - 1);
}

// A label's size from its font as wx measures it, wrapped lines and all;
// the width given, or the text's. Before the window is shown GTK measures
// a label in the default font rather than the one set on it, so a deck
// laid out from GTK's sizes came out too tall or too narrow for its text.
void fitLabel(wxStaticText* t, int width = -1)
{
    const wxFont font = t->GetFont();
    int w = 0, h = 0;
    for (const wxString& line : wxSplit(t->GetLabel(), '\n', '\0'))
    {
        const wxSize s = deckart::textSize(t, font, line);
        w = std::max(w, s.x);
        h += s.y;
    }
    if (h == 0) h = deckart::lineHeight(t, font);
    t->SetMinSize(wxSize(width >= 0 ? width : w + 1, h));
}

// Text in the deck's ink, kept in it when the theme switches. The plate
// and the modules are the deck's colours, not the system's, so a label
// left in the system's text colour can vanish on them (issue #139).
void inked(wxWindow* w, bool dim = false)
{
    followThemeText(w, [dim] {
        const deckart::Colours c = deckart::colours();
        return dim ? c.dimInk : c.ink;
    });
}

wxStaticText* readout(wxWindow* parent, const wxString& text, double points = 8.0)
{
    auto* t = new wxStaticText(parent, wxID_ANY, text, wxDefaultPosition, wxDefaultSize, wxALIGN_CENTRE_HORIZONTAL | wxST_NO_AUTORESIZE);
    t->SetFont(deckart::readoutFont(parent, points));
    inked(t, true);
    fitLabel(t);
    return t;
}

wxStaticText* engraved(wxWindow* parent, const wxString& text, double points = 7.5)
{
    auto* t = new wxStaticText(parent, wxID_ANY, text);
    t->SetFont(deckart::captionFont(parent, points));
    inked(t);
    fitLabel(t);
    return t;
}

// A module at least this wide, or as wide as its contents ask: a minimum
// width alone would hold it to that width and clip what is in it.
void atLeastWide(wxWindow* module, int width)
{
    module->SetMinSize(wxSize(std::max(width, module->GetBestSize().x), -1));
}

// A width that holds each sample in the window's font: for labels whose
// words change but whose room shouldn't.
int widthFor(const wxWindow* w, std::initializer_list<wxString> samples)
{
    int width = 0;
    for (const wxString& s : samples) width = std::max(width, deckart::textSize(w, w->GetFont(), s).x);
    return width + 2;
}

} // namespace

VoiceDeck::VoiceDeck(wxWindow* parent, VoiceDeckHooks hooks, bool onTop)
    : wxFrame(parent, wxID_ANY, wxString::FromUTF8(tr("Microphone deck \xc2\xb7 Sotto Voce")), wxDefaultPosition,
              wxDefaultSize, wxDEFAULT_FRAME_STYLE | (onTop ? wxFRAME_FLOAT_ON_PARENT : 0))
    , hooks_(std::move(hooks))
    , sotto_(voice::Sotto::library())
    , timer_(this)
    , alive_(std::make_shared<bool>(true))
{
    loadSettings();
    buildPanel();
    // The knobs as they were left.
    gain_->setValue(settings_.inputGainDb);
    highPass_->setValue(settings_.highPassHz);
    highPass_->setPushed(settings_.highPassIn);
    noise_->setValue(settings_.noiseAmount * 100.0);
    noise_->setPushed(settings_.noiseIn);
    target_->setValue(settings_.targetDb);
    target_->setPushed(!settings_.peakMode);
    review_->SetValue(loadBool(keys::VOICE_DECK_REVIEW, false));
    applySettings();

    // The microphone opens with the deck, so the meters move before you
    // talk.
    std::weak_ptr<bool> alive = alive_;
    hooks_.audio().listen([this, alive](const float* s, size_t n, int rate) {
        if (alive.expired()) return;
        onSamples(s, n, rate);
    });

    Bind(wxEVT_TIMER, [this](wxTimerEvent&) { tick(); });
    Bind(wxEVT_CHAR_HOOK, &VoiceDeck::onCharHook, this);
    bindKeyUp(this);
    Bind(wxEVT_ACTIVATE, [this](wxActivateEvent& e) {
        // Space let go in another window still lets go here.
        if (!e.GetActive() && spaceHeld_)
        {
            spaceHeld_ = false;
            talkUp();
        }
        e.Skip();
    });
    Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent&) {
        timer_.Stop();
        *alive_ = false;
        if (talk_state_.phase() == deck::TalkPhase::Recording) discardClip();
        stopMonitor();
        hooks_.audio().stopListening();
        if (hooks_.holdPlayback) hooks_.holdPlayback(false);
        saveSettings();
        if (hooks_.onClosed) hooks_.onClosed();
        Destroy();
    });
    timer_.Start(TICK_MS);
    tick();
}

VoiceDeck::~VoiceDeck()
{
    *alive_ = false;
}

//-------------------------------------------------------------------------
// The panel
//-------------------------------------------------------------------------

void VoiceDeck::fitToPanel(wxWindow* plate)
{
    // About 1020 x 560: it fits a 1366 x 768 screen. With the desktop's
    // text scaled up the parts grow with it; never past the screen, less
    // room for the title bar.
    const wxSize best = plate->GetBestSize();
    const int display = wxDisplay::GetFromWindow(GetParent() ? GetParent() : this);
    const wxRect screen = wxDisplay(display == wxNOT_FOUND ? 0u : (unsigned)display).GetClientArea();
    const wxSize room(screen.width - FromDIP(16), screen.height - FromDIP(48));
    const wxSize least(std::min(std::max(best.x, FromDIP(1000)), room.x), std::min(best.y, room.y));
    SetMinClientSize(least);
    SetClientSize(wxSize(std::min(std::max(best.x, FromDIP(1020)), room.x), least.y));
}

void VoiceDeck::buildPanel()
{
    const deckart::Colours c = deckart::colours();
    auto* plate = new wxPanel(this);
    plate->SetBackgroundColour(c.plate);
    plate->Bind(wxEVT_SYS_COLOUR_CHANGED, [plate](wxSysColourChangedEvent& e) {
        e.Skip();
        plate->SetBackgroundColour(deckart::colours().plate);
        plate->Refresh();
    });
    auto* outer = new wxBoxSizer(wxVERTICAL);

    // The nameplate.
    auto* head = new wxPanel(plate);
    head->SetBackgroundColour(wxColour(0x1f, 0x1d, 0x1a));
    auto* headSizer = new wxBoxSizer(wxHORIZONTAL);
    auto* mic = new wxStaticBitmap(head, wxID_ANY, microphoneIcon(wxColour(0xe9, 0xdf, 0xc4), 28));
    auto* names = new wxBoxSizer(wxVERTICAL);
    auto* title = new wxStaticText(head, wxID_ANY, "SOTTO VOCE");
    title->SetFont(deckart::captionFont(head, 13.0).Bold());
    title->SetForegroundColour(wxColour(0xef, 0xe5, 0xca));
    auto* subtitle = new wxStaticText(head, wxID_ANY, wxString::FromUTF8(tr("SPEECH INPUT \xc2\xb7 RAGTIME")));
    subtitle->SetFont(deckart::captionFont(head, 7.0));
    subtitle->SetForegroundColour(wxColour(0xb9, 0xae, 0x92));
    fitLabel(title);
    fitLabel(subtitle);
    names->Add(title);
    names->Add(subtitle);
    where_ = new wxStaticText(head, wxID_ANY, "");
    where_->SetFont(deckart::readoutFont(head, 9.0));
    where_->SetForegroundColour(wxColour(0xd8, 0xcf, 0xb5));
    gear_ = new wxStaticText(head, wxID_ANY, "");
    gear_->SetFont(deckart::readoutFont(head, 9.0));
    gear_->SetForegroundColour(wxColour(0xd8, 0xcf, 0xb5));
    headSizer->Add(mic, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(14));
    headSizer->Add(names, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(12));
    headSizer->AddStretchSpacer();
    headSizer->Add(where_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(18));
    headSizer->Add(gear_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(14));
    head->SetSizer(headSizer);
    head->SetMinSize(FromDIP(wxSize(-1, 50)));
    outer->Add(head, 0, wxEXPAND | wxALL, FromDIP(10));

    auto* modules = new wxBoxSizer(wxHORIZONTAL);

    // 1 · Input.
    {
        auto* m = new DeckModule(plate, wxString::FromUTF8(tr("1 \xc2\xb7 INPUT")));
        auto* s = m->content();
        s->Add(engraved(m, _("Microphone"), 7.5), 0, wxBOTTOM, FromDIP(2));
        microphone_ = new wxChoice(m, wxID_ANY);
        microphone_->SetToolTip(_("Your computer's microphone. The radio's sound card is never offered."));
        s->Add(microphone_, 0, wxEXPAND | wxBOTTOM, FromDIP(8));
        auto* meters = new wxBoxSizer(wxHORIZONTAL);
        auto meterColumn = [&](DeckMeter* meter, const wxString& caption, wxStaticText*& value) {
            auto* col = new wxBoxSizer(wxVERTICAL);
            col->Add(meter, 0, wxALIGN_CENTER_HORIZONTAL);
            auto* cap = engraved(m, caption, 7.0);
            col->Add(cap, 0, wxALIGN_CENTER_HORIZONTAL | wxTOP, FromDIP(2));
            value = readout(m, "", 7.5);
            fitLabel(value, std::max(FromDIP(108), widthFor(value, {MINUS + "40" + DOT + _("hold") + " " + MINUS + "40"})));
            col->Add(value, 0, wxALIGN_CENTER_HORIZONTAL);
            return col;
        };
        active_ = new DeckMeter(m, DeckMeter::Face::Cream, deck::ACTIVE_FLOOR_DBFS, deck::ACTIVE_TOP_DBFS,
                                {-40, -30, -20, -10, 0},
                                {{deck::ACTIVE_BAND_LOW_DBFS, deck::ACTIVE_BAND_HIGH_DBFS, false}}, FromDIP(wxSize(108, 64)));
        active_->SetToolTip(_("Active level: your speech level with the pauses left out (ITU-T P.56). "
                            "Aim for the green band around -26 dBFS, where sotto codes best."));
        loudest_ = new DeckMeter(m, DeckMeter::Face::Black, deck::LOUDEST_FLOOR_DBFS, deck::LOUDEST_TOP_DBFS,
                                 {-30, -20, -10, 0},
                                 {{deck::LOUDEST_BAND_LOW_DBFS, deck::LOUDEST_BAND_HIGH_DBFS, false},
                                  {deck::LOUDEST_RED_DBFS, deck::LOUDEST_TOP_DBFS, true}},
                                 FromDIP(wxSize(108, 64)));
        loudest_->SetToolTip(_("Loudest 10 ms: the RMS of each 10 ms, sotto's own measure. Green is where sotto's "
                             "test voices peak; past -7.3 dBFS (red) sotto's energy field saturates. The orange "
                             "mark holds the loudest for a second."));
        meters->Add(meterColumn(active_, _("ACTIVE LEVEL"), activeText_), 0, wxRIGHT, FromDIP(6));
        meters->Add(meterColumn(loudest_, _("LOUDEST 10 ms"), loudestText_), 0);
        s->Add(meters, 0, wxALIGN_CENTER_HORIZONTAL | wxBOTTOM, FromDIP(6));
        auto* gainRow = new wxBoxSizer(wxHORIZONTAL);
        gain_ = new DeckKnob(m, wxID_ANY, _("GAIN"), spec(-20, 40, 0.1, 0, 1, 0.1, 6), FromDIP(wxSize(76, 84)));
        gain_->setFormatter([](double v, bool) { return signedDb(v, std::fabs(v - std::round(v)) > 0.05 ? "%.1f" : "%.0f") + " dB"; });
        clip_ = new DeckLamp(m, _("CLIP"), DeckLamp::Colour::Red, true);
        clip_->SetToolTip(_("Lights when the microphone reaches full scale, true clipping. Turn Gain down."));
        gainRow->Add(gain_, 0, wxALIGN_CENTER_VERTICAL);
        gainRow->Add(clip_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(8));
        s->Add(gainRow, 0, wxALIGN_CENTER_HORIZONTAL);
        atLeastWide(m, FromDIP(240));
        modules->Add(m, 0, wxEXPAND | wxRIGHT, FromDIP(6));
    }

    // 2 · Clean-up.
    {
        auto* m = new DeckModule(plate, wxString::FromUTF8(tr("2 \xc2\xb7 CLEAN-UP")));
        auto* s = m->content();
        auto stage = [&](const wxString& caption, DeckKnob*& knob, DeckLamp*& lamp, const deck::KnobSpec& ks,
                         const wxString& words, const wxString& tip) {
            auto* row = new wxBoxSizer(wxHORIZONTAL);
            row->Add(engraved(m, caption, 7.5), 1, wxALIGN_CENTER_VERTICAL);
            lamp = new DeckLamp(m, "", DeckLamp::Colour::Amber, false);
            row->Add(lamp, 0, wxALIGN_CENTER_VERTICAL);
            s->Add(row, 0, wxEXPAND | wxBOTTOM, FromDIP(2));
            knob = new DeckKnob(m, wxID_ANY, "", ks, FromDIP(wxSize(120, 82)));
            knob->setNote(_("push in/out"));
            knob->SetToolTip(tip + "\n\n" + knob->GetToolTipText());
            s->Add(knob, 0, wxALIGN_CENTER_HORIZONTAL);
            auto* w = new wxStaticText(m, wxID_ANY, words, wxDefaultPosition, wxDefaultSize, wxALIGN_CENTRE_HORIZONTAL);
            w->SetFont(w->GetFont().Smaller());
            inked(w, true);
            // One line at the usual font size; two rather than a wider
            // deck with bigger text.
            w->Wrap(std::max(FromDIP(150), knob->GetMinSize().x));
            fitLabel(w);
            s->Add(w, 0, wxALIGN_CENTER_HORIZONTAL | wxBOTTOM, FromDIP(4));
        };
        deck::KnobSpec hp;
        hp.positions = {80, 100, 150};
        hp.defaultValue = 100;
        hp.pushable = true;
        hp.defaultPushed = true;
        stage(_("HIGH-PASS"), highPass_, highPassLamp_, hp, _("Hum, thumps and pops out"),
              _("High-pass: 80, 100 or 150 Hz. Hum, desk thumps and breath pops carry energy sotto would spend "
              "bits on. Push it in to switch it in."));
        highPass_->setFormatter([](double v, bool in) { return in ? wxString::Format("%.0f Hz", v) : _("Off"); });
        s->Add(new wxStaticLine(m), 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(4));
        deck::KnobSpec nz = spec(0, 100, 1, 70, 5, 1, 25);
        nz.pushable = true;
        nz.defaultPushed = true;
        const bool haveNoise = denoise::haveRnNoise();
        stage(haveNoise ? wxString::FromUTF8(tr("NOISE \xc2\xb7 RNNOISE")) : _("NOISE"), noise_, noiseLamp_, nz,
              haveNoise ? wxString(_("Fans out, voicing kept")) : wxString(_("Built without RNNoise")),
              _("Noise reduction with RNNoise, and how much of it. sotto asks whether a voice's harmonics stand out "
              "from the noise, so a fan behind you turns vowels into hiss: cleaning first protects the voicing. "
              "Push it in to switch it in."));
        noise_->setFormatter([](double v, bool in) { return in ? wxString::Format("%.0f %%", v) : _("Off"); });
        if (!haveNoise) noise_->Enable(false);
        atLeastWide(m, FromDIP(150));
        modules->Add(m, 0, wxEXPAND | wxRIGHT, FromDIP(6));
    }

    // 3 · Leveller.
    {
        auto* m = new DeckModule(plate, wxString::FromUTF8(tr("3 \xc2\xb7 LEVELLER")));
        auto* s = m->content();
        deck::KnobSpec ts = spec(-36, -16, 0.5, voice::LEVEL_TARGET_DBFS, 1, 0.5, 3);
        ts.pushable = true;
        ts.defaultPushed = true;
        target_ = new DeckKnob(m, wxID_ANY, _("TARGET"), ts, FromDIP(wxSize(96, 96)));
        target_->setRingWhenOut(true);
        target_->setFormatter([](double v, bool) {
            return signedDb(v, std::fabs(v - std::round(v)) > 0.05 ? "%.1f" : "%.0f") + " dBFS";
        });
        target_->SetToolTip(_("Target: the active level the leveller aims for, -26 dBFS by default (sotto's). "
                              "Pushed in, it rides your average level and a limiter catches peaks. Popped out "
                              "(the ring lit), a loud 10 ms burst also turns you down for good, so someone who "
                              "keeps shouting gets levelled rather than limited syllable by syllable.")
                            + "\n\n" + target_->GetToolTipText());
        s->Add(target_, 0, wxALIGN_CENTER_HORIZONTAL | wxTOP, FromDIP(4));
        s->AddSpacer(FromDIP(8));
        s->Add(engraved(m, _("GAIN REDUCTION"), 7.0), 0, wxALIGN_CENTER_HORIZONTAL | wxBOTTOM, FromDIP(3));
        reduction_ = new ReductionBar(m);
        s->Add(reduction_, 0, wxEXPAND);
        s->AddStretchSpacer();
        auto* words = new wxStaticText(m, wxID_ANY, _("Popped out: loud bursts add reduction. Pushed in: level only"),
                                       wxDefaultPosition, wxDefaultSize, wxALIGN_CENTRE_HORIZONTAL);
        words->SetFont(words->GetFont().Smaller());
        inked(words, true);
        words->Wrap(std::max(FromDIP(130), reduction_->GetMinSize().x));
        fitLabel(words);
        s->Add(words, 0, wxALIGN_CENTER_HORIZONTAL);
        atLeastWide(m, FromDIP(150));
        modules->Add(m, 0, wxEXPAND | wxRIGHT, FromDIP(6));
    }

    // 4 · sotto.
    {
        auto* m = new DeckModule(plate, wxString::FromUTF8(tr("4 \xc2\xb7 SOTTO")));
        auto* s = m->content();
        scope_ = new PitchScope(m, FromDIP(wxSize(184, 100)));
        s->Add(scope_, 0, wxALIGN_CENTER_HORIZONTAL);
        codec_ = new wxStaticText(m, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END | wxST_NO_AUTORESIZE);
        codec_->SetFont(deckart::readoutFont(m, 8.0));
        inked(codec_);
        fitLabel(codec_, 0);
        s->Add(codec_, 0, wxEXPAND | wxTOP, FromDIP(6));
        // The rate the next clip is coded at.
        auto* rateRow = new wxBoxSizer(wxHORIZONTAL);
        rateRow->Add(engraved(m, _("RATE"), 7.0), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        rate_ = new wxChoice(m, wxID_ANY);
        rate_->SetToolTip(
            _("How many bits a second sotto codes your next clip with. 2400 sounds best. 1200 takes half the "
            "airtime and comes close; 600 and 400 take a quarter and a sixth, and sound rougher. Every rate "
            "carries the 4-8 kHz hiss band. The far end needs a Ragtime that plays the rate; the card says "
            "which it is."));
        rateRow->Add(rate_, 1, wxALIGN_CENTER_VERTICAL);
        s->Add(rateRow, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(4));
        s->Add(engraved(m, wxString::FromUTF8(tr("LEVEL CHECK \xc2\xb7 THIS CLIP")), 7.0), 0, wxBOTTOM, FromDIP(3));
        auto* grid = new wxFlexGridSizer(3, FromDIP(2), FromDIP(6));
        grid->AddGrowableCol(2);
        auto row = [&](const wxString& name, DeckLamp*& lamp, wxStaticText*& text, const wxString& tip) {
            lamp = new DeckLamp(m, name, DeckLamp::Colour::Green, false, FromDIP(wxSize(74, 18)));
            lamp->SetToolTip(tip);
            text = new wxStaticText(m, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxST_NO_AUTORESIZE);
            text->SetFont(deckart::readoutFont(m, 7.5));
            inked(text, true);
            fitLabel(text, widthFor(text, {MINUS + "26  " + _("target") + " " + MINUS + "26", MINUS + "12  " + _("clipped!"),
                                           MINUS + "9  " + _("under") + " " + MINUS + "7", _("45 dB below voice")}));
            grid->Add(lamp, 0, wxALIGN_CENTER_VERTICAL);
            grid->AddSpacer(0);
            grid->Add(text, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);
        };
        row(_("Active"), checkActive_, checkActiveText_,
            _("The clip's active level: green within 3 dB of -26 dBFS, amber near it, red off it."));
        row(_("Loudest"), checkLoudest_, checkLoudestText_,
            _("The clip's loudest 10 ms: green when every 10 ms stayed under -7.3 dBFS and nothing clipped."));
        row(_("Noise"), checkNoise_, checkNoiseText_,
            _("The quietest tenth of the clip against the voice: green at least 30 dB below it."));
        s->Add(grid, 0, wxEXPAND);
        atLeastWide(m, FromDIP(208));
        modules->Add(m, 0, wxEXPAND | wxRIGHT, FromDIP(6));
    }

    // 5 · To the air.
    {
        auto* m = new DeckModule(plate, wxString::FromUTF8(tr("5 \xc2\xb7 TO THE AIR")));
        auto* s = m->content();
        s->Add(engraved(m, _("Send to"), 7.5), 0, wxBOTTOM, FromDIP(2));
        sendTo_ = new wxChoice(m, wxID_ANY);
        sendTo_->SetToolTip(_("Where the clip goes: the session partner, or the D2G net."));
        s->Add(sendTo_, 0, wxEXPAND | wxBOTTOM, FromDIP(4));
        talk_ = new TalkButton(m, FromDIP(wxSize(116, 116)));
        s->Add(talk_, 0, wxALIGN_CENTER_HORIZONTAL);
        monitor_ = new wxButton(m, wxID_ANY, _("Monitor"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
        monitor_->SetToolTip(_("Plays your last clip through sotto's encoder and decoder, so you hear what the far "
                             "end will hear. Push to talk stops it."));
        // Monitor, and Send and Discard beside it while a clip is held for
        // review.
        auto* review = new wxBoxSizer(wxHORIZONTAL);
        reviewSend_ = new wxButton(m, wxID_ANY, _("Send"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
        reviewDiscard_ = new wxButton(m, wxID_ANY, _("Discard"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
        review->Add(monitor_, 1);
        review->Add(reviewSend_, 1, wxLEFT, FromDIP(4));
        review->Add(reviewDiscard_, 1, wxLEFT, FromDIP(4));
        s->Add(review, 0, wxEXPAND | wxTOP, FromDIP(4));
        s->AddStretchSpacer();
        auto* lamps = new wxGridSizer(4, 0, FromDIP(2));
        recLamp_ = new DeckLamp(m, _("REC"), DeckLamp::Colour::Red, true, FromDIP(wxSize(52, 32)));
        codingLamp_ = new DeckLamp(m, _("CODING"), DeckLamp::Colour::Amber, true, FromDIP(wxSize(52, 32)));
        queuedLamp_ = new DeckLamp(m, _("QUEUED"), DeckLamp::Colour::Amber, true, FromDIP(wxSize(52, 32)));
        sendingLamp_ = new DeckLamp(m, _("SENDING"), DeckLamp::Colour::Green, true, FromDIP(wxSize(52, 32)));
        for (DeckLamp* l : {recLamp_, codingLamp_, queuedLamp_, sendingLamp_}) lamps->Add(l, 0, wxALIGN_CENTER_HORIZONTAL);
        s->Add(lamps, 0, wxEXPAND);
        modules->Add(m, 1, wxEXPAND);
    }
    outer->Add(modules, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(10));

    // On the air: the airtime bar.
    {
        auto* m = new DeckModule(plate, "");
        auto* s = new wxBoxSizer(wxHORIZONTAL);
        auto* left = new wxBoxSizer(wxVERTICAL);
        left->Add(engraved(m, _("ON THE AIR"), 8.5));
        airGear_ = new wxStaticText(m, wxID_ANY, "", wxDefaultPosition, FromDIP(wxSize(110, -1)), wxST_ELLIPSIZE_END | wxST_NO_AUTORESIZE);
        airGear_->SetFont(airGear_->GetFont().Smaller());
        fitLabel(airGear_, std::max(FromDIP(110), widthFor(airGear_, {_("at the host's gear")})));
        inked(airGear_, true);
        left->Add(airGear_);
        s->Add(left, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
        airtime_ = new AirtimeBar(m);
        s->Add(airtime_, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
        airWords_ = new wxStaticText(m, wxID_ANY, "", wxDefaultPosition, FromDIP(wxSize(220, -1)), wxST_NO_AUTORESIZE);
        airWords_->SetFont(deckart::readoutFont(m, 8.5));
        fitLabel(airWords_, std::max(FromDIP(220), widthFor(airWords_, {_("10:00 of air for 1:00 of speech"),
                                                                         _("1:00 of speech; airtime unknown")})));
        inked(airWords_);
        s->Add(airWords_, 0, wxALIGN_CENTER_VERTICAL);
        m->content()->Add(s, 1, wxEXPAND);
        outer->Add(m, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));
    }

    // The strip under the panel: standard widgets.
    {
        auto* strip = new wxBoxSizer(wxHORIZONTAL);
        auto* sp = new wxStaticText(plate, wxID_ANY, _("Speaker"));
        speaker_ = new wxChoice(plate, wxID_ANY);
        speaker_->SetMaxSize(FromDIP(wxSize(200, -1)));
        speaker_->SetToolTip(_("Where Monitor and arriving voice play. The radio's sound card is never offered."));
        auto* vol = new wxStaticText(plate, wxID_ANY, _("Volume"));
        volume_ = new wxSlider(plate, wxID_ANY, 0, (int)VOICE_VOLUME_MIN_DB, (int)VOICE_VOLUME_MAX_DB, wxDefaultPosition,
                               FromDIP(wxSize(110, -1)));
        volume_->SetToolTip(_("The speaker's volume, in dB"));
        arriving_ = new wxCheckBox(plate, wxID_ANY, _("Play arriving voice"));
        arriving_->SetToolTip(_("While the deck is open, voice that arrives plays by itself, in the order it came."));
        arriving_->SetValue(loadBool(keys::PLAY_ARRIVING_VOICE, true));
        review_ = new wxCheckBox(plate, wxID_ANY, _("Hold my clips for review"));
        review_->SetToolTip(_("Letting go of Push to talk keeps the clip here, with Monitor, Send and Discard, "
                            "instead of sending it at once."));
        status_ = new wxStaticText(plate, wxID_ANY, _("Esc while holding throws the clip away"), wxDefaultPosition,
                                   wxDefaultSize, wxST_ELLIPSIZE_END | wxST_NO_AUTORESIZE);
        inked(status_, true);
        // Standard widgets, but on the deck's plate: their text in its ink.
        for (wxWindow* w : std::initializer_list<wxWindow*>{sp, vol, arriving_, review_}) inked(w);
        auto* close = new wxButton(plate, wxID_CLOSE, _("Close"));
        strip->Add(sp, 0, wxALIGN_CENTER_VERTICAL);
        strip->Add(speaker_, 1, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(6));
        strip->Add(vol, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(14));
        strip->Add(volume_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(6));
        strip->Add(arriving_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(14));
        strip->Add(review_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(14));
        strip->Add(status_, 2, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(14));
        strip->Add(close, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(10));
        outer->Add(strip, 0, wxEXPAND | wxALL, FromDIP(10));
        close->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Close(); });
    }
    plate->SetSizer(outer);
    for (wxStaticText* t : {where_, gear_}) t->SetBackgroundColour(wxColour(0x1f, 0x1d, 0x1a));

    fitToPanel(plate);
    Bind(wxEVT_SHOW, [this, plate](wxShowEvent& e) {
        e.Skip();
        if (!e.IsShown()) return;
        CallAfter([this, plate]() {
            fitToPanel(plate);
            CentreOnParent();
        });
    });

    // The knobs.
    auto knobChanged = [this](wxCommandEvent&) {
        applySettings();
        saveSettings();
    };
    for (DeckKnob* k : {gain_, highPass_, noise_, target_})
    {
        k->Bind(wxEVT_SLIDER, knobChanged);
        k->Bind(wxEVT_TOGGLEBUTTON, knobChanged);
    }
    talk_->Bind(wxEVT_BUTTON, [this](wxCommandEvent& e) {
        if (e.GetInt()) talkDown();
        else talkUp();
    });
    monitor_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { toggleMonitor(); });
    reviewSend_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (talk_state_.sendReviewed()) sendClip();
    });
    reviewDiscard_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (!talk_state_.discardReviewed()) return;
        stopMonitor();
        status_->SetLabel(_("Clip thrown away"));
        lastSot_.clear();
        lastFrames_.clear();
    });
    review_->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) { saveSettings(); });
    arriving_->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) { saveBool(keys::PLAY_ARRIVING_VOICE, arriving_->GetValue()); });
    microphone_->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
        int i = microphone_->GetSelection();
        std::string name = i >= 0 && i < (int)micNames_.size() ? micNames_[(size_t)i] : std::string();
        saveString(keys::VOICE_MICROPHONE, name);
        hooks_.audio().chooseMicrophone(name);
    });
    speaker_->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
        int i = speaker_->GetSelection();
        std::string name = i >= 0 && i < (int)speakerNames_.size() ? speakerNames_[(size_t)i] : std::string();
        saveString(keys::VOICE_SPEAKER, name);
        hooks_.audio().chooseSpeaker(name);
    });
    volume_->Bind(wxEVT_SLIDER, [this](wxCommandEvent&) {
        // Settings > Voice keeps the same, through StationPrefs.
        StationPrefs p = loadStationPrefs();
        p.voice.volumeDb = volume_->GetValue();
        saveStationPrefs(p);
        hooks_.audio().setVolume(voiceGain(p.voice.volumeDb));
    });
    sendTo_->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
        showTarget();
        updateAirtime();
    });
    fillRates();
    rate_->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
        saveInt(keys::VOICE_DECK_RATE, voice::codecOf(chosenCodec())->bitsPerSecond);
        showCodec();
    });
}

void VoiceDeck::fillRates()
{
    rateCodecs_ = sotto_.available() ? sotto_.info().sends : std::vector<uint8_t>{voice::CODEC_SEND};
    wxArrayString items;
    for (uint8_t c : rateCodecs_) items.Add(wxString::Format("%d bit/s", voice::codecOf(c)->bitsPerSecond));
    rate_->Set(items);
    const uint8_t want = voice::codecForRate(loadInt(keys::VOICE_DECK_RATE, 2400));
    int pick = 0;
    for (size_t i = 0; i < rateCodecs_.size(); i++)
        if (rateCodecs_[i] == want) pick = (int)i;
    rate_->SetSelection(pick);
    rate_->Enable(rateCodecs_.size() > 1);
}

uint8_t VoiceDeck::chosenCodec() const
{
    const int i = rate_ ? rate_->GetSelection() : -1;
    return i >= 0 && i < (int)rateCodecs_.size() ? rateCodecs_[(size_t)i] : voice::CODEC_SEND;
}

//-------------------------------------------------------------------------
// Settings
//-------------------------------------------------------------------------

void VoiceDeck::loadSettings()
{
    settings_.inputGainDb = loadInt(keys::VOICE_DECK_GAIN, 0) / 10.0;
    settings_.highPassHz = loadInt(keys::VOICE_DECK_HIGH_PASS, 100);
    settings_.highPassIn = loadBool(keys::VOICE_DECK_HIGH_PASS_IN, true);
    settings_.noiseAmount = loadInt(keys::VOICE_DECK_NOISE, 70) / 100.0;
    settings_.noiseIn = loadBool(keys::VOICE_DECK_NOISE_IN, true);
    settings_.targetDb = loadInt(keys::VOICE_DECK_TARGET, (int)std::lround(voice::LEVEL_TARGET_DBFS * 10)) / 10.0;
    settings_.peakMode = loadBool(keys::VOICE_DECK_PEAKS, false);
    settings_ = settings_.clamped();
    const int leveller = loadInt(keys::VOICE_DECK_LEVELLER, std::numeric_limits<int>::min());
    if (leveller != std::numeric_limits<int>::min())
    {
        std::lock_guard<std::mutex> lock(mutex_);
        levellerKnown_ = true;
        levellerDb_ = leveller / 10.0;
    }
}

void VoiceDeck::saveSettings() const
{
    saveInt(keys::VOICE_DECK_GAIN, (int)std::lround(settings_.inputGainDb * 10));
    saveInt(keys::VOICE_DECK_HIGH_PASS, (int)std::lround(settings_.highPassHz));
    saveBool(keys::VOICE_DECK_HIGH_PASS_IN, settings_.highPassIn);
    saveInt(keys::VOICE_DECK_NOISE, (int)std::lround(settings_.noiseAmount * 100));
    saveBool(keys::VOICE_DECK_NOISE_IN, settings_.noiseIn);
    saveInt(keys::VOICE_DECK_TARGET, (int)std::lround(settings_.targetDb * 10));
    saveBool(keys::VOICE_DECK_PEAKS, settings_.peakMode);
    // The microphone has stopped by now (the close handler stops it first).
    if (levellerKnown_) saveInt(keys::VOICE_DECK_LEVELLER, (int)std::lround(levellerDb_ * 10));
    if (review_) saveBool(keys::VOICE_DECK_REVIEW, review_->GetValue());
}

void VoiceDeck::applySettings()
{
    settings_.inputGainDb = gain_->value();
    settings_.highPassHz = highPass_->value();
    settings_.highPassIn = highPass_->pushed();
    settings_.noiseAmount = noise_->value() / 100.0;
    settings_.noiseIn = noise_->pushed() && noise_->IsEnabled();
    settings_.targetDb = target_->value();
    settings_.peakMode = !target_->pushed();
    highPassLamp_->setLit(settings_.highPassIn);
    noiseLamp_->setLit(settings_.noiseIn);
    std::lock_guard<std::mutex> lock(mutex_);
    newSettings_ = true;
}

//-------------------------------------------------------------------------
// The audio thread
//-------------------------------------------------------------------------

void VoiceDeck::onSamples(const float* samples, size_t n, int rate)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (!chain_ || chain_->inputRate() != rate)
    {
        chain_ = std::make_unique<voice::Chain>(rate, denoise::makeRnNoise());
        newSettings_ = true;
        // The leveller carries on where it was, in the last deck or before
        // the microphone changed its rate.
        if (levellerKnown_) chain_->presetLevellerGain(levellerDb_);
    }
    if (newSettings_)
    {
        chain_->setSettings(settings_);
        newSettings_ = false;
    }
    scratch_.clear();
    chain_->process(samples, n, scratch_);
    if (recording_) coded_.insert(coded_.end(), scratch_.begin(), scratch_.end());
}

//-------------------------------------------------------------------------
// The window's clock
//-------------------------------------------------------------------------

void VoiceDeck::tick()
{
    const double seconds = TICK_MS / 1000.0;
    ticks_++;
    if (ticks_ % 15 == 1)
    {
        showDevices();
        showTarget();
        showCodec();
    }
    showMeters(seconds);
    drainCoded();
    if (talk_state_.phase() == deck::TalkPhase::Recording)
        talk_->setClock(utf8(deck::clockText((nowMs() - recordStartMs_) / 1000.0)));
    showClipLamps();
}

void VoiceDeck::showDevices()
{
    audio::VoiceStatus st = hooks_.audio().status();
    auto fill = [](wxChoice* choice, std::vector<std::string>& names, const std::vector<ear::GraphNode>& nodes,
                   const std::string& chosen) {
        std::vector<std::string> now{std::string()};
        wxArrayString labels;
        labels.Add(_("System default"));
        for (const ear::GraphNode& n : nodes)
        {
            now.push_back(n.name);
            labels.Add(utf8(voice::label(n)));
        }
        if (!chosen.empty() && std::find(now.begin(), now.end(), chosen) == now.end())
        {
            now.push_back(chosen);
            labels.Add(wxString::Format(_("%s (not here)"), utf8(chosen)));
        }
        if (now != names)
        {
            names = now;
            choice->Set(labels);
        }
        int at = (int)(std::find(names.begin(), names.end(), chosen) - names.begin());
        if (at < (int)names.size() && choice->GetSelection() != at) choice->SetSelection(at);
    };
    fill(microphone_, micNames_, st.devices.microphones, st.chosenMicrophone);
    fill(speaker_, speakerNames_, st.devices.speakers, st.chosenSpeaker);
    const int volume = (int)std::lround(loadStationPrefs().voice.volumeDb);
    if (volume_->GetValue() != volume) volume_->SetValue(volume);

    // Why the deck can't record, if it can't.
    wxString why;
    if (!st.available) why = utf8(st.problem.empty() ? tr("No sound system to record from") : st.problem);
    else if (!st.microphone.usable()) why = utf8(voice::describe(st.microphone, true));
    else if (st.microphonePermissionPending) why = _("Waiting for microphone permission");
    else if (!st.microphoneProblem.empty()) why = utf8(st.microphoneProblem);
    else if (!sotto_.available()) why = wxString::Format(_("Voice can't be coded: %s"), utf8(sotto_.info().why));
    bool canTalk = why.empty();
    if (talk_->IsEnabled() != canTalk && talk_state_.phase() != deck::TalkPhase::Recording) talk_->Enable(canTalk);
    // The line says why it can't, or which microphone it uses until a
    // clip has something to say.
    const wxString line = canTalk ? utf8(voice::describe(st.microphone, true)) : why;
    if (line != deviceLine_ && (status_->GetLabel().empty() || status_->GetLabel() == deviceLine_ || !canTalk))
        status_->SetLabel(line);
    deviceLine_ = line;
}

bool VoiceDeck::sendToBroadcast() const
{
    // The last entry is always the net.
    return targetNow_.peer.empty() || sendTo_->GetSelection() == (int)sendTo_->GetCount() - 1;
}

void VoiceDeck::showTarget()
{
    if (hooks_.target) targetNow_ = hooks_.target();
    wxArrayString items;
    if (!targetNow_.peer.empty()) items.Add(wxString::Format(_("%s (session)"), utf8(targetNow_.peer)));
    items.Add(_("D2G net"));
    bool same = items.size() == sendTo_->GetCount();
    for (size_t i = 0; same && i < items.size(); i++) same = items[i] == sendTo_->GetString((unsigned)i);
    if (!same)
    {
        sendTo_->Set(items);
        // A session, when one starts, is where clips go.
        sendTo_->SetSelection(0);
    }
    if (sendTo_->GetSelection() < 0) sendTo_->SetSelection(0);
    const bool broadcast = sendToBroadcast();
    where_->SetLabel(broadcast ? wxString(_("To the D2G net")) : wxString::Format(_("Session with %s"), utf8(targetNow_.peer)));
    const link::ModeInfo& mode = broadcast ? targetNow_.broadcastMode : targetNow_.sessionMode;
    const std::string& gearWords = broadcast ? targetNow_.broadcastGear : targetNow_.sessionGear;
    wxString gear = utf8(gearWords);
    if (mode.valid())
    {
        // The gear's words often name the mode already.
        if (!gear.Lower().Contains(utf8(mode.name).Lower())) gear += (gear.empty() ? wxString() : DOT) + utf8(mode.name);
        if (mode.secondsAtMax > 0)
        {
            double bps = 8.0 * mode.bytesPerCodeword * mode.maxCodewords / mode.secondsAtMax;
            gear += (gear.empty() ? wxString() : DOT) + wxString::Format("%.0f bit/s", bps);
        }
    }
    gear_->SetLabel(gear.empty() ? wxString(_("the host picks the gear")) : gear);
    airGear_->SetLabel(gearWords.empty() ? wxString("") : wxString::Format(_("at %s"), utf8(gearWords)));
    airGear_->SetToolTip(airGear_->GetLabel());
    fitLabel(where_);
    fitLabel(gear_);
    // Long gear words at a big font size can widen the deck.
    wxWindow* plate = gear_->GetParent()->GetParent();
    if (plate->GetBestSize().x > plate->GetClientSize().x) fitToPanel(plate);
    gear_->GetParent()->Layout();
}

void VoiceDeck::showMeters(double seconds)
{
    voice::Readings r;
    bool have = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (chain_)
        {
            r = chain_->takeReadings();
            have = true;
            if (r.speaking || levellerKnown_)
            {
                levellerKnown_ = true;
                levellerDb_ = r.levelGainDb;
            }
        }
    }
    activeNeedle_.step(have ? r.inputActiveDb : voice::LEVEL_FLOOR_DBFS, seconds);
    loudestNeedle_.step(have ? r.inputLoudestDb : voice::LEVEL_FLOOR_DBFS, seconds);
    active_->setNeedle(activeNeedle_.position());
    loudest_->setNeedle(loudestNeedle_.position());
    loudest_->setHold(loudestNeedle_.hold());
    wxString a = have && r.inputActiveDb > deck::ACTIVE_FLOOR_DBFS
                     ? utf8(deck::dbText(r.inputActiveDb, deck::ACTIVE_FLOOR_DBFS)) + " dBFS"
                     : wxString::FromUTF8("\xe2\x80\x94");
    if (activeText_->GetLabel() != a) activeText_->SetLabel(a);
    wxString l = utf8(deck::dbText(loudestNeedle_.position(), deck::LOUDEST_FLOOR_DBFS)) + DOT + _("hold") + " "
                 + utf8(deck::dbText(loudestNeedle_.hold(), deck::LOUDEST_FLOOR_DBFS));
    if (loudestText_->GetLabel() != l) loudestText_->SetLabel(l);
    if (have && r.clipped) clipTicks_ = CLIP_HOLD_TICKS;
    clip_->setLit(clipTicks_ > 0);
    if (clipTicks_ > 0) clipTicks_--;
    reduction_->setReduction(have ? std::max(0.0, -r.levellerGainDb) + r.limiterReductionDb : 0.0);
}

void VoiceDeck::showCodec()
{
    wxString text;
    if (!sotto_.available())
        text = _("sotto not loaded");
    else
    {
        const bool recording = talk_state_.phase() == deck::TalkPhase::Recording;
        const std::vector<voice::SottoFrame>& f = recording ? frames_ : lastFrames_;
        // The clip shown: the one being made, or the last; with none, what
        // Rate picks.
        const uint8_t codec = recording ? clipCodec_ : !f.empty() ? lastCodec_ : chosenCodec();
        const voice::Codec& c = *voice::codecOf(codec);
        text = wxString::Format("%d", (int)codec) + DOT
               + (codec == voice::CODEC_SOTTO_V38 ? utf8(versionOf(sotto_.info().format)) : utf8(c.name))
               + DOT + wxString::Format(wxPLURAL("%zu frame", "%zu frames", f.size()), f.size());
        size_t bytes = recording ? f.size() * voice::FRAME_BYTES : lastSot_.size();
        if (bytes) text += DOT + wxString::Format("%.1f kB", bytes / 1000.0);
    }
    if (codec_->GetLabel() != text) codec_->SetLabel(text);
    codec_->SetToolTip(sotto_.available() ? utf8(sotto_.info().format + " (" + sotto_.info().path + ")")
                                          : utf8(sotto_.info().why));
}

void VoiceDeck::showLevelCheck(const voice::LevelReport& report, bool have)
{
    auto set = [&](DeckLamp* lamp, wxStaticText* text, voice::Lamp colour, const wxString& words) {
        lamp->setColour(lampColour(colour));
        lamp->setLit(have);
        text->SetLabel(have ? words : wxString());
    };
    set(checkActive_, checkActiveText_, report.active,
        signedDb(report.activeDb) + "  " + _("target") + " " + signedDb(settings_.targetDb));
    set(checkLoudest_, checkLoudestText_, report.loudest,
        signedDb(report.loudestDb) + "  " + (report.clippedSamples ? _("clipped!") : _("under") + " " + signedDb(-7.0)));
    set(checkNoise_, checkNoiseText_, report.noise, wxString::Format(_("%.0f dB below voice"), report.marginDb));
}

void VoiceDeck::showClipLamps()
{
    const uint64_t now = nowMs();
    const deck::TalkPhase phase = talk_state_.phase();
    recLamp_->setLit(phase == deck::TalkPhase::Recording);
    codingLamp_->setLit(phase == deck::TalkPhase::Coding || (codingSinceMs_ && now - codingSinceMs_ < CODING_LAMP_MS));
    if (!lastPath_.empty() && hooks_.clipAir && ticks_ % 5 == 0) lastAir_ = hooks_.clipAir(lastPath_);
    queuedLamp_->setLit(lastAir_ == deck::ClipAir::Queued);
    sendingLamp_->setLit(lastAir_ == deck::ClipAir::Sending);
    talk_->setHeld(phase == deck::TalkPhase::Recording);
    const bool review = phase == deck::TalkPhase::Review;
    if (reviewSend_->IsShown() != review)
    {
        reviewSend_->Show(review);
        reviewDiscard_->Show(review);
        reviewSend_->GetParent()->Layout();
    }
    const bool canMonitor = talk_state_.canMonitor(!lastFrames_.empty()) && sotto_.available();
    if (monitor_->IsEnabled() != (canMonitor || talk_state_.monitoring())) monitor_->Enable(canMonitor || talk_state_.monitoring());
    wxString label = talk_state_.monitoring() ? _("Stop") : _("Monitor");
    if (monitor_->GetLabel() != label) monitor_->SetLabel(label);
}

//-------------------------------------------------------------------------
// Push to talk
//-------------------------------------------------------------------------

void VoiceDeck::talkDown()
{
    if (!talk_->IsEnabled()) return;
    const bool wasReview = talk_state_.phase() == deck::TalkPhase::Review;
    if (talk_state_.phase() == deck::TalkPhase::Recording || talk_state_.phase() == deck::TalkPhase::Coding) return;
    clipCodec_ = chosenCodec();
    encoder_ = sotto_.encoder(clipCodec_);
    if (!encoder_)
    {
        status_->SetLabel(wxString::Format(_("Voice can't be coded: %s"), utf8(sotto_.info().why)));
        return;
    }
    // Monitor stops at once, and others' voice waits.
    if (talk_state_.press()) hooks_.audio().stopPlaying();
    if (hooks_.holdPlayback) hooks_.holdPlayback(true);
    if (wasReview) status_->SetLabel(_("The clip held for review was thrown away"));
    else status_->SetLabel(_("Recording"));
    frames_.clear();
    scope_->clear();
    showLevelCheck(voice::LevelReport(), false);
    recordStartMs_ = nowMs();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        coded_.clear();
        if (chain_) chain_->startClip();
        recording_ = true;
    }
    showClipLamps();
}

void VoiceDeck::talkUp()
{
    if (!talk_state_.release()) return;
    codingSinceMs_ = nowMs();
    showClipLamps();
    finishClip();
}

void VoiceDeck::discardClip()
{
    if (!talk_state_.discard()) return;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        recording_ = false;
        coded_.clear();
        if (chain_)
        {
            std::vector<float> drop;
            chain_->finish(drop);
        }
    }
    encoder_.reset();
    frames_.clear();
    scope_->clear();
    talk_->setClock("");
    if (hooks_.holdPlayback) hooks_.holdPlayback(false);
    status_->SetLabel(_("Clip thrown away"));
    updateAirtime();
    showClipLamps();
}

void VoiceDeck::drainCoded()
{
    if (talk_state_.phase() != deck::TalkPhase::Recording || !encoder_) return;
    std::vector<float> pcm;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        pcm.swap(coded_);
    }
    if (pcm.empty()) return;
    std::vector<int16_t> samples(pcm.size());
    voice::toPcm16(pcm.data(), pcm.size(), samples.data());
    size_t before = frames_.size();
    encoder_->push(samples.data(), samples.size(), frames_);
    for (size_t i = before; i < frames_.size(); i++)
    {
        const voice::FrameLook f = voice::lookOf(frames_[i], clipCodec_);
        scope_->add(f.voiced ? f.pitchHz : 0.0, f.dbfs);
    }
    if (frames_.size() != before) updateAirtime();
}

void VoiceDeck::finishClip()
{
    voice::LevelReport report;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        recording_ = false;
        if (chain_)
        {
            // The chain's last 30 ms or so, then the clip's Level check.
            chain_->finish(coded_);
            report = chain_->levelReport();
        }
    }
    // The encoder's look-ahead, then the clip is whole.
    {
        std::vector<float> pcm;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            pcm.swap(coded_);
        }
        if (encoder_)
        {
            std::vector<int16_t> samples(pcm.size());
            voice::toPcm16(pcm.data(), pcm.size(), samples.data());
            encoder_->push(samples.data(), samples.size(), frames_);
            encoder_->flush(frames_);
        }
    }
    encoder_.reset();
    talk_->setClock("");
    if (hooks_.holdPlayback) hooks_.holdPlayback(false);

    std::vector<uint8_t> sot = voice::makeSot(frames_, voice::PauseGate(), clipCodec_);
    const bool empty = sot.empty();
    showLevelCheck(report, report.speech);
    talk_state_.coded(review_->GetValue(), empty);
    if (empty)
    {
        status_->SetLabel(frames_.size() > voice::codecOf(clipCodec_)->maxFrames()
                              ? _("Too long to send")
                              : _("Nothing but silence: nothing sent"));
        frames_.clear();
        updateAirtime();
        showClipLamps();
        return;
    }
    lastFrames_ = frames_;
    lastCodec_ = clipCodec_;
    lastSot_ = std::move(sot);
    updateAirtime();
    if (talk_state_.phase() == deck::TalkPhase::Review)
    {
        // Held: Monitor, Send or Discard.
        status_->SetLabel(_("Held for review: Monitor to hear it, then Send or Discard"));
        showClipLamps();
        return;
    }
    sendClip();
}

void VoiceDeck::sendClip()
{
    if (lastSot_.empty() || !hooks_.send) return;
    const bool broadcast = sendToBroadcast();
    std::string error;
    std::string path = hooks_.send(lastSot_, broadcast, error);
    if (path.empty())
    {
        status_->SetLabel(utf8(error.empty() ? tr("The clip couldn't be sent") : error));
        return;
    }
    lastPath_ = path;
    lastAir_ = deck::ClipAir::Queued;
    double speech = lastFrames_.size() * voice::codecOf(lastCodec_)->frameSeconds();
    status_->SetLabel(broadcast ? wxString::Format(_("Sent %s of speech, %.1f kB, to the net"),
                                                   utf8(deck::clockText(speech)), lastSot_.size() / 1000.0)
                                : wxString::Format(_("Sent %s of speech, %.1f kB, to %s"), utf8(deck::clockText(speech)),
                                                   lastSot_.size() / 1000.0, utf8(targetNow_.peer)));
    showClipLamps();
}

void VoiceDeck::updateAirtime()
{
    deck::AirBar bar;
    bar.maxSeconds = std::max(voice::MIN_MAX_AIR_SECONDS, loadInt(keys::VOICE_MAX_AIR, voice::DEFAULT_MAX_AIR_SECONDS));
    const bool recording = talk_state_.phase() == deck::TalkPhase::Recording;
    const std::vector<voice::SottoFrame>& frames = recording ? frames_ : lastFrames_;
    const uint8_t codec = recording ? clipCodec_ : lastCodec_;
    bar.speechSeconds = frames.size() * voice::codecOf(codec)->frameSeconds();
    uint64_t bytes = recording ? voice::makeSot(frames, voice::PauseGate(), codec).size() : lastSot_.size();
    if (bytes)
    {
        if (sendToBroadcast())
        {
            if (targetNow_.broadcastMode.valid())
                bar.airSeconds = voice::broadcastAirSeconds(bytes, "voice.sot", targetNow_.callsign, targetNow_.broadcastMode);
        }
        else
            bar.airSeconds = voice::sessionAirSeconds(bytes, targetNow_.sessionBytesPerSecond);
    }
    airtime_->set(bar);
    wxString words = bytes ? utf8(bar.words()) : wxString();
    if (bytes && bar.airSeconds <= 0) words = wxString::Format(_("%s of speech; airtime unknown"), utf8(deck::clockText(bar.speechSeconds)));
    if (airWords_->GetLabel() != words) airWords_->SetLabel(words);
}

//-------------------------------------------------------------------------
// Monitor
//-------------------------------------------------------------------------

void VoiceDeck::toggleMonitor()
{
    if (talk_state_.monitoring())
    {
        stopMonitor();
        return;
    }
    if (!talk_state_.startMonitor(!lastFrames_.empty())) return;
    // The clip as it goes: read back from its file, silences and all.
    voice::Clip clip;
    std::vector<voice::SottoFrame> frames = lastFrames_;
    std::vector<uint8_t> good;
    uint8_t codec = lastCodec_;
    if (voice::readSot(lastSot_, clip) == voice::ReadResult::Ok)
    {
        frames.assign(clip.frames.begin(), clip.frames.end());
        good = clip.good;
        codec = clip.codec;
    }
    auto dec = sotto_.decoder(codec);
    if (!dec)
    {
        talk_state_.stopMonitor();
        return;
    }
    std::vector<float> sound = voice::toFloat(dec->decodeClip(frames, good));
    std::weak_ptr<bool> alive = alive_;
    hooks_.audio().play(std::move(sound), voice::SOTTO_RATE, [this, alive](bool) {
        wxTheApp->CallAfter([this, alive]() {
            if (alive.expired() || !*alive.lock()) return;
            talk_state_.stopMonitor();
            showClipLamps();
        });
    });
    showClipLamps();
}

void VoiceDeck::stopMonitor()
{
    if (!talk_state_.monitoring()) return;
    talk_state_.stopMonitor();
    hooks_.audio().stopPlaying();
    showClipLamps();
}

//-------------------------------------------------------------------------
// Keys
//-------------------------------------------------------------------------

bool VoiceDeck::spaceIsTalk() const
{
    // A dropdown, box, button or slider with focus keeps its own Space.
    wxWindow* focus = wxWindow::FindFocus();
    if (!focus) return true;
    return !(wxDynamicCast(focus, wxChoice) || wxDynamicCast(focus, wxCheckBox) || wxDynamicCast(focus, wxButton)
             || wxDynamicCast(focus, wxSlider));
}

void VoiceDeck::onCharHook(wxKeyEvent& e)
{
    const int key = e.GetKeyCode();
    if (key == WXK_ESCAPE && talk_state_.phase() == deck::TalkPhase::Recording)
    {
        spaceHeld_ = false;
        discardClip();
        return;
    }
    if (key == WXK_SPACE && spaceIsTalk())
    {
        // Held down, the key repeats: only the first press counts.
        if (!spaceHeld_ && talk_state_.phase() != deck::TalkPhase::Recording)
        {
            spaceHeld_ = true;
            talkDown();
        }
        return;
    }
    e.Skip();
}

void VoiceDeck::onKeyUp(wxKeyEvent& e)
{
    if (e.GetKeyCode() == WXK_SPACE && spaceHeld_)
    {
        spaceHeld_ = false;
        talkUp();
        return;
    }
    e.Skip();
}

void VoiceDeck::bindKeyUp(wxWindow* w)
{
    w->Bind(wxEVT_KEY_UP, &VoiceDeck::onKeyUp, this);
    for (wxWindow* child : w->GetChildren()) bindKeyUp(child);
}
