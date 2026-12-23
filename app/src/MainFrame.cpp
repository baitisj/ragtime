#include "Language.h"
#include "MainFrame.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <wx/aboutdlg.h>
#include <wx/bmpbuttn.h>
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/clipbrd.h>
#include <wx/combobox.h>
#include <wx/config.h>
#include <wx/datetime.h>
#include <wx/dialog.h>
#include <wx/ffile.h>
#include <wx/file.h>
#include <wx/filedlg.h>
#include <wx/filename.h>
#include <wx/log.h>
#include <wx/menu.h>
#include <wx/msgdlg.h>
#include <wx/richmsgdlg.h>
#include <wx/notifmsg.h>
#include <wx/panel.h>
#include <wx/persist/toplevel.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/splitter.h>
#include <wx/statusbr.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/textdlg.h>
#include <wx/tglbtn.h>
#include <wx/utils.h>

#include "AppIcon.h"
#include "BroadcastPage.h"
#include "ConnectionBar.h"
#include "ControlSocket.h"
#include "SwrBar.h"
#include "DialMenu.h"
#include "DrawnIcon.h"
#include "EarFrame.h"
#include "FilesPage.h"
#include "GearshiftDialog.h"
#include "GpsdClient.h"
#include "HostConnection.h"
#include "PathsDialog.h"
#include "PluginCards.h"
#include "PluginHost.h"
#include "PluginTabs.h"
#include "TabBook.h"
#include "PluginsDialog.h"
#include "PictureDialog.h"
#include "SendMaker.h"
#include "SendsFrame.h"
#include "VoiceDeck.h"
#include "PictureFrame.h"
#include "PicturePreview.h"
#include "VoiceCards.h"
#include "QuitSignal.h"
#include "ReactionChips.h"
#include "RecentWorkPane.h"
#include "Report.h"
#include "RigControl.h"
#include "FindStrip.h"
#include "PhonesDialog.h"
#include "SearchPage.h"
#include "SeatServer.h"
#include "SessionPage.h"
#include "SettingsDialog.h"
#include "Spelling.h"
#include "StationList.h"
#include "Theme.h"
#include "ToggleSwitch.h"
#include "TxLamp.h"
#include "WatchDialog.h"
#include "globus/GlobusPanel.h"
#include "ragtime/client/View.h"
#include "globus/GlobusToggle.h"
#include "ragtime/Version.h"
#include "ragtime/broadcast/Airtime.h"
#include "ragtime/ear/AutoSpan.h"
#include "ragtime/files/FileRows.h"
#include "ragtime/globus/Globe.h"
#include "ragtime/globus/Sun.h"
#include "ragtime/image/Codec.h"
#include "ragtime/picture/Picture.h"
#include "ragtime/audio/VoiceAudio.h"
#include "ragtime/voice/Devices.h"
#include "ragtime/voice/Sotto.h"
#include "ragtime/voice/Voice.h"
#include "ragtime/voice/Wav.h"
#include "ragtime/radio/Bands.h"
#include "ragtime/radio/Gpsd.h"
#include "ragtime/radio/RigFilter.h"

using namespace ragtime;
using Event = link::HostLink::Event;

namespace
{

enum
{
    ID_GEARSHIFT = wxID_HIGHEST + 1,
    ID_STATION_SETTINGS,
    ID_RIG_SETTINGS,
    ID_VOICE_SETTINGS,
    ID_SPOTTING_SETTINGS,
    ID_PLUGINS_SETTINGS,
    ID_CLEAR_SWR_TRIP,
    ID_NARROW,
    ID_SEAL_CHAT,
    ID_GLOBUS,
    ID_EAR,
    ID_VOICE_DECK,
    ID_TOOLS_ON_TOP,
    ID_MESSAGE_STATION,
    ID_CHECK_IN,
    ID_CLOSE_DOWN,
    ID_QSY,
    ID_PAUSE,
    ID_TAB_BROADCAST,
    ID_TAB_SESSION,
    ID_TAB_FILES,
    ID_SEARCH,
    ID_STATION_MESSAGE,
    ID_STATION_COPY,
    ID_CALL,
    ID_LEAVE,
    ID_LEAVE_NOW,
    ID_STATION_CALL,
    ID_STATION_LEAVE,
    ID_BROADCAST_FILE,
    ID_BROADCAST_PICTURE,
    ID_SEND_PICTURE,
    ID_SENDS,
    ID_AUTO_RECEIVE,
    // A broadcast file's menu on the Files tab.
    ID_BROADCAST_FILE_ACTION,
    ID_BROADCAST_FILE_ACTION_LAST = ID_BROADCAST_FILE_ACTION + FILE_MENU_IDS - 1,
    ID_SEND_FILE,
    ID_OPEN_RECEIVED,
    ID_STATION_SEND_FILE,
    // A file's right-click menu.
    ID_FILE_SAVE,
    ID_FILE_VIEW_PICTURE,
    ID_FILE_SAVE_WAV,
    ID_FILE_SAVE_AS,
    ID_FILE_DECLINE,
    ID_FILE_CANCEL,
    ID_FILE_UP,
    ID_FILE_DOWN,
    ID_FILE_ASK_REST,
    ID_FILE_KEEP_LONGER,
    ID_FILE_DELETE_PART,
    ID_FILE_ASK_AGAIN,
    ID_FILE_SEND_AGAIN,
    ID_WATCH_LIST,
    ID_PHONES,
    ID_STATION_WATCH,
    ID_STATION_WHEN_FREE,
    ID_STATION_PATHS,
    ID_STATION_PING,
    ID_SAVE_REPORT,
    ID_OPEN_FLIGHT,
};

// The plugins' submenus on a callsign menu, clear of every other menu's ids.
const int ID_PLUGIN_MENU = wxID_HIGHEST + 6000;
const int ID_PLUGIN_MENU_LAST = ID_PLUGIN_MENU + 399;
// The globe's menu: its own items, then the plugins' (docs/PLUGINS.md, "Globus").
const int ID_GLOBUS_HEADER = wxID_HIGHEST + 6400;
const int ID_GLOBUS_COPY = ID_GLOBUS_HEADER + 1;
const int ID_GLOBUS_CENTRE = ID_GLOBUS_HEADER + 2;
const int ID_GLOBUS_LAYER = ID_GLOBUS_HEADER + 10;  // the Layers list's ticks, up to 32
const int ID_GLOBUS_MENU = ID_GLOBUS_HEADER + 50;
const int ID_GLOBUS_MENU_LAST = ID_GLOBUS_MENU + 399;


enum Tab
{
    TAB_BROADCAST,
    TAB_SESSION,
    TAB_FILES,
    TAB_SEARCH,     // only while it is open
};

enum StatusField
{
    FIELD_CHANNEL,
    FIELD_MODE,
    FIELD_TRANSFERS,
    FIELD_HOST,     // data2g-host's address and state
    FIELD_THEME,    // the light and dark button, at the right end where it can switch
};
const int STATUS_FIELDS = canSwitchTheme() ? 5 : 4;

// A ragchew's ending, as the plugins' session notification names it.
std::string pluginEnding(ragtime::session::SessionChat::Ending ending);

constexpr int CLOCK_MS = 1000;
// The tune button: lit, and our bursts held, this long after the rig's
// tuner starts (an Icom's own tuner takes a few seconds, an AH-4 longer).
constexpr uint64_t TUNER_HOLD_MS = 10 * 1000;
// How long closing waits for our QRT to go, and a pick on the dial for
// our QSY, before going ahead without.
constexpr uint64_t QRT_WAIT_MS = 20000;
constexpr uint64_t QSY_WAIT_MS = 60000;
// A clock tick this much late goes in the flight recorder.
constexpr int64_t LATE_CLOCK_MS = 2000;
constexpr int MIN_PANE = 200;
// A reaction to our line shows in the status bar this long.
constexpr uint64_t REACTION_NOTE_MS = 30 * 1000;

wxString utf8(const std::string& text)
{
    return wxString::FromUTF8(text);
}

const char* const DOT = " \xc2\xb7 ";

std::string software()
{
    return std::string("Ragtime ") + versionString();
}

// Local time's lead on UTC, daylight time in it, for the strip's clock times.
long localOffsetSeconds()
{
    std::time_t now = std::time(nullptr);
    const std::tm* localNow = std::localtime(&now);
    if (localNow == nullptr) return 0;
    std::tm local = *localNow;
    const std::tm* utcNow = std::gmtime(&now);
    if (utcNow == nullptr) return 0;
    return globus::utcOffsetSeconds(local, *utcNow);
}

// "45 s", "3 min", "1 h 10 min".
std::string durationText(double seconds)
{
    long s = std::max(1L, (long)(seconds + 0.5));
    if (s < 60) return std::to_string(s) + " s";
    long minutes = (s + 30) / 60;
    if (minutes < 60) return std::to_string(minutes) + " min";
    return std::to_string(minutes / 60) + " h " + std::to_string(minutes % 60) + " min";
}

// When a file's repairs close: "21:50 (29 min)". Under an hour the Files
// tab's expiryText counts down ("29:56"), which reads oddly after "until".
std::string repairsUntilText(uint64_t untilMs, uint64_t nowMs, long utcOffsetS)
{
    if (untilMs > nowMs && untilMs - nowMs < 3600 * 1000)
        return session::clockTime(untilMs, utcOffsetS) + " (" + session::sessionLength(untilMs - nowMs) + ")";
    return files::expiryText(untilMs, nowMs, utcOffsetS);
}

// The local time so many seconds from now: "16:40".
wxString clockIn(double seconds)
{
    return (wxDateTime::Now() + wxTimeSpan::Seconds((wxLongLong)seconds)).Format("%H:%M");
}

// A Status column word for a station busy in a session: "QRL", "QRL with
// KC2G", "QSO w/ KC2G" (not "QRL? 25 min ago", probably free again).
bool busyWord(const std::string& word)
{
    return word == "QRL" || word.compare(0, 4, "QRL ") == 0 || word.compare(0, 6, "QSO w/") == 0;
}

// "From W1AW's QRL, 3 min ago" as the middle of a sentence.
std::string lowerFirst(std::string text)
{
    if (!text.empty() && text[0] >= 'A' && text[0] <= 'Z' && (text.size() < 2 || !(text[1] >= 'A' && text[1] <= 'Z')))
        text[0] = (char)(text[0] - 'A' + 'a');
    return text;
}

} // namespace

MainFrame::MainFrame()
    : wxFrame(nullptr, wxID_ANY, "Ragtime", wxDefaultPosition, wxSize(1280, 720))
    , prefs_(loadStationPrefs())
    , link_({prefs_.callsign, loadBool(keys::ACCEPT_SESSIONS, true), false, ragtime::link::HostLink::RAGCHEW_IDLE_TIMEOUT_S})
    , chat_(link_)
    , seals_(link_, chat_)
    , broadcastFiles_(link_, chat_, seals_)
    , session_(link_)
    , fileTraffic_(sessionFiles_, history_)
    , clock_(this)
    , voiceTimer_(this)
    , pictureTimer_(this)
{
    session_.setTraffic(&fileTraffic_);
    sessionLog_.setFolder(sessionLogDir());
    session_.setLog(&sessionLog_);
    broadcastLog_.setPath(broadcastLogPath());
    chat_.setLog(&broadcastLog_, HostConnection::nowMs());
    // A Hand names a call that isn't standard by a hash: one we have met.
    chat_.setCallFinder([this](uint32_t hash) {
        for (const broadcast::Station& s : stations_.stations())
        {
            if (protocol::handCallHash(s.call) == hash) return s.call;
        }
        for (const radio::PathEntry& e : pathLog_.entries())
        {
            if (protocol::handCallHash(e.call) == hash) return e.call;
        }
        return std::string();
    });
    pathLog_.setPath(pathLogPath(), HostConnection::nowMs());
    watch_.setCalls(loadWatchList());
    acceptWanted_ = link_.settings().acceptSessions;
    SetIcons(appIcons());
    // Every dialog and the main window must fit a 1366x768 screen.
    SetMinSize(wxSize(960, 600));

    globusOn_ = loadBool(keys::GLOBUS, true);
    toolsOnTop_ = loadBool(keys::TOOLS_ON_TOP, false);
    listWidth_ = std::max(MIN_PANE, loadInt(keys::LIST_WIDTH, listWidth_));
    tableWidth_ = std::max(MIN_PANE, loadInt(keys::TABLE_WIDTH, tableWidth_));
    globusWidth_ = std::max(MIN_PANE, loadInt(keys::GLOBUS_WIDTH, globusWidth_));
    recentHeight_ = std::max(MIN_PANE, loadInt(keys::RECENT_HEIGHT, recentHeight_));
    {
        int order = loadInt(keys::RECENT_ORDER, (int)recentOrder_);
        if (order >= (int)radio::WorkOrder::LikelyNow && order <= (int)radio::WorkOrder::Latest)
            recentOrder_ = static_cast<radio::WorkOrder>(order);
    }

    buildMenus();
    buildLayout();

    host_ = std::make_unique<HostConnection>(link_, [this](const std::vector<Event>& events) {
        onHostEvents(events);
    });
    host_->recorder().setFolder(flightRecorderDir(), HostConnection::nowMs());
    HostConnection::DataSide data;
    data.bytes = [this](const uint8_t* bytes, size_t length) { onSessionData(bytes, length); };
    // Receive only holds the session's bytes too.
    data.take = [this]() {
        return held_ ? std::vector<uint8_t>() : session_.takeDataOutput(HostConnection::nowMs());
    };
    data.up = [this](bool up) {
        session_.dataPort(up, HostConnection::nowMs());
        onSessionEvents();
        refreshSession();
    };
    host_->setDataSide(std::move(data));
    rig_ = std::make_unique<RigControl>([this]() { onDial(); }, [this]() { onMeters(); },
                                        [this](const std::string& what) { onSwrTrip(what); });
    rig_->setNote([this](const std::string& line) { host_->recorder().note(line, HostConnection::nowMs()); });
    // The dial's dropdown: the hot frequencies, tuned to when picked
    // (Eduardo N4EAC's idea).
    DialMenu::Rig dialRig;
    dialRig.dialHz = [this]() { return rig_ ? rig_->dialHz() : std::nullopt; };
    dialRig.canTune = [this]() { return rig_ && rig_->canTune(); };
    dialRig.tune = [this](uint64_t hz, std::optional<bool> narrow, const std::string& how) {
        return dialPicked(hz, narrow, how);
    };
    dialMenu_ = std::make_unique<DialMenu>(bar_->dial, hotFrequenciesPath(), std::move(dialRig));

    // Every broadcast item of ours is sealed once it has gone.
    // Plugins' messages waiting to ride along go in a chat line's burst.
    chat_.onRiders(
        [this](uint64_t nowMs) { return plugins_ ? plugins_->takeRiders(nowMs) : std::vector<protocol::App>(); },
        [this](uint64_t burst, const std::vector<uint32_t>& seqs, uint64_t nowMs) {
            if (plugins_) plugins_->ridersWent(burst, seqs, nowMs);
        });
    chat_.onItems([this](const std::vector<protocol::Record>& items, uint64_t burst, const std::string& mode,
                         uint64_t now) { seals_.going(items, burst, mode, now); });
    // A line of ours can be fixed in place until its seal goes (or would).
    chat_.setDraftCheck([this](uint32_t seq, uint32_t time) { return seals_.draft(seq, time); });
    setAutoReceive(loadBool(keys::AUTO_RECEIVE_BROADCAST, false));

    loadGearshift();
    setNarrow(gearshift_.narrowOnly());
    bar_->acceptSessions->SetValue(acceptWanted_);
    setPaused(loadBool(keys::PAUSED, false));
    stationList_->setColumns(loadColumns());
    broadcast::Column sort = broadcast::Column::Heard;
    if (int saved = loadInt(keys::SORT_COLUMN, (int)sort); saved >= 0 && saved < broadcast::COLUMN_COUNT)
        sort = static_cast<broadcast::Column>(saved);
    stationList_->setSort(sort, loadBool(keys::SORT_ASCENDING, true));

    loadFilesLog();
    // The desktop seat, off until Settings > Station turns it on.
    seat_ = std::make_unique<SeatServer>(static_cast<client::Desk&>(*this), software());
    seat_->pairing().load(loadSeatPhones());
    seat_->onPhonesChanged = [this]() { saveSeatPhones(seat_->pairing().save()); };
    seat_->onNote = [this](const std::string& line) {
        note_ = line;
        showStatus();
    };
    applyPrefs(true);
    applyRadioPrefs();
    spots_ = std::make_unique<SpotConnection>(
        [this](const std::string& line) { host_->recorder().note(line, HostConnection::nowMs()); });
    applySpotting();
    setupPlugins();
    // After the seals: a part read back asks for its repairs under them.
    broadcastFiles_.setPartsFolder(broadcastPartsDir(), HostConnection::nowMs());
    showStatus();
    refreshFiles();

    wxPersistentRegisterAndRestore(this, "MainWindow");
    if (!IsMaximized() && GetPosition() == wxDefaultPosition) Centre();

    refreshRecent(true);
    Bind(wxEVT_TIMER, [this](wxTimerEvent& e) {
        if (&e.GetTimer() == &voiceTimer_)
        {
            if (voicePlayer_) voicePlayer_->tick(voiceAudio(), HostConnection::nowMs());
            redrawVoices();
        }
        else if (&e.GetTimer() == &pictureTimer_)
            takeReadPictures();
        else
            onClock();
    });
    clock_.Start(CLOCK_MS);
    Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent& e) {
        // A picture being made asks before its work is thrown away, as
        // closing its own window does.
        if (pictureDialog_ && !pictureDialog_->Close(!e.CanVeto()))
        {
            e.Veto();
            return;
        }
        // A QRT first, so the net knows we've gone (Jeff, 2026-12-05),
        // if the operator says so when asked (Jeff, 2026-12-07: Yes by
        // default, or No, exit immediately); closing waits for it to go,
        // up to QRT_WAIT_MS. Closing again meanwhile quits at once.
        if (e.CanVeto() && !qrtDone_ && qrtBurst_ == 0 && prefs_.qrtOnClose && whyNoAnnounce().empty())
        {
            wxMessageDialog ask(this,
                                _("Send a QRT before Ragtime closes, so the net knows you've closed down?\n\n"
                                  "It goes on D2G now, and Ragtime closes once it has gone (20 s at most)."),
                                _("Close down (QRT)"), wxYES_NO | wxCANCEL | wxYES_DEFAULT | wxICON_QUESTION);
            ask.SetYesNoCancelLabels(_("Yes"), _("No, exit immediately"), _("Cancel"));
            const int answer = ask.ShowModal();
            if (answer == wxID_CANCEL)
            {
                e.Veto();
                return;
            }
            if (answer == wxID_NO) qrtDone_ = true;
        }
        if (e.CanVeto() && !qrtDone_ && qrtBurst_ == 0 && prefs_.qrtOnClose && whyNoAnnounce().empty())
        {
            const uint64_t now = HostConnection::nowMs();
            qrtBurst_ = chat_.closeDown(broadcastMode(), now);
            if (qrtBurst_ != 0)
            {
                host_->recorder().note("QRT before closing", now);
                host_->flush();
                qrtUntilMs_ = now + QRT_WAIT_MS;
                note_ = tr("Sending QRT before closing; close again to quit now");
                refreshMessages();
                showStatus();
                e.Veto();
                return;
            }
        }
        // The plugins are asked to stop first, while what they send
        // through is still here.
        if (plugins_) plugins_->stopAll();
        // What is under way ends here; a part received is kept, and the
        // log keeps it for next time.
        sessionFiles_.stopAll(tr("Ragtime was closed"));
        // Closing the client sockets does not end the modem's ARQ link.
        // Leave it explicitly while the command port is still open, so
        // the next Ragtime can call again and resume the kept file.
        session_.leaveNow(HostConnection::nowMs());
        host_->flush();
        // The deck lets go of the microphone before the audio stops.
        if (voiceDeck_) voiceDeck_->Close(true);
        // The gearshift stops asking the rig for the band's noise.
        if (gearDialog_) gearDialog_->Close(true);
        voiceTimer_.Stop();
        if (voiceAudio_) voiceAudio_->stop();
        // The Ear's change goes back, and a filter Ragtime changed is put
        // back as it was found, before the rig closes.
        if (ear_) ear_->Close(true);
        if (auto f = filterEdit_.quit()) setRigFilter(*f, "put back as found: Ragtime closed");
        // data2g-host keeps its TX level after we go: what Auto ALC took
        // off goes back.
        if (std::optional<double> back = autoAlc_.restore()) sendTxLevel(*back, "Ragtime closed");
        // What is queued for PSKReporter goes, and the feed is told goodbye.
        spots_->quit(HostConnection::nowMs());
        // Unkeyed and closed before anything else.
        rig_->stop();
        host_->recorder().note("Ragtime closed", HostConnection::nowMs());
        fileTraffic_.update(HostConnection::nowMs());
        saveFilesLog(true);
        chat_.closeLog(HostConnection::nowMs());
        rememberDividers();
        saveBool(keys::GLOBUS, globusOn_);
        saveInt(keys::LIST_WIDTH, listWidth_);
        saveInt(keys::TABLE_WIDTH, tableWidth_);
        saveInt(keys::GLOBUS_WIDTH, globusWidth_);
        saveInt(keys::RECENT_HEIGHT, recentHeight_);
        saveInt(keys::RECENT_ORDER, (int)recentOrder_);
        saveColumns(stationList_->columns());
        saveInt(keys::SORT_COLUMN, (int)stationList_->sortColumn());
        saveBool(keys::SORT_ASCENDING, stationList_->sortAscending());
        wxConfigBase::Get()->Flush();
        e.Skip();
    });
    Bind(wxEVT_ACTIVATE, [this](wxActivateEvent& e) {
        if (e.GetActive()) updateTabLabels();
        e.Skip();
    });

    if (prefs_.callsign.empty()) CallAfter([this]() { showSettings(); });

    // ragtimectl's socket, as Settings > Station has it (off by default).
    applyControl();
}

MainFrame::~MainFrame()
{
    // No command from the control socket after this.
    control_.reset();
    // Nothing made in the background after this; what was being made is
    // made again at the next start.
    stopSends();
    // Phones first: their snapshots read every engine.
    seat_.reset();
    clock_.Stop();
    voiceTimer_.Stop();
    pictureTimer_.Stop();
    // No callback from the audio thread after this.
    if (voiceAudio_) voiceAudio_->stop();
    dialMenu_.reset();
    gpsd_.reset();
    rig_.reset();
    host_.reset();
    // The panes go now, while the engines their callbacks read are still
    // here. Left to wxFrame's own teardown, after our members have gone,
    // GTK moves the focus as it destroys them, and a message list that had
    // it redraws its rows through callbacks into a gearshift and seals
    // already destroyed (a crash on quitting, 2026-10-26). The menu bar and
    // the status bar are wxFrame's to delete.
    wxWindowList children = GetChildren();
    for (wxWindow* child : children)
    {
        if (child == GetMenuBar() || child == GetStatusBar()) continue;
        delete child;
    }
}

//-------------------------------------------------------------------------
// Building the window
//-------------------------------------------------------------------------

void MainFrame::buildMenus()
{
    auto* file = new wxMenu;
    file->Append(ID_SEND_FILE, _("&Send file...\tCtrl+O"),
                 _("Offers files to the station you're in a session with, or calls the station picked first"));
    file->Append(ID_SEND_PICTURE, _("Send a &picture..."),
                 _("Sends a picture to the station you're in a session with, shown as it comes"));
    file->Append(ID_OPEN_RECEIVED, _("Open &received folder"), _("Where files you receive go"));
    file->AppendSeparator();
    file->Append(ID_BROADCAST_FILE, _("&Broadcast a file...\tCtrl+Shift+B"),
                 _("Sends a file to everyone on D2G, with repairs for stations that miss pieces"));
    file->Append(ID_BROADCAST_PICTURE, _("Broadcast a pi&cture..."),
                 _("Sends a picture to everyone on D2G, shown as it comes, with repairs for stations that miss "
                 "pieces"));
    file->Append(ID_SENDS, _("Sen&ds...\tCtrl+Shift+S"),
                 _("Pictures coded ahead of time, ready to go at once, and the pictures you sent before"));
    file->AppendCheckItem(ID_AUTO_RECEIVE, _("&Receive broadcast files automatically"),
                          _("Files broadcast on D2G are saved in the received folder without asking"));
    file->AppendSeparator();
    file->Append(wxID_EXIT, _("&Quit\tCtrl+Q"));

    auto* station = new wxMenu;
    station->Append(ID_MESSAGE_STATION, _("&Message the selected station\tCtrl+M"),
                    _("Starts a line to the station picked in the list, \"@W1AW\""));
    station->Append(ID_CHECK_IN, _("Request &roll call\tCtrl+I"),
                    _("Broadcasts your check-in (callsign, locator and whether you take sessions) and calls the "
                    "roll: every Ragtime that hears it checks in back by Hand"));
    station->Append(ID_QSY, _("Change &frequency (QSY)..."),
                    _("Changes the rig's frequency, telling the net where you went first"));
    station->Append(ID_CLOSE_DOWN, _("Close &down (QRT)"),
                    _("Broadcasts a QRT: other stations show you as closing down until they hear you again"));
    station->AppendSeparator();
    station->Append(ID_CALL, _("&Call...\tCtrl+K"), _("Starts a session (a ragchew) with the station picked in the list, "
                                                "or one you name"));
    station->Append(ID_LEAVE, _("&Leave the session\tCtrl+L"),
                    _("Leaves once what you sent is acknowledged (DISCONNECT); while calling, stops the call"));
    station->Append(ID_LEAVE_NOW, _("Leave &now\tCtrl+Shift+L"), _("Leaves at once (ABORT)"));
    station->Append(ID_STATION_SEND_FILE, _("Send a &file..."), _("Offers files in the session, calling the station first if "
                                                             "you aren't in one with it"));
    station->AppendSeparator();
    station->Append(ID_WATCH_LIST, _("&Watch list..."), _("Bells on callsigns: a notification when one is heard on D2G "
                                                     "or sends QRV"));
    station->AppendSeparator();
    station->AppendCheckItem(ID_PAUSE, _("&Pause sending\tCtrl+P"));

    viewMenu_ = new wxMenu;
    viewMenu_->AppendCheckItem(ID_GLOBUS, _("&Globus\tCtrl+Shift+G"));
    viewMenu_->AppendCheckItem(ID_EAR, _("&Ear\tCtrl+E"), _("A waterfall of what the radio hears"));
    viewMenu_->AppendCheckItem(ID_VOICE_DECK, _("&Microphone deck\tCtrl+Shift+M"),
                               _("Push to talk: record a voice message for the net or the session"));
    auto* columns = new wxMenu;
    for (broadcast::Column c : broadcast::ALL_COLUMNS)
    {
        columns->AppendCheckItem(StationList::ID_COLUMN_FIRST + (int)c, wxString::FromUTF8(broadcast::columnLabel(c)));
    }
    viewMenu_->AppendSubMenu(columns, _("Station &columns"),
                             _("The station table's columns, shown while Globus is off"));
    viewMenu_->AppendCheckItem(ID_TOOLS_ON_TOP, _("Keep tool windows on &top"),
                               _("The Ear, the microphone deck, the gearshift and pictures stay above the main "
                               "window, from the next time each opens"));
    viewMenu_->AppendSeparator();
    viewMenu_->Append(ID_TAB_BROADCAST, _("&Broadcast\tCtrl+1"));
    viewMenu_->Append(ID_TAB_SESSION, _("&Session\tCtrl+2"));
    viewMenu_->Append(ID_TAB_FILES, _("&Files\tCtrl+3"));
    viewMenu_->Append(ID_SEARCH, _("Sea&rch...\tCtrl+F"), _("Finds words in every Broadcast line and every ragchew kept"));
    viewMenu_->AppendSeparator();
    viewMenu_->Append(ID_PHONES, _("P&hones..."), _("Phones running Raggety that sit at this station over your network: "
                                                 "pair one with a code, or forget one"));

    auto* settings = new wxMenu;
    settings->Append(ID_STATION_SETTINGS, _("&Station...\tCtrl+,"));
    settings->Append(ID_RIG_SETTINGS, _("&Rig..."));
    settings->Append(ID_VOICE_SETTINGS, _("&Voice..."), _("The microphone and speaker for voice messages"));
    settings->Append(ID_SPOTTING_SETTINGS, _("Spo&tting..."),
                     _("Reporting the stations you hear to PSKReporter, and who hears you"));
    settings->Append(ID_PLUGINS_SETTINGS, _("&Plugins..."), _("The plugins Ragtime runs: on or off, whether they may send, "
                                                         "and what they wrote"));
    settings->Append(ID_CLEAR_SWR_TRIP, _("&Clear the SWR trip..."),
                     _("Lets Ragtime send and key the rig again after the SWR went over 3:1"));
    settings->Append(ID_GEARSHIFT, _("&Gearshift...\tCtrl+G"));
    settings->AppendCheckItem(ID_NARROW, _("&500 Hz only\tCtrl+5"));
    settings->AppendCheckItem(ID_SEAL_CHAT, _("Seal my broadcast &messages"),
                              _("A minute after you stop sending, a seal goes out listing your messages, so a station "
                              "that missed one can ask for it again. It is a transmission of its own: 10 to 60 s of "
                              "airtime on a poor link. Files you broadcast are always sealed."));
    settings->AppendSeparator();
    Spelling::get().addMenu(this, settings);

    auto* help = new wxMenu;
    help->Append(ID_SAVE_REPORT, _("Save a &report..."),
                 _("Zips the flight recorder (the last 7 days of the link to data2g-host) with your settings, "
                 "to send with a bug"));
    help->Append(ID_OPEN_FLIGHT, _("Open the &flight recorder folder"));
    help->AppendSeparator();
    help->Append(wxID_ABOUT, _("&About Ragtime"));

    auto* menus = new wxMenuBar;
    menus->Append(file, _("&File"));
    menus->Append(station, _("S&tation"));
    menus->Append(viewMenu_, _("&View"));
    menus->Append(settings, _("&Settings"));
    menus->Append(help, _("&Help"));
    SetMenuBar(menus);

    Bind(wxEVT_MENU, [this](wxCommandEvent&) { Close(); }, wxID_EXIT);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { broadcastFile(); }, ID_BROADCAST_FILE);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { sendPicture(true); }, ID_BROADCAST_PICTURE);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { sendPicture(false); }, ID_SEND_PICTURE);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { showSends(); }, ID_SENDS);
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& e) { e.Enable(!prefs_.callsign.empty()); }, ID_BROADCAST_PICTURE);
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& e) {
        e.Enable(session_.phase() == session::SessionChat::Phase::Connected);
    }, ID_SEND_PICTURE);
    Bind(wxEVT_MENU, [this](wxCommandEvent& e) { setAutoReceive(e.IsChecked()); }, ID_AUTO_RECEIVE);
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& e) { e.Enable(!prefs_.callsign.empty()); }, ID_BROADCAST_FILE);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { showGearshift(); }, ID_GEARSHIFT);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { showSettings(); }, ID_STATION_SETTINGS);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { showSettings(SettingsDialog::Page::Rig); }, ID_RIG_SETTINGS);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { showSettings(SettingsDialog::Page::Voice); }, ID_VOICE_SETTINGS);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { showSettings(SettingsDialog::Page::Spotting); }, ID_SPOTTING_SETTINGS);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { showPluginsDialog(); }, ID_PLUGINS_SETTINGS);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { clearSwrTrip(); }, ID_CLEAR_SWR_TRIP);
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& e) { e.Enable(rig_ && rig_->swrTripped()); }, ID_CLEAR_SWR_TRIP);
    Bind(wxEVT_MENU, [this](wxCommandEvent& e) { setNarrow(e.IsChecked()); }, ID_NARROW);
    Bind(wxEVT_MENU, [this](wxCommandEvent& e) { setSealChat(e.IsChecked()); }, ID_SEAL_CHAT);
    Bind(wxEVT_MENU, [this](wxCommandEvent& e) { setGlobus(e.IsChecked()); }, ID_GLOBUS);
    Bind(wxEVT_MENU, [this](wxCommandEvent& e) { setEar(e.IsChecked()); }, ID_EAR);
    Bind(wxEVT_MENU, [this](wxCommandEvent& e) { setVoiceDeck(e.IsChecked()); }, ID_VOICE_DECK);
    Bind(wxEVT_MENU, [this](wxCommandEvent& e) {
        toolsOnTop_ = e.IsChecked();
        saveBool(keys::TOOLS_ON_TOP, toolsOnTop_);
    }, ID_TOOLS_ON_TOP);
    Bind(wxEVT_MENU, [this](wxCommandEvent& e) { setPaused(e.IsChecked()); }, ID_PAUSE);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { checkIn(); }, ID_CHECK_IN);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { closeDown(); }, ID_CLOSE_DOWN);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { changeFrequency(); }, ID_QSY);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { showWatchList(); }, ID_WATCH_LIST);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { callPrompt(); }, ID_CALL);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { leaveSession(); }, ID_LEAVE);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { leaveSessionNow(); }, ID_LEAVE_NOW);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { sendFilePrompt(""); }, ID_SEND_FILE);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { sendFilePrompt(""); }, ID_STATION_SEND_FILE);
    Bind(wxEVT_MENU, [](wxCommandEvent&) {
        wxFileName::Mkdir(wxString::FromUTF8(receivedFolder()), wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);
        openWithDesktop(receivedFolder());
    }, ID_OPEN_RECEIVED);
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& e) {
        e.Enable(session_.phase() == session::SessionChat::Phase::Connected || canCall());
    }, ID_SEND_FILE, ID_STATION_SEND_FILE);
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& e) { e.Enable(canCall() || session_.active()); }, ID_CALL);
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& e) {
        e.Enable(session_.phase() == session::SessionChat::Phase::Calling
                 || session_.phase() == session::SessionChat::Phase::Connected);
    }, ID_LEAVE);
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& e) { e.Enable(session_.active()); }, ID_LEAVE_NOW);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        tabs_->SetSelection(TAB_BROADCAST);
        if (!pickedCall().empty()) broadcast_->address(pickedCall());
    }, ID_MESSAGE_STATION);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { tabs_->SetSelection(TAB_BROADCAST); }, ID_TAB_BROADCAST);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { tabs_->SetSelection(TAB_SESSION); }, ID_TAB_SESSION);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { tabs_->SetSelection(TAB_FILES); }, ID_TAB_FILES);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { openSearch(); }, ID_SEARCH);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { showPhones(); }, ID_PHONES);
    Bind(wxEVT_MENU, [this](wxCommandEvent& e) { stationList_->toggleColumn(e.GetId()); },
         StationList::ID_COLUMN_FIRST, StationList::ID_COLUMN_FIRST + broadcast::COLUMN_COUNT - 1);
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& e) {
        int index = e.GetId() - StationList::ID_COLUMN_FIRST;
        broadcast::Column c = static_cast<broadcast::Column>(index);
        const auto& shown = stationList_->columns();
        e.Check(std::find(shown.begin(), shown.end(), c) != shown.end());
        e.Enable(c != broadcast::Column::Call);
    }, StationList::ID_COLUMN_FIRST, StationList::ID_COLUMN_FIRST + broadcast::COLUMN_COUNT - 1);
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& e) { e.Enable(!pickedCall().empty()); },
         ID_MESSAGE_STATION);
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& e) { e.Enable(!prefs_.callsign.empty()); }, ID_CHECK_IN);
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& e) { e.Enable(whyNoAnnounce().empty()); }, ID_CLOSE_DOWN);
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& e) { e.Enable(rig_ && rig_->canTune()); }, ID_QSY);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        ReportFacts facts;
        facts.callsign = prefs_.callsign;
        facts.host = host_->address();
        facts.hostState = host_->describe();
        facts.lastError = host_->lastError();
        if (plugins_)
        {
            for (const auto& p : plugins_->plugins())
            {
                const plugin::Link* link = p->link.get();
                std::string line = plugin::describe(p->manifest.name.empty() ? p->manifest.id : p->manifest.name,
                                                    p->manifest.version, p->manifest.commit);
                if (link && link->commitDiffers()) line += ", says it is " + link->commit();
                line += p->on ? ", on, " : ", off, ";
                line += PluginHost::stateName(p->state);
                if (p->dev) line += ", given with --plugin";
                if (p->unrestricted) line += ", airtime unrestricted";
                if (p->manifest.deskRead && p->deskRead) line += ", reads the station";
                if (plugins_->reportLocatorBy() == p->manifest.id) line += ", reporting from " + plugins_->reportLocator();
                if (!p->problem.empty()) line += colon() + p->problem;
                facts.plugins.push_back(line);
            }
        }
        saveReport(this, host_->recorder(), facts);
    }, ID_SAVE_REPORT);
    Bind(wxEVT_MENU, [](wxCommandEvent&) {
        wxFileName::Mkdir(wxString::FromUTF8(flightRecorderDir()), wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);
        openWithDesktop(flightRecorderDir());
    }, ID_OPEN_FLIGHT);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        wxAboutDialogInfo info;
        info.SetName("Ragtime");
        info.SetVersion(versionString());
        info.SetDescription(_("A plain chat client for Data2G. With file transfers. And images. And voice messages. "
                              "And plugins. Okay, well, maybe it's not that plain after all.\n"
                              "Blame Jeff Baitis AG7EW.\n\n"
                              "Welcome to the D2G net. Sometimes we ragchew.\n\n"
                              "Ragtime talks to a data2g-host you run; it never starts one.\n\n"
                              "Spotting: data from PSK Reporter by Philip Gladstone. Live spots from "
                              "mqtt.pskreporter.info by Tom Fanning M0LTE.")
                            + (ragtime::image::available()
                                   ? "\n\n" + wxString::Format(_("Pictures: %s"), utf8(ragtime::image::versions()))
                                   : wxString()));
        info.SetLicence("MIT");
        info.SetWebSite("https://github.com/baitisj/ragtime");
        info.AddDeveloper("Jeff Baitis, AG7EW");
        info.AddDeveloper(_("Tim Vetter: the macOS port"));
        info.AddDeveloper(_("Eduardo, N4EAC: hot frequencies on the dial"));
        info.AddDeveloper(_("Larry O'Cull: dark mode on Windows"));
        info.AddDeveloper(_("KJ4PRT: the control socket and ragtimectl"));
        info.AddDeveloper(_("Jesse Forkum: Ion HF"));
        wxAboutBox(info, this);
    }, wxID_ABOUT);
}

