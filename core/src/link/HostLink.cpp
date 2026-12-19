#include "ragtime/link/HostLink.h"
#include "ragtime/Translate.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <utility>

namespace ragtime
{
namespace link
{

namespace
{

constexpr size_t FINISHED_KEPT = 256;

const char* const OK = "OK";
const char* const BCAST_PORT = "BCAST PORT";
const char* const MODES = "MODES";
const char* const SN = "SN";
const char* const DATA2G = "DATA2G";
const char* const IONHF = "IONHF";
const char* const CLEAN = "CLEANTXBUFFER";
const char* const TXPOWER = "TXPOWER";
const char* const TIMEOUT = "TIMEOUT";
const char* const HAND_LISTEN = "HAND LISTEN";
const char* const HAND_REARM = "HAND REARM";    // HAND LISTEN again, for a window that gave up
const char* const HAND_PROBE = "HAND PROBE";    // HAND CANCEL as the link comes up: does this host do Hands?
const char* const HAND_CALL = "HAND CALL";
const char* const VERSION_ASK = "VERSION";

// A number with one decimal, the way the host writes them, whatever the
// locale.
std::string tenths(double value)
{
    long long t = std::llround(std::max(-1e12, std::min(value, 1e12)) * 10.0);
    std::string out = t < 0 ? "-" : "";
    t = std::llabs(t);
    return out + std::to_string(t / 10) + "." + std::to_string(t % 10);
}

} // namespace

HostLink::HostLink(Settings settings) : settings_(std::move(settings))
{
}

//-------------------------------------------------------------------------
// The ports
//-------------------------------------------------------------------------

void HostLink::sendLine(const std::string& line, const std::string& answer, uint64_t nowMs)
{
    if (!commandUp_) return;
    commandOut_ += line + "\r";
    if (awaiting_.empty()) awaitingSinceMs_ = nowMs;
    awaiting_.push_back({line, answer});
}

void HostLink::commandUp(uint64_t nowMs)
{
    commandDown(nowMs);
    commandUp_ = true;
    lastMs_ = nowMs;
    std::string call = commandCallsign(settings_.callsign);
    sendLine("MYCALL " + call, OK, nowMs);
    sendLine("CHAT ON", OK, nowMs);
    // Ion HF's DATA2G ON. The rest of the opening waits for its answer, so
    // that a host that answers WRONG is sent DATA2G ON where it always
    // was, and has answered it before the group opens.
    sendLine("IONHF ON", IONHF, nowMs);
    openingHeld_ = true;
}

void HostLink::openTheRest(uint64_t nowMs)
{
    if (!openingHeld_ || !commandUp_) return;
    openingHeld_ = false;
    std::string call = commandCallsign(settings_.callsign);
    sendLine(settings_.acceptSessions ? "LISTEN ON" : "LISTEN OFF", OK, nowMs);
    sendLine(settings_.narrow ? "BW500" : "BW2300", OK, nowMs);
    sendLine(std::string("BCAST OPEN ") + GROUP + " FROM " + call, BCAST_PORT, nowMs);
    sendLine("MODES", MODES, nowMs);
    // KISS P and REFS ON wait for the group (groupOpened): another
    // program on these ports may not read them as data2g-host does.
}

void HostLink::groupOpened(int port)
{
    // Only data2g-host gives a BCAST PORT, so only it is sent KISS
    // commands. A KISS modem that isn't Data2G may take KISS command 0x02
    // for data, as Mercury does (VARA's raw data), and key the radio
    // with it.
    if (groupPort_ < 0)
    {
        std::vector<uint8_t> persist = kissEncodeCommand(0, KISS_PERSIST, KISS_P);
        kissOut_.insert(kissOut_.end(), persist.begin(), persist.end());
        // Each heard burst's Hand reference ahead of its frames (Data2G PR
        // #146); a host from before it reads no command it knows.
        std::vector<uint8_t> refs = kissEncodeRefs(true);
        kissOut_.insert(kissOut_.end(), refs.begin(), refs.end());
        // ... and the mode it came in (Data2G PR #455); a host from
        // before it logs the command and sends no RXMODE frames.
        std::vector<uint8_t> rxmode = kissEncodeRxMode(true);
        kissOut_.insert(kissOut_.end(), rxmode.begin(), rxmode.end());
        // ... and who sent it (Data2G PR #512), the same way.
        std::vector<uint8_t> rxfrom = kissEncodeRxFrom(true);
        kissOut_.insert(kissOut_.end(), rxfrom.begin(), rxfrom.end());
    }
    groupPort_ = port;
    Event e;
    e.type = Event::Type::GroupOpen;
    e.number = port;
    emit(e);
}

void HostLink::becomePlain(uint64_t nowMs)
{
    // A modem with no Data2G groups (Mercury, say) answers BCAST OPEN with
    // WRONG. Broadcasts go on its KISS port 0 instead, in its own mode.
    if (plain_ || groupPort_ >= 0) return;
    plain_ = true;
    plainIn_.reset();
    Event p;
    p.type = Event::Type::PlainKiss;
    emit(p);
    groupPort_ = 0;
    Event e;
    e.type = Event::Type::GroupOpen;
    e.number = 0;
    emit(e);
    setPlainKiss(settings_.plainFrameBytes, settings_.plainFrameSeconds);
    pump(nowMs);
}

void HostLink::setPlainKiss(int frameBytes, double frameSeconds)
{
    settings_.plainFrameBytes = frameBytes;
    settings_.plainFrameSeconds = frameSeconds;
    if (!plain_) return;
    ModeInfo mode = plainMode(frameBytes, frameSeconds);
    bool same = modes_.size() == 1 && modes_[0].bytesPerCodeword == mode.bytesPerCodeword
                && modes_[0].secondsAtMax == mode.secondsAtMax;
    modes_ = {mode};
    groupMode_ = mode.name;
    if (same) return;
    Event e;
    e.type = Event::Type::ModesChanged;
    emit(e);
}

void HostLink::plainHeard(const KissFrame& frame, uint64_t nowMs)
{
    if (frame.command != KISS_DATA || frame.port != 0) return;
    std::vector<std::vector<uint8_t>> whole;
    plainIn_.feed(frame.payload, nowMs, whole);
    for (std::vector<uint8_t>& f : whole)
    {
        if (f.empty()) continue;
        Event e;
        e.type = Event::Type::Heard;
        e.frame = std::move(f);
        emit(std::move(e));
    }
}

void HostLink::plainPtt(bool on, uint64_t nowMs)
{
    // Only a burst the modem has, and no session holding it: a ragchew's
    // own keyings aren't ours to count.
    Burst* burst = current();
    if (burst == nullptr || burst->state != BurstState::Sending) return;
    if (on) burst->keyed = true;
    else if (burst->keyed) plainSent(nowMs);
}

void HostLink::plainSent(uint64_t nowMs)
{
    Burst* burst = current();
    if (burst == nullptr) return;
    lastSentMs_ = std::max<uint64_t>(nowMs, 1);
    setBurst(*burst, BurstState::Sent);
    bursts_.pop_front();
}

uint64_t HostLink::notSentMs(const Burst& burst) const
{
    // A slow plain KISS modem may take longer than two minutes over a
    // long burst.
    return std::max<uint64_t>(NOT_SENT_MS, 2 * burst.airMs + 60000);
}

void HostLink::commandDown(uint64_t nowMs)
{
    (void)nowMs;
    bool wasUp = commandUp_;
    commandUp_ = false;
    commandOut_.clear();
    kissOut_.clear();
    lines_.reset();
    awaiting_.clear();
    openingHeld_ = false;
    modeAsked_ = false;
    listenAsked_ = false;
    callAsked_ = false;
    callsCancelled_ = 0;
    hostVersion_.clear();
    callsRefused_ = false;
    lastRef_.reset();
    window_.reset();
    kissRef_.reset();
    kissMode_.clear();
    handsSeen_ = false;
    handsMissing_ = false;
    modesComing_.clear();
    channelsComing_.clear();
    if (groupPort_ >= 0)
    {
        groupPort_ = -1;
        Event e;
        e.type = Event::Type::GroupClosed;
        emit(e);
    }
    plain_ = false;
    pttSeen_ = false;
    plainIn_.reset();
    groupMode_.clear();
    // The host may have been keyed: whatever keys with it (the TX lamp,
    // Ragtime keying the rig) hears that it no longer is.
    if (ptt_)
    {
        ptt_ = false;
        Event e;
        e.type = Event::Type::Ptt;
        e.on = false;
        emit(e);
    }
    busy_ = false;
    data2g_ = false;
    ionhf_ = false;
    bench_ = false;
    lastMode_.clear();
    lastDataMode_.clear();
    txPower_.reset();
    idleTimeout_.reset();
    hostIdleTimeout_.reset();

    // A burst the host had may or may not have gone: it isn't Sent.
    Burst* burst = current();
    if (burst != nullptr && burst->state != BurstState::Queued)
    {
        setBurst(*burst, BurstState::NotSent);
        bursts_.pop_front();
    }
    if (wasUp && session_ != SessionState::None) finishSession(SessionEnd::HostLost);
}

void HostLink::commandBytes(const char* bytes, size_t length, uint64_t nowMs)
{
    advance(nowMs);
    std::vector<std::string> lines;
    lines_.feed(bytes, length, lines);
    for (const std::string& line : lines) onLine(line, nowMs);
    pump(nowMs);
}

std::string HostLink::takeCommandOutput()
{
    std::string out;
    out.swap(commandOut_);
    return out;
}

void HostLink::kissBytes(const uint8_t* bytes, size_t length, uint64_t nowMs)
{
    advance(nowMs);
    std::vector<KissFrame> frames;
    kiss_.feed(bytes, length, frames);
    for (KissFrame& frame : frames)
    {
        if (plain_)
        {
            plainHeard(frame, nowMs);
            continue;
        }
        if (frame.command == KISS_ACKMODE)
        {
            if (frame.payload.size() < 2) continue;
            uint16_t tag = (uint16_t)((frame.payload[0] << 8) | frame.payload[1]);
            Burst* burst = current();
            if (burst == nullptr || burst->state == BurstState::Queued) continue;
            auto it = std::find(burst->tags.begin(), burst->tags.end(), tag);
            if (it == burst->tags.end()) continue;
            burst->tags.erase(it);
            if (burst->tags.empty())
            {
                lastSentMs_ = std::max<uint64_t>(nowMs, 1);
                if (window_ && window_->burst == burst->id && !window_->open)
                {
                    // Its window opens now (if the host still has it armed).
                    window_->open = true;
                    window_->openMs = nowMs;
                }
                setBurst(*burst, BurstState::Sent);
                bursts_.pop_front();
            }
        }
        else if (frame.command == KISS_SETHARDWARE)
        {
            // A REF frame: the frames after it, up to the next, are its burst's.
            // Its RXMODE and RXFROM frames, from a host since Data2G PRs
            // #455 and #512, come after it, so a REF clears both: a burst
            // with nothing for us (ARQ, CQ) has a REF and neither.
            if (!frame.payload.empty() && frame.payload[0] == KISS_REF)
            {
                kissMode_.clear();
                kissFrom_.reset();
                kissRef_ = parseHandRef(std::string(frame.payload.begin() + 1, frame.payload.end()));
                if (kissRef_)
                {
                    handsSeen_ = true;
                    handsMissing_ = false;
                }
            }
            // An RXMODE frame: the frames after it, up to the next, came in this mode.
            else if (!frame.payload.empty() && frame.payload[0] == KISS_RXMODE)
            {
                kissMode_ = parseRxMode(std::string(frame.payload.begin() + 1, frame.payload.end()));
            }
            // An RXFROM frame: the frames after it, up to the next, are this station's.
            else if (!frame.payload.empty() && frame.payload[0] == KISS_RXFROM)
            {
                kissFrom_ = parseRxFrom(std::string(frame.payload.begin() + 1, frame.payload.end()));
            }
        }
        else if (frame.port == groupPort_ && !frame.payload.empty())
        {
            Event e;
            e.type = Event::Type::Heard;
            e.frame = std::move(frame.payload);
            e.handRef = kissRef_;
            e.rxMode = kissMode_;
            e.rxFrom = kissFrom_;
            emit(std::move(e));
        }
    }
    pump(nowMs);
}

std::vector<uint8_t> HostLink::takeKissOutput()
{
    std::vector<uint8_t> out;
    out.swap(kissOut_);
    return out;
}

std::vector<HostLink::Event> HostLink::takeEvents()
{
    std::vector<Event> out;
    out.swap(events_);
    return out;
}

// Counts the time a burst has been with the host while no session was up.
void HostLink::advance(uint64_t nowMs)
{
    uint64_t elapsed = nowMs > lastMs_ ? nowMs - lastMs_ : 0;
    lastMs_ = std::max(lastMs_, nowMs);
    Burst* burst = current();
    bool withHost = burst != nullptr && (burst->state == BurstState::Sending || burst->state == BurstState::Held);
    // A session holds the group; only time without one counts.
    if (withHost && session_ == SessionState::None) burst->unsentMs += elapsed;
}

void HostLink::tick(uint64_t nowMs)
{
    advance(nowMs);

    // A host that never answers a command isn't waited on for ever. (A
    // clock behind the one the wait started on is no wait at all.)
    if (!awaiting_.empty() && nowMs >= awaitingSinceMs_ && nowMs - awaitingSinceMs_ >= ANSWER_MS)
    {
        awaiting_.clear();
        if (modeAsked_) answered(true, nowMs);
        if (listenAsked_) listenAnswered(false);
        if (callAsked_) callAnswered(false, HAND_CALL, nowMs);
        // The opening goes on without IONHF ON's answer.
        openTheRest(nowMs);
    }

    // Leave now always leaves, whatever the host makes of the ABORT.
    if (session_ == SessionState::Leaving && abortMs_ != 0 && nowMs >= abortMs_ + ABORT_WAIT_MS)
        finishSession(SessionEnd::Left);

    askSn(nowMs);

    Burst* burst = current();
    bool withHost = burst != nullptr && (burst->state == BurstState::Sending || burst->state == BurstState::Held);
    // A plain KISS modem that never says PTT: Sent once its airtime has
    // passed with no session holding it.
    if (withHost && plain_ && !pttSeen_ && burst->state == BurstState::Sending && burst->unsentMs >= burst->airMs)
    {
        plainSent(nowMs);
        burst = nullptr;
        withHost = false;
    }
    if (withHost && burst->unsentMs >= notSentMs(*burst))
    {
        setBurst(*burst, BurstState::NotSent);
        bursts_.pop_front();
    }
    // A window whose HAND END never came (the host restarted under us)
    // doesn't keep the next one waiting for ever.
    if (window_ && window_->open && nowMs >= window_->openMs + WINDOW_STALE_MS) window_.reset();
    pump(nowMs);
}

//-------------------------------------------------------------------------
// The host's lines
//-------------------------------------------------------------------------

void HostLink::answered(bool ok, uint64_t nowMs)
{
    if (!modeAsked_) return;
    modeAsked_ = false;
    Burst* burst = current();
    if (burst == nullptr) return;
    if (ok)
    {
        groupMode_ = burst->mode;
        // A burst with a window asks for it next.
        if (burst->listen) pump(nowMs);
        else writeBurst(*burst);
    }
    else
    {
        // The host won't send in that mode.
        setBurst(*burst, BurstState::NotSent);
        bursts_.pop_front();
    }
}

void HostLink::extensionsTaken(uint64_t nowMs)
{
    data2g_ = true;
    // Its own idle timeout first, then ours, if any.
    sendLine(TIMEOUT, TIMEOUT, nowMs);
    sendIdleTimeout(nowMs);
    sendLine(TXPOWER, TXPOWER, nowMs);
    // Does it do Hands (Data2G PR #146)? HAND CANCEL is always OK at a
    // host that does, and a host from before answers WRONG, so a roll call
    // needn't wait for a burst heard (issue #263). We have no Hand or
    // window yet.
    sendLine("HAND CANCEL", HAND_PROBE, nowMs);
    // Which Data2G: Hand calls and WIDE Hands came in 1.0.0-beta4, and a
    // host from before them hears neither.
    sendLine("VERSION", VERSION_ASK, nowMs);
}

void HostLink::onLine(const std::string& line, uint64_t nowMs)
{
    CommandEvent c = parseCommandLine(line);
    using Type = CommandEvent::Type;

    // Answers to what we sent, in order.
    auto popAwaiting = [&]() {
        if (awaiting_.empty()) return Awaiting();
        Awaiting a = awaiting_.front();
        awaiting_.pop_front();
        awaitingSinceMs_ = nowMs;
        return a;
    };

    switch (c.type)
    {
        case Type::Ok:
        case Type::Wrong:
        {
            bool ok = c.type == Type::Ok;
            Awaiting a = popAwaiting();
            // No SNR yet, or a host from before Data2G PR #98: nothing refused.
            if (a.answer == SN) break;
            if (a.answer == IONHF)
            {
                ionhf_ = ok;
                if (!ok) sendLine("DATA2G ON", DATA2G, nowMs);
                openTheRest(nowMs);
                // TIMEOUT, TXPOWER and HAND CANCEL after MODES, as after
                // DATA2G ON.
                if (ok) extensionsTaken(nowMs);
                break;
            }
            // A host from before Data2G PR #118: no cuts, nothing refused.
            if (a.answer == DATA2G)
            {
                data2g_ = ok;
                if (ok) extensionsTaken(nowMs);
                break;
            }
            if (a.answer == HAND_PROBE)
            {
                if (ok) handsSeen_ = true;
                else handsMissing_ = !handsSeen_;
                break;
            }
            // A host from before Data2G PR #122: no reading, nothing refused.
            if (a.answer == TXPOWER || a.answer == TIMEOUT) break;
            // A host that won't say which it is.
            if (a.answer == VERSION_ASK) break;
            if (a.answer == HAND_CALL)
            {
                callAnswered(ok, a.command, nowMs);
                break;
            }
            if (a.answer == HAND_LISTEN)
            {
                if (!ok)
                {
                    Event e;
                    e.type = Event::Type::Refused;
                    e.text = a.command;
                    emit(e);
                }
                if (listenAsked_) listenAnswered(ok);
                break;
            }
            if (a.answer == HAND_REARM)
            {
                if (!window_ || !window_->rearmAsked) break;
                window_->rearmAsked = false;
                if (!ok)
                {
                    uint64_t id = window_->burst;
                    window_.reset();
                    handLost(id);
                }
                break;
            }
            if (a.answer == CLEAN)
            {
                data2g_ = data2g_ && ok;
                Event e;
                e.type = Event::Type::Clean;
                e.clean.result = CommandEvent::Clean::Result::Failed;
                emit(e);
                break;
            }
            if (a.answer == MODES && ok && plain_)
            {
                // A plain KISS modem's own answer, if any, isn't Data2G's.
                modesComing_.clear();
                channelsComing_.clear();
            }
            else if (a.answer == MODES && ok)
            {
                modes_ = modesComing_;
                modesComing_.clear();
                channelsComing_.clear();
                Event e;
                e.type = Event::Type::ModesChanged;
                emit(e);
            }
            if (!ok)
            {
                Event e;
                e.type = Event::Type::Refused;
                e.text = a.command;
                emit(e);
                if (a.answer == BCAST_PORT)
                {
                    becomePlain(nowMs);
                    break;
                }
                // A call the host won't make.
                if (a.command.compare(0, 8, "CONNECT ") == 0 && session_ == SessionState::Calling)
                {
                    finishSession(SessionEnd::Refused);
                    break;
                }
            }
            if (a.command.compare(0, 10, "BCAST MODE") == 0) answered(ok, nowMs);
            break;
        }
        case Type::BcastPort:
        {
            if (!awaiting_.empty() && awaiting_.front().answer == BCAST_PORT) popAwaiting();
            groupOpened(c.number);
            break;
        }
        case Type::ModeLine:
            if (!awaiting_.empty() && awaiting_.front().answer == MODES) modesComing_.push_back(c.modeInfo);
            break;
        case Type::Channels:
            if (!awaiting_.empty() && awaiting_.front().answer == MODES) channelsComing_ = c.words;
            break;
        case Type::ModeThreshold:
            if (awaiting_.empty() || awaiting_.front().answer != MODES || c.dBs.size() != channelsComing_.size())
                break;
            for (ModeInfo& m : modesComing_)
            {
                if (m.name != c.text) continue;
                for (size_t i = 0; i < c.dBs.size(); i++) m.thresholds[channelsComing_[i]] = c.dBs[i];
            }
            break;
        case Type::Ptt:
        case Type::Busy:
        {
            bool& flag = c.type == Type::Ptt ? ptt_ : busy_;
            if (c.type == Type::Ptt)
            {
                pttSeen_ = true;
                if (plain_) plainPtt(c.on, nowMs);
            }
            if (flag == c.on) break;
            flag = c.on;
            if (c.type == Type::Ptt && !c.on) lastPttOffMs_ = std::max<uint64_t>(nowMs, 1);
            Event e;
            e.type = c.type == Type::Ptt ? Event::Type::Ptt : Event::Type::Busy;
            e.on = c.on;
            emit(e);
            break;
        }
        case Type::Mode:
        {
            lastMode_ = c.text;
            if (!isAckMode(c.text)) lastDataMode_ = c.text;
            Event e;
            e.type = Event::Type::ModeUsed;
            e.text = c.text;
            emit(e);
            break;
        }
        case Type::BcastHeard:
        {
            if (c.number != groupPort_ || c.text.empty()) break;
            Event e;
            e.type = Event::Type::HeardFrom;
            e.text = c.text;
            e.snr = c.snr;
            emit(e);
            break;
        }
        case Type::BcastNewer:
        {
            if (c.number != groupPort_) break;
            Event e;
            e.type = Event::Type::Newer;
            e.text = c.text;
            e.snr = c.snr;
            e.count = c.count;
            emit(e);
            break;
        }
        case Type::BcastMissed:
        {
            // Any open port's, maybe another group's: only a hint.
            if (groupPort_ < 0) break;
            Event e;
            e.type = Event::Type::Missed;
            e.text = c.text;
            e.count = c.count;
            e.snr = c.snr;
            emit(e);
            break;
        }
        case Type::Sn:
        {
            if (!awaiting_.empty() && awaiting_.front().answer == SN) popAwaiting();
            // The same figure again is the same burst, asked twice.
            if (session_ == SessionState::None || session_ == SessionState::Calling || c.snr == sessionSnr_) break;
            sessionSnr_ = c.snr;
            Event e;
            e.type = Event::Type::SessionSnr;
            e.peer = peer_;
            e.snr = c.snr;
            emit(e);
            break;
        }
        case Type::BcastLost:
        {
            if (c.number != groupPort_) break;
            Event e;
            e.type = Event::Type::GroupLost;
            e.count = c.count;
            emit(e);
            break;
        }
        case Type::BcastDropped:
        {
            Burst* burst = current();
            if (c.number != groupPort_ || burst == nullptr || burst->state == BurstState::Queued) break;
            setBurst(*burst, BurstState::NotSent);
            bursts_.pop_front();
            break;
        }
        case Type::Connected:
        {
            std::string me = commandCallsign(settings_.callsign);
            incoming_ = c.text != me;
            peer_ = incoming_ ? c.text : c.peer;
            session_ = SessionState::Connected;
            buffer_ = 0;
            snWanted_ = false;
            snAskedMs_ = 0;
            sessionSnr_.reset();
            Event e;
            e.type = Event::Type::SessionConnected;
            e.peer = peer_;
            e.incoming = incoming_;
            e.number = c.number;
            emit(e);
            heldChanged();
            break;
        }
        case Type::Disconnected:
            if (session_ == SessionState::Calling) finishSession(SessionEnd::NoAnswer, c.disconnect);
            else if (session_ == SessionState::Leaving) finishSession(SessionEnd::Left, c.disconnect);
            else if (session_ == SessionState::Connected) finishSession(SessionEnd::Ended, c.disconnect);
            break;
        case Type::Buffer:
        {
            // After DISCONNECTED, BUFFER 0 is the host listening again.
            if (session_ == SessionState::None) break;
            // Fewer bytes waiting: the partner's acknowledgement came in a burst.
            if (c.count < buffer_) snWanted_ = true;
            buffer_ = c.count;
            askSn(nowMs);
            Event e;
            e.type = Event::Type::Buffer;
            e.count = c.count;
            emit(e);
            break;
        }
        case Type::Clean:
        {
            // SETTLED comes by itself; the rest answer CLEANTXBUFFER.
            if (c.clean.result != CommandEvent::Clean::Result::Settled && !awaiting_.empty()
                && awaiting_.front().answer == CLEAN)
                popAwaiting();
            Event e;
            e.type = Event::Type::Clean;
            e.clean = c.clean;
            emit(e);
            break;
        }
        case Type::TxPower:
        case Type::Timeout:
        {
            bool power = c.type == Type::TxPower;
            const char* answer = power ? TXPOWER : TIMEOUT;
            if (!awaiting_.empty() && awaiting_.front().answer == answer) popAwaiting();
            std::optional<double>& value = power ? txPower_ : idleTimeout_;
            if (!power && !hostIdleTimeout_) hostIdleTimeout_ = c.value;
            if (value == c.value) break;
            value = c.value;
            Event e;
            e.type = power ? Event::Type::TxPower : Event::Type::IdleTimeout;
            e.value = c.value;
            emit(e);
            break;
        }
        case Type::Version:
        {
            if (!awaiting_.empty() && awaiting_.front().answer == VERSION_ASK) popAwaiting();
            hostVersion_ = c.text;
            break;
        }
        case Type::HandCalled:
        {
            // Our Hand call has keyed: its window opens from its end.
            lastSentMs_ = std::max<uint64_t>(nowMs, 1);
            if (window_ && window_->call && !window_->open)
            {
                window_->open = true;
                window_->openMs = nowMs;
            }
            Burst* burst = current();
            if (burst == nullptr || !burst->call
                || (burst->state != BurstState::Sending && burst->state != BurstState::Held))
                break;
            uint64_t id = burst->id;
            setBurst(*burst, BurstState::Sent);
            bursts_.pop_front();
            Event e;
            e.type = Event::Type::HandCalled;
            e.id = id;
            emit(e);
            break;
        }
        case Type::Call:
        {
            // Its REF came just before it, on this port.
            Event e;
            e.type = Event::Type::CallHeard;
            e.handCall = c.handCall;
            if (lastRef_ && lastRef_->id == c.handCall.ref) e.handRef = *lastRef_;
            else
            {
                HandRef ref;
                ref.id = c.handCall.ref;
                ref.snr = std::nan("");
                e.handRef = ref;
            }
            emit(e);
            break;
        }
        case Type::Ref:
        {
            handsSeen_ = true;
            handsMissing_ = false;
            lastRef_ = c.handRef;
            Event e;
            e.type = Event::Type::HandRef;
            e.handRef = c.handRef;
            emit(e);
            break;
        }
        case Type::HandEnd:
            handEnded(nowMs, false);
            break;
        case Type::HandExpired:
            handEnded(nowMs, true);
            break;
        case Type::HandSent:
        case Type::HandDropped:
        case Type::Hand:
        case Type::HandShort:
        {
            if ((c.type == Type::Hand || c.type == Type::HandShort) && window_) window_->heard = true;
            Event e;
            e.type = c.type == Type::HandSent      ? Event::Type::HandSent
                     : c.type == Type::HandDropped ? Event::Type::HandDropped
                     : c.type == Type::Hand        ? Event::Type::HandHeard
                                                   : Event::Type::HandShort;
            e.number = c.number;
            e.value = c.value;
            e.snr = c.snr;
            e.handPayload = c.handPayload;
            emit(e);
            break;
        }
        case Type::Bench:
            bench_ = true;
            break;
        case Type::Cqframe:
        case Type::Other:
            break;
    }
}

bool HostLink::cleanTxBuffer(uint64_t upto, uint64_t nowMs)
{
    if (!canCut()) return false;
    sendLine("CLEANTXBUFFER " + std::to_string(upto), CLEAN, nowMs);
    return true;
}

//-------------------------------------------------------------------------
// Settings
//-------------------------------------------------------------------------

void HostLink::setAcceptSessions(bool accept, uint64_t nowMs)
{
    if (settings_.acceptSessions == accept) return;
    settings_.acceptSessions = accept;
    sendLine(accept ? "LISTEN ON" : "LISTEN OFF", OK, nowMs);
}

void HostLink::setNarrow(bool narrow, uint64_t nowMs)
{
    if (settings_.narrow == narrow) return;
    settings_.narrow = narrow;
    // BW500 caps the sessions the host opens and narrows its MODES.
    sendLine(narrow ? "BW500" : "BW2300", OK, nowMs);
    sendLine("MODES", MODES, nowMs);
}

void HostLink::setIdleTimeout(double seconds, uint64_t nowMs)
{
    if (!std::isfinite(seconds) || seconds < 0.0) seconds = 0.0;
    if (settings_.idleTimeoutS == seconds) return;
    settings_.idleTimeoutS = seconds;
    if (!data2g_) return;
    // Back to the host's own: it goes back by itself only when we leave.
    if (seconds == 0.0 && hostIdleTimeout_)
    {
        sendLine(std::string(TIMEOUT) + " " + tenths(*hostIdleTimeout_), OK, nowMs);
        sendLine(TIMEOUT, TIMEOUT, nowMs);
        return;
    }
    sendIdleTimeout(nowMs);
}

void HostLink::sendIdleTimeout(uint64_t nowMs)
{
    // The host takes any s > 0; it counts in tenths here.
    if (settings_.idleTimeoutS < 0.1) return;
    sendLine(std::string(TIMEOUT) + " " + tenths(settings_.idleTimeoutS), OK, nowMs);
    sendLine(TIMEOUT, TIMEOUT, nowMs);
}

bool HostLink::setTxPower(double dB, uint64_t nowMs)
{
    if (!commandUp_ || !data2g_ || !std::isfinite(dB) || dB < TX_POWER_MIN_DB || dB > TX_POWER_MAX_DB) return false;
    sendLine(std::string(TXPOWER) + " " + tenths(dB), OK, nowMs);
    sendLine(TXPOWER, TXPOWER, nowMs);
    return true;
}

//-------------------------------------------------------------------------
// Broadcasts
//-------------------------------------------------------------------------

HostLink::Burst* HostLink::current()
{
    return bursts_.empty() ? nullptr : &bursts_.front();
}

uint64_t HostLink::broadcast(const std::vector<std::vector<uint8_t>>& frames, const std::string& mode,
                             uint64_t nowMs, const std::string& label, bool yields)
{
    if (frames.empty()) return 0;
    advance(nowMs);
    Burst& burst = bursts_.emplace_back();
    burst.id = nextId_++;
    burst.frames = frames;
    burst.mode = mode;
    burst.label = label;
    burst.yields = yields;
    if (yields) burst.spreadMs = drawSpread(nowMs);
    Event e;
    e.type = Event::Type::Burst;
    e.id = burst.id;
    e.burstState = BurstState::Queued;
    emit(e);
    uint64_t id = burst.id;
    pump(nowMs);
    return id;
}

uint64_t HostLink::broadcast(const std::vector<std::vector<uint8_t>>& frames, const std::string& mode,
                             uint64_t nowMs, const std::string& label, const HandWindow& window, bool yields)
{
    if (frames.empty() || !canListen(window.delayS, window.tag, window.channels, window.wide)) return 0;
    advance(nowMs);
    Burst& burst = bursts_.emplace_back();
    burst.id = nextId_++;
    burst.frames = frames;
    burst.mode = mode;
    burst.label = label;
    burst.listen = Burst::Listen{window.delayS, window.tag, window.channels, window.wide};
    burst.yields = yields;
    if (yields) burst.spreadMs = drawSpread(nowMs);
    Event e;
    e.type = Event::Type::Burst;
    e.id = burst.id;
    e.burstState = BurstState::Queued;
    emit(e);
    uint64_t id = burst.id;
    pump(nowMs);
    return id;
}

bool HostLink::cancel(uint64_t id)
{
    for (auto it = bursts_.begin(); it != bursts_.end(); ++it)
    {
        if (it->id != id) continue;
        // Asked for its mode, it is still ours; written, it is the host's.
        if (it->state != BurstState::Queued) return false;
        if (it == bursts_.begin())
        {
            modeAsked_ = false;
            // Its window is armed or about to be: stop it.
            if (listenAsked_)
            {
                listenAsked_ = false;
                sendLine("HAND CANCEL", OK, lastMs_);
            }
            // Its call is asked for: the host arms it, then stops it.
            if (callAsked_ && it->call)
            {
                callAsked_ = false;
                callsCancelled_++;
                sendLine("HAND CANCEL", OK, lastMs_);
            }
            if (window_ && window_->burst == it->id) window_.reset();
        }
        setBurst(*it, BurstState::NotSent);
        bursts_.erase(it);
        return true;
    }
    return false;
}

HostLink::BurstState HostLink::burstState(uint64_t id) const
{
    for (const Burst& burst : bursts_)
    {
        if (burst.id == id) return burst.state;
    }
    for (const auto& f : finished_)
    {
        if (f.first == id) return f.second;
    }
    return BurstState::NotSent;
}

bool HostLink::burstWithHost() const
{
    if (bursts_.empty()) return false;
    BurstState state = bursts_.front().state;
    return state == BurstState::Sending || state == BurstState::Held;
}

std::vector<HostLink::Outgoing> HostLink::outgoing() const
{
    std::vector<Outgoing> out;
    for (const Burst& burst : bursts_)
    {
        Outgoing o;
        o.id = burst.id;
        o.label = burst.label;
        o.state = burst.state;
        o.frames = burst.frames.size();
        out.push_back(std::move(o));
    }
    return out;
}

void HostLink::holdYielding(uint64_t untilMs, uint64_t nowMs)
{
    yieldHoldMs_ = untilMs;
    pump(nowMs);
}

void HostLink::setPaused(bool paused, uint64_t nowMs)
{
    advance(nowMs);
    paused_ = paused;
    pump(nowMs);
}

void HostLink::setBurst(Burst& burst, BurstState state)
{
    if (burst.state == state) return;
    burst.state = state;
    // A burst that didn't go takes its window with it (an armed one the
    // host still has ends in a HAND END of no window's).
    if (state == BurstState::NotSent && window_ && window_->burst == burst.id) window_.reset();
    if (state == BurstState::Sent || state == BurstState::NotSent)
    {
        finished_.push_back({burst.id, state});
        if (finished_.size() > FINISHED_KEPT) finished_.erase(finished_.begin());
    }
    Event e;
    e.type = Event::Type::Burst;
    e.id = burst.id;
    e.burstState = state;
    emit(e);
}

void HostLink::assignTags(Burst& burst)
{
    if (burst.tags.size() == burst.frames.size()) return;
    burst.tags.clear();
    for (size_t i = 0; i < burst.frames.size(); i++)
    {
        burst.tags.push_back(nextTag_++);
        if (nextTag_ == 0) nextTag_ = 1;
    }
}

void HostLink::writeBurst(Burst& burst)
{
    if (plain_)
    {
        int segments = 0;
        for (const std::vector<uint8_t>& frame : burst.frames)
        {
            std::vector<std::vector<uint8_t>> parts = plainSegments(frame, plainNumber_++, settings_.plainFrameBytes);
            segments += (int)parts.size();
            for (const std::vector<uint8_t>& part : parts)
            {
                std::vector<uint8_t> kiss = kissEncode(0, part);
                kissOut_.insert(kissOut_.end(), kiss.begin(), kiss.end());
            }
        }
        double seconds = plainMode(settings_.plainFrameBytes, settings_.plainFrameSeconds).secondsAtMax
                         / PLAIN_MAX_SEGMENTS;
        burst.airMs = (uint64_t)(segments * seconds * 1000.0) + PLAIN_SENT_SLACK_MS;
        burst.keyed = false;
        setBurst(burst, session_ == SessionState::None ? BurstState::Sending : BurstState::Held);
        return;
    }
    // Its tags may be chosen already, the first named by HAND LISTEN.
    assignTags(burst);
    for (size_t i = 0; i < burst.frames.size(); i++)
    {
        std::vector<uint8_t> kiss = kissEncodeAckMode(groupPort_, burst.tags[i], burst.frames[i]);
        kissOut_.insert(kissOut_.end(), kiss.begin(), kiss.end());
    }
    setBurst(burst, session_ == SessionState::None ? BurstState::Sending : BurstState::Held);
}

void HostLink::listenAnswered(bool ok)
{
    listenAsked_ = false;
    Burst* burst = current();
    if (burst == nullptr || burst->state != BurstState::Queued || !burst->listen) return;
    if (ok && !burst->tags.empty())
    {
        Window w;
        w.burst = burst->id;
        w.delayS = burst->listen->delayS;
        w.tag = burst->listen->tag;
        w.ack = burst->tags.front();
        w.channels = burst->listen->channels;
        w.wide = burst->listen->wide;
        window_ = std::move(w);
    }
    burst->listen.reset();
    if (ok)
    {
        Event e;
        e.type = Event::Type::HandArmed;
        e.id = burst->id;
        emit(e);
    }
    // Armed or not, the burst goes: it carries the net's traffic too.
    writeBurst(*burst);
}

bool HostLink::mayGo(const Burst& burst, uint64_t nowMs) const
{
    if (!burst.yields) return true;
    if (ptt_) return false;
    uint64_t last = std::max(lastSentMs_, lastPttOffMs_);
    if (last != 0 && nowMs < last + YIELD_GAP_MS + burst.spreadMs) return false;
    return nowMs >= yieldHoldMs_;
}

uint64_t HostLink::drawSpread(uint64_t nowMs)
{
    if (yieldSlots_ <= 1) return 0;
    // Stations must draw differently: seeded from the callsign and the
    // clock, then a xorshift.
    if (spreadSeed_ == 0)
    {
        uint32_t h = 2166136261u;
        for (char c : settings_.callsign) h = (h ^ (uint8_t)c) * 16777619u;
        spreadSeed_ = h ^ (uint32_t)nowMs ^ (uint32_t)(nowMs >> 32);
        if (spreadSeed_ == 0) spreadSeed_ = 1;
    }
    spreadSeed_ ^= spreadSeed_ << 13;
    spreadSeed_ ^= spreadSeed_ >> 17;
    spreadSeed_ ^= spreadSeed_ << 5;
    return (uint64_t)(spreadSeed_ % (uint32_t)yieldSlots_) * YIELD_SLOT_MS;
}

// Hands the host the next burst, once it has none of ours.
void HostLink::pump(uint64_t nowMs)
{
    Burst* burst = current();
    if (burst == nullptr || burst->state != BurstState::Queued || modeAsked_ || listenAsked_ || callAsked_) return;
    if (!commandUp_ || groupPort_ < 0 || paused_) return;
    // Another station's Hand window, heard: nothing of ours starts over
    // the Hands answering it (Spud's roll calls, 2026-12-04).
    if (nowMs < handsHoldMs_) return;
    // The rig's own tuner, keying the rig while it matches.
    if (nowMs < tunerHoldMs_) return;
    if (!mayGo(*burst, nowMs))
    {
        // A burst that doesn't yield goes ahead of those waiting, which
        // keep their order.
        auto next = std::find_if(bursts_.begin(), bursts_.end(), [](const Burst& b) { return !b.yields; });
        if (next == bursts_.end()) return;
        Burst ahead = std::move(*next);
        bursts_.erase(next);
        bursts_.push_front(std::move(ahead));
        burst = current();
    }
    if (burst->call)
    {
        // No calls on a plain KISS modem: nothing to send.
        if (plain_)
        {
            setBurst(*burst, BurstState::NotSent);
            bursts_.pop_front();
            pump(nowMs);
            return;
        }
        // One window at a time, as for a burst with one.
        if (window_) return;
        callAsked_ = true;
        const CallRequest& r = *burst->call;
        sendLine(handCallLine(r.delayS, r.tag, r.channels, r.client, r.form, r.wide), HAND_CALL, nowMs);
        return;
    }
    if (plain_)
    {
        // One mode, the modem's own, and no Hands.
        burst->listen.reset();
        writeBurst(*burst);
        return;
    }
    if (!burst->mode.empty() && burst->mode != groupMode_)
    {
        // The answer must be the mode's, so ask once the host has answered
        // everything before it.
        if (!awaiting_.empty()) return;
        modeAsked_ = true;
        sendLine("BCAST MODE " + std::to_string(groupPort_) + " " + burst->mode, OK, nowMs);
        return;
    }
    if (burst->listen)
    {
        // One window at a time at the host: until our last one's HAND END
        // it answers WRONG, and the burst would go with nobody listening.
        if (window_) return;
        // The window is armed before the burst can go: the KISS port may
        // send it at once, and the two ports are separate sockets.
        assignTags(*burst);
        listenAsked_ = true;
        sendLine(handListenLine(burst->listen->delayS, burst->listen->tag, burst->tags.front(),
                                burst->listen->channels, burst->listen->wide),
                 HAND_LISTEN, nowMs);
        return;
    }
    writeBurst(*burst);
}

//-------------------------------------------------------------------------
// Hands
//-------------------------------------------------------------------------

int HostLink::handChannels() const
{
    // The width our BW gave the host (Data2G PR #146 at 0f277ab: --kiss-bw
    // doesn't narrow it).
    return handChannelsWithin(settings_.narrow ? 500 : 2400);
}

int HostLink::wideHandChannels() const
{
    return wideHandChannelsWithin(settings_.narrow ? 500 : 2400);
}

bool HostLink::hearsCalls() const
{
    return commandUp_ && !plain_ && handsSeen_ && versionTakesCalls(hostVersion_);
}

bool HostLink::takesCalls() const
{
    return hearsCalls() && !callsRefused_;
}

bool HostLink::handSend(int ref, int tag, double delayS, int channel, uint64_t payload, uint64_t nowMs, bool wide)
{
    int fit = wide ? wideHandChannels() : handChannels();
    if (!commandUp_ || plain_ || ref < 1 || tag < 0 || tag > 255 || channel < 0 || channel >= fit) return false;
    if (!(delayS > 0.0 && delayS < HAND_DELAY_MAX_S)) return false;
    sendLine(handSendLine(ref, tag, delayS, channel, payload, wide), OK, nowMs);
    return true;
}

bool HostLink::canListen(double delayS, int tag, const std::vector<int>& channels, bool wide) const
{
    if (!commandUp_ || plain_ || tag < 0 || tag > 255 || channels.empty()) return false;
    if (!(delayS >= HAND_LISTEN_MIN_S && delayS < HAND_DELAY_MAX_S)) return false;
    int fit = wide ? wideHandChannels() : handChannels();
    if (std::any_of(channels.begin(), channels.end(), [fit](int c) { return c < 0 || c >= fit; })) return false;
    // One window at a time, as the host has.
    return !windowQueued();
}

bool HostLink::windowQueued() const
{
    return listenAsked_ || callAsked_ || std::any_of(bursts_.begin(), bursts_.end(), [](const Burst& b) {
               return b.listen.has_value() || (b.call.has_value() && b.state == BurstState::Queued);
           });
}

bool HostLink::windowBusy() const
{
    return window_.has_value() || windowQueued();
}

uint64_t HostLink::handCall(const CallRequest& request, const std::string& label, uint64_t nowMs)
{
    if (!commandUp_ || plain_ || request.tag < 0 || request.tag > 255 || request.client < 0
        || request.client > 0xFFFF)
        return 0;
    if (!(request.delayS >= HAND_CALL_DELAY_MIN_S && request.delayS <= HAND_CALL_DELAY_MAX_S)) return 0;
    int fit = request.wide ? wideHandChannels() : handChannels();
    if (request.channels < 1 || request.channels > fit || windowQueued()) return 0;
    advance(nowMs);
    Burst& burst = bursts_.emplace_back();
    burst.id = nextId_++;
    burst.label = label;
    burst.yields = false;
    burst.call = request;
    // The host sends the delay to the nearest 0.5 s.
    burst.call->delayS = std::round(request.delayS * 2.0) / 2.0;
    Event e;
    e.type = Event::Type::Burst;
    e.id = burst.id;
    e.burstState = BurstState::Queued;
    emit(e);
    uint64_t id = burst.id;
    pump(nowMs);
    return id;
}

void HostLink::callAnswered(bool ok, const std::string& line, uint64_t nowMs)
{
    // The answer to a call cancelled while it was asked for: the HAND
    // CANCEL after it has stopped it.
    if (callsCancelled_ > 0)
    {
        callsCancelled_--;
        return;
    }
    if (!callAsked_) return;
    callAsked_ = false;
    Burst* burst = current();
    bool ours = burst != nullptr && burst->call && burst->state == BurstState::Queued;
    if (!ok)
    {
        // A host before calls, or one that won't call for us (a callsign
        // it can't pack): records under HAND LISTEN from now on.
        callsRefused_ = true;
        Event e;
        e.type = Event::Type::Refused;
        e.text = line;
        emit(e);
        if (ours)
        {
            setBurst(*burst, BurstState::NotSent);
            bursts_.pop_front();
        }
        pump(nowMs);
        return;
    }
    if (!ours)
    {
        sendLine("HAND CANCEL", OK, nowMs);
        return;
    }
    const CallRequest& r = *burst->call;
    Window w;
    w.burst = burst->id;
    w.delayS = r.delayS;
    w.tag = r.tag;
    for (int c = 0; c < r.channels; c++) w.channels.push_back(c);
    w.wide = r.wide;
    w.call = true;
    window_ = std::move(w);
    setBurst(*burst, session_ == SessionState::None ? BurstState::Sending : BurstState::Held);
    Event e;
    e.type = Event::Type::HandArmed;
    e.id = burst->id;
    emit(e);
}

bool HostLink::handListen(uint64_t burstId, double delayS, int tag, const std::vector<int>& channels,
                          uint64_t nowMs, bool wide)
{
    if (!canListen(delayS, tag, channels, wide)) return false;
    for (Burst& burst : bursts_)
    {
        if (burst.id != burstId) continue;
        if (burst.state != BurstState::Queued || burst.frames.empty()) return false;
        burst.listen = Burst::Listen{delayS, tag, channels, wide};
        pump(nowMs);
        return true;
    }
    return false;
}

bool HostLink::handCancel(uint64_t nowMs)
{
    if (!commandUp_) return false;
    for (Burst& burst : bursts_)
    {
        if (burst.state == BurstState::Queued) burst.listen.reset();
    }
    // A Hand call is all window: it goes with it, asked for or armed.
    if (callAsked_)
    {
        callAsked_ = false;
        callsCancelled_++;
    }
    for (auto it = bursts_.begin(); it != bursts_.end();)
    {
        if (!it->call)
        {
            ++it;
            continue;
        }
        setBurst(*it, BurstState::NotSent);
        it = bursts_.erase(it);
    }
    bool waited = listenAsked_;
    listenAsked_ = false;
    window_.reset();
    sendLine("HAND CANCEL", OK, nowMs);
    // A burst that waited on its window's OK goes without one.
    Burst* burst = current();
    if (waited && burst != nullptr && burst->state == BurstState::Queued) writeBurst(*burst);
    return true;
}

void HostLink::handEnded(uint64_t nowMs, bool expired)
{
    Event end;
    end.type = Event::Type::HandEnd;
    if (!window_)
    {
        emit(end);
        return;
    }
    Window& w = *window_;
    if (w.call && (!w.open || expired))
    {
        // A call that found no gap in 30 s: it never went.
        uint64_t id = w.burst;
        window_.reset();
        Burst* burst = current();
        if (burst != nullptr && burst->id == id && burst->state != BurstState::Queued)
        {
            setBurst(*burst, BurstState::NotSent);
            bursts_.pop_front();
        }
        handLost(id);
        return;
    }
    if (!w.open || expired)
    {
        // The host gave the armed listen up while the burst waited (busy,
        // or held by a ragchew): arm it again, while the burst is the
        // host's to send.
        Burst* burst = current();
        bool waiting = burst != nullptr && burst->id == w.burst
                       && (burst->state == BurstState::Sending || burst->state == BurstState::Held);
        if (waiting && commandUp_ && !w.rearmAsked && w.rearms < HAND_REARMS)
        {
            w.rearms++;
            w.rearmAsked = true;
            sendLine(handListenLine(w.delayS, w.tag, w.ack, w.channels, w.wide), HAND_REARM, nowMs);
            return;
        }
        uint64_t id = w.burst;
        window_.reset();
        handLost(id);
        return;
    }
    // A host from before HAND END EXPIRED says a bare HAND END either way.
    // A window's end comes once it has been heard: no sooner than the
    // delay and the Hand, less the search, after its burst went. An end
    // sooner than that, with nothing heard, is the armed listen giving up:
    // the burst went more than HAND_ARM_EXPIRE_S after the window was
    // armed, and the window never opened. So is one long after it, from a
    // window armed again only as the burst ended.
    uint64_t since = nowMs >= w.openMs ? nowMs - w.openMs : 0;
    uint64_t earliest = (uint64_t)((w.delayS + HAND_SECONDS - HAND_SEARCH_S) * 1000.0);
    uint64_t latest = (uint64_t)((w.delayS + HAND_SECONDS + HAND_SEARCH_S + HAND_DECODE_MAX_S) * 1000.0);
    bool lost = !w.heard && (since < earliest || (w.rearms > 0 && since > latest));
    uint64_t id = w.burst;
    window_.reset();
    if (lost) handLost(id);
    else emit(end);
}

void HostLink::handLost(uint64_t burst)
{
    Event e;
    e.type = Event::Type::HandLost;
    e.id = burst;
    emit(e);
}

void HostLink::heldChanged()
{
    Burst* burst = current();
    if (burst == nullptr) return;
    if (burst->state == BurstState::Sending && session_ != SessionState::None) setBurst(*burst, BurstState::Held);
    else if (burst->state == BurstState::Held && session_ == SessionState::None) setBurst(*burst, BurstState::Sending);
}

//-------------------------------------------------------------------------
// Sessions
//-------------------------------------------------------------------------

bool HostLink::call(const std::string& peer, uint64_t nowMs)
{
    std::string them = commandCallsign(peer);
    if (!commandUp_ || session_ != SessionState::None || them.empty()) return false;
    advance(nowMs);
    session_ = SessionState::Calling;
    peer_ = them;
    incoming_ = false;
    buffer_ = 0;
    abortMs_ = 0;
    sendLine("CONNECT " + commandCallsign(settings_.callsign) + " " + them, OK, nowMs);
    Event e;
    e.type = Event::Type::SessionCalling;
    e.peer = them;
    emit(e);
    heldChanged();
    return true;
}

bool HostLink::leave(uint64_t nowMs)
{
    if (session_ == SessionState::None || session_ == SessionState::Leaving) return false;
    if (session_ == SessionState::Calling) return leaveNow(nowMs);
    session_ = SessionState::Leaving;
    sendLine("DISCONNECT", OK, nowMs);
    return true;
}

bool HostLink::leaveNow(uint64_t nowMs)
{
    if (session_ == SessionState::None) return false;
    session_ = SessionState::Leaving;
    if (abortMs_ == 0) abortMs_ = std::max<uint64_t>(nowMs, 1);
    sendLine("ABORT", OK, nowMs);
    return true;
}

bool HostLink::abortTransmit(uint64_t nowMs)
{
    if (!commandUp_) return false;
    if (session_ != SessionState::None) return leaveNow(nowMs);
    sendLine("ABORT", OK, nowMs);
    return true;
}

void HostLink::sessionHeard(uint64_t nowMs)
{
    if (session_ != SessionState::Connected && session_ != SessionState::Leaving) return;
    snWanted_ = true;
    askSn(nowMs);
}

void HostLink::askSn(uint64_t nowMs)
{
    if (!snWanted_ || !commandUp_) return;
    if (session_ != SessionState::Connected && session_ != SessionState::Leaving) return;
    if (snAskedMs_ != 0 && nowMs < snAskedMs_ + SN_GAP_MS) return;
    if (std::any_of(awaiting_.begin(), awaiting_.end(), [](const Awaiting& a) { return a.answer == SN; })) return;
    snWanted_ = false;
    snAskedMs_ = nowMs;
    sendLine(SN, SN, nowMs);
}

void HostLink::finishSession(SessionEnd end, const CommandEvent::Disconnect& why)
{
    Event e;
    e.type = Event::Type::SessionEnded;
    e.peer = peer_;
    e.sessionEnd = end;
    e.disconnect = why;
    session_ = SessionState::None;
    buffer_ = 0;
    abortMs_ = 0;
    snWanted_ = false;
    sessionSnr_.reset();
    emit(e);
    heldChanged();
}

//-------------------------------------------------------------------------
// What is going out
//-------------------------------------------------------------------------

std::string snippet(const std::string& text, size_t chars)
{
    // On one line, its spaces run together.
    std::string flat;
    for (char c : text)
    {
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
        if (c == ' ' && (flat.empty() || flat.back() == ' ')) continue;
        flat += c;
    }
    while (!flat.empty() && flat.back() == ' ') flat.pop_back();

    // Where the chars-th character ends, counting UTF-8 lead bytes.
    size_t at = 0, count = 0;
    while (at < flat.size() && count < chars)
    {
        at++;
        while (at < flat.size() && ((unsigned char)flat[at] & 0xc0) == 0x80) at++;
        count++;
    }
    if (at >= flat.size()) return "\xe2\x80\x9c" + flat + "\xe2\x80\x9d";
    // Between words, if there is a space in the second half.
    size_t space = flat.rfind(' ', at);
    if (space != std::string::npos && space > at / 2) at = space;
    return "\xe2\x80\x9c" + flat.substr(0, at) + "\xe2\x80\xa6\xe2\x80\x9d";
}

namespace
{

// The engines' fixed burst labels, for xgettext: the flight recorder keeps
// them in English, the channel field shows them translated.
[[maybe_unused]] const char* const BURST_LABELS[] = {
    RT_N_("ack"),     RT_N_("check-in"),       RT_N_("roll call"),      RT_N_("seal"), RT_N_("seal again"),
    RT_N_("seal, repairs by Hand"), RT_N_("repairs"), RT_N_("repairs refused"), RT_N_("repair request"),
};

// Short for the field, in full for its tooltip.
std::string described(const HostLink::Outgoing& o, const HostLink& link, bool full)
{
    // A label of the engines' own is translated; a line of chat or a
    // file's name stays as it is.
    const std::string what = o.label.empty() ? tr("a burst") : tr(o.label.c_str());
    switch (o.state)
    {
        case HostLink::BurstState::Sending:
            if (!link.busy()) return subst(tr("Sending: {0}"), {what});
            return subst(full ? tr("Waiting for a clear channel: {0}") : tr("Busy, next: {0}"), {what});
        case HostLink::BurstState::Held:
            return subst(full ? tr("Held while the session is busy: {0}") : tr("Held: {0}"), {what});
        default:
            return subst(link.paused() ? tr("Paused: {0}") : tr("Queued: {0}"), {what});
    }
}

} // namespace

std::string channelLine(const HostLink& link)
{
    std::vector<HostLink::Outgoing> out = link.outgoing();
    if (out.empty()) return link.busy() ? tr("Channel busy") : tr("Channel clear");
    std::string line = described(out.front(), link, false);
    if (out.size() > 1) line += " (+" + std::to_string(out.size() - 1) + ")";
    return line;
}

std::string channelTip(const HostLink& link)
{
    std::string tip = link.busy() ? tr("Channel busy: data2g-host hears a signal") : tr("Channel clear");
    std::vector<HostLink::Outgoing> out = link.outgoing();
    if (out.empty()) tip += "\n" + tr("Nothing of ours waits to go on D2G");
    for (const HostLink::Outgoing& o : out) tip += "\n" + described(o, link, true);
    if (link.sessionState() != HostLink::SessionState::None && link.buffer() > 0)
        tip += "\n" + subst(trn("Session: {0} byte not yet acknowledged by {1}",
                                 "Session: {0} bytes not yet acknowledged by {1}", link.buffer()),
                             {std::to_string(link.buffer()), link.sessionPeer()});
    return tip;
}

} // namespace link
} // namespace ragtime
