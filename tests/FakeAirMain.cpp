// ragtime_fake_air: a bench for trying Ragtime without Data2G. It runs
// fake data2g-hosts on one shared air (tests/FakeHost.h) and a few
// stations of its own that check in, chat and answer, so the station list,
// Globus and the Broadcast tab have something to show. The bots that take
// sessions answer a Call and ragchew: they answer what you type, and
// leave after you send 73. They react to about one line in two, on D2G
// and in a ragchew: 73 to a 73, a wave to a CQ, and otherwise a thumbs
// up, a laugh, a cheer or FB.
//
//   ragtime_fake_air [--bots N] [--airtime MS] [--call CALL] [--fade] [--rate BPS]
//                    [--loss PCT] [--files] [--voice] [--voice-file FILE.sot] [--no-snr] [--no-cut]
//                    [--no-reasons] [--no-hands] [--no-rxmode] [--no-rxfrom] [--no-calls] [--lose-headers PCT] [--newer PCT] [--status-keys] [--app-bot tictactoe|telautograph] [--plain-kiss [BYTES]]
//                    [--rig PORT [--dial HZ] [--dial-hop] [--rig-vfo] [--rig-yaesu] [--rig-no-tuner] [--rig-swr X]
//                     [--rig-noise DB]] [--pskr PORT]
//   ragtime_fake_air --replay FILE|FOLDER... [--from TIME] [--speed X]
//
// --call CALL has the first bot that takes sessions call CALL half a
// minute in, for an incoming session, and offer you its bulletin, a small
// text file, once the session has run 20 s. In any ragchew a bot offers
// its bulletin again when you mention a file ("send the file again"), and
// saves whatever you send it (in the temp folder) and says so. --fade puts the bots' sessions into
// a 45 s fade every two minutes, so Link quiet shows. --rate BPS carries
// session bytes at most that fast (default 400 bytes a second), so files
// take a while and show their progress. A call from host A
// or B is answered on its second try, so "try 2 of 5" shows.
// --voice-file FILE.sot has the bots offer that voice message (kind 0x03)
// where they would offer their bulletin, so a clip plays while it arrives
// (at --rate 150 it starts after a wait; at 400 at once).
//
// The bots seal what they broadcast and answer repair requests, and take
// broadcast files without asking. --loss PCT has hosts A and B lose that
// share of the group frames they hear, so a Ragtime on them asks for
// repairs; --lose-headers PCT has them lose that share of the headers of
// the group bursts they hear, so the HEARD line names no call and the
// station's SNR comes from its frames' Hand reference; --newer PCT has
// them report that share as a later Data2G format they can't read (BCAST
// NEWER, Data2G issue #468), and --status-keys puts key=value words at
// the end of their HEARD, LOST and DROPPED lines, as that issue lets
// data2g-host; --files has the first bot broadcast a short bulletin file a
// minute in and every six minutes after. --voice has the last bot
// broadcast a short voice message (a made-up clip, no speech) 40 s in and
// every four minutes, and every bot answer a voice message sent to it in
// a session with one of its own.
//
// The hosts report SNRs as data2g-host has since Data2G PR #98: each bot
// is heard at its own strength, from +12 dB down to -11 dB, give or take
// 2 dB a burst, and hosts A and B at +5 dB. --no-snr has them report none,
// as hosts before it did. They take DATA2G ON and cut what a session holds
// (CLEANTXBUFFER), as data2g-host does since Data2G PR #118; --no-cut plays
// a host from before it. They say why a session ended (DISCONNECTED
// BUSY, IDLE, PEER...), and take TIMEOUT and TXPOWER, as data2g-host does
// since Data2G PR #122, hanging up a session quiet for the shorter of its
// two hosts' idle timeouts (the bots set Ragtime's day); --no-reasons
// plays a host from before it. They give each group burst heard a Hand
// reference and take HAND SEND, LISTEN and CANCEL, as data2g-host does
// with Data2G PR #146, a Hand keying for 10.56 s; --no-hands plays a host
// from before it. The bots' check-ins call the roll, and they check in by
// Hand to every roll call they hear, yours included (docs/PROTOCOL.md,
// "Roll calls"); two Hands in one channel collide. Each group burst's
// frames come after an RXMODE frame naming its mode, as data2g-host
// sends them with Data2G PR #455; --no-rxmode plays a host from before it.
// Then an RXFROM frame names the sender (Data2G PR #512); --no-rxfrom
// plays a host from before that. The hosts are Data2G 1.0.0-beta4's, with
// Hand calls and WIDE Hands (Data2G PRs #506 and #521), so roll calls go
// by call once every station's Hello says it hears them; --no-calls plays
// hosts from before them.
//
// --plain-kiss plays a KISS modem that isn't Data2G, as Mercury is, on
// every host (tests/FakeHost.h): no groups, no Hands, no SNRs, its frames
// BYTES long (126 by default, Mercury's DATAC3), so Ragtime broadcasts
// KISS without extensions on port 0 (docs/PROTOCOL.md, "KISS without
// extensions"). The bots' links learn it as Ragtime does.
//
// --rig PORT plays a rigctld on that port (pick another than 4532 where a
// real one runs): it answers "\chk_vfo" with 0, "f" with the dial,
// 14.105 MHz or --dial HZ, and the meters "+l ALC", "+l SWR" and
// "+l RFPOWER_METER_WATTS" (SWR 1.3 or --rig-swr X, 38 W, and an ALC that
// follows host A's TXPOWER: 48% to 96% at 0 dB, the host's own start, a
// median of 72%, in Auto ALC's 45% to 65% from about -1 dB, for it to
// settle),
// and the S-meter "+l STRENGTH": the band's noise, -40 dB over S9 (S2/S3)
// or --rig-noise DB, a few dB more now and then, and a station at -10 dB
// one reading in six. For the Ear it answers "+m" with USB and a
// 2400 Hz filter, and "+l PBT_IN" and "+l PBT_OUT" with the knob in the
// middle (0.5), "+u MN" (the manual notch, off) and "+l NOTCHF_RAW"
// (0.5), and takes the Ear's settings, "M USB 1800", "L PBT_IN 0.6510",
// "U MN 1" and "L NOTCHF_RAW 0.25", printing each and answering with them
// after. It takes a tune from the dial's dropdown, "F 7066000", the same
// way, and the dial reads it after (until --dial-hop hops). It answers
// "G ?" with an IC-7300's VFO operations, TUNE among them, and takes the
// tune button's "G TUNE", printing it; --rig-no-tuner plays a rig whose
// list has no TUNE, which refuses it. It
// prints anything else it is sent (Ragtime should only ever ask those).
// --rig-vfo plays one started with --vfo: \chk_vfo is 1, and it answers
// "f currVFO" and "+l currVFO ALC", but not a bare "f".
// --rig-yaesu plays a Yaesu (an FT-891, say): no PBT and no NOTCHF_RAW,
// the notch's centre in Hz instead, "+l NOTCHF" (1500 at first), set with
// "L NOTCHF 1200"; IF SHIFT, "+l IF" (0 at first), set with "L IF 200"
// (+-1200 Hz in 20 Hz steps); widths rounded up to an FT-891's steps,
// so "M USB 1000" reads back as 1100; and the notch's width as an FTX-1
// gives it, the extra parameter "+p DSP_IF_NOTCH_W" (1 at first, 0 or
// 1), set with "P DSP_IF_NOTCH_W 0" (no VFO named, even with --rig-vfo).
// --dial-hop moves the dial to 14.250 MHz, outside the US data segments,
// for one minute in every three, so receive only shows.
//
// --pskr PORT plays PSKReporter on 127.0.0.1 (tests/FakePskReporter.h):
// the reception reports Ragtime sends to that UDP port are printed
// decoded, and on the same TCP port an MQTT broker plays the feed, passing
// each report to whoever follows its receiver and having a bot hear each
// subscriber now and then. docs/PSKREPORTER.md says how to point Ragtime
// at it. Ragtime never sends a report on the bench unless pointed there.
//
// --app-bot tictactoe has the first bot that takes sessions play
// tic-tac-toe, the example plugin's game (app 4, tests/TicTacToe.h), with
// anyone who invites it, on D2G or in a ragchew: its Hello lists app 4,
// it answers each move a few seconds later, and answers again a move it
// hears twice. --app-bot telautograph has it draw a little on Telautograph
// boards (app 3, tests/TelautographBot.h): shown a board, on D2G or in a
// ragchew, it signs it with a face a few seconds later and ticks what its
// owner draws after (at most every 45 s, eight times); in a ragchew it
// swaps summaries and sends what the other side lacks; and 90 s in it
// opens a board of its own on D2G and adds a squiggle every 3 minutes, six
// times, and sends what a station asking for that board lacks (a
// Request) as copies. A minute after its last batch on an unsealed board
// on D2G it sends a tally, and a tally naming batches it lacks has it ask
// the board's owner for them. The two can be given together.
//
// --replay plays a flight recording's host side back on host A's ports,
// instead of the air and its bots (tests/ReplayHost.h,
// docs/FLIGHT_RECORDER.md): a report's flight/ folder, or some of its
// files. --from 2026-10-25T16:20 starts at that recorded time (UTC), and
// --speed 4 plays four times as fast. It prints what it plays and what
// the Ragtime writes.
//
// Host A listens on 127.0.0.1:8100 (KISS) and 8300 (commands), host B on
// 8110 and 8310, so two Ragtimes (each with its own --config file) can talk
// to each other through it. Nothing here is Data2G's, and nothing goes on
// the radio. Ctrl-C stops it.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <locale>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include "FakeHost.h"
#include "FakePskReporter.h"
#include "ReplayHost.h"
#include "TelautographBot.h"
#include "TicTacToe.h"
#include "ragtime/broadcast/BroadcastChat.h"
#include "ragtime/broadcast/BroadcastFiles.h"
#include "ragtime/broadcast/Seals.h"
#include "ragtime/files/FileTraffic.h"
#include "ragtime/files/SessionFiles.h"
#include "ragtime/link/FlightRecorder.h"
#include "ragtime/link/HostLink.h"
#include "ragtime/protocol/Records.h"
#include "ragtime/session/SessionChat.h"
#include "ragtime/voice/Voice.h"

