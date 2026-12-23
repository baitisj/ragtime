#ifndef RAGTIME_MAIN_FRAME_H
#define RAGTIME_MAIN_FRAME_H

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <wx/frame.h>
#include <wx/timer.h>

#include "Pictures.h"
#include "Prefs.h"
#include "SettingsDialog.h"
#include "SpotConnection.h"
#include "VoiceCards.h"
#include "ragtime/broadcast/BroadcastChat.h"
#include "ragtime/broadcast/BroadcastLog.h"
#include "ragtime/broadcast/BroadcastFiles.h"
#include "ragtime/broadcast/Seals.h"
#include "ragtime/broadcast/Stations.h"
#include "ragtime/broadcast/WatchList.h"
#include "ragtime/client/Wire.h"
#include "ragtime/client/View.h"
#include "ragtime/deck/Meters.h"
#include "ragtime/ear/FilterControl.h"
#include "ragtime/files/FileRows.h"
#include "ragtime/files/FileTraffic.h"
#include "ragtime/files/SessionFiles.h"
#include "ragtime/gearbox/Gearbox.h"
#include "ragtime/link/HostLink.h"
#include "ragtime/plugin/Globus.h"
#include "ragtime/radio/AutoAlc.h"
#include "ragtime/radio/PathLog.h"
#include "ragtime/radio/RecentWork.h"
#include "ragtime/search/HistorySearch.h"
#include "ragtime/session/SessionChat.h"
#include "ragtime/session/SessionLog.h"
#include "ragtime/voice/PlayQueue.h"

namespace ragtime
{
namespace audio
{
class VoiceAudio;
}
} // namespace ragtime

class BroadcastPage;
struct FileCard;
class ConnectionBar;
class EarFrame;
class GearshiftDialog;
class VoiceDeck;
struct DeckTarget;
class FilesPage;
class GlobusPanel;
class GlobusToggle;
class GpsdClient;
class HostConnection;
class PictureFrame;
class PluginCards;
class PluginHost;
class PluginTabs;
class PictureDialog;
struct PictureGear;
struct PictureTarget;
struct PreparedPicture;
struct SendEditorContext;
struct SendsHost;
class SendMaker;
class SendsFrame;
class wxMenu;
class wxWindow;
namespace ragtime
{
namespace picture
{
struct CaptionFields;
}
} // namespace ragtime
class RecentWorkPane;
class RigControl;
class SeatServer;
class DialMenu;
class SearchPage;
class SessionPage;
class FindStrip;
class StationList;
class wxBitmapButton;
class wxMenu;
class TabBook;
class wxPanel;
class wxSplitterWindow;
class ControlSocket;

// The one main window: the connection bar on top; the
// station list, the tabs (Broadcast, Session, Files) and Globus side by
// side behind draggable dividers it remembers; the status bar at the foot.
// With Globus off the messages take the full width, the station list
// becomes a table, and the Globus toggle moves to the right end of the tab
// strip, unlit.
class MainFrame : public wxFrame, private ragtime::client::Desk
{
public:
    MainFrame();
    ~MainFrame() override;

    // Voice messages, for the microphone
    // deck. The program's one microphone and speaker, made and started the
    // first time it is asked for, so the deck's Monitor and a card's play
    // replace each other rather than fight.
    ragtime::audio::VoiceAudio& voiceAudio();
    // A .sot file already kept (in sentVoiceDir()) goes as a voice message:
    // to D2G in the broadcast gear, or to the session's partner. False,
    // with why, if it can't (no session, no callsign, too big).
    bool sendVoice(const std::string& path, bool broadcast, std::string& why);
    // The deck open or closed: while it is open, and Play arriving voice
    // ticked, voice that arrives plays by itself, in order. Closing it
    // lets the clip playing finish and nothing more.
    void setVoiceDeckOpen(bool open);
    // Push to talk held: what plays pauses, and carries on when let go.
    void holdVoicePlayback(bool held);

private:
    void buildMenus();
    void buildLayout();

