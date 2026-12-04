#include "ragtime/spot/Spotter.h"

#include "ragtime/globus/Globe.h"
#include "ragtime/protocol/Fields.h"
#include "ragtime/radio/Bands.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ragtime
{
namespace spot
{

namespace
{

constexpr uint64_t HF_TOP_HZ = 30000000;

std::string upper(std::string s)
{
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

bool startsWith(const std::string& s, const char* prefix)
{
    return s.rfind(prefix, 0) == 0;
}

// A callsign as it came, if it is one: letters, digits and '/', with a
// letter and a digit in it.
std::string spottable(const std::string& call)
{
    std::string normal = protocol::normalCallsign(call);
    bool letter = false, digit = false;
    for (char c : normal)
    {
        letter = letter || std::isalpha(static_cast<unsigned char>(c));
        digit = digit || std::isdigit(static_cast<unsigned char>(c));
    }
    return letter && digit ? normal : std::string();
}

// Four characters of a station's locator: it told the net its square,
// not necessarily the world.
std::string square(const std::string& locator)
{
    std::string tidy = globus::tidyLocator(locator);
    return tidy.size() >= 4 ? tidy.substr(0, 4) : std::string();
}

uint32_t seconds(uint64_t ms)
{
    return static_cast<uint32_t>(ms / 1000);
}

} // namespace

Sideband sidebandOf(const std::string& hamlibMode)
{
    std::string m = upper(hamlibMode);
    if (m.empty()) return Sideband::Unknown;
    if (m == "USB" || m == "PKTUSB" || m == "USB-D" || m == "DATA-U" || m == "USBD") return Sideband::Usb;
    if (m == "LSB" || m == "PKTLSB" || m == "LSB-D" || m == "DATA-L" || m == "LSBD") return Sideband::Lsb;
    if (startsWith(m, "FM") || m == "PKTFM" || m == "PKTFMN" || m == "WFM") return Sideband::Fm;
    return Sideband::Other;
}

std::optional<uint64_t> signalHz(uint64_t dialHz, Sideband sideband)
{
    if (dialHz == 0) return std::nullopt;
    switch (sideband)
    {
    case Sideband::Usb:
        return dialHz + AUDIO_CENTRE_HZ;
    case Sideband::Lsb:
        if (dialHz <= AUDIO_CENTRE_HZ) return std::nullopt;
        return dialHz - AUDIO_CENTRE_HZ;
    case Sideband::Fm:
        return dialHz;
    case Sideband::Unknown:
        if (dialHz < HF_TOP_HZ) return dialHz + AUDIO_CENTRE_HZ;
        return std::nullopt;
    case Sideband::Other:
        break;
    }
    return std::nullopt;
}

const char* verdictName(Verdict verdict)
{
    switch (verdict)
    {
    case Verdict::Queued: return "queued";
    case Verdict::Merged: return "merged";
    case Verdict::Repeat: return "reported this hour";
    case Verdict::OwnCall: return "our own call";
    case Verdict::NotACallsign: return "not a callsign";
    case Verdict::NoDial: return "no dial";
    case Verdict::DialMoving: return "dial moving";
    case Verdict::NotOnABand: return "not on a band";
    }
    return "";
}

Spotter::Spotter(uint32_t seed, uint64_t nowMs) : random_(seed), writer_(static_cast<uint32_t>(random_()))
{
    nextMs_ = nowMs + interval();
}

uint64_t Spotter::interval()
{
    std::uniform_int_distribution<uint64_t> jitter(0, JITTER_MS);
    return INTERVAL_MS + jitter(random_);
}

void Spotter::setReceiver(const Receiver& receiver)
{
    if (receiver.callsign == receiver_.callsign && receiver.locator == receiver_.locator
        && receiver.software == receiver_.software && receiver.antenna == receiver_.antenna)
        return;
    receiver_ = receiver;
    templatesLeft_ = TEMPLATES_FIRST;
}

void Spotter::dial(uint64_t hz, uint64_t nowMs)
{
    if (hz == dialHz_) return;
    dialHz_ = hz;
    dialMovedMs_ = nowMs;
}

Verdict Spotter::heard(const Heard& h)
{
    std::string call = spottable(h.call);
    if (call.empty()) return Verdict::NotACallsign;
    if (call == protocol::normalCallsign(receiver_.callsign)) return Verdict::OwnCall;
    if (h.dialHz == 0) return Verdict::NoDial;
    if (h.dialHz != dialHz_ || (dialMovedMs_ != 0 && h.atMs < dialMovedMs_ + DIAL_SETTLE_MS))
        return Verdict::DialMoving;
    std::optional<uint64_t> hz = signalHz(h.dialHz, h.sideband);
    if (!hz) return Verdict::NotOnABand;
    std::string band = radio::bandOf(*hz);
    if (band.empty()) return Verdict::NotOnABand;

    std::string locator = square(h.locator);
    std::string where = globus::tidyLocator(receiver_.locator);
    auto sent = sent_.find(call + "\t" + band + "\t" + where);
    if (sent != sent_.end() && h.atMs < sent->second.atMs + REPEAT_MS && (sent->second.withLocator || locator.empty()))
        return Verdict::Repeat;

    Report r;
    r.callsign = call;
    r.frequencyHz = *hz;
    r.snrDb = h.snrDb ? static_cast<int>(std::lround(*h.snrDb)) : 0;
    r.mode = MODE_NAME;
    r.atSeconds = seconds(h.atMs);
    r.locator = locator;

    auto queued = queue_.find(call);
    if (queued == queue_.end())
    {
        queue_[call] = Queued{r, band, where};
        return Verdict::Queued;
    }
    // The newer burst, with the better S/N of the two on the same band
    // heard from the same place, and a locator if either had one.
    Queued& q = queued->second;
    if (q.band == band && q.where == where) r.snrDb = std::max(r.snrDb, q.report.snrDb);
    if (r.locator.empty()) r.locator = q.report.locator;
    q = Queued{r, band, where};
    return Verdict::Merged;
}

std::vector<std::vector<uint8_t>> Spotter::send(uint64_t nowMs)
{
    std::vector<std::vector<uint8_t>> out;
    if (queue_.empty()) return out;
    if (spottable(receiver_.callsign).empty() || globus::tidyLocator(receiver_.locator).empty()) return out;

    // The spots by where they were heard, ours now first: the receiver
    // record names the locator, so each place has datagrams of its own.
    std::string here = globus::tidyLocator(receiver_.locator);
    std::vector<std::pair<std::string, std::vector<Report>>> places;
    size_t count = 0;
    for (const auto& [call, q] : queue_)
    {
        std::string where = q.where.empty() ? here : q.where;
        auto place = std::find_if(places.begin(), places.end(), [&](const auto& p) { return p.first == where; });
        if (place == places.end()) place = places.insert(where == here ? places.begin() : places.end(),
                                                          {where, std::vector<Report>()});
        place->second.push_back(q.report);
        Sent& s = sent_[call + "\t" + q.band + "\t" + q.where];
        s.atMs = static_cast<uint64_t>(q.report.atSeconds) * 1000;
        s.withLocator = !q.report.locator.empty();
        count++;
    }
    queue_.clear();

    bool templates = templatesLeft_ > 0 || nowMs >= templatesMs_ + TEMPLATES_EVERY_MS;
    for (const auto& [where, reports] : places)
    {
        Receiver receiver = receiver_;
        receiver.locator = where;
        size_t first = 0;
        while (first < reports.size())
        {
            size_t n = std::max<size_t>(1, IpfixWriter::fits(receiver, reports, first, templates));
            std::vector<Report> part(reports.begin() + static_cast<std::ptrdiff_t>(first),
                                     reports.begin() + static_cast<std::ptrdiff_t>(std::min(first + n, reports.size())));
            out.push_back(writer_.datagram(receiver, part, seconds(nowMs), templates, test_));
            if (templates)
            {
                if (templatesLeft_ > 0) templatesLeft_--;
                templatesMs_ = nowMs;
                templates = templatesLeft_ > 0;
            }
            first += part.size();
        }
    }
    lastSentMs_ = nowMs;
    lastSentReports_ = count;
    reportsSent_ += count;

    // Forget what an hour has passed over.
    for (auto s = sent_.begin(); s != sent_.end();)
    {
        if (s->second.atMs + REPEAT_MS <= nowMs) s = sent_.erase(s);
        else ++s;
    }
    return out;
}

std::vector<std::vector<uint8_t>> Spotter::tick(uint64_t nowMs)
{
    if (nowMs < nextMs_) return {};
    nextMs_ = nowMs + interval();
    return send(nowMs);
}

std::vector<std::vector<uint8_t>> Spotter::flush(uint64_t nowMs)
{
    if (lastSentMs_ != 0 && nowMs < lastSentMs_ + QUIT_GAP_MS) return {};
    return send(nowMs);
}

} // namespace spot
} // namespace ragtime
