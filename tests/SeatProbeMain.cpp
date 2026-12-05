// ragtime_seat_probe: a phone seated on a desktop Ragtime, without a phone,
// for the bench (docs/ANDROID.md, "The desktop seat"). Finds seats on the
// LAN by mDNS, pairs with a code or comes back with a token, prints what
// the snapshot holds, and can say a line on D2G or send a file.
//
//   ragtime_seat_probe --find
//   ragtime_seat_probe --host 127.0.0.1 --code 123456
//   ragtime_seat_probe --host 127.0.0.1 --id ID --token TOKEN --say "hello"
//   ragtime_seat_probe ... --send-file PATH      (broadcast an upload)
//   ragtime_seat_probe ... --act qsy=7110000 --act auto-alc=true   (any desk action, in turn)
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include "ragtime/client/Mdns.h"
#include "ragtime/client/Wire.h"
#include "ragtime/json/Json.h"

using namespace ragtime;

namespace
{
uint64_t nowMs()
{
    return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

int find(int seconds)
{
    const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return 1;
    int yes = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    sockaddr_in group{};
    group.sin_family = AF_INET;
    group.sin_port = htons(client::mdns::PORT);
    std::memcpy(&group.sin_addr.s_addr, client::mdns::GROUP.data(), 4);
    unsigned char loop = 1;
    ::setsockopt(fd, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof loop);
    // A one-shot query from a port of our own: the answer comes straight back.
    const auto question = client::mdns::query();
    ::sendto(fd, question.data(), question.size(), 0, (sockaddr*)&group, sizeof group);
    const uint64_t until = nowMs() + (uint64_t)seconds * 1000;
    int heard = 0;
    while (nowMs() < until)
    {
        pollfd p{fd, POLLIN, 0};
        if (::poll(&p, 1, 200) <= 0) continue;
        std::vector<uint8_t> packet(9000);
        const ssize_t n = ::recv(fd, packet.data(), packet.size(), 0);
        if (n <= 0) continue;
        packet.resize((size_t)n);
        if (auto f = client::mdns::found(packet))
        {
            std::printf("%s at %u.%u.%u.%u port %u\n", f->instance.c_str(), f->address[0], f->address[1], f->address[2],
                        f->address[3], f->port);
            heard++;
        }
    }
    ::close(fd);
    if (heard == 0) std::printf("No seat answered\n");
    return heard > 0 ? 0 : 1;
}

int connectTo(const std::string& host, int port)
{
    addrinfo hints{}, *found = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (::getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &found) != 0 || found == nullptr) return -1;
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    const bool ok = fd >= 0 && ::connect(fd, found->ai_addr, found->ai_addrlen) == 0;
    ::freeaddrinfo(found);
    if (!ok)
    {
        if (fd >= 0) ::close(fd);
        return -1;
    }
    ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    return fd;
}

void summarize(const std::string& snapshot)
{
    json::Value v;
    if (!json::parse(snapshot, v, nullptr)) return;
    auto count = [&](const char* key) {
        const json::Value* a = v.arrayAt(key);
        return a ? a->items.size() : (size_t)0;
    };
    std::printf("ready %s, phase %d, peer %s, %zu broadcast lines, %zu session lines, %zu stations, %zu files\n",
                v.boolAt("ready").value_or(false) ? "yes" : "no", (int)v.numberAt("phase").value_or(0),
                v.stringAt("peer") ? v.stringAt("peer")->c_str() : "", count("broadcast"), count("session"),
                count("stations"), count("files"));
    // A desktop's rig, when the snapshot has one.
    if (const json::Value* rig = v.objectAt("rig"))
        std::printf("  rig: dial %.0f Hz %s, can tune %s, tuner %s, receive only %s, SWR trip %s, Auto ALC %s\n",
                    rig->numberAt("dial").value_or(0), rig->stringAt("band") ? rig->stringAt("band")->c_str() : "",
                    rig->boolAt("canTune").value_or(false) ? "yes" : "no",
                    rig->boolAt("hasTuner").value_or(false) ? "yes" : "no",
                    rig->boolAt("receiveOnly").value_or(false) ? "yes" : "no",
                    rig->boolAt("swrTripped").value_or(false) ? "yes" : "no",
                    rig->boolAt("autoAlc").value_or(false) ? "on" : "off");
}
} // namespace