using namespace ragtime;
using namespace ragtime_test;

namespace
{

volatile std::sig_atomic_t stopping = 0;

uint64_t nowMs()
{
    return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

int connectTo(int port)
{
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons((uint16_t)port);
    if (fd >= 0 && ::connect(fd, (sockaddr*)&addr, sizeof(addr)) != 0)
    {
        ::close(fd);
        fd = -1;
    }
    return fd;
}

void sendAll(int fd, const void* bytes, size_t length)
{
    const uint8_t* at = (const uint8_t*)bytes;
    while (fd >= 0 && length > 0)
    {
        ssize_t n = ::send(fd, at, length, MSG_NOSIGNAL);
        if (n <= 0) return;
        at += n;
        length -= (size_t)n;
    }
}

void readSome(int fd, std::vector<uint8_t>& out)
{
    uint8_t buffer[4096];
    for (;;)
    {
        ssize_t n = ::recv(fd, buffer, sizeof(buffer), MSG_DONTWAIT);
        if (n <= 0) return;
        out.insert(out.end(), buffer, buffer + n);
    }
}

// A rigctld that knows the questions Ragtime asks: "\chk_vfo", "f", the
// dial frequency ("f currVFO" when it plays --vfo), the levels and "+m";
// and takes the Ear's filter settings, "M", "L PBT_IN", "L PBT_OUT",
// "U MN" and "L NOTCHF_RAW" ("L NOTCHF" as a Yaesu), and a tune, "F".
class FakeRig
{
public:
    // drive: the TX level of the host that keys this rig, dB.
    FakeRig(int port, uint64_t dialHz, bool hop, bool vfo, bool yaesu, bool tuner, double swr, int noise,
            std::function<double()> drive)
        : dialHz_(dialHz)
        , hop_(hop)
        , vfo_(vfo)
        , yaesu_(yaesu)
        , tuner_(tuner)
        , swr_(swr)
        , noise_(noise)
        , drive_(std::move(drive))
    {
        listener_ = ::socket(AF_INET, SOCK_STREAM, 0);
        int yes = 1;
        ::setsockopt(listener_, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = htons((uint16_t)port);
        if (listener_ < 0 || ::bind(listener_, (sockaddr*)&addr, sizeof(addr)) != 0 || ::listen(listener_, 4) != 0)
            throw std::runtime_error("can't listen on " + std::to_string(port) + " for --rig");
        ::fcntl(listener_, F_SETFL, O_NONBLOCK);
    }

    ~FakeRig()
    {
        for (const Client& c : clients_) ::close(c.fd);
        if (listener_ >= 0) ::close(listener_);
    }

    void pump(uint64_t nowMs)
    {
        for (int fd; (fd = ::accept(listener_, nullptr, nullptr)) >= 0;) clients_.push_back(Client{fd, {}});
        for (Client& c : clients_)
        {
            std::vector<uint8_t> in;
            readSome(c.fd, in);
            c.partial.append(in.begin(), in.end());
            for (size_t eol; (eol = c.partial.find('\n')) != std::string::npos;)
            {
                std::string line = c.partial.substr(0, eol);
                c.partial.erase(0, eol + 1);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                std::string answer;
                if (line == "\\chk_vfo")
                {
                    answer = vfo_ ? "1\n" : "0\n";
                }
                else if (line.compare(0, vfo_ ? 11 : 3, vfo_ ? "+l currVFO " : "+l ") == 0)
                {
                    std::string level = line.substr(line.rfind(' ') + 1);
                    std::string head = "get_level: " + line.substr(3) + "\n";
                    char value[32] = "";
                    if (level == "ALC")
                    {
                        // The ALC follows the drive, in voltage.
                        double gain = 1.6 * std::pow(10.0, (drive_ ? drive_() : 0.0) / 20.0);
                        double alc = std::min(1.2, (0.3 + 0.3 * (double)(nowMs / 250 % 7) / 6) * gain);
                        std::snprintf(value, sizeof value, "%.6f\n", alc);
                    }
                    else if (level == "SWR")
                        std::snprintf(value, sizeof value, "%.6f\n", swr_);
                    else if (level == "RFPOWER_METER_WATTS")
                        std::snprintf(value, sizeof value, "%.6f\n", 38.0);
                    else if ((level == "PBT_IN" || level == "PBT_OUT") && !yaesu_)
                        std::snprintf(value, sizeof value, "%.6f\n", level == "PBT_IN" ? pbtIn_ : pbtOut_);
                    else if (level == "NOTCHF_RAW" && !yaesu_)
                        std::snprintf(value, sizeof value, "%.6f\n", notchRaw_);
                    else if (level == "NOTCHF" && yaesu_)
                        std::snprintf(value, sizeof value, "%d\n", notchHz_);
                    else if (level == "IF" && yaesu_)
                        std::snprintf(value, sizeof value, "%d\n", ifShift_);
                    else if (level == "STRENGTH")
                        std::snprintf(value, sizeof value, "%d\n",
                                      ++strengths_ % 6 == 0 ? -10 : noise_ + (int)(nowMs / 5000 % 4));
                    answer = head + (value[0] != 0 ? std::string(value) + "RPRT 0\n" : std::string("RPRT -11\n"));
                }
                else if (line == "+p DSP_IF_NOTCH_W")
                {
                    // A parameter names no VFO.
                    answer = "get_parm: DSP_IF_NOTCH_W\n" +
                             (yaesu_ ? std::to_string(notchWidth_) + "\nRPRT 0\n" : std::string("RPRT -1\n"));
                }
                else if (line == (vfo_ ? "+u currVFO MN" : "+u MN"))
                {
                    answer = "get_func: " + line.substr(3) + "\n" + (notchOn_ ? "1" : "0") + "\nRPRT 0\n";
                }
                else if (line == (vfo_ ? "+m currVFO" : "+m"))
                {
                    answer = "get_mode:" + std::string(vfo_ ? " currVFO" : "") + "\nMode: " + mode_ +
                             "\nPassband: " + std::to_string(width_) + "\nRPRT 0\n";
                }
                else if (line == (vfo_ ? "G currVFO ?" : "G ?"))
                {
                    // An IC-7300's VFO operations, as rigctld lists them.
                    answer = std::string("CPY XCHG FROM_VFO TO_VFO MCL ") + (tuner_ ? "TUNE " : "") + "\nRPRT 0\n";
                }
                else if (line == (vfo_ ? "G currVFO TUNE" : "G TUNE"))
                {
                    std::printf("fake rigctld set: %s%s\n", line.c_str(), tuner_ ? "" : " (refused: no tuner)");
                    std::fflush(stdout);
                    answer = tuner_ ? "RPRT 0\n" : "RPRT -11\n";
                }
                else if (filterSetting(line))
                {
                    std::printf("fake rigctld set: %s\n", line.c_str());
                    std::fflush(stdout);
                    answer = "RPRT 0\n";
                }
                else if (line == (vfo_ ? "f currVFO" : "f"))
                {
                    // One minute in three outside the data segments.
                    bool out = hop_ && nowMs / 60000 % 3 == 2;
                    answer = std::to_string(out ? 14250000ull : (unsigned long long)dialHz_) + "\n";
                }
                else
                {
                    std::printf("fake rigctld was sent \"%s\": Ragtime should only ask \"\\chk_vfo\", \"%s\" and "
                                "the levels and +m\n",
                                line.c_str(), vfo_ ? "f currVFO" : "f");
                    std::fflush(stdout);
                    // A --vfo rigctld waits for the VFO a bare "f" lacks.
                    if (!(vfo_ && line == "f")) answer = "RPRT -11\n";
                }
                if (!answer.empty()) sendAll(c.fd, answer.data(), answer.size());
            }
        }
    }

private:
    struct Client
    {
        int fd;
        std::string partial;
    };

    // An FT-891's widths, a width rounded up to the next, as Hamlib sets it.
    static int yaesuWidth(const std::string& mode, int width)
    {
        static const int ssb[] = {200,  400,  600,  850,  1100, 1350, 1500, 1650, 1800, 1950, 2100,
                                  2200, 2300, 2400, 2500, 2600, 2700, 2800, 2900, 3000, 3200};
        static const int data[] = {50, 100, 150, 200, 250, 300, 350, 400, 450, 500, 800, 1200, 1400, 1700, 2000,
                                   2400, 3000};
        const bool sideband = mode == "USB" || mode == "LSB";
        const int* steps = sideband ? ssb : data;
        const size_t n = sideband ? sizeof ssb / sizeof ssb[0] : sizeof data / sizeof data[0];
        for (size_t i = 0; i < n; i++)
            if (width <= steps[i]) return steps[i];
        return steps[n - 1];
    }

    // "M USB 1800", "L PBT_IN 0.6510", "F 7066000" (with currVFO for
    // --vfo): taken.
    bool filterSetting(const std::string& line)
    {
        std::istringstream in(line);
        in.imbue(std::locale::classic());
        std::string command, vfo;
        in >> command;
        if (command == "P")
        {
            // The notch's width, as an FTX-1's: a parameter, no VFO.
            std::string parm;
            int step = -1;
            if (!yaesu_ || !(in >> parm >> step) || parm != "DSP_IF_NOTCH_W" || step < 0 || step > 1) return false;
            notchWidth_ = step;
            return true;
        }
        if (vfo_ && !(in >> vfo && vfo == "currVFO")) return false;
        if (command == "F")
        {
            unsigned long long hz = 0;
            if (!(in >> hz) || hz < 10000) return false;
            dialHz_ = hz;
            return true;
        }
        if (command == "M")
        {
            std::string mode;
            int width = 0;
            if (!(in >> mode >> width) || width <= 0) return false;
            mode_ = mode;
            width_ = yaesu_ ? yaesuWidth(mode, width) : width;
            return true;
        }
        std::string level;
        double v = 0;
        if ((command != "L" && command != "U") || !(in >> level >> v) || (v < 0 && level != "IF")) return false;
        if (level == "IF" && yaesu_ && command == "L")
        {
            ifShift_ = std::max(-1200, std::min(1200, (int)std::lround(v / 20) * 20));
            return true;
        }
        if (level == "NOTCHF" && yaesu_ && command == "L")
        {
            // A Yaesu's 10 Hz steps, 10 to 3200 Hz.
            notchHz_ = std::max(10, std::min(3200, (int)std::lround(v / 10) * 10));
            return true;
        }
        if (v > 1) return false;
        if (command == "U")
        {
            if (level != "MN") return false;
            notchOn_ = v != 0;
            return true;
        }
        if (yaesu_) return false;
        if (level == "PBT_IN") pbtIn_ = v;
        else if (level == "PBT_OUT") pbtOut_ = v;
        else if (level == "NOTCHF_RAW") notchRaw_ = v;
        else return false;
        return true;
    }

    std::string mode_ = "USB";
    int width_ = 2400;
    double pbtIn_ = 0.5;
    double pbtOut_ = 0.5;
    bool notchOn_ = false;
    double notchRaw_ = 0.5;
    int notchHz_ = 1500;
    int ifShift_ = 0;
    int notchWidth_ = 1;
    int listener_ = -1;
    uint64_t dialHz_;
    bool hop_;
    bool vfo_;
    bool yaesu_;
    bool tuner_;
    double swr_;
    int noise_;
    std::function<double()> drive_;
    uint64_t strengths_ = 0;
    std::vector<Client> clients_;
};

struct Profile
{
    const char* call;
    const char* locator;
    bool sessions;
    const char* lines[3];
    const char* name;
};

const Profile PROFILES[] = {
    {"W1AW", "FN31pr", true, {"QST de W1AW: D2G net bulletin at the top of the hour", "CQ CQ de W1AW", "QRV, 73"},
     "Hiram"},
    {"KC2G", "FN20", true, {"Testing the new polar modes tonight", "CQ D2G de KC2G", "Band is open to EU"}, "Andrew"},
    {"G4XYZ", "IO91wm", false, {"Greetings from London, 73", "CQ de G4XYZ", "Anyone hear me on 20 m?"}, "Nigel"},
    {"VK2ABC", "QF56", true, {"Good morning from Sydney", "CQ CQ de VK2ABC", "Greyline path is up"}, "Bruce"},
    {"JA1RT", "PM95", true, {"CQ de JA1RT", "QRV for a ragchew", "73 from Tokyo"}, "Taro"},
    {"N0CALL", "", true, {"CQ de N0CALL", "Just listening", "73"}, "Pat"},
};

// What a bot says in a ragchew, in turn.
const char* const RAGCHEW[] = {
    "Copy that, fine business.",
    "Conditions are up and down here, some QSB on your signal.",
    "Rig here is 50 watts into a dipole at 10 m.",
    "WX here is clear and cool tonight.",
    "Solid copy now. Anything else for me?",
};

bool says73(const std::string& text)
{
    return text.find("73") != std::string::npos;
}

bool mentionsAFile(std::string text)
{
    for (char& c : text) c = (char)std::tolower((unsigned char)c);
    return text.find("file") != std::string::npos || text.find("again") != std::string::npos
           || text.find("bulletin") != std::string::npos;
}

// The reaction a bot gives a line, 0 for none (about one line in two).
uint8_t reactionFor(const std::string& text, std::mt19937& random)
{
    if (std::uniform_int_distribution<int>(0, 1)(random) == 0) return 0;
    if (says73(text)) return 13;
    if (text.find("CQ") != std::string::npos) return 9;
    static const uint8_t SOME[] = {1, 1, 3, 6, 7, 18};
    return SOME[std::uniform_int_distribution<size_t>(0, sizeof(SOME) - 1)(random)];
}

// A bot's folder, for its bulletin and what it is sent.
std::filesystem::path botFolder(const char* call)
{
    std::filesystem::path dir = std::filesystem::temp_directory_path()
                                / ("ragtime-fake-air-" + std::to_string((long)::getpid())) / call;
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
}

// --voice-file: a .sot the bots offer as a voice message in place of their
// bulletin.
std::string voiceClip;

std::string writeBulletin(const Profile& p)
{
    std::filesystem::path path = botFolder(p.call) / (std::string(p.call) + "-bulletin.txt");
    std::ofstream out(path, std::ios::binary);
    out << "QST de " << p.call << ": D2G net bulletin\n\n";
    for (int i = 1; i <= 60; i++)
        out << i << ". " << p.lines[i % 3] << ". Name " << p.name << ", locator "
            << (p.locator[0] != 0 ? p.locator : "unknown") << ", all stations welcome on the D2G net.\n";
    out << "\n73 de " << p.call << "\n";
    return files::utf8FromPath(path);
}

// A voice message for --voice: a made-up clip, a few words of buzzy
// syllables gliding up and down with pauses between, as sotto's frames,
// in a .sot file in the bot's folder. No speech in it (the bench has no
// recordings to give away), but its pitch strip looks like a voice's and
// libsotto plays it.
std::string writeVoiceClip(const char* call, int number, std::mt19937& random)
{
    std::vector<voice::Frame> frames;
    std::uniform_int_distribution<int> words(4, 7), syllables(1, 3), frames8(8, 15), shapeBits(0, 1 << 30);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    // A voice's own pitch (codes are 127 per decade from 50 Hz).
    const int base = 40 + (int)(random() % 20);
    for (int k = 0; k < 10; k++) frames.push_back(voice::SILENT_FRAME);
    const int count = words(random);
    for (int w = 0; w < count; w++)
    {
        const int n = syllables(random);
        for (int s = 0; s < n; s++)
        {
            // A consonant's hiss now and then, then the vowel.
            if (unit(random) < 0.5)
            {
                for (int k = 0; k < 3; k++)
                    frames.push_back(voice::makeFrame(voice::Voicing::Unvoiced, 0, 14, (uint64_t)shapeBits(random)));
            }
            const uint64_t vowel = ((uint64_t)shapeBits(random) << 4) ^ (uint64_t)shapeBits(random);
            const int length = frames8(random);
            const double rise = (unit(random) - 0.4) * 14.0;
            const int start = base + (int)((unit(random) - 0.5) * 10.0);
            for (int k = 0; k < length; k++)
            {
                const double t = k / (double)std::max(1, length - 1);
                const int pitch = std::min(127, std::max(0, start + (int)std::lround(rise * t)));
                // Louder in the middle of the syllable.
                const int energy = 16 + (int)std::lround(8.0 * std::sin(3.14159265 * t));
                frames.push_back(voice::makeFrame(voice::Voicing::Voiced, pitch, std::max(1, energy), vowel));
            }
        }
        // The gap between words, longer after the last of a phrase.
        const int gap = w % 3 == 2 ? 30 : 8 + (int)(random() % 8);
        for (int k = 0; k < gap; k++) frames.push_back(voice::SILENT_FRAME);
    }
    std::vector<uint8_t> sot = voice::makeSot(frames);
    std::filesystem::path path = botFolder(call) / (std::string(call) + "-voice-" + std::to_string(number) + ".sot");
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write((const char*)sot.data(), (std::streamsize)sot.size());
    return files::utf8FromPath(path);
}

// A station of the bench's own: a HostLink and a BroadcastChat on its own
// fake host, over real sockets.
struct Bot
{
    // --app-bot tictactoe: a game with one station.
    struct Game
    {
        uint16_t number = 0;
        std::vector<uint8_t> cells;     // as we last sent them
    };
    // --app-bot telautograph: a board it holds.
    struct DrawnBoard
    {
        telautograph::Held held;
        std::string inviter;
        bool signed_ = false;
        int marks = 0;
        uint64_t lastMarkMs = 0;
        uint16_t nextOwn = 1;
        bool sealed = false;            // a batch on it came sealed: ours go sealed too
        uint64_t tallyAtMs = 0;         // our tally due, a minute after our last batch
        uint64_t askedMs = 0;           // when we last asked its owner for it
    };

    Bot(FakeAir& air, const Profile& p, int airtimeMs, uint64_t startMs, std::mt19937& random)
        : host(air), link({p.call, p.sessions, false, link::HostLink::RAGCHEW_IDLE_TIMEOUT_S}), chat(link), seals(link, chat), broadcasts(link, chat, seals),
          session(link), traffic(files, history), profile(p), random(random)
    {
        session.setTraffic(&traffic);
        bulletin = writeBulletin(p);
        host.setAirtimeMs(airtimeMs);
        host.setHandMs((int)(link::HAND_SECONDS * 1000.0));
        host.setIdleBroadcastMs(3000);
        kiss = connectTo(host.kissPort());
        command = connectTo(host.commandPort());
        data = connectTo(host.dataPort());
        broadcast::BroadcastChat::Settings s;
        s.callsign = p.call;
        s.locator = p.locator;
        s.acceptsSessions = p.sessions;
        s.software = "fake air bot";
        chat.setSettings(s, 0);
        seals.setChain(p.call, broadcast::Seals::Chain());
        seals.setRandomSeed((uint32_t)random());
        chat.onItems([this](const std::vector<protocol::Record>& items, uint64_t burst, const std::string& mode,
                            uint64_t at) { seals.going(items, burst, mode, at); });
        broadcasts.setAutoReceive(files::utf8FromPath(botFolder(p.call)));
        session::SessionChat::Settings ss;
        ss.callsign = p.call;
        ss.locator = p.locator;
        ss.acceptsSessions = p.sessions;
        ss.software = "fake air bot";
        session.setSettings(ss);
        session.dataPort(data >= 0, startMs);
        link.commandUp(startMs);
        nextMs = startMs;
    }
    ~Bot()
    {
        for (int fd : {kiss, command, data})
        {
            if (fd >= 0) ::close(fd);
        }
    }

    // A ragchew: answer what the far end says, and leave after its 73.
    void inSession(uint64_t now)
    {
        for (const session::SessionChat::Event& e : session.takeEvents())
        {
            using Type = session::SessionChat::Event::Type;
            if (e.type == Type::Started)
            {
                chat.announce(protocol::Status::State::Qrl, e.peer, "", now);
                std::string greeting = std::string("Hello ") + e.peer + ", " + (e.incoming ? "thanks for the call. " : "")
                                       + "Name here is " + profile.name + ", QTH "
                                       + (profile.locator[0] != 0 ? profile.locator : "unknown") + ". How copy?";
                say(greeting, now + 3000);
                fadeAtMs = now + 60000;
                if (!e.incoming && offersOnCall) offerMs = now + 20000;
            }
            else if (e.type == Type::Heard)
            {
                const session::Message* m = session.find(e.id);
                if (m == nullptr) continue;
                if (uint8_t code = reactionFor(m->text, random)) session.react(e.id, code, now);
                if (mentionsAFile(m->text))
                {
                    say("Sure, here comes my bulletin.", now + 3000);
                    offerMs = now + 5000;
                }
                else if (says73(m->text))
                {
                    say(std::string("73 ") + e.peer + ", thanks for the ragchew. QRT for now.", now + 4000);
                    leaveMs = now + 9000;
                }
                else
                {
                    say(RAGCHEW[chewed++ % (sizeof(RAGCHEW) / sizeof(RAGCHEW[0]))], now + 4000);
                }
            }
            else if (e.type == Type::Ended)
            {
                chat.announce(protocol::Status::State::Qrv, "", "", now);
                sayText.clear();
                leaveMs = 0;
                fadeAtMs = 0;
                offerMs = 0;
                host.fadeSession(false);
            }
        }
        // Files: saves what it is offered, and offers its bulletin when asked.
        for (const files::FileTraffic::Event& e : traffic.takeEvents())
        {
            const files::FileTransfer* t = files.transfer(e.id);
            if (t == nullptr) continue;
            if (e.type == files::FileTraffic::Event::Type::Offered && t->state == files::FileTransfer::State::Asking)
            {
                std::string error;
                std::string path = files::utf8FromPath(files::freeSavePath(botFolder(profile.call), t->name));
                if (!files.accept(e.id, t->kept > 0 ? t->keptPath : path, error)) files.decline(e.id);
            }
            else if (e.type == files::FileTraffic::Event::Type::Finished && !t->outgoing
                     && t->state == files::FileTransfer::State::Saved)
            {
                // --voice: a voice message is answered with one.
                if (t->voice && voiceEveryMs != 0)
                    voiceReplyMs = now + 4000;
                else
                    say("Got " + t->name + ", " + files::sizeText(t->size) + ", thanks!", now + 2000);
            }
        }
        if (voiceReplyMs != 0 && now >= voiceReplyMs && session.phase() == session::SessionChat::Phase::Connected)
        {
            std::string error;
            files.offer(session.peer(), writeVoiceClip(profile.call, ++voiced, random), now, error, false, true);
            voiceReplyMs = 0;
        }
        if (offerMs != 0 && now >= offerMs && session.phase() == session::SessionChat::Phase::Connected)
        {
            std::string error;
            if (voiceClip.empty())
                files.offer(session.peer(), bulletin, now, error);
            else
                files.offer(session.peer(), voiceClip, now, error, false, true);
            offerMs = 0;
        }
        if (!sayText.empty() && now >= sayMs && session.phase() == session::SessionChat::Phase::Connected)
        {
            session.send(sayText, now);
            sayText.clear();
        }
        if (leaveMs != 0 && now >= leaveMs)
        {
            session.leave(now);
            leaveMs = 0;
        }
        // --fade: 45 s of nothing crossing, every two minutes.
        if (fades && fadeAtMs != 0 && now >= fadeAtMs)
        {
            bool fading = (now - fadeAtMs) % 120000 < 45000;
            host.fadeSession(fading);
        }
        if (!callWho.empty() && now >= callMs && link.groupOpen() && session.dataUp())
        {
            if (session.call(callWho, now)) say("Hi " + callWho + ", just trying out a ragchew. How copy?", now + 5000);
            callWho.clear();
        }
    }

    // A short bulletin, broadcast as a file.
    void share(uint64_t now)
    {
        std::filesystem::path path = botFolder(profile.call) / (std::string(profile.call) + "-bulletin-" + std::to_string(++shared)
                                               + ".txt");
        std::ofstream out(path, std::ios::trunc);
        out << "QST de " << profile.call << ": D2G net bulletin number " << shared << "\n\n";
        for (int i = 0; i < 40; i++)
            out << "Line " << (i + 1) << ": the net meets nightly; check in, pass traffic, and 73 to all.\n";
        out.close();
        std::string error;
        if (broadcasts.send(files::utf8FromPath(path), "", now, error) == 0) std::fprintf(stderr, "%s: %s\n", profile.call, error.c_str());
    }

    // The plugins' apps it runs, for its Hellos.
    void runs(uint16_t app)
    {
        broadcast::BroadcastChat::Settings s = chat.settings();
        s.apps.push_back(app);
        chat.setSettings(s, 0);
        session::SessionChat::Settings ss = session.settings();
        ss.apps.push_back(app);
        session.setSettings(ss);
        // Its sealed records are mended here.
        seals.setAppsWanted(s.apps);
    }

    // --app-bot tictactoe: plays the invited's X, and answers each move.
    void playTicTacToe()
    {
        ticTacToe = true;
        runs(tictactoe::APP);
    }

    // --app-bot telautograph: draws a little on boards.
    void drawOnBoards(uint64_t ownBoardAtMs)
    {
        drawing = true;
        ownBoardMs = ownBoardAtMs;
        runs(telautograph::APP);
    }

    void heardBoard(bool inSession, const std::string& from, uint32_t time, const protocol::App& app, uint64_t now)
    {
        if (!drawing || app.app != telautograph::APP) return;
        telautograph::Head h;
        size_t at = 0;
        if (!telautograph::readHead(app.data, h, at)) return;
        if (h.type == telautograph::COPIES)
        {
            for (const auto& c : telautograph::Held::readCopies(app.data))
            {
                telautograph::Head bh;
                size_t bat = 0;
                if (telautograph::readHead(std::get<2>(c), bh, bat))
                    boards[{bh.owner, bh.board}].held.add(std::get<0>(c), std::get<1>(c), std::get<2>(c));
            }
            return;
        }
        const auto key = std::make_pair(h.owner, h.board);
        DrawnBoard& b = boards[key];
        if (h.type == telautograph::BATCH)
        {
            b.held.add(from, time, app.data);
            if (app.sealed) b.sealed = true;
            b.tallyAtMs = 0;                // another drew last: its tally, not ours
            // What the station that showed us the board draws: a tick.
            std::optional<std::pair<int, int>> p = telautograph::firstPoint(app.data);
            if (p && b.inviter == from && b.marks < 8 && now >= b.lastMarkMs + 45000)
            {
                telautograph::Batch out(h.owner, h.board, ownNumber(b));
                telautograph::tick(out, p->first, p->second, 3);
                b.marks++;
                b.lastMarkMs = now;
                draw(inSession, from, out, "", now + 4000, b.sealed);
            }
        }
        else if (h.type == telautograph::INVITE && (app.to == profile.call || (inSession && app.to.empty())))
        {
            b.inviter = from;
            if (b.signed_) return;
            b.signed_ = true;
            b.lastMarkMs = now;
            telautograph::Batch out(h.owner, h.board, ownNumber(b));
            int x = 120 + (int)(random() % 760), y = 120 + (int)(random() % 500);
            telautograph::face(out, x, y, 2);
            out.text(2, 0, {x - 50, y + 50}, std::string("73 de ") + profile.call);
            draw(inSession, from, out, "", now + 5000, b.sealed);
        }
        else if (h.type == telautograph::REQUEST && !inSession && h.owner == profile.call && app.to == profile.call)
        {
            // A late joiner asks for our board: what it lacks, again, as
            // copies on D2G (an operator would be asked first).
            std::set<std::pair<std::string, uint16_t>> theirs;
            if (!telautograph::Held::readHave(app.data, at, theirs)) return;
            std::string notice = std::string("sends ") + from + " the board " + profile.call + "'s doodles";
            bool any = false;
            for (std::vector<uint8_t>& rec : b.held.copiesFor(theirs, 225))
            {
                boardRecord(false, from, std::move(rec), now + 3000, notice, b.sealed);
                notice.clear();
                any = true;
            }
            // A tally after them says they are all (sealed boards need none).
            if (any && !b.sealed) boardRecord(false, "", b.held.tally(h.owner, h.board), now + 3000);
        }
        else if (h.type == telautograph::TALLY && !inSession)
        {
            uint16_t stamp = 0;
            std::map<std::string, uint16_t> named;
            if (!telautograph::Held::readTally(app.data, at, stamp, named)) return;
            bool behind = false;
            for (const auto& t : b.held.tops())
            {
                auto it = named.find(t.first);
                if (it == named.end() || it->second < t.second) behind = true;
            }
            if (!behind) b.tallyAtMs = 0;   // it says all ours would
            // It names batches we lack: we ask the owner for them, as
            // Telautograph does by itself, after a few seconds.
            if (h.owner != profile.call && b.held.lacking(named) > 0 && (b.askedMs == 0 || now >= b.askedMs + 120000))
            {
                b.askedMs = now;
                std::vector<uint8_t> request = b.held.have(h.owner, h.board);
                request[0] = telautograph::REQUEST;
                Answer a;
                a.app.app = telautograph::APP;
                a.app.to = h.owner;
                a.app.notice = std::string("asks ") + h.owner + " for board " + h.owner + "/" + std::to_string(h.board);
                a.app.data = std::move(request);
                a.atMs = now + 5000 + (uint64_t)(random() % 20000);
                answers.push_back(std::move(a));
            }
        }
        else if (h.type == telautograph::HAVE && inSession)
        {
            std::set<std::pair<std::string, uint16_t>> theirs;
            if (!telautograph::Held::readHave(app.data, at, theirs)) return;
            for (std::vector<uint8_t>& rec : b.held.copiesFor(theirs, 2000)) boardRecord(true, from, std::move(rec), now + 1000);
            if (haveSent.insert(key).second) boardRecord(true, from, b.held.have(h.owner, h.board), now + 1000);
        }
    }

    // 90 s in, a board of its own on D2G; then a squiggle now and then.
    void drawOwnBoard(uint64_t now)
    {
        if (!drawing || ownBoardMs == 0 || now < ownBoardMs || ownStrokes >= 6) return;
        DrawnBoard& b = boards[{profile.call, 1}];
        telautograph::Batch out(profile.call, 1, ownNumber(b));
        if (ownStrokes == 0)
        {
            out.open(std::string(profile.call) + "'s doodles");
            telautograph::face(out, 512, 300, 4);
            out.text(0, 1, {380, 380}, "Draw here, anyone");
        }
        else
        {
            std::vector<std::pair<int, int>> squiggle;
            int x = 80 + (int)(random() % 800), y = 450 + (int)(random() % 250);
            for (int i = 0; i < 12; i++) squiggle.push_back({x + i * 8, y + ((i % 2) ? 12 : -12)});
            out.stroke(ownStrokes % 8, 1, squiggle);
        }
        ownStrokes++;
        ownBoardMs = now + 3 * 60 * 1000;
        draw(false, "", out, ownStrokes == 1 ? std::string("opens the board \u201c") + profile.call + "'s doodles\u201d" : "", now);
    }

    // A minute after its last batch on an unsealed board on D2G, with
    // nobody drawing since, the bot's tally.
    void sendTallies(uint64_t now)
    {
        for (auto& [key, b] : boards)
        {
            if (b.tallyAtMs == 0 || now < b.tallyAtMs) continue;
            b.tallyAtMs = 0;
            if (!b.sealed) boardRecord(false, "", b.held.tally(key.first, key.second), now);
        }
    }

    uint16_t ownNumber(DrawnBoard& b)
    {
        b.nextOwn = std::max(b.nextOwn, b.held.next(profile.call));
        return b.nextOwn++;
    }

    void draw(bool inSession, const std::string& to, const telautograph::Batch& batch, const std::string& notice,
              uint64_t atMs, bool sealed = false)
    {
        boardRecord(inSession, to, batch.bytes(), atMs, notice, sealed);
    }

    // On D2G a batch on a sealed board goes sealed (docs/PLUGINS.md,
    // "Sealed sends"); in a ragchew nothing is.
    void boardRecord(bool inSession, const std::string& to, std::vector<uint8_t> data, uint64_t atMs,
                     const std::string& notice = "", bool sealed = false)
    {
        Answer a;
        a.session = inSession;
        a.app.app = telautograph::APP;
        a.app.to = inSession ? to : "";
        a.app.sealed = sealed && !inSession;
        a.app.notice = notice;
        a.app.data = std::move(data);
        a.atMs = atMs;
        a.partner = to;
        answers.push_back(std::move(a));
    }

    void heardGame(bool inSession, const std::string& from, const protocol::App& app, uint64_t now)
    {
        // In a ragchew a message may leave out whom it is for.
        if (!ticTacToe || app.app != tictactoe::APP) return;
        if (app.to != profile.call && !(inSession && app.to.empty())) return;
        tictactoe::Message m;
        if (!tictactoe::decode(app.data, m)) return;
        auto it = games.find(from);
        if (m.what == tictactoe::QUIT)
        {
            if (it != games.end() && it->second.number == m.game) games.erase(it);
            return;
        }
        if (m.what == tictactoe::INVITE)
        {
            // Asked again for a game it already answered: the answer again.
            if (it != games.end() && it->second.number == m.game && it->second.cells.size() == 1)
            {
                answer(inSession, from, it->second, "", now);
                return;
            }
            Game g;
            g.number = m.game;
            int c = tictactoe::choose(g.cells, random);
            g.cells.push_back((uint8_t)c);
            games[from] = g;
            answer(inSession, from, games[from], "takes the X, plays " + tictactoe::cellName(c), now);
            return;
        }
        if (it == games.end() || it->second.number != m.game) return;
        Game& g = it->second;
        // A move it answered already, heard again: its answer was lost.
        if (m.cells.size() + 1 == g.cells.size()
            && std::equal(m.cells.begin(), m.cells.end(), g.cells.begin()))
        {
            answer(inSession, from, g, "", now);
            return;
        }
        if (m.cells.size() != g.cells.size() + 1 || !std::equal(g.cells.begin(), g.cells.end(), m.cells.begin()))
            return;
        g.cells = m.cells;
        if (tictactoe::outcome(g.cells) != 0)
        {
            games.erase(it);
            return;
        }
        int c = tictactoe::choose(g.cells, random);
        g.cells.push_back((uint8_t)c);
        int result = tictactoe::outcome(g.cells);
        std::string notice = result == 1 ? "wins at tic-tac-toe" : result == 3 ? "draws at tic-tac-toe"
                                                                          : "plays " + tictactoe::cellName(c);
        answer(inSession, from, g, notice, now);
    }

    void answer(bool inSession, const std::string& to, const Game& g, const std::string& notice, uint64_t now)
    {
        tictactoe::Message m;
        m.what = tictactoe::MOVES;
        m.game = g.number;
        m.cells = g.cells;
        Answer a;
        a.session = inSession;
        a.app.app = tictactoe::APP;
        a.app.to = to;
        a.app.notice = notice;
        a.app.data = tictactoe::encode(m);
        a.atMs = now + 3000;
        answers.push_back(std::move(a));
    }

    void sendAnswers(uint64_t now)
    {
        for (auto it = answers.begin(); it != answers.end();)
        {
            if (now < it->atMs)
            {
                ++it;
                continue;
            }
            const std::string& partner = it->partner.empty() ? it->app.to : it->partner;
            bool sessionUp = session.phase() == session::SessionChat::Phase::Connected && session.peer() == partner;
            if (it->session && !sessionUp && it->app.app == telautograph::APP)
            {
                it = answers.erase(it);     // a catch-up for a ragchew that ended
                continue;
            }
            if (it->session && sessionUp)
                session.sendApp(it->app, now);
            else if (link.groupOpen())
                chat.sendApps({it->app}, "", now, it->app.app == telautograph::APP ? "Telautograph" : "Tic-tac-toe");
            else
            {
                ++it;
                continue;
            }
            // Its own batches are kept with the time their records carry.
            telautograph::Head h;
            size_t at = 0;
            if (it->app.app == telautograph::APP && telautograph::readHead(it->app.data, h, at)
                && h.type == telautograph::BATCH)
            {
                DrawnBoard& b = boards[{h.owner, h.board}];
                b.held.add(profile.call, (uint32_t)(now / 1000), it->app.data);
                if (!it->session) b.tallyAtMs = now + 60000;
            }
            it = answers.erase(it);
        }
    }

    void say(const std::string& text, uint64_t atMs)
    {
        sayText = text;
        sayMs = atMs;
    }

    void pump(uint64_t now)
    {
        std::vector<uint8_t> in;
        readSome(command, in);
        if (!in.empty()) link.commandBytes((const char*)in.data(), in.size(), now);
        in.clear();
        readSome(kiss, in);
        if (!in.empty()) link.kissBytes(in.data(), in.size(), now);
        in.clear();
        readSome(data, in);
        if (!in.empty()) session.dataBytes(in.data(), in.size(), now);
        link.tick(now);
        session.tick(now);
        // Pongs to the pings it hears.
        chat.tick(now);
        seals.tick(now);
        broadcasts.tick(now);
        broadcasts.takeEvents();
        broadcasts.takeFinished();
        traffic.setCuts(link.data2g());
        traffic.tick(now);

        for (const link::HostLink::Event& e : link.takeEvents())
        {
            session.onEvent(e, now);
            seals.onEvent(e, now);
            broadcasts.onEvent(e, now);
            std::vector<protocol::Record> heard = chat.onEvent(e, now);
            const size_t heardFirst = heard.size();
            for (size_t i = 0; i < heard.size(); i++)
            {
                const protocol::Record r = heard[i];
                seals.onRecord(r, now);
                broadcasts.onRecord(r, now);
                // Lines rebuilt from parity are taken as heard.
                for (const protocol::Record& again : seals.takeRebuilt())
                {
                    chat.onRebuilt(again, now);
                    heard.push_back(again);
                }
                const protocol::Text* text = r.as<protocol::Text>();
                if (text != nullptr && i < heardFirst)
                {
                    // A reaction now and then, to ride with its next burst.
                    for (const broadcast::Message& m : chat.messages())
                    {
                        if (m.from != r.header.callsign || m.seq != r.header.seq || !chat.canReact(m)) continue;
                        if (uint8_t code = reactionFor(m.text, random)) chat.react(m.id, code, now);
                        break;
                    }
                }
                if (text != nullptr && text->to == profile.call)
                {
                    replyTo = r.header.callsign;
                    replyMs = now + 4000;
                }
                // An App record mended from a seal's repairs counts as heard.
                if (const protocol::App* app = r.as<protocol::App>(); app != nullptr && (i < heardFirst || app->sealed))
                {
                    heardGame(false, r.header.callsign, *app, now);
                    heardBoard(false, r.header.callsign, r.header.time, *app, now);
                }
            }
        }
        for (const protocol::Record& r : session.takeApps())
        {
            if (const protocol::App* app = r.as<protocol::App>())
            {
                heardGame(true, r.header.callsign, *app, now);
                heardBoard(true, r.header.callsign, r.header.time, *app, now);
            }
        }
        if (session.phase() != session::SessionChat::Phase::Connected) haveSent.clear();
        drawOwnBoard(now);
        if (drawing) sendTallies(now);
        sendAnswers(now);

        if (link.groupOpen() && now >= nextMs)
        {
            // A check-in now and then, as an operator would, so a Ragtime
            // started later still learns the locators.
            if (now >= checkInMs)
            {
                chat.checkIn("", now);
                checkInMs = now + 180000;
            }
            else
            {
                chat.send(profile.lines[line++ % 3], gear, now);
            }
            std::uniform_int_distribution<int> wait(20000, 90000);
            nextMs = now + (uint64_t)wait(random);
        }
        if (shareEveryMs != 0 && link.groupOpen() && now >= shareMs)
        {
            share(now);
            shareMs = now + shareEveryMs;
        }
        // --voice: a voice message to D2G now and then.
        if (voiceEveryMs != 0 && voiceMs != 0 && link.groupOpen() && now >= voiceMs)
        {
            std::string error;
            if (broadcasts.send(writeVoiceClip(profile.call, ++voiced, random), "", now, error, false, true) == 0)
                std::fprintf(stderr, "%s: %s\n", profile.call, error.c_str());
            voiceMs = now + voiceEveryMs;
        }
        if (!replyTo.empty() && now >= replyMs)
        {
            chat.send("@" + replyTo + " copy you fine, thanks. 73 de " + profile.call, gear, now);
            replyTo.clear();
        }
        inSession(now);

        std::vector<uint8_t> stream = session.takeDataOutput(now);
        sendAll(data, stream.data(), stream.size());
        std::string lines = link.takeCommandOutput();
        sendAll(command, lines.data(), lines.size());
        std::vector<uint8_t> frames = link.takeKissOutput();
        sendAll(kiss, frames.data(), frames.size());
    }

    FakeHost host;
    link::HostLink link;
    broadcast::BroadcastChat chat;
    broadcast::Seals seals;
    broadcast::BroadcastFiles broadcasts;
    session::SessionChat session;
    files::SessionFiles files;
    files::FileHistory history;
    files::FileTraffic traffic;
    const Profile& profile;
    std::mt19937& random;
    int kiss = -1, command = -1, data = -1;
    std::string sayText;
    uint64_t sayMs = 0;
    uint64_t leaveMs = 0;
    size_t chewed = 0;
    bool fades = false;
    // The gear its chat lines go in, each bot its own, so the Broadcast
    // tab shows (and can adopt) another station's gear.
    std::string gear;
    uint64_t fadeAtMs = 0;
    std::string callWho;
    uint64_t callMs = 0;
    bool offersOnCall = false;
    std::string bulletin;
    uint64_t offerMs = 0;
    uint64_t nextMs = 0;
    uint64_t checkInMs = 0;
    size_t line = 0;
    std::string replyTo;
    uint64_t replyMs = 0;
    uint64_t shareEveryMs = 0;
    uint64_t shareMs = 0;
    int shared = 0;
    // --voice: voice messages on D2G every voiceEveryMs (voiceMs 0: this
    // bot sends none there, but answers voice in a session with voice).
    uint64_t voiceEveryMs = 0;
    uint64_t voiceMs = 0;
    uint64_t voiceReplyMs = 0;
    int voiced = 0;
    // --app-bot tictactoe: its games, by the station played.
    bool ticTacToe = false;
    std::map<std::string, Game> games;
    struct Answer
    {
        bool session = false;
        protocol::App app;
        uint64_t atMs = 0;
        std::string partner;    // the ragchew it is for, when app.to leaves it out
    };
    std::vector<Answer> answers;

    bool drawing = false;
    std::map<std::pair<std::string, uint16_t>, DrawnBoard> boards;    // by (owner, number)
    std::set<std::pair<std::string, uint16_t>> haveSent;    // in the ragchew up now
    uint64_t ownBoardMs = 0;
    int ownStrokes = 0;
};

int replay(const std::vector<std::string>& paths, ReplayHost::Options options)
{
    std::vector<link::FlightLine> recording;
    std::string why;
    if (!loadRecording(paths, recording, why))
    {
        std::fprintf(stderr, "ragtime_fake_air: %s\n", why.c_str());
        return 1;
    }
    std::unique_ptr<ReplayHost> host;
    try
    {
        host = std::make_unique<ReplayHost>(recording, options, 8100, 8300);
    }
    catch (const std::exception& e)
    {
        std::fprintf(stderr, "ragtime_fake_air: %s (is another bench or data2g-host running?)\n", e.what());
        return 1;
    }
    host->onLog = [](const std::string& line) {
        std::printf("%s\n", line.c_str());
        std::fflush(stdout);
    };
    std::signal(SIGINT, [](int) { stopping = 1; });
    std::signal(SIGTERM, [](int) { stopping = 1; });
    std::printf("Replaying %zu recorded connection%s on 127.0.0.1: KISS 8100, commands 8300, session data 8301,\n"
                "at %g times the recorded speed. Point a Ragtime at it; Ctrl-C to stop.\n",
                host->connections(), host->connections() == 1 ? "" : "s", options.speed);
    std::fflush(stdout);
    bool told = false;
    while (!stopping)
    {
        host->step(50);
        if (host->finished() && !told)
        {
            std::printf("Replay done: every recorded connection has played.\n");
            std::fflush(stdout);
            told = true;
        }
    }
    return 0;
}

} // namespace

int main(int argc, char** argv)
{
    int bots = 4;
    int airtimeMs = 1500;
    std::string callWho;
    std::vector<std::string> appBots;
    bool fades = false;
    int lossPct = 0;
    int headerLossPct = 0;
    int newerPct = 0;
    bool statusKeys = false;
    bool share = false;
    bool voiceToo = false;
    int rate = 400;
    bool snr = true;
    bool cuts = true;
    bool reasons = true;
    bool hands = true;
    bool rxModes = true;
    bool rxFroms = true;
    bool calls = true;
    int plainBytes = 0;     // --plain-kiss: a modem with no Data2G groups, frames this long
    int rigPort = 0;
    int pskrPort = 0;
    uint64_t dialHz = 14105000;
    bool dialHop = false;
    bool rigVfo = false;
    bool rigYaesu = false;
    bool rigTuner = true;
    double rigSwr = 1.3;
    int rigNoise = -40;
    std::vector<std::string> replayPaths;
    ReplayHost::Options replayOptions;
    for (int i = 1; i < argc; i++)
    {
        if (std::strcmp(argv[i], "--bots") == 0 && i + 1 < argc)
            bots = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--airtime") == 0 && i + 1 < argc)
            airtimeMs = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--call") == 0 && i + 1 < argc)
            callWho = argv[++i];
        else if (std::strcmp(argv[i], "--fade") == 0)
            fades = true;
        else if (std::strcmp(argv[i], "--rate") == 0 && i + 1 < argc)
            rate = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--loss") == 0 && i + 1 < argc)
            lossPct = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--lose-headers") == 0 && i + 1 < argc)
            headerLossPct = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--newer") == 0 && i + 1 < argc)
            newerPct = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--status-keys") == 0)
            statusKeys = true;
        else if (std::strcmp(argv[i], "--voice-file") == 0 && i + 1 < argc)
            voiceClip = argv[++i];
        else if (std::strcmp(argv[i], "--app-bot") == 0 && i + 1 < argc
                 && (std::strcmp(argv[i + 1], "tictactoe") == 0 || std::strcmp(argv[i + 1], "telautograph") == 0))
        {
            appBots.push_back(argv[++i]);
        }
        else if (std::strcmp(argv[i], "--files") == 0)
            share = true;
        else if (std::strcmp(argv[i], "--voice") == 0)
            voiceToo = true;
        else if (std::strcmp(argv[i], "--no-snr") == 0)
            snr = false;
        else if (std::strcmp(argv[i], "--no-cut") == 0)
            cuts = false;
        else if (std::strcmp(argv[i], "--no-reasons") == 0)
            reasons = false;
        else if (std::strcmp(argv[i], "--no-hands") == 0)
            hands = false;
        else if (std::strcmp(argv[i], "--no-rxmode") == 0)
            rxModes = false;
        else if (std::strcmp(argv[i], "--no-calls") == 0)
        {
            calls = false;
        }
        else if (std::strcmp(argv[i], "--no-rxfrom") == 0)
            rxFroms = false;
        else if (std::strcmp(argv[i], "--plain-kiss") == 0)
        {
            plainBytes = 126;
            if (i + 1 < argc && argv[i + 1][0] != '-') plainBytes = std::max(24, std::atoi(argv[++i]));
        }
        else if (std::strcmp(argv[i], "--rig") == 0 && i + 1 < argc)
            rigPort = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--dial") == 0 && i + 1 < argc)
            dialHz = std::strtoull(argv[++i], nullptr, 10);
        else if (std::strcmp(argv[i], "--dial-hop") == 0)
            dialHop = true;
        else if (std::strcmp(argv[i], "--rig-vfo") == 0)
            rigVfo = true;
        else if (std::strcmp(argv[i], "--rig-yaesu") == 0)
            rigYaesu = true;
        else if (std::strcmp(argv[i], "--rig-no-tuner") == 0)
            rigTuner = false;
        else if (std::strcmp(argv[i], "--rig-swr") == 0 && i + 1 < argc)
            rigSwr = std::atof(argv[++i]);
        else if (std::strcmp(argv[i], "--rig-noise") == 0 && i + 1 < argc)
            rigNoise = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--pskr") == 0 && i + 1 < argc)
            pskrPort = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--replay") == 0 && i + 1 < argc)
        {
            while (i + 1 < argc && argv[i + 1][0] != '-') replayPaths.push_back(argv[++i]);
        }
        else if (std::strcmp(argv[i], "--from") == 0 && i + 1 < argc
                 && link::parseFlightTime(argv[i + 1], replayOptions.fromMs))
            i++;
        else if (std::strcmp(argv[i], "--speed") == 0 && i + 1 < argc && std::atof(argv[i + 1]) > 0)
            replayOptions.speed = std::atof(argv[++i]);
        else
        {
            std::fprintf(stderr, "usage: ragtime_fake_air [--bots N] [--airtime MS] [--call CALL] [--fade] "
                                 "[--rate BPS] [--loss PCT] [--files] [--voice] [--voice-file FILE.sot] "
                                 "[--no-snr] [--no-cut] [--no-reasons] [--no-hands] [--no-rxmode] [--no-rxfrom] [--no-calls] [--lose-headers PCT] [--newer PCT] [--status-keys] [--app-bot tictactoe|telautograph] [--plain-kiss [BYTES]] "
                                 "[--rig PORT [--dial HZ] [--dial-hop] [--rig-vfo] [--rig-yaesu] [--rig-no-tuner] [--rig-swr X] "
                                 "[--rig-noise DB]] [--pskr PORT]\n"
                                 "       ragtime_fake_air --replay FILE|FOLDER... [--from 2026-10-25T16:20] "
                                 "[--speed X]\n");
            return 2;
        }
    }
    if (!replayPaths.empty()) return replay(replayPaths, replayOptions);
    const int maxBots = (int)(sizeof(PROFILES) / sizeof(PROFILES[0]));
    if (bots < 0) bots = 0;
    if (bots > maxBots) bots = maxBots;

    std::signal(SIGINT, [](int) { stopping = 1; });
    std::signal(SIGTERM, [](int) { stopping = 1; });

    FakeAir air;
    std::unique_ptr<FakeHost> a, b;
    std::unique_ptr<FakeRig> rig;
    std::unique_ptr<FakePskReporter> pskr;
    try
    {
        a = std::make_unique<FakeHost>(air, 2, 8100, 8300);
        b = std::make_unique<FakeHost>(air, 2, 8110, 8310);
        if (rigPort > 0)
            rig = std::make_unique<FakeRig>(rigPort, dialHz, dialHop, rigVfo, rigYaesu, rigTuner, rigSwr, rigNoise,
                                            [&a]() { return a->txPowerDb(); });
        if (pskrPort > 0)
        {
            std::vector<FakePskReporter::Station> spotters;
            for (const Profile& p : PROFILES)
                if (p.locator[0]) spotters.push_back({p.call, p.locator});
            pskr = std::make_unique<FakePskReporter>(pskrPort, spotters);
        }
    }
    catch (const std::exception& e)
    {
        std::fprintf(stderr, "ragtime_fake_air: %s (is another bench or data2g-host running?)\n", e.what());
        return 1;
    }
    for (FakeHost* h : {a.get(), b.get()})
    {
        h->setAirtimeMs(airtimeMs);
        h->setSessionRate(rate);
        h->setAnswerOnCall(2);
        h->setIdleBroadcastMs(3000);
        h->setLoss(std::min(100, std::max(0, lossPct)) / 100.0);
        h->setHeaderLoss(std::min(100, std::max(0, headerLossPct)) / 100.0);
        h->setNewer(std::min(100, std::max(0, newerPct)) / 100.0);
        h->setStatusKeys(statusKeys);
        h->setReportsSnr(snr);
        h->setCuts(cuts);
        h->setReasons(reasons);
        h->setHands(hands);
        h->setRxModes(rxModes);
        h->setRxFroms(rxFroms);
        h->setCalls(calls);
        h->setHandMs((int)(link::HAND_SECONDS * 1000.0));
        h->setSignalDb(5.0, 2.0);
        if (plainBytes > 0) h->setPlainKiss(plainBytes);
    }

    std::mt19937 random(12345);
    std::vector<std::unique_ptr<Bot>> stations;
    uint64_t start = nowMs();
    for (int i = 0; i < bots; i++)
    {
        stations.push_back(std::make_unique<Bot>(air, PROFILES[i], airtimeMs, start + 3000 + 2500 * (uint64_t)i,
                                                 random));
        stations.back()->fades = fades;
        static const char* const GEARS[] = {"qpsk-r1/3", "n10-qpsk-r1/3", "fsk8r50-r1/3", "w48-qpsk-r1/2",
                                            "n10-16qam-r1/2", "fsk16r25-r1/3", "n10-qpsk-r1/5", "w48-16qam-r1/2"};
        stations.back()->gear = GEARS[(size_t)i % (sizeof(GEARS) / sizeof(GEARS[0]))];
        stations.back()->host.setSessionRate(rate);
        // Each bot its own strength, strong to weak.
        static const double SIGNAL_DB[] = {12.0, -6.0, 3.0, -11.0, 8.0, -2.0, 15.0, -8.0};
        stations.back()->host.setReportsSnr(snr);
        stations.back()->host.setCuts(cuts);
        stations.back()->host.setReasons(reasons);
        stations.back()->host.setHands(hands);
        stations.back()->host.setRxModes(rxModes);
        stations.back()->host.setRxFroms(rxFroms);
        stations.back()->host.setCalls(calls);
        stations.back()->host.setSignalDb(SIGNAL_DB[(size_t)i % (sizeof(SIGNAL_DB) / sizeof(SIGNAL_DB[0]))], 2.0);
        if (plainBytes > 0) stations.back()->host.setPlainKiss(plainBytes);
    }
    if (share && !stations.empty())
    {
        stations.front()->shareEveryMs = 6 * 60 * 1000;
        stations.front()->shareMs = start + 60000;
    }
    if (voiceToo)
    {
        // Every bot answers voice in a session; the last broadcasts a clip
        // 40 s in and every 4 minutes.
        for (auto& s : stations) s->voiceEveryMs = 4 * 60 * 1000;
        if (!stations.empty()) stations.back()->voiceMs = start + 40000;
    }
    for (const std::string& bot : appBots)
    {
        for (auto& s : stations)
        {
            if (!s->profile.sessions) continue;
            if (bot == "tictactoe")
            {
                s->playTicTacToe();
                std::printf("%s plays tic-tac-toe (app 4): invite it from a plugin.\n", s->profile.call);
            }
            else
            {
                s->drawOnBoards(start + 90000);
                std::printf("%s draws on Telautograph boards (app 3): show it one.\n", s->profile.call);
            }
            break;
        }
    }
    for (auto& s : stations)
    {
        if (callWho.empty() || !s->profile.sessions) continue;
        s->callWho = callWho;
        s->callMs = start + 30000;
        s->offersOnCall = true;
        break;
    }

    std::printf("Fake data2g-hosts on 127.0.0.1: A KISS 8100, commands 8300, session data 8301;\n"
                "B KISS 8110, commands 8310, session data 8311.\n"
                "%d bot station%s on the air. Ctrl-C to stop.\n",
                bots, bots == 1 ? "" : "s");
    if (rig)
        std::printf("A rigctld%s%s on 127.0.0.1:%d, the dial at %llu Hz%s.\n", rigYaesu ? " playing a Yaesu" : "",
                    rigVfo ? " with --vfo" : "", rigPort,
                    (unsigned long long)dialHz, dialHop ? " (14.250 MHz one minute in three)" : "");
    if (pskr)
        std::printf("A PSKReporter on 127.0.0.1:%d: reports by UDP, the feed by MQTT on TCP.\n", pskrPort);
    std::fflush(stdout);
    while (!stopping)
    {
        air.step(20);
        uint64_t now = nowMs();
        for (auto& s : stations) s->pump(now);
        if (rig) rig->pump(now);
        if (pskr) pskr->pump(now);
    }
    return 0;
}
