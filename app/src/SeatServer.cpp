#include "SeatServer.h"

#include "ragtime/Translate.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <utility>

#include <wx/time.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
using SocketLength = int;
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using SocketLength = socklen_t;
#endif

namespace
{
constexpr int TICK_MS = 100;
const int ID_SERVER = 1;
const int ID_SEAT = 2;
// Phones at once; a fifth is turned away.
constexpr size_t MAX_SEATS = 4;
// A phone that isn't reading: its snapshots wait until it catches up.
constexpr size_t BACKLOG_BYTES = 2 * 1024 * 1024;
// mDNS records live this long in a phone's cache.
constexpr uint32_t MDNS_TTL_S = 120;

uint64_t nowMs() { return (uint64_t)wxGetUTCTimeMillis().GetValue(); }

void closeSocket(intptr_t fd)
{
#ifdef _WIN32
    ::closesocket((SOCKET)fd);
#else
    ::close((int)fd);
#endif
}

// The address this computer has on the network a multicast goes out on,
// or failing that the one a default route uses. No packet is sent.
std::array<uint8_t, 4> localAddress()
{
    std::array<uint8_t, 4> out{};
    const std::array<uint8_t, 4> towardsAll[] = {ragtime::client::mdns::GROUP, {192, 0, 2, 1}};
    for (const auto& towards : towardsAll)
    {
        intptr_t fd = (intptr_t)::socket(AF_INET, SOCK_DGRAM, 0);
        if (fd < 0) continue;
        sockaddr_in to{};
        to.sin_family = AF_INET;
        to.sin_port = htons(9);
        std::memcpy(&to.sin_addr.s_addr, towards.data(), 4);
        sockaddr_in mine{};
        SocketLength length = sizeof mine;
        const bool ok = ::connect((int)fd, (sockaddr*)&to, sizeof to) == 0 &&
                        ::getsockname((int)fd, (sockaddr*)&mine, &length) == 0 && mine.sin_addr.s_addr != 0;
        closeSocket(fd);
        if (ok)
        {
            std::memcpy(out.data(), &mine.sin_addr.s_addr, 4);
            return out;
        }
    }
    return out;
}
} // namespace

SeatServer::SeatServer(ragtime::client::Desk& desk, const std::string& program)
    : desk_(desk), program_(program), timer_(this)
{
    Bind(wxEVT_SOCKET, &SeatServer::onSocket, this);
    Bind(wxEVT_TIMER, &SeatServer::onTimer, this);
}

SeatServer::~SeatServer()
{
    stop();
}

bool SeatServer::start(int port, const std::string& call, std::string& why)
{
    stop();
    call_ = call;
    wxIPV4address address;
    address.AnyAddress();
    address.Service((unsigned short)port);
    auto* server = new wxSocketServer(address, wxSOCKET_NOWAIT | wxSOCKET_REUSEADDR);
    if (!server->IsOk())
    {
        server->Destroy();
        why = ragtime::subst(ragtime::tr("Port {0} is taken: is another Ragtime listening for phones?"), {std::to_string(port)});
        return false;
    }
    server_ = server;
    port_ = port;
    server_->SetEventHandler(*this, ID_SERVER);
    server_->SetNotify(wxSOCKET_CONNECTION_FLAG);
    server_->Notify(true);
    openMdns();
    savedChanges_ = pairing_.changes();
    timer_.Start(TICK_MS);
    return true;
}

void SeatServer::stop()
{
    timer_.Stop();
    while (!seats_.empty()) drop(seats_.size() - 1);
    closeMdns();
    if (server_ != nullptr)
    {
        server_->Notify(false);
        server_->Destroy();
        server_ = nullptr;
    }
    pairing_.close();
}

std::string SeatServer::address() const
{
    const auto a = service_.address == std::array<uint8_t, 4>{} ? localAddress() : service_.address;
    return std::to_string(a[0]) + "." + std::to_string(a[1]) + "." + std::to_string(a[2]) + "." + std::to_string(a[3]);
}

std::vector<std::string> SeatServer::seated() const
{
    std::vector<std::string> out;
    for (const auto& seat : seats_)
        if (seat->host->welcomed() && !seat->host->finished()) out.push_back(seat->host->phoneName());
    return out;
}

