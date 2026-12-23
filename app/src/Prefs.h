#ifndef RAGTIME_PREFS_H
#define RAGTIME_PREFS_H

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "ragtime/broadcast/Seals.h"
#include "ragtime/broadcast/Stations.h"
#include "ragtime/ear/FilterControl.h"
#include "ragtime/gearbox/Gearbox.h"
#include "ragtime/radio/Gpsd.h"
#include "ragtime/radio/RigFilter.h"
#include "ragtime/radio/RigSettings.h"

// Settings > Voice: the microphone and speaker voice messages use, by
// node name (PipeWire) or endpoint id (Windows), empty for the system's
// default, and the speaker's volume in dB (keys::VOICE_*).
struct VoicePrefs
{
    std::string microphone;
    std::string speaker;
    double volumeDb = 0.0;
};

constexpr double VOICE_VOLUME_MIN_DB = -30.0;
constexpr double VOICE_VOLUME_MAX_DB = 6.0;
// The volume as audio::VoiceAudio::setVolume takes it.
float voiceGain(double volumeDb);

// What Ragtime remembers between runs, in wxConfig (~/.Ragtime on Linux,
// the registry on Windows, or the file given with --config). One place for
// the keys, so the window, the dialogs and the connection agree on them.
struct StationPrefs
{
    std::string callsign;
    std::string locator;
    // The locator follows gpsd's position, asked for this often
    // (radio/Gpsd.h); locator holds the last one it gave.
    bool gpsdPoll = false;
    std::string gpsdAddress = ragtime::radio::GPSD_HOST;    // with ":port", or gpsd's own
    int gpsdMinutes = ragtime::radio::GPSD_MINUTES;
    std::string host = "127.0.0.1";
    int kissPort = 8100;
    int commandPort = 8300;     // the session data port is the next one
    // A KISS modem that isn't Data2G (KISS without extensions, link/PlainKiss.h): its
    // frame size in bytes and the seconds a frame takes on the air.
    int plainFrameBytes = 120;
    double plainFrameSeconds = 4.0;
    std::string receivedFolder; // where files saved from a session go
    std::vector<std::string> autoAccept;   // stations whose files are saved without asking
    bool sealChat = false;      // our broadcast chat is sealed too (files always are)
    bool answerRollCalls = true;    // check in by Hand to the roll calls heard
    bool qrtOnClose = true;     // ask to send a QRT on D2G when Ragtime closes
    bool askQsy = true;         // offer a QSY when a frequency is picked on the dial
    // A desktop notification for every message heard on D2G with the
    // window in the background; off, only for those addressed to us.
    bool notifyBroadcast = true;
    // Pictures up to picture::AUTO_PICTURE_BYTES are received without
    // asking, from anyone, and show as they come.
    bool picturesAsTheyCome = true;
    // A repair round may spend this long in gears slower than its own, for
    // stations that hear us weakly (Seals::setSlowResendSeconds).
    int slowRepairMinutes = (int)(ragtime::broadcast::Seals::SLOW_RESEND_SECONDS / 60);
    // Repairs never go slower than this mode (Data2G's name; empty: as
    // slow as an asker needs), and a file's repairs close once they have
    // taken this much airtime (Seals::setRepairFloor, setRepairCapSeconds).
    std::string repairFloor;
    bool repairCap = true;
    int repairCapMinutes = 30;
    // Settings > Rig: the dial, read (never set) from rigctld or from the
    // rig opened with Hamlib, for the path log's bands and the data
    // segment check below; and keying the rig at data2g-host's PTT.
    ragtime::radio::RigSettings rig;
    // Receive only outside the US data segments, and while the dial isn't
    // known (needs a rig).
    bool usSegmentsOnly = false;
    VoicePrefs voice;
    // Settings > Spotting (docs/PSKREPORTER.md), both off by default: send
    // the stations heard to PSKReporter, and read who hears us from its
    // MQTT feed. Our locator goes as Settings has it, or cut to its four
    // characters; the antenna is free text.
    bool spotReport = false;
    bool spotFeed = false;
    bool spotFourCharLocator = false;
    std::string spotAntenna;
    // The desktop seat (docs/ANDROID.md, "The desktop seat"): a phone
    // running Raggety may sit at this station over the LAN, on this TCP
    // port. Off by default.
    bool seatOn = false;
    int seatPort = 8340;
    // The control socket for ragtimectl (docs/CONTROL_SOCKET.md): a Unix
    // socket for programs of this user on this computer. Off by default;
    // RAGTIME_CONTROL_SOCKET overrides it either way.
    bool controlSocketOn = false;

