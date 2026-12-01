#ifndef RAGTIME_SEAT_SERVER_H
#define RAGTIME_SEAT_SERVER_H

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <wx/event.h>
#include <wx/socket.h>
#include <wx/timer.h>

#include "ragtime/client/Mdns.h"
#include "ragtime/client/Wire.h"

// The desktop seat (docs/ANDROID.md, "The desktop seat"): phones running
// Raggety sit at this station over the LAN. A TCP port where each phone's
// connection speaks client::Wire to the window's engines (the Desk), and
// a small mDNS responder so a phone finds it as _ragtime._tcp with no
// address typed. Off unless Settings > Station turns it on; pairing only
// while the Phones dialog is open.
class SeatServer : public wxEvtHandler
{
public:
    SeatServer(ragtime::client::Desk& desk, const std::string& program);
    ~SeatServer() override;

    // Listening on port, announced under call. False, with why, when the
    // port can't be had.
    bool start(int port, const std::string& call, std::string& why);
    void stop();
    bool running() const { return server_ != nullptr; }
    int port() const { return port_; }
    // Whether mDNS is answering, and why not.
    bool announced() const { return mdns_ >= 0; }
    const std::string& mdnsWhy() const { return mdnsWhy_; }
    // This computer's address on the LAN, as a phone would type it.
    std::string address() const;

    ragtime::client::Pairing& pairing() { return pairing_; }
    // The phones sitting here now, by name.
    std::vector<std::string> seated() const;

    // The paired phones changed: save them (Prefs).
    std::function<void()> onPhonesChanged;
    // A phone sat down or left: a line for the status bar.
    std::function<void(const std::string&)> onNote;

private:
    struct Seat
    {
        wxSocketBase* socket = nullptr;
        std::unique_ptr<ragtime::client::SeatHost> host;
        std::string out;
        bool noted = false;          // its arrival told
        uint64_t finishedMs = 0;     // when its host said it was done
    };

    void onSocket(wxSocketEvent& event);
    void onTimer(wxTimerEvent& event);
    void accept();
    void pump(Seat& seat);
    void drop(size_t index);
    void openMdns();
    void closeMdns();
    void pollMdns(uint64_t now);
    void sendMdns(const std::vector<uint8_t>& packet, const void* to);

    ragtime::client::Desk& desk_;
    std::string program_;
    std::string call_;
    ragtime::client::Pairing pairing_;
    uint64_t savedChanges_ = 0;
    wxSocketServer* server_ = nullptr;
    int port_ = 0;
    std::vector<std::unique_ptr<Seat>> seats_;
    wxTimer timer_;
    // mDNS: a plain UDP socket (wxDatagramSocket can't join a group).
    intptr_t mdns_ = -1;
    std::string mdnsWhy_;
    ragtime::client::mdns::Service service_;
    uint64_t announceAtMs_ = 0;
    int announcements_ = 0;
};

#endif