    // The operator's settings, to the host link, the chat and the window;
    // reconnecting when the callsign or the host changed.
    void applyPrefs(bool reconnect);
    void showSettings(SettingsDialog::Page page = SettingsDialog::Page::Station);

    void onHostEvents(const std::vector<ragtime::link::HostLink::Event>& events);
    void onClock();
    void showConnection();
    void sizeStatusFields();
    void showThemeButton();     // its icon and tooltip, for the theme showing
    void showStatus();
    void refreshMessages();
    // The fix strip's words: what fixing line id costs, and how long it stays
    // open.
    std::string editInfo(uint64_t id) const;
    // A station reacted to one of our lines: a line in the status bar for a
    // while, and one more unread on the tab out of sight.
    void noteReaction(const std::string& from, uint8_t code, const std::string& line);
    // Lines heard on D2G since the last look, while the window is in the
    // background: one desktop notification for them all.
    void notifyBroadcast();
    // The notification itself: count lines heard, the newest from `from`.
    // where is " on D2G" or empty (a session).
    void notifyHeard(size_t count, const std::string& from, const std::string& text, const std::string& where);
    void refreshStations();
    void stationPicked(const std::string& call);
    // from: "stations", "recent", "chat", "hands" or "other", as plugins hear it.
    void stationMenu(const std::string& call, const std::string& from = "other");
    // The callsign menu's items, with what they do, in a menu of its own.
    void fillStationMenu(wxMenu& menu, const std::string& call, const std::string& from);
    // Globus and the plugins (docs/PLUGINS.md, "Globus"): their layers as
    // the operator lets them show, and the globe's menu with its Layers
    // list.
    void refreshGlobusLayers();
    // Whether a plugin's layer shows: the operator's tick, else the plugin's wish.
    bool layerShown(const std::string& plugin, const std::string& layer, bool visible);
    void globusMenu(const ragtime::plugin::GlobusSpot& spot,
                    const std::map<std::string, std::pair<std::string, std::string>>& marks);
    // Plugins: started with the window; their submenus on a callsign's
    // menu; and what the ragchew brings them.
    void setupPlugins();
    void appendPluginMenus(wxMenu& menu, const std::string& call, const std::string& from, bool separator = true);
    void pumpPluginSession(uint64_t nowMs);
    void pluginAppsChanged();
    void showPluginsDialog();
    void updateTabLabels();
    // Recent work's pick, read only on the Session tab while no session is
    // up ("" ends it); and the review ended, back to the tab it took over.
    void reviewSession(const std::string& call);
    void endReview();

    // The Search tab (Ctrl+F, Jeff 2026-11-25): a fourth tab while open,
    // after Files. Opening it searches again, with the words picked in a
    // typing line if any; closing it goes back to the tab it came from.
    void openSearch();
    void backToSearch();
    void closeSearch();
    bool searchOpen() const;
    // A hit shown in its own tab: Broadcast, or the ragchew read only on
    // the Session tab, picked and in view, with the find strip over it.
    void jumpToHit(const ragtime::search::Hit& hit);
    // The hit step after or before the last jump, in the same place.
    void stepHit(int step);
    // The hits in the same place as hit, oldest first, as indices into the
    // Search tab's hits, and hit's own place among them.
    std::vector<size_t> hitsAlongside(const ragtime::search::Hit& hit, size_t& at) const;
    std::vector<std::string> searchStations() const;

    // Sessions: entered only with
    // Call or by being called, left only with Leave or Leave now.
    // askFirst: "Call W1AW?" before it goes, unless another question
    // (busy, no sessions, leave the ragchew we're in) asks already.
    void callStation(const std::string& call, bool askFirst = false);
    // A callsign double-clicked, in a list or a chat line (Jeff,
    // 2026-11-13): to the Session tab when we're in a ragchew with it,
    // else a Call, asked first (Jeff: a stray double click mustn't key
    // the radio); never our own callsign.
    void openSession(const std::string& call);
    // A station heard this run, or one in the path log.
    bool knownStation(const std::string& call) const;
    void callPrompt();
    void leaveSession();
    void leaveSessionNow();
    void onSessionData(const uint8_t* bytes, size_t length);
    void onSessionEvents();
    void refreshSession();
    bool canCall() const;

