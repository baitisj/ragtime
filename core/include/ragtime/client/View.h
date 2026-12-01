// A station's engines as a screen that is not the desktop's sees them: one
// JSON snapshot, and the actions on files and the gearshift that go by the
// snapshot's keys. client::Station serves its own engines this way, for
// Raggety; a desktop Ragtime serves MainFrame's the same way to a phone
// seated on it (client::Wire). Socket-free, as the engines are.
#ifndef RAGTIME_CLIENT_VIEW_H
#define RAGTIME_CLIENT_VIEW_H

#include <cstdint>
#include <string>
#include <vector>

#include "ragtime/broadcast/BroadcastChat.h"
#include "ragtime/broadcast/BroadcastFiles.h"
#include "ragtime/broadcast/Stations.h"
#include "ragtime/files/FileTraffic.h"
#include "ragtime/gearbox/Gearbox.h"
#include "ragtime/link/HostLink.h"
#include "ragtime/session/SessionChat.h"

namespace ragtime::client
{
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
};

// The whole snapshot, one JSON object (docs/ANDROID.md): the link, both
// chats, the stations, the files and the gearshift.
std::string snapshot(const Engines& e, uint64_t now);
std::string fileSnapshot(const Engines& e, uint64_t now);
std::string gearSnapshot(const gearbox::Gearshift& gearshift, bool autoWaiting);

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