    bool readsDial() const { return rig.source != ragtime::radio::RigSource::None; }
};

constexpr int SLOW_REPAIR_MIN_MINUTES = 1;
constexpr int SLOW_REPAIR_MAX_MINUTES = 60;
constexpr int REPAIR_CAP_MIN_MINUTES = 1;
constexpr int REPAIR_CAP_MAX_MINUTES = 240;

StationPrefs loadStationPrefs();
void saveStationPrefs(const StationPrefs& prefs);

bool loadBool(const char* key, bool fallback);
void saveBool(const char* key, bool value);
int loadInt(const char* key, int fallback);
void saveInt(const char* key, int value);
std::string loadString(const char* key, const std::string& fallback);
void saveString(const char* key, const std::string& value);

// The Ear's presets (1 to EAR_PRESETS) and its calibrations of the twin
// PBT, by rig (RigControl::rigKey) and mode, and for calibrations the
// width: under /Ear/Presets and /Ear/Calibration.
constexpr int EAR_PRESETS = 4;
std::optional<ragtime::radio::RigFilter> loadEarPreset(const std::string& rig, const std::string& mode, int n);
void saveEarPreset(const std::string& rig, int n, const ragtime::radio::RigFilter& filter);
// What Calibrate learned, if it has run for this rig, mode and width.
std::optional<ragtime::ear::KnobModel> loadEarCalibration(const std::string& rig, const std::string& mode,
                                                          int widthHz);
void saveEarCalibration(const std::string& rig, const std::string& mode, int widthHz,
                        const ragtime::ear::KnobModel& model);
// Where the notch's position puts it, as learned for this rig and mode
// (/Ear/Notch), or the IC-7100's line.
ragtime::ear::NotchModel loadEarNotch(const std::string& rig, const std::string& mode);
void saveEarNotch(const std::string& rig, const std::string& mode, const ragtime::ear::NotchModel& model);

// The radio's sound cards voice has seen data2g-host use, left out of its
// lists while data2g-host is stopped (voice::rememberRadio).
std::vector<std::string> loadVoiceRadioCards();
void saveVoiceRadioCards(const std::vector<std::string>& names);

// The broadcast numbering is kept across restarts, one for each callsign
// (docs/PROTOCOL.md, "Sequence numbers").
uint32_t loadNewestItem(const std::string& callsign);
void saveNewestItem(const std::string& callsign, uint32_t newest);

// Our seal chain on the group (docs/PROTOCOL.md, "Seals and repair"): the
// newest seal's number and digest, kept with the numbering so the next
// seal after a restart names the last one.
ragtime::broadcast::Seals::Chain loadSealChain(const std::string& callsign);
void saveSealChain(const std::string& callsign, const ragtime::broadcast::Seals::Chain& chain);

// The station list's table columns, in order, and its sort.
std::vector<ragtime::broadcast::Column> loadColumns();
void saveColumns(const std::vector<ragtime::broadcast::Column>& columns);

// The gearshift's width, path, Auto and chosen gear.
void loadGearshift(ragtime::gearbox::Gearshift& shift);
void saveGearshift(const ragtime::gearbox::Gearshift& shift);

// Files: where received files go (by
// default "Ragtime received" in the documents folder), and the stations
// whose session files are taken without asking.
std::string receivedFolder();
void saveReceivedFolder(const std::string& folder);
std::vector<std::string> loadAutoAccept();
void saveAutoAccept(const std::vector<std::string>& calls);