    // Files. In a session they go to the
    // partner; to another station, Ragtime offers to call it first: there
    // is no hidden session for a file.
    void sendFilePrompt(const std::string& call);
    void queueFiles(const std::string& call, const std::vector<std::string>& paths, bool picture = false,
                    bool voice = false);
    void fileAction(const std::string& action, uint64_t id);
    void saveOffer(uint64_t id, bool ask);
    // "Please send FRED.TXT again": a line in the session, now if one is
    // up with the station, or once a call to it connects.
    void askAgain(const std::string& call, const std::string& name, uint64_t kept, uint64_t size);
    // Queues the file for the station again, calling it if no session
    // with it is up; a far end with part of it carries on from there.
    // A picture we sent (kept in sentPicturesDir()) goes again as one.
    void sendAgain(const std::string& peer, const std::string& path);
    bool sentPicture(const std::string& path) const;
    // A voice message by its bytes (a .sot file), so it goes again as one.
    static bool isVoiceFile(const std::string& path);
    void sessionFileMenu(const ragtime::files::FileRow& row, wxMenu& menu);
    void finishedFileMenu(const ragtime::files::FinishedFile& file, wxMenu& menu);
    void onFileEvents();
    void refreshFiles();
    void applyFilePrefs();
    void loadFilesLog();
    void saveFilesLog(bool force);
    // The newest transfer in one line, for the status bar.
    std::string transfersLine() const;

    // The desktop seat (docs/ANDROID.md, "The desktop seat"): phones
    // running Raggety, sitting at this station over the LAN, see what the
    // window's engines hold and act through them (client::Desk).
    void applySeat();
    void showPhones();
    std::string deskSnapshot(uint64_t now) override;
    // The rig as the desk shows it, for the snapshot and for plugins.
    ragtime::client::Rig deskRig();
    bool deskAction(const std::string& name, const std::string& value, uint64_t now, std::string& error) override;
    std::vector<uint8_t> deskLiveBytes(const std::string& key) override;
    std::string deskUploadFolder() override;

    // Broadcasts.
    bool sendTyped(const std::string& typed);
    std::string broadcastMode() const;
    // Request roll call; why not, or "" when it went (or a plain check-in did).
    std::string checkIn();
    // Ping a station (BroadcastChat::ping), in the broadcast gear; why not,
    // when it can't go or wouldn't be answered ("in a session"), or "".
    void pingStation(const std::string& call);
    std::string whyNoPing(const std::string& call) const;
    void setPaused(bool paused);
    // QRT and QSY on D2G (Jeff, 2026-12-05): why one can't go now, or "".
    std::string whyNoAnnounce() const;
    // Station > Close down (QRT).
    void closeDown();
    // Station > Change frequency (QSY)...
    void changeFrequency();
    // Tune to hz, with the 500 Hz switch set when narrow says, after a QSY
    // naming it when announce: the tune waits until the QSY has gone (or
    // QSY_WAIT_MS), as it goes on the frequency the net is on.
    void qsyTo(uint64_t hz, std::optional<bool> narrow, const std::string& how, bool announce);
    // A heard QSY's Follow link clicked: asks first, then tunes there.
    void followQsy(const std::string& call, uint64_t hz, ragtime::protocol::Status::Width width);
    // The QSY waiting is over: tune; why says what went wrong, or "".
    void finishQsy(const std::string& why);
    // A frequency picked on the dial: asks whether to send a QSY first.
    // False when the operator cancelled.
    bool dialPicked(uint64_t hz, std::optional<bool> narrow, const std::string& how);