void SeatServer::accept()
{
    wxSocketBase* socket = server_->Accept(false);
    if (socket == nullptr) return;
    if (seats_.size() >= MAX_SEATS)
    {
        socket->Destroy();
        return;
    }
    socket->SetFlags(wxSOCKET_NOWAIT);
    socket->SetEventHandler(*this, ID_SEAT);
    socket->SetNotify(wxSOCKET_INPUT_FLAG | wxSOCKET_OUTPUT_FLAG | wxSOCKET_LOST_FLAG);
    socket->Notify(true);
    auto seat = std::make_unique<Seat>();
    seat->socket = socket;
    seat->host = std::make_unique<ragtime::client::SeatHost>(desk_, pairing_, program_, call_, nowMs());
    seats_.push_back(std::move(seat));
    pump(*seats_.back());
}

void SeatServer::onSocket(wxSocketEvent& event)
{
    if (event.GetId() == ID_SERVER)
    {
        if (event.GetSocketEvent() == wxSOCKET_CONNECTION && server_ != nullptr) accept();
        return;
    }
    size_t index = 0;
    while (index < seats_.size() && seats_[index]->socket != event.GetSocket()) index++;
    if (index == seats_.size()) return;
    Seat& seat = *seats_[index];
    switch (event.GetSocketEvent())
    {
        case wxSOCKET_INPUT:
        {
            char buffer[16384];
            for (;;)
            {
                seat.socket->Read(buffer, sizeof buffer);
                const size_t n = seat.socket->LastReadCount();
                if (n == 0) break;
                seat.host->receive(buffer, n, nowMs());
            }
            break;
        }
        case wxSOCKET_OUTPUT:
            break;
        case wxSOCKET_LOST:
            drop(index);
            return;
        default:
            break;
    }
    pump(seat);
}

void SeatServer::pump(Seat& seat)
{
    seat.out += seat.host->output();
    while (!seat.out.empty())
    {
        seat.socket->Write(seat.out.data(), (wxUint32)std::min<size_t>(seat.out.size(), 1 << 20));
        const size_t n = seat.socket->LastWriteCount();
        if (n == 0) break;
        seat.out.erase(0, n);
    }
    if (seat.host->welcomed() && !seat.noted)
    {
        seat.noted = true;
        if (onNote) onNote(ragtime::subst(ragtime::tr("{0} is seated here"), {seat.host->phoneName()}));
    }
}

void SeatServer::drop(size_t index)
{
    Seat& seat = *seats_[index];
    if (seat.noted && onNote) onNote(ragtime::subst(ragtime::tr("{0} has left its seat"), {seat.host->phoneName()}));
    seat.socket->Notify(false);
    seat.socket->Destroy();
    seats_.erase(seats_.begin() + (std::ptrdiff_t)index);
}

void SeatServer::onTimer(wxTimerEvent&)
{
    const uint64_t now = nowMs();
    for (size_t i = seats_.size(); i-- > 0;)
    {
        Seat& seat = *seats_[i];
        if (seat.out.size() < BACKLOG_BYTES) seat.host->tick(now);
        pump(seat);
        if (seat.host->finished())
        {
            // Its last words out first, or two seconds at most.
            if (seat.finishedMs == 0) seat.finishedMs = now;
            if (seat.out.empty() || now > seat.finishedMs + 2000) drop(i);
        }
    }
    if (pairing_.changes() != savedChanges_)
    {
        savedChanges_ = pairing_.changes();
        if (onPhonesChanged) onPhonesChanged();
    }
    pollMdns(now);
}

//-------------------------------------------------------------------------
// mDNS
//-------------------------------------------------------------------------

