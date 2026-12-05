#ifndef RAGTIME_CONNECTION_BAR_H
#define RAGTIME_CONNECTION_BAR_H

#include <optional>

#include <wx/panel.h>

class SwrBar;
class TxLamp;
class ToggleSwitch;
class wxBoxSizer;
class wxButton;
class wxCheckBox;
class wxGauge;
class wxStaticText;
class wxToggleButton;
class wxBitmapToggleButton;

// The bar across the top of the window, left to right: my callsign, the group
// D2G, the radio's dial (while Ragtime reads it through rigctld or Hamlib:
// a dropdown of hot frequencies, DialMenu, that tunes the rig), the tune
// button that starts the rig's antenna tuner (shown only for a rig that has
// one), the ear that opens the Ear, the 500 Hz switch, Accept sessions, Pause sending, Auto ALC
// with its level meter (the rig's ALC, read through Hamlib while
// transmitting) with the SWR bar under it, and the TX light. The window wires
// the controls; the bar only lays them out and keeps their looks.
class ConnectionBar : public wxPanel
{
public:
    explicit ConnectionBar(wxWindow* parent);

    void setCallsign(const wxString& callsign);
    // "Group D2G" on data2g-host, "KISS without extensions" on a modem with no
    // groups.
    void setPlainKiss(bool plain);
    void setNarrow(bool narrow);
    void setPaused(bool paused);
    // The dial, "14.105 MHz · 20 m", in red with "Receive only" when
    // sending is held; empty hides it. Its arrow says it drops down.
    void setDial(const wxString& text, const wxString& tip, bool held);
    // The rig's ALC: the meter at percent (0 between bursts), the reading
    // beside it, red when warn, and their tooltip. Not readable greys them.
    void setAlc(bool readable, int percent, const wxString& text, const wxString& tip, bool warn);
    // The rig's SWR: the bar at swr (nullopt: empty), the reading beside
    // it, red when warn, the trip, and their tooltip.
    // The ear button, lit while the Ear is open.
    void setEarOpen(bool open);
    // The tune button: shown for a rig that can start its antenna tuner,
    // greyed when it can't be started now, lit while it tunes.
    void setTuner(bool shown, bool enabled, bool lit, const wxString& tip);
    void setSwr(bool readable, std::optional<double> swr, const wxString& text, const wxString& tip, bool warn,
                bool tripped);

    wxButton* dial = nullptr;              // the dial: DialMenu's
    wxBitmapToggleButton* ear = nullptr;   // opens and closes the Ear
    wxBitmapToggleButton* tuner = nullptr; // starts the rig's antenna tuner
    ToggleSwitch* narrow = nullptr;  // on: 500 Hz modes only (BW500)
    wxCheckBox* acceptSessions = nullptr;
    wxToggleButton* pause = nullptr;
    wxCheckBox* autoAlc = nullptr;
    wxGauge* alcMeter = nullptr;
    wxStaticText* alcReading = nullptr;
    SwrBar* swrBar = nullptr;
    wxStaticText* swrReading = nullptr;
    TxLamp* tx = nullptr;

private:
    void lightToggle(wxToggleButton* button);
    void arrange(int width);

    wxBoxSizer* left_ = nullptr;
    wxBoxSizer* right_ = nullptr;
    wxBoxSizer* first_ = nullptr;
    wxBoxSizer* second_ = nullptr;
    bool twoRows_ = false;

    wxStaticText* callsign_ = nullptr;
    wxStaticText* group_ = nullptr;
    bool held_ = false;
    bool alcWarn_ = false;
    bool swrWarn_ = false;
};

#endif
