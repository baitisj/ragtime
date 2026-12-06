#ifndef RAGTIME_SETTINGS_DIALOG_H
#define RAGTIME_SETTINGS_DIALOG_H

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <wx/dialog.h>
#include <wx/timer.h>

#include "Prefs.h"
#include "RigConnection.h"
#include "ragtime/audio/VoiceAudio.h"
#include "ragtime/rig/HamlibRig.h"

class wxButton;
class wxCheckBox;
class wxChoice;
class wxComboBox;
class wxDirPickerCtrl;
class wxGauge;
class wxSlider;
class wxNotebook;
class wxRadioButton;
class wxSpinCtrl;
class wxSpinCtrlDouble;
class wxStaticText;
class wxTextCtrl;

// Settings, in four tabs.
//
// Station: the callsign and locator Ragtime sends, where data2g-host is,
// where files go (the received folder, and the stations whose files are
// saved without asking), whether our broadcast chat is sealed, and how
// repairs go (the slowest gear, the caps).
//
// Rig: how Ragtime knows the radio (radio::RigSettings). No rig; the dial
// read from a rigctld already running, with a Test button that asks it
// the dial and says what happened; or the rig opened with Hamlib, any
// rig Hamlib knows, with its port, the serial settings and the backend's
// own, a Test button that reads the dial, and "Key the rig when
// data2g-host keys" (off by default). Then receive only outside the US
// data segments.
//
// Voice: the microphone and speaker voice messages use (audio::VoiceAudio),
// never the radio's sound card, which is listed apart with why; Test on
// each (three seconds recorded, what the level says, played back; a chime),
// and the speaker's volume.
//
// Spotting: report the stations heard to PSKReporter, and show who hears
// us from its MQTT feed (docs/PSKREPORTER.md), both off by default; our
// locator in full or as four characters, the antenna, and how it is going.
//
// Small enough for a 1366x768 screen.
class SettingsDialog : public wxDialog
{
public:
    enum class Page
    {
        Station,
        Rig,
        Voice,
        Spotting,
    };

    // gears: the gearshift's ladder, most robust first, as (Data2G's mode,
    // what to call it), for the slowest repair gear. openRig: how the rig
    // Ragtime has open is doing, if it is open with these settings (its
    // port is taken, so Test reports it instead); empty otherwise.
    // txLevel: data2g-host's transmit level now (TXPOWER), none if the
    // host isn't connected or has no TXPOWER. setTxLevel sends a level to
    // the host: called as the operator turns the TX level, a few times a
    // second at most, so the ALC can be watched on the fly.
    SettingsDialog(wxWindow* parent, const StationPrefs& prefs,
                   const std::vector<std::pair<std::string, std::string>>& gears,
                   std::function<std::string(const ragtime::radio::RigSettings&)> openRig, Page page,
                   std::optional<double> txLevel = std::nullopt,
                   std::function<void(double)> setTxLevel = nullptr,
                   std::function<void()> openPhones = nullptr);
    ~SettingsDialog() override;

    StationPrefs prefs() const;
    // Saves the language picked, if it changed: true then, for a word
    // that it takes effect at the next start.
    bool saveLanguage() const;
    // How spotting is going, for the Spotting tab: "Sent 12 stations,
    // the last at 16:04Z; the next in 3 minutes."
    void setSpotStatus(const std::string& status);
    // Once the dialog has closed: with OK, sends the TX level if the last
    // turn hasn't gone yet; with Cancel, puts back the level it opened
    // with. It is the host's, never kept in Ragtime's settings.
    void finishTxLevel(bool ok);

private:
    wxWindow* stationPage(wxNotebook* book, const StationPrefs& prefs,
                          const std::vector<std::pair<std::string, std::string>>& gears,
                          std::optional<double> txLevel);
    wxWindow* rigPage(wxNotebook* book, const StationPrefs& prefs);
    wxWindow* voicePage(wxNotebook* book, const StationPrefs& prefs);
    wxWindow* spottingPage(wxNotebook* book, const StationPrefs& prefs);
    void startVoice();
    void onVoiceTimer();
    void showVoiceDevices(const ragtime::audio::VoiceStatus& status);
    std::string pickedMicrophone() const;
    std::string pickedSpeaker() const;
    void testMicrophone();
    void testSpeaker();
    void finishVoiceTest();
    ragtime::radio::RigSettings rig() const;
    // The model picked, if Hamlib knows it.
    const ragtime::rig::Model* pickedModel() const;
    void fillModels(int pick);
    void modelPicked();
    void test();
    void onTestTimer(wxTimerEvent& event);
    void testRigctld();
    void onRigctldTimer();
    bool TransferDataFromWindow() override;
    void check();