void SeatServer::openMdns()
{
    closeMdns();
    service_ = ragtime::client::mdns::Service();
    service_.instance = "Ragtime " + call_;
    service_.host = ragtime::client::mdns::hostLabel("ragtime-" + call_);
    service_.port = (uint16_t)port_;
    service_.address = localAddress();
    service_.txt = {"seat=" + std::to_string(ragtime::client::wire::VERSION), "call=" + call_};
    if (service_.address == std::array<uint8_t, 4>{})
    {
        mdnsWhy_ = ragtime::tr("This computer has no network address to give");
        return;
    }
    intptr_t fd = (intptr_t)::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
    {
        mdnsWhy_ = ragtime::tr("No UDP socket for mDNS");
        return;
    }
    int yes = 1;
    ::setsockopt((int)fd, SOL_SOCKET, SO_REUSEADDR, (const char*)&yes, sizeof yes);
#ifdef SO_REUSEPORT
    ::setsockopt((int)fd, SOL_SOCKET, SO_REUSEPORT, (const char*)&yes, sizeof yes);
#endif
    sockaddr_in any{};
    any.sin_family = AF_INET;
    any.sin_port = htons(ragtime::client::mdns::PORT);
    any.sin_addr.s_addr = htonl(INADDR_ANY);
    ip_mreq group{};
    std::memcpy(&group.imr_multiaddr.s_addr, ragtime::client::mdns::GROUP.data(), 4);
    group.imr_interface.s_addr = htonl(INADDR_ANY);
    if (::bind((int)fd, (sockaddr*)&any, sizeof any) != 0 ||
        ::setsockopt((int)fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, (const char*)&group, sizeof group) != 0)
    {
        closeSocket(fd);
        mdnsWhy_ = ragtime::tr("UDP port 5353 is not to be had");
        return;
    }
    const unsigned char ttl = 255, loop = 1;
    ::setsockopt((int)fd, IPPROTO_IP, IP_MULTICAST_TTL, (const char*)&ttl, sizeof ttl);
    ::setsockopt((int)fd, IPPROTO_IP, IP_MULTICAST_LOOP, (const char*)&loop, sizeof loop);
#ifdef _WIN32
    u_long nonBlocking = 1;
    ::ioctlsocket((SOCKET)fd, FIONBIO, &nonBlocking);
#else
    ::fcntl((int)fd, F_SETFL, ::fcntl((int)fd, F_GETFL, 0) | O_NONBLOCK);
#endif
    mdns_ = fd;
    mdnsWhy_.clear();
    // Said twice at the start, a second apart (RFC 6762, 8.3).
    announcements_ = 2;
    announceAtMs_ = 0;
}

void SeatServer::closeMdns()
{
    if (mdns_ < 0) return;
    sendMdns(ragtime::client::mdns::answer(service_, 0), nullptr); // goodbye
    closeSocket(mdns_);
    mdns_ = -1;
}

void SeatServer::sendMdns(const std::vector<uint8_t>& packet, const void* to)
{
    sockaddr_in group{};
    group.sin_family = AF_INET;
    group.sin_port = htons(ragtime::client::mdns::PORT);
    std::memcpy(&group.sin_addr.s_addr, ragtime::client::mdns::GROUP.data(), 4);
    const sockaddr* where = to != nullptr ? (const sockaddr*)to : (const sockaddr*)&group;
    ::sendto((int)mdns_, (const char*)packet.data(), (int)packet.size(), 0, where, sizeof group);
}

void SeatServer::pollMdns(uint64_t now)
{
    if (mdns_ < 0) return;
    if (announcements_ > 0 && now >= announceAtMs_)
    {
        sendMdns(ragtime::client::mdns::answer(service_, MDNS_TTL_S), nullptr);
        announcements_--;
        announceAtMs_ = now + 1000;
    }
    std::vector<uint8_t> packet(9000);
    for (int i = 0; i < 32; i++)
    {
        sockaddr_in from{};
        SocketLength length = sizeof from;
        const auto n = ::recvfrom((int)mdns_, (char*)packet.data(), (int)packet.size(), 0, (sockaddr*)&from, &length);
        if (n <= 0) break;
        const std::vector<uint8_t> got(packet.begin(), packet.begin() + n);
        const auto asked = ragtime::client::mdns::asks(got, service_, ntohs(from.sin_port));
        if (!asked.asks) continue;
        const auto reply = ragtime::client::mdns::answer(service_, MDNS_TTL_S, asked.id);
        sendMdns(reply, asked.unicast ? &from : nullptr);
        // A one-shot asker on its own port hears it there; the rest of the
        // LAN's caches hear it too.
        if (asked.unicast && ntohs(from.sin_port) == ragtime::client::mdns::PORT) sendMdns(reply, nullptr);
    }
}