int main(int argc, char** argv)
{
    std::string host = "127.0.0.1", code, id, token, say, sendFile;
    int port = client::wire::DEFAULT_PORT, seconds = 10;
    std::vector<std::pair<std::string, std::string>> acts;
    for (int i = 1; i < argc; i++)
    {
        const std::string a = argv[i];
        auto next = [&]() { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (a == "--find") return find(3);
        else if (a == "--host") host = next();
        else if (a == "--port") port = std::stoi(next());
        else if (a == "--code") code = next();
        else if (a == "--id") id = next();
        else if (a == "--token") token = next();
        else if (a == "--say") say = next();
        else if (a == "--send-file") sendFile = next();
        else if (a == "--seconds") seconds = std::stoi(next());
        else if (a == "--act")
        {
            const std::string nv = next();
            const auto eq = nv.find('=');
            acts.push_back({nv.substr(0, eq), eq == std::string::npos ? std::string() : nv.substr(eq + 1)});
        }
        else
        {
            std::fprintf(stderr, "usage: ragtime_seat_probe --find | [--host H] [--port P] (--code C | --id ID --token T) "
                                 "[--say TEXT] [--send-file PATH] [--act NAME=VALUE]... [--seconds N]\n");
            return 2;
        }
    }
    const int fd = connectTo(host, port);
    if (fd < 0)
    {
        std::fprintf(stderr, "No seat at %s port %d\n", host.c_str(), port);
        return 1;
    }
    client::SeatClient seat("Seat probe", code, id, token);
    const uint64_t until = nowMs() + (uint64_t)seconds * 1000;
    bool said = false, printed = false;
    uint64_t act = 0, upload = 0, desk = 0;
    size_t nextAct = 0;
    uint64_t lastRev = 0;
    while (nowMs() < until)
    {
        pollfd p{fd, POLLIN, 0};
        ::poll(&p, 1, 50);
        char buffer[65536];
        for (;;)
        {
            const ssize_t n = ::recv(fd, buffer, sizeof buffer, 0);
            if (n == 0)
            {
                std::printf("The seat closed the connection\n");
                ::close(fd);
                return seat.state() == client::SeatClient::State::Ready ? 0 : 1;
            }
            if (n < 0) break;
            seat.receive(std::string(buffer, (size_t)n), nowMs());
        }
        seat.tick(nowMs());
        if (seat.state() == client::SeatClient::State::Refused)
        {
            std::printf("Refused: %s\n", seat.why().c_str());
            ::close(fd);
            return 1;
        }
        if (seat.state() == client::SeatClient::State::Ready && !printed)
        {
            printed = true;
            std::printf("Seated at %s (%s)\nid %s\ntoken %s\n", seat.deskCall().c_str(), seat.deskProgram().c_str(),
                        seat.id().c_str(), seat.token().c_str());
        }
        if (seat.rev() != lastRev)
        {
            lastRev = seat.rev();
            std::printf("rev %llu: ", (unsigned long long)lastRev);
            summarize(seat.snapshot());
        }
        if (seat.state() == client::SeatClient::State::Ready && !said && seat.rev() > 0)
        {
            said = true;
            if (!say.empty()) act = seat.act("broadcast", say);
            if (!sendFile.empty())
            {
                std::ifstream in(sendFile, std::ios::binary);
                const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), {});
                const auto slash = sendFile.find_last_of('/');
                upload = seat.put(slash == std::string::npos ? sendFile : sendFile.substr(slash + 1), bytes);
            }
        }
        if (act != 0)
            if (auto done = seat.take(act))
            {
                std::printf("broadcast: %s %s\n", done->ok ? "sent" : "not sent", done->error.c_str());
                act = 0;
            }
        // The --act actions, one at a time, each once the last is done.
        if (said && desk == 0 && nextAct < acts.size())
            desk = seat.act(acts[nextAct].first, acts[nextAct].second);
        if (desk != 0)
            if (auto done = seat.take(desk))
            {
                std::printf("%s: %s %s\n", acts[nextAct].first.c_str(), done->ok ? "done" : "not done",
                            done->error.c_str());
                desk = 0;
                nextAct++;
            }
        if (upload != 0)
            if (auto done = seat.take(upload))
            {
                std::printf("upload: %s %s\n", done->ok ? done->path.c_str() : "failed", done->error.c_str());
                upload = 0;
                if (done->ok) act = seat.act("file-broadcast", done->path);
            }
        const std::string out = seat.output();
        size_t sent = 0;
        while (sent < out.size())
        {
            const ssize_t n = ::send(fd, out.data() + sent, out.size() - sent, MSG_NOSIGNAL);
            if (n > 0) sent += (size_t)n;
            else if (errno == EAGAIN) std::this_thread::sleep_for(std::chrono::milliseconds(5));
            else break;
        }
    }
    ::close(fd);
    return seat.state() == client::SeatClient::State::Ready ? 0 : 1;
}