void MainFrame::buildLayout()
{
    auto* root = new wxPanel(this);
    bar_ = new ConnectionBar(root);

    outer_ = new wxSplitterWindow(root, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                  wxSP_LIVE_UPDATE | wxSP_3DSASH | wxSP_NO_XP_THEME);
    outer_->SetMinimumPaneSize(MIN_PANE);
    outer_->SetSashGravity(0.0);
    // The station list over Recent work, which keeps its height as the
    // window grows.
    left_ = new wxSplitterWindow(outer_, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                 wxSP_LIVE_UPDATE | wxSP_3DSASH | wxSP_NO_XP_THEME);
    left_->SetMinimumPaneSize(MIN_PANE);
    left_->SetSashGravity(1.0);
    stationList_ = new StationList(left_, stations_);
    recent_ = new RecentWorkPane(left_);
    recent_->setOrder(recentOrder_);
    left_->SplitHorizontally(stationList_, recent_, -recentHeight_);

    inner_ = new wxSplitterWindow(outer_, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                  wxSP_LIVE_UPDATE | wxSP_3DSASH | wxSP_NO_XP_THEME);
    inner_->SetMinimumPaneSize(MIN_PANE);
    // Globus keeps its width as the window grows; the messages take the rest.
    inner_->SetSashGravity(1.0);

    middle_ = new wxPanel(inner_);
    tabs_ = new TabBook(middle_);
    broadcast_ = new BroadcastPage(tabs_, chat_);
    // Broadcast, Session, Files, in that order; Search follows them while
    // it is open (CLAUDE.md).
    tabs_->AddPage(broadcast_, _("Broadcast"), true);
    sessionPage_ = new SessionPage(tabs_, session_, fileTraffic_);
    tabs_->AddPage(sessionPage_, wtr("Session \xc2\xb7 none"));
    filesPage_ = new FilesPage(tabs_, history_);
    tabs_->AddPage(filesPage_, _("Files"));
    // The Search tab is made now and put on the strip only while open.
    searchPage_ = new SearchPage(tabs_);
    searchPage_->Hide();
    tabs_->setClosable(searchPage_, true);
    tabs_->setStyle(sessionPage_, false, true);
    sessionStyle_ = 2;
    auto* middleSizer = new wxBoxSizer(wxVERTICAL);
    middleSizer->Add(tabs_, 1, wxEXPAND);
    middle_->SetSizer(middleSizer);
    // The Globus toggle's place on the tab strip while the globe is hidden:
    // over the strip's empty right end, unlit.
    tabToggle_ = new GlobusToggle(middle_);
    tabToggle_->setOn(false);
    tabToggle_->Hide();

    globus_ = new GlobusPanel(inner_);
    outer_->SplitVertically(left_, inner_, globusOn_ ? listWidth_ : tableWidth_);
    if (globusOn_)
        inner_->SplitVertically(middle_, globus_, -globusWidth_);
    else
        inner_->Initialize(middle_);
    if (!globusOn_) globus_->Hide();

    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(bar_, 0, wxEXPAND);
    sizer->Add(outer_, 1, wxEXPAND);
    root->SetSizer(sizer);

    // Our own tooltips, not wx's wxSTB_SHOW_TIPS: with it on, wx asserts
    // on any tooltip set by hand.
    CreateStatusBar(STATUS_FIELDS, wxSTB_DEFAULT_STYLE & ~wxSTB_SHOW_TIPS);
    if (canSwitchTheme())
    {
        themeButton_ = new wxBitmapButton(GetStatusBar(), wxID_ANY, wxBitmapBundle(), wxDefaultPosition,
                                          wxDefaultSize, wxBU_EXACTFIT | wxBORDER_NONE);
        showThemeButton();
        themeButton_->Bind(wxEVT_BUTTON, [](wxCommandEvent&) {
            ThemeChoice choice = themeIsDark() ? ThemeChoice::Light : ThemeChoice::Dark;
            saveInt(keys::THEME, (int)choice);
            applyTheme(choice);
        });
        // From the button, or the desktop switching under us.
        Bind(wxEVT_SYS_COLOUR_CHANGED, [this](wxSysColourChangedEvent& e) {
            e.Skip();
            showThemeButton();
        });
    }
    sizeStatusFields();
    // The theme button sits in its field, which moves as the window resizes
    // (and maximizing hides the size grip beside it).
    GetStatusBar()->Bind(wxEVT_SIZE, [this](wxSizeEvent& e) {
        e.Skip();
        CallAfter([this]() { sizeStatusFields(); });
    });
    // On hover the host's field explains itself (or gives the last error),
    // and a field cut short shows its whole text, as wxSTB_SHOW_TIPS would.
    GetStatusBar()->Bind(wxEVT_MOTION, [this](wxMouseEvent& e) {
        wxStatusBar* bar = GetStatusBar();
        wxString tip;
        for (int i = 0; i < FIELD_THEME; i++)
        {
            wxRect field;
            if (!bar->GetFieldRect(i, field) || !field.Contains(e.GetPosition())) continue;
            wxString text = bar->GetStatusText(i);
            if (i == FIELD_HOST)
                tip = hostTip_;
            else if (i == FIELD_CHANNEL)
                tip = channelTip_;
            else if (bar->GetTextExtent(text).x > field.width - FromDIP(8))
                tip = text;
        }
        if (bar->GetToolTipText() != tip) bar->SetToolTip(tip);
        e.Skip();
    });

    // The connection bar.
    bar_->narrow->Bind(wxEVT_TOGGLEBUTTON, [this](wxCommandEvent& e) { setNarrow(e.IsChecked()); });
    bar_->ear->Bind(wxEVT_TOGGLEBUTTON, [this](wxCommandEvent& e) { setEar(e.IsChecked()); });
    bar_->tuner->Bind(wxEVT_TOGGLEBUTTON, [this](wxCommandEvent&) {
        std::string why;
        if (startTuner(why)) return;
        note_ = subst(tr("Tune: {0}"), {why});
        showStatus();
    });
    bar_->pause->Bind(wxEVT_TOGGLEBUTTON, [this](wxCommandEvent& e) { setPaused(e.IsChecked()); });
    bar_->swrBar->onClear([this]() { clearSwrTrip(); });
    bar_->autoAlc->SetValue(loadBool(keys::AUTO_ALC, false));
    autoAlc_.setEnabled(bar_->autoAlc->GetValue());
    bar_->autoAlc->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent& e) { setAutoAlc(e.IsChecked()); });
    bar_->acceptSessions->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent& e) {
        acceptWanted_ = e.IsChecked();
        saveBool(keys::ACCEPT_SESSIONS, e.IsChecked());
        applyPrefs(false);
        applySending();
    });

    // The station list.
    stationList_->onSelect([this](const std::string& call) {
        if (!call.empty())
        {
            recent_->clearSelection();
            endReview();
        }
        stationPicked(call);
    });
    // Double-clicked (or Enter): a ragchew with it (Jeff, 2026-11-13).
    // Message @ on its menu addresses a line instead.
    stationList_->onActivate([this](const std::string& call) { openSession(call); });
    stationList_->onMenu([this](const std::string& call) { stationMenu(call, "stations"); });
    stationList_->bells([this](const std::string& call) { return watch_.belled(call); },
                        [this](const std::string& call) { return watch_.bellTip(call); });

    // Recent work: as the station list, and its order kept. A pick also
    // shows the earlier ragchews with the station, read only, on the
    // Session tab (Jeff, 2026-11-25).
    recent_->onSelect([this](const std::string& call) {
        if (!call.empty()) stationList_->clearSelection();
        stationPicked(call);
        reviewSession(call);
    });
    recent_->onActivate([this](const std::string& call) { openSession(call); });

    // The Search tab: the logs on disk, with their rolled history.
    searchPage_->sources([this]() { return search::historySources(broadcastLog_.path(), sessionLog_.folder()); });
    searchPage_->onJump([this](const search::Hit& hit) { jumpToHit(hit); });
    searchPage_->onClose([this]() { closeSearch(); });
    for (FindStrip* strip : {broadcast_->findStrip(), sessionPage_->findStrip()})
    {
        strip->onStep([this](int step) { stepHit(step); });
        strip->onBack([this]() { backToSearch(); });
    }
    recent_->onMenu([this](const std::string& call) { stationMenu(call, "recent"); });
    recent_->onOrder([this](radio::WorkOrder order) {
        recentOrder_ = order;
        saveInt(keys::RECENT_ORDER, (int)order);
        refreshRecent(true);
    });
    recent_->bells([this](const std::string& call) { return watch_.belled(call); });

    // The Broadcast tab.
    broadcast_->onSend([this](const std::string& typed) { return sendTyped(typed); });
    broadcast_->onLineMenu([this](wxMenu& menu, const std::string& call) { appendPluginMenus(menu, call, "chat"); });
    broadcast_->onCallsign([this](const std::string& call) { openSession(call); },
                           [this](const std::string& call) { return knownStation(call); });
    broadcast_->onGear([this]() { showGearshift(); });
    broadcast_->onAdoptGear([this](const std::string& mode) { adoptGear(mode); });
    broadcast_->nameModes([this](const std::string& mode) { return gearshift_.shortName(mode); });
    broadcast_->sealMarks(
        [this](const broadcast::Message& m) {
            // A file's line goes by its announce, the item its seal lists.
            if (m.kind == broadcast::Message::Kind::File)
            {
                broadcast::BroadcastFile f;
                if (m.file == 0 || !broadcastFiles_.find(m.file, HostConnection::nowMs(), f) || f.seq == 0)
                    return broadcast::Seals::ItemMark();
                return m.ours ? seals_.ourMark(f.seq) : seals_.theirMark(f.from, f.seq);
            }
            return m.ours ? seals_.ourMark(m.seq) : seals_.theirMark(m.from, m.seq);
        },
        [this]() { return seals_.version(); });
    broadcast_->onCancel([this](uint64_t id) {
        chat_.cancel(id);
        host_->flush();
        refreshMessages();
    });
    broadcast_->onResend([this](uint64_t id) {
        chat_.resend(id, broadcastMode(), HostConnection::nowMs());
        host_->flush();
        refreshMessages();
    });
    broadcast_->onEdit(
        [this](uint64_t id, const std::string& typed) {
            broadcast::BroadcastChat::EditResult r = chat_.edit(id, typed, broadcastMode(), HostConnection::nowMs());
            host_->flush();
            refreshMessages();
            return r;
        },
        [this](uint64_t id) { return editInfo(id); });
    broadcast_->onHistory([this]() { return chat_.loadOlder(); }, [this](bool hold) { chat_.holdHistory(hold); });
    broadcast_->onReact([this](uint64_t id, uint8_t code) {
        uint64_t now = HostConnection::nowMs();
        if (code == 0) chat_.unreact(id);
        else chat_.react(id, code, now);
        refreshMessages();
    });
    broadcast_->onCheckIn([this] { checkIn(); }, [this] { return chat_.whyNoRollCall(); });
    broadcast_->onPing([this](const std::string& call) { pingStation(call); },
                       [this](const std::string& call) { return whyNoPing(call); });
    broadcast_->onBroadcastFile([this]() { broadcastFile(); });
    broadcast_->fileCards([this](uint64_t id, FileCard& card) { return fileCard(id, card); });
    broadcast_->onFileAction([this](uint64_t id, const std::string& action) { broadcastFileAction(id, action); });
    broadcast_->onBroadcastPicture([this]() { sendPicture(true); });
    broadcast_->onVoiceDeck([this]() { setVoiceDeck(voiceDeck_ == nullptr); });
    broadcast_->pictures([this](uint64_t id, const wxWindow* list, const wxString& href) {
        return pictureHtml("b" + std::to_string(id), list, href);
    });
    // A notice's plugin name clicked: its plugin opens it in its tab.
    auto noticeOpens = [this](uint16_t app) { return plugins_ && plugins_->opensNotices(app); };
    auto openNotice = [this](const plugin::Notice& n) {
        if (plugins_) plugins_->openNotice(n);
    };
    broadcast_->onPluginNotice(noticeOpens, openNotice);
    broadcast_->onFollowQsy([this] { return rig_ && rig_->canTune(); },
                            [this](const std::string& call, uint64_t hz, protocol::Status::Width width) {
                                followQsy(call, hz, width);
                            });
    sessionPage_->onPluginNotice(noticeOpens, openNotice);
    broadcast_->pastPictures(
        [this](const std::string& path, const wxWindow* list, const wxString& href) {
            return pastPictureHtml(path, list, href);
        },
        [this](const std::string& path) { viewPictureFile(path, wxFileName(utf8(path)).GetFullName()); });
    broadcast_->voices([this](const std::string& key, const wxWindow* list, bool picked) { return voiceHtml(key, list, picked); },
                       [this](const std::string& key, const std::string& href) { voiceAction(key, href); });
    // The Session tab.
    sessionPage_->onSend([this](const std::string& typed) {
        if (session_.send(typed, HostConnection::nowMs()) == 0) return false;
        host_->flush();
        refreshSession();
        return true;
    });
    sessionPage_->onCancel([this]() { leaveSession(); });
    sessionPage_->onLeave([this]() { leaveSession(); });
    sessionPage_->onLeaveNow([this]() { leaveSessionNow(); });
    sessionPage_->onCallAgain([this](const std::string& call) { callStation(call); });
    sessionPage_->onLineMenu([this](wxMenu& menu, const std::string& call) { appendPluginMenus(menu, call, "chat"); });
    sessionPage_->onPluginMenu([this](wxMenu& menu, const std::string& call) { appendPluginMenus(menu, call, "session", false); },
                               [this](const std::string& call) { return plugins_ && !plugins_->submenus(call).empty(); });
    sessionPage_->onCallsign([this](const std::string& call) { openSession(call); },
                             [this](const std::string& call) { return knownStation(call); });
    sessionPage_->onResend([this](uint64_t id) {
        if (session_.resend(id, HostConnection::nowMs()) == 0) return;
        host_->flush();
        refreshSession();
    });
    sessionPage_->onHistory([this]() { return session_.loadOlder(); }, [this](bool hold) { session_.holdHistory(hold); });
    sessionPage_->onReact([this](uint64_t id, uint8_t code) {
        if (!session_.react(id, code, HostConnection::nowMs())) return;
        host_->flush();
        refreshSession();
    });
    sessionPage_->onSendFile([this]() { sendFilePrompt(session_.peer()); });
    sessionPage_->onSendPicture([this]() { sendPicture(false); });
    sessionPage_->onVoiceDeck([this]() { setVoiceDeck(voiceDeck_ == nullptr); });
    sessionPage_->pictures([this](uint64_t id, const wxWindow* list, const wxString& href, const wxString& stopHref) {
        return pictureHtml("s" + std::to_string(id), list, href, stopHref);
    });
    sessionPage_->pastPictures(
        [this](const std::string& path, const wxWindow* list, const wxString& href) {
            return pastPictureHtml(path, list, href);
        },
        [this](const std::string& path) { viewPictureFile(path, wxFileName(utf8(path)).GetFullName()); });
    sessionPage_->voices([this](const std::string& key, const wxWindow* list, bool picked) { return voiceHtml(key, list, picked); },
                         [this](const std::string& key, const std::string& href) { voiceAction(key, href); });
    sessionPage_->onDropFiles([this](const std::vector<std::string>& paths) {
        if (session_.phase() == session::SessionChat::Phase::Connected)
            queueFiles(session_.peer(), paths);
        else
            wxMessageBox(_("Files go in a session: call a station first, then drop them here."), _("Send a file"),
                         wxOK | wxICON_INFORMATION, this);
    });
    sessionPage_->onFileAction([this](const std::string& action, uint64_t id) { fileAction(action, id); });
    // The Files tab: each row's menu comes from what moves it.
    filesPage_->onRowMenu([this](const files::FileRow& row, wxMenu& menu) {
        if (row.via == files::Via::Session) sessionFileMenu(row, menu);
        else broadcastFileMenu(row, menu);
    });
    filesPage_->onFinishedMenu([this](const files::FinishedFile& file, wxMenu& menu) { finishedFileMenu(file, menu); });
    startSends();
    filesPage_->onPlayVoice(
        [this](const files::FinishedFile& file) {
            const std::string key = "p" + file.path;
            voiceAction(key, voiceQueue_.playing() == key ? "voice:stop:0" : "voice:play:0");
        },
        [this](const std::string& path) { return voiceQueue_.playing() == "p" + path; });
    filesPage_->onOpenFolder([]() {
        wxFileName::Mkdir(wxString::FromUTF8(receivedFolder()), wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);
        openWithDesktop(receivedFolder());
    });
    tabs_->Bind(wxEVT_AUINOTEBOOK_PAGE_CHANGED, [this](wxAuiNotebookEvent& e) {
        updateTabLabels();
        placeTabToggle();
        e.Skip();
    });

    // Globus on and off, from its own toggle or the one on the tab strip.
    auto toggled = [this](wxCommandEvent& e) { setGlobus(e.IsChecked()); };
    globus_->toggle()->Bind(wxEVT_TOGGLEBUTTON, toggled);
    tabToggle_->Bind(wxEVT_TOGGLEBUTTON, toggled);
    middle_->Bind(wxEVT_SIZE, [this](wxSizeEvent& e) {
        e.Skip();
        CallAfter([this]() { placeTabToggle(); });
    });
    GetMenuBar()->Check(ID_GLOBUS, globusOn_);
    GetMenuBar()->Check(ID_TOOLS_ON_TOP, toolsOnTop_);
    stationList_->setNarrow(globusOn_);
    tabToggle_->Show(!globusOn_);
}

//-------------------------------------------------------------------------
// Settings
//-------------------------------------------------------------------------

void MainFrame::applyPrefs(bool reconnect)
{
    link_.setCallsign(prefs_.callsign);
    link_.setPlainKiss(prefs_.plainFrameBytes, prefs_.plainFrameSeconds);
    applyVoicePrefs();
    broadcast::BroadcastChat::Settings s;
    s.callsign = prefs_.callsign;
    s.locator = prefs_.locator;
    s.acceptsSessions = acceptWanted_;
    s.software = software();
    s.answerRollCalls = prefs_.answerRollCalls;
    if (plugins_) s.apps = plugins_->runningApps();
    chat_.setSettings(s, loadNewestItem(protocol::normalCallsign(prefs_.callsign)));
    seals_.setChain(prefs_.callsign, loadSealChain(protocol::normalCallsign(prefs_.callsign)));
    savedSeal_ = seals_.chain().number;
    seals_.setSealText(prefs_.sealChat);
    GetMenuBar()->Check(ID_SEAL_CHAT, prefs_.sealChat);
    seals_.setSlowResendSeconds(prefs_.slowRepairMinutes * 60.0);
    seals_.setRepairFloor(prefs_.repairFloor);
    seals_.setRepairCapSeconds(prefs_.repairCap ? prefs_.repairCapMinutes * 60.0 : 0.0);
    session::SessionChat::Settings ss;
    ss.callsign = prefs_.callsign;
    ss.locator = prefs_.locator;
    ss.acceptsSessions = acceptWanted_;
    ss.software = software();
    if (plugins_) ss.apps = plugins_->runningApps();
    session_.setSettings(ss);
    if (plugins_) plugins_->setCallsign(protocol::normalCallsign(prefs_.callsign));
    stations_.setMyCallsign(prefs_.callsign);
    stations_.setHome(prefs_.locator);
    watch_.setMyCallsign(prefs_.callsign);
    applyFilePrefs();
    globus_->setHome(prefs_.locator);
    recent_->setHome(prefs_.locator);
    bar_->setCallsign(utf8(prefs_.callsign));
    SetTitle(prefs_.callsign.empty() ? wxString("Ragtime") : wxString::FromUTF8("Ragtime \xc2\xb7 ") + utf8(prefs_.callsign));

    if (reconnect)
    {
        if (prefs_.callsign.empty())
            host_->stop();
        else
            host_->start(prefs_.host, prefs_.kissPort, prefs_.commandPort);
    }
    showConnection();
    refreshStations();
    applySeat();
    applyControl();
}

void MainFrame::showSettings(SettingsDialog::Page page)
{
    std::vector<std::pair<std::string, std::string>> gears;
    for (const gearbox::Gear& gear : gearshift_.ladder())
        gears.push_back({gear.mode, gear.name.empty() ? gear.mode : gear.name + "  (" + gear.mode + ")"});
    // Test reports the rig Ragtime has open with the same settings, whose
    // port is taken.
    auto openRig = [this](const radio::RigSettings& rig) {
        bool same = prefs_.rig.source == radio::RigSource::Hamlib && radio::sameRig(rig, prefs_.rig);
        return same ? rig_->describe() : std::string();
    };
    // The host's TX level is the host's: set there as the knob turns,
    // never kept here. Auto ALC holds still while the operator has it.
    auto setTxLevel = [this](double dB) {
        autoAlc_.operatorSet(dB, HostConnection::nowMs());
        sendTxLevel(dB, "set in Settings");
    };
    SettingsDialog dialog(this, prefs_, gears, openRig, page, link_.txPower(), setTxLevel,
                          [this]() { showPhones(); });
    std::string spotStatus = spots_->status(HostConnection::nowMs());
    // A plugin's locator for this run (docs/PLUGINS.md, "Where reports come from").
    if (plugins_ && !plugins_->reportLocator().empty())
    {
        const PluginHost::Plugin* by = plugins_->find(plugins_->reportLocatorBy());
        std::string name = by == nullptr || by->manifest.name.empty() ? plugins_->reportLocatorBy() : by->manifest.name;
        spotStatus += (spotStatus.empty() ? "" : "\n")
                      + subst(tr("Reports go from {0} for now, as {1} asked; Settings keeps yours."),
                              {plugins_->reportLocator(), name});
    }
    dialog.setSpotStatus(spotStatus);
    if (prefs_.gpsdPoll) dialog.setGpsdStatus(gpsdStatus_, gpsdProblem_.empty());
    // A position coming now would be lost under the dialog's locator.
    gpsdHeld_ = true;
    if (gpsd_) gpsd_->stop();
    std::optional<double> base = autoAlc_.base();
    autoAlc_.hold(true);
    bool ok = dialog.ShowModal() == wxID_OK;
    gpsdHeld_ = false;
    dialog.finishTxLevel(ok);
    // Cancel puts back the level, and the base Auto ALC had.
    if (!ok && base) autoAlc_.operatorSet(*base, HostConnection::nowMs());
    autoAlc_.hold(false);
    if (!ok) return;
    if (dialog.saveLanguage())
        wxMessageBox(_("Ragtime will use the language picked from its next start."), _("Language"),
                     wxOK | wxICON_INFORMATION, this);
    StationPrefs next = dialog.prefs();
    bool reconnect = next.callsign != prefs_.callsign || next.host != prefs_.host || next.kissPort != prefs_.kissPort
                     || next.commandPort != prefs_.commandPort || host_->state() == HostConnection::State::Off;
    if (next.gpsdPoll != prefs_.gpsdPoll || next.gpsdAddress != prefs_.gpsdAddress
        || next.gpsdMinutes != prefs_.gpsdMinutes)
    {
        gpsdDueMs_ = 0;
        gpsdStatus_.clear();
        gpsdProblem_.clear();
    }
    prefs_ = next;
    saveStationPrefs(prefs_);
    applyPrefs(reconnect);
    if (ear_) ear_->setHost(prefs_.host, prefs_.commandPort);
    // A rig already open the same way stays open.
    applyRadioPrefs();
    applySpotting();
}

//-------------------------------------------------------------------------
// The host
//-------------------------------------------------------------------------

void MainFrame::onHostEvents(const std::vector<Event>& events)
{
    uint64_t now = HostConnection::nowMs();
    // Our partner's bursts never ring a bell.
    watch_.setPartner(session_.active() ? session_.peer() : std::string());
    for (const Event& e : events)
    {
        session_.onEvent(e, now);
        switch (e.type)
        {
            case Event::Type::Ptt:
                bar_->tx->setOn(e.on);
                rig_->hostPtt(e.on);
                if (ear_) ear_->setTransmitting(e.on);
                showTuner();
                break;
            case Event::Type::ModeUsed:
                // An ACK burst's mode is no gear of ours.
                if (!link::isAckMode(e.text)) modeUsed_ = e.text;
                break;
            case Event::Type::HeardFrom:
                heardBurst(e.text, e.snr, now);
                break;
            case Event::Type::Newer:
                // Unreadable, but the station is there and its path real.
                if (!e.text.empty()) heardBurst(e.text, e.snr, now);
                break;
            case Event::Type::SessionSnr:
                stations_.heard(e.peer, now, e.snr);
                logPath(e.peer, e.snr, true, now);
                updatePathSnr(now);
                break;
            case Event::Type::Missed:
            {
                // Any group's burst, maybe not D2G's: only a hint.
                note_ = e.snr ? subst(tr("Heard a {0} burst at {1} that didn't decode; it may not be D2G's"),
                                      {gearshift_.shortName(e.text), gearbox::formatDb(*e.snr)})
                              : subst(tr("Heard a {0} burst that didn't decode; it may not be D2G's"),
                                      {gearshift_.shortName(e.text)});
                break;
            }
            case Event::Type::ModesChanged:
            {
                std::vector<gearbox::HostMode> modes;
                // A modem without extensions has one mode, its own: no gears.
                for (const link::ModeInfo& m : link_.plainKiss() ? std::vector<link::ModeInfo>() : link_.modes())
                {
                    gearbox::HostMode h;
                    h.name = m.name;
                    h.widthHz = m.bandwidthHz;
                    h.bitsPerSecond = gearbox::payloadBitsPerSecond(m.bytesPerCodeword, m.maxCodewords,
                                                                    m.secondsAtOne, m.secondsAtMax);
                    for (const auto& [channel, dB] : m.thresholds)
                    {
                        if (std::optional<gearbox::Path> path = gearbox::pathFromKey(channel))
                            h.threshold[static_cast<int>(*path)] = dB;
                    }
                    modes.push_back(h);
                }
                gearshift_.setHostModes(std::move(modes));
                showGear();
                break;
            }
            case Event::Type::GroupLost:
                note_ = subst(trn("Heard {0} burst on D2G that didn't decode",
                                  "Heard {0} bursts on D2G that didn't decode", e.count),
                              {std::to_string(e.count)});
                break;
            case Event::Type::Refused:
                note_ = subst(tr("data2g-host refused \"{0}\""), {e.text});
                break;
            case Event::Type::PlainKiss:
                note_ = tr("This modem has no D2G groups (it refused BCAST OPEN): broadcasting KISS without extensions on its port 0");
                showGear();
                break;
            case Event::Type::TxPower:
                autoAlc_.hostLevel(e.value, now);
                showMeters();
                break;
            case Event::Type::Burst:
            {
                const bool settled = e.burstState == link::HostLink::BurstState::Sent
                                     || e.burstState == link::HostLink::BurstState::NotSent;
                // A burst carrying plugins' App records, settled.
                if (plugins_ && settled)
                    plugins_->burstSettled(e.id, e.burstState == link::HostLink::BurstState::Sent, now);
                // Our QSY gone: the rig tunes now.
                if (settled && qsy_ && e.id == qsy_->burst)
                    finishQsy(e.burstState == link::HostLink::BurstState::Sent ? std::string()
                                                                               : tr("the QSY didn't go"));
                // Our QRT gone: Ragtime closes now.
                if (settled && qrtBurst_ != 0 && e.id == qrtBurst_)
                {
                    qrtDone_ = true;
                    CallAfter([this]() { Close(); });
                }
                break;
            }
            default:
                break;
        }
        seals_.onEvent(e, now);
        // After the seals, which leave a Hand event alone while a plugin's
        // Hand waits.
        if (plugins_) plugins_->onHandEvent(e, now);
        broadcastFiles_.onEvent(e, now);
        for (const protocol::Record& r : chat_.onEvent(e, now))
        {
            // A burst whose header was lost (its frames found under D2G's
            // key) has a HEARD line with no call; its SNR comes on the Hand
            // reference its frames carry instead.
            if (e.type == Event::Type::Heard && e.handRef) heardBurst(r.header.callsign, e.handRef->snr, now);
            stations_.onRecord(r, now);
            logLocator(r, now);
            watch_.onRecord(r, now);
            seals_.onRecord(r, now);
            broadcastFiles_.onRecord(r, now);
            if (addressedToUs(r)) logWorked(r.header.callsign, now);
            if (plugins_ && r.as<protocol::App>() != nullptr)
            {
                const broadcast::Station* s = stations_.find(r.header.callsign);
                plugins_->heard(plugin::Path::Broadcast, r, s != nullptr ? s->snrDb : std::nullopt,
                                locatorOf(r.header.callsign), now, false,
                                e.type == Event::Type::Heard ? e.handRef : std::nullopt);
            }
        }
        // Stations that checked in by Hand to our roll call.
        for (const broadcast::Message::Hand& h : chat_.takeHandCheckIns())
        {
            stations_.handCheckIn(h.call, h.locator, h.acceptsSessions, h.automatic, now);
            stations_.heard(h.call, now, h.snr);
            watch_.heard(h.call, now, h.snr);
            // A Hand gives only the square: a finer locator in it stays.
            if (locatorOf(h.call).compare(0, 4, h.locator) != 0) logStationLocator(h.call, h.locator, now);
            logPath(h.call, h.snr, false, now);
        }
        for (const std::string& line : chat_.takeHandNotes()) note_ = line;
        // Lines rebuilt from parity go where a line heard goes.
        for (std::vector<protocol::Record> rebuilt = seals_.takeRebuilt(); !rebuilt.empty();
             rebuilt = seals_.takeRebuilt())
        {
            for (const protocol::Record& r : rebuilt)
            {
                chat_.onRebuilt(r, now);
                stations_.onRecord(r, now);
                logLocator(r, now);
                seals_.onRecord(r, now);
                broadcastFiles_.onRecord(r, now);
                if (addressedToUs(r)) logWorked(r.header.callsign, now);
                // A plugin's sealed record, mended.
                if (plugins_ && r.as<protocol::App>() != nullptr)
                    plugins_->heard(plugin::Path::Broadcast, r, std::nullopt, locatorOf(r.header.callsign), now,
                                    true);
            }
        }
    }
    // File pacing follows the mode the session is in.
    fileTraffic_.setMode(broadcast::findMode(link_.modes(), session_.mode()));
    fileTraffic_.setCuts(link_.data2g());
    onBroadcastFiles();
    onSessionEvents();
    pumpPluginSession(now);
    onFileEvents();
    ringBells();
    showConnection();
    showStatus();
    refreshMessages();
    refreshSession();
    refreshStations();
}

void MainFrame::noteLateClock()
{
    // The clock ticks each second. One that comes much later means the
    // window didn't run in between: nothing was read from data2g-host or
    // rigctld, nothing drawn, no click answered. A report then says so,
    // and what voice was doing (Jeff, 2026-11-03: the window froze after a
    // clip played).
    const int64_t steady = (int64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now().time_since_epoch())
                               .count();
    const int64_t late = lastClockMs_ == 0 ? 0 : steady - lastClockMs_ - CLOCK_MS;
    lastClockMs_ = steady;
    if (late < LATE_CLOCK_MS) return;
    std::string line = "the window didn't run for " + wxString::Format("%.1f", (late + CLOCK_MS) / 1000.0).ToStdString()
                       + " s (busy, or the computer asleep)";
    if (!voiceQueue_.playing().empty()) line += "; voice " + voiceQueue_.playing() + " playing";
    if (voiceDeck_ != nullptr) line += "; the microphone deck open";
    host_->recorder().note(line, HostConnection::nowMs());
}

void MainFrame::noteVoice(const std::string& what)
{
    host_->recorder().note("voice: " + what, HostConnection::nowMs());
}

void MainFrame::onClock()
{
    noteLateClock();
    uint64_t now = HostConnection::nowMs();
    if (int signal = quitSignal())
    {
        // Asked to quit by a signal: a dialog open is cancelled first (a
        // TX level turned in Settings goes back), then the window closes as
        // the close box would, so the TX level, the rig and the logs are
        // seen to.
        for (wxWindow* w : wxTopLevelWindows)
        {
            auto* dialog = dynamic_cast<wxDialog*>(w);
            if (dialog && dialog->IsModal())
            {
                dialog->EndModal(wxID_CANCEL);
                return;
            }
        }
        host_->recorder().note("Ragtime asked to quit by signal " + std::to_string(signal), now);
        clock_.Stop();
        Close(true);
        return;
    }
    // Waited long enough for our QRT, or our QSY.
    if (qrtBurst_ != 0 && !qrtDone_ && now >= qrtUntilMs_)
    {
        host_->recorder().note("QRT not gone in time: closing anyway", now);
        qrtDone_ = true;
        CallAfter([this]() { Close(); });
    }
    if (qsy_ && now >= qsy_->untilMs) finishQsy(tr("the QSY hadn't gone after a minute"));
    // Never keyed with no host to say PTT OFF.
    if (host_->state() != HostConnection::State::Connected) rig_->hostLost();
    // The hot frequencies' file, read again when the operator has edited it.
    dialMenu_->poll();
    applySendGuard();
    showTuner();
    if (now > trimmedMs_ + 60 * 60 * 1000)
    {
        pathLog_.trim(now);
        trimmedMs_ = now;
    }
    pollGpsd(now);
    spots_->setBench(link_.bench());
    if (std::optional<uint64_t> hz = rig_->dialHz()) spots_->dial(*hz, now);
    spots_->tick(now);
    takeFeedSpots();
    updatePathSnr(now);
    seals_.setMode(broadcastMode());
    seals_.setLadder(gearshift_.ladder());
    seals_.tick(now);
    broadcastFiles_.tick(now);
    onBroadcastFiles();
    session_.tick(now);
    chat_.tick(now);
    fileTraffic_.setMode(broadcast::findMode(link_.modes(), session_.mode()));
    fileTraffic_.setCuts(link_.data2g());
    fileTraffic_.tick(now);
    onSessionEvents();
    pumpPluginSession(now);
    onFileEvents();
    host_->flush();
    refreshFiles();
    saveFilesLog(false);
    refreshSession();
    // A ping gone unanswered.
    refreshMessages();
    showConnection();
    showStatus();
    stationList_->refresh(HostConnection::nowMs());
    refreshRecent();
    if (!pickedCall().empty()) stationPicked(pickedCall());
}

