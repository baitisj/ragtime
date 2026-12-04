// Spotting: the stations Ragtime hears, reported to PSKReporter by the
// rules of https://pskreporter.info/pskdev (docs/PSKREPORTER.md).
//
// Each burst heard from another station is offered here, as the path log
// gets it. A spot needs a callsign decoded off the air, and a frequency:
// the dial from rigctld or Hamlib, moved to the burst's centre (Data2G
// centres every mode on 1500 Hz of audio). Spots wait in a queue, one per
// callsign, and go in one datagram every 5 to 6 minutes, the moment drawn
// at random and timed from the start, never from the clock's minute. A
// station already reported on a band isn't reported there again for an
// hour, unless its locator has come since.
//
// No sockets and no clock: the time is passed in, and tick() hands back
// the datagrams to send to report.pskreporter.info, port 4739.
#ifndef RAGTIME_SPOT_SPOTTER_H
#define RAGTIME_SPOT_SPOTTER_H

#include "ragtime/spot/Ipfix.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace ragtime
{
namespace spot
{

// The mode name PSKReporter shows. ADIF would file it as MODE DYNAMIC,
// SUBMODE DATA2G (Andrew, 2026-12-02); pskdev takes a SUBMODE value.
inline const char* const MODE_NAME = "DATA2G";

// Every Data2G mode is centred on this much audio (ear/Passbands.h).
constexpr uint64_t AUDIO_CENTRE_HZ = 1500;

// The rig's mode, as far as it matters here.
enum class Sideband
{
    Unknown,    // not read: taken as USB below 30 MHz, as Data2G is used there
    Usb,        // USB, PKTUSB, USB-D...
    Lsb,
    Fm,
    Other,      // AM, CW, RTTY...: no spot
};

// Hamlib's mode names ("USB", "PKTUSB", "LSB", "FM", "PKTFM", "FMN"...).
Sideband sidebandOf(const std::string& hamlibMode);

// The burst's centre on the air, from the dial: none when the mode can't
// carry Data2G or isn't known above 30 MHz.
std::optional<uint64_t> signalHz(uint64_t dialHz, Sideband sideband);

// A burst heard from another station.
struct Heard
{
    uint64_t atMs = 0;
    std::string call;
    std::optional<double> snrDb;
    uint64_t dialHz = 0;                // 0 while the dial isn't read
    Sideband sideband = Sideband::Unknown;
    std::string locator;                // from the station's own Hello
};

// What became of a burst offered.
enum class Verdict
{
    Queued,         // a new spot
    Merged,         // the station was queued already: the newer one kept
    Repeat,         // reported on this band in the last hour
    OwnCall,
    NotACallsign,
    NoDial,
    DialMoving,     // the dial moved under the burst
    NotOnABand,     // outside the amateur bands, or a mode that can't be Data2G
};

const char* verdictName(Verdict verdict);

class Spotter
{
public:
    static constexpr uint64_t INTERVAL_MS = 5 * 60 * 1000;
    static constexpr uint64_t JITTER_MS = 60 * 1000;
    static constexpr uint64_t REPEAT_MS = 60 * 60 * 1000;
    static constexpr uint64_t TEMPLATES_EVERY_MS = 60 * 60 * 1000;
    static constexpr int TEMPLATES_FIRST = 3;
    static constexpr uint64_t DIAL_SETTLE_MS = 5000;
    // A flush on quitting only this long after the last send.
    static constexpr uint64_t QUIT_GAP_MS = 60 * 1000;

    // seed: random (the observation id and the timer's jitter come from it).
    Spotter(uint32_t seed, uint64_t nowMs);

    // Who we are. Spots wait until there is a callsign and a locator.
    // A change sends the templates again, as at the start. A spot heard
    // before a change of locator still goes with the locator it was heard
    // at, and a station heard from a new locator is new there.
    void setReceiver(const Receiver& receiver);
    const Receiver& receiver() const { return receiver_; }
    // Mark every report a test (for PSKReporter's test listener).
    void setTest(bool test) { test_ = test; }
    bool test() const { return test_; }

    // Every dial reading, so a burst heard while it moves is left out.
    void dial(uint64_t hz, uint64_t nowMs);

    Verdict heard(const Heard& heard);

    // The datagrams due now, usually none; more than one only when the
    // queue overflows one.
    std::vector<std::vector<uint8_t>> tick(uint64_t nowMs);
    // On quitting: what is queued, unless the last send was under a
    // minute ago.
    std::vector<std::vector<uint8_t>> flush(uint64_t nowMs);

    size_t queued() const { return queue_.size(); }
    uint64_t nextSendMs() const { return nextMs_; }
    uint64_t lastSentMs() const { return lastSentMs_; }
    size_t lastSentReports() const { return lastSentReports_; }
    size_t reportsSent() const { return reportsSent_; }
    uint32_t observationId() const { return writer_.observationId(); }

private:
    struct Queued
    {
        Report report;
        std::string band;
        // Our locator when it was heard: a spot goes from where it was
        // heard, though a plugin has moved us since (docs/PLUGINS.md,
        // "Where reports come from"). "" while we had none.
        std::string where;
    };
    struct Sent
    {
        uint64_t atMs = 0;
        bool withLocator = false;
    };

    std::vector<std::vector<uint8_t>> send(uint64_t nowMs);
    uint64_t interval();

    std::mt19937 random_;
    IpfixWriter writer_;
    Receiver receiver_;
    bool test_ = false;
    uint64_t nextMs_ = 0;
    std::map<std::string, Queued> queue_;           // by callsign
    std::map<std::string, Sent> sent_;              // by callsign, band and where
    uint64_t dialHz_ = 0;
    uint64_t dialMovedMs_ = 0;
    int templatesLeft_ = TEMPLATES_FIRST;
    uint64_t templatesMs_ = 0;
    uint64_t lastSentMs_ = 0;
    size_t lastSentReports_ = 0;
    size_t reportsSent_ = 0;
};

} // namespace spot
} // namespace ragtime

#endif