// The watch list's lasting bells (WatchList::calls()).
std::vector<std::string> loadWatchList();
void saveWatchList(const std::vector<std::string>& calls);

// --config's file, when one was given ("" for the usual place).
void setConfigPath(const std::string& path);
// Where Ragtime keeps its own files (the files log, the path log):
// ~/.local/share/ragtime on Linux ($XDG_DATA_HOME/ragtime when that is
// set), %APPDATA%\Ragtime on Windows. Not wx's user data folder, which on
// Linux is ~/.Ragtime, the settings file itself. It may not exist yet.
std::string appDataDir();
// The Files tab's lasting log (finished transfers and kept part files):
// beside the --config file, or in appDataDir().
std::string filesLogPath();
// The Session tab's lasting log, a file per station: beside the --config
// file (<config>.sessions), or appDataDir()/sessions.
std::string sessionLogDir();
// The Broadcast tab's lasting log: beside the --config file
// (<config>.broadcast.log), or appDataDir()/broadcast.log.
std::string broadcastLogPath();
// The flight recorder's files (docs/FLIGHT_RECORDER.md): beside the
// --config file (<config>.flight), or appDataDir()/flight.
std::string flightRecorderDir();
// Broadcast files not yet whole, a file each, kept a week so a restart can
// still ask for repairs: beside the --config file (<config>.broadcast-parts),
// or appDataDir()/broadcast-parts.
std::string broadcastPartsDir();
// The path log, a line for every burst heard, appended and never cut:
// beside the --config file (<config>.paths.log), or appDataDir()/paths.log.
std::string pathLogPath();
// The pictures we send, as they went (JPEG 2000 or Cool-chic), kept to repair
// and to show: beside the --config file (<config>.sent-pictures), or
// appDataDir()/sent-pictures; each in a folder of its own, named by the UTC
// time it went, so it keeps its name.
std::string sentPicturesDir();
// Pictures made ahead of time, ready to send (picture::SendStore): beside
// the --config file (<config>.sends), or appDataDir()/sends; each in a
// folder of its own.
std::string sendsDir();
// The voice messages we send (.sot files), kept to repair and to play
// again: beside the --config file (<config>.sent-voice), or
// appDataDir()/sent-voice; each in a folder of its own, as pictures are.
std::string sentVoiceDir();
// What phones seated here upload to send (pictures, voice, files): beside
// the --config file (<config>.seat-uploads), or appDataDir()/seat-uploads.
std::string seatUploadsDir();
// The phones paired with the desktop seat, as client::Pairing::save
// writes them. Under a key named so that Help > Save a report leaves it out.
std::string loadSeatPhones();
void saveSeatPhones(const std::string& text);
// The hot frequencies the dial's dropdown lists, the operator's to edit
// (radio::parseHotFrequencies): beside the --config file
// (<config>.frequencies.txt), or appDataDir()/frequencies.txt.
std::string hotFrequenciesPath();
// Plugins (docs/PLUGINS.md, "Installing"): the folder they are installed
// in, a folder each, beside the --config file (<config>.plugins) or
// appDataDir()/plugins; and the folders they keep their own files in
// (<config>.plugin-data, or appDataDir()/plugin-data), one per plugin.
std::string pluginsDir();
std::string pluginDataDir();
// --plugin FOLDER: plugins run for this run only, as if installed and on.
void addDevPlugin(const std::string& folder);
const std::vector<std::string>& devPlugins();
// Settings > Plugins: whether a plugin is on (started as its manifest
// says) and may send, by its id. New ones are off; on, they may send.
bool pluginOn(const std::string& id);
void setPluginOn(const std::string& id, bool on);
bool pluginSends(const std::string& id);
void setPluginSends(const std::string& id, bool sends);
// Whether a plugin whose manifest asks for seals may seal what it sends.
bool pluginSeals(const std::string& id);
void setPluginSeals(const std::string& id, bool seals);
// Whether a plugin whose manifest asks for Hands may use them.
bool pluginHands(const std::string& id);
void setPluginHands(const std::string& id, bool hands);
// Whether a plugin sends with no airtime budget (Settings > Plugins'
// Unrestrict airtime; off by default).
bool pluginUnrestricted(const std::string& id);
void setPluginUnrestricted(const std::string& id, bool unrestricted);
// Whether a plugin whose manifest asks may set the locator reports go
// with, for one run (off by default). The locator it sets is never saved.
bool pluginLocator(const std::string& id);
void setPluginLocator(const std::string& id, bool locator);
// May read the station (state.get), when its plugin.json asks: off until
// the operator ticks it in its Permissions window.
bool pluginDeskRead(const std::string& id);
void setPluginDeskRead(const std::string& id, bool deskRead);
// The plugin's layers on Globus the operator ticked (true) or unticked
// (false) in the Layers list, by layer id: the choice lasts across
// restarts, whatever the plugin's own visible says.
std::map<std::string, bool> pluginLayerChoices(const std::string& id);
void setPluginLayerChoices(const std::string& id, const std::map<std::string, bool>& choices);

