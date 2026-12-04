#include "Language.h"
#include "SpotConnection.h"

#include "HostConnection.h"

#include "ragtime/protocol/Fields.h"

#include <algorithm>
#include <cstdint>
#include <ctime>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace ragtime;

namespace
{

constexpr uint64_t LOOK_UP_AGAIN_MS = 6ull * 60 * 60 * 1000;
constexpr uint64_t FEED_FIRST_WAIT_MS = 5000;
constexpr uint64_t FEED_LONGEST_WAIT_MS = 120000;
constexpr uint64_t CONNECT_TIMEOUT_MS = 20000;

std::mt19937& randomness()
{
    static std::mt19937 r{std::random_device{}()};
    return r;
}

// "16:04Z"
// "1 station", "12 stations".
std::string counted(uint64_t n, const char* thing)
{
    return std::to_string(n) + " " + thing + (n == 1 ? "" : "s");
}

std::string hhmm(uint64_t ms)
{
    std::time_t t = static_cast<std::time_t>(ms / 1000);
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    char text[16];
    std::strftime(text, sizeof text, "%H:%MZ", &tm);
    return text;
}

} // namespace

// A name looked up on a thread of its own. The thread keeps its own share,
// so quitting never waits for a slow DNS.
struct SpotConnection::Lookup
{
    std::mutex mutex;
    bool done = false;
    std::string ip;
    uint64_t startedMs = 0;
};

SpotConnection::SpotConnection(std::function<void(const std::string&)> note) : note_(std::move(note))
{
    Bind(wxEVT_SOCKET, &SpotConnection::onSocket, this);
}

SpotConnection::~SpotConnection()
{
    if (tcp_ != nullptr)
    {
        tcp_->Notify(false);
        tcp_->Destroy();
    }
    if (udp_ != nullptr) udp_->Destroy();
}

void SpotConnection::startLookup(std::shared_ptr<Lookup>& lookup, const std::string& host, uint64_t nowMs)
{
    lookup = std::make_shared<Lookup>();
    lookup->startedMs = nowMs;
    std::shared_ptr<Lookup> mine = lookup;
    std::thread([mine, host]() {
        wxIPV4address address;
        std::string ip;
        if (address.Hostname(wxString::FromUTF8(host))) ip = std::string(address.IPAddress().utf8_str());
        std::lock_guard<std::mutex> lock(mine->mutex);
        mine->ip = ip;
        mine->done = true;
    }).detach();
}

std::optional<std::string> SpotConnection::lookedUp(std::shared_ptr<Lookup>& lookup)
{
    if (!lookup) return std::nullopt;
    std::lock_guard<std::mutex> lock(lookup->mutex);
    if (!lookup->done) return std::nullopt;
    std::string ip = lookup->ip;
    lookup.reset();
    return ip;
}

void SpotConnection::apply(const Settings& settings, const spot::Receiver& receiver, uint64_t nowMs)
{
    bool feedChanged = settings.feed != settings_.feed || settings.feedHost != settings_.feedHost
                       || settings.feedPort != settings_.feedPort || settings.report != settings_.report
                       || protocol::normalCallsign(receiver.callsign) != protocol::normalCallsign(receiver_.callsign);
    bool reportMoved = settings.reportHost != settings_.reportHost || settings.test != settings_.test;
    settings_ = settings;
    receiver_ = receiver;

    if (settings_.report)
    {
        if (!spotter_)
        {
            spotter_ = std::make_unique<spot::Spotter>(static_cast<uint32_t>(randomness()()), nowMs);
            note_("PSKReporter: reporting the stations heard");
        }
        spotter_->setReceiver(receiver_);
        spotter_->setTest(settings_.test);
        if (reportMoved)
        {
            reportIp_.clear();
            reportLookup_.reset();
        }
    }
    else if (spotter_)
    {
        spotter_.reset();
        reportIp_.clear();
        note_("PSKReporter: no longer reporting");
    }

    if (feedChanged)
    {
        closeFeed("", nowMs);
        mqtt_.reset();
        feedFailures_ = 0;
        feedRetryMs_ = nowMs;
        feedProblem_.clear();
        std::string call = protocol::normalCallsign(receiver_.callsign);
        if (settings_.feed && !call.empty())
        {
            std::vector<std::string> topics{spot::heardUsTopic(call)};
            if (settings_.report) topics.push_back(spot::ourReportsTopic(call));
            mqtt_ = std::make_unique<spot::MqttSession>(
                spot::feedClientId(call, static_cast<uint32_t>(randomness()())), topics);
        }
    }
}