    // Station.
    wxTextCtrl* callsign_ = nullptr;
    wxTextCtrl* locator_ = nullptr;
    wxChoice* language_ = nullptr;
    wxTextCtrl* host_ = nullptr;
    wxSpinCtrl* kissPort_ = nullptr;
    wxSpinCtrl* commandPort_ = nullptr;
    wxSpinCtrl* plainBytes_ = nullptr;
    wxSpinCtrlDouble* plainSeconds_ = nullptr;
    wxStaticText* dataPort_ = nullptr;
    wxSpinCtrlDouble* txLevel_ = nullptr;
    std::optional<double> hostTxLevel_;     // the host's, as the dialog opened
    std::optional<double> sentTxLevel_;     // the last sent as the knob turned
    std::function<void(double)> setTxLevel_;
    wxTimer txLevelTimer_;                  // paces sends while the knob turns
    void sendTxLevel();
    wxDirPickerCtrl* received_ = nullptr;
    wxTextCtrl* autoAccept_ = nullptr;
    wxCheckBox* pictures_ = nullptr;
    bool sealChat_ = false;  // on the Settings menu now, kept as it came
    wxCheckBox* answerRollCalls_ = nullptr;
    wxCheckBox* qrtOnClose_ = nullptr;
    wxCheckBox* askQsy_ = nullptr;
    wxCheckBox* notifyBroadcast_ = nullptr;
    wxSpinCtrl* slowRepair_ = nullptr;
    wxChoice* repairFloor_ = nullptr;
    std::vector<std::string> floorModes_;   // repairFloor_'s, in order; "" first
    wxCheckBox* repairCap_ = nullptr;
    wxSpinCtrl* repairCapMinutes_ = nullptr;
    wxCheckBox* seatOn_ = nullptr;
    wxSpinCtrl* seatPort_ = nullptr;
    wxCheckBox* controlOn_ = nullptr;   // ragtimectl's socket (Unix only)
    std::function<void()> openPhones_;

    // Spotting.
    wxCheckBox* spotReport_ = nullptr;
    wxCheckBox* spotFeed_ = nullptr;
    wxCheckBox* spotFourChar_ = nullptr;
    wxTextCtrl* spotAntenna_ = nullptr;
    wxStaticText* spotNeeds_ = nullptr;
    wxStaticText* spotStatus_ = nullptr;

    // Rig.
    wxRadioButton* noRig_ = nullptr;
    wxRadioButton* useRigctld_ = nullptr;
    wxRadioButton* useHamlib_ = nullptr;
    wxTextCtrl* rigctldHost_ = nullptr;
    wxSpinCtrl* rigctldPort_ = nullptr;
    wxButton* rigctldTest_ = nullptr;
    wxStaticText* rigctldResult_ = nullptr;
    wxChoice* maker_ = nullptr;
    wxChoice* model_ = nullptr;
    std::vector<ragtime::rig::Model> models_;      // Hamlib's, by maker and name
    std::vector<std::string> makers_;              // maker_'s, in order
    std::vector<size_t> shown_;                    // models_ indices in model_, in order
    int unknownModel_ = 0;                         // a saved model this Hamlib doesn't know
    wxComboBox* port_ = nullptr;
    wxChoice* baud_ = nullptr;
    wxChoice* dataBits_ = nullptr;
    wxChoice* stopBits_ = nullptr;
    wxChoice* parity_ = nullptr;
    wxChoice* handshake_ = nullptr;
    wxChoice* dtr_ = nullptr;
    wxChoice* rts_ = nullptr;
    std::vector<wxWindow*> serial_;                // the serial settings and their labels
    wxTextCtrl* backend_ = nullptr;
    wxSpinCtrl* poll_ = nullptr;
    wxButton* testButton_ = nullptr;
    wxStaticText* testResult_ = nullptr;
    wxCheckBox* keyRig_ = nullptr;
    wxCheckBox* swrTrip_ = nullptr;
    wxCheckBox* earFilters_ = nullptr;
    wxChoice* ptt_ = nullptr;
    wxComboBox* pttPort_ = nullptr;
    std::vector<wxWindow*> keying_;                // what keyRig_ enables
    wxCheckBox* usSegmentsOnly_ = nullptr;

    // Voice.
    wxChoice* microphone_ = nullptr;
    wxChoice* speaker_ = nullptr;
    std::vector<std::string> microphoneNames_;     // microphone_'s, in order; "" (the default) first
    std::vector<std::string> speakerNames_;
    std::string shownDevices_;                     // what the lists were filled from
    wxButton* microphoneTest_ = nullptr;
    wxButton* speakerTest_ = nullptr;
    wxGauge* level_ = nullptr;
    wxStaticText* microphoneStatus_ = nullptr;
    wxStaticText* speakerStatus_ = nullptr;
    wxSlider* volume_ = nullptr;
    wxStaticText* volumeLabel_ = nullptr;
    wxStaticText* radioCards_ = nullptr;
    wxButton* forgetRadio_ = nullptr;
    std::unique_ptr<ragtime::audio::VoiceAudio> voice_;
    wxTimer voiceTimer_;
    std::vector<std::string> rememberedRadio_;
    enum class VoiceTest
    {
        None,
        Recording,
        Playing,
    } voiceTest_ = VoiceTest::None;
    int64_t voiceTestMs_ = 0;
    std::string voiceTestResult_;                  // the microphone Test's verdict, kept while it plays back
    std::mutex testMutex_;                         // the audio thread adds, the timer reads
    std::vector<float> testSamples_;
    int testRate_ = 0;
    std::size_t testLevelFrom_ = 0;                // the meter has read up to here
    std::atomic<int> testFinished_{-1};            // the play back's finished: -1 not yet, 0 stopped, 1 heard

    wxStaticText* problem_ = nullptr;

    std::function<std::string(const ragtime::radio::RigSettings&)> openRig_;
    std::unique_ptr<ragtime::rig::HamlibRig> testRig_;
    wxTimer testTimer_;
    int testTicks_ = 0;
    std::unique_ptr<RigConnection> rigctldProbe_;
    wxTimer rigctldTimer_;
    int rigctldTicks_ = 0;
};

#endif