void MainFrame::showConnection()
{
    wxString state = utf8(host_ ? host_->describe() : std::string(tr("Not connected")));
    wxString tip;
    if (prefs_.callsign.empty())
    {
        state = _("Waiting for your callsign");
    }
    else if (host_ && host_->state() == HostConnection::State::Connected && link_.plainKiss())
    {
        state = _("Connected, KISS without extensions");
        tip = wxString::Format(
            _("The modem on these ports answered BCAST OPEN with WRONG: it isn't data2g-host and has no D2G "
            "groups. Ragtime broadcasts KISS without extensions on its port 0 instead, in frames of %d bytes, %.1f s each "
            "(Settings > Station): only Ragtimes on the same kind of modem hear them. No Hands (roll calls), "
            "gearshift or SNRs here. A frame bigger than the modem's is cut short there and lost."),
            prefs_.plainFrameBytes, prefs_.plainFrameSeconds);
    }
    else if (host_ && host_->state() == HostConnection::State::Connected && !link_.groupOpen())
    {
        state = _("Connected, opening D2G");
    }
    if (tip.empty() && host_ && !host_->lastError().empty()) tip = utf8(host_->lastError());
    if (tip.empty()) tip = _("Ragtime talks to a data2g-host you run; it never starts one. Settings > Station");
    hostTip_ = tip;
    bar_->setPlainKiss(link_.plainKiss());
    const wxString where = utf8(prefs_.host + ":" + std::to_string(prefs_.commandPort));
    wxString text = (link_.plainKiss() ? wxString::Format(_("Modem %s"), where) : "data2g-host " + where)
                    + utf8(DOT) + state;
    if (text == hostText_) return;
    hostText_ = text;
    SetStatusText(text, FIELD_HOST);
    sizeStatusFields();
}

void MainFrame::sizeStatusFields()
{
    // The transfers line takes what the other fields leave, and the host's
    // field is as wide as its text. The theme button's field comes last:
    // on GTK the size grip, shown unless the window is maximized, sits to
    // its right, and wx cuts the last field's text short to clear it, so
    // the host's text keeps clear of the last field.
    wxStatusBar* bar = GetStatusBar();
    if (bar == nullptr) return;
    wxString shown = hostText_.empty() ? utf8(std::string("data2g-host 127.0.0.1:8300") + DOT + tr("Not connected"))
                                       : hostText_;
    int host = bar->GetTextExtent(shown).x + 2 * bar->GetBorderX() + FromDIP(12);
    if (themeButton_ == nullptr && !IsMaximized()) host += bar->GetClientSize().y;
    const int theme = themeButton_ != nullptr ? bar->GetClientSize().y + 2 * bar->GetBorderX() : 0;
    const int widths[5] = {FromDIP(270), FromDIP(260), -1, host, theme};
    bar->SetStatusWidths(STATUS_FIELDS, widths);

    wxRect field;
    if (themeButton_ != nullptr && bar->GetFieldRect(FIELD_THEME, field))
    {
        // Not while the bar is still too small to hold it: GTK complains.
        const int side = std::min(field.width, field.height);
        if (side >= FromDIP(12))
            themeButton_->SetSize(field.x + (field.width - side) / 2, field.y + (field.height - side) / 2, side,
                                  side);
    }
}

void MainFrame::showThemeButton()
{
    if (themeButton_ == nullptr) return;
    const bool dark = themeIsDark();
    themeButton_->SetBitmap(themeIcon(dark, wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT)));
    themeButton_->SetToolTip(dark ? _("Light mode") : _("Dark mode"));
}

void MainFrame::showStatus()
{
    // Channel clear or busy, or what of ours is going out, and on hover
    // all of it.
    wxString channel = utf8(link::channelLine(link_));
    if (GetStatusBar()->GetStatusText(FIELD_CHANNEL) != channel) SetStatusText(channel, FIELD_CHANNEL);
    channelTip_ = utf8(link::channelTip(link_));
    std::string mode = !modeUsed_.empty() ? modeUsed_ : link_.groupMode();
    SetStatusText(mode.empty() ? wxString(_("Mode: the host's")) : wxString::Format(_("Mode %s"), utf8(gearshift_.shortName(mode))),
                  FIELD_MODE);
    // With a seal of ours waiting, how long until it goes (Jeff,
    // 2026-10-25).
    std::string transfers = transfersLine();
    // A reaction to our line shows over it for a while.
    if (!reactionNote_.empty() && HostConnection::nowMs() < reactionNoteUntilMs_) transfers = reactionNote_;
    if (std::optional<uint64_t> seal = seals_.nextSealMs())
    {
        uint64_t now = HostConnection::nowMs();
        uint64_t left = *seal > now ? (*seal - now + 999) / 1000 : 0;
        char clock[32];
        std::snprintf(clock, sizeof clock, "%u:%02u", (unsigned)(left / 60), (unsigned)(left % 60));
        if (left == 0)
            transfers += DOT + std::string(tr("Seal due"));
        else if (seals_.sealRiding(now))
            transfers += DOT + subst(tr("Seal rides with our next burst, or goes alone in {0}"), {clock});
        else
            transfers += DOT + subst(tr("Next seal in {0}"), {clock});
    }
    wxString transfersText = utf8(transfers);
    if (GetStatusBar()->GetStatusText(FIELD_TRANSFERS) != transfersText) SetStatusText(transfersText, FIELD_TRANSFERS);
}

void MainFrame::refreshMessages()
{
    for (const broadcast::BroadcastChat::ReactionNote& n : chat_.takeReactionNotes())
    {
        const broadcast::Message* m = chat_.find(n.message);
        noteReaction(n.from, n.code, m != nullptr ? m->text : std::string());
        if (!(tabs_->GetSelection() == TAB_BROADCAST && IsActive())) reactionsUnread_++;
    }
    notifyBroadcast();
    broadcast_->refresh();
    broadcast_->refreshEdit();
    updateTabLabels();
}

std::string MainFrame::editInfo(uint64_t id) const
{
    // What the fix costs, never discounted: a burst of its own in the
    // gear, unless the line is still queued (its text swapped for free).
    const broadcast::Message* m = chat_.find(id);
    if (m == nullptr) return std::string();
    if (m->state == broadcast::Message::State::Queued && !m->aired) return tr("it hasn't gone yet, so the fix is free");
    std::string mode = broadcastMode();
    if (mode.empty()) mode = modeUsed_;
    link::ModeInfo info = broadcast::findMode(link_.modes(), mode, link_.groupMode());
    double seconds = info.valid() ? broadcast::oneCodewordSeconds(info) : broadcast::UNKNOWN_BURST_SECONDS;
    std::string name = info.valid() ? (gearshift_.shortName(info.name)) : std::string();
    const std::string secs = std::to_string((int)std::lround(seconds));
    std::string out = name.empty() ? subst(tr("one more burst, about {0} s"), {secs})
                                   : subst(tr("one more burst, about {0} s in {1}"), {secs, name});
    std::optional<uint64_t> until = seals_.draftUntilMs(m->seq, m->time);
    uint64_t now = HostConnection::nowMs();
    if (until && *until > now)
    {
        uint64_t left = (*until - now + 999) / 1000;
        char buf[32];
        std::snprintf(buf, sizeof buf, "%u:%02u", (unsigned)(left / 60), (unsigned)(left % 60));
        out += subst(tr("; open {0} more"), {buf});
    }
    return out;
}

void MainFrame::notifyBroadcast()
{
    const std::string& me = chat_.settings().callsign;
    size_t heard = 0;
    const broadcast::Message* newest = nullptr;
    uint64_t top = notifiedMessage_;
    for (const broadcast::Message& m : chat_.messages())
    {
        top = std::max(top, m.id);
        if (m.id <= notifiedMessage_ || m.ours || m.past || m.kind != broadcast::Message::Kind::Text) continue;
        // A line addressed to us always counts; the rest by the setting.
        bool toMe = !me.empty() && m.to == me;
        if (!toMe && !prefs_.notifyBroadcast) continue;
        heard++;
        newest = &m;
    }
    notifiedMessage_ = top;
    if (newest == nullptr || IsActive()) return;
    bool toMe = !me.empty() && newest->to == me;
    notifyHeard(heard, newest->from, newest->text, toMe && heard == 1 ? " to you on D2G" : " on D2G");
}

void MainFrame::notifyHeard(size_t count, const std::string& from, const std::string& text, const std::string& where)
{
    // where: "" in the session, " on D2G" or " to you on D2G".
    const std::string n = std::to_string(count);
    std::string title;
    if (where.empty())
        title = count == 1 ? from : subst(trn("{0} message from {1}", "{0} messages from {1}", count), {n, from});
    else if (count == 1)
        title = subst(where == " on D2G" ? tr("{0} on D2G") : tr("{0} to you on D2G"), {from});
    else
        title = subst(trn("{0} message on D2G", "{0} messages on D2G", count), {n});
    std::string body = count == 1 || where.empty() ? text : from + colon() + text;
    wxNotificationMessage notice(utf8(title), utf8(body), this);
    notice.Show();
    RequestUserAttention(wxUSER_ATTENTION_INFO);
}

void MainFrame::refreshStations()
{
    if (stations_.version() == stationsVersion_) return;
    stationsVersion_ = stations_.version();
    uint64_t now = HostConnection::nowMs();
    stationList_->refresh(now);
    std::vector<GlobusView::Dot> dots;
    for (const broadcast::Station& s : stations_.stations())
    {
        if (!s.locator.empty()) dots.push_back({s.call, s.locator, true});
    }
    globus_->setStations(dots);
    stationPicked(pickedCall());
}

void MainFrame::stationPicked(const std::string& call)
{
    if (call.empty())
    {
        globus_->setStation("", "");
        globus_->setPathStrip(nullptr, 0);
        stripShownMs_ = 0;
        return;
    }
    uint64_t now = HostConnection::nowMs();
    const radio::PathStrip& strip = stripFor(call, now);
    // A station from Recent work may not have been heard this run: its
    // strip, when it was last heard, and the square the path log last has
    // for it, dim.
    const broadcast::Station* s = stations_.find(call);
    std::string details;
    if (s != nullptr)
    {
        details = stations_.status(*s, now).word + " \xc2\xb7 " + subst(tr("heard {0}"), {broadcast::heardAgo(s->lastHeardMs, now)});
        if (!s->software.empty()) details += "\n" + s->software;
    }
    else
    {
        details = strip.lastMs != 0
                      ? subst(tr("Not heard this run \xc2\xb7 last heard {0}"), {broadcast::heardAgo(strip.lastMs, now)})
                      : subst(trn("Not heard in the last {0} day", "Not heard in the last {0} days", strip.days),
                              {std::to_string(strip.days)});
    }
    // The band it is heard on most, in words, over its strip.
    const radio::BandRow* most = nullptr;
    for (const radio::BandRow& row : strip.bands)
    {
        if (most == nullptr || row.bursts > most->bursts) most = &row;
    }
    if (most != nullptr && !most->band.empty())
    {
        details += "\n" + subst(trn("Heard most on {0}: {1} day", "Heard most on {0}: {1} days", most->days),
                                 {most->band, std::to_string(most->days)});
        if (most->medianDb) details += subst(tr(", median {0}"), {gearbox::formatDb(*most->medianDb)});
    }
    // Picked in Recent work, the station's square blinks yellow.
    bool fromRecent = stationList_->selected().empty() && recent_->selected() == call;
    std::string locator = s != nullptr ? s->locator : std::string();
    bool current = !locator.empty();
    if (locator.empty()) locator = pathLog_.lastLocator(call);
    globus_->setStation(call, locator, current || locator.empty(), details, fromRecent);
    // Drawn again only when stripFor made it anew (a new line, another
    // station, the minute), not on every tick of the clock.
    if (stripMs_ != stripShownMs_)
    {
        globus_->setPathStrip(&strip, now);
        stripShownMs_ = stripMs_;
    }
}

std::string MainFrame::pickedCall() const
{
    std::string call = stationList_->selected();
    return call.empty() ? recent_->selected() : call;
}

void MainFrame::refreshRecent(bool force)
{
    uint64_t now = HostConnection::nowMs();
    std::string band;
    if (std::optional<uint64_t> hz = rig_ ? rig_->dialHz() : std::nullopt) band = radio::bandOf(*hz);
    bool fresh = pathLog_.version() != recentVersion_ && now >= recentMs_ + 5000;
    if (force || fresh || band != recentBand_ || now >= recentMs_ + 30 * 1000)
    {
        recent_->setWork(radio::recentWork(pathLog_.entries(), now, radio::PathLog::KEEP_DAYS, band, recentOrder_),
                         now);
        recentVersion_ = pathLog_.version();
        recentMs_ = now;
        recentBand_ = band;
    }
    else
    {
        // The bells may have changed.
        recent_->redraw();
    }
}

const radio::PathStrip& MainFrame::stripFor(const std::string& call, uint64_t nowMs)
{
    // Drawn again on a new line, another station, or once a minute for the
    // hour mark.
    if (call != strip_.call || pathLog_.version() != stripVersion_ || nowMs > stripMs_ + 60 * 1000)
    {
        uint64_t days = radio::PathLog::KEEP_DAYS;
        uint64_t since = nowMs > days * radio::PathLog::DAY_MS ? nowMs - days * radio::PathLog::DAY_MS : 0;
        strip_ = radio::pathStrip(pathLog_.of(call, since), call, nowMs, days);
        stripVersion_ = pathLog_.version();
        stripMs_ = nowMs;
    }
    return strip_;
}

void MainFrame::stationMenu(const std::string& call, const std::string& from)
{
    wxMenu menu;
    fillStationMenu(menu, call, from);
    PopupMenu(&menu);
}

void MainFrame::fillStationMenu(wxMenu& menu, const std::string& call, const std::string& from)
{
    if (session_.active() && session_.peer() == call)
    {
        menu.Append(ID_STATION_LEAVE, session_.phase() == session::SessionChat::Phase::Calling
                                          ? wxString::Format(_("Stop calling %s"), utf8(call))
                                          : wxString::Format(_("Leave the session with %s"), utf8(call)));
        menu.Enable(ID_STATION_LEAVE, session_.phase() != session::SessionChat::Phase::Leaving);
    }
    else
    {
        menu.Append(ID_STATION_CALL, wxString::Format(_("Call %s"), utf8(call)) + "\tCtrl+K");
        menu.Enable(ID_STATION_CALL, canCall() || session_.active());
    }
    menu.Append(ID_STATION_MESSAGE, wxString::Format(_("Message @%s"), utf8(call)) + "\tCtrl+M");
    // Ping: its S/N for us, and ours for it (Jeff, 2026-10-25). Greyed,
    // with the reason, when it can't go or wouldn't be answered.
    std::string noPing = whyNoPing(call);
    menu.Append(ID_STATION_PING, wxString::Format(_("Ping %s"), utf8(call)) + (noPing.empty() ? wxString() : " (" + utf8(noPing) + ")"),
                _("Asks it how well it hears us; it answers by itself, in this gear"));
    menu.Enable(ID_STATION_PING, noPing.empty());
    menu.Append(ID_STATION_SEND_FILE, wxString::Format(_("Send a file to %s..."), utf8(call)));
    menu.Enable(ID_STATION_SEND_FILE, canCall() || (session_.phase() == session::SessionChat::Phase::Connected));
    menu.Append(ID_STATION_COPY, _("Copy callsign"));
    menu.AppendSeparator();
    // The bells: a lasting one, and Tell me when free on a busy station.
    menu.AppendCheckItem(ID_STATION_WATCH, wxString::Format(_("Watch %s"), utf8(call)),
                         _("A notification when it is heard on D2G or sends QRV"));
    menu.Check(ID_STATION_WATCH, watch_.watching(call));
    if (watch_.waitingFree(call))
    {
        menu.AppendCheckItem(ID_STATION_WHEN_FREE, wxString::Format(_("Tell me when %s is free"), utf8(call)));
        menu.Check(ID_STATION_WHEN_FREE, true);
    }
    else if (const broadcast::Station* s = stations_.find(call))
    {
        if (busyWord(stations_.status(*s, HostConnection::nowMs()).word))
        {
            if (!(session_.active() && session_.peer() == call))
                menu.AppendCheckItem(ID_STATION_WHEN_FREE, wxString::Format(_("Tell me when %s is free"), utf8(call)));
        }
    }
    menu.Append(ID_STATION_PATHS, wxString::Format(_("Paths heard from %s..."), utf8(call)));
    appendPluginMenus(menu, call, from);
    menu.Bind(wxEVT_MENU, [this, call](wxCommandEvent& e) {
        if (e.GetId() == ID_STATION_WATCH)
        {
            if (e.IsChecked())
                watch_.watch(call);
            else
                watch_.unwatch(call);
            saveWatchList(watch_.calls());
            stationList_->refresh(HostConnection::nowMs());
        }
        if (e.GetId() == ID_STATION_WHEN_FREE)
        {
            if (e.IsChecked())
                watch_.tellWhenFree(call);
            else
                watch_.cancelWhenFree(call);
            stationList_->refresh(HostConnection::nowMs());
        }
        if (e.GetId() == ID_STATION_PATHS) CallAfter([this, call]() { showPaths(call); });
        if (e.GetId() == ID_STATION_CALL) callStation(call);
        if (e.GetId() == ID_STATION_PING) pingStation(call);
        if (e.GetId() == ID_STATION_SEND_FILE) CallAfter([this, call]() { sendFilePrompt(call); });
        if (e.GetId() == ID_STATION_LEAVE) leaveSession();
        if (e.GetId() == ID_STATION_MESSAGE)
        {
            tabs_->SetSelection(TAB_BROADCAST);
            broadcast_->address(call);
        }
        else if (e.GetId() == ID_STATION_COPY && wxTheClipboard->Open())
        {
            wxTheClipboard->SetData(new wxTextDataObject(utf8(call)));
            wxTheClipboard->Close();
        }
    });
}

void MainFrame::refreshGlobusLayers()
{
    if (!plugins_) return;
    std::vector<GlobusView::PluginLayer> shown;
    for (const PluginHost::GlobusLayerOf& l : plugins_->globusLayers())
    {
        if (layerShown(l.plugin, l.layer->id, l.layer->visible)) shown.push_back({l.plugin, *l.layer});
    }
    globus_->view()->setPluginLayers(std::move(shown));
}

bool MainFrame::layerShown(const std::string& plugin, const std::string& layer, bool visible)
{
    auto choices = layerChoices_.find(plugin);
    if (choices == layerChoices_.end()) choices = layerChoices_.emplace(plugin, pluginLayerChoices(plugin)).first;
    auto choice = choices->second.find(layer);
    // The operator's tick wins over the plugin's wish.
    return choice != choices->second.end() ? choice->second : visible;
}

void MainFrame::globusMenu(const plugin::GlobusSpot& spot, const PluginHost::GlobusMarks& marks)
{
    wxMenu menu;
    // The square under the pointer, and how far it is from here.
    std::string header = spot.locator;
    globus::LatLon home;
    if (globus::locatorCentre(prefs_.locator, home))
    {
        long km = std::lround(globus::distanceKm(home, globus::LatLon{spot.lat, spot.lon}));
        header += " \xc2\xb7 " + globus::withThousands(km) + " km";
    }
    menu.Append(ID_GLOBUS_HEADER, utf8(header));
    menu.Enable(ID_GLOBUS_HEADER, false);
    menu.AppendSeparator();
    menu.Append(ID_GLOBUS_COPY, _("Copy locator"));
    menu.Append(ID_GLOBUS_CENTRE, _("Centre here"));
    // A station's dot here: its callsign menu, as in the station list.
    if (!spot.station.empty())
    {
        auto* station = new wxMenu;
        fillStationMenu(*station, spot.station, "globus");
        menu.AppendSubMenu(station, utf8(spot.station));
    }
    // Layers: every plugin layer, with its plugin's name and a tick.
    auto layers = std::make_shared<std::vector<std::pair<std::string, std::string>>>();   // plugin, layer
    if (plugins_)
    {
        std::vector<PluginHost::GlobusLayerOf> all = plugins_->globusLayers();
        if (!all.empty())
        {
            auto* list = new wxMenu;
            for (const PluginHost::GlobusLayerOf& l : all)
            {
                int id = ID_GLOBUS_LAYER + (int)layers->size();
                if (id >= ID_GLOBUS_MENU) break;
                list->AppendCheckItem(id, utf8(l.name + ": " + l.layer->title));
                list->Check(id, layerShown(l.plugin, l.layer->id, l.layer->visible));
                layers->push_back({l.plugin, l.layer->id});
            }
            menu.AppendSubMenu(list, _("Layers"));
        }
    }
    std::string locator = spot.locator;
    globus::LatLon here{spot.lat, spot.lon};
    menu.Bind(wxEVT_MENU, [this, locator, here, layers](wxCommandEvent& e) {
        if (e.GetId() >= ID_GLOBUS_LAYER && e.GetId() < ID_GLOBUS_LAYER + (int)layers->size())
        {
            const auto& which = (*layers)[(size_t)(e.GetId() - ID_GLOBUS_LAYER)];
            auto& choices = layerChoices_[which.first];
            if (choices.empty()) choices = pluginLayerChoices(which.first);
            choices[which.second] = e.IsChecked();
            setPluginLayerChoices(which.first, choices);
            refreshGlobusLayers();
        }
        else if (e.GetId() == ID_GLOBUS_COPY && wxTheClipboard->Open())
        {
            wxTheClipboard->SetData(new wxTextDataObject(utf8(locator)));
            wxTheClipboard->Close();
        }
        else if (e.GetId() == ID_GLOBUS_CENTRE)
        {
            globus_->view()->centreOn(here);
        }
    });

    // Each plugin's items for the globe.
    std::vector<PluginHost::GlobusSubmenu> subs = plugins_ ? plugins_->globusSubmenus() : std::vector<PluginHost::GlobusSubmenu>();
    if (!subs.empty()) menu.AppendSeparator();
    bool connected = session_.phase() == session::SessionChat::Phase::Connected;
    bool hostUp = host_ && host_->state() == HostConnection::State::Connected && link_.groupOpen();
    int nextId = ID_GLOBUS_MENU;
    for (const PluginHost::GlobusSubmenu& sub : subs)
    {
        bool partnerHas = false;
        if (connected && !spot.station.empty() && session_.peer() == spot.station && session_.greeted())
        {
            const PluginHost::Plugin* p = nullptr;
            for (const auto& pp : plugins_->plugins())
                if (pp->manifest.id == sub.plugin) p = pp.get();
            const auto& theirs = session_.theirHello().apps;
            partnerHas = p != nullptr && std::find(theirs.begin(), theirs.end(), p->manifest.app) != theirs.end();
        }
        auto usable = [&](const plugin::MenuItem& item) {
            switch (item.needs)
            {
                case plugin::MenuItem::Needs::Broadcast:
                    return hostUp && !prefs_.callsign.empty();
                case plugin::MenuItem::Needs::Session:
                    return partnerHas;
                case plugin::MenuItem::Needs::Station:
                    return !spot.station.empty();
                default:
                    return true;
            }
        };
        auto* m = new wxMenu;
        auto actions = std::make_shared<std::map<int, std::string>>();
        auto add = [&](wxMenu& into, const plugin::MenuItem& item, auto& self) -> void {
            if (nextId > ID_GLOBUS_MENU_LAST) return;
            if (!item.items.empty())
            {
                auto* inner = new wxMenu;
                for (const plugin::MenuItem& i : item.items) self(*inner, i, self);
                into.AppendSubMenu(inner, utf8(item.label));
                return;
            }
            int id = nextId++;
            (*actions)[id] = item.id;
            if (item.check)
            {
                into.AppendCheckItem(id, utf8(item.label));
                into.Check(id, *item.check);
            }
            else
            {
                into.Append(id, utf8(item.label));
            }
            into.Enable(id, !sub.greyed && usable(item));
        };
        for (const plugin::MenuItem& item : sub.items) add(*m, item, add);
        std::string plugin = sub.plugin;
        m->Bind(wxEVT_MENU, [this, actions, plugin, spot, marks](wxCommandEvent& e) {
            auto it = actions->find(e.GetId());
            if (it != actions->end() && plugins_) plugins_->globusInvoke(plugin, it->second, spot, marks);
        });
        menu.AppendSubMenu(m, sub.greyed ? wxString::Format(_("%s (not answering)"), utf8(sub.name)) : utf8(sub.name));
    }
    PopupMenu(&menu);
}

void MainFrame::updateTabLabels()
{
    // Messages heard while the Broadcast tab is out of sight count as unread.
    bool looking = tabs_->GetSelection() == TAB_BROADCAST && IsActive();
    size_t unread = 0;
    uint64_t newest = seenMessage_;
    for (const broadcast::Message& m : chat_.messages())
    {
        newest = std::max(newest, m.id);
        // A station's ping to us is answered by itself: not a message.
        if (!m.ours && !m.past && m.kind != broadcast::Message::Kind::Ping && m.id > seenMessage_) unread++;
    }
    if (looking)
    {
        seenMessage_ = newest;
        reactionsUnread_ = 0;
    }
    unread += reactionsUnread_;
    if (looking) unread = 0;
    if (unread != unread_ || tabs_->GetPageText(TAB_BROADCAST) == wxEmptyString)
    {
        unread_ = unread;
        tabs_->SetPageText(TAB_BROADCAST, unread_ == 0 ? _("Broadcast")
                                                       : wxString::Format(_("Broadcast (%zu)"), unread_));
        placeTabToggle();
    }

    // Session · W1AW, Session · calling W1AW, or greyed: Session · none,
    // and Session · W1AW (read only) while Recent work's pick is reviewed.
    if (tabs_->GetSelection() == TAB_SESSION && IsActive()) sessionUnread_ = 0;
    const std::string& reviewing = sessionPage_->reviewing();
    wxString session;
    if (!reviewing.empty())
        session = wxString::Format(wtr("Session \xc2\xb7 %s (read only)"), utf8(reviewing));
    else if (!session_.active())
        session = wtr("Session \xc2\xb7 none");
    else if (session_.phase() == session::SessionChat::Phase::Calling)
        session = wxString::Format(wtr("Session \xc2\xb7 calling %s"), utf8(session_.peer()));
    else
        session = wxString::Format(wtr("Session \xc2\xb7 %s"), utf8(session_.peer()));
    if (sessionUnread_ > 0) session += wxString::Format(" (%zu)", sessionUnread_);
    // Bold while it has lines not yet seen (Jeff, 2026-11-13). Greyed with no session up, as a lost
    // or ended one leaves it, and while reviewing (Jeff, 2026-11-25).
    const bool bold = sessionUnread_ > 0;
    const bool grey = !reviewing.empty() || !session_.active();
    bool changed = false;
    if (tabs_->GetPageText(TAB_SESSION) != session)
    {
        tabs_->SetPageText(TAB_SESSION, session);
        changed = true;
    }
    const int style = (bold ? 1 : 0) | (grey ? 2 : 0);
    if (style != sessionStyle_)
    {
        tabs_->setStyle(sessionPage_, bold, grey);
        sessionStyle_ = style;
        changed = true;
    }
    if (changed) placeTabToggle();
}

void MainFrame::reviewSession(const std::string& call)
{
    std::string them = protocol::normalCallsign(call);
    if (them.empty())
    {
        endReview();
        return;
    }
    // A session up keeps the tab: its partner's is already there.
    if (session_.active())
    {
        if (session_.peer() == them) tabs_->SetSelection(TAB_SESSION);
        return;
    }
    const int tabBefore = sessionPage_->reviewing().empty() ? tabs_->GetSelection() : tabBeforeReview_;
    // Never ragchewed with: nothing to show, and the tab left as it was.
    if (!sessionPage_->review(them, sessionLog_.history(them)))
    {
        endReview();
        return;
    }
    tabBeforeReview_ = tabBefore;
    tabs_->SetSelection(TAB_SESSION);
    updateTabLabels();
}

bool MainFrame::searchOpen() const
{
    return tabs_->GetPageCount() > TAB_SEARCH && tabs_->GetPage(TAB_SEARCH) == searchPage_;
}

std::vector<std::string> MainFrame::searchStations() const
{
    std::set<std::string> calls;
    for (const broadcast::Station& st : stations_.stations()) calls.insert(st.call);
    for (const search::Source& source : search::historySources(std::string(), sessionLog_.folder()))
        calls.insert(source.peer);
    return std::vector<std::string>(calls.begin(), calls.end());
}

void MainFrame::openSearch()
{
    // Words picked in a typing line are the first search.
    wxString words;
    if (auto* text = dynamic_cast<wxTextCtrl*>(FindFocus()))
    {
        wxString picked = text->GetStringSelection();
        picked.Trim(true).Trim(false);
        if (!picked.empty() && picked.length() <= 60 && !picked.Contains("\n")) words = picked;
    }
    if (!searchOpen())
    {
        tabBeforeSearch_ = tabs_->GetSelection();
        // GTK leaves a hidden page's tab off the strip.
        searchPage_->Show();
        // After Files, before any plugin's tabs.
        tabs_->InsertPage(TAB_SEARCH, searchPage_, _("Search"));
    }
    else if (tabs_->GetSelection() != TAB_SEARCH)
        tabBeforeSearch_ = tabs_->GetSelection();
    searchPage_->setStations(searchStations());
    tabs_->SetSelection(TAB_SEARCH);
    placeTabToggle();
    searchPage_->begin(words);
}

void MainFrame::backToSearch()
{
    if (!searchOpen())
    {
        openSearch();
        return;
    }
    tabs_->SetSelection(TAB_SEARCH);
}

void MainFrame::closeSearch()
{
    if (!searchOpen()) return;
    int back = tabBeforeSearch_;
    tabBeforeSearch_ = -1;
    tabs_->RemovePage(TAB_SEARCH);
    searchPage_->Hide();
    broadcast_->findStrip()->close();
    sessionPage_->findStrip()->close();
    if (back >= 0 && back < TAB_SEARCH) tabs_->SetSelection((size_t)back);
    placeTabToggle();
}

std::vector<size_t> MainFrame::hitsAlongside(const search::Hit& hit, size_t& at) const
{
    const std::vector<search::Hit>& hits = searchPage_->hits();
    std::vector<size_t> same;
    for (size_t i = 0; i < hits.size(); i++)
        if (search::samePlace(hits[i], hit)) same.push_back(i);
    std::stable_sort(same.begin(), same.end(), [&hits](size_t a, size_t b) { return hits[a].atMs < hits[b].atMs; });
    at = same.size();
    for (size_t k = 0; k < same.size(); k++)
    {
        const search::Hit& h = hits[same[k]];
        if (h.atMs == hit.atMs && h.seq == hit.seq && h.from == hit.from) at = k;
    }
    return same;
}

void MainFrame::stepHit(int step)
{
    size_t at = 0;
    std::vector<size_t> same = hitsAlongside(lastJump_, at);
    if (at >= same.size()) return;
    long next = (long)at + step;
    if (next < 0 || (size_t)next >= same.size()) return;
    searchPage_->pick(same[(size_t)next]);
    jumpToHit(searchPage_->hits()[same[(size_t)next]]);
}

void MainFrame::jumpToHit(const search::Hit& hit)
{
    lastJump_ = hit;
    size_t at = 0;
    std::vector<size_t> same = hitsAlongside(hit, at);
    wxString words = searchPage_->typed();
    words.Trim(true).Trim(false);
    // "“73”: 2 of 5 on Broadcast"
    auto label = [&](const wxString& format) {
        return wxString::Format(format, wxString::FromUTF8("\xe2\x80\x9c") + words + wxString::FromUTF8("\xe2\x80\x9d"),
                                at < same.size() ? at + 1 : 1, std::max<size_t>(same.size(), 1));
    };
    bool earlier = at < same.size() && at > 0;
    bool later = at + 1 < same.size();

    if (hit.place == search::Place::Broadcast)
    {
        // Paged in from the history if it is that far back.
        size_t row = chat_.loadThrough([&hit](const broadcast::Message& m) {
            return m.atMs == hit.atMs && m.from == hit.from && m.seq == hit.seq;
        });
        if (row == broadcast::BroadcastChat::NOT_FOUND)
        {
            searchPage_->setNote(_("That line isn't in the Broadcast log any more."));
            return;
        }
        searchPage_->setNote(wxString());
        sessionPage_->findStrip()->close();
        tabs_->SetSelection(TAB_BROADCAST);
        broadcast_->showLine(row);
        broadcast_->findStrip()->showHit(label(_("%s: %zu of %zu on Broadcast")), earlier, later);
        return;
    }

    std::string peer = protocol::normalCallsign(hit.peer);
    if (peer.empty()) peer = hit.peer;
    if (session_.active() && session_.peer() != peer)
    {
        searchPage_->setNote(wxString::Format(
            _("A ragchew with %s is up, so the Session tab is its until you Leave. The line shows below."),
            wxString::FromUTF8(session_.peer())));
        return;
    }
    if (!session_.active() && sessionPage_->reviewing() != peer) reviewSession(peer);
    auto match = [&hit](const session::Message& m) {
        return m.atMs == hit.atMs && m.from == hit.from && m.seq == hit.seq;
    };
    // The live session's history paged in, or the review's.
    if (session_.active()) session_.loadThrough(match);
    size_t index = sessionPage_->findThrough(match);
    if (index == SessionPage::NOT_SHOWN)
    {
        searchPage_->setNote(_("That line isn't in the ragchew's log any more."));
        return;
    }
    searchPage_->setNote(wxString());
    broadcast_->findStrip()->close();
    tabs_->SetSelection(TAB_SESSION);
    sessionPage_->showMessage(index);
    sessionPage_->findStrip()->showHit(label(_("%s: %zu of %zu in this ragchew")), earlier, later);
}

void MainFrame::endReview()
{
    if (sessionPage_->reviewing().empty()) return;
    sessionPage_->endReview();
    // Back to the tab the review took over, unless the operator moved on.
    if (tabs_->GetSelection() == TAB_SESSION && tabBeforeReview_ >= 0 && tabBeforeReview_ != TAB_SESSION
        && (size_t)tabBeforeReview_ < tabs_->GetPageCount())
        tabs_->SetSelection((size_t)tabBeforeReview_);
    tabBeforeReview_ = -1;
    updateTabLabels();
}

//-------------------------------------------------------------------------
// Sessions
//-------------------------------------------------------------------------

bool MainFrame::canCall() const
{
    return !prefs_.callsign.empty() && link_.commandConnected() && host_ && host_->dataUp() && !held_;
}

