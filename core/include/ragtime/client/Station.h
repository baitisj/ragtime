#ifndef RAGTIME_CLIENT_STATION_H
#define RAGTIME_CLIENT_STATION_H

#include <string>
#include <vector>

#include "ragtime/broadcast/BroadcastChat.h"
#include "ragtime/broadcast/BroadcastLog.h"
#include "ragtime/broadcast/Seals.h"
#include "ragtime/broadcast/Stations.h"
#include "ragtime/broadcast/BroadcastFiles.h"
#include "ragtime/files/FileTraffic.h"
#include "ragtime/gearbox/Gearbox.h"
#include "ragtime/json/Json.h"
#include "ragtime/session/SessionChat.h"
#include "ragtime/session/SessionLog.h"

namespace ragtime::client
{
// One station's engines behind a JSON snapshot and string actions, for a
// screen that is not the desktop's: Raggety on Android today, and what a
// desktop Ragtime will serve to a phone on the LAN. Socket-free, as the
// engines are: its owner moves the modem's bytes in and out (receive,
// output) and serializes every call on one thread. Text crosses as UTF-8
// bytes, which also keeps JNI's modified UTF-8 away from emoji.
class Station
{
public:
    struct Options
    {
        // How the station's Hello names its program, "Raggety 0.3.0 (4)".
        std::string program = "Ragtime";
        // Pictures up to 64 KB come without asking: only where the screen
        // can show them (its codecs are outside core).
        bool pictures = false;
    };
    Station(const std::string& call, const std::string& locator, const std::string& directory, uint64_t now,
            const Options& options);
    ~Station();
    Station(const Station&) = delete;
    Station& operator=(const Station&) = delete;

    void connected(uint64_t now);
    void disconnected(uint64_t now);
    void dataPort(bool up, uint64_t now);
    void receive(int port, const std::vector<uint8_t>& bytes, uint64_t now);
    std::vector<uint8_t> output(int port, uint64_t now);
    void tick(uint64_t now);
    bool action(const std::string& name, const std::string& value, uint64_t now);
    std::string snapshot(uint64_t now) const;
    // What a plugin that may read the station gets (client::deskState).
    ragtime::json::Value deskState(const std::vector<std::string>& sections, uint64_t now) const;
    // An inline picture's bytes as they stand, for the screen to decode
    // off the worker: "s:ID" one in the ragchew, "b:ID" one on D2G (either
    // still arriving, any first part of it the whole picture), or "p:PATH" a
    // finished one, under this station's own folder. Empty if there are none.
    std::vector<uint8_t> pictureBytes(const std::string& key, uint64_t now) const;
    const link::HostLink& link() const { return link_; }

private:
    void events(uint64_t now);
    void saveNumber();
    void loadFileState(uint64_t now);
    void saveFileState();
    void collectFiles(uint64_t now);
    bool fileAction(const std::string& name, const std::string& value, uint64_t now);
    // The gearshift (StationGear.cpp).
    void loadGear();
    void saveGear();
    void hostModes();
    void updateGear(uint64_t now);
    std::string broadcastMode() const;
    bool autoWaiting() const;
    bool gearAction(const std::string& name, const std::string& value);
    link::HostLink link_;
    broadcast::BroadcastChat broadcast_;
    broadcast::BroadcastLog broadcastLog_;
    broadcast::Stations stations_;
    broadcast::Seals seals_;
    broadcast::BroadcastFiles broadcastFiles_;
    session::SessionChat session_;
    session::SessionLog sessionLog_;
    files::SessionFiles sessionFiles_;
    files::FileHistory fileHistory_;
    files::FileTraffic fileTraffic_;
    std::string savedFileState_;
    std::vector<std::string> fileLogOther_;
    // This ragchew's finished files, shown in its thread until the next
    // session reads them back from the session log.
    std::vector<session::Message> sessionFileLines_;
    gearbox::Gearshift gearshift_;
    std::string savedGear_;
    std::string savedGearMode_;     // the gear chosen last time, until the host's MODES are in
    std::string directory_;
    uint32_t savedNumber_ = 0;
    uint64_t now_ = 0;
};
} // namespace ragtime::client
#endif
