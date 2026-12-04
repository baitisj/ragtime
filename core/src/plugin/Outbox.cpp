#include "ragtime/plugin/Outbox.h"

#include <algorithm>
#include <cmath>

#include "ragtime/link/Data2GLink.h"
#include "ragtime/plugin/Room.h"
#include "ragtime/protocol/Fields.h"

namespace ragtime::plugin
{

const char* pathName(Path path)
{
    return path == Path::Session ? "session" : "broadcast";
}

const char* stateName(SendState state)
{
    switch (state)
    {
    case SendState::Accepted: return "accepted";
    case SendState::Queued: return "queued";
    case SendState::Transmitted: return "transmitted";
    case SendState::Sealed: return "sealed";
    case SendState::Delivered: return "delivered";
    case SendState::Rejected: return "rejected";
    }
    return "";
}

const char* whyName(QueuedWhy why)
{
    switch (why)
    {
    case QueuedWhy::Channel: return "channel";
    case QueuedWhy::Budget: return "budget";
    case QueuedWhy::Throttle: return "throttle";
    case QueuedWhy::Session: return "session";
    case QueuedWhy::Held: return "held";
    }
    return "";
}

const char* holdName(Hold hold)
{
    switch (hold)
    {
    case Hold::None: return "";
    case Hold::Paused: return "paused";
    case Hold::ReceiveOnly: return "receive_only";
    case Hold::SwrTrip: return "swr_trip";
    case Hold::Away: return "away";
    case Hold::Automatic: return "automatic";
    case Hold::TurnedOff: return "turned_off";
    case Hold::HostDown: return "host_down";
    }
    return "";
}

const char* reasonName(Reason reason)
{
    switch (reason)
    {
    case Reason::None: return "";
    case Reason::TooBig: return "too_big";
    case Reason::BadTo: return "bad_to";
    case Reason::BadNotice: return "bad_notice";
    case Reason::BadApp: return "bad_app";
    case Reason::Budget: return "budget";
    case Reason::QueueFull: return "queue_full";
    case Reason::HostDown: return "host_down";
    case Reason::NoSession: return "no_session";
    case Reason::SessionEnded: return "session_ended";
    case Reason::Held: return "held";
    case Reason::NotSent: return "not_sent";
    case Reason::Stopped: return "stopped";
    case Reason::NoSeals: return "no_seals";
    case Reason::NoHands: return "no_hands";
    case Reason::HandsUnavailable: return "hands_unavailable";
    case Reason::BadHands: return "bad_hands";
    }
    return "";
}

const char* retryName(Retry retry)
{
    switch (retry)
    {
    case Retry::No: return "no";
    case Retry::After: return "after";
    case Retry::WhenReady: return "when_ready";
    }
    return "";
}

Retry retryFor(Reason reason)
{
    switch (reason)
    {
    case Reason::Budget:
    case Reason::QueueFull: return Retry::After;
    case Reason::HostDown:
    case Reason::NoSession:
    case Reason::SessionEnded:
    case Reason::Held:
    case Reason::HandsUnavailable:
    case Reason::NotSent: return Retry::WhenReady;
    default: return Retry::No;
    }
}

namespace
{

// A record's bytes beyond the plugin's own: the type, the length, the
// header with a long callsign, app and flags, and a to. Enough for the
// budget's sums, which only need to be about right.
constexpr size_t RECORD_OVERHEAD = 1 + 2 + 8 + 3 + 4 + 2 + 1 + 8;

bool validNotice(const std::string& notice)
{
    if (notice.size() > MAX_NOTICE) return false;
    for (char c : notice)
    {
        unsigned char u = (unsigned char)c;
        if (u < 0x20 || u == 0x7F) return false;
    }
    return true;
}

bool validCall(const std::string& call)
{
    std::vector<uint8_t> packed;
    return !call.empty() && call.size() <= 10 && protocol::putCallsign(packed, call);
}

} // namespace

double handsWindowSeconds(const HandsAsk& ask)
{
    return ask.delayS + link::HAND_SECONDS + 2.0 * link::HAND_SEARCH_S;
}

Outbox::Outbox(Limits limits) : limits_(limits), roomBroadcast_(MIN_BROADCAST_ROOM), roomSession_(SESSION_ROOM)
{
}

void Outbox::operatorActive(uint64_t nowMs)
{
    activeEver_ = true;
    activeMs_ = nowMs;
}

void Outbox::heardForMe(uint64_t nowMs, bool addressed)
{
    heardEver_ = true;
    heardMs_ = nowMs;
    if (addressed)
    {
        addressedEver_ = true;
        addressedMs_ = nowMs;
    }
}

bool Outbox::operatorPresent(uint64_t nowMs) const
{
    return activeEver_ && nowMs - activeMs_ < limits_.presentMs;
}

double Outbox::costOf(const Send& send) const
{
    size_t bytes = roomTaken(send.data.size(), send.notice, send.hands.has_value()) + RECORD_OVERHEAD;
    // A Hand window holds the channel as long as its burst does.
    double window = send.hands ? handsWindowSeconds(*send.hands) : 0.0;
    if (airtime_) return std::max(0.0, airtime_(bytes)) + window;
    return (double)bytes + window;
}

double Outbox::bytesPerSecond() const
{
    if (!airtime_) return 0.0;
    double s = airtime_(1000);
    return s > 0.0 ? 1000.0 / s : 0.0;
}

void Outbox::prune(uint64_t nowMs)
{
    while (!spent_.empty() && nowMs - spent_.front().ms >= limits_.windowMs) spent_.pop_front();
}

double Outbox::secondsLeft(uint64_t nowMs) const
{
    return unrestricted_ ? limits_.seconds : budgetLeft(nowMs);
}

double Outbox::budgetLeft(uint64_t nowMs) const
{
    return std::max(0.0, limits_.seconds - secondsUsed(nowMs));
}

double Outbox::secondsUsed(uint64_t nowMs) const
{
    double used = 0.0;
    for (const auto& s : spent_)
    {
        if (nowMs - s.ms < limits_.windowMs) used += s.seconds;
    }
    return used;
}

size_t Outbox::spends(uint64_t nowMs) const
{
    size_t n = 0;
    for (const auto& s : spent_)
    {
        if (nowMs - s.ms < limits_.windowMs) n++;
    }
    return n;
}

uint64_t Outbox::nextRefillMs(uint64_t nowMs) const
{
    for (const auto& s : spent_)
    {
        if (nowMs - s.ms < limits_.windowMs) return s.ms + limits_.windowMs - nowMs;
    }
    return 0;
}

uint64_t Outbox::fullRefillMs(uint64_t nowMs) const
{
    if (spent_.empty() || nowMs - spent_.back().ms >= limits_.windowMs) return 0;
    return spent_.back().ms + limits_.windowMs - nowMs;
}

uint64_t Outbox::promptedLeftMs(uint64_t nowMs) const
{
    uint64_t left = 0;
    if (activeEver_ && nowMs - activeMs_ < limits_.promptedMs) left = activeMs_ + limits_.promptedMs - nowMs;
    if (addressedEver_ && nowMs - addressedMs_ < limits_.promptedMs && operatorPresent(nowMs))
        left = std::max(left, addressedMs_ + limits_.promptedMs - nowMs);
    return left;
}

uint64_t Outbox::waitFor(double need, uint64_t nowMs) const
{
    double left = budgetLeft(nowMs);
    if (left >= need) return 0;
    // Spending falls out of the window oldest first.
    for (const auto& s : spent_)
    {
        if (nowMs - s.ms >= limits_.windowMs) continue;
        left += s.seconds;
        if (left >= need) return s.ms + limits_.windowMs - nowMs;
    }
    return limits_.windowMs;
}

size_t Outbox::waiting() const
{
    size_t n = 0;
    for (const Entry& e : entries_)
    {
        if (e.state == SendState::Queued) n++;
    }
    return n;
}

Outbox::Entry* Outbox::find(uint64_t id)
{
    for (Entry& e : entries_)
    {
        if (e.id == id) return &e;
    }
    return nullptr;
}

void Outbox::queue(Entry& e, QueuedWhy why, Hold held, double afterS, uint64_t nowMs)
{
    bool same = e.reported && e.why == why && e.held == held;
    if (why == QueuedWhy::Held)
    {
        if (e.why != QueuedWhy::Held || e.held != held || e.heldSinceMs == 0) e.heldSinceMs = nowMs == 0 ? 1 : nowMs;
    }
    else
    {
        e.heldSinceMs = 0;
    }
    e.state = SendState::Queued;
    e.why = why;
    e.held = held;
    // A budget or throttle wait is told again only when the time it ends
    // moves by a second or more, not as the clock counts it down.
    uint64_t dueMs = nowMs + (uint64_t)std::max(0.0, afterS * 1000.0);
    uint64_t moved = dueMs > e.budgetDueMs ? dueMs - e.budgetDueMs : e.budgetDueMs - dueMs;
    bool timed = why == QueuedWhy::Budget || why == QueuedWhy::Throttle;
    if (same && (!timed || moved < 1000)) return;
    e.afterS = afterS;
    e.budgetDueMs = dueMs;
    e.reported = true;
    Change c;
    c.id = e.id;
    c.state = SendState::Queued;
    c.why = why;
    c.held = held;
    c.afterS = afterS;
    changes_.push_back(c);
}

void Outbox::reject(Entry& e, Reason reason, double afterS)
{
    e.state = SendState::Rejected;
    Change c;
    c.id = e.id;
    c.state = SendState::Rejected;
    c.reason = reason;
    c.retry = retryFor(reason);
    c.afterS = c.retry == Retry::After ? afterS : 0.0;
    changes_.push_back(c);
}

Submitted Outbox::submit(Send send, const Conditions& now, uint64_t nowMs)
{
    Submitted out;
    out.id = nextId_++;
    auto refuse = [&](Reason reason, double afterS = 0.0) {
        out.state = SendState::Rejected;
        out.reason = reason;
        out.retry = retryFor(reason);
        out.afterS = out.retry == Retry::After ? afterS : 0.0;
        return out;
    };
    size_t room = send.path == Path::Session ? roomSession_ : roomBroadcast_;
    if (!validNotice(send.notice)) return refuse(Reason::BadNotice);
    if (roomTaken(send.data.size(), send.notice, send.hands.has_value()) > room) return refuse(Reason::TooBig);
    if (send.data.empty() && send.notice.empty()) return refuse(Reason::TooBig);
    if (!send.to.empty() && !validCall(send.to)) return refuse(Reason::BadTo);
    if (now.callsign.empty() || !now.hostUp) return refuse(Reason::HostDown);
    if (send.path == Path::Session)
    {
        if (!now.sessionUp) return refuse(Reason::NoSession);
        if (!send.to.empty() && send.to != now.partner) return refuse(Reason::BadTo);
    }
    // A ragchew's stream is reliable already: no seal there.
    if (send.path == Path::Session) send.sealed = false;
    if (send.hands)
    {
        // A window is for one burst on D2G: never in a ragchew, never
        // sealed (a repair would come long after), never riding.
        const HandsAsk& h = *send.hands;
        if (send.path == Path::Session || send.sealed) return refuse(Reason::BadHands);
        if (!(h.delayS >= HANDS_DELAY_MIN_S && h.delayS <= HANDS_DELAY_MAX_S)) return refuse(Reason::BadHands);
        if (h.channels != 0 && h.channels != 8 && h.channels != 20 && h.channels != 40)
            return refuse(Reason::BadHands);
        if (!hands_) return refuse(Reason::NoHands);
        if (!now.handsHere) return refuse(Reason::HandsUnavailable);
        send.rideS = 0;
    }
    if (send.sealed && !seals_) return refuse(Reason::NoSeals);
    if (send.path == Path::Session || send.sealed) send.rideS = 0;
    send.rideS = std::min(send.rideS, MAX_RIDE_S);
    if (waiting() >= limits_.maxWaiting) return refuse(Reason::QueueFull, 5.0);

    Entry e;
    e.id = out.id;
    e.send = std::move(send);
    e.state = SendState::Queued;
    e.rideUntilMs = e.send.rideS > 0 ? nowMs + (uint64_t)e.send.rideS * 1000 : 0;
    e.prompted = activeEver_ && nowMs - activeMs_ < limits_.promptedMs;
    e.answer = heardEver_ && nowMs - heardMs_ < limits_.answerMs;
    // A reply to a message sent to us by name, as a game's to the far
    // end's move (Jeff, 2026-11-30: games need their moves at once): the
    // far end asked for it, and someone is at this end. It pays its
    // airtime as any send does; with the operator away, answers keep the
    // gap, so two plugins left alone can't chatter.
    if (addressedEver_ && nowMs - addressedMs_ < limits_.promptedMs && operatorPresent(nowMs)) e.prompted = true;
    entries_.push_back(std::move(e));
    out.state = SendState::Accepted;
    return out;
}

std::vector<Release> Outbox::release(const Conditions& now, uint64_t nowMs, bool riding, bool handsFree)
{
    prune(nowMs);
    std::vector<Release> out;
    bool present = operatorPresent(nowMs);
    bool unpromptedOk = !unpromptedEver_ || nowMs - unpromptedMs_ >= limits_.unpromptedGapMs;
    bool unpromptedGone = false;
    // An older message that waits holds the newer on its path behind it,
    // waiting for the same.
    struct Block
    {
        bool on = false;
        QueuedWhy why = QueuedWhy::Channel;
        Hold held = Hold::None;
        double afterS = 0.0;
    };
    Block broadcastBlock, sessionBlock;

    for (Entry& e : entries_)
    {
        if (e.state != SendState::Queued || e.withHost) continue;
        bool session = e.send.path == Path::Session;
        // Waiting to ride along: it holds nothing up behind it, and goes
        // only in a burst going anyway, until its time is up.
        bool rider = !session && e.rideUntilMs > nowMs;
        if (rider && !riding)
        {
            queue(e, QueuedWhy::Channel, Hold::None, 0.0, nowMs);
            continue;
        }
        Block& block = session ? sessionBlock : broadcastBlock;
        auto blockWith = [&](QueuedWhy why, Hold held, double afterS) {
            queue(e, why, held, afterS, nowMs);
            block = Block{true, why, held, afterS};
        };

        Hold hold = Hold::None;
        if (!now.hostUp || now.callsign.empty()) hold = Hold::HostDown;
        else if (now.held != Hold::None) hold = now.held;
        else if (!present && !e.prompted && !e.answer) hold = Hold::Away;
        if (hold == Hold::Away)
        {
            // Its own hold: an answer behind it may still go.
            queue(e, QueuedWhy::Held, hold, 0.0, nowMs);
            continue;
        }
        if (hold != Hold::None)
        {
            blockWith(QueuedWhy::Held, hold, 0.0);
            continue;
        }
        if (block.on)
        {
            queue(e, block.why, block.held, block.afterS, nowMs);
            continue;
        }
        if (e.send.hands)
        {
            // Its own burst, once the station's one window is free: a
            // roll call's, a seal's or another plugin's may be open.
            if (riding)
            {
                queue(e, QueuedWhy::Channel, Hold::None, 0.0, nowMs);
                continue;
            }
            if (!handsFree || !now.handsHere)
            {
                blockWith(QueuedWhy::Channel, Hold::None, 0.0);
                continue;
            }
        }
        if (session)
        {
            if (now.sessionBusy)
            {
                blockWith(QueuedWhy::Session, Hold::None, 0.0);
                continue;
            }
        }
        else
        {
            double cost = costOf(e.send);
            // A message dearer than the whole budget goes once the window is empty.
            double need = std::min(cost, limits_.seconds);
            // Unrestricted (the operator's choice), it waits for neither.
            uint64_t budgetMs = unrestricted_ ? 0 : waitFor(need, nowMs);
            uint64_t gapMs = 0;
            if (!unrestricted_ && !e.prompted && !rider && !unpromptedOk && !unpromptedGone)
                gapMs = unpromptedMs_ + limits_.unpromptedGapMs - nowMs;
            // Told by whichever ends last, the one that holds it.
            uint64_t waitMs = std::max(budgetMs, gapMs);
            if (waitMs > 0)
            {
                QueuedWhy why = budgetMs >= gapMs ? QueuedWhy::Budget : QueuedWhy::Throttle;
                blockWith(why, Hold::None, std::ceil((double)waitMs / 1000.0));
                continue;
            }
            e.cost = cost;
            spent_.push_back(Spent{nowMs, cost, e.id});
            if (!e.prompted && !rider && !unpromptedGone)
            {
                unpromptedGone = true;
                unpromptedEver_ = true;
                unpromptedMs_ = nowMs;
            }
        }
        e.withHost = true;
        if (e.send.hands) handsFree = false;
        queue(e, QueuedWhy::Channel, Hold::None, 0.0, nowMs);
        Release r;
        r.id = e.id;
        r.send = e.send;
        out.push_back(std::move(r));
    }
    dropSettled();
    return out;
}

void Outbox::transmitted(uint64_t id, uint32_t timeS, uint32_t madeS)
{
    Entry* e = find(id);
    if (e == nullptr || e->state != SendState::Queued) return;
    e->state = SendState::Transmitted;
    Change c;
    c.id = id;
    c.state = SendState::Transmitted;
    c.time = timeS;
    c.made = madeS;
    changes_.push_back(c);
    dropSettled();
}

void Outbox::sealed(uint64_t id)
{
    // Settled already (transmitted): nothing is kept of it but its number.
    Change c;
    c.id = id;
    c.state = SendState::Sealed;
    changes_.push_back(c);
}

void Outbox::delivered(uint64_t id)
{
    Entry* e = find(id);
    if (e == nullptr || e->send.path != Path::Session) return;
    if (e->state != SendState::Transmitted && e->state != SendState::Queued) return;
    e->state = SendState::Delivered;
    Change c;
    c.id = id;
    c.state = SendState::Delivered;
    changes_.push_back(c);
    dropSettled();
}

void Outbox::failed(uint64_t id, Reason reason, uint64_t nowMs)
{
    Entry* e = find(id);
    if (e == nullptr || e->state != SendState::Queued) return;
    if (e->cost > 0.0)
    {
        // Give back what it was charged.
        (void)nowMs;
        spent_.erase(std::remove_if(spent_.begin(), spent_.end(), [id](const Spent& s) { return s.id == id; }),
                     spent_.end());
        e->cost = 0.0;
    }
    reject(*e, reason);
    dropSettled();
}

std::vector<uint64_t> Outbox::sessionEnded()
{
    std::vector<uint64_t> undelivered;
    for (Entry& e : entries_)
    {
        if (e.send.path != Path::Session) continue;
        if (e.state == SendState::Queued) reject(e, Reason::SessionEnded);
        else if (e.state == SendState::Transmitted)
        {
            undelivered.push_back(e.id);
            e.state = SendState::Rejected;  // settled, with no change of its own: the session event says so
        }
    }
    dropSettled();
    return undelivered;
}

void Outbox::tick(uint64_t nowMs)
{
    for (Entry& e : entries_)
    {
        if (e.state == SendState::Queued && !e.withHost && e.why == QueuedWhy::Held && e.heldSinceMs != 0 &&
            nowMs - e.heldSinceMs >= limits_.heldMaxMs)
            reject(e, Reason::Held);
    }
    dropSettled();
}

void Outbox::stop()
{
    for (Entry& e : entries_)
    {
        if (e.state == SendState::Queued) reject(e, Reason::Stopped);
    }
    dropSettled();
}

void Outbox::dropSettled()
{
    // Transmitted broadcasts, delivered or rejected messages are done; a
    // transmitted session message waits for its delivery.
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
                                  [](const Entry& e) {
                                      if (e.state == SendState::Rejected || e.state == SendState::Delivered)
                                          return true;
                                      return e.state == SendState::Transmitted && e.send.path == Path::Broadcast;
                                  }),
                   entries_.end());
}

std::vector<Change> Outbox::takeChanges()
{
    std::vector<Change> out;
    out.swap(changes_);
    return out;
}

} // namespace ragtime::plugin