void SpotConnection::dial(uint64_t hz, uint64_t nowMs)
{
    if (spotter_) spotter_->dial(hz, nowMs);
}

bool SpotConnection::blocked() const
{
    // The bench reaches only a PSKReporter of its own, never the real one.
    return bench_ && (settings_.reportHost == spot::REPORT_HOST || settings_.reportHost == spot::TEST_HOST);
}

void SpotConnection::heard(const spot::Heard& heard)
{
    if (!spotter_ || blocked()) return;
    spotter_->heard(heard);
}

void SpotConnection::send(const std::vector<std::vector<uint8_t>>& datagrams, uint64_t nowMs)
{
    if (datagrams.empty()) return;
    if (reportIp_.empty())
    {
        reportProblem_ = subst(tr("can't find {0}"), {settings_.reportHost});
        note_("PSKReporter: " + reportProblem_ + "; " + std::to_string(datagrams.size()) + " datagram(s) dropped");
        return;
    }
    if (udp_ == nullptr)
    {
        // Bound once, to a port of the system's choosing, for the whole run.
        wxIPV4address any;
        any.AnyAddress();
        any.Service(0);
        udp_ = new wxDatagramSocket(any, wxSOCKET_NOWAIT);
        if (!udp_->IsOk())
        {
            udp_->Destroy();
            udp_ = nullptr;
            reportProblem_ = tr("can't open a UDP socket");
            note_("PSKReporter: " + reportProblem_);
            return;
        }
    }
    wxIPV4address to;
    to.Hostname(wxString::FromUTF8(reportIp_));
    to.Service(static_cast<unsigned short>(settings_.reportPort));
    size_t bytes = 0;
    for (const std::vector<uint8_t>& d : datagrams)
    {
        udp_->SendTo(to, d.data(), static_cast<wxUint32>(d.size()));
        if (udp_->Error())
        {
            reportProblem_ = tr("sending failed");
            note_("PSKReporter: sending to " + reportIp_ + " failed");
            return;
        }
        bytes += d.size();
    }
    reportProblem_.clear();
    note_("PSKReporter: sent " + counted(spotter_->lastSentReports(), "station") + " to " + reportIp_ + ":"
          + std::to_string(settings_.reportPort) + " in " + std::to_string(datagrams.size()) + " datagram(s), "
          + std::to_string(bytes) + " bytes" + (settings_.test ? " (test)" : ""));
    (void)nowMs;
}