    // Broadcast files: Broadcast a file... with
    // the estimate box, each file's card on the Broadcast tab, what its
    // links do, and keeping the seal chain across restarts.
    // Asks which file when path is empty.
    void broadcastFile(wxString path = wxString(), bool picture = false, bool voice = false);
    bool fileCard(uint64_t id, FileCard& card);
    void broadcastFileAction(uint64_t id, const std::string& action);
    void broadcastFileMenu(const ragtime::files::FileRow& row, wxMenu& menu);
    void keepRepairsUntil(uint64_t id, uint64_t untilMs, bool reopen = false);
    void reopenRepairs(uint64_t id, uint64_t untilMs);
    void repairGearMenu(const ragtime::broadcast::BroadcastFile& f, FileCard& card);
    void rejectFile(uint64_t id);
    void askAgainOnBroadcast(uint64_t id);
    void receiveFile(uint64_t id);
    void setAutoReceive(bool on);
    void onBroadcastFiles();
    void saveBroadcastState();

    // Inline pictures: the picture
    // dialog, to D2G or to the session's partner, the picture kept as it
    // went in sentPicturesDir(); each picture shown among the messages as
    // it stands, on the shelf; and the picture window, one a picture.
    void sendPicture(bool broadcast);
    // Send pressed in the picture window: the picture kept and sent.
    void sendCodedPicture(const PictureTarget& target, const PictureDialog& dialog);
    // The gears a picture can be planned for, the first the one it starts
    // with: on D2G the gear in effect, in a session the one for the far
    // station's path over the last few minutes (PictureDialog).
    std::vector<PictureGear> pictureGears(bool broadcast, const std::string& peer, uint64_t nowMs) const;
    void updateBroadcastPictures(uint64_t nowMs);

    // Sends (picture/Sends.h; Jeff, 2026-12-19, after Andrew's ask):
    // pictures coded ahead of time by sendMaker_, in MainFrameSends.cpp.
    // The maker started and the pages' hooks set; and all of it gone, as
    // the window closes.
    void startSends();
    void stopSends();
    // The picture button's menu, dropped under the window given.
    void pictureMenu(bool broadcast, wxWindow* under);
    // The Sends window, on a shelf (SendsFrame::Shelf; -1 as it was) with
    // one picked.
    void showSends(int shelf = -1, const std::string& pick = std::string());
    void newSend(const std::string& path = std::string());
    void editSend(const std::string& id);
    // A Send, or a picture sent before, into the picture window to go on
    // D2G or to the station in session, cut short to fit if it must be.
    void sendSend(const std::string& id, bool broadcast);
    void sendSentPicture(const std::string& path, bool broadcast);
    void sendPrepared(const PreparedPicture& ahead, bool broadcast);
    // A picture sent before, kept as a Send ready to go.
    void keepAsSend(const std::string& path);
    // Send again and Keep as a Send, for our picture at path, on a menu.
    void appendPictureAgain(wxMenu& menu, const std::string& path);
    SendEditorContext sendContext() const;
    SendsHost sendsHost();
    // A caption's fields for a picture going now, on D2G (to the station
    // picked in the list) or to the station in session.
    ragtime::picture::CaptionFields captionFields(bool broadcast) const;
    // A Send's caption, sent as a line of chat after its picture.
    void sendCaption(bool broadcast, const std::string& caption);
    void updateSessionPictures(uint64_t nowMs);
    wxString pictureHtml(const std::string& key, const wxWindow* list, const wxString& href,
                         const wxString& stopHref = wxString());
    void viewPicture(const std::string& key, const wxString& title, const std::string& name);
    void viewPictureFile(const std::string& path, const wxString& title);
    // A picture file read into the shelf under "p" + path, and a past
    // session line's picture from it ("" when it can't be read).
    bool shelvePictureFile(const std::string& path);
    wxString pastPictureHtml(const std::string& path, const wxWindow* list, const wxString& href);
    // Past pictures the reader has decoded go on the shelf, and the rows
    // showing them are drawn again.
    void takeReadPictures();
    void showInFrame(const std::string& key);

