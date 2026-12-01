// The little multicast DNS (RFC 6762, with DNS-SD, RFC 6763) a desktop
// Ragtime needs so a phone on the LAN finds its seat with no address
// typed: questions read, and an answer naming the service, its port and
// the computer's address. Packets only: the app owns the socket.
#ifndef RAGTIME_CLIENT_MDNS_H
#define RAGTIME_CLIENT_MDNS_H

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ragtime::client::mdns
{
constexpr uint16_t PORT = 5353;
// 224.0.0.251, mDNS's IPv4 group.
constexpr std::array<uint8_t, 4> GROUP = {224, 0, 0, 251};

struct Service
{
    std::string instance;        // "Ragtime AG7EW", one label
    std::string type = "_ragtime._tcp";
    std::string host;            // "ragtime-ag7ew", one label (".local" added)
    uint16_t port = 0;
    std::array<uint8_t, 4> address{};
    std::vector<std::string> txt; // "seat=1", "call=AG7EW"
};

// What a query asks of this service: nothing, or an answer, and whether
// the asker wants it unicast (the QU bit, or a one-shot query from a port
// other than 5353).
struct Asked
{
    bool asks = false;
    bool unicast = false;
    uint16_t id = 0;
};
Asked asks(const std::vector<uint8_t>& packet, const Service& service, uint16_t fromPort);

// The answer: PTR, SRV, TXT and A, ttl seconds (0 says goodbye). id is the
// query's for a one-shot (legacy) query, else 0.
std::vector<uint8_t> answer(const Service& service, uint32_t ttl, uint16_t id = 0);

// A question for the service type's PTR, as a phone asks.
std::vector<uint8_t> query(const std::string& type = "_ragtime._tcp");

// A service named in an answer: its instance, port and address, when the
// packet gives all three.
struct Found
{
    std::string instance;
    std::string host;
    uint16_t port = 0;
    std::array<uint8_t, 4> address{};
};
std::optional<Found> found(const std::vector<uint8_t>& packet, const std::string& type = "_ragtime._tcp");

// A DNS label of what a callsign allows: letters, digits and '-', lower case.
std::string hostLabel(const std::string& call);
} // namespace ragtime::client::mdns
#endif