void MainFrame::callPrompt()
{
    std::string call = pickedCall();
    if (call.empty() || (session_.active() && call == session_.peer()))
    {
        wxTextEntryDialog ask(this, _("The callsign of the station to call:"), _("Call a station"));
        if (ask.ShowModal() != wxID_OK) return;
        call = std::string(ask.GetValue().Upper().utf8_str());
    }
    callStation(call);
}

void MainFrame::openSession(const std::string& call)
{
    std::string them = protocol::normalCallsign(call);
    if (them.empty() || them == protocol::normalCallsign(prefs_.callsign)) return;
    callStation(them, true);
}

bool MainFrame::knownStation(const std::string& call) const
{
    return stations_.find(call) != nullptr || !pathLog_.of(call, 0).empty();
}

void MainFrame::callStation(const std::string& call, bool askFirst)
{
    std::string them = protocol::normalCallsign(call);
    if (them.empty()) return;
    uint64_t now = HostConnection::nowMs();

    // One session at a time: data2g-host runs one ARQ link.
    if (session_.active())
    {
        if (session_.peer() == them)
        {
            tabs_->SetSelection(TAB_SESSION);
            return;
        }
        wxMessageDialog ask(this,
                            wxString::Format(_("You're in a session with %s. Leave it and call %s?"),
                                             utf8(session_.peer()), utf8(them)),
                            _("One session at a time"), wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION);
        ask.SetYesNoLabels(_("Leave and call"), _("Stay"));
        if (ask.ShowModal() != wxID_YES) return;
        pendingCall_ = them;
        leaveSession();
        return;
    }
    if (held_)
    {
        note_ = subst(tr("Can't call: receive only. {0}"), {heldWhy_});
        showStatus();
        return;
    }
    if (!canCall())
    {
        note_ = host_ && !host_->dataUp() && link_.commandConnected()
                    ? tr("Can't call: data2g-host's session data port isn't connected")
                    : tr("Can't call: data2g-host isn't connected");
        showStatus();
        return;
    }

    // A station that's busy, or doesn't take sessions, is asked about first.
    if (const broadcast::Station* s = stations_.find(them))
    {
        broadcast::StatusView view = stations_.status(*s, now);
        std::string why;
        if (busyWord(view.word))
            why = subst(view.word.compare(0, 3, "QSO") == 0 ? tr("{0} is in a {1}: {2}.") : tr("{0} is {1}: {2}."),
                        {them, view.word, lowerFirst(view.how)});
        else if (view.word == tr("No sessions"))
            why = view.how + ".";
        if (!why.empty())
        {
            // A busy station can be waited for: Tell me when free rings at
            // its QRV and offers the call then.
            bool busy = view.word != tr("No sessions");
            wxMessageDialog ask(this,
                                utf8(why)
                                    + (busy ? _("\n\nCall anyway, send it a message on D2G instead, or wait for its QRV?")
                                            : _("\n\nCall anyway, or send it a message on D2G instead?")),
                                wxString::Format(_("Call %s"), utf8(them)),
                                wxYES_NO | wxCANCEL | wxCANCEL_DEFAULT | wxICON_QUESTION | (busy ? wxHELP : 0));
            ask.SetYesNoCancelLabels(_("Call anyway"), _("Message instead"), _("Cancel"));
            if (busy) ask.SetHelpLabel(_("Tell me when free"));
            int answer = ask.ShowModal();
            if (answer == wxID_HELP)
            {
                watch_.tellWhenFree(them);
                note_ = subst(tr("Waiting for {0} to be free: Ragtime offers the call at its QRV"), {them});
                showStatus();
                stationList_->refresh(now);
                return;
            }
            if (answer == wxID_NO)
            {
                tabs_->SetSelection(TAB_BROADCAST);
                broadcast_->address(them);
                return;
            }
            if (answer != wxID_YES) return;
            askFirst = false;
        }
    }
    if (askFirst)
    {
        // A plugin asking for the call says why.
        wxString words = wxString::Format(_("Call %s for a ragchew?"), utf8(them));
        if (!callWhy_.empty()) words += "\n\n" + utf8(callWhy_);
        wxMessageDialog ask(this, words, wxString::Format(_("Call %s"), utf8(them)), wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION);
        ask.SetYesNoLabels(_("Call"), _("Cancel"));
        if (ask.ShowModal() != wxID_YES) return;
    }

    if (!session_.call(them, now))
    {
        note_ = subst(tr("Couldn't call {0}"), {them});
        showStatus();
        return;
    }
    onSessionEvents();
    host_->flush();
    refreshSession();
}

void MainFrame::leaveSession()
{
    using Phase = session::SessionChat::Phase;
    if (!session_.active() || session_.phase() == Phase::Leaving)
    {
        if (!session_.active()) pendingCall_.clear();
        return;
    }
    // Files moving: ask, once.
    if (session_.phase() == Phase::Connected && session_.trafficBusy())
    {
        wxMessageDialog ask(this,
                            wxString::Format(_("A file is still moving with %s. Leave anyway? It can carry on next time."),
                                             utf8(session_.peer())),
                            _("Leave the session"), wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION);
        ask.SetYesNoLabels(_("Leave"), _("Stay"));
        if (ask.ShowModal() != wxID_YES)
        {
            pendingCall_.clear();
            return;
        }
    }
    session_.leave(HostConnection::nowMs());
    host_->flush();
    refreshSession();
}

void MainFrame::leaveSessionNow()
{
    if (!session_.active()) return;
    session_.leaveNow(HostConnection::nowMs());
    host_->flush();
    refreshSession();
}

void MainFrame::onSessionData(const uint8_t* bytes, size_t length)
{
    uint64_t now = HostConnection::nowMs();
    // The far end's Hello tells the station list its locator; anything
    // heard in the session says it was heard.
    for (const protocol::Record& r : session_.dataBytes(bytes, length, now))
    {
        stations_.onRecord(r, now);
        logLocator(r, now);
    }
    // A burst of the partner's decoded: ask data2g-host how strong it was.
    link_.sessionHeard(now);
    onSessionEvents();
    pumpPluginSession(now);
    onFileEvents();
    refreshSession();
    refreshStations();
}

void MainFrame::onSessionEvents()
{
    using Type = session::SessionChat::Event::Type;
    uint64_t now = HostConnection::nowMs();
    // Lines heard with the window in the background: one notification.
    size_t heard = 0;
    std::string heardFrom, heardText;
    for (const session::SessionChat::Event& e : session_.takeEvents())
    {
        switch (e.type)
        {
            case Type::Calling:
                // The tab opens at once, in the Calling state.
                stations_.setPartner(e.peer, false, now);
                sessionUnread_ = 0;
                tabs_->SetSelection(TAB_SESSION);
                break;
            case Type::Started:
                // Whoever called, the tab comes to the front, and the group
                // hears we're QRL (once the session goes idle).
                sessionFileLines_.clear();
                stations_.setPartner(e.peer, true, now);
                chat_.announce(protocol::Status::State::Qrl, e.peer, broadcastMode(), now);
                logWorked(e.peer, now);
                sessionUnread_ = 0;
                tabs_->SetSelection(TAB_SESSION);
                if (e.incoming && !IsActive()) RequestUserAttention(wxUSER_ATTENTION_INFO);
                if (plugins_)
                {
                    pluginPeer_ = e.peer;
                    pluginGreeted_ = session_.greeted();
                    plugins_->sessionStarted(e.peer, pluginGreeted_, session_.theirHello().apps);
                }
                // A request saved for this station ("send it again") goes now.
                if (auto ask = askOnConnect_.find(e.peer); ask != askOnConnect_.end())
                {
                    session_.send(ask->second, now);
                    askOnConnect_.erase(ask);
                }
                break;
            case Type::Ended:
                stations_.setPartner("", false, now);
                if (plugins_ && !pluginPeer_.empty())
                {
                    plugins_->sessionEnded(pluginPeer_, pluginEnding(e.ending));
                    pluginPeer_.clear();
                    pluginGreeted_ = false;
                }
                chat_.announce(protocol::Status::State::Qrv, "", broadcastMode(), now);
                if (!pendingCall_.empty())
                {
                    std::string next = pendingCall_;
                    pendingCall_.clear();
                    CallAfter([this, next]() { callStation(next); });
                }
                break;
            case Type::Heard:
                if (!(tabs_->GetSelection() == TAB_SESSION && IsActive())) sessionUnread_++;
                if (const session::Message* m = session_.find(e.id); m != nullptr && !IsActive())
                {
                    heard++;
                    heardFrom = m->from;
                    heardText = m->text;
                }
                break;
            case Type::Reacted:
            {
                const session::Message* m = session_.find(e.id);
                noteReaction(e.peer, e.code, m != nullptr ? m->text : std::string());
                if (!(tabs_->GetSelection() == TAB_SESSION && IsActive())) sessionUnread_++;
                break;
            }
        }
    }
    if (heard > 0) notifyHeard(heard, heardFrom, heardText, "");
}

void MainFrame::refreshSession()
{
    updateSessionPictures(HostConnection::nowMs());
    updateVoices(HostConnection::nowMs());
    sessionPage_->refresh(HostConnection::nowMs(), localOffsetSeconds());
    updateTabLabels();
    refreshStations();
}

//-------------------------------------------------------------------------
// Files
//-------------------------------------------------------------------------

void MainFrame::applyFilePrefs()
{
    // Auto-accept saves straight into the received folder.
    sessionFiles_.setAutoAccept(receivedFolder(), loadAutoAccept());
    // Pictures up to 64 KB show as they come, from anyone, unless the
    // operator says not (Settings > Station, Files).
    bool asTheyCome = ragtime::image::available() && prefs_.picturesAsTheyCome;
    std::string folder = asTheyCome ? receivedFolder() : std::string();
    sessionFiles_.setAutoPictures(folder, picture::AUTO_PICTURE_BYTES);
    broadcastFiles_.setAutoPictures(folder, picture::AUTO_PICTURE_BYTES);
    // Voice messages likewise (64 KB is three and a half minutes of
    // speech), so their cards fill and play; the strip needs no codec.
    std::string voiceFolder = loadBool(keys::VOICE_AS_IT_COMES, true) ? receivedFolder() : std::string();
    sessionFiles_.setAutoVoice(voiceFolder, picture::AUTO_PICTURE_BYTES);
    broadcastFiles_.setAutoVoice(voiceFolder, picture::AUTO_PICTURE_BYTES);
}

void MainFrame::loadFilesLog()
{
    wxString path = utf8(filesLogPath());
    if (!wxFileName::FileExists(path)) return;
    wxFFile file(path, "rb");
    wxString text;
    if (!file.IsOpened() || !file.ReadAll(&text, wxConvUTF8)) return;
    std::vector<files::KeptPart> kept;
    files::FileHistory history;
    if (!files::loadFilesText(std::string(text.utf8_str()), history, kept, &logOther_))
    {
        wxLogWarning(_("The files log %s isn't Ragtime's; it is left alone and a new one kept beside it."), path);
        return;
    }
    for (const files::FinishedFile& f : history.entries()) history_.add(f);
    sessionFiles_.restoreKept(kept, HostConnection::nowMs());
}

void MainFrame::saveFilesLog(bool force)
{
    // Saved when the log or the kept parts change, not as bytes move.
    uint64_t state = history_.version() * 1000003u;
    for (const files::KeptPart& k : sessionFiles_.keptParts())
        state = state * 31 + k.bytes + k.keepUntilMs * 7 + std::hash<std::string>()(k.part) + (k.outgoing ? 5 : 0);
    if (!force && state == savedLog_) return;
    savedLog_ = state;
    wxFileName path(utf8(filesLogPath()));
    // A log that can't be saved says so in the status bar, not in a
    // dialog every time a transfer changes.
    wxLogNull quiet;
    path.Mkdir(wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);
    wxTempFile out(path.GetFullPath());
    std::string text = files::saveFilesText(history_, sessionFiles_.keptParts(), logOther_);
    if (!out.IsOpened() || !out.Write(text.data(), text.size()) || !out.Commit())
        note_ = subst(tr("Couldn't save the files log, {0}"), {std::string(path.GetFullPath().utf8_str())});
}

void MainFrame::refreshFiles()
{
    uint64_t now = HostConnection::nowMs();
    std::vector<files::FileRow> rows = fileTraffic_.rows(now);
    for (files::FileRow& r : broadcastFiles_.rows(now)) rows.push_back(std::move(r));
    filesPage_->setRows(std::move(rows), now, localOffsetSeconds());
    showStatus();
}

void MainFrame::noteReaction(const std::string& from, uint8_t code, const std::string& line)
{
    reactionNote_ = reactionNote(from, code, line);
    reactionNoteUntilMs_ = HostConnection::nowMs() + REACTION_NOTE_MS;
    note_ = reactionNote_;
    showStatus();
}

std::string MainFrame::transfersLine() const
{
    uint64_t now = HostConnection::nowMs();
    const files::FileRow* newest = nullptr;
    std::vector<files::FileRow> rows = fileTraffic_.rows(now);
    for (files::FileRow& r : broadcastFiles_.rows(now)) rows.push_back(std::move(r));
    for (const files::FileRow& r : rows)
    {
        if (r.look == files::FileRow::Look::Kept) continue;
        if (newest == nullptr || r.atMs > newest->atMs) newest = &r;
    }
    if (newest == nullptr) return note_.empty() ? tr("No transfers") : note_;
    std::string line = subst(newest->outgoing ? tr("{0} to {1}") : tr("{0} from {1}"), {newest->name, newest->peer});
    if (newest->look == files::FileRow::Look::Moving || newest->look == files::FileRow::Look::Stalled)
        line += DOT + files::progressText(newest->done, newest->size);
    return line + DOT + newest->state;
}

void MainFrame::onFileEvents()
{
    using Type = files::FileTraffic::Event::Type;
    for (const files::FileTraffic::Event& e : fileTraffic_.takeEvents())
    {
        const files::FileTransfer* t = sessionFiles_.transfer(e.id);
        if (e.type == Type::Offered && t != nullptr)
        {
            // An offer is a card in the session; the tab and, in the
            // background, the desktop draw attention to it.
            std::string what = subst(e.autoAccepted ? tr("{0} is sending {1}, {2}") : tr("{0} offers {1}, {2}"),
                                     {t->peer, t->name, files::sizeText(t->size)});
            note_ = what;
            if (!(tabs_->GetSelection() == TAB_SESSION && IsActive())) sessionUnread_++;
            if (!IsActive())
            {
                wxNotificationMessage notice("Ragtime", utf8(what), this);
                notice.Show();
                RequestUserAttention(wxUSER_ATTENTION_INFO);
            }
        }
        else if (e.type == Type::Finished)
        {
            // A file whose part is kept is still in progress, in the
            // Files tab, and not yet in Completed.
            const files::FinishedFile* f = &e.finished;
            std::string result = files::resultLabel(*f) + (e.partKept ? (f->outgoing ? tr(", part sent") : tr(", part kept")) : std::string());
            note_ = subst(f->outgoing ? tr("{0} to {1}") : tr("{0} from {1}"), {f->name, f->peer}) + ": " + result;
            if (f->via == files::Via::Session)
            {
                // One line in the station's session log, for the
                // next session with it to show.
                session::Message line;
                line.kind = session::Message::Kind::File;
                line.ours = f->outgoing;
                line.from = f->outgoing ? session_.settings().callsign : f->peer;
                line.atMs = f->atMs;
                line.text = f->name + ", " + files::sizeText(f->size) + colon() + result;
                line.path = f->path;
                line.picture = f->picture;
                line.voice = f->voice;
                line.checked = files::checkedWhole(*f) && !e.partKept;
                sessionLog_.file(f->peer, line);
                // Above every id SessionChat gives out, so a phone's list keeps unique keys.
                line.id = (uint64_t(1) << 62) + sessionFileLines_.size();
                if (f->peer == session_.peer()) sessionFileLines_.push_back(line);
            }
        }
    }
    updateTabLabels();
}

void MainFrame::sendFilePrompt(const std::string& call)
{
    using Phase = session::SessionChat::Phase;
    std::string them = protocol::normalCallsign(call);
    if (them.empty()) them = session_.active() ? session_.peer() : pickedCall();
    if (them.empty())
    {
        wxTextEntryDialog ask(this, _("The callsign of the station to send files to:"), _("Send a file"));
        if (ask.ShowModal() != wxID_OK) return;
        them = protocol::normalCallsign(std::string(ask.GetValue().Upper().utf8_str()));
        if (them.empty()) return;
    }
    bool inSession = session_.peer() == them && (session_.phase() == Phase::Connected
                                                 || session_.phase() == Phase::Calling);
    if (!inSession)
    {
        // There is no hidden session for a file: the operator calls.
        wxMessageDialog ask(this,
                            wxString::Format(_("Files go in a session. Call %s and send them once you're connected?"),
                                             utf8(them)),
                            wxString::Format(_("Send a file to %s"), utf8(them)), wxYES_NO | wxYES_DEFAULT | wxICON_QUESTION);
        ask.SetYesNoLabels(_("Pick files and call"), _("Cancel"));
        if (ask.ShowModal() != wxID_YES) return;
    }
    wxFileDialog pick(this, wxString::Format(_("Send to %s"), utf8(them)), wxEmptyString, wxEmptyString, _("All files|*"),
                      wxFD_OPEN | wxFD_FILE_MUST_EXIST | wxFD_MULTIPLE);
    if (pick.ShowModal() != wxID_OK) return;
    wxArrayString picked;
    pick.GetPaths(picked);
    std::vector<std::string> paths;
    for (const wxString& p : picked) paths.push_back(std::string(p.utf8_str()));
    queueFiles(them, paths);
    if (!inSession) callStation(them);
}

void MainFrame::queueFiles(const std::string& call, const std::vector<std::string>& paths, bool picture, bool voice)
{
    uint64_t now = HostConnection::nowMs();
    std::string problems;
    for (const std::string& path : paths)
    {
        std::string error;
        if (sessionFiles_.offer(call, path, now, error, picture, voice) == 0) problems += error + "\n";
    }
    fileTraffic_.update(now);
    host_->flush();
    refreshSession();
    refreshFiles();
    if (!problems.empty()) wxMessageBox(utf8(problems), _("Send a file"), wxOK | wxICON_WARNING, this);
}