    // Voice cards: each voice message's
    // card as it stands, on the shelf; the play queue; the player.
    // Received ones arrive in the queue when saved, and play by themselves
    // while the deck is open.
    void updateVoices(uint64_t nowMs);
    wxString voiceHtml(const std::string& key, const wxWindow* list, bool picked);
    // A card's link ("voice:play:0", "voice:stop:0", "voice:seek:<frame>").
    void voiceAction(const std::string& key, const std::string& href);
    void startVoice(const std::optional<ragtime::voice::PlayQueue::Start>& start);
    // A session voice message coming to us, not yet whole; none if key
    // names none.
    std::optional<ragtime::files::FileTransfer> arrivingVoice(const std::string& key) const;
    // Plays one of those as its bytes come (VoicePlayer::playArriving).
    // False, why empty, if key isn't one.
    bool startArrivingVoice(const std::string& key, uint32_t fromFrame, std::string& why);
    // The clip's sound saved as a WAV file the operator picks.
    void saveVoiceAsWav(const std::string& key);
    // Says so in a box when the voice codec can't be loaded, for a play or
    // Save as WAV the operator asked for (issue #166: the status line alone
    // looked like nothing at all).
    bool voiceCodecReady(const wxString& title);
    void voiceDone(const std::string& key, bool played);
    // A line in the flight recorder about voice: what played, and how it
    // ended.
    void noteVoice(const std::string& what);
    // Notes in the flight recorder when the window's clock comes late: the
    // window was too busy to answer (or the computer slept).
    void noteLateClock();
    void redrawVoices();
    bool autoPlayVoice() const;
    // Settings > Voice's speaker, microphone and volume, to voiceAudio_.
    void applyVoicePrefs();

    // The gearshift, its button and the 500 Hz switch.
    void loadGearshift();
    void showGearshift();
    // Whether the rig's filter is read between bursts: while the Ear or the
    // gearshift is open, or Ragtime has changed it.
    void watchFilter();
    // The receive filter's width, for the gearshift's S-meter axis.
    std::optional<double> filterWidthHz() const;
    void gearChanged();
    // A station's gear clicked in the Broadcast tab: ours from now on.
    void adoptGear(const std::string& mode);
    void showGear();
    // Auto's path S/N: the weakest station heard lately
    // (Stations::weakestPath).
    void updatePathSnr(uint64_t nowMs);
    void setNarrow(bool narrow);
    void setSealChat(bool on);

    // The radio: its dial read through rigctld or Hamlib (set only when the
    // operator picks a frequency on it), sending held outside the US data
    // segments when the operator asks, a line in the path log for every
    // burst heard, and the watch list's bells.
    void applyRadioPrefs();
    // Spotting to PSKReporter, and its feed (Settings > Spotting).
    void applySpotting();
    // The locator from gpsd (Settings > Station): asked for when it is due,
    // and taken up everywhere when the station has moved to another.
    void pollGpsd(uint64_t nowMs);
    void onGpsd(const std::optional<ragtime::globus::LatLon>& fix, const std::string& why);
    void spotHeard(const ragtime::radio::PathEntry& entry);
    void takeFeedSpots();
    void onDial();
    void showDial();
    // The operator picked hz on the dial (how: "list", "custom", "wheel").
    void tuneRig(uint64_t hz, const std::string& how);
    // The tune button, and anything else that asks (a desk action): starts
    // the rig's antenna tuner, between bursts, and holds our bursts while
    // it tunes. False, with why, when it can't now. tunerRefusal is that
    // why, or empty; showTuner keeps the button's looks.
    bool startTuner(std::string& why);
    std::string tunerRefusal() const;
    void showTuner();
    // The rig's transmit meters (Hamlib only) on the Auto ALC meter, and
    // a line in the flight recorder for each burst.
    void onMeters();
    void showMeters();
    // Auto ALC and data2g-host's transmit level (TXPOWER).
    void setAutoAlc(bool on);
    void sendTxLevel(double dB, const std::string& why);
    void showAutoAlc();
    // The SWR trip (Settings > Rig): ABORT to the host and sending held
    // until the operator clears it (the SWR bar, or the Settings menu).
    void onSwrTrip(const std::string& what);
    void clearSwrTrip();
    // The trip cleared with no question asked; how goes to the flight recorder.
    void clearSwrTripNow(const std::string& how);
    // Why sending is held (receive only), or "" when it isn't.
    std::string sendRefusal() const;
    void applySendGuard();
    // The control socket (ragtimectl, MainFrameControl.cpp): one JSON-RPC
    // request in, one answer line out, on the GUI thread.
    std::string controlCommand(const ragtime::plugin::Message& request);
    // Opens or closes the socket as Settings > Station has it, unless
    // RAGTIME_CONTROL_SOCKET says otherwise (docs/CONTROL_SOCKET.md).
    void applyControl();
    // Pause sending (the operator's) and the guard's hold, to the link,
    // the session and the pages.
    void applySending();
    // A D2G burst heard from this call: the station list, the watch list
    // and the path log, once a burst.
    void heardBurst(const std::string& call, std::optional<double> snr, uint64_t nowMs);
    void logPath(const std::string& call, std::optional<double> snr, bool session, uint64_t nowMs);
    // A contact for the path log: a session came up, or a message went
    // between the station and us.
    void logWorked(const std::string& call, uint64_t nowMs);
    // A station's locator for the path log: heard this run, or the log's.
    std::string locatorOf(const std::string& call) const;
    // A Hello with a locator the path log doesn't have for the station yet
    // adds a line of its own.
    void logLocator(const ragtime::protocol::Record& record, uint64_t nowMs);
    // The same for a locator a station said some other way (its Hand).
    void logStationLocator(const std::string& call, const std::string& locator, uint64_t nowMs);
    // A Text heard on D2G addressed to our call.
    bool addressedToUs(const ragtime::protocol::Record& record) const;
    // Recent work again: on a new path log line (at most every few
    // seconds) and twice a minute for the hour and on now; at once with
    // force.
    void refreshRecent(bool force = false);
    // The station picked in the station list or in Recent work (only one
    // has a pick at a time), or "".
    std::string pickedCall() const;
    void ringBells();
    void showWatchList();
    void showPaths(const std::string& call);
    const ragtime::radio::PathStrip& stripFor(const std::string& call, uint64_t nowMs);

