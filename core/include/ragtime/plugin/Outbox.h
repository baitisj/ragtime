// A plugin's messages on their way out (docs/PLUGINS.md, "Sending" and
// "The airtime budget"): each one checked, numbered, held or queued, let
// go to Ragtime's chat when it may go, and followed until it is on the
// air, delivered or rejected. Every change of state is kept for the
// plugin to hear as send.state.
//
// The budget lives here, where a plugin can't reach it: seconds of
// airtime on D2G in a sliding window, at most one burst nobody just
// asked for (the operator, or the far end) every so often, and nothing (but answers) once
// the operator has been away a while.
//
// No clock and no sockets: the time is passed in, and the app hands what
// release() gives to BroadcastChat or SessionChat, then reports back.
#ifndef RAGTIME_PLUGIN_OUTBOX_H
#define RAGTIME_PLUGIN_OUTBOX_H

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ragtime::plugin
{

enum class Path
{
    Broadcast,  // on D2G
    Session,    // in the ragchew, to its partner
};

enum class SendState
{
    Accepted,
    Queued,
    Transmitted,
    Sealed,     // D2G, sent sealed: the seal listing it has gone
    Delivered,
    Rejected,
};

// What a queued message waits for.
enum class QueuedWhy
{
    Channel,    // its burst, or the host
    Budget,     // the plugin's airtime budget
    Throttle,   // the gap between bursts nobody just asked for
    Session,    // the ragchew's stream, busy with a file
    Held,       // a hold: see Hold
};

// Why sending is held (docs/PLUGINS.md, "Why sending is held").
enum class Hold
{
    None,
    Paused,         // the operator paused sending
    ReceiveOnly,    // the dial is outside the data segments
    SwrTrip,
    Away,           // nobody has used the plugin for a while
    Automatic,      // the station is marked automatic
    TurnedOff,      // the operator turned the plugin's sending off
    HostDown,       // no data2g-host
};

enum class Reason
{
    None,
    TooBig,
    BadTo,
    BadNotice,
    BadApp,
    Budget,
    QueueFull,
    HostDown,
    NoSession,
    SessionEnded,
    Held,
    NotSent,
    Stopped,
    NoSeals,    // sent sealed, and this plugin may not seal
    NoHands,    // asked for Hands, and this plugin may not use them
    HandsUnavailable,   // asked for Hands, and this host has none (yet)
    BadHands,   // asked for Hands in a ragchew, sealed, or with numbers out of range
};

enum class Retry
{
    No,
    After,
    WhenReady,
};

// The words on the wire.
const char* pathName(Path path);
const char* stateName(SendState state);
const char* whyName(QueuedWhy why);
const char* holdName(Hold hold);        // "" for None
const char* reasonName(Reason reason);  // "" for None
const char* retryName(Retry retry);
// The retry hint that goes with a reason.
Retry retryFor(Reason reason);

// What Ragtime says about the link, as release() and submit() see it.
struct Conditions
{
    std::string callsign;           // ours; empty: nothing can go
    bool hostUp = false;
    Hold held = Hold::None;         // the station's hold on every plugin (Paused to TurnedOff)
    bool sessionUp = false;
    std::string partner;
    bool sessionBusy = false;       // the stream is busy with a file and this plugin has had its half
    bool handsHere = false;         // the host has shown it does Hands (docs/PLUGINS.md, "Hands")
};

struct Limits
{
    double seconds = 60.0;                  // airtime on D2G in the window
    uint64_t windowMs = 10 * 60 * 1000;
    uint64_t unpromptedGapMs = 30 * 1000;   // between bursts nobody just asked for
    uint64_t promptedMs = 10 * 1000;        // a send this soon after the operator acted is theirs,
                                            // and this soon after the far end's message for it, with
                                            // the operator present, its answer: both go at once
    uint64_t presentMs = 10 * 60 * 1000;    // the operator counts as present this long
    uint64_t answerMs = 2 * 60 * 1000;      // a send this soon after hearing the far end is an answer
    size_t maxWaiting = 8;
    uint64_t heldMaxMs = 2 * 60 * 1000;     // held this long, a message is rejected
};

// A Hand window after a message's burst (docs/PLUGINS.md, "Hands"): the
// plugins that hear it answer delayS after the burst ends, in the first
// so many channels (8, 20 or 40; 0 for all this station has).
constexpr double HANDS_DELAY_MIN_S = 3.0;
constexpr double HANDS_DELAY_MAX_S = 20.0;
constexpr double HANDS_DELAY_S = 5.0;

struct HandsAsk
{
    double delayS = HANDS_DELAY_S;
    int channels = 0;
};

// How long a window holds the channel: the delay, the Hand and the
// search either side of it.
double handsWindowSeconds(const HandsAsk& ask);

struct Send
{
    Path path = Path::Broadcast;
    std::string to;
    std::vector<uint8_t> data;
    std::string notice;
    bool start = false;
    bool sealed = false;    // D2G only: sealed and repaired as a sealed Text is
    // D2G only, unsealed: it may wait this long for a burst that goes
    // anyway (a chat line, another plugin's message), then goes alone.
    uint32_t rideS = 0;
    // D2G only, unsealed: a Hand window after its burst, which goes alone.
    std::optional<HandsAsk> hands;
};

// The longest a message may wait to ride along (docs/PLUGINS.md, "ride_s").
constexpr uint32_t MAX_RIDE_S = 600;

// One message let go: the app makes an App record of it.
struct Release
{
    uint64_t id = 0;
    Send send;
};

struct Submitted
{
    uint64_t id = 0;
    SendState state = SendState::Accepted;  // or Rejected
    Reason reason = Reason::None;
    Retry retry = Retry::No;
    double afterS = 0.0;
};

// A message's new state, for send.state.
struct Change
{
    uint64_t id = 0;
    SendState state = SendState::Queued;
    QueuedWhy why = QueuedWhy::Channel;     // Queued
    Hold held = Hold::None;                 // Queued, why Held
    Reason reason = Reason::None;           // Rejected
    Retry retry = Retry::No;                // Rejected
    double afterS = 0.0;                    // Queued for the budget, or Rejected with Retry::After
    uint32_t time = 0;                      // Transmitted: Unix seconds
    uint32_t made = 0;                      // Transmitted: the record's header time, 0 if unknown
};

class Outbox
{
public:
    explicit Outbox(Limits limits = Limits());

    void setLimits(const Limits& limits) { limits_ = limits; }
    const Limits& limits() const { return limits_; }
    // The most bytes of data (and notice with its length byte) a message
    // may carry on each path: Room.h's figures, capped at the plugin's own.
    void setRoom(size_t broadcast, size_t session)
    {
        roomBroadcast_ = broadcast;
        roomSession_ = session;
    }
    // Seconds of airtime a message with so many bytes takes on D2G at the
    // gear in use; none set, a byte a second (a slow gear's order).
    void setAirtime(std::function<double(size_t bytes)> secondsFor) { airtime_ = std::move(secondsFor); }
    // Whether its messages may go sealed: its manifest asks for seals and
    // the operator lets it. A sealed send is refused (NoSeals) otherwise.
    void setSeals(bool may) { seals_ = may; }
    bool seals() const { return seals_; }
    // Whether it may use Hands: its manifest asks ("hands": true) and the
    // operator lets it. A send asking for a window is refused (NoHands)
    // otherwise.
    void setHands(bool may) { hands_ = may; }
    bool hands() const { return hands_; }
    // Unrestricted airtime (Settings > Plugins, off by default): no budget
    // and no gap between unasked bursts. Its airtime is still counted, so
    // the budget is as it would be once it is restricted again. The holds,
    // the operator away among them, still hold it.
    void setUnrestricted(bool unrestricted) { unrestricted_ = unrestricted; }
    bool unrestricted() const { return unrestricted_; }

    // The operator used the plugin (its menu, tab or window).
    void operatorActive(uint64_t nowMs);
    // A message for the plugin came from the far end: answers may go for
    // a while, even with the operator away.
    // `addressed`: sent to this station by name (a game's move), which
    // the plugin may answer at once.
    void heardForMe(uint64_t nowMs, bool addressed = false);
    bool operatorPresent(uint64_t nowMs) const;

    Submitted submit(Send send, const Conditions& now, uint64_t nowMs);
    // The messages that may go now, oldest first on each path. Each stays
    // here, queued, until transmitted() or failed().
    // riding: a burst goes now anyway, so messages waiting to ride along
    // may go in it too, with no gap of their own.
    // handsFree: a Hand window could be had now. At most one message
    // asking for one is let go, and never while riding: it goes alone.
    std::vector<Release> release(const Conditions& now, uint64_t nowMs, bool riding = false, bool handsFree = false);
    void transmitted(uint64_t id, uint32_t timeS, uint32_t madeS = 0);
    void delivered(uint64_t id);
    // A sealed message transmitted on D2G: the seal listing it has gone.
    void sealed(uint64_t id);
    // The app couldn't send it after all: NotSent (the host dropped it, or
    // two minutes passed), SessionEnded, HostDown. Its airtime is given back.
    void failed(uint64_t id, Reason reason, uint64_t nowMs);
    // The ragchew ended: session messages not yet on the air are rejected.
    // Returns those transmitted and never delivered.
    std::vector<uint64_t> sessionEnded();
    // Holds that have lasted too long end in rejection.
    void tick(uint64_t nowMs);
    // The plugin is going: everything not on the air is rejected.
    void stop();

    std::vector<Change> takeChanges();
    // Airtime the plugin may still use on D2G, now: unrestricted, the
    // whole budget, as a plugin that weighs its sends by it should see.
    double secondsLeft(uint64_t nowMs) const;
    // Airtime spent on D2G in the window, unrestricted or not.
    double secondsUsed(uint64_t nowMs) const;
    // Spends in the window: transport is told again when one goes or comes.
    size_t spends(uint64_t nowMs) const;
    // Until the oldest spend in the window falls out of it, and some
    // airtime comes back; 0 when nothing is spent.
    uint64_t nextRefillMs(uint64_t nowMs) const;
    // Until the newest falls out, and the whole budget is back; 0 when
    // nothing is spent.
    uint64_t fullRefillMs(uint64_t nowMs) const;
    // How long a send made now still skips the gap between unasked
    // bursts: the operator used the plugin, or (operator present) a
    // message for it came, within promptedMs. 0 when it wouldn't.
    uint64_t promptedLeftMs(uint64_t nowMs) const;
    // Data bytes a second of airtime carries at the gear, over a long
    // message (a short one costs more for its burst); 0 when unknown.
    double bytesPerSecond() const;
    // Messages not yet on the air.
    size_t waiting() const;

private:
    struct Entry
    {
        uint64_t id = 0;
        Send send;
        SendState state = SendState::Queued;
        QueuedWhy why = QueuedWhy::Channel;
        Hold held = Hold::None;
        bool withHost = false;      // let go to the chat
        bool prompted = false;      // the operator had just acted
        bool answer = false;        // the far end had just been heard
        uint64_t heldSinceMs = 0;   // when its current hold began, or 0
        double cost = 0.0;          // airtime spent on it, D2G
        bool reported = false;      // a Queued change has gone for its current why/held
        double afterS = 0.0;
        uint64_t budgetDueMs = 0;   // when the budget wait last told ends
        uint64_t rideUntilMs = 0;   // waits for a burst going anyway until then
    };

    double costOf(const Send& send) const;
    // Airtime left in the window, unrestricted or not.
    double budgetLeft(uint64_t nowMs) const;
    void prune(uint64_t nowMs);
    // How long until secondsLeft() reaches need, in ms.
    uint64_t waitFor(double need, uint64_t nowMs) const;
    void queue(Entry& e, QueuedWhy why, Hold held, double afterS, uint64_t nowMs);
    void reject(Entry& e, Reason reason, double afterS = 0.0);
    Entry* find(uint64_t id);
    void dropSettled();

    Limits limits_;
    size_t roomBroadcast_ = 0;
    size_t roomSession_ = 0;
    std::function<double(size_t)> airtime_;
    bool seals_ = false;
    bool hands_ = false;
    bool unrestricted_ = false;
    std::deque<Entry> entries_;
    struct Spent
    {
        uint64_t ms = 0;
        double seconds = 0.0;
        uint64_t id = 0;
    };
    std::deque<Spent> spent_;       // within the window, oldest first
    uint64_t nextId_ = 1;
    bool activeEver_ = false;
    uint64_t activeMs_ = 0;
    bool heardEver_ = false;
    uint64_t heardMs_ = 0;
    bool addressedEver_ = false;
    uint64_t addressedMs_ = 0;
    bool unpromptedEver_ = false;
    uint64_t unpromptedMs_ = 0;
    std::vector<Change> changes_;
};

} // namespace ragtime::plugin

#endif