void SpotConnection::tick(uint64_t nowMs)
{
    if (spotter_)
    {
        // The name, at the start and every few hours, ready before the first send.
        if (std::optional<std::string> ip = lookedUp(reportLookup_))
        {
            if (!ip->empty()) reportIp_ = *ip;
            reportLookedUpMs_ = nowMs;
        }
        if (!reportLookup_ && (reportIp_.empty() ? nowMs >= reportLookedUpMs_ + 60000 || reportLookedUpMs_ == 0
                                                 : nowMs >= reportLookedUpMs_ + LOOK_UP_AGAIN_MS))
        {
            startLookup(reportLookup_, settings_.reportHost, nowMs);
        }
        std::vector<std::vector<uint8_t>> due = spotter_->tick(nowMs);
        if (!blocked()) send(due, nowMs);
    }

    if (!mqtt_) return;
    if (std::optional<std::string> ip = lookedUp(feedLookup_))
    {
        if (ip->empty())
            closeFeed(subst(tr("can't find {0}"), {settings_.feedHost}), nowMs);
        else
        {
            wxIPV4address address;
            address.Hostname(wxString::FromUTF8(*ip));
            address.Service(static_cast<unsigned short>(settings_.feedPort));
            tcp_ = new wxSocketClient(wxSOCKET_NOWAIT);
            tcp_->SetEventHandler(*this);
            tcp_->SetNotify(wxSOCKET_CONNECTION_FLAG | wxSOCKET_INPUT_FLAG | wxSOCKET_OUTPUT_FLAG | wxSOCKET_LOST_FLAG);
            tcp_->Notify(true);
            tcp_->Connect(address, false);
            feedState_ = subst(tr("connecting to {0}"), {*ip});
            feedRetryMs_ = nowMs;
        }
    }
    if (tcp_ == nullptr && !feedLookup_ && nowMs >= feedRetryMs_) openFeed(nowMs);
    if (tcp_ != nullptr && !tcpUp_ && nowMs >= feedRetryMs_ + CONNECT_TIMEOUT_MS)
        closeFeed(subst(tr("no answer from {0}"), {settings_.feedHost}), nowMs);
    if (tcpUp_) mqtt_->tick(nowMs);
    pumpFeed(nowMs);
}

void SpotConnection::openFeed(uint64_t nowMs)
{
    feedState_ = subst(tr("looking up {0}"), {settings_.feedHost});
    startLookup(feedLookup_, settings_.feedHost, nowMs);
}

void SpotConnection::closeFeed(const std::string& why, uint64_t nowMs)
{
    if (tcp_ != nullptr)
    {
        tcp_->Notify(false);
        tcp_->Destroy();
        tcp_ = nullptr;
    }
    tcpUp_ = false;
    feedOut_.clear();
    feedLookup_.reset();
    if (mqtt_) mqtt_->closed();
    if (why.empty()) return;
    feedProblem_ = why;
    feedState_.clear();
    // A few seconds, longer each time, up to two minutes, with a little
    // jitter, as the feed asks.
    uint64_t wait = FEED_FIRST_WAIT_MS << std::min(feedFailures_, 5);
    wait = std::min(wait, FEED_LONGEST_WAIT_MS);
    std::uniform_int_distribution<uint64_t> jitter(0, wait / 5);
    feedRetryMs_ = nowMs + wait + jitter(randomness());
    feedFailures_++;
    note_("PSKReporter feed: " + why + "; trying again in " + std::to_string((feedRetryMs_ - nowMs + 999) / 1000)
          + " s");
}

void SpotConnection::onSocket(wxSocketEvent& event)
{
    if (tcp_ == nullptr || event.GetSocket() != tcp_ || !mqtt_) return;
    uint64_t now = HostConnection::nowMs();
    switch (event.GetSocketEvent())
    {
        case wxSOCKET_CONNECTION:
            tcpUp_ = true;
            feedState_ = subst(tr("connected to {0}"), {settings_.feedHost});
            mqtt_->opened(now);
            break;
        case wxSOCKET_INPUT:
        {
            uint8_t buffer[4096];
            for (;;)
            {
                tcp_->Read(buffer, sizeof buffer);
                size_t n = tcp_->LastReadCount();
                if (n == 0) break;
                mqtt_->received(buffer, n, now);
            }
            break;
        }
        case wxSOCKET_OUTPUT:
            break;
        case wxSOCKET_LOST:
            closeFeed(subst(tcpUp_ ? tr("{0} closed the connection") : tr("{0} refused"), {settings_.feedHost}),
                      now);
            return;
    }
    pumpFeed(now);
}