    // Globus on or off, and the toggle on the tab strip.
    void setGlobus(bool on);
    // The Ear, opened or closed (the ear button, View > Ear).
    void setEar(bool open);
    // The microphone deck, opened or closed (the microphone buttons, View >
    // Microphone deck): where a clip can go and what it costs, keeping a
    // clip and queueing it, and how one sent is getting on.
    void setVoiceDeck(bool open);
    DeckTarget deckTarget() const;
    std::string keepAndSendVoice(const std::vector<uint8_t>& sot, bool broadcast, std::string& error);
    ragtime::deck::ClipAir clipAir(const std::string& path) const;
    // The Ear sets the rig's filter (RigControl writes only with the box
    // ticked), noted in the flight recorder with why.
    void setRigFilter(const ragtime::radio::RigFilter& filter, const std::string& why);
    void placeTabToggle();
    void rememberDividers();

    StationPrefs prefs_;
    ragtime::link::HostLink link_;
    ragtime::broadcast::BroadcastChat chat_;
    ragtime::broadcast::Seals seals_;
    ragtime::broadcast::BroadcastFiles broadcastFiles_;
    ragtime::session::SessionChat session_;
    ragtime::session::SessionLog sessionLog_;
    ragtime::broadcast::BroadcastLog broadcastLog_;
    ragtime::broadcast::Stations stations_;
    ragtime::gearbox::Gearshift gearshift_;
    std::unique_ptr<HostConnection> host_;
    std::unique_ptr<RigControl> rig_;
    std::unique_ptr<SpotConnection> spots_;
    std::unique_ptr<GpsdClient> gpsd_;
    uint64_t gpsdDueMs_ = 0;        // the next ask of gpsd; 0: now
    bool gpsdHeld_ = false;         // Settings is open, with a locator of its own
    std::string gpsdStatus_;        // how the last ask went, for Settings
    std::string gpsdProblem_;       // why it failed, when it did
    std::unique_ptr<DialMenu> dialMenu_;
    ragtime::radio::PathLog pathLog_;
    ragtime::broadcast::WatchList watch_;
    // Session files: the engine, the log of finished transfers (the Files
    // tab's Completed pane, shared with broadcast files), and the two
    // plugged into the session.
    ragtime::files::SessionFiles sessionFiles_;
    ragtime::files::FileHistory history_;
    ragtime::files::FileTraffic fileTraffic_;
    // This ragchew's finished files, for a seated phone's thread (they are
    // in the session log for the window's own).
    std::vector<ragtime::session::Message> sessionFileLines_;
    std::unique_ptr<SeatServer> seat_;

