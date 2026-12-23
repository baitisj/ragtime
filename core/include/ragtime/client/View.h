// A station's engines as a screen that is not the desktop's sees them: one
// JSON snapshot, and the actions on files and the gearshift that go by the
// snapshot's keys. client::Station serves its own engines this way, for
// Raggety; a desktop Ragtime serves MainFrame's the same way to a phone
// seated on it (client::Wire). Socket-free, as the engines are.
#ifndef RAGTIME_CLIENT_VIEW_H
#define RAGTIME_CLIENT_VIEW_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "ragtime/broadcast/BroadcastChat.h"
#include "ragtime/broadcast/BroadcastFiles.h"
#include "ragtime/broadcast/Stations.h"
#include "ragtime/files/FileTraffic.h"
#include "ragtime/gearbox/Gearbox.h"
#include "ragtime/json/Json.h"
#include "ragtime/link/HostLink.h"
#include "ragtime/session/SessionChat.h"

namespace ragtime::client
{
// The rig as a desktop Ragtime has it, for a screen seated there: the
// snapshot's "rig" member (docs/ANDROID.md, "The desktop seat"). Raggety
// on its own has no rig, and its snapshot no "rig".
struct Rig
{
    uint64_t dialHz = 0;              // 0: the dial isn't read
    bool canTune = false;             // a qsy would go to the rig now
    bool hasTuner = false;            // an antenna tuner atu-tune can start,
    std::string tunerRefusal;         // and why it won't now ("" when it will)
    bool receiveOnly = false;         // sending held, and why
    std::string receiveOnlyWhy;
    bool swrTripped = false;          // the SWR trip holds sending, and its reading
    std::string swrTrip;
    std::optional<double> swr;        // the last burst's SWR peak
    bool autoAlc = false;
    std::optional<double> txLevelDb;  // data2g-host's TXPOWER, when it gives one
};

// The engines a snapshot is made from. sessionFileLines: this ragchew's
// finished files, shown in its thread until the next session reads them
// back from the session log. autoWaiting: the gearshift's Auto has heard
// nobody yet, so no gear is in effect (Raggety's rule; the desktop's is
// always false).
struct Engines
{
    const link::HostLink& link;
    const broadcast::BroadcastChat& broadcast;
    const session::SessionChat& session;
    const broadcast::Stations& stations;
    const files::SessionFiles& sessionFiles;
    const broadcast::BroadcastFiles& broadcastFiles;
    const files::FileTraffic& fileTraffic;
    const files::FileHistory& fileHistory;
    const gearbox::Gearshift& gearshift;
    const std::vector<session::Message>& sessionFileLines;
    bool autoWaiting = false;
    const Rig* rig = nullptr;
    // The hot frequencies' file as it stands (radio::parseHotFrequencies),
    // where there is a rig to take to one: the snapshot's "hot" member.
    const std::string* hot = nullptr;
};

// The whole snapshot, one JSON object (docs/ANDROID.md): the link, both
// chats, the stations, the files and the gearshift, and the rig when
// there is one.
std::string snapshot(const Engines& e, uint64_t now);
std::string rigSnapshot(const Rig& rig);
// "hot": the list read (entries, and the lines skipped), and the file's own
// text, for the phone to edit and send back whole (hot-list).
std::string hotSnapshot(const std::string& text);
std::string fileSnapshot(const Engines& e, uint64_t now);
std::string gearSnapshot(const gearbox::Gearshift& gearshift, bool autoWaiting);

// What a plugin that may read the station gets from state.get
// (docs/PLUGINS.md, "Reading the station"): the sections named, each by
// its name in plugin::deskSections(), with typed values, snake_case names
// and times in Unix seconds, as the plugin API has them. "rig" is null
// where there is no rig. call and locator are the operator's own.
ragtime::json::Value deskState(const Engines& e, const std::vector<std::string>& sections, const std::string& call,
                      const std::string& locator, uint64_t now);

// The longest hot frequency list a phone is given or may send back.
constexpr size_t MAX_HOT_LIST_BYTES = 32 * 1024;

// What qsy asks for: the dial in Hz ("7110000"), and after it, if the pick
// names one, the bandwidth as the hot frequencies' file has it ("7110000
// 500", "7110000 wide"), which sets the 500 Hz switch. Nothing when it is
// neither, or outside 100 kHz to 500 MHz.
struct QsyAsk
{
    uint64_t hz = 0;
    std::optional<bool> narrow;
};
std::optional<QsyAsk> qsyAsk(const std::string& value);

// A live picture's bytes as they stand: "s:ID" one in the ragchew, "b:ID"
// one on D2G. Empty for any other key.
std::vector<uint8_t> livePictureBytes(const files::SessionFiles& sessionFiles,
                                      const broadcast::BroadcastFiles& broadcastFiles, const std::string& key);

// The engines a file's buttons act on, and where received files go.
struct FileEngines
{
    files::SessionFiles& sessionFiles;
    broadcast::BroadcastFiles& broadcastFiles;
    files::FileHistory& fileHistory;
    files::FileTraffic& fileTraffic;
    const session::SessionChat& session;
    std::string receivedFolder;
};

// file-receive, file-decline, file-cancel, file-forget and file-resume, on
// a snapshot key ("s:ID", "b:ID", "k:ID", "h:ID"). False when it can't
// (error says why, when there is a reason to give); throws on a key that
// isn't one.
bool keyedFileAction(FileEngines& e, const std::string& action, const std::string& key, uint64_t now,
                     std::string& error);

// gear-auto ("true" or not), gear (a gear on the ladder, by Data2G's name;
// it turns Auto off) and gear-path (a path's key). True when it changed
// something worth saving; throws on another action.
bool gearAction(gearbox::Gearshift& gearshift, const std::string& action, const std::string& value);
} // namespace ragtime::client
#endif