void SpotConnection::pumpFeed(uint64_t nowMs)
{
    if (!mqtt_) return;
    std::string us = protocol::normalCallsign(receiver_.callsign);
    for (const spot::MqttSession::Event& e : mqtt_->takeEvents())
    {
        using Kind = spot::MqttSession::Event::Kind;
        switch (e.kind)
        {
            case Kind::Up:
                feedFailures_ = 0;
                feedProblem_.clear();
                note_("PSKReporter feed: connected to " + settings_.feedHost);
                break;
            case Kind::Subscribed:
                feedState_ = subst(tr("listening for spots of {0}"), {us});
                break;
            case Kind::Refused:
                feedProblem_ = e.why;
                note_("PSKReporter feed: " + e.why);
                break;
            case Kind::Message:
            {
                spot::FeedSpot s;
                if (!spot::parseFeedSpot(e.payload, s) || !seen_.fresh(s.sequence)) break;
                uint64_t at = s.atSeconds * 1000;
                if (protocol::normalCallsign(s.receiver) == us && spot::isData2G(s))
                    lastOursLandedMs_ = std::max(lastOursLandedMs_, at);
                if (protocol::normalCallsign(s.sender) == us)
                {
                    if (spot::isData2G(s)) lastOfUsMs_ = std::max(lastOfUsMs_, at);
                    feedSpots_.push_back(s);
                }
                break;
            }
            case Kind::Down:
                closeFeed(e.why, nowMs);
                return;
        }
    }
    writeFeed();
}

void SpotConnection::writeFeed()
{
    if (!mqtt_) return;
    std::vector<uint8_t> bytes = mqtt_->takeOutgoing();
    feedOut_.append(bytes.begin(), bytes.end());
    if (tcp_ == nullptr || !tcpUp_ || feedOut_.empty()) return;
    tcp_->Write(feedOut_.data(), static_cast<wxUint32>(feedOut_.size()));
    feedOut_.erase(0, tcp_->LastWriteCount());
}

std::vector<spot::FeedSpot> SpotConnection::takeFeedSpots()
{
    std::vector<spot::FeedSpot> out;
    out.swap(feedSpots_);
    return out;
}

void SpotConnection::quit(uint64_t nowMs)
{
    if (spotter_ && !blocked()) send(spotter_->flush(nowMs), nowMs);
    if (mqtt_ && tcpUp_)
    {
        mqtt_->close();
        writeFeed();
    }
}

std::string SpotConnection::status(uint64_t nowMs) const
{
    std::string out;
    if (blocked())
    {
        out = tr("The host is the bench's, so nothing is reported.");
    }
    else if (spotter_)
    {
        if (spotter_->reportsSent() > 0)
            out = subst(trn("Sent {0} station, the last batch at {1}.", "Sent {0} stations, the last batch at {1}.",
                            spotter_->reportsSent()),
                        {std::to_string(spotter_->reportsSent()), hhmm(spotter_->lastSentMs())});
        else
            out = tr("Nothing sent yet.");
        if (spotter_->queued() > 0)
        {
            uint64_t next = spotter_->nextSendMs();
            uint64_t minutes = next > nowMs ? (next - nowMs + 59999) / 60000 : 0;
            const uint64_t about = std::max<uint64_t>(minutes, 1);
            out += " " + subst(trn("{0} waiting, going in about {1} minute.", "{0} waiting, going in about {1} minutes.",
                                   about),
                               {std::to_string(spotter_->queued()), std::to_string(about)});
        }
        if (!reportProblem_.empty()) out += " " + subst(tr("Problem: {0}."), {reportProblem_});
        if (lastOursLandedMs_ != 0) out += " " + subst(tr("The last of ours seen on PSKReporter: {0}."), {hhmm(lastOursLandedMs_)});
    }
    if (mqtt_)
    {
        out += out.empty() ? "" : "\n";
        out += subst(tr("The feed: {0}."), {!feedProblem_.empty() && !tcpUp_ ? feedProblem_
                                            : feedState_.empty()              ? tr("starting")
                                                                              : feedState_});
        if (lastOfUsMs_ != 0) out += " " + subst(tr("The last spot of you: {0}."), {hhmm(lastOfUsMs_)});
    }
    return out;
}