    ConnectionBar* bar_ = nullptr;
    EarFrame* ear_ = nullptr;               // while the Ear is open
    GearshiftDialog* gearDialog_ = nullptr; // while the gearshift is open
    PictureDialog* pictureDialog_ = nullptr; // while a picture is being made
    std::unique_ptr<SendMaker> sendMaker_;   // Sends, made in the background
    SendsFrame* sendsFrame_ = nullptr;       // while the Sends window is open
    // View > Keep tool windows on top: the Ear, the deck, the gearshift and
    // pictures stay above the main window (off by default, Andrew's ask,
    // 2026-11-08). It counts from the next time each opens.
    bool toolsOnTop_ = false;
    VoiceDeck* voiceDeck_ = nullptr;        // while the microphone deck is open
    PictureShelf pictures_;
    std::map<std::string, PictureFrame*> pictureFrames_;   // open, by shelf key
    std::set<std::string> unreadablePictures_;             // past pictures whose files are gone
    PictureReader pictureReader_;                          // past pictures, decoded off the window's thread
    std::map<std::string, std::pair<int, int>> pictureSizes_;  // past pictures' own sizes, from their heads
    VoiceShelf voices_;
    std::set<std::string> unreadableVoices_;               // past voice files gone or unreadable
    ragtime::voice::PlayQueue voiceQueue_;
    std::unique_ptr<ragtime::audio::VoiceAudio> voiceAudio_;
    std::unique_ptr<VoicePlayer> voicePlayer_;
    bool voiceDeckOpen_ = false;
    wxSplitterWindow* outer_ = nullptr;     // station list | the rest
    wxSplitterWindow* left_ = nullptr;      // station list over Recent work
    wxSplitterWindow* inner_ = nullptr;     // the tabs | Globus
    StationList* stationList_ = nullptr;
    RecentWorkPane* recent_ = nullptr;
    wxPanel* middle_ = nullptr;
    TabBook* tabs_ = nullptr;
    BroadcastPage* broadcast_ = nullptr;
    SessionPage* sessionPage_ = nullptr;
    FilesPage* filesPage_ = nullptr;
    GlobusPanel* globus_ = nullptr;
    GlobusToggle* tabToggle_ = nullptr;
    wxMenu* viewMenu_ = nullptr;
    wxTimer clock_;
    wxTimer voiceTimer_;        // the voice cards' playhead, while a clip plays
    wxTimer pictureTimer_;      // past pictures coming from the reader, while it reads
    int64_t lastClockMs_ = 0;   // steady clock, at the last clock tick

    bool globusOn_ = true;
    bool globusLayersDue_ = false;      // refreshGlobusLayers() called after
    std::map<std::string, std::map<std::string, bool>> layerChoices_;  // plugin: layer: ticked
    int listWidth_ = 300;       // the station list beside Globus
    int tableWidth_ = 640;      // the station table, Globus off
    int globusWidth_ = 320;
    int recentHeight_ = 220;    // Recent work, under the station list