// The spell checker's own words (text::parseWordList): beside the --config
// file (<config>.words.txt), or appDataDir()/words.txt.
std::string spellingWordsPath();

namespace keys
{
constexpr const char* ACCEPT_SESSIONS = "/Connection/AcceptSessions";
constexpr const char* AUTO_ALC = "/Connection/AutoAlc";             // Auto ALC ticked; the level is the host's
constexpr const char* PAUSED = "/Broadcast/Paused";
constexpr const char* NARROW_ONLY = "/Gearshift/NarrowOnly";         // the 500 Hz switch
constexpr const char* GLOBUS = "/Window/Globus";
constexpr const char* TOOLS_ON_TOP = "/Window/ToolWindowsOnTop";    // the Ear, the deck, the gearshift, pictures
constexpr const char* LIST_WIDTH = "/Window/StationListWidth";        // beside Globus
constexpr const char* TABLE_WIDTH = "/Window/StationTableWidth";      // Globus off
constexpr const char* GLOBUS_WIDTH = "/Window/GlobusWidth";
constexpr const char* RECENT_HEIGHT = "/Window/RecentWorkHeight";      // under the station list
constexpr const char* THEME = "/Window/Theme";                        // ThemeChoice: 0 the desktop's, 1 light, 2 dark
constexpr const char* LANGUAGE = "/Window/Language";                  // "" the system's, else "fr" and so on
constexpr const char* SORT_COLUMN = "/Stations/SortColumn";
constexpr const char* SORT_ASCENDING = "/Stations/SortAscending";
constexpr const char* RECENT_ORDER = "/Stations/RecentWorkOrder";     // radio::WorkOrder
constexpr const char* RECEIVED_FOLDER = "/Files/ReceivedFolder";
constexpr const char* AUTO_ACCEPT = "/Files/AutoAccept";             // callsigns, comma separated
constexpr const char* WATCH_LIST = "/Stations/Watch";                // callsigns, comma separated
constexpr const char* AUTO_RECEIVE_BROADCAST = "/Files/AutoReceiveBroadcast";   // files on D2G, into the received folder
constexpr const char* PICTURE_SECONDS = "/Pictures/Seconds";          // the most airtime a picture may take
constexpr const char* PICTURE_SIDE = "/Pictures/LargestSide";        // pixels on its longer side
constexpr const char* PICTURE_FOLDER = "/Pictures/LastFolder";        // where the last picture was picked
constexpr const char* PICTURE_CODEC = "/Pictures/Codec";              // 0 JPEG 2000, 1 Cool-chic
constexpr const char* SEND_MODE = "/Sends/Mode";                     // the gear the last Send was made for
constexpr const char* SEND_CODEC = "/Sends/Codec";                   // 0 JPEG 2000, 1 Cool-chic (the default)
constexpr const char* PICTURES_AS_THEY_COME = "/Pictures/ShowAsTheyCome";   // up to 64 KB, from anyone
constexpr const char* SPELLING = "/Spelling/Check";                  // underline misspelled words as they are typed
constexpr const char* SPELLING_LANGUAGE = "/Spelling/Language";       // a dictionary's tag; empty for the system's language
constexpr const char* EAR_SOURCE = "/Ear/Source";                    // native source name; empty follows data2g-host
constexpr const char* EAR_SPEED = "/Ear/RowsPerSecond";               // the waterfall's rows a second
constexpr const char* EAR_SPAN = "/Ear/SpanHz";                       // how high the picture goes; 0 is Auto
// Voice messages (audio::VoiceAudio): the devices by node name (PipeWire)
// or endpoint id (Windows), empty for the system's default; the speaker's
// volume in dB (0 as it is); and the radio's cards seen before,
// voice::joinNames, left out of both lists while data2g-host is stopped.
constexpr const char* VOICE_MICROPHONE = "/Voice/Microphone";
constexpr const char* VOICE_SPEAKER = "/Voice/Speaker";
constexpr const char* VOICE_VOLUME = "/Voice/SpeakerVolumeDb";
constexpr const char* VOICE_RADIO_CARDS = "/Voice/RadioCards";
// Voice cards: arriving voice plays by itself while the microphone deck is
// open (its strip's box, on by default); voice messages up to 64 KB are
// taken without asking, from anyone, so their cards fill and can play.
constexpr const char* PLAY_ARRIVING_VOICE = "/Voice/PlayArriving";
constexpr const char* VOICE_AS_IT_COMES = "/Voice/TakeAsItComes";
// The microphone deck's knobs (gains and levels in tenths of a dB, Noise
// in percent), and its boxes.
constexpr const char* VOICE_DECK_GAIN = "/Voice/Deck/GainTenthsDb";
constexpr const char* VOICE_DECK_HIGH_PASS = "/Voice/Deck/HighPassHz";
constexpr const char* VOICE_DECK_HIGH_PASS_IN = "/Voice/Deck/HighPassIn";
constexpr const char* VOICE_DECK_NOISE = "/Voice/Deck/NoisePercent";
constexpr const char* VOICE_DECK_NOISE_IN = "/Voice/Deck/NoiseIn";
constexpr const char* VOICE_DECK_TARGET = "/Voice/Deck/TargetTenthsDb";
constexpr const char* VOICE_DECK_PEAKS = "/Voice/Deck/PeakMode";           // Target popped out
constexpr const char* VOICE_DECK_REVIEW = "/Voice/Deck/HoldForReview";
// The leveller's gain as the deck last closed (tenths of a dB), so the next
// deck starts where the last one left off; absent until it has heard a voice.
constexpr const char* VOICE_DECK_LEVELLER = "/Voice/Deck/LevellerTenthsDb";
// The deck's Rate: sotto's bit/s for the next clip (2400, 1200, 600, 400).
constexpr const char* VOICE_DECK_RATE = "/Voice/Deck/RateBitsPerSecond";
// The most airtime a clip should take: the deck's bar turns red past it.
constexpr const char* VOICE_MAX_AIR = "/Voice/MaxAirSeconds";
// Spotting to PSKReporter (Settings > Spotting).
constexpr const char* SPOT_REPORT = "/Spotting/Report";
constexpr const char* SPOT_FEED = "/Spotting/Feed";
constexpr const char* SPOT_FOUR_CHAR_LOCATOR = "/Spotting/FourCharLocator";
constexpr const char* SPOT_ANTENNA = "/Spotting/Antenna";
// No window sets these: for development and the bench. Test marks every
// report a test and sends it to PSKReporter's test listener; the hosts
// and ports point elsewhere, as at the bench's fake PSKReporter.
constexpr const char* SPOT_TEST = "/Spotting/Test";
constexpr const char* SPOT_REPORT_HOST = "/Spotting/ReportHost";
constexpr const char* SPOT_REPORT_PORT = "/Spotting/ReportPort";
constexpr const char* SPOT_FEED_HOST = "/Spotting/FeedHost";
constexpr const char* SPOT_FEED_PORT = "/Spotting/FeedPort";
} // namespace keys

#endif