void MainFrame::saveOffer(uint64_t id, bool ask)
{
    const files::FileTransfer* t = sessionFiles_.transfer(id);
    if (t == nullptr || t->state != files::FileTransfer::State::Asking) return;
    std::string folder = receivedFolder();
    std::string path;
    if (t->kept > 0 && !t->keptPath.empty())
    {
        // Carries on in the part kept from before.
        path = t->keptPath;
        folder = std::string(wxFileName(utf8(path)).GetPath().utf8_str());
    }
    wxFileName::Mkdir(utf8(folder), wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);
    if (path.empty()) path = files::utf8FromPath(files::freeSavePath(files::pathFromUtf8(folder), t->name));
    if (ask)
    {
        std::string name = t->name;
        wxFileDialog save(this, wxString::Format(_("Save %s from %s"), utf8(name), utf8(t->peer)), utf8(folder),
                          wxFileName(utf8(path.empty() ? name : path)).GetFullName(), _("All files|*"),
                          wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
        if (save.ShowModal() != wxID_OK) return;
        path = std::string(save.GetPath().utf8_str());
        // The offer may have gone while the dialog was up.
        t = sessionFiles_.transfer(id);
        if (t == nullptr || t->state != files::FileTransfer::State::Asking) return;
    }
    if (path.empty()) return;
    std::string error;
    if (!sessionFiles_.accept(id, path, error)) wxMessageBox(utf8(error), _("Save the file"), wxOK | wxICON_WARNING, this);
}

void MainFrame::fileAction(const std::string& action, uint64_t id)
{
    const files::FileTransfer* t = sessionFiles_.transfer(id);
    if (t == nullptr) return;
    if (action == "save" || action == "saveas")
        saveOffer(id, action == "saveas");
    else if (action == "decline")
        sessionFiles_.decline(id);
    else if (action == "cancel")
        sessionFiles_.cancel(id);
    else if (action == "up" || action == "down")
        sessionFiles_.reorder(id, action == "up" ? -1 : 1);
    else if (action == "open")
        openWithDesktop(t->path);
    else if (action == "folder")
        openWithDesktop(std::string(wxFileName(utf8(t->path)).GetPath().utf8_str()));
    else if (action == "view")
        viewPicture("s" + std::to_string(id),
                    t->outgoing ? wxString::Format(_("Your picture: %s"), utf8(t->name))
                                : wxString::Format(_("Picture from %s: %s"), utf8(t->peer), utf8(t->name)),
                    t->name);
    else if (action == "enough")
        sessionFiles_.enough(id);
    fileTraffic_.update(HostConnection::nowMs());
    host_->flush();
    refreshSession();
    refreshFiles();
}

void MainFrame::askAgain(const std::string& call, const std::string& name, uint64_t kept, uint64_t size)
{
    // Goes on the air as a line of chat: in English, as the far end may
    // read no other.
    std::string text = "Please send " + name + " again";
    if (kept > 0 && kept < size)
        text += ": I have " + files::progressText(kept, size) + " bytes kept, so only the rest needs to come.";
    else
        text += ".";
    if (session_.phase() == session::SessionChat::Phase::Connected && session_.peer() == call)
    {
        session_.send(text, HostConnection::nowMs());
        host_->flush();
        tabs_->SetSelection(TAB_SESSION);
        refreshSession();
        return;
    }
    wxMessageDialog ask(this,
                        wxString::Format(_("Call %s first? The request goes into the session once you're connected:\n\n\"%s\""),
                                         utf8(call), utf8(text)),
                        wxString::Format(_("Ask %s"), utf8(call)), wxYES_NO | wxYES_DEFAULT | wxICON_QUESTION);
    ask.SetYesNoLabels(_("Call"), _("Cancel"));
    if (ask.ShowModal() != wxID_YES) return;
    askOnConnect_[call] = text;
    callStation(call);
}

void MainFrame::sessionFileMenu(const files::FileRow& row, wxMenu& menu)
{
    using Look = files::FileRow::Look;
    uint64_t id = row.id;
    if (row.look == Look::Kept && row.outgoing)
    {
        // A part sent: the far end keeps what came, so sent again, only
        // the rest goes.
        std::string peer = row.peer, path;
        for (const files::KeptPart& k : sessionFiles_.keptParts())
        {
            if (k.id == id) path = k.path;
        }
        menu.Append(ID_FILE_SEND_AGAIN, wxString::Format(_("&Send the rest to %s"), utf8(peer)));
        menu.Enable(ID_FILE_SEND_AGAIN, !path.empty() && wxFileName::FileExists(utf8(path)));
        menu.Append(ID_FILE_KEEP_LONGER, _("&Keep 7 days longer"));
        menu.AppendSeparator();
        menu.Append(ID_FILE_DELETE_PART, _("&Forget it"));
        menu.Bind(wxEVT_MENU, [=](wxCommandEvent&) { CallAfter([=]() { sendAgain(peer, path); }); },
                  ID_FILE_SEND_AGAIN);
        menu.Bind(wxEVT_MENU, [this, id](wxCommandEvent&) {
            sessionFiles_.keepLonger(id, files::SessionFiles::KEPT_MS, HostConnection::nowMs());
            refreshFiles();
        }, ID_FILE_KEEP_LONGER);
        menu.Bind(wxEVT_MENU, [this, id](wxCommandEvent&) {
            sessionFiles_.deleteKept(id);
            refreshFiles();
        }, ID_FILE_DELETE_PART);
        return;
    }
    if (row.look == Look::Kept)
    {
        // A part kept from before.
        std::string peer = row.peer, name = row.name;
        uint64_t kept = row.done, size = row.size;
        menu.Append(ID_FILE_ASK_REST, wxString::Format(_("&Ask %s to send the rest"), utf8(peer)));
        menu.Append(ID_FILE_KEEP_LONGER, _("&Keep 7 days longer"));
        menu.AppendSeparator();
        menu.Append(ID_FILE_DELETE_PART, _("&Delete part"));
        menu.Bind(wxEVT_MENU, [=](wxCommandEvent&) { CallAfter([=]() { askAgain(peer, name, kept, size); }); },
                  ID_FILE_ASK_REST);
        menu.Bind(wxEVT_MENU, [this, id](wxCommandEvent&) {
            sessionFiles_.keepLonger(id, files::SessionFiles::KEPT_MS, HostConnection::nowMs());
            refreshFiles();
        }, ID_FILE_KEEP_LONGER);
        menu.Bind(wxEVT_MENU, [this, id](wxCommandEvent&) {
            sessionFiles_.deleteKept(id);
            refreshFiles();
        }, ID_FILE_DELETE_PART);
        return;
    }
    const files::FileTransfer* t = sessionFiles_.transfer(id);
    if (t == nullptr) return;
    auto act = [this, id](const char* action) {
        std::string what = action;
        return [this, id, what](wxCommandEvent&) { CallAfter([this, id, what]() { fileAction(what, id); }); };
    };
    switch (t->state)
    {
        case files::FileTransfer::State::Asking:
            menu.Append(ID_FILE_SAVE, t->kept > 0 ? _("&Save (carry on from the part kept)") : _("&Save"));
            menu.Append(ID_FILE_SAVE_AS, _("Save &as..."));
            menu.Append(ID_FILE_DECLINE, _("&Decline"));
            menu.Bind(wxEVT_MENU, act("save"), ID_FILE_SAVE);
            menu.Bind(wxEVT_MENU, act("saveas"), ID_FILE_SAVE_AS);
            menu.Bind(wxEVT_MENU, act("decline"), ID_FILE_DECLINE);
            break;
        case files::FileTransfer::State::Waiting:
            menu.Append(ID_FILE_UP, _("Move &up the queue"));
            menu.Append(ID_FILE_DOWN, _("Move &down the queue"));
            menu.AppendSeparator();
            menu.Append(ID_FILE_CANCEL, _("&Remove from the queue"));
            menu.Bind(wxEVT_MENU, act("up"), ID_FILE_UP);
            menu.Bind(wxEVT_MENU, act("down"), ID_FILE_DOWN);
            menu.Bind(wxEVT_MENU, act("cancel"), ID_FILE_CANCEL);
            break;
        default:
            menu.Append(ID_FILE_CANCEL, _("&Cancel"));
            menu.Bind(wxEVT_MENU, act("cancel"), ID_FILE_CANCEL);
            break;
    }
}

void MainFrame::finishedFileMenu(const files::FinishedFile& file, wxMenu& menu)
{
    using Result = files::FinishedFile::Result;
    // A picture, saved or sent, opens in the picture window.
    if (file.picture && !file.path.empty() && wxFileName::FileExists(utf8(file.path)))
    {
        std::string path = file.path;
        wxString title = file.outgoing ? wxString::Format(_("Your picture: %s"), utf8(file.name))
                                       : wxString::Format(_("Picture from %s: %s"), utf8(file.peer), utf8(file.name));
        menu.Append(ID_FILE_VIEW_PICTURE, _("&View the picture"));
        menu.Bind(wxEVT_MENU, [=](wxCommandEvent&) { CallAfter([=]() { viewPictureFile(path, title); }); },
                  ID_FILE_VIEW_PICTURE);
    }
    // A voice message, saved or sent: its sound as a WAV file.
    if (file.voice && !file.path.empty() && wxFileName::FileExists(utf8(file.path)))
    {
        std::string key = "p" + file.path;
        menu.Append(ID_FILE_SAVE_WAV, _("Save as &WAV..."));
        menu.Bind(wxEVT_MENU, [=](wxCommandEvent&) { CallAfter([=]() { saveVoiceAsWav(key); }); },
                  ID_FILE_SAVE_WAV);
    }
    if (file.via == files::Via::Broadcast)
    {
        // Ours: Re-open repairs while its seal is held (Jeff, 2026-10-25),
        // else Broadcast it again; its card's menu, as in the chat.
        if (!file.outgoing || file.path.empty()) return;
        uint64_t id = broadcastFiles_.findSent(file.path, file.size);
        FileCard card;
        if (id == 0 || !fileCard(id, card))
        {
            std::string path = file.path;
            // A picture of ours: again through the picture window, or kept
            // as a Send.
            if (file.picture && sentPicture(path))
            {
                appendPictureAgain(menu, path);
                return;
            }
            menu.Append(ID_FILE_SEND_AGAIN, _("&Broadcast it again..."));
            menu.Enable(ID_FILE_SEND_AGAIN, wxFileName::FileExists(utf8(path)));
            bool picture = file.picture, voice = file.voice;
            menu.Bind(wxEVT_MENU,
                      [=](wxCommandEvent&) { CallAfter([=]() { broadcastFile(utf8(path), picture, voice); }); },
                      ID_FILE_SEND_AGAIN);
            return;
        }
        card.title.clear();
        fillFileMenu(menu, card, ID_BROADCAST_FILE_ACTION, [this, id](const std::string& action) {
            CallAfter([this, id, action]() { broadcastFileAction(id, action); });
        });
        return;
    }
    std::string peer = file.peer, name = file.name, path = file.path;
    if (!file.outgoing && file.result != Result::Saved && file.result != Result::Declined
        && file.result != Result::Cancelled)
    {
        uint64_t kept = 0, size = file.size;
        for (const files::KeptPart& k : sessionFiles_.keptParts())
        {
            if (k.peer == peer && k.size == size && k.name == name) kept = k.bytes;
        }
        menu.Append(ID_FILE_ASK_AGAIN, wxString::Format(_("&Ask %s to send it again"), utf8(peer)));
        menu.Bind(wxEVT_MENU, [=](wxCommandEvent&) { CallAfter([=]() { askAgain(peer, name, kept, size); }); },
                  ID_FILE_ASK_AGAIN);
    }
    if (file.outgoing && file.result != Result::Sent && !path.empty())
    {
        menu.Append(ID_FILE_SEND_AGAIN, wxString::Format(_("&Send it to %s again"), utf8(peer)));
        menu.Enable(ID_FILE_SEND_AGAIN, wxFileName::FileExists(utf8(path)));
        menu.Bind(wxEVT_MENU, [=](wxCommandEvent&) { CallAfter([=]() { sendAgain(peer, path); }); },
                  ID_FILE_SEND_AGAIN);
    }
    if (file.outgoing && file.picture && sentPicture(path)) appendPictureAgain(menu, path);
}

void MainFrame::sendAgain(const std::string& peer, const std::string& path)
{
    bool inSession = session_.peer() == peer && session_.phase() == session::SessionChat::Phase::Connected;
    queueFiles(peer, {path}, sentPicture(path), isVoiceFile(path));
    if (!inSession) callStation(peer);
}

bool MainFrame::isVoiceFile(const std::string& path)
{
    std::ifstream in(files::pathFromUtf8(path), std::ios::binary);
    uint8_t head[voice::HEADER_BYTES] = {};
    in.read(reinterpret_cast<char*>(head), sizeof head);
    return in.gcount() > 0 && voice::isSot(head, (size_t)in.gcount());
}

bool MainFrame::sentPicture(const std::string& path) const
{
    wxFileName file(utf8(path));
    file.Normalize(wxPATH_NORM_ABSOLUTE | wxPATH_NORM_DOTS);
    wxFileName dir = wxFileName::DirName(utf8(sentPicturesDir()));
    dir.Normalize(wxPATH_NORM_ABSOLUTE | wxPATH_NORM_DOTS);
    // Each in a folder of its own (sendPicture), so it keeps its name.
    wxFileName parent = wxFileName::DirName(file.GetPath());
    parent.RemoveLastDir();
    // JPEG 2000 or Cool-chic.
    const wxString ext = file.GetExt().Lower();
    return parent.GetPath() == dir.GetPath() && (ext == "j2k" || ext == "rcc");
}

//-------------------------------------------------------------------------
// Broadcasts
//-------------------------------------------------------------------------

std::string MainFrame::broadcastMode() const
{
    // The gear's mode, when data2g-host offers it; else the group's mode as
    // it stands, rather than a mode the host would refuse.
    std::optional<gearbox::Gear> gear = gearshift_.current();
    if (!gear) return std::string();
    for (const link::ModeInfo& m : link_.modes())
    {
        if (m.name == gear->mode) return gear->mode;
    }
    return std::string();
}

bool MainFrame::sendTyped(const std::string& typed)
{
    if (prefs_.callsign.empty())
    {
        showSettings();
        return false;
    }
    std::vector<uint64_t> ids = chat_.send(typed, broadcastMode(), HostConnection::nowMs());
    if (ids.empty()) return false;
    // A message to one station is a contact, for Recent work.
    std::string to, rest;
    if (broadcast::BroadcastChat::addressee(typed, to, rest))
        logWorked(protocol::normalCallsign(to), HostConnection::nowMs());
    saveNewestItem(chat_.settings().callsign, chat_.newestItem());
    host_->flush();
    refreshMessages();
    return true;
}

std::string MainFrame::whyNoPing(const std::string& call) const
{
    if (prefs_.callsign.empty() || !link_.groupOpen()) return tr("not on D2G");
    if (held_) return tr("receive only");
    // A session holds the group, ours or theirs.
    if (session_.active()) return tr("our session holds D2G");
    if (const broadcast::Station* s = stations_.find(call))
    {
        if (busyWord(stations_.status(*s, HostConnection::nowMs()).word)) return tr("in a session");
        if (s->helloHeard && (s->takes & protocol::TAKES_PINGS) == 0) return tr("its Ragtime doesn't answer pings");
    }
    // Only one still going out: one waiting for its Pong may be pinged
    // again at once (Jeff, 2026-11-03).
    if (chat_.pingGoingOut(call)) return tr("a ping to it is still going out");
    return std::string();
}

void MainFrame::pingStation(const std::string& call)
{
    if (!whyNoPing(call).empty()) return;
    if (chat_.ping(call, broadcastMode(), HostConnection::nowMs()) == 0) return;
    host_->flush();
    tabs_->SetSelection(TAB_BROADCAST);
    refreshMessages();
}

std::string MainFrame::whyNoAnnounce() const
{
    if (prefs_.callsign.empty() || !link_.groupOpen()) return tr("not on D2G");
    if (held_) return tr("receive only");
    if (paused_) return tr("sending is paused");
    if (session_.active()) return tr("our session holds D2G");
    return std::string();
}

void MainFrame::closeDown()
{
    if (!whyNoAnnounce().empty()) return;
    const uint64_t now = HostConnection::nowMs();
    if (chat_.closeDown(broadcastMode(), now) == 0) return;
    host_->flush();
    note_ = tr("QRT sent: other stations show you as closing down until they hear you again");
    tabs_->SetSelection(TAB_BROADCAST);
    refreshMessages();
    showStatus();
}

bool MainFrame::dialPicked(uint64_t hz, std::optional<bool> narrow, const std::string& how)
{
    // The wheel's steps never ask: a kHz or ten is no QSY.
    const std::string why = whyNoAnnounce();
    if (how == "wheel" || !prefs_.askQsy || !why.empty())
    {
        qsyTo(hz, narrow, how, false);
        return true;
    }
    const bool goNarrow = narrow.value_or(gearshift_.narrowOnly());
    const std::string where =
        broadcast::qsyWhere(hz, goNarrow ? protocol::Status::Width::Narrow : protocol::Status::Width::Wide);
    wxRichMessageDialog ask(this,
                            utf8(subst(tr("Tell the net you're moving to {0}?\n\nThe QSY goes on this frequency, "
                                          "where they hear you now, and the rig changes frequency once it has gone."),
                                       {where})),
                            _("Change frequency (QSY)"), wxYES_NO | wxCANCEL | wxICON_QUESTION);
    ask.SetYesNoCancelLabels(_("Send QSY, then change frequency"), _("Just change frequency"), _("Cancel"));
    ask.ShowCheckBox(_("Don't ask again (Settings > Station turns it back on)"));
    const int answer = ask.ShowModal();
    if (answer == wxID_CANCEL) return false;
    if (ask.IsCheckBoxChecked())
    {
        prefs_.askQsy = false;
        saveStationPrefs(prefs_);
    }
    qsyTo(hz, narrow, how, answer == wxID_YES);
    return true;
}

void MainFrame::followQsy(const std::string& call, uint64_t hz, protocol::Status::Width width)
{
    // Ben K1PDX's idea (Jeff, 2026-12-07): a heard QSY's Follow link tunes
    // there, but only once the operator says so, so a stray click never
    // moves the rig.
    if (!rig_ || !rig_->canTune()) return;
    const std::optional<bool> narrow = width == protocol::Status::Width::Narrow ? std::optional<bool>(true)
                                       : width == protocol::Status::Width::Wide ? std::optional<bool>(false)
                                                                                 : std::nullopt;
    wxRichMessageDialog ask(this,
                            utf8(subst(tr("Follow {0} to {1}?\n\nThis changes your rig's frequency."),
                                       {call, broadcast::qsyWhere(hz, width)})),
                            _("Follow a QSY"), wxOK | wxCANCEL | wxCANCEL_DEFAULT | wxICON_QUESTION);
    ask.SetOKCancelLabels(_("Follow"), _("Cancel"));
    const bool canAnnounce = whyNoAnnounce().empty();
    if (canAnnounce) ask.ShowCheckBox(_("Send a QSY of my own first, so the net knows I'm going too"), prefs_.askQsy);
    if (ask.ShowModal() != wxID_OK) return;
    qsyTo(hz, narrow, "follow " + call, canAnnounce && ask.IsCheckBoxChecked());
}

void MainFrame::changeFrequency()
{
    if (!rig_ || !rig_->canTune()) return;
    const std::vector<radio::HotFrequency> hot =
        dialMenu_ ? dialMenu_->entries() : std::vector<radio::HotFrequency>();
    wxDialog dialog(this, wxID_ANY, _("Change frequency (QSY)"));
    auto* top = new wxBoxSizer(wxVERTICAL);
    top->Add(new wxStaticText(&dialog, wxID_ANY, _("New frequency (MHz, or say kHz or Hz):")), 0, wxALL, 10);
    wxArrayString choices;
    for (const radio::HotFrequency& f : hot)
    {
        std::string label = radio::formatMHz(f.hz);
        if (f.width != radio::HotWidth::Leave) label += " \xc2\xb7 " + radio::hotWidthLabel(f.width);
        if (!f.note.empty()) label += " \xc2\xb7 " + f.note;
        choices.Add(utf8(label));
    }
    std::optional<uint64_t> dial = rig_->dialHz();
    auto* frequency = new wxComboBox(&dialog, wxID_ANY, dial ? utf8(radio::formatMHz(*dial)) : wxString(),
                                     wxDefaultPosition, wxSize(dialog.FromDIP(320), -1), choices, wxCB_DROPDOWN);
    top->Add(frequency, 0, wxEXPAND | wxLEFT | wxRIGHT, 10);
    const std::string why = whyNoAnnounce();
    auto* announce = new wxCheckBox(&dialog, wxID_ANY, _("Send a QSY first, so the net knows where you went"));
    announce->SetValue(why.empty());
    announce->Enable(why.empty());
    announce->SetToolTip(why.empty() ? _("The QSY goes on this frequency, where the net hears you now; the rig "
                                         "changes frequency once it has gone, or after a minute")
                                     : utf8(subst(tr("No QSY can go now: {0}"), {why})));
    top->Add(announce, 0, wxALL, 10);
    wxSizer* buttons = dialog.CreateStdDialogButtonSizer(wxOK | wxCANCEL);
    if (auto* ok = dynamic_cast<wxButton*>(dialog.FindWindow(wxID_OK))) ok->SetLabel(_("Change frequency"));
    top->Add(buttons, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 10);
    dialog.SetSizerAndFit(top);
    dialog.CentreOnParent();
    frequency->SetFocus();
    for (;;)
    {
        if (dialog.ShowModal() != wxID_OK) return;
        std::optional<uint64_t> hz;
        std::optional<bool> narrow;
        const int picked = frequency->GetSelection();
        if (picked != wxNOT_FOUND && (size_t)picked < hot.size() && frequency->GetValue() == choices[(size_t)picked])
        {
            hz = hot[(size_t)picked].hz;
            if (hot[(size_t)picked].width != radio::HotWidth::Leave)
                narrow = hot[(size_t)picked].width == radio::HotWidth::Narrow;
        }
        else
        {
            hz = radio::parseFrequency(std::string(frequency->GetValue().utf8_str()));
        }
        if (hz)
        {
            qsyTo(*hz, narrow, "qsy", announce->IsEnabled() && announce->GetValue());
            return;
        }
        wxMessageBox(wxString::Format(_("\"%s\" isn't a frequency Ragtime can read. Type it in MHz, such as 7.066, or "
                                        "say kHz or Hz, such as 7066 kHz."),
                                      frequency->GetValue()),
                     _("Change frequency (QSY)"), wxOK | wxICON_WARNING, &dialog);
    }
}

void MainFrame::qsyTo(uint64_t hz, std::optional<bool> narrow, const std::string& how, bool announce)
{
    const uint64_t now = HostConnection::nowMs();
    // A new pick takes the place of a QSY still waiting to go.
    if (qsy_)
    {
        link_.cancel(qsy_->burst);
        qsy_.reset();
    }
    if (announce && whyNoAnnounce().empty())
    {
        const bool goNarrow = narrow.value_or(gearshift_.narrowOnly());
        const uint64_t burst = chat_.announceQsy(
            hz, goNarrow ? protocol::Status::Width::Narrow : protocol::Status::Width::Wide, broadcastMode(), now);
        if (burst != 0)
        {
            qsy_ = PendingQsy{hz, narrow, how, burst, now + QSY_WAIT_MS};
            host_->recorder().note("QSY to " + std::to_string(hz) + " Hz: changing frequency once it has gone", now);
            host_->flush();
            note_ = subst(tr("Sending QSY to {0}; the rig changes frequency once it has gone"), {radio::formatMHz(hz)});
            tabs_->SetSelection(TAB_BROADCAST);
            refreshMessages();
            showStatus();
            return;
        }
        note_ = tr("The QSY couldn't be sent; changed frequency without it");
    }
    tuneRig(hz, how);
    if (narrow)
    {
        host_->recorder().note(std::string("500 Hz switch ") + (*narrow ? "on" : "off") + " (" + how + ")", now);
        setNarrow(*narrow);
    }
    showStatus();
}

void MainFrame::finishQsy(const std::string& why)
{
    if (!qsy_) return;
    PendingQsy q = *qsy_;
    qsy_.reset();
    tuneRig(q.hz, q.how);
    if (q.narrow)
    {
        host_->recorder().note(std::string("500 Hz switch ") + (*q.narrow ? "on" : "off") + " (" + q.how + ")",
                               HostConnection::nowMs());
        setNarrow(*q.narrow);
    }
    note_ = why.empty() ? subst(tr("QSY sent; now on {0}"), {radio::formatMHz(q.hz)})
                        : subst(tr("Now on {0}; {1}"), {radio::formatMHz(q.hz), why});
    showStatus();
}

std::string MainFrame::checkIn()
{
    uint64_t now = HostConnection::nowMs();
    std::string why = chat_.whyNoRollCall();
    // For the flight recorder, in English: what the link looked like
    // when the operator asked (issue #263).
    std::string facts = std::string(link_.commandConnected() ? "connected" : "not connected")
                        + (link_.groupOpen() ? ", group open" : ", no group")
                        + (link_.handsSeen() ? ", Hands seen" : link_.handsMissing() ? ", no Hands" : ", Hands unknown")
                        + (held_ ? ", receive only" : "") + (paused_ ? ", paused" : "")
                        + (link_.sessionState() != link::HostLink::SessionState::None ? ", in a ragchew" : "");
    // And how the roll goes: always by Hand call, in this form.
    std::string how;
    if (why.empty())
        how = std::string(" by Hand call, ") + link::callFormWord(chat_.callForm(now))
              + (chat_.rollCallWide(now) ? " WIDE" : "");
    host_->recorder().note(std::string(why.empty() ? "Request roll call: roll call" : "Request roll call: plain check-in")
                               + how + " (" + facts + ")",
                           now);
    if (!chat_.checkIn(broadcastMode(), now)) return std::string();
    host_->flush();
    // Receive only's reason stays up: it is why the burst sits Queued.
    if (held_) note_ = subst(tr("Receive only: {0}"), {heldWhy_});
    else if (!why.empty()) note_ = subst(tr("Checked in without a roll call: {0}"), {why});
    // Either way its row is in the Broadcast tab (issue #263).
    tabs_->SetSelection(TAB_BROADCAST);
    showStatus();
    refreshMessages();
    return std::string();
}

void MainFrame::setPaused(bool paused)
{
    if (host_ && paused != paused_)
        host_->recorder().note(paused ? "Pause sending on" : "Pause sending off", HostConnection::nowMs());
    paused_ = paused;
    bar_->setPaused(paused);
    GetMenuBar()->Check(ID_PAUSE, paused);
    saveBool(keys::PAUSED, paused);
    applySending();
}

void MainFrame::applySending()
{
    uint64_t now = HostConnection::nowMs();
    bool hold = paused_ || held_;
    link_.setPaused(hold, now);
    session_.setPaused(hold, now);
    link_.setAcceptSessions(acceptWanted_ && !held_, now);
    // The pages say why: Pause sending's own line, or receive only's.
    wxString why;
    if (held_ && !paused_)
        why = rig_->swrTripped() ? _("Receive only until the SWR trip is cleared: messages wait as Queued.")
                                 : _("Receive only until the dial is inside a US data segment or on a 60 m channel: messages "
                                   "wait as Queued.");
    sessionPage_->setPaused(hold, why);
    broadcast_->setPaused(hold, why);
    if (host_) host_->flush();
}

//-------------------------------------------------------------------------
// Broadcast files
//-------------------------------------------------------------------------

void MainFrame::broadcastFile(wxString path, bool picture, bool voice)
{
    if (prefs_.callsign.empty())
    {
        showSettings();
        return;
    }
    if (path.empty())
    {
        wxFileDialog pick(this, _("Broadcast a file to D2G"), "", "", _("All files|*"),
                          wxFD_OPEN | wxFD_FILE_MUST_EXIST);
        if (pick.ShowModal() != wxID_OK) return;
        path = pick.GetPath();
    }
    wxString name = wxFileName(path).GetFullName();
    wxULongLong size = wxFileName::GetSize(path);
    if (size == wxInvalidSize || size == 0)
    {
        wxMessageBox(wxString::Format(_("%s is empty or can't be read."), name), _("Broadcast a file"), wxOK | wxICON_INFORMATION, this);
        return;
    }
    if (size.GetValue() > broadcast::BroadcastFiles::MAX_FILE_BYTES)
    {
        wxMessageBox(wxString::Format(_("%s is %s bytes. A file over HF can be 300 KB at most."), name,
                                      utf8(files::groupedNumber(size.GetValue()))),
                     _("Broadcast a file"), wxOK | wxICON_INFORMATION, this);
        return;
    }

    std::string mode = broadcastMode();
    std::string nameUtf8(name.utf8_str());
    broadcast::FileEstimate estimate = broadcastFiles_.estimate(size.GetValue(), nameUtf8, mode);
    std::optional<gearbox::Gear> gear = gearshift_.current();
    wxString where = gear && !mode.empty() ? utf8(gearbox::gearLabel(*gear))
                     : link_.groupMode().empty()
                         ? _("the group's mode")
                         : wxString::Format(_("the group's mode (%s)"), utf8(gearshift_.shortName(link_.groupMode())));
    // The faster gears the host offers, for a file that would take long.
    wxString faster;
    for (const gearbox::Gear& g : gearshift_.ladder())
    {
        if (gear && g.bitsPerSecond <= gear->bitsPerSecond) continue;
        bool offered = std::any_of(link_.modes().begin(), link_.modes().end(),
                                   [&](const link::ModeInfo& m) { return m.name == g.mode; });
        if (!offered) continue;
        broadcast::FileEstimate at = broadcastFiles_.estimate(size.GetValue(), nameUtf8, g.mode);
        if (!faster.empty()) faster += ", ";
        faster += wxString::Format(_("gear %d: %s"), g.number, utf8(durationText(at.airSeconds)));
    }

    if (estimate.airSeconds > broadcast::BroadcastFiles::REFUSE_AIR_SECONDS)
    {
        wxString text = wxString::Format(_("In %s, %s would take about %s on the air. A broadcast file may take "
                                         "two hours at most."),
                                         where, name, utf8(durationText(estimate.airSeconds)));
        if (!faster.empty()) text += "\n\n" + wxString::Format(_("Faster: %s."), faster);
        wxMessageBox(text, _("Broadcast a file"), wxOK | wxICON_INFORMATION, this);
        return;
    }
    std::string air = durationText(estimate.airSeconds), wall = durationText(estimate.wallSeconds);
    wxString text = wxString::Format(
        _("%s, %s bytes, %d pieces in %s: about %s on the air%s, then repairs until %s at the latest. Stations "
        "will not confirm receipt."),
        name, utf8(files::groupedNumber(size.GetValue())), estimate.pieces, where, utf8(air),
        wall == air ? wxString() : wxString::Format(_(" (%s with the gaps between bursts)"), utf8(wall)),
        clockIn(estimate.wallSeconds + (double)estimate.repairsMs / 1000.0));
    bool long_ = estimate.airSeconds > broadcast::BroadcastFiles::WARN_AIR_SECONDS;
    if (long_)
    {
        text += _("\n\nThat holds the D2G group for a long time.");
        if (!faster.empty()) text += " " + wxString::Format(_("Faster: %s."), faster);
    }
    wxMessageDialog confirm(this, text + "\n\n" + _("Broadcast it to D2G?"), _("Broadcast a file"),
                            wxYES_NO | (long_ ? wxNO_DEFAULT | wxICON_WARNING : wxICON_QUESTION));
    confirm.SetYesNoLabels(_("Broadcast"), _("Cancel"));
    if (confirm.ShowModal() != wxID_YES) return;

    std::string error;
    uint64_t id = broadcastFiles_.send(std::string(path.utf8_str()), mode, HostConnection::nowMs(), error, picture,
                                       voice);
    if (id == 0)
    {
        wxMessageBox(utf8(error) + ".", _("Broadcast a file"), wxOK | wxICON_INFORMATION, this);
        return;
    }
    saveNewestItem(chat_.settings().callsign, chat_.newestItem());
    onBroadcastFiles();
    host_->flush();
    tabs_->SetSelection(TAB_BROADCAST);
}

bool MainFrame::fileCard(uint64_t id, FileCard& card)
{
    using State = broadcast::BroadcastFile::State;
    uint64_t now = HostConnection::nowMs();
    broadcast::BroadcastFile f;
    if (!broadcastFiles_.find(id, now, f)) return false;
    card.what = f.name + " \xc2\xb7 " + files::sizeText(f.size);
    card.picture = f.picture;
    card.voice = f.voice;
    std::string pieces = subst(trn("{0} of {1} piece", "{0} of {1} pieces", f.pieces),
                               {std::to_string(f.held), std::to_string(f.pieces)});
    auto capital = [](std::string text) {
        if (!text.empty() && text[0] >= 'a' && text[0] <= 'z') text[0] = (char)(text[0] - 'a' + 'A');
        return text;
    };
    // Theirs: repair pieces held count toward the whole (KC2G, 2026-10-26:
    // "my completion doesn't go up at all", then the file was whole).
    uint32_t have = std::min<uint32_t>(f.pieces, (uint32_t)f.held + f.repairHeld);
    if (!f.outgoing && f.repairHeld > 0)
        pieces = subst(tr("{0} of {1} pieces, {2} of them repair pieces"),
                       {std::to_string(have), std::to_string(f.pieces), std::to_string(f.repairHeld)});
    switch (f.state)
    {
        case State::Sending:
            card.state = subst(tr("Sending, {0}"), {pieces});
            card.actions = {{"stop", tr("Stop")}};
            card.menu = {{"stop", tr("Stop sending (repairs stay open)")}};
            break;
        case State::Repairing:
            // A round as it goes, and who asked (Jeff, 2026-10-26: one went
            // out after a re-open with nothing here saying so).
            if (!f.sealed)
                card.state = tr("Sealing");
            else if (f.roundPieces > 0)
                card.state = capital(broadcast::repairText(f)) + ". "
                             + subst(tr("Repairs open until {0}"), {repairsUntilText(f.repairsUntilMs, now, localOffsetSeconds())});
            else
                card.state = subst(tr("Repairs open until {0}"), {repairsUntilText(f.repairsUntilMs, now, localOffsetSeconds())})
                             + (f.askedBy.empty() && f.askers == 0 && f.repairPieces == 0
                                    ? std::string()
                                    : ". " + capital(broadcast::repairText(f)));
            // Stopped part way: what went is sealed, and the rest goes to
            // a station that asks for it while repairs are open.
            if (f.stopped) card.state = subst(tr("Stopped at {0}."), {pieces}) + " " + card.state;
            if (f.sealed)
            {
                card.actions = {{"keep", tr("Keep open 30 min longer")}, {"close", tr("Close repairs now")}};
                card.title = subst(tr("Repairs open until {0}"), {repairsUntilText(f.repairsUntilMs, now, localOffsetSeconds())});
                if (f.repairSeconds > 0.0) card.title += subst(tr(", {0} of repairs sent"), {durationText(f.repairSeconds)});
                card.menu = {{"keep", tr("Keep open 30 min longer")},
                             {"keep2h", tr("Keep open 2 hours longer")},
                             {"keepuntil", tr("Keep open until...")},
                             {"close", tr("Close repairs now")}};
                repairGearMenu(f, card);
            }
            break;
        case State::Sent:
        case State::Cancelled:
            card.state = f.state == State::Sent ? tr("Sent") : tr("Stopped");
            card.good = f.state == State::Sent;
            if (f.repairCapped)
                card.state += ". " + subst(tr("Repairs closed after {0} of repair airtime"), {durationText(f.repairSeconds)});
            else if (!f.askedBy.empty() || f.repairPieces > 0)
                card.state += ". " + capital(broadcast::repairText(f));
            // Repairs again (Jeff, 2026-10-25), while its seal is held.
            if (f.reopenable)
            {
                card.menu = {{"reopen", tr("Re-open repairs for 30 min")},
                             {"reopen2h", tr("Re-open repairs for 2 hours")},
                             {"reopenuntil", tr("Re-open repairs until...")}};
            }
            else if (!f.path.empty())
            {
                card.menu = {{"", tr("Can't re-open repairs: its seal is over 2 hours old")}};
                // A picture goes again through the picture window, where a
                // slower gear can have it cut short (Jeff, 2026-12-19).
                if (!f.picture || !sentPicture(f.path)) card.menu.push_back({"again", tr("Broadcast it again...")});
            }
            break;
        // Theirs. Rejecting throws away what came, so it is only on the
        // right-click menu, and asks first.
        case State::Heard:
            card.state = f.held == f.pieces ? tr("All here") : subst(tr("Heard, {0}"), {pieces});
            card.actions = {{"receive", tr("Receive...")}};
            card.menu = {{"receive", tr("Receive...")}, {"reject", tr("Reject file...")}};
            break;
        case State::Receiving:
            card.state = f.asking ? subst(trn("Asking for {0} more piece, {1}", "Asking for {0} more pieces, {1}",
                                              f.pieces - have),
                                          {std::to_string(f.pieces - have), pieces})
                                  : subst(f.repairHeld > 0 ? tr("Repairing, {0}") : tr("Receiving, {0}"), {pieces});
            card.actions = {{"stopasking", tr("Stop")}};
            card.menu = {{"stopasking", tr("Stop (keep what came)")}, {"reject", tr("Reject file...")}};
            // Under its seal, the rest can be asked for now, rather than
            // at the next seal.
            if (f.sealed && !f.asking && have < f.pieces)
                card.menu.insert(card.menu.begin(), {"askagain", tr("Ask again for the rest")});
            break;
        case State::Incomplete:
            card.state = subst(f.stopped ? tr("Stopped, {0} kept") : tr("Incomplete, {0} kept"), {pieces});
            card.menu = {{"askagain", tr("Ask again for the rest")}, {"reject", tr("Reject file...")}};
            if (f.refusal)
            {
                // The sender said no: asking again would only hear no again.
                std::string why = broadcast::refusalLine(*f.refusal, f.from);
                card.state = subst(tr("Not repaired: {0}, {1} kept. It comes whole if {2} sends it again"),
                                   {why, pieces, f.from});
                card.menu[0] = {"", subst(tr("Can't ask again: {0}"), {why})};
            }
            else if (f.sealed)
            {
                card.actions = {{"askagain", tr("Ask again")}};
            }
            else
            {
                // Nothing to ask under: say why, greyed, and how it can
                // still come.
                std::string why = f.sealAged ? subst(tr("{0}'s repairs have closed (its seal is over 2 hours old)"), {f.from})
                                             : subst(tr("no seal from {0} lists it"), {f.from});
                card.state += ". " + subst(tr("It comes whole if {0} sends it again"), {f.from});
                card.menu[0] = {"", subst(tr("Can't ask again: {0}"), {why})};
            }
            break;
        case State::Saved:
            card.state = f.autoReceived ? tr("Saved without asking") : tr("Saved");
            card.good = true;
            card.actions = {{"open", tr("Open")}, {"folder", tr("Open folder")}};
            break;
        case State::Ignored:
            card.state = tr("Rejected");
            break;
        case State::Failed:
            card.state = f.error.empty() ? tr("Failed") : subst(tr("Failed: {0}"), {f.error});
            card.bad = true;
            break;
        case State::Expired:
            card.state = tr("Not received");
            break;
    }
    // A voice message plays from its card's menu too, once any of it has
    // come (the card's button says the same).
    if (f.voice)
    {
        if (card.menu.empty()) card.menu = card.actions;
        const std::string key = "b" + std::to_string(f.id);
        const VoiceShelf::Shelved* s = voices_.find(key);
        if (s != nullptr && s->playable())
        {
            bool playing = voiceQueue_.playing() == key;
            card.menu.insert(card.menu.begin(), {playing ? "voice:stop:0" : "voice:play:0", playing ? tr("Stop") : tr("Play")});
        }
    }
    // Our picture, as it went: again, through the picture window (a slower
    // gear has it cut short to fit), or kept as a Send (Jeff, 2026-12-19).
    if (f.outgoing && f.picture && !f.path.empty() && sentPicture(f.path) && wxFileName::FileExists(utf8(f.path)))
    {
        if (card.menu.empty()) card.menu = card.actions;
        card.menu.push_back({"picture:d2g", tr("Broadcast it again...")});
        if (session_.phase() == session::SessionChat::Phase::Connected)
            card.menu.push_back({"picture:peer", subst(tr("Send it to {0}..."), {session_.peer()})});
        card.menu.push_back({"picture:keep", tr("Keep as a Send...")});
    }
    return true;
}

void MainFrame::receiveFile(uint64_t id)
{
    broadcast::BroadcastFile f;
    if (!broadcastFiles_.find(id, HostConnection::nowMs(), f)) return;
    wxString folder = utf8(receivedFolder());
    wxFileName::Mkdir(folder, wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);
    wxFileDialog save(this, wxString::Format(_("Receive %s from %s"), utf8(f.name), utf8(f.from)), folder,
                      utf8(f.name),
                      _("All files|*"), wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (save.ShowModal() != wxID_OK) return;
    std::string error;
    if (!broadcastFiles_.receive(id, std::string(save.GetPath().utf8_str()), HostConnection::nowMs(), error))
    {
        note_ = error;
        showStatus();
    }
}

void MainFrame::broadcastFileAction(uint64_t id, const std::string& action)
{
    broadcast::BroadcastFile f;
    uint64_t now = HostConnection::nowMs();
    if (!broadcastFiles_.find(id, now, f)) return;
    if (action == "picture:d2g" || action == "picture:peer")
        sendSentPicture(f.path, action == "picture:d2g");
    else if (action == "picture:keep")
        keepAsSend(f.path);
    else if (action == "receive")
        receiveFile(id);
    else if (action == "reject")
        rejectFile(id);
    else if (action == "stopasking")
        broadcastFiles_.stop(id, now);
    else if (action == "askagain")
        askAgainOnBroadcast(id);
    else if (action == "stop")
        broadcastFiles_.cancel(id);
    else if (action == "keep")
        broadcastFiles_.keepOpen(id, std::max(f.repairsUntilMs, now) + 30 * 60 * 1000);
    else if (action == "keep2h")
        broadcastFiles_.keepOpen(id, std::max(f.repairsUntilMs, now) + 2 * 60 * 60 * 1000);
    else if (action == "keepuntil")
        keepRepairsUntil(id, f.repairsUntilMs);
    else if (action == "reopen")
        reopenRepairs(id, now + 30 * 60 * 1000);
    else if (action == "reopen2h")
        reopenRepairs(id, now + 2 * 60 * 60 * 1000);
    else if (action == "reopenuntil")
        keepRepairsUntil(id, now + 30 * 60 * 1000, true);
    else if (action == "again" && !f.path.empty())
        broadcastFile(utf8(f.path), f.picture, f.voice);
    else if (action.rfind("voice:", 0) == 0)
        voiceAction("b" + std::to_string(id), action);
    else if (action.rfind("gear:", 0) == 0)
        broadcastFiles_.setRepairGear(id, action.substr(5));
    else if (action.rfind("stgear:", 0) == 0 && action.find(':', 7) != std::string::npos)
    {
        // "stgear:KC2G:qpsk-r1/2", or no mode: as the file goes.
        size_t colon = action.find(':', 7);
        broadcastFiles_.setStationRepairGear(id, action.substr(7, colon - 7), action.substr(colon + 1));
    }
    else if (action == "close")
        broadcastFiles_.closeRepairs(id);
    else if (action == "open" && !f.path.empty())
        openWithDesktop(f.path);
    else if (action == "folder" && !f.path.empty())
        openWithDesktop(std::string(wxFileName(utf8(f.path)).GetPath().utf8_str()));
    else if (action == "view")
        viewPicture("b" + std::to_string(id),
                    f.outgoing ? wxString::Format(_("Your picture: %s"), utf8(f.name))
                               : wxString::Format(_("Picture from %s: %s"), utf8(f.from), utf8(f.name)),
                    f.name);
    onBroadcastFiles();
    host_->flush();
    refreshFiles();
}

void MainFrame::rejectFile(uint64_t id)
{
    broadcast::BroadcastFile f;
    if (!broadcastFiles_.find(id, HostConnection::nowMs(), f)) return;
    wxString what = wxString::Format(_("%s from %s"), utf8(f.name), utf8(f.from));
    wxString kept = f.held == 0 ? wxString()
                                : " " + wxString::Format(_("The %d of %d pieces here are thrown away."), (int)f.held,
                                                   (int)f.pieces);
    wxMessageDialog ask(this, wxString::Format(_("Reject %s?"), what) + kept + " "
                                  + wxString::Format(_("Ragtime stops asking for it, and it can't be received again "
                                                       "unless %s broadcasts it again."),
                                                     utf8(f.from)),
                        _("Reject file"), wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION);
    ask.SetYesNoLabels(_("Reject"), _("Keep it"));
    if (ask.ShowModal() != wxID_YES) return;
    broadcastFiles_.ignore(id);
}

void MainFrame::askAgainOnBroadcast(uint64_t id)
{
    // The same file carries on where it was saved to, or would have been.
    broadcast::BroadcastFile f;
    uint64_t now = HostConnection::nowMs();
    if (!broadcastFiles_.find(id, now, f)) return;
    std::string error;
    if (!f.path.empty() && broadcastFiles_.receive(id, "", now, error)) return;
    receiveFile(id);
}

void MainFrame::keepRepairsUntil(uint64_t id, uint64_t untilMs, bool reopen)
{
    // A local time today, or tomorrow if that has gone by: "18:30".
    wxString title = reopen ? _("Re-open repairs") : _("Keep repairs open");
    wxDateTime shown = untilMs != 0 ? wxDateTime((wxLongLong)(long long)untilMs) : wxDateTime::Now();
    wxTextEntryDialog ask(this, reopen ? _("Re-open repairs until (your local time, such as 18:30):")
                                       : _("Keep repairs open until (your local time, such as 18:30):"),
                          title, shown.Format("%H:%M"));
    if (ask.ShowModal() != wxID_OK) return;
    wxDateTime at = wxDateTime::Now();
    wxString::const_iterator end;
    if (!at.ParseTime(ask.GetValue().Trim().Trim(false), &end))
    {
        wxMessageBox(wxString::Format(_("\"%s\" isn't a time of day, such as 18:30."), ask.GetValue()), title,
                     wxOK | wxICON_INFORMATION, this);
        return;
    }
    if (at <= wxDateTime::Now()) at += wxDateSpan::Day();
    uint64_t ms = (uint64_t)at.GetValue().GetValue();
    if (reopen)
        reopenRepairs(id, ms);
    else
        broadcastFiles_.keepOpen(id, ms);
}

void MainFrame::reopenRepairs(uint64_t id, uint64_t untilMs)
{
    std::string error;
    if (!broadcastFiles_.reopen(id, untilMs, HostConnection::nowMs(), error))
        wxMessageBox(utf8(error) + ".", _("Re-open repairs"), wxOK | wxICON_INFORMATION, this);
}

void MainFrame::repairGearMenu(const broadcast::BroadcastFile& f, FileCard& card)
{
    // A gear by its short name and mode, "G3C  (qpsk-r1/2)", and by its
    // short name alone.
    auto gearLabel = [this](const std::string& mode) {
        for (const gearbox::Gear& gear : gearshift_.ladder())
        {
            if (gear.mode == mode) return gear.name.empty() ? mode : gear.name + "  (" + mode + ")";
        }
        return mode;
    };
    auto gearName = [this](const std::string& mode) {
        for (const gearbox::Gear& gear : gearshift_.ladder())
        {
            if (gear.mode == mode && !gear.name.empty()) return gear.name;
        }
        return mode;
    };
    // The ladder's gears as radio items, action prefix + mode, and the
    // chosen one though the ladder has changed under it.
    auto gearItems = [this, &gearLabel](FileCard::Submenu& sub, const std::string& prefix, const std::string& chosen) {
        bool listed = chosen.empty();
        for (const gearbox::Gear& gear : gearshift_.ladder())
        {
            sub.items.push_back({prefix + gear.mode, gearLabel(gear.mode)});
            listed = listed || gear.mode == chosen;
        }
        if (!listed) sub.items.push_back({prefix + chosen, chosen});
        sub.chosen = prefix + chosen;
    };

    // Andrew's override (2026-10-25): this file's repairs in one gear,
    // whatever the askers say; Auto goes by their S/N.
    FileCard::Submenu file;
    file.label = tr("Repair gear");
    file.items.push_back({"gear:", tr("Auto, as the stations that ask hear you")});
    gearItems(file, "gear:", f.repairGear);
    card.subs.push_back(std::move(file));

    // Jeff's (2026-11-15): the station picked in the list gets a gear of
    // its own for this file, so its next repairs go in it while the other
    // askers keep theirs.
    std::string picked = protocol::normalCallsign(pickedCall());
    if (!picked.empty() && picked != protocol::normalCallsign(prefs_.callsign))
    {
        auto own = f.stationGears.find(picked);
        std::string chosen = own != f.stationGears.end() ? own->second : std::string();
        FileCard::Submenu station;
        station.label = subst(tr("Repair gear for {0}"), {picked});
        std::string prefix = "stgear:" + picked + ":";
        station.items.push_back(
            {prefix, f.repairGear.empty() ? subst(tr("As the file goes (Auto, as {0} hears you)"), {picked})
                                          : subst(tr("As the file goes ({0})"), {gearName(f.repairGear)})});
        gearItems(station, prefix, chosen);
        card.subs.push_back(std::move(station));
    }
    else if (!f.askedBy.empty() || !f.stationGears.empty())
    {
        card.menu.push_back({"", tr("Pick a station in the list to give it a repair gear of its own")});
    }
    // Stations with gears of their own, on the menu's first line.
    for (const auto& theirs : f.stationGears)
        card.title += subst(tr(", repairs to {0} in {1}"), {theirs.first, gearName(theirs.second)});
}

void MainFrame::broadcastFileMenu(const files::FileRow& row, wxMenu& menu)
{
    FileCard card;
    if (!fileCard(row.id, card)) return;
    uint64_t id = row.id;
    fillFileMenu(menu, card, ID_BROADCAST_FILE_ACTION, [this, id](const std::string& action) {
        CallAfter([this, id, action]() { broadcastFileAction(id, action); });
    });
}

void MainFrame::setAutoReceive(bool on)
{
    broadcastFiles_.setAutoReceive(on ? receivedFolder() : std::string());
    GetMenuBar()->Check(ID_AUTO_RECEIVE, on);
    saveBool(keys::AUTO_RECEIVE_BROADCAST, on);
}

void MainFrame::onBroadcastFiles()
{
    using Type = broadcast::BroadcastFiles::Event::Type;
    uint64_t now = HostConnection::nowMs();
    for (const broadcast::BroadcastFiles::Event& e : broadcastFiles_.takeEvents())
    {
        broadcast::BroadcastFile f;
        if (!broadcastFiles_.find(e.id, now, f)) continue;
        switch (e.type)
        {
            case Type::Announced:
                chat_.addFile(f.id, false, f.from, f.name, now);
                note_ = subst(tr("{0} is broadcasting {1}"), {f.from, f.name});
                if (!IsActive()) RequestUserAttention(wxUSER_ATTENTION_INFO);
                break;
            case Type::Sending:
                chat_.addFile(f.id, true, f.from, f.name, now);
                note_ = subst(tr("Broadcasting {0}"), {f.name});
                break;
            case Type::Saved:
                note_ = subst(tr("Saved {0} from {1}"), {f.name, f.from});
                chat_.fileEnded(f.id, tr("Saved"), f.path, f.picture, f.voice);
                break;
            case Type::Ended:
                if (f.outgoing) note_ = f.name + colon() + broadcast::stateLabel(f.state);
                // Ours keeps its path whatever became of it (a re-send
                // reads it); theirs only once saved.
                chat_.fileEnded(f.id, broadcast::stateLabel(f.state), f.outgoing ? f.path : std::string(), f.picture,
                                f.voice);
                break;
            case Type::Repairing:
                note_ = f.repairingFor.empty() ? subst(tr("Sending repairs of {0}"), {f.name})
                                               : subst(tr("Sending repairs of {0} to {1}"),
                                                       {f.name, broadcast::callsText(f.repairingFor)});
                break;
            case Type::Reopened:
                if (f.outgoing)
                {
                    note_ = subst(tr("Repairs of {0} open again until {1}"),
                                  {f.name, repairsUntilText(f.repairsUntilMs, now, localOffsetSeconds())});
                }
                else
                {
                    note_ = subst(tr("{0} opened repairs of {1} again: asking for the rest"), {f.from, f.name});
                    if (!IsActive()) RequestUserAttention(wxUSER_ATTENTION_INFO);
                }
                break;
        }
    }
    for (files::FinishedFile& done : broadcastFiles_.takeFinished())
    {
        note_ = subst(done.outgoing ? tr("{0} to {1}: {2}") : tr("{0} from {1}: {2}"),
                      {done.name, done.peer, files::resultLabel(done)});
        history_.add(std::move(done));
    }
    updateBroadcastPictures(now);
    updateVoices(now);
    if (broadcastFiles_.version() != broadcastFilesVersion_)
    {
        broadcastFilesVersion_ = broadcastFiles_.version();
        chat_.fileChanged();
        refreshMessages();
        showStatus();
    }
    // The seal badges.
    else if (seals_.version() != sealsVersion_)
    {
        refreshMessages();
    }
    sealsVersion_ = seals_.version();
    saveBroadcastState();
}

//-------------------------------------------------------------------------
// Inline pictures
//-------------------------------------------------------------------------

namespace
{
// A picture among the messages, at most this on its longer side.
constexpr int PICTURE_THUMB_DIP = 240;
} // namespace

void MainFrame::sendPicture(bool broadcast)
{
    if (prefs_.callsign.empty())
    {
        showSettings();
        return;
    }
    const wxString title = broadcast ? _("Broadcast a picture") : _("Send a picture");
    // One picture at a time: the one being made comes forward.
    if (pictureDialog_)
    {
        pictureDialog_->Iconize(false);
        pictureDialog_->Raise();
        return;
    }
    if (!ragtime::image::available())
    {
        wxMessageBox(_("This Ragtime was built without pictures."), title, wxOK | wxICON_INFORMATION, this);
        return;
    }
    using Phase = session::SessionChat::Phase;
    if (!broadcast && session_.phase() != Phase::Connected)
    {
        wxMessageBox(_("Pictures to one station go in a session: call it first."), title, wxOK | wxICON_INFORMATION,
                     this);
        return;
    }

    PictureTarget target;
    target.broadcast = broadcast;
    target.callsign = prefs_.callsign;
    if (!broadcast) target.peer = session_.peer();
    target.gears = pictureGears(broadcast, target.peer, HostConnection::nowMs());

    wxFileDialog pick(this, broadcast ? wxString(_("Broadcast a picture to D2G")) : wxString::Format(_("Send a picture to %s"), utf8(target.peer)),
                      utf8(loadString(keys::PICTURE_FOLDER, "")), "", pictureWildcard(), PICK_PICTURE_STYLE);
    PicturePreview preview(pick);
    if (pick.ShowModal() != wxID_OK) return;
    saveString(keys::PICTURE_FOLDER, std::string(pick.GetDirectory().utf8_str()));
    // Its own window, not modal (Jeff, 2026-11-15): the chat stays in use
    // while it encodes, Cool-chic's minutes included.
    pictureDialog_ = new PictureDialog(
        this, target, std::string(pick.GetPath().utf8_str()), toolsOnTop_,
        [this, target](PictureDialog& dialog) { sendCodedPicture(target, dialog); },
        [this]() { pictureDialog_ = nullptr; });
    pictureDialog_->Show();
}

void MainFrame::sendCodedPicture(const PictureTarget& target, const PictureDialog& dialog)
{
    const bool broadcast = target.broadcast;
    const wxString title = broadcast ? _("Broadcast a picture") : _("Send a picture");
    if (dialog.coded().empty()) return;
    // The window stayed open while it was made: the session may have
    // ended, or another begun.
    if (!broadcast && (session_.phase() != session::SessionChat::Phase::Connected || session_.peer() != target.peer))
    {
        wxMessageBox(wxString::Format(_("The session with %s has ended, so the picture wasn't sent. Call %s again, "
                                        "or broadcast it."),
                                      utf8(target.peer), utf8(target.peer)),
                     title, wxOK | wxICON_INFORMATION, this);
        return;
    }

    // The picture as it goes is kept: what repairs and a re-send are made
    // from, and what the window shows of ours. Each goes in a folder of
    // its own, named by the time, so it goes on the air under its own name
    // ("shack.j2k", never "shack (2).j2k").
    wxString stamp = wxDateTime::Now().ToUTC().Format("%Y%m%d-%H%M%S");
    wxFileName dir = wxFileName::DirName(utf8(sentPicturesDir()));
    dir.AppendDir(stamp);
    for (int n = 2; dir.DirExists(); n++)
    {
        dir.RemoveLastDir();
        dir.AppendDir(stamp + wxString::Format("-%d", n));
    }
    std::string folder = std::string(dir.GetPath().utf8_str());
    wxFileName::Mkdir(utf8(folder), wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);
    std::string path = files::utf8FromPath(files::freeSavePath(files::pathFromUtf8(folder), dialog.name()));
    {
        wxFile out;
        if (!out.Create(utf8(path), true) || out.Write(dialog.coded().data(), dialog.coded().size()) != dialog.coded().size())
        {
            wxMessageBox(wxString::Format(_("The picture couldn't be kept in %s."), utf8(folder)), title, wxOK | wxICON_WARNING, this);
            return;
        }
    }

    uint64_t now = HostConnection::nowMs();
    std::string error;
    if (broadcast)
    {
        uint64_t id = broadcastFiles_.send(path, dialog.gear().sendMode, now, error, true);
        if (id == 0)
        {
            wxMessageBox(utf8(error) + ".", title, wxOK | wxICON_INFORMATION, this);
            return;
        }
        saveNewestItem(chat_.settings().callsign, chat_.newestItem());
        onBroadcastFiles();
        // A Send's caption goes after it, as a line of chat.
        sendCaption(true, dialog.caption());
        host_->flush();
        tabs_->SetSelection(TAB_BROADCAST);
        refreshFiles();
        return;
    }
    // In a session it waits its turn behind files already queued, like any
    // other: the queue above the line reorders it.
    if (sessionFiles_.offer(target.peer, path, now, error, true) == 0)
    {
        wxMessageBox(utf8(error), title, wxOK | wxICON_WARNING, this);
        return;
    }
    fileTraffic_.update(now);
    sendCaption(false, dialog.caption());
    host_->flush();
    refreshSession();
    refreshFiles();
}

std::vector<PictureGear> MainFrame::pictureGears(bool broadcast, const std::string& peer, uint64_t nowMs) const
{
    std::vector<PictureGear> gears;
    const std::vector<link::ModeInfo>& offered = link_.modes();
    auto shortName = [this](const std::string& mode) {
        std::string name = gearshift_.shortName(mode);
        return name.empty() ? mode : name;
    };
    auto gearFor = [&](const link::ModeInfo& mode, const std::string& label, const std::string& sendMode) {
        PictureGear g;
        g.mode = mode;
        g.label = label;
        g.words = subst(tr("gear {0}"), {shortName(mode.name)});
        g.sendMode = sendMode;
        return g;
    };

    // The first, the one it starts with.
    if (broadcast)
    {
        // The gear in effect, Auto's or the one picked.
        std::string mode = broadcastMode();
        link::ModeInfo info = broadcast::findMode(offered, mode, link_.groupMode());
        if (info.valid())
        {
            std::string how = mode.empty() ? tr(", the group's mode")
                              : gearshift_.isAuto() && gearshift_.suggestion() && !gearshift_.snrFrom().empty()
                                  ? subst(tr(", Auto's for the weakest path ({0})"), {gearshift_.snrFrom()})
                                  : tr(", the gear in effect");
            gears.push_back(gearFor(info, shortName(info.name) + how, mode));
        }
    }
    else
    {
        // From how we have heard the far station over the last few minutes
        // (Jeff, 2026-10-27): the gear Auto would pick for that path.
        std::optional<broadcast::PathReport> path = stations_.pathFrom(peer, nowMs, picture::PATH_WINDOW_MS);
        if (path)
        {
            gearbox::Gearshift forPath = gearshift_;
            forPath.setPathSnr(path->dB, path->bursts, path->call);
            std::optional<gearbox::Gear> pick = forPath.suggestion();
            link::ModeInfo info = pick ? broadcast::findMode(offered, pick->mode) : link::ModeInfo();
            if (info.valid())
            {
                gears.push_back(gearFor(info,
                                        subst(trn("{0}, from how we hear {1} ({2}, {3} burst in 5 min)",
                                                  "{0}, from how we hear {1} ({2}, {3} bursts in 5 min)", path->bursts),
                                              {shortName(info.name), path->call, gearbox::formatDb(path->dB),
                                               std::to_string(path->bursts)}),
                                        std::string()));
            }
        }
        // Else the gear our data last went in, ACK bursts aside.
        if (gears.empty() && fileTraffic_.mode().valid())
            gears.push_back(gearFor(fileTraffic_.mode(),
                                    subst(tr("{0}, the gear the session sent in last"), {shortName(fileTraffic_.mode().name)}),
                                    std::string()));
    }
    if (gears.empty())
    {
        // Nothing known: the host picks. Planned for the slowest it offers,
        // the picture goes no slower.
        const std::vector<link::ModeInfo>& modes = offered.empty() ? link::knownModes() : offered;
        link::ModeInfo slowest;
        double rate = 0.0;
        for (const link::ModeInfo& m : modes)
        {
            if (!m.valid() || link::isAckMode(m.name) || !(m.secondsAtMax > 0)) continue;
            double r = (double)m.bytesPerCodeword * m.maxCodewords / m.secondsAtMax;
            if (slowest.valid() && r >= rate) continue;
            slowest = m;
            rate = r;
        }
        if (slowest.valid())
        {
            PictureGear g = gearFor(slowest,
                                    subst(broadcast ? tr("{0}, the slowest: the host picks")
                                                    : tr("{0}, the slowest: the path isn't known yet"),
                                          {shortName(slowest.name)}),
                                    std::string());
            g.words = subst(broadcast ? tr("the host's gear (planned for the slowest, {0})")
                                      : tr("a gear not known yet (planned for the slowest, {0})"),
                            {shortName(slowest.name)});
            gears.push_back(g);
        }
    }

    // Then every gear of the ladder the host offers, for the operator to
    // pick instead.
    const std::size_t firstPick = gears.size();
    for (const gearbox::Gear& gear : gearshift_.ladder())
    {
        link::ModeInfo info = broadcast::findMode(offered, gear.mode);
        if (!info.valid() || info.name != gear.mode) continue;
        gears.push_back(gearFor(info,
                                subst(tr("Gear {0} \xc2\xb7 {1} (needs about {2})"),
                                      {std::to_string(gear.number), shortName(gear.mode), gearbox::formatDb(gear.threshold)}),
                                gear.mode));
    }
    // No ladder (no thresholds yet, so the Gear button says "host"): the
    // modes data2g-host offers, slowest first, so a gear can still be
    // picked rather than the list sitting greyed on its one entry.
    if (gears.size() == firstPick)
    {
        const int maxWidthHz = gearshift_.narrowOnly() ? link::NARROW_MODE_MAX_HZ : 0;
        for (const link::ModeInfo& m : picture::pickableModes(offered, maxWidthHz))
        {
            const double bps =
                gearbox::payloadBitsPerSecond(m.bytesPerCodeword, m.maxCodewords, m.secondsAtOne, m.secondsAtMax);
            gears.push_back(gearFor(m, shortName(m.name) + " (" + gearbox::formatSpeed(bps) + ")",
                                    broadcast ? m.name : std::string()));
        }
    }
    return gears;
}

void MainFrame::updateBroadcastPictures(uint64_t nowMs)
{
    bool changed = false;
    for (const broadcast::BroadcastFile& f : broadcastFiles_.files(nowMs))
    {
        using State = broadcast::BroadcastFile::State;
        if (!f.picture) continue;
        // Theirs shows once it is being received: by itself up to 64 KB,
        // else once the operator presses Receive.
        if (f.state == State::Heard || f.state == State::Ignored) continue;
        std::string key = "b" + std::to_string(f.id);
        if (pictures_.settled(key)) continue;
        std::vector<uint8_t> bytes;
        if (!broadcastFiles_.pictureBytes(f.id, bytes)) continue;
        // Ours, and one saved, are whole; one that failed won't grow.
        bool final = f.outgoing || f.state == State::Saved || f.state == State::Failed;
        if (pictures_.update(key, bytes, f.size, nowMs, final))
        {
            changed = true;
            showInFrame(key);
        }
    }
    if (!changed) return;
    chat_.fileChanged();
    refreshMessages();
}

void MainFrame::updateSessionPictures(uint64_t nowMs)
{
    bool changed = false;
    for (const files::FileTransfer& t : sessionFiles_.transfers())
    {
        if (!t.picture) continue;
        std::string key = "s" + std::to_string(t.id);
        if (pictures_.settled(key)) continue;
        std::vector<uint8_t> bytes;
        if (!sessionFiles_.pictureBytes(t.id, bytes)) continue;
        if (pictures_.update(key, bytes, t.size, nowMs, t.outgoing || !t.live()))
        {
            changed = true;
            showInFrame(key);
        }
    }
    if (changed) sessionPage_->picturesChanged();
}

wxString MainFrame::pictureHtml(const std::string& key, const wxWindow* list, const wxString& href,
                                const wxString& stopHref)
{
    // Room for a 640-pixel picture's thumbnail beside the time.
    return pictures_.thumbHtml(key, list, PICTURE_THUMB_DIP, href, stopHref);
}

void MainFrame::viewPicture(const std::string& key, const wxString& title, const std::string& name)
{
    auto open = pictureFrames_.find(key);
    if (open != pictureFrames_.end())
    {
        open->second->Raise();
        return;
    }
    auto* frame = new PictureFrame(this, title, name, toolsOnTop_);
    pictureFrames_[key] = frame;
    frame->onClosed([this, key]() { pictureFrames_.erase(key); });
    showInFrame(key);
    frame->Show();
}

bool MainFrame::shelvePictureFile(const std::string& path)
{
    std::string key = "p" + path;
    if (pictures_.settled(key) && !pictures_.released(key)) return true;
    wxFile in(utf8(path));
    wxFileOffset length = in.IsOpened() ? in.Length() : 0;
    std::vector<uint8_t> bytes(length > 0 ? (size_t)length : 0);
    if (bytes.empty() || in.Read(bytes.data(), bytes.size()) != (ssize_t)bytes.size()) return false;
    if (pictures_.released(key))
    {
        // Only its thumbnail was kept: the picture itself, to view.
        ragtime::picture::Image image;
        std::string error;
        if (!decodePicture(bytes.data(), bytes.size(), image, error)) return false;
        pictures_.shelve(key, image, bytes.size());
        return true;
    }
    pictures_.update(key, bytes, bytes.size(), HostConnection::nowMs(), true);
    return true;
}

namespace
{
// How often the window looks for past pictures the reader has done.
constexpr int PICTURE_READ_POLL_MS = 100;
// A past picture's head, enough for its size.
constexpr size_t PICTURE_HEAD_BYTES = 512;
} // namespace

wxString MainFrame::pastPictureHtml(const std::string& path, const wxWindow* list, const wxString& href)
{
    // Read once: a file gone since is skipped, not read at every redraw.
    if (unreadablePictures_.count(path) != 0) return wxString();
    const std::string key = "p" + path;
    if (pictures_.settled(key))
    {
        wxString html = pictureHtml(key, list, href);
        // Its thumbnail made, the picture itself can wait on disk until it
        // is viewed: a long history holds thumbnails, not pictures.
        if (!html.empty() && pictureFrames_.count(key) == 0) pictures_.release(key);
        return html;
    }
    // Decoded on the reader's thread (a Cool-chic picture takes a while),
    // and meanwhile a box its thumbnail's size, so the row keeps its height.
    pictureReader_.read(path);
    if (!pictureTimer_.IsRunning()) pictureTimer_.Start(PICTURE_READ_POLL_MS);
    auto size = pictureSizes_.find(path);
    if (size == pictureSizes_.end())
    {
        std::pair<int, int> wh(0, 0);
        wxFile in(utf8(path));
        std::vector<uint8_t> head(PICTURE_HEAD_BYTES);
        ssize_t got = in.IsOpened() ? in.Read(head.data(), head.size()) : 0;
        if (got > 0) pictureSize(head.data(), (size_t)got, wh.first, wh.second);
        size = pictureSizes_.emplace(path, wh).first;
    }
    if (size->second.first <= 0) return wxString();
    return PictureShelf::blankHtml(size->second.first, size->second.second, list, PICTURE_THUMB_DIP);
}

void MainFrame::takeReadPictures()
{
    bool any = false;
    for (PictureReader::Done& done : pictureReader_.take())
    {
        if (done.ok) pictures_.shelve("p" + done.path, done.image, done.size);
        else unreadablePictures_.insert(done.path);
        any = true;
    }
    // The rows whose box becomes a picture are built again.
    if (any)
    {
        broadcast_->refreshVoices();
        sessionPage_->refreshVoices();
    }
    if (!pictureReader_.busy()) pictureTimer_.Stop();
}

void MainFrame::viewPictureFile(const std::string& path, const wxString& title)
{
    std::string key = "p" + path;
    if (!shelvePictureFile(path))
    {
        wxMessageBox(wxString::Format(_("%s can't be read."), utf8(path)), title, wxOK | wxICON_INFORMATION, this);
        return;
    }
    if (pictures_.find(key) == nullptr)
    {
        wxMessageBox(wxString::Format(_("%s isn't a picture Ragtime can show."), utf8(path)), title, wxOK | wxICON_INFORMATION, this);
        return;
    }
    viewPicture(key, title, std::string(wxFileName(utf8(path)).GetFullName().utf8_str()));
}

void MainFrame::showInFrame(const std::string& key)
{
    auto open = pictureFrames_.find(key);
    const PictureShelf::Shelved* shelved = pictures_.find(key);
    if (open == pictureFrames_.end() || shelved == nullptr) return;
    open->second->show(shelved->image, shelved->width, shelved->height, shelved->bytes, shelved->size);
}

//-------------------------------------------------------------------------
// Voice cards
//-------------------------------------------------------------------------

namespace
{
// The playhead moves this often while a clip plays.
constexpr int VOICE_TICK_MS = 150;
} // namespace

ragtime::audio::VoiceAudio& MainFrame::voiceAudio()
{
    if (!voiceAudio_)
    {
        voiceAudio_ = audio::makeVoiceAudio();
        // The devices change on the audio thread: the radio's cards seen
        // are remembered here, so they stay left out while the host is
        // stopped.
        audio::VoiceAudio* raw = voiceAudio_.get();
        voiceAudio_->start(
            [this, raw]() {
                CallAfter([this, raw]() {
                    if (voiceAudio_.get() != raw) return;
                    std::vector<std::string> before = loadVoiceRadioCards();
                    std::vector<std::string> now = voice::rememberRadio(before, raw->status().devices.radioNow);
                    if (now != before) saveVoiceRadioCards(now);
                });
            },
            loadVoiceRadioCards());
        applyVoicePrefs();
    }
    return *voiceAudio_;
}

void MainFrame::applyVoicePrefs()
{
    if (!voiceAudio_) return;
    voiceAudio_->chooseSpeaker(prefs_.voice.speaker);
    voiceAudio_->chooseMicrophone(prefs_.voice.microphone);
    voiceAudio_->setVolume(voiceGain(prefs_.voice.volumeDb));
}

bool MainFrame::sendVoice(const std::string& path, bool broadcast, std::string& why)
{
    uint64_t now = HostConnection::nowMs();
    if (prefs_.callsign.empty())
    {
        why = tr("Set your callsign first (Settings).");
        return false;
    }
    if (broadcast)
    {
        uint64_t id = broadcastFiles_.send(path, broadcastMode(), now, why, false, true);
        if (id == 0) return false;
        saveNewestItem(chat_.settings().callsign, chat_.newestItem());
        onBroadcastFiles();
        host_->flush();
        return true;
    }
    if (session_.phase() != session::SessionChat::Phase::Connected)
    {
        why = tr("Voice to one station goes in a session: call it first.");
        return false;
    }
    if (sessionFiles_.offer(session_.peer(), path, now, why, false, true) == 0) return false;
    fileTraffic_.update(now);
    host_->flush();
    refreshSession();
    refreshFiles();
    return true;
}

void MainFrame::setVoiceDeckOpen(bool open)
{
    voiceDeckOpen_ = open;
    if (!open) voiceQueue_.clearWaiting();
    redrawVoices();
}

void MainFrame::holdVoicePlayback(bool held)
{
    if (held)
    {
        double at = voicePlayer_ ? voicePlayer_->positionFrames(voiceAudio()) : -1.0;
        if (voiceQueue_.hold(at > 0 ? (uint32_t)at : 0) && voicePlayer_) voicePlayer_->stop(voiceAudio());
        redrawVoices();
        return;
    }
    startVoice(voiceQueue_.release());
    redrawVoices();
}

bool MainFrame::autoPlayVoice() const
{
    return voiceDeckOpen_ && loadBool(keys::PLAY_ARRIVING_VOICE, true);
}

void MainFrame::updateVoices(uint64_t nowMs)
{
    (void)nowMs;
    bool changed = false;
    std::vector<std::string> arrived;
    using BState = broadcast::BroadcastFile::State;
    for (const broadcast::BroadcastFile& f : broadcastFiles_.files(nowMs))
    {
        if (!f.voice) continue;
        const std::string key = "b" + std::to_string(f.id);
        if (!voices_.settled(key))
        {
            std::vector<uint8_t> bytes;
            std::vector<broadcast::BroadcastFiles::Hole> holes;
            if (broadcastFiles_.voiceBytes(f.id, bytes, holes))
            {
                std::vector<voice::ByteRange> missing;
                for (const auto& h : holes) missing.push_back(voice::ByteRange{h.begin, h.end});
                bool final = f.outgoing || f.state == BState::Saved || !f.live();
                changed = voices_.update(key, bytes, bytes.size(), bytes.size(), missing, final) || changed;
            }
        }
        if (!f.outgoing && f.state == BState::Saved) arrived.push_back(key);
    }
    using SState = files::FileTransfer::State;
    for (const files::FileTransfer& t : sessionFiles_.transfers())
    {
        if (!t.voice) continue;
        const std::string key = "s" + std::to_string(t.id);
        if (!voices_.settled(key))
        {
            std::vector<uint8_t> bytes;
            if (sessionFiles_.pictureBytes(t.id, bytes))
            {
                bool final = t.outgoing || !t.live();
                changed = voices_.update(key, bytes, t.size, bytes.size(), {}, final) || changed;
                // Playing as it arrives: more of it, or its end.
                if (voicePlayer_ && voicePlayer_->isArriving() && voicePlayer_->playing() == key)
                    voicePlayer_->arriving(key, bytes, t.size, final, nowMs);
            }
        }
        if (!t.outgoing && t.state == SState::Saved) arrived.push_back(key);
        // In a ragchew a clip can play while it comes: with the deck open it
        // takes its turn as soon as its first frames are in, not once it is
        // whole.
        else if (!t.outgoing && t.state == SState::Receiving && autoPlayVoice())
            arrived.push_back(key);
    }
    // Saved: whole, it can play. While the deck is open it plays by itself.
    for (const std::string& key : arrived)
    {
        const VoiceShelf::Shelved* s = voices_.find(key);
        if (s == nullptr || !s->playable()) continue;
        startVoice(voiceQueue_.arrived(key, autoPlayVoice()));
    }
    if (changed)
    {
        chat_.fileChanged();
        sessionPage_->picturesChanged();
    }
}

wxString MainFrame::voiceHtml(const std::string& key, const wxWindow* list, bool picked)
{
    if (key.empty()) return wxString();
    if (key[0] == 'p')
    {
        const std::string path = key.substr(1);
        if (unreadableVoices_.count(path) != 0) return wxString();
        if (!voices_.settled(key) && !voices_.shelveFile(path) && voices_.find(key) == nullptr)
        {
            unreadableVoices_.insert(path);
            return wxString();
        }
    }
    VoiceShelf::Look look;
    look.playing = voiceQueue_.playing() == key;
    look.paused = look.playing && voiceQueue_.paused();
    look.waiting = voiceQueue_.waiting(key);
    if (look.playing && voicePlayer_ && voicePlayer_->playing() == key)
    {
        look.playheadFrame = voicePlayer_->positionFrames(voiceAudio());
        look.startsIn = voicePlayer_->startsIn(HostConnection::nowMs());
        if (look.startsIn >= 0) look.playheadFrame = -1.0;
    }
    // A session clip coming to us: the stop sign, as on a picture.
    if (const std::optional<files::FileTransfer> t = arrivingVoice(key))
        look.stopHref = wxString::Format("enough:%llu", (unsigned long long)t->id);
    return voices_.cardHtml(key, list, look, picked);
}

void MainFrame::voiceAction(const std::string& key, const std::string& href)
{
    // "voice:<action>:<frame>"
    const size_t a = href.find(':');
    const size_t b = href.find(':', a == std::string::npos ? a : a + 1);
    if (a == std::string::npos || b == std::string::npos) return;
    const std::string action = href.substr(a + 1, b - a - 1);
    unsigned long frame = 0;
    try
    {
        frame = std::stoul(href.substr(b + 1));
    }
    catch (...)
    {
        frame = 0;
    }
    if (action == "stop")
    {
        voiceQueue_.stop();
        if (voicePlayer_) voicePlayer_->stop(voiceAudio());
        redrawVoices();
        return;
    }
    if (action == "wav")
    {
        saveVoiceAsWav(key);
        return;
    }
    if (action != "play" && action != "seek") return;
    if (!voiceCodecReady(_("Play the voice message"))) return;
    if (key[0] == 'p') voices_.shelveFile(key.substr(1));
    startVoice(voiceQueue_.play(key, (uint32_t)frame));
    redrawVoices();
}

void MainFrame::startVoice(const std::optional<voice::PlayQueue::Start>& start)
{
    // A clip that can't play is passed over, and the next tried, a few at
    // most so a run of bad ones can't loop.
    std::optional<voice::PlayQueue::Start> next = start;
    for (int tries = 0; next && tries < 8; tries++)
    {
        const VoiceShelf::Shelved* s = voices_.find(next->key);
        std::string why;
        if (!voicePlayer_)
        {
            voicePlayer_ = std::make_unique<VoicePlayer>(
                [this](std::function<void()> fn) { CallAfter(std::move(fn)); },
                [this](const std::string& key, bool played) { voiceDone(key, played); });
        }
        if (startArrivingVoice(next->key, next->fromFrame, why))
        {
            noteVoice("plays " + next->key + " as it arrives");
            voiceTimer_.Start(VOICE_TICK_MS);
            return;
        }
        if (why.empty() && s != nullptr && s->playable()
            && voicePlayer_->play(voiceAudio(), next->key, s->clip, next->fromFrame, HostConnection::nowMs(), why))
        {
            noteVoice("plays " + next->key + " (" + clipLength(s->clip.seconds()) + ")");
            voiceTimer_.Start(VOICE_TICK_MS);
            return;
        }
        if (why.empty()) why = tr("Nothing of it to play yet.");
        note_ = subst(tr("Voice message: {0}"), {why});
        showStatus();
        next = voiceQueue_.finished(next->key);
    }
}

bool MainFrame::voiceCodecReady(const wxString& title)
{
    std::string why;
    if (VoicePlayer::canDecode(why)) return true;
    note_ = subst(tr("Voice messages can't play: {0}"), {why});
    showStatus();
    wxMessageBox(_("Voice messages need sotto, the voice codec, and Ragtime couldn't load it:") + "\n\n" + utf8(why), title,
                 wxOK | wxICON_WARNING, this);
    return false;
}

void MainFrame::saveVoiceAsWav(const std::string& key)
{
    if (!voiceCodecReady(_("Save as WAV"))) return;
    // The clip as it stands: whole, or what came of it, lost frames
    // covered as sotto covers them.
    if (key.size() > 1 && key[0] == 'p') voices_.shelveFile(key.substr(1));
    const VoiceShelf::Shelved* s = voices_.find(key);
    if (s == nullptr || !s->playable())
    {
        note_ = tr("Save as WAV: nothing of that voice message can play yet.");
        showStatus();
        return;
    }
    std::unique_ptr<voice::SottoDecoder> decoder = voice::Sotto::library().decoder(s->clip.codec);
    if (!decoder)
    {
        note_ = tr("Save as WAV: libsotto couldn't make a decoder.");
        showStatus();
        return;
    }
    // Named after the clip's file where it has one.
    wxString name = "voice";
    if (key[0] == 'p')
        name = wxFileName(utf8(key.substr(1))).GetName();
    else if (key[0] == 's' || key[0] == 'b')
    {
        uint64_t id = 0;
        try
        {
            id = std::stoull(key.substr(1));
        }
        catch (...)
        {
            id = 0;
        }
        if (key[0] == 's')
        {
            for (const files::FileTransfer& t : sessionFiles_.transfers())
                if (t.id == id) name = wxFileName(utf8(t.name)).GetName();
        }
        else
        {
            for (const broadcast::BroadcastFile& f : broadcastFiles_.files(HostConnection::nowMs()))
                if (f.id == id) name = wxFileName(utf8(f.name)).GetName();
        }
    }
    wxFileDialog dialog(this, _("Save the voice message as WAV"), wxString(), name + ".wav", _("WAV files (*.wav)|*.wav"),
                        wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (dialog.ShowModal() != wxID_OK) return;
    std::vector<voice::SottoFrame> frames(s->clip.frames.begin(), s->clip.frames.end());
    const std::vector<uint8_t> wav = voice::wavFile(decoder->decodeClip(frames, s->clip.good), voice::SOTTO_RATE);
    wxFile out;
    if (!out.Create(dialog.GetPath(), true) || out.Write(wav.data(), wav.size()) != wav.size())
    {
        note_ = subst(tr("Save as WAV: couldn't write {0}"), {std::string(dialog.GetPath().utf8_str())});
        showStatus();
        return;
    }
    note_ = subst(tr("Saved the voice message as {0}"), {std::string(dialog.GetPath().utf8_str())});
    showStatus();
}

std::optional<files::FileTransfer> MainFrame::arrivingVoice(const std::string& key) const
{
    if (key.size() < 2 || key[0] != 's') return std::nullopt;
    uint64_t id = 0;
    try
    {
        id = std::stoull(key.substr(1));
    }
    catch (...)
    {
        return std::nullopt;
    }
    for (const files::FileTransfer& t : sessionFiles_.transfers())
        if (t.id == id && t.voice && !t.outgoing && t.state == files::FileTransfer::State::Receiving) return t;
    return std::nullopt;
}

bool MainFrame::startArrivingVoice(const std::string& key, uint32_t fromFrame, std::string& why)
{
    const std::optional<files::FileTransfer> t = arrivingVoice(key);
    if (!t || !voicePlayer_) return false;
    std::vector<uint8_t> bytes;
    if (!sessionFiles_.pictureBytes(t->id, bytes)) return false;
    // A first guess at how the bytes will come, until the player sees for
    // itself: the transfer's own rate so far, else the session mode's; and
    // a burst of the mode with the far end's turn after (its ACK burst
    // and two turns, about 4 s).
    const link::ModeInfo& mode = fileTraffic_.mode();
    const double measured = fileTraffic_.row(*t, HostConnection::nowMs()).bytesPerSecond;
    const double rate = measured > 0 ? measured : picture::sessionBytesPerSecond(mode, 0.0);
    const double gap = mode.valid() ? mode.secondsAtMax + 4.0 : 0.0;
    return voicePlayer_->playArriving(voiceAudio(), key, bytes, t->size, fromFrame, rate, gap,
                                      HostConnection::nowMs(), why);
}

void MainFrame::voiceDone(const std::string& key, bool played)
{
    // How it ended, for the flight recorder: the speaker's word, or the
    // clock's.
    using Ending = VoicePlayer::Ending;
    const Ending how = voicePlayer_ ? voicePlayer_->ending() : Ending::Heard;
    switch (how)
    {
        case Ending::Heard:
            noteVoice(key + " heard to its end");
            break;
        case Ending::Stopped:
            noteVoice(key + " stopped");
            break;
        case Ending::ByClock:
            noteVoice(key + " ended by the clock: every sample went to the speaker, which never said it had "
                            "played them");
            break;
        case Ending::Stalled:
        {
            const audio::VoiceStatus st = voiceAudio().status();
            const std::string speaker = st.speaker.usable() ? voice::label(st.speaker.node) : std::string();
            noteVoice(key + " stopped: the speaker" + (speaker.empty() ? "" : " (" + speaker + ")")
                      + " took no sound for " + std::to_string(voice::PlayWatch::STALL_MS / 1000) + " s");
            note_ = speaker.empty() ? tr("Voice message: the speaker stopped taking sound, so it stopped.")
                                    : subst(tr("Voice message: the speaker ({0}) stopped taking sound, so it stopped."),
                                            {speaker});
            showStatus();
            break;
        }
    }
    // Stopped for Push to talk: it carries on at release.
    if (voiceQueue_.held() && voiceQueue_.playing() == key)
    {
        redrawVoices();
        return;
    }
    if (played)
    {
        startVoice(voiceQueue_.finished(key));
    }
    else if (voiceQueue_.playing() == key)
    {
        // Replaced from outside (the deck's Monitor) or the speaker failed:
        // it stops, and the queue waits for the next arrival or a click.
        voiceQueue_.forget(key);
    }
    redrawVoices();
}

void MainFrame::redrawVoices()
{
    broadcast_->refreshVoices();
    sessionPage_->refreshVoices();
    filesPage_->showPlaying();
    // The ticks stop with the last clip; one more redraw takes the
    // playhead away.
    if (voiceQueue_.playing().empty() || voiceQueue_.paused()) voiceTimer_.Stop();
}

void MainFrame::saveBroadcastState()
{
    broadcast::Seals::Chain chain = seals_.chain();
    if (chain.number == savedSeal_) return;
    savedSeal_ = chain.number;
    saveSealChain(chat_.settings().callsign, chain);
    saveNewestItem(chat_.settings().callsign, chat_.newestItem());
}

//-------------------------------------------------------------------------
// The gearshift
//-------------------------------------------------------------------------

void MainFrame::loadGearshift()
{
    ::loadGearshift(gearshift_);
    showGear();
}

void MainFrame::showGearshift()
{
    if (gearDialog_)
    {
        gearDialog_->Raise();
        return;
    }
    // Modeless, so the chat stays in use beside it; above the main window
    // only with View > Keep tool windows on top.
    gearDialog_ = new GearshiftDialog(this, toolsOnTop_, gearshift_, [this]() { gearChanged(); },
                                      [this]() {
                                          gearDialog_ = nullptr;
                                          watchFilter();
                                      },
                                      [this]() {
                                          BandNoise noise;
                                          noise.reads = rig_->readsNoise();
                                          noise.dbOverS9 = rig_->noiseDb();
                                          noise.filterHz = filterWidthHz();
                                          return noise;
                                      });
    // The S-meter axis reads across the rig's filter: read it while the
    // gearshift is open, as while the Ear is.
    watchFilter();
    gearDialog_->Show();
}

void MainFrame::watchFilter()
{
    if (!rig_) return;
    rig_->setFilterWatch(ear_ != nullptr || filterEdit_.changed() || (gearDialog_ != nullptr && rig_->readsNoise()));
}

std::optional<double> MainFrame::filterWidthHz() const
{
    // The width the S-meter reads across: the rig's, narrowed by its twin
    // PBT as the Ear draws it (with Calibrate's model, if there is one).
    const std::optional<radio::RigFilter> f = rig_->filter();
    if (!f || f->widthHz <= 0 || ear::fmMode(f->mode)) return std::nullopt;
    const ear::KnobModel model = loadEarCalibration(rig_->rigKey(), f->mode, ear::calibrationWidth(*f))
                                     .value_or(ear::KnobModel::about(0, *f));
    const double width = ear::spanOf(*f, model).width();
    if (width <= 0) return std::nullopt;
    return width;
}

void MainFrame::gearChanged()
{
    // The gearshift's width only picks the modes gears come from; it never
    // limits data2g-host. That is the 500 Hz switch's job (setNarrow).
    saveGearshift(gearshift_);
    showGear();
}

void MainFrame::adoptGear(const std::string& mode)
{
    // The gear a station's line came in (Data2G PR #455), picked as the
    // gearshift's Any mode picks one: Auto goes off, and the choice holds
    // until another gear is picked.
    const std::string name = gearshift_.shortName(mode);
    const link::ModeInfo* info = nullptr;
    for (const link::ModeInfo& m : link_.modes())
    {
        if (m.name == mode) info = &m;
    }
    if (info == nullptr)
    {
        note_ = subst(tr("data2g-host doesn't offer {0} ({1}), so we can't send in it"), {name, mode});
        showStatus();
        return;
    }
    if (gearshift_.narrowOnly() && info->bandwidthHz > 500)
    {
        note_ = subst(tr("{0} is {1} Hz wide: turn off the 500 Hz switch to send in it"),
                      {name, std::to_string(info->bandwidthHz)});
        showStatus();
        return;
    }
    // The gearshift's width only picks the modes gears come from: widen it
    // to take this one.
    if (info->bandwidthHz > gearbox::widthCapHz(gearshift_.width()))
    {
        for (gearbox::Width w : gearbox::ALL_WIDTHS)
        {
            if (gearbox::widthCapHz(w) >= info->bandwidthHz || w == gearbox::Width::Hz2400)
            {
                gearshift_.setWidth(w);
                break;
            }
        }
    }
    const bool inEffect = gearshift_.selectMode(mode);
    gearChanged();
    note_ = inEffect ? subst(tr("Sending in {0} from now on (Auto is off)"), {name})
                     : subst(tr("{0} isn't on the gearshift's map, so broadcasts stay in the gear they were in"), {name});
    showStatus();
}

void MainFrame::showGear()
{
    if (link_.plainKiss())
    {
        broadcast_->setGearLabel("modem", _("This modem isn't data2g-host: it sends in its own mode, set on the "
                                          "modem itself. Ragtime has no gears for it."));
        if (gearDialog_) gearDialog_->follow();
        return;
    }
    std::optional<gearbox::Gear> gear = gearshift_.current();
    const wxString width = " " + wxString::Format(_("Up to %s. Opens the gearshift: speed, width and path."),
                                                  gearbox::widthLabel(gearshift_.effectiveWidth()));
    if (!gear)
    {
        broadcast_->setGearLabel("host", _("No gears yet: the gearshift says why. Until then broadcasts go in "
                                           "the group's mode as data2g-host has it.") + width);
        if (gearDialog_) gearDialog_->follow();
        return;
    }
    wxString tip = wxString::Format(_("Gear %s: %s, needs %s on a %s path."),
                                    gear->name.empty() ? utf8(gear->mode)
                                                       : wxString::Format(_("%s, Data2G's %s"), utf8(gear->name), utf8(gear->mode)),
                                    utf8(gearbox::formatSpeed(gear->bitsPerSecond)), utf8(gearbox::formatDb(gear->threshold)),
                                    wxGetTranslation(gearbox::pathLabel(gearshift_.path())))
                   + width;
    if (!link_.modes().empty() && broadcastMode().empty())
        tip += " " + _("data2g-host doesn't offer this mode, so broadcasts go in the group's mode.");
    broadcast_->setGearLabel(utf8(gear->name.empty() ? gear->mode : gear->name), tip, gear->bitsPerSecond);
    if (gearDialog_) gearDialog_->follow();
}

void MainFrame::updatePathSnr(uint64_t nowMs)
{
    std::optional<broadcast::PathReport> path = stations_.weakestPath(nowMs);
    std::optional<double> dB = path ? std::optional<double>(path->dB) : std::nullopt;
    size_t bursts = path ? path->bursts : 0;
    std::string from = path ? path->call : std::string();
    if (dB == gearshift_.pathSnr() && bursts == gearshift_.snrBursts() && from == gearshift_.snrFrom()) return;
    gearshift_.setPathSnr(dB, bursts, from);
    showGear();
}

void MainFrame::setEar(bool open)
{
    if (open && ear_ == nullptr)
    {
        // The filter, set from the Ear: only with the box ticked (RigControl
        // checks), noted in the flight recorder.
        auto write = [this](const radio::RigFilter& f, const std::string& why) { setRigFilter(f, why); };
        ear_ = new EarFrame(this, filterEdit_, write, [this] {
            ear_ = nullptr;
            // Still read while Ragtime has changed the filter, so a new
            // mode on the rig drops what it would put back on quitting.
            watchFilter();
            bar_->setEarOpen(false);
            GetMenuBar()->Check(ID_EAR, false);
        }, toolsOnTop_);
        ear_->setHost(prefs_.host, prefs_.commandPort);
        ear_->setNarrow(gearshift_.narrowOnly());
        ear_->setTransmitting(bar_->tx->isOn());
        // The rig's filter, read between bursts while the Ear is open.
        rig_->setFilterWatch(true);
        ear_->setRig([this] {
            EarRig r;
            if (prefs_.rig.source != radio::RigSource::None) r.via = rig_->meterPath();
            r.filter = rig_->filter();
            if (rig_->readsNoise()) r.noiseDb = rig_->noiseDb();
            r.allowed = prefs_.rig.source != radio::RigSource::None && prefs_.rig.earFilters;
            r.canSet = rig_->canSetFilter();
            r.problem = rig_->filterProblem();
            r.key = rig_->rigKey();
            return r;
        });
        ear_->CentreOnParent();
        ear_->Show();
    }
    else if (open)
    {
        ear_->Raise();
    }
    else if (ear_ != nullptr)
    {
        ear_->Close();
    }
    bar_->setEarOpen(ear_ != nullptr);
    GetMenuBar()->Check(ID_EAR, ear_ != nullptr);
}

void MainFrame::setVoiceDeck(bool open)
{
    if (open && voiceDeck_ == nullptr)
    {
        VoiceDeckHooks hooks;
        hooks.audio = [this]() -> audio::VoiceAudio& { return voiceAudio(); };
        hooks.target = [this]() { return deckTarget(); };
        hooks.send = [this](const std::vector<uint8_t>& sot, bool broadcast, std::string& error) {
            return keepAndSendVoice(sot, broadcast, error);
        };
        hooks.clipAir = [this](const std::string& path) { return clipAir(path); };
        hooks.holdPlayback = [this](bool hold) { holdVoicePlayback(hold); };
        hooks.onClosed = [this]() {
            voiceDeck_ = nullptr;
            setVoiceDeckOpen(false);
            broadcast_->setVoiceDeckLit(false);
            sessionPage_->setVoiceDeckLit(false);
            GetMenuBar()->Check(ID_VOICE_DECK, false);
        };
        voiceDeck_ = new VoiceDeck(this, std::move(hooks), toolsOnTop_);
        setVoiceDeckOpen(true);
        voiceDeck_->CentreOnParent();
        voiceDeck_->Show();
    }
    else if (open)
    {
        voiceDeck_->Raise();
    }
    else if (voiceDeck_ != nullptr)
    {
        voiceDeck_->Close();
    }
    broadcast_->setVoiceDeckLit(voiceDeck_ != nullptr);
    sessionPage_->setVoiceDeckLit(voiceDeck_ != nullptr);
    GetMenuBar()->Check(ID_VOICE_DECK, voiceDeck_ != nullptr);
}

DeckTarget MainFrame::deckTarget() const
{
    DeckTarget t;
    t.callsign = prefs_.callsign;
    uint64_t now = HostConnection::nowMs();
    // The gears a picture would be planned for are the voice's too: on D2G
    // the gear in effect, in a session the one for the far station's path.
    std::vector<PictureGear> net = pictureGears(true, "", now);
    if (!net.empty())
    {
        t.broadcastMode = net.front().mode;
        t.broadcastGear = net.front().words;
    }
    if (session_.phase() == session::SessionChat::Phase::Connected)
    {
        t.peer = session_.peer();
        std::vector<PictureGear> one = pictureGears(false, t.peer, now);
        if (!one.empty())
        {
            t.sessionMode = one.front().mode;
            t.sessionGear = one.front().words;
            t.sessionBytesPerSecond = picture::sessionBytesPerSecond(t.sessionMode, 0.0);
        }
    }
    return t;
}

std::string MainFrame::keepAndSendVoice(const std::vector<uint8_t>& sot, bool broadcast, std::string& error)
{
    // Kept as it goes, each clip in a folder of its own named by the time,
    // as pictures are: what repairs and a re-send are made from.
    wxDateTime when = wxDateTime::Now().ToUTC();
    wxString stamp = when.Format("%Y%m%d-%H%M%S");
    wxFileName dir = wxFileName::DirName(utf8(sentVoiceDir()));
    dir.AppendDir(stamp);
    for (int n = 2; dir.DirExists(); n++)
    {
        dir.RemoveLastDir();
        dir.AppendDir(stamp + wxString::Format("-%d", n));
    }
    std::string folder = std::string(dir.GetPath().utf8_str());
    wxFileName::Mkdir(utf8(folder), wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);
    std::string name = "voice-" + std::string(stamp.utf8_str()) + ".sot";
    std::string path = files::utf8FromPath(files::freeSavePath(files::pathFromUtf8(folder), name));
    {
        wxFile out;
        if (!out.Create(utf8(path), true) || out.Write(sot.data(), sot.size()) != sot.size())
        {
            error = subst(tr("The clip couldn't be kept in {0}"), {folder});
            return std::string();
        }
    }
    if (!sendVoice(path, broadcast, error)) return std::string();
    if (broadcast) tabs_->SetSelection(TAB_BROADCAST);
    refreshFiles();
    return path;
}

deck::ClipAir MainFrame::clipAir(const std::string& path) const
{
    uint64_t now = HostConnection::nowMs();
    for (const broadcast::BroadcastFile& f : broadcastFiles_.files(now))
    {
        if (!f.outgoing || f.path != path) continue;
        using S = broadcast::BroadcastFile::State;
        if (f.state == S::Sending) return f.held == 0 ? deck::ClipAir::Queued : deck::ClipAir::Sending;
        return deck::ClipAir::Sent;
    }
    for (const files::FileTransfer& t : sessionFiles_.transfers(now))
    {
        if (!t.outgoing || t.path != path) continue;
        using S = files::FileTransfer::State;
        if (t.state == S::Waiting || t.state == S::Offered) return deck::ClipAir::Queued;
        if (t.state == S::Sending) return t.handed == 0 ? deck::ClipAir::Queued : deck::ClipAir::Sending;
        return deck::ClipAir::Sent;
    }
    return deck::ClipAir::None;
}

void MainFrame::setNarrow(bool narrow)
{
    gearshift_.setNarrowOnly(narrow);
    saveBool(keys::NARROW_ONLY, narrow);
    link_.setNarrow(narrow, HostConnection::nowMs());
    bar_->setNarrow(narrow);
    if (ear_) ear_->setNarrow(narrow);
    GetMenuBar()->Check(ID_NARROW, narrow);
    saveGearshift(gearshift_);
    showGear();
    if (host_) host_->flush();
}

void MainFrame::setSealChat(bool on)
{
    prefs_.sealChat = on;
    saveStationPrefs(prefs_);
    seals_.setSealText(on);
    GetMenuBar()->Check(ID_SEAL_CHAT, on);
}

//-------------------------------------------------------------------------
// The desktop seat
//-------------------------------------------------------------------------

void MainFrame::applySeat()
{
    if (!seat_) return;
    const std::string call = protocol::normalCallsign(prefs_.callsign);
    if (!prefs_.seatOn || call.empty())
    {
        if (seat_->running()) seat_->stop();
        return;
    }
    if (seat_->running() && seat_->port() == prefs_.seatPort) return;
    std::string why;
    if (!seat_->start(prefs_.seatPort, call, why))
    {
        note_ = subst(tr("Phones can't sit here: {0}"), {why});
        showStatus();
    }
}

void MainFrame::applyControl()
{
#ifndef _WIN32
    // RAGTIME_CONTROL_SOCKET wins over the box: 0 keeps it shut, 1 opens it
    // where it goes by default, and anything else is the path to open it at.
    const char* env = std::getenv("RAGTIME_CONTROL_SOCKET");
    const std::string forced = env ? env : "";
    const bool on = forced.empty() ? prefs_.controlSocketOn : forced != "0";
    const std::string path = forced.empty() || forced == "0" || forced == "1" ? ControlSocket::defaultPath() : forced;
    if (!on)
    {
        control_.reset();
        return;
    }
    if (control_ && control_->path() == path) return;
    control_.reset();
    auto socket = std::make_unique<ControlSocket>(
        this, [this](const plugin::Message& request) { return controlCommand(request); });
    std::string why;
    if (!socket->start(path, why))
    {
        note_ = subst(tr("ragtimectl can't reach Ragtime: {0}"), {why});
        showStatus();
        return;
    }
    control_ = std::move(socket);
#endif
}

void MainFrame::showPhones()
{
    PhonesDialog dialog(this, seat_.get());
    dialog.ShowModal();
}

client::Rig MainFrame::deskRig()
{
    client::Rig rig;
    if (std::optional<uint64_t> hz = rig_->dialHz()) rig.dialHz = *hz;
    rig.canTune = rig_->canTune();
    rig.hasTuner = rig_->hasTuner();
    rig.tunerRefusal = rig.hasTuner ? tunerRefusal() : std::string();
    rig.receiveOnly = held_;
    rig.receiveOnlyWhy = heldWhy_;
    rig.swrTripped = rig_->swrTripped();
    rig.swrTrip = rig_->tripText();
    if (const auto& last = rig_->meters().last()) rig.swr = last->swrPeak;
    rig.autoAlc = autoAlc_.enabled();
    rig.txLevelDb = link_.txPower();
    return rig;
}

std::string MainFrame::deskSnapshot(uint64_t now)
{
    const client::Rig rig = deskRig();
    const std::optional<std::string> hot = dialMenu_->text();
    return client::snapshot({link_, chat_, session_, stations_, sessionFiles_, broadcastFiles_, fileTraffic_, history_,
                             gearshift_, sessionFileLines_, false, &rig, hot ? &*hot : nullptr},
                            now);
}

std::vector<uint8_t> MainFrame::deskLiveBytes(const std::string& key)
{
    return client::livePictureBytes(sessionFiles_, broadcastFiles_, key);
}

std::string MainFrame::deskUploadFolder() { return seatUploadsDir(); }

bool MainFrame::deskAction(const std::string& name, const std::string& value, uint64_t now, std::string& error)
{
    // What a seated phone asks for, done as the window's own buttons do it
    // but with no question in a box: the operator is at the phone.
    using Phase = session::SessionChat::Phase;
    if (prefs_.callsign.empty())
    {
        error = "This Ragtime has no callsign yet";
        return false;
    }
    if (name == "broadcast") return link_.groupOpen() && sendTyped(value);
    if (name == "session")
    {
        if (session_.send(value, now) == 0) return false;
        host_->flush();
        refreshSession();
        return true;
    }
    if (name == "call")
    {
        const std::string them = protocol::normalCallsign(value);
        if (them.empty()) throw std::invalid_argument("Enter a callsign of 1–10 letters, digits, / or -");
        if (session_.active())
        {
            error = session_.peer() == them ? std::string() : "Leave the ragchew with " + session_.peer() + " first";
            return session_.peer() == them;
        }
        if (held_)
        {
            error = "Receive only: " + heldWhy_;
            return false;
        }
        if (!canCall())
        {
            error = "data2g-host isn't connected";
            return false;
        }
        if (!session_.call(them, now)) return false;
        onSessionEvents();
        host_->flush();
        refreshSession();
        return true;
    }
    if (name == "leave" || name == "abort")
    {
        if (!session_.active())
        {
            error = "Not in a ragchew";
            return false;
        }
        const bool ok = name == "leave" ? session_.leave(now) : session_.leaveNow(now);
        host_->flush();
        refreshSession();
        return ok;
    }
    if (name == "pause")
    {
        setPaused(value == "true");
        return true;
    }
    if (name == "narrow")
    {
        setNarrow(value == "true");
        return true;
    }
    if (name == "checkin")
    {
        if (!link_.groupOpen()) return false;
        error = checkIn();
        return error.empty();
    }
    if (name == "qsy")
    {
        // The dial in Hz, as the hot frequencies pick it, with the
        // bandwidth of the one picked: the radio stays the source of
        // truth, and the snapshot's dial is what it reads back.
        const std::optional<client::QsyAsk> ask = client::qsyAsk(value);
        if (!ask) throw std::invalid_argument("qsy takes the dial in Hz, as 7110000, and 500 or wide after it");
        if (!rig_->canTune())
        {
            error = "Ragtime can't change the rig's frequency now";
            return false;
        }
        // Announced as a pick on the dial would be (QRT and QSY): with
        // Settings > Station's QSY offer on, the QSY goes on this
        // frequency first and the rig tunes once it has gone. The phone
        // has no question to put, so the setting is its answer.
        qsyTo(ask->hz, ask->narrow, "desk", prefs_.askQsy);
        return true;
    }
    if (name == "hot-list")
    {
        // The hot frequencies' file, edited on the phone and sent back whole.
        if (!dialMenu_->save(value, error)) return false;
        host_->recorder().note("Hot frequencies edited (desk)", now);
        return true;
    }
    if (name == "auto-alc")
    {
        const bool on = value == "true";
        bar_->autoAlc->SetValue(on);
        setAutoAlc(on);
        return true;
    }
    if (name == "atu-tune")
    {
        // The rig's antenna tuner, as the Tune button by the Ear starts it.
        return startTuner(error);
    }
    if (name == "clear-trip")
    {
        // Settings > Clear the SWR trip without its box: whoever asks at
        // the desk has checked the antenna.
        if (!rig_->swrTripped())
        {
            error = "There is no SWR trip to clear";
            return false;
        }
        clearSwrTripNow("desk");
        return true;
    }
    if (name == "gear" || name.compare(0, 5, "gear-") == 0)
    {
        const bool ok = client::gearAction(gearshift_, name, value);
        if (ok) gearChanged();
        return ok;
    }
    const std::string path = client::wire::sentPath(name, value);
    if (!path.empty())
    {
        // An upload of the phone's: sent as the window sends a file, a
        // picture (coded on the phone) or a voice message.
        const bool picture = name.compare(0, 8, "picture-") == 0, voice = name.compare(0, 6, "voice-") == 0;
        if (name.find("-broadcast") != std::string::npos)
        {
            if (!link_.groupOpen()) return false;
            if (broadcastFiles_.send(path, broadcastMode(), now, error, picture, voice) == 0) return false;
            saveNewestItem(chat_.settings().callsign, chat_.newestItem());
            onBroadcastFiles();
            host_->flush();
            refreshFiles();
            return true;
        }
        const std::string peer = value.substr(0, value.find('\0'));
        if (session_.phase() != Phase::Connected || session_.peer() != peer)
        {
            error = "Call " + peer + " before sending it a file";
            return false;
        }
        if (sessionFiles_.offer(peer, path, now, error, picture, voice) == 0) return false;
        fileTraffic_.update(now);
        host_->flush();
        refreshSession();
        refreshFiles();
        return true;
    }
    if (name.compare(0, 5, "file-") == 0)
    {
        client::FileEngines engines{sessionFiles_, broadcastFiles_, history_, fileTraffic_, session_, prefs_.receivedFolder};
        const bool ok = client::keyedFileAction(engines, name, value, now, error);
        onBroadcastFiles();
        saveFilesLog(false);
        host_->flush();
        refreshSession();
        refreshFiles();
        return ok;
    }
    throw std::invalid_argument("Unknown action");
}

//-------------------------------------------------------------------------
// Globus and the dividers
//-------------------------------------------------------------------------

void MainFrame::rememberDividers()
{
    if (outer_->IsSplit())
    {
        int left = outer_->GetSashPosition();
        if (globusOn_)
            listWidth_ = left;
        else
            tableWidth_ = left;
    }
    if (inner_->IsSplit()) globusWidth_ = std::max(MIN_PANE, inner_->GetClientSize().x - inner_->GetSashPosition());
    if (left_->IsSplit()) recentHeight_ = std::max(MIN_PANE, left_->GetClientSize().y - left_->GetSashPosition());
}

void MainFrame::setGlobus(bool on)
{
    rememberDividers();
    globusOn_ = on;
    if (on && !inner_->IsSplit())
    {
        globus_->Show();
        inner_->SplitVertically(middle_, globus_, -globusWidth_);
    }
    else if (!on && inner_->IsSplit())
    {
        inner_->Unsplit(globus_);
    }
    globus_->showGlobe(true);
    tabToggle_->setOn(false);
    tabToggle_->Show(!on);
    stationList_->setNarrow(on);
    outer_->SetSashPosition(on ? listWidth_ : tableWidth_);
    GetMenuBar()->Check(ID_GLOBUS, on);
    saveBool(keys::GLOBUS, on);
    placeTabToggle();
}

void MainFrame::placeTabToggle()
{
    if (!tabToggle_->IsShown()) return;
    // The strip is the notebook's height above its pages.
    wxWindow* page = tabs_->GetCurrentPage();
    int strip = page ? page->GetPosition().y : 0;
    if (strip <= 0) strip = tabToggle_->GetBestSize().y + 8;
    wxSize size = tabToggle_->GetBestSize();
    int x = middle_->GetClientSize().x - size.x - FromDIP(6);
    int y = std::max(0, (strip - size.y) / 2);
    tabToggle_->SetSize(x, y, size.x, size.y);
    tabToggle_->Raise();
}

//-------------------------------------------------------------------------
// The radio: the dial, receive only, the path log and the watch list
//-------------------------------------------------------------------------

void MainFrame::applyRadioPrefs()
{
    rig_->apply(prefs_.rig);
    applySendGuard();
    showDial();
}

void MainFrame::setRigFilter(const radio::RigFilter& f, const std::string& why)
{
    std::string said = "rig filter set " + f.mode + " " + std::to_string(f.widthHz) + " Hz";
    if (f.pbtIn) said += " PBT_IN " + radio::pbtText(*f.pbtIn);
    if (f.pbtOut) said += " PBT_OUT " + radio::pbtText(*f.pbtOut);
    if (f.ifShiftHz) said += " " + radio::ifShiftText(f);
    if (f.notchOn) said += " " + radio::notchText(f);
    host_->recorder().note(said + " (" + why + ")", HostConnection::nowMs());
    rig_->setFilter(f);
}

void MainFrame::onDial()
{
    // The rig's filter, read while the Ear is open, for the flight recorder.
    const std::optional<radio::RigFilter> filter = rig_->filter();
    std::string said;
    if (filter)
    {
        said = "rig filter " + filter->mode + " " + std::to_string(filter->widthHz) + " Hz";
        if (filter->pbtIn) said += " PBT_IN " + radio::pbtText(*filter->pbtIn);
        if (filter->pbtOut) said += " PBT_OUT " + radio::pbtText(*filter->pbtOut);
        if (filter->ifShiftHz) said += " " + radio::ifShiftText(*filter);
        if (filter->notchOn) said += " " + radio::notchText(*filter);
        // While the Ear is open its filter bar hands on each new reading.
        // Here, with every dial update, the last reading would come again
        // after a write until the rig is read back, and look like the
        // change undone (Jeff, 2026-10-26: edges that "snap back").
        // Read for the gearshift alone, it is not the Ear's to note.
        if (!ear_ && filterEdit_.changed()) filterEdit_.seen(*filter);
    }
    if (said != notedFilter_)
    {
        notedFilter_ = said;
        if (!said.empty()) host_->recorder().note(said, HostConnection::nowMs());
    }
    // Stations heard and roll calls made from now on were on this dial
    // (issue #234).
    const std::optional<uint64_t> dial = rig_->dialHz();
    stations_.setDial(dial);
    chat_.setDial(dial);
    applySendGuard();
    showDial();
    showTuner();
    showMeters();
}

void MainFrame::onMeters()
{
    const radio::TxMeters& meters = rig_->meters();
    if (meters.bursts() != notedBursts_ && meters.last())
    {
        notedBursts_ = meters.bursts();
        const radio::TxMeters::Burst& burst = *meters.last();
        std::string line = "rig TX " + radio::burstText(burst, "; ");
        std::optional<double> next = autoAlc_.burstEnded(burst);
        auto move = [](double dB) {
            return std::string(dB < 0 ? "down " : "up ") + wxString::Format("%.1f", std::fabs(dB)).ToStdString()
                   + " dB";
        };
        if (next && autoAlc_.level())
            line += "; Auto ALC turns the TX level " + move(*next - *autoAlc_.level()) + " to "
                    + wxString::Format("%.1f", *next).ToStdString();
        else if (burst.alcStepDb != 0 && !autoAlc_.enabled())
            line += "; Auto ALC would turn the TX level " + move(burst.alcStepDb);
        else if (burst.alcStepDb > 0 && autoAlc_.atTop())
            line += "; Auto ALC is at its most, " + std::to_string((int)radio::AutoAlc::CLIMB_DB)
                    + " dB over the TX level set";
        else if (burst.alcReadings > 0 && burst.alcCounted == 0)
            line += "; no ALC reading with the audio on, so no step";
        else if (burst.tooShortToRaise)
            line += "; too short to raise the TX level (" + std::to_string(burst.alcCounted) + " ALC reading"
                    + (burst.alcCounted == 1 ? "" : "s") + " with the audio on)";
        // A burst that never left, or left with nothing in it: said here
        // and in the status bar till a burst goes out well.
        std::string problem = radio::burstProblemNote(burst);
        if (!problem.empty()) line += "; " + problem + (autoAlc_.enabled() ? ", so Auto ALC takes no step" : "");
        host_->recorder().note(line, HostConnection::nowMs());
        if (next) sendTxLevel(*next, "Auto ALC");
        std::string said = radio::burstProblem(burst);
        if (!said.empty() || (!txProblem_.empty() && note_ == txProblem_))
        {
            if (said.empty()) note_.clear();
            else note_ = said;
            txProblem_ = said;
            showStatus();
        }
    }
    showMeters();
}

void MainFrame::setAutoAlc(bool on)
{
    saveBool(keys::AUTO_ALC, on);
    // Off: what it took off goes back.
    if (std::optional<double> back = autoAlc_.setEnabled(on)) sendTxLevel(*back, "Auto ALC off");
    showMeters();
}

void MainFrame::sendTxLevel(double dB, const std::string& why)
{
    uint64_t now = HostConnection::nowMs();
    if (!link_.setTxPower(dB, now)) return;
    autoAlc_.sent(dB);
    host_->recorder().note("TX level " + wxString::Format("%.1f", dB).ToStdString() + " dB: " + why, now);
    host_->flush();
}

void MainFrame::showAutoAlc()
{
    // The host's level goes with its link.
    if (!link_.txPower() && autoAlc_.level()) autoAlc_.hostLevel(std::nullopt, HostConnection::nowMs());
    bool host = link_.txPower().has_value();
    bool alc = rig_->readsAlc();
    auto db1 = [](double dB) { return wxString::Format("%.1f", dB).ToStdString(); };
    std::string tip = subst(tr("Keeps the rig's ALC near 55% by moving data2g-host's TX level (TXPOWER) after each burst, "
                               "from the middle of its ALC readings with the audio on: over 80% down 2 dB, over 72% down "
                               "1 dB, over 65% down 0.5 dB, under 45% up 0.5 dB, under 25% up 1 dB, and between 45% and "
                               "65% it leaves it. It raises the level only after a burst long enough to tell. It works "
                               "around the TX level set in Settings (or the level it found when ticked): never more "
                               "than {0} dB over it, never more than {1} dB under it, and it puts that level back when "
                               "you untick it or close Ragtime (data2g-host keeps a level after Ragtime goes)."),
                            {std::to_string((int)radio::AutoAlc::CLIMB_DB), std::to_string((int)radio::AutoAlc::MAX_TRIM_DB)});
    if (!host)
        tip += "\n\n" + tr("It needs data2g-host connected, and one that takes TXPOWER (Data2G PR #122).");
    else if (!alc)
        tip += "\n\n" + tr("It needs the rig's ALC: read the rig through rigctld or Hamlib (Settings > Rig), with a rig "
                           "that reports it.");
    else
    {
        double offset = autoAlc_.offsetDb();
        if (autoAlc_.enabled() && autoAlc_.base() && std::fabs(offset) > 0.05)
            tip += "\n\n" + subst(offset < 0 ? tr("TX level now {0} dB, {1} dB under the {2} dB set.")
                                             : tr("TX level now {0} dB, {1} dB over the {2} dB set."),
                                  {db1(*link_.txPower()), db1(std::fabs(offset)), db1(*autoAlc_.base())});
        else
            tip += "\n\n" + subst(tr("TX level now {0} dB."), {db1(*link_.txPower())});
        if (autoAlc_.enabled() && autoAlc_.atFloor())
            tip += " " + tr("Auto ALC has gone as far down as it will: check the rig's drive and ALC.");
        else if (autoAlc_.enabled() && autoAlc_.atTop())
            tip += " " + tr("The ALC still wants more: raise the TX level in Settings, or check the rig's drive "
                            "and ALC.");
    }
    bar_->autoAlc->Enable(host && alc);
    if (bar_->autoAlc->GetToolTipText() != utf8(tip)) bar_->autoAlc->SetToolTip(utf8(tip));
}

void MainFrame::showMeters()
{
    const wxString none = wxString::FromUTF8("\xe2\x80\x94");
    showAutoAlc();
    const std::string waits = link_.txPower()
                                  ? subst(tr("Auto ALC moves data2g-host's TX level to keep the ALC near {0}%: see its own "
                                             "tooltip."),
                                          {std::to_string((int)std::lround(radio::TxMeters::ALC_TARGET * 100))})
                                  : tr("Auto ALC needs a data2g-host that takes TXPOWER (Data2G PR #122), since "
                                       "data2g-host alone sets the transmit audio.");
    if (!rig_->readsMeters() && !rig_->swrTripped())
    {
        std::string alcWhen, swrWhen;
        if (prefs_.rig.source == radio::RigSource::Hamlib)
        {
            alcWhen = tr("The rig's ALC while transmitting, once Ragtime has the rig open with Hamlib.");
            swrWhen = tr("The rig's SWR while transmitting, once Ragtime has the rig open with Hamlib.");
        }
        else if (prefs_.rig.source == radio::RigSource::Rigctld)
        {
            alcWhen = tr("The rig's ALC while transmitting, once rigctld has answered for it (not every rig reports "
                         "its meters).");
            swrWhen = tr("The rig's SWR while transmitting, once rigctld has answered for it (not every rig reports "
                         "its meters).");
        }
        else
        {
            alcWhen = tr("The rig's ALC while transmitting, when Ragtime reads the rig through rigctld or Hamlib "
                         "(Settings > Rig).");
            swrWhen = tr("The rig's SWR while transmitting, when Ragtime reads the rig through rigctld or Hamlib "
                         "(Settings > Rig).");
        }
        bar_->setAlc(false, 0, none, utf8(alcWhen + "\n\n" + waits), false);
        bar_->setSwr(false, std::nullopt, none, utf8(swrWhen), false, false);
        return;
    }
    const radio::TxMeters& meters = rig_->meters();
    const std::optional<radio::TxMeters::Burst>& last = meters.last();
    const std::string path = rig_->meterPath();
    std::string tip = rig_->readsAlc()
                          ? subst(tr("The rig's ALC, read through {0} while data2g-host transmits, as a share of the rig's "
                                     "ALC scale."),
                                  {path})
                          : subst(tr("This rig doesn't report its ALC through {0}; its other transmit meters are read "
                                     "while data2g-host transmits."),
                                  {path});
    int percent = 0;
    wxString text = none;
    bool warn = false;
    if (meters.transmitting())
    {
        const radio::MeterReading& now = meters.latest();
        if (now.alc)
        {
            percent = (int)std::lround(*now.alc * 100);
            text = wxString::Format("%d%%", percent);
            warn = *now.alc > radio::TxMeters::ALC_BAND_HIGH;
        }
        if (now.any()) tip += "\n\n" + subst(tr("Now: {0}"), {radio::readingText(now)});
    }
    else if (last && last->alcPeak)
    {
        text = wxString::Format("%d%%", (int)std::lround(*last->alcPeak * 100));
        warn = last->overTarget();
    }
    if (last)
    {
        tip += "\n\n" + subst(tr("Last burst, {0}."), {radio::burstText(*last)});
        if (!radio::burstProblem(*last).empty()) tip += " " + radio::burstProblem(*last) + ".";
        if (!meters.transmitting() && last->alcPeak) tip += " " + tr("The number beside the meter is its ALC peak.");
        const std::string low = std::to_string((int)std::lround(radio::TxMeters::ALC_BAND_LOW * 100));
        const std::string high = std::to_string((int)std::lround(radio::TxMeters::ALC_BAND_HIGH * 100));
        const std::string step = wxString::Format("%.1f", std::fabs(last->alcStepDb)).ToStdString();
        if (last->alcStepDb != 0)
        {
            const bool down = last->alcStepDb < 0;
            std::string line;
            if (autoAlc_.enabled() && link_.txPower())
            {
                if (!down && autoAlc_.atTop())
                    line = subst(tr("Under {0}%: Auto ALC turns data2g-host's TX level up, but it is at its most over the "
                                    "level set in Settings."),
                                 {low});
                else
                    line = down ? subst(tr("Over {0}%: Auto ALC turns data2g-host's TX level down."), {high})
                                : subst(tr("Under {0}%: Auto ALC turns data2g-host's TX level up."), {low});
            }
            else
            {
                line = down ? subst(tr("Over {0}%: Auto ALC would turn the TX level down {1} dB; tick it, or set the "
                                       "level in Settings."),
                                    {high, step})
                            : subst(tr("Under {0}%: Auto ALC would turn the TX level up {1} dB; tick it, or set the "
                                       "level in Settings."),
                                    {low, step});
            }
            tip += "\n" + line;
        }
        else if (last->tooShortToRaise)
            tip += "\n" + subst(tr("Under {0}%, but too short a burst to raise the TX level by."), {low});
        else if (last->alcMedian)
            tip += "\n" + subst(tr("Between {0}% and {1}%: just right."), {low, high});
    }
    bar_->setAlc(rig_->readsMeters(), percent, text, utf8(tip + "\n\n" + waits), warn);

    // The SWR bar. A reading under 1:1 is no reading (a rig not yet
    // transmitting, Hamlib's dummy rig).
    auto ratio = [](double swr) { return wxString::Format("%.1f:1", swr); };
    bool tripped = rig_->swrTripped();
    std::string swrTip = rig_->readsSwr()
                             ? subst(tr("The rig's SWR, read through {0} while data2g-host transmits. The marks are at "
                                        "1, 1.5, 2 and 3: green under 1.5, yellow to 2, orange to 3, red over 3."),
                                     {path})
                             : subst(tr("This rig doesn't report its SWR through {0}."), {path});
    std::optional<double> swr;
    wxString swrText = none;
    bool swrWarn = false;
    if (meters.transmitting() && meters.latest().swr && *meters.latest().swr >= 1.0)
    {
        swr = *meters.latest().swr;
        swrText = ratio(*swr);
        swrWarn = *swr > radio::SwrTrip::TRIP_SWR;
        swrTip += "\n\n" + subst(tr("Now: {0}."), {swrText.ToStdString()});
    }
    else if (last && last->swrPeak && *last->swrPeak >= 1.0)
    {
        swrText = ratio(*last->swrPeak);
        swrWarn = last->swrHigh();
        swrTip += "\n\n" + subst(tr("The last burst's peak, beside the bar: {0}."), {swrText.ToStdString()});
    }
    if (tripped)
    {
        swrText = "TRIP";
        swrWarn = true;
        swrTip += "\n\n"
                  + subst(tr("SWR trip: {0}. Ragtime told data2g-host to stop (ABORT), holds sending, and won't key the "
                             "rig until you clear the trip: click this bar, or Settings > Clear the SWR trip."),
                          {rig_->tripText()})
                  + " "
                  + (prefs_.rig.source == radio::RigSource::Rigctld
                         ? tr("Check the antenna before you do.")
                         : tr("Turn the power back up on the rig yourself; Ragtime never puts it back."));
    }
    else if (prefs_.rig.swrTrip && prefs_.rig.source == radio::RigSource::Rigctld)
    {
        swrTip += "\n\n" + tr("The SWR trip is on (Settings > Rig): two readings in a row over 3:1, and Ragtime tells "
                              "data2g-host to stop. Through rigctld it never unkeys the rig or turns its power down.");
    }
    else if (prefs_.rig.swrTrip)
    {
        swrTip += "\n\n" + tr("The SWR trip is on (Settings > Rig): two readings in a row over 3:1, and Ragtime unkeys "
                              "the rig, turns its power to 0 and tells data2g-host to stop.");
    }
    bar_->setSwr(rig_->readsSwr() || tripped, swr, swrText, utf8(swrTip), swrWarn, tripped);
}

void MainFrame::onSwrTrip(const std::string& what)
{
    uint64_t now = HostConnection::nowMs();
    // The host keyed for itself, or holds more to send: stop it.
    bool aborted = link_.abortTransmit(now);
    if (host_) host_->flush();
    host_->recorder().note("rig SWR trip: " + what + (aborted ? "; ABORT sent to data2g-host" : ""), now);
    applySendGuard();
    note_ = subst(tr("SWR trip: {0}. Sending is held until you clear the trip."), {what});
    showStatus();
    showMeters();
    RequestUserAttention(wxUSER_ATTENTION_ERROR);
}

void MainFrame::clearSwrTrip()
{
    if (!rig_->swrTripped()) return;
    wxMessageDialog ask(this,
                        utf8(subst(prefs_.rig.source == radio::RigSource::Hamlib
                                       ? tr("Clear the SWR trip?\n\n{0}.\n\nCheck the antenna and the tuner first. "
                                            "Ragtime will send and key the rig again. The rig's power stays where "
                                            "the trip put it: turn it back up on the rig.")
                                       : tr("Clear the SWR trip?\n\n{0}.\n\nCheck the antenna and the tuner first. "
                                            "Ragtime will send and key the rig again."),
                                   {rig_->tripText()})),
                        _("SWR trip"), wxYES_NO | wxNO_DEFAULT | wxICON_WARNING);
    ask.SetYesNoLabels(_("Clear the trip"), _("Keep it"));
    if (ask.ShowModal() != wxID_YES) return;
    clearSwrTripNow("asked");
}

void MainFrame::clearSwrTripNow(const std::string& how)
{
    rig_->clearSwrTrip();
    host_->recorder().note("rig SWR trip cleared (" + how + ")", HostConnection::nowMs());
    applySendGuard();
    note_ = tr("SWR trip cleared: sending allowed again");
    showStatus();
    showMeters();
}

void MainFrame::showDial()
{
    if (!prefs_.readsDial())
    {
        bar_->setDial(wxString(), wxString(), false);
        return;
    }
    std::optional<uint64_t> hz = rig_->dialHz();
    // A frequency just picked shows until the rig reads it back.
    const std::optional<uint64_t> tuning = dialMenu_ ? dialMenu_->pending(hz) : std::nullopt;
    // The rig holds a tune while the host transmits: keep showing the
    // frequency asked for until the burst ends and it is read back, not
    // the old one for the rest of a long burst.
    if (tuning && bar_->tx->isOn()) dialMenu_->expect(*tuning);
    const std::optional<uint64_t> shown = tuning ? tuning : hz;
    std::string text;
    if (shown)
    {
        std::string band = radio::bandOf(*shown);
        text = radio::formatMHz(*shown) + DOT + (band.empty() ? std::string(tr("outside the bands")) : band);
    }
    else
    {
        text = tr("Dial not read");
    }
    if (held_) text = tr("Receive only") + std::string(DOT) + text;
    std::string tip = rig_->describe();
    if (tuning)
        tip += "\n" + subst(bar_->tx->isOn() ? tr("Changing to {0} once this burst ends") : tr("Changing to {0}"),
                            {radio::formatMHz(*tuning)});
    else if (qsy_)
        tip += "\n" + subst(tr("QSY to {0} going out first; the rig changes frequency once it has gone"), {radio::formatMHz(qsy_->hz)});
    if (const std::string problem = rig_->tuneProblem(); !problem.empty()) tip += "\n" + problem;
    if (held_)
        tip += "\n\n" + subst(tr("Receive only: {0}"), {heldWhy_});
    else if (prefs_.usSegmentsOnly && !radio::usDataPlace(hz.value_or(0)).empty())
        tip += "\n\n" + radio::usDataPlace(hz.value_or(0));
    tip += "\n\n" + (dialMenu_ ? dialMenu_->tip() : std::string());
    bar_->setDial(utf8(text), utf8(tip), held_);
}

void MainFrame::tuneRig(uint64_t hz, const std::string& how)
{
    // The operator asked: the radio stays the source of truth, and the dial
    // shows what it reads back. Never while transmitting: the rig's side
    // holds it until the burst ends.
    rig_->tune(hz);
    if (dialMenu_) dialMenu_->expect(hz);
    host_->recorder().note("rig frequency " + std::to_string(hz) + " Hz (" + how + ")", HostConnection::nowMs());
    showDial();
}

bool MainFrame::startTuner(std::string& why)
{
    // The rig keys itself while its tuner matches; our bursts wait
    // meanwhile, so data2g-host doesn't key over it.
    why = tunerRefusal();
    if (!why.empty())
    {
        showTuner();
        return false;
    }
    const uint64_t now = HostConnection::nowMs();
    rig_->startTuner();
    tunerUntilMs_ = now + TUNER_HOLD_MS;
    link_.holdForTuner(tunerUntilMs_);
    host_->recorder().note("rig tuner started", now);
    note_ = subst(tr("Tuning: the rig's tuner is matching the antenna; Ragtime's bursts wait {0} s"),
                  {std::to_string(TUNER_HOLD_MS / 1000)});
    showStatus();
    showTuner();
    return true;
}

std::string MainFrame::tunerRefusal() const
{
    if (!rig_->hasTuner()) return tr("This rig has no tuner Ragtime can start (Settings > Rig)");
    if (HostConnection::nowMs() < tunerUntilMs_) return tr("The tuner was started just now");
    if (bar_->tx->isOn() || rig_->keying()) return tr("Not while transmitting");
    if (rig_->swrTripped()) return tr("Not while the SWR trip holds: clear it first (click the SWR bar)");
    return std::string();
}

void MainFrame::showTuner()
{
    // Shown only for a rig that has a tuner to start.
    if (!rig_->hasTuner())
    {
        bar_->setTuner(false, false, false, wxString());
        return;
    }
    const uint64_t now = HostConnection::nowMs();
    const bool tuning = now < tunerUntilMs_;
    const std::string why = tunerRefusal();
    std::string tip = tr("Tune: start the rig's antenna tuner (Hamlib's TUNE operation, G TUNE through rigctld). The "
                         "rig keys itself while the tuner matches the antenna; Ragtime's bursts wait meanwhile");
    if (tuning)
        tip += "\n\n" + subst(tr("Tuning: Ragtime's bursts wait {0} s more"),
                               {std::to_string((tunerUntilMs_ - now + 999) / 1000)});
    else if (!why.empty())
        tip += "\n\n" + why;
    if (const std::string problem = rig_->tunerProblem(); !problem.empty()) tip += "\n" + problem;
    // Lit while it tunes, and pressable then too (a press says why not).
    bar_->setTuner(true, why.empty() || tuning, tuning, utf8(tip));
}

std::string MainFrame::sendRefusal() const
{
    if (rig_ && rig_->swrTripped())
        return subst(tr("the SWR went over 3:1 ({0}). Clear the trip once the antenna is fixed: click the SWR "
                        "bar, or Settings > Clear the SWR trip"),
                     {rig_->tripText()});
    if (!prefs_.readsDial() || !prefs_.usSegmentsOnly) return std::string();
    std::optional<uint64_t> hz = rig_->dialHz();
    if (!hz)
        return subst(tr("Ragtime doesn't know the dial frequency, so it can't tell whether a burst would be inside "
                        "a US data segment. {0}."),
                     {rig_->describe()});
    return radio::usDataRefusal(*hz);
}

void MainFrame::applySendGuard()
{
    std::string why = sendRefusal();
    bool held = !why.empty();
    if (held == held_ && why == heldWhy_) return;
    bool changed = held != held_;
    held_ = held;
    heldWhy_ = why;
    if (changed)
    {
        std::string place;
        if (prefs_.readsDial() && prefs_.usSegmentsOnly && rig_)
            place = radio::usDataPlace(rig_->dialHz().value_or(0));
        if (host_)
            host_->recorder().note(held_ ? (rig_ && rig_->swrTripped() ? "receive only: SWR trip" : "receive only: dial")
                                         : "sending allowed again",
                                   HostConnection::nowMs());
        note_ = held_            ? subst(tr("Receive only: {0}"), {heldWhy_})
                : !place.empty() ? place
                                 : std::string(tr("Sending allowed again"));
        applySending();
        showStatus();
    }
    showDial();
}

void MainFrame::heardBurst(const std::string& call, std::optional<double> snr, uint64_t nowMs)
{
    // Told once by its HEARD line and again by its frames: counted once.
    if (!stations_.heard(call, nowMs, snr)) return;
    watch_.heard(call, nowMs, snr);
    logPath(call, snr, false, nowMs);
    updatePathSnr(nowMs);
}

void MainFrame::logPath(const std::string& call, std::optional<double> snr, bool session, uint64_t nowMs)
{
    if (call.empty()) return;
    radio::PathEntry e;
    e.atMs = nowMs;
    e.call = call;
    e.snrDb = snr;
    // The host names the mode of a session's bursts (MODE), not of a
    // broadcast heard.
    if (session) e.mode = session_.mode();
    if (std::optional<uint64_t> hz = rig_->dialHz())
    {
        e.dialHz = *hz;
        e.band = radio::bandOf(*hz);
    }
    e.gear = broadcastMode();
    e.session = session;
    e.locator = locatorOf(call);
    pathLog_.add(e);
    if (!pathLog_.problem().empty()) note_ = pathLog_.problem();
    spotHeard(e);
}

void MainFrame::pollGpsd(uint64_t nowMs)
{
    if (!prefs_.gpsdPoll || gpsdHeld_ || nowMs < gpsdDueMs_ || (gpsd_ && gpsd_->asking())) return;
    std::optional<radio::GpsdAddress> address = radio::gpsdAddress(prefs_.gpsdAddress);
    if (!address)
    {
        // Only from a settings file edited by hand: Settings takes no such address.
        gpsdDueMs_ = radio::gpsdNextMs(true, prefs_.gpsdMinutes, nowMs);
        return;
    }
    if (!gpsd_)
        gpsd_ = std::make_unique<GpsdClient>(
            [this](const std::optional<globus::LatLon>& fix, const std::string& why) { onGpsd(fix, why); });
    gpsd_->start(*address);
}

void MainFrame::onGpsd(const std::optional<globus::LatLon>& fix, const std::string& why)
{
    const uint64_t now = HostConnection::nowMs();
    const std::string at = std::string(wxDateTime::Now().ToUTC().Format("%H:%MZ").utf8_str());
    gpsdDueMs_ = radio::gpsdNextMs(fix.has_value(), prefs_.gpsdMinutes, now);
    if (!fix)
    {
        gpsdStatus_ = at + " " + why;
        // Said once, not at every try.
        if (why == gpsdProblem_) return;
        gpsdProblem_ = why;
        host_->recorder().note("gpsd: " + why, now);
        note_ = subst(tr("Locator not updated: {0}"), {why});
        showStatus();
        return;
    }
    gpsdProblem_.clear();
    const std::string locator = radio::locatorAt(*fix, prefs_.locator);
    gpsdStatus_ = subst(tr("{0} from gpsd at {1}"), {locator, at});
    if (locator == prefs_.locator) return;
    host_->recorder().note("gpsd: the locator is now " + locator, now);
    prefs_.locator = locator;
    saveStationPrefs(prefs_);
    applyPrefs(false);
    applySpotting();
    note_ = subst(tr("Your locator is now {0}, from gpsd"), {locator});
    showStatus();
}

void MainFrame::applySpotting()
{
    SpotConnection::Settings s;
    s.report = prefs_.spotReport;
    s.feed = prefs_.spotFeed;
    // For development and the bench only: no window sets these.
    s.test = loadBool(keys::SPOT_TEST, false);
    s.reportHost = loadString(keys::SPOT_REPORT_HOST, s.test ? spot::TEST_HOST : spot::REPORT_HOST);
    s.reportPort = loadInt(keys::SPOT_REPORT_PORT, s.test ? spot::TEST_PORT : spot::REPORT_PORT);
    s.feedHost = loadString(keys::SPOT_FEED_HOST, spot::FEED_HOST);
    s.feedPort = loadInt(keys::SPOT_FEED_PORT, spot::FEED_PORT);
    spot::Receiver r;
    r.callsign = prefs_.callsign;
    r.locator = globus::tidyLocator(prefs_.locator);
    if (prefs_.spotFourCharLocator && r.locator.size() > 4) r.locator = r.locator.substr(0, 4);
    // A plugin listening through a remote receiver may give the receiver's
    // locator for this run, never saved (docs/PLUGINS.md, "Where reports
    // come from"): it goes as given.
    if (plugins_ && !plugins_->reportLocator().empty()) r.locator = plugins_->reportLocator();
    r.software = software();
    r.antenna = prefs_.spotAntenna;
    spots_->apply(s, r, HostConnection::nowMs());
}

void MainFrame::spotHeard(const radio::PathEntry& e)
{
    // Only Data2G on the air: a KISS modem without extensions is something else.
    if (!spots_ || link_.plainKiss() || e.worked || e.locatorOnly || e.heardBy) return;
    spot::Heard h;
    h.atMs = e.atMs;
    h.call = e.call;
    h.snrDb = e.snrDb;
    h.dialHz = e.dialHz;
    // The rig's mode, when it is being read (the Ear, the gearshift);
    // else taken as USB below 30 MHz.
    if (std::optional<radio::RigFilter> f = rig_->filter()) h.sideband = spot::sidebandOf(f->mode);
    h.locator = e.locator;
    spots_->heard(h);
}

void MainFrame::takeFeedSpots()
{
    for (const spot::FeedSpot& s : spots_->takeFeedSpots())
    {
        std::optional<radio::PathEntry> e = spot::heardByEntry(s, prefs_.callsign);
        if (!e) continue;
        pathLog_.add(*e);
        host_->recorder().note("PSKReporter feed: " + e->call + " heard us on " + (e->band.empty() ? "?" : e->band)
                                   + (e->snrDb ? " at " + gearbox::formatDb(*e->snrDb) : std::string()),
                               HostConnection::nowMs());
    }
    if (!pathLog_.problem().empty()) note_ = pathLog_.problem();
}

bool MainFrame::addressedToUs(const protocol::Record& record) const
{
    const protocol::Text* text = record.as<protocol::Text>();
    return text != nullptr && !text->to.empty() && !prefs_.callsign.empty()
           && protocol::normalCallsign(text->to) == protocol::normalCallsign(prefs_.callsign);
}

void MainFrame::logWorked(const std::string& call, uint64_t nowMs)
{
    if (call.empty() || call == protocol::normalCallsign(prefs_.callsign)) return;
    radio::PathEntry e;
    e.atMs = nowMs;
    e.call = call;
    if (std::optional<uint64_t> hz = rig_->dialHz())
    {
        e.dialHz = *hz;
        e.band = radio::bandOf(*hz);
    }
    e.gear = broadcastMode();
    e.worked = true;
    e.locator = locatorOf(call);
    pathLog_.add(e);
    if (!pathLog_.problem().empty()) note_ = pathLog_.problem();
}

std::string MainFrame::locatorOf(const std::string& call) const
{
    // Heard this run, or else the newest the path log has.
    const broadcast::Station* s = stations_.find(call);
    if (s != nullptr && !s->locator.empty()) return s->locator;
    return pathLog_.lastLocator(call);
}

void MainFrame::logLocator(const protocol::Record& record, uint64_t nowMs)
{
    const protocol::Hello* hello = record.as<protocol::Hello>();
    if (hello == nullptr) return;
    logStationLocator(record.header.callsign, hello->locator, nowMs);
}

void MainFrame::logStationLocator(const std::string& call, const std::string& said, uint64_t nowMs)
{
    std::string locator = globus::tidyLocator(said);
    if (call.empty() || locator.empty() || call == protocol::normalCallsign(prefs_.callsign)) return;
    // Only a locator the log doesn't have for it yet: the first, or a move.
    if (pathLog_.lastLocator(call) == locator) return;
    radio::PathEntry e;
    e.atMs = nowMs;
    e.call = call;
    if (std::optional<uint64_t> hz = rig_->dialHz())
    {
        e.dialHz = *hz;
        e.band = radio::bandOf(*hz);
    }
    e.locator = locator;
    e.locatorOnly = true;
    pathLog_.add(e);
    if (!pathLog_.problem().empty()) note_ = pathLog_.problem();
}

void MainFrame::ringBells()
{
    uint64_t now = HostConnection::nowMs();
    for (const broadcast::Ring& ring : watch_.takeRings())
    {
        // "−6.5 dB · 17 m · 16:30 UTC"
        std::string where;
        std::optional<double> snr = ring.snrDb;
        // The S/N may have come in the host's report after the record.
        const broadcast::Station* heard = stations_.find(ring.call);
        if (!snr && heard != nullptr && heard->snrDb && now < heard->snrMs + 60 * 1000) snr = heard->snrDb;
        if (snr) where = gearbox::formatDb(*snr);
        if (std::optional<uint64_t> hz = rig_->dialHz())
        {
            std::string band = radio::bandOf(*hz);
            if (!band.empty()) where += (where.empty() ? "" : DOT) + band;
        }
        where += (where.empty() ? std::string() : std::string(DOT))
                 + std::string(wxDateTime::Now().ToUTC().Format("%H:%M UTC").utf8_str());

        bool qrv = ring.why == broadcast::Ring::Why::Qrv;
        std::string title = subst(qrv ? tr("{0} is QRV") : tr("{0} heard on D2G"), {ring.call});
        std::string body =
            qrv ? subst(ring.free ? tr("Free for a session now. {0}") : tr("Free for a session. {0}"), {where}) : where;
        wxNotificationMessage notice(utf8(title), utf8(body), this);
        notice.Show();
        note_ = subst(tr("Bell: {0} ({1})"), {title, where});
        if (qrv) stationList_->flash(ring.call, now);

        // Tell me when free: offer the call.
        if (ring.free)
        {
            std::string call = ring.call;
            CallAfter([this, call]() {
                wxMessageDialog ask(this,
                                    wxString::Format(_("%s just sent QRV: it's free for a session. Call it now?"),
                                                     utf8(call)),
                                    _("Tell me when free"), wxYES_NO | wxYES_DEFAULT | wxICON_INFORMATION);
                ask.SetYesNoLabels(wxString::Format(_("Call %s"), utf8(call)), _("Not now"));
                if (ask.ShowModal() == wxID_YES) callStation(call);
            });
        }
    }
}

void MainFrame::showWatchList()
{
    WatchDialog dialog(this, watch_.calls());
    if (dialog.ShowModal() != wxID_OK) return;
    watch_.setCalls(dialog.calls());
    saveWatchList(watch_.calls());
    stationList_->refresh(HostConnection::nowMs());
}

void MainFrame::showPaths(const std::string& call)
{
    uint64_t now = HostConnection::nowMs();
    PathsDialog dialog(this, stripFor(call, now), now, pathLog_.path());
    dialog.ShowModal();
}

//-------------------------------------------------------------------------
// Plugins (docs/PLUGINS.md)
//-------------------------------------------------------------------------

namespace
{

// A ragchew's ending, as the plugins' session notification names it.
std::string pluginEnding(ragtime::session::SessionChat::Ending ending)
{
    using Ending = ragtime::session::SessionChat::Ending;
    switch (ending)
    {
        case Ending::Left:
        case Ending::Cancelled:
            return "left";
        case Ending::LeftThere:
            return "left_there";
        case Ending::Busy:
            return "busy";
        case Ending::NotListening:
            return "not_listening";
        case Ending::Refused:
        case Ending::RefusedThere:
            return "refused";
        case Ending::IdleClosed:
            return "idle";
        default:
            return "link_lost";
    }
}

} // namespace

void MainFrame::setupPlugins()
{
    PluginHost::Hooks h;
    h.conditions = [this]() {
        plugin::Conditions c;
        c.callsign = protocol::normalCallsign(prefs_.callsign);
        c.hostUp = host_ && host_->state() == HostConnection::State::Connected && link_.groupOpen();
        if (paused_)
            c.held = plugin::Hold::Paused;
        else if (held_)
            c.held = plugin::Hold::ReceiveOnly;
        else if (rig_ && rig_->swrTripped())
            c.held = plugin::Hold::SwrTrip;
        c.sessionUp = session_.phase() == session::SessionChat::Phase::Connected;
        c.handsHere = link_.handsSeen() && !link_.plainKiss() && link_.handChannels() > 0;
        if (c.sessionUp) c.partner = session_.peer();
        return c;
    };
    h.mode = [this]() { return broadcastMode(); };
    h.station = [this]() {
        plugin::Station s;
        s.call = protocol::normalCallsign(prefs_.callsign);
        s.locator = prefs_.locator;
        return s;
    };
    h.airtime = [this](size_t bytes) {
        link::ModeInfo mode = broadcast::findMode(link_.modes(), broadcastMode(), link_.groupMode());
        // With no mode known yet, a slow one's pace.
        if (!mode.valid()) return 2.0 + (double)bytes / 20.0;
        return mode.burstSeconds({link::framedBytes((int)bytes)});
    };
    h.requestCall = [this](const std::string& call, const std::string& why) -> std::string {
        std::string them = protocol::normalCallsign(call);
        if (them.empty() || them == protocol::normalCallsign(prefs_.callsign)) return "bad_call";
        if (session_.active()) return "busy";
        if (!canCall()) return "host_down";
        CallAfter([this, them, why]() {
            callWhy_ = why;
            callStation(them, true);
            callWhy_.clear();
        });
        return "";
    };
    h.chatNote = [this](const std::string& tab, const std::string& text, const std::string& call,
                        const std::string& name) {
        (void)call;
        uint64_t now = HostConnection::nowMs();
        if (tab == "session")
        {
            session_.addNote("", text, name, false, now);
            refreshSession();
        }
        else
        {
            chat_.addNote("", "", text, name, false, now);
            refreshMessages();
        }
    };
    h.chatCard = [this](const plugin::Card& card, const std::string& plugin, const std::string& name) {
        if (!pluginCards_) return;
        uint64_t now = HostConnection::nowMs();
        const bool session = card.tab == "session";
        // Shown again under its id: in place, while its row is still there.
        uint64_t row = card.update ? pluginCards_->rowOf(plugin, card.tab, card.id) : 0;
        if (row != 0 && !(session ? session_.setNote(row, card.text) : chat_.setNote(row, card.text)))
        {
            pluginCards_->forget(card.tab, row);
            row = 0;
        }
        if (row == 0) row = session ? session_.addNote("", card.text, name, false, now)
                                    : chat_.addNote("", "", card.text, name, false, now);
        pluginCards_->put(card.tab, row, plugin, card);
        if (session) refreshSession();
        else refreshMessages();
    };
    h.air.broadcast = [this](const std::vector<protocol::App>& apps, const std::string& label, uint64_t now,
                             std::vector<uint32_t>& seqs) {
        uint64_t burst = chat_.sendApps(apps, broadcastMode(), now, label, &seqs);
        if (burst != 0) host_->flush();
        return burst;
    };
    h.air.sealed = [this](uint32_t seq) {
        using Mark = broadcast::Seals::Mark;
        Mark m = seals_.ourMark(seq).mark;
        return m == Mark::Sealed || m == Mark::Repairing || m == Mark::Held;
    };
    h.air.session = [this](const protocol::App& app, uint64_t now) {
        uint64_t id = session_.sendApp(app, now);
        if (id != 0) host_->flush();
        return id;
    };
    // Plugins' Hands (docs/PLUGINS.md, "Hands"): one window and one Hand
    // at a time, shared with roll calls and seal rounds.
    h.air.listen = [this](const protocol::App& app, const std::string& label, uint64_t now,
                          const plugin::Switchboard::Air::Window& w) {
        link::HostLink::HandWindow window;
        window.delayS = w.delayS;
        window.tag = w.tag;
        for (int c = 0; c < w.channels; c++) window.channels.push_back(c);
        std::vector<uint32_t> seqs;
        uint64_t burst = chat_.sendApps({app}, broadcastMode(), now, label, &seqs, &window);
        if (burst != 0) host_->flush();
        return burst;
    };
    h.air.windowFree = [this](uint64_t now) {
        return link_.handsSeen() && !link_.plainKiss() && link_.handChannels() > 0 && !link_.windowBusy()
               && link_.sessionState() == link::HostLink::SessionState::None
               && !chat_.rollUnderWay() && !seals_.handRoundOpen(now);
    };
    h.air.handChannels = [this]() { return link_.handChannels(); };
    h.air.wideHandChannels = [this]() { return link_.wideHandChannels(); };
    h.air.raise = [this](int ref, int tag, double delayS, int channel, uint64_t payload, uint64_t now,
                         bool wide) -> std::string {
        // As a roll call's answer: none from a ragchew, one at a time.
        if (link_.sessionState() != link::HostLink::SessionState::None) return "in_ragchew";
        if (paused_ || held_ || (rig_ && rig_->swrTripped())) return "held";
        if (chat_.handWaiting() || seals_.handWaiting()) return "busy";
        if (!link_.handSend(ref, tag, delayS, channel, payload, now, wide)) return "host";
        host_->flush();
        return "";
    };
    h.air.findCall = [this](uint32_t hash) { return chat_.findCall(hash); };
    h.air.notice = [this](const plugin::Notice& n) {
        uint64_t now = HostConnection::nowMs();
        if (n.path == plugin::Path::Session)
        {
            session_.addNote(n.from, n.text, n.name, n.ours, now, n.app, n.time, n.data);
            refreshSession();
        }
        else
        {
            chat_.addNote(n.from, n.to, n.text, n.name, n.ours, now, n.app, n.time, n.data);
            refreshMessages();
        }
    };
    h.appsChanged = [this]() { pluginAppsChanged(); };
    // state.get from a plugin the operator lets read the station
    // (docs/PLUGINS.md, "Reading the station"): what the desk shows, typed.
    h.deskState = [this](const std::vector<std::string>& sections) {
        const client::Rig rig = deskRig();
        return client::deskState({link_, chat_, session_, stations_, sessionFiles_, broadcastFiles_, fileTraffic_,
                                  history_, gearshift_, sessionFileLines_, false, &rig, nullptr},
                                 sections, protocol::normalCallsign(prefs_.callsign), prefs_.locator,
                                 HostConnection::nowMs());
    };
    h.reportLocatorChanged = [this](const std::string& locator, const std::string& by) {
        // Said in the Broadcast tab, so a locator not the operator's own
        // never goes unseen.
        std::string own = globus::tidyLocator(prefs_.locator);
        std::string text =
            !locator.empty()
                ? subst(tr("PSKReporter reports now go from {0}, until it stops or Ragtime closes"), {locator})
                : subst(tr("PSKReporter reports go from {0} again"),
                        {own.empty() ? std::string(tr("your locator")) : own});
        chat_.addNote("", "", text, by, false, HostConnection::nowMs());
        refreshMessages();
        CallAfter([this]() { applySpotting(); });
    };
    // Several changes at once are drawn once.
    h.globusChanged = [this]() {
        if (globusLayersDue_) return;
        globusLayersDue_ = true;
        CallAfter([this]() {
            globusLayersDue_ = false;
            refreshGlobusLayers();
        });
    };
    // A frame of a plugin's painted layer on the globe.
    h.globusPainted = [this](const std::string& plugin, const std::string& layer, std::vector<plugin::PaintOp> ops) {
        globus_->view()->layerPainted(plugin, layer, std::move(ops));
    };
    plugins_ = std::make_unique<PluginHost>(std::move(h));
    // The globe's clicks, hover and menu, to the plugins.
    GlobusView* view = globus_->view();
    view->onClick([this](const GlobusView::Pointer& p) {
        if (plugins_) plugins_->globusClicked(p.spot, p.marks);
    });
    view->onHover([this](const GlobusView::Pointer& p) {
        if (plugins_) plugins_->globusHovered(p.spot, p.marks);
    });
    view->onMenu([this](const GlobusView::Pointer& p) { globusMenu(p.spot, p.marks); });
    chat_.setPluginHands([this]() { return plugins_ && plugins_->handWaiting(); },
                         [this]() { return plugins_ && plugins_->windowOpen(); });
    pluginTabs_ = std::make_unique<PluginTabs>(tabs_, [this](const std::string& id) -> plugin::Link* {
        return plugins_ ? plugins_->link(id) : nullptr;
    });
    plugins_->setTabs(pluginTabs_.get());
    // Painted layers on the globe: frames asked of their plugins, and
    // drawn as a tab's are.
    view->onPaintLayer(
        [this](const std::string& plugin, const std::string& layer, const plugin::GlobusFrame& frame) {
            return plugins_ && plugins_->paintGlobus(plugin, layer, frame);
        },
        [this](wxGraphicsContext* gc, const std::string& plugin, const std::vector<plugin::PaintOp>& ops) {
            if (pluginTabs_) pluginTabs_->replayOn(*gc, plugin, ops);
        });
    pluginCards_ = std::make_unique<PluginCards>(pluginTabs_.get());
    broadcast_->pluginCards(
        [this](uint64_t row, bool picked, const wxWindow* list) {
            return pluginCards_ ? pluginCards_->html("broadcast", row, picked, list) : wxString();
        },
        [this](uint64_t row, const std::string& button) {
            std::string plugin, id;
            if (pluginCards_ && plugins_ && pluginCards_->clicked("broadcast", row, plugin, id))
                plugins_->cardClicked(plugin, "broadcast", id, button);
        });
    sessionPage_->pluginCards(
        [this](uint64_t row, bool picked, const wxWindow* list) {
            return pluginCards_ ? pluginCards_->html("session", row, picked, list) : wxString();
        },
        [this](uint64_t row, const std::string& button) {
            std::string plugin, id;
            if (pluginCards_ && plugins_ && pluginCards_->clicked("session", row, plugin, id))
                plugins_->cardClicked(plugin, "session", id, button);
        });
    // The [x] on a closable tab: Search's, and every plugin's.
    tabs_->onClose([this](wxWindow* page) {
        if (page == searchPage_)
            closeSearch();
        else if (pluginTabs_)
            pluginTabs_->closedByOperator(page);
    });
    plugins_->setCallsign(protocol::normalCallsign(prefs_.callsign));
    plugins_->scan();
}

void MainFrame::pluginAppsChanged()
{
    if (!plugins_) return;
    std::vector<uint16_t> apps = plugins_->runningApps();
    // Their sealed records are mended here; other apps' are passed over.
    seals_.setAppsWanted(apps);
    broadcast::BroadcastChat::Settings s = chat_.settings();
    if (s.apps != apps)
    {
        s.apps = apps;
        chat_.setSettings(s, loadNewestItem(protocol::normalCallsign(prefs_.callsign)));
    }
    session::SessionChat::Settings ss = session_.settings();
    if (ss.apps != apps)
    {
        ss.apps = apps;
        session_.setSettings(ss);
    }
}

void MainFrame::pumpPluginSession(uint64_t nowMs)
{
    if (!plugins_) return;
    using What = session::SessionChat::AppProgress::What;
    for (const session::SessionChat::AppProgress& p : session_.takeAppProgress())
    {
        if (p.what == What::Transmitted)
            plugins_->sessionTransmitted(p.id, nowMs);
        else
            plugins_->sessionDelivered(p.id);
    }
    for (const protocol::Record& r : session_.takeApps())
    {
        const broadcast::Station* s = stations_.find(r.header.callsign);
        plugins_->heard(plugin::Path::Session, r, s != nullptr ? s->snrDb : std::nullopt,
                        locatorOf(r.header.callsign), nowMs);
    }
    // The partner's Hello came after the ragchew started: the plugins hear
    // which of them it has.
    if (!pluginPeer_.empty() && !pluginGreeted_ && session_.peer() == pluginPeer_ && session_.greeted())
    {
        pluginGreeted_ = true;
        plugins_->sessionStarted(pluginPeer_, true, session_.theirHello().apps);
    }
}

void MainFrame::appendPluginMenus(wxMenu& menu, const std::string& call, const std::string& from, bool separator)
{
    if (!plugins_) return;
    std::vector<PluginHost::Submenu> subs = plugins_->submenus(call);
    if (subs.empty()) return;
    bool connected = session_.phase() == session::SessionChat::Phase::Connected;
    bool hostUp = host_ && host_->state() == HostConnection::State::Connected && link_.groupOpen();
    if (separator) menu.AppendSeparator();
    int nextId = ID_PLUGIN_MENU;
    for (const PluginHost::Submenu& sub : subs)
    {
        auto* m = new wxMenu;
        // What each id does: an item of the plugin's, its start, or its window.
        auto actions = std::make_shared<std::map<int, std::string>>();
        const PluginHost::Plugin* p = nullptr;
        for (const auto& pp : plugins_->plugins())
            if (pp->manifest.id == sub.plugin) p = pp.get();
        bool partnerHas = false;
        if (connected && session_.peer() == call && session_.greeted() && p != nullptr)
        {
            const auto& theirs = session_.theirHello().apps;
            partnerHas = std::find(theirs.begin(), theirs.end(), p->manifest.app) != theirs.end();
        }
        auto usable = [&](const plugin::MenuItem& item) {
            switch (item.needs)
            {
                case plugin::MenuItem::Needs::Broadcast:
                    return hostUp && !prefs_.callsign.empty();
                case plugin::MenuItem::Needs::Session:
                    return partnerHas;
                default:
                    return true;
            }
        };
        auto add = [&](wxMenu& into, const plugin::MenuItem& item, auto& self) -> void {
            if (nextId > ID_PLUGIN_MENU_LAST) return;
            if (!item.items.empty())
            {
                auto* inner = new wxMenu;
                for (const plugin::MenuItem& i : item.items) self(*inner, i, self);
                into.AppendSubMenu(inner, utf8(item.label));
                return;
            }
            int id = nextId++;
            (*actions)[id] = item.id;
            if (item.check)
            {
                into.AppendCheckItem(id, utf8(item.label));
                into.Check(id, *item.check);
            }
            else
            {
                into.Append(id, utf8(item.label));
            }
            into.Enable(id, !sub.greyed && usable(item));
        };
        if (sub.waiting)
        {
            int id = nextId++;
            (*actions)[id] = "";
            m->Append(id, wxString::Format(_("Start %s"), utf8(sub.name)));
        }
        else
        {
            for (const plugin::MenuItem& item : sub.items) add(*m, item, add);
            if (!sub.items.empty()) m->AppendSeparator();
            int id = nextId++;
            (*actions)[id] = "\x01window";
            m->Append(id, wxString::Format(_("Show %s"), utf8(sub.name)));
            m->Enable(id, !sub.greyed);
        }
        std::string plugin = sub.plugin;
        m->Bind(wxEVT_MENU, [this, actions, plugin, call, from](wxCommandEvent& e) {
            auto it = actions->find(e.GetId());
            if (it == actions->end() || !plugins_) return;
            if (it->second == "\x01window")
            {
                // Its tab, if it has one open; and the plugin hears of it.
                if (pluginTabs_) pluginTabs_->show(plugin);
                plugins_->showWindow(plugin);
            }
            else
                plugins_->invoke(plugin, it->second, call, from);
        });
        menu.AppendSubMenu(m, sub.greyed ? wxString::Format(_("%s (not answering)"), utf8(sub.name)) : utf8(sub.name));
    }
}

void MainFrame::showPluginsDialog()
{
    if (!plugins_) return;
    PluginsDialog dialog(this, *plugins_);
    dialog.ShowModal();
}