    uint64_t seenMessage_ = 0;  // the newest message id the operator has seen
    size_t unread_ = 0;
    uint64_t notifiedMessage_ = 0;  // the newest message id notifyBroadcast has looked at
    size_t sessionUnread_ = 0;  // heard in the session while its tab is out of sight
    int sessionStyle_ = -1;     // the Session tab's label: 1 bold, 2 greyed, 3 both; -1 not yet set
    int tabBeforeReview_ = -1;  // the tab showing when a review took the Session tab
    SearchPage* searchPage_ = nullptr;
    int tabBeforeSearch_ = -1;  // the tab showing when Search opened
    ragtime::search::Hit lastJump_;   // the hit the find strips show
    size_t reactionsUnread_ = 0;    // reactions to our lines heard while the Broadcast tab is out of sight
    std::string reactionNote_;      // the latest, shown over the transfers line until reactionNoteUntilMs_
    uint64_t reactionNoteUntilMs_ = 0;
    std::string pendingCall_;   // to call once the session we're leaving has ended
    uint64_t stationsVersion_ = 0;
    std::string modeUsed_;      // the mode the host last sent in
    std::string note_;          // the latest thing worth a line in the status bar
    wxString hostText_;         // the status bar's host field, as shown
    wxString hostTip_;          // and its tooltip
    wxString channelTip_;       // the channel field's tooltip: what is going out
    wxBitmapButton* themeButton_ = nullptr;     // light and dark, where the build can switch

    uint64_t broadcastFilesVersion_ = 0;

    // A QSY of ours on its way, the tune waiting for it.
    struct PendingQsy
    {
        uint64_t hz = 0;
        std::optional<bool> narrow;
        std::string how;
        uint64_t burst = 0;
        uint64_t untilMs = 0;
    };
    std::optional<PendingQsy> qsy_;
    // Our QRT going out as Ragtime closes; closing waits for it until
    // qrtUntilMs_.
    uint64_t qrtBurst_ = 0;
    uint64_t qrtUntilMs_ = 0;
    bool qrtDone_ = false;

    bool paused_ = false;       // Pause sending, the operator's
    bool held_ = false;         // receive only: outside the US data segments, or the dial not known
    std::string heldWhy_;
    bool acceptWanted_ = true;  // Accept sessions, the operator's (LISTEN OFF while held)
    ragtime::radio::PathStrip strip_;   // the picked station's, from the path log
    uint64_t stripVersion_ = ~0ull;
    uint64_t stripMs_ = 0;
    uint64_t stripShownMs_ = 0;         // the strip_ Globus has, by when it was drawn
    uint64_t trimmedMs_ = 0;    // the path log's memory last cut back
    uint64_t notedBursts_ = 0;  // transmit bursts written to the flight recorder
    std::string txProblem_;     // the last burst's trouble, as the status bar has it (radio::burstProblem)
    // The Ear's filter change and what the rig had (kept here, so quitting
    // puts the rig back after the Ear has closed).
    ragtime::ear::FilterEdit filterEdit_;
    std::string notedFilter_;   // the rig's filter, as last written there
    std::unique_ptr<ControlSocket> control_;
    uint64_t tunerUntilMs_ = 0; // the rig's tuner was started: lit, and our bursts held, until then
    ragtime::radio::AutoAlc autoAlc_;   // the TX level, kept under the rig's ALC
    ragtime::radio::WorkOrder recentOrder_ = ragtime::radio::WorkOrder::LikelyNow;
    uint64_t recentVersion_ = ~0ull;    // the path log's version Recent work was drawn from
    uint64_t recentMs_ = 0;
    std::string recentBand_;

    uint64_t sealsVersion_ = 0;
    uint16_t savedSeal_ = 0;    // the seal chain's number last saved
    std::map<std::string, std::string> askOnConnect_;   // a line to send once a session with the station is up
    std::vector<std::string> logOther_;                 // lines of the files log this version doesn't read
    uint64_t savedLog_ = ~0ull;                         // what the log on disk has (history and parts' changes)

    // Plugins (docs/PLUGINS.md). Last, so they stop before the chats they
    // send through go.
    // Plugins' tabs: kept past plugins_, which is stopped first.
    std::unique_ptr<PluginTabs> pluginTabs_;
    std::unique_ptr<PluginCards> pluginCards_;      // plugins' cards in the chat tabs
    std::unique_ptr<PluginHost> plugins_;
    std::string pluginPeer_;        // the ragchew the plugins were told of
    bool pluginGreeted_ = false;    // and told its partner's Hello
    std::string callWhy_;           // a plugin's reason, shown in the Call prompt
};

#endif
