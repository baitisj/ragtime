#include "ragtime/broadcast/BroadcastChat.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "ragtime/broadcast/Airtime.h"
#include "ragtime/broadcast/BroadcastLog.h"
#include "ragtime/broadcast/Stations.h"
#include "ragtime/gearbox/Gearbox.h"
#include "ragtime/radio/Bands.h"
#include "ragtime/text/PlainText.h"
#include "ragtime/Translate.h"

namespace ragtime
{
namespace broadcast
{

namespace
{

using State = Message::State;
using Event = link::HostLink::Event;
using BurstState = link::HostLink::BurstState;

uint32_t seconds(uint64_t nowMs)
{
    return (uint32_t)(nowMs / 1000);
}

bool isSpace(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

bool blank(const std::string& text)
{
    return std::all_of(text.begin(), text.end(), isSpace);
}

// The start of the UTF-8 character at or before at.
size_t characterStart(const std::string& text, size_t at)
{
    while (at > 0 && at < text.size() && ((uint8_t)text[at] & 0xC0) == 0x80) at--;
    return at;
}

State fromBurst(BurstState state)
{
    switch (state)
    {
        case BurstState::Queued:
            return State::Queued;
        case BurstState::Sending:
            return State::Sending;
        case BurstState::Held:
            return State::Held;
        case BurstState::Sent:
            return State::Sent;
        case BurstState::NotSent:
            return State::NotSent;
    }
    return State::NotSent;
}

} // namespace

std::string stateLabel(Message::State state)
{
    switch (state)
    {
        case State::Heard:
            return std::string();
        case State::Queued:
            return tr("Queued");
        case State::Sending:
            return tr("Sending");
        case State::Held:
            return tr("Waiting for the session to go idle");
        case State::Sent:
            return tr("Sent");
        case State::NotSent:
            return tr("Not sent");
        case State::Cancelled:
            return tr("Cancelled");
        case State::Acknowledged:
            return tr("Acknowledged");
    }
    return std::string();
}

std::string pingLine(const Message& m)
{
    if (m.ours)
    {
        switch (m.state)
        {
            case State::Queued:
                return subst(tr("Ping {0}, queued"), {m.to});
            case State::Sending:
                return subst(tr("Ping {0}, sending"), {m.to});
            case State::Held:
                return subst(tr("Ping {0}, held until the session goes idle"), {m.to});
            case State::NotSent:
                return subst(tr("Ping {0} not sent"), {m.to});
            case State::Cancelled:
                return subst(tr("Ping {0} cancelled"), {m.to});
            case State::Sent:
            case State::Heard:
                break;
            case State::Acknowledged:
            {
                uint64_t took = m.answeredMs > m.sentMs ? (m.answeredMs - m.sentMs + 500) / 1000 : 0;
                std::string line = subst(tr("Pong from {0} in {1} s: "), {m.to, std::to_string(took)});
                line += m.theyHear ? subst(tr("it hears us at {0}"), {gearbox::formatDb(*m.theyHear)})
                                   : tr("it gave no S/N for us");
                line += m.weHear ? subst(tr(", we hear it at {0}"), {gearbox::formatDb(*m.weHear)})
                                 : tr(", our host gave no S/N for it");
                return line;
            }
        }
        if (!m.unanswered) return subst(tr("Ping {0}, waiting for its pong"), {m.to});
        uint64_t waited = m.dueMs > m.sentMs ? (m.dueMs - m.sentMs + 500) / 1000 : 0;
        return subst(tr("No pong from {0} in {1} s"), {m.to, std::to_string(waited)});
    }
    std::string line = m.weHear ? subst(tr("{0} pinged us; we hear it at {1}"), {m.from, gearbox::formatDb(*m.weHear)})
                                : subst(tr("{0} pinged us"), {m.from});
    switch (m.state)
    {
        case State::Sent:
            return line + tr(". Pong sent");
        case State::NotSent:
            return line + tr(". Pong not sent");
        case State::Cancelled:
            return line + tr(". Pong cancelled");
        case State::Held:
            return line + tr(". Pong held until the session goes idle");
        case State::Sending:
            return line + tr(". Pong sending");
        case State::Queued:
        case State::Heard:
        case State::Acknowledged:
            break;
    }
    return line + tr(". Pong queued");
}

namespace
{

std::string handText(const Message::Hand& h)
{
    std::string who = !h.call.empty() ? h.call : subst(tr("a call we haven't heard (#{0})"), {[&] {
        static const char HEX[] = "0123456789abcdef";
        std::string x;
        for (int shift = 20; shift >= 0; shift -= 4) x += HEX[(h.hash >> shift) & 0xF];
        return x;
    }()});
    std::vector<std::string> about;
    if (!h.locator.empty()) about.push_back(h.locator);
    if (h.snr) about.push_back(gearbox::formatDb(*h.snr));
    if (!h.acceptsSessions) about.push_back(tr("no sessions"));
    if (about.empty()) return who;
    std::string line = who + " (";
    for (size_t i = 0; i < about.size(); i++) line += (i == 0 ? "" : ", ") + about[i];
    return line + ")";
}

} // namespace

std::string rollCallLine(const Message& m)
{
    // " on 20 m at 14.105 MHz", or nothing with the dial not known.
    const std::string place = m.dialHz != 0 ? " " + radio::dialPhrase(m.dialHz) : std::string();
    if (!m.ours)
    {
        const std::string head = subst(tr("{0} called the roll{1}: "), {m.from, place});
        const std::string channel = subst(tr(" (Hand channel {0})"), {std::to_string(m.answerChannel)});
        switch (m.answer)
        {
            case Message::Answer::Waiting:
                return head + tr("checking in by Hand") + channel;
            case Message::Answer::Sent:
                return head + tr("checked in by Hand") + channel;
            case Message::Answer::Dropped:
                return head + tr("our Hand didn't go, the radio was busy");
            case Message::Answer::Refused:
                return head + tr("data2g-host wouldn't send our Hand");
            case Message::Answer::NotAnswered:
                break;
        }
        return head + (m.answerWhy.empty() ? tr("not answered") : subst(tr("not answered, {0}"), {m.answerWhy}));
    }
    if (m.roll == Message::Roll::NoWindow && !m.answerWhy.empty())
    {
        // A plain check-in from the start: no roll called, and why.
        switch (m.state)
        {
            case State::Queued:
                return subst(tr("Your check-in{0}, queued: no roll call, {1}"), {place, m.answerWhy});
            case State::Sending:
                return subst(tr("Your check-in{0}, sending: no roll call, {1}"), {place, m.answerWhy});
            case State::Held:
                return subst(tr("Your check-in{0}, held until the session goes idle"), {place});
            case State::NotSent:
                return tr("Your check-in didn't go");
            case State::Cancelled:
                return tr("Your check-in cancelled");
            default:
                return subst(tr("You checked in{0}, with no roll call: {1}"), {place, m.answerWhy});
        }
    }
    const std::string channels = subst(trn("{0} Hand channel", "{0} Hand channels", (unsigned long)m.rollChannels),
                                       {std::to_string(m.rollChannels)});
    switch (m.state)
    {
        case State::Queued:
            return subst(tr("Your check-in, calling the roll{0} ({1}), queued"), {place, channels});
        case State::Sending:
            return subst(tr("Your check-in, calling the roll{0} ({1}), sending"), {place, channels});
        case State::Held:
            return subst(tr("Your check-in, calling the roll{0}, held until the session goes idle"), {place});
        case State::NotSent:
            return tr("Your check-in and roll call didn't go");
        case State::Cancelled:
            return tr("Your check-in and roll call cancelled");
        default:
            break;
    }
    if (m.roll == Message::Roll::NoWindow)
        return tr("Your check-in went as a plain one: data2g-host wouldn't open a window for Hands");
    if (m.roll == Message::Roll::Lost)
        return tr("Roll call: no window, so no Hands heard. data2g-host gave up waiting for your check-in to go "
                  "(it waits 30 s); request a roll call again when the channel is quiet");
    std::string line;
    const std::string count = std::to_string(m.hands.size());
    if (m.roll == Message::Roll::Done)
    {
        if (m.hands.empty())
            line = subst(tr("Roll call{0}: no Hands heard"), {place});
        else
            line = subst(trn("Roll call{0}: {1} checked in by Hand", "Roll call{0}: {1} checked in by Hand",
                             (unsigned long)m.hands.size()),
                         {place, count});
    }
    else
    {
        line = subst(tr("Roll call{0}: listening for Hands ({1})"), {place, channels});
        if (!m.hands.empty()) line += subst(tr(", {0} so far"), {count});
    }
    for (size_t i = 0; i < m.hands.size(); i++) line += (i == 0 ? colon() : std::string(", ")) + handText(m.hands[i]);
    if (m.windowShort) line += tr(" (the window's start was missed)");
    return line;
}

uint64_t pongWaitMs(const link::ModeInfo& mode)
{
    return std::max(MIN_PONG_WAIT_MS, PONG_SNR_WAIT_MS + 2 * listeningWindowMs(mode));
}

BroadcastChat::BroadcastChat(link::HostLink& link) : link_(link)
{
}

void BroadcastChat::setSettings(const Settings& settings, uint32_t newestItem)
{
    Settings next = settings;
    next.callsign = protocol::normalCallsign(settings.callsign);
    bool newCall = next.callsign != settings_.callsign || numbering_.callsign() != next.callsign;
    bool changed = newCall || next.locator != settings_.locator || next.acceptsSessions != settings_.acceptsSessions
                   || next.software != settings_.software || next.takes != settings_.takes
                   || next.apps != settings_.apps;
    settings_ = next;
    if (newCall) numbering_ = protocol::Numbering(settings_.callsign, newestItem);
    if (changed) helloSent_ = false;
    version_++;
}

bool BroadcastChat::addressee(const std::string& typed, std::string& call, std::string& rest)
{
    size_t at = 0;
    while (at < typed.size() && isSpace(typed[at])) at++;
    if (at >= typed.size() || typed[at] != '@') return false;
    size_t end = at + 1;
    while (end < typed.size() && !isSpace(typed[end]) && typed[end] != ',' && typed[end] != ':') end++;
    std::string normal = protocol::normalCallsign(typed.substr(at + 1, end - at - 1));
    if (normal.empty()) return false;
    while (end < typed.size() && (isSpace(typed[end]) || typed[end] == ',' || typed[end] == ':')) end++;
    if (end >= typed.size()) return false;
    call = normal;
    rest = typed.substr(end);
    return true;
}

std::vector<text::HamText::PhraseSpan> BroadcastChat::phrases(const std::string& typed)
{
    std::string call, rest;
    if (!addressee(typed, call, rest)) return text::HamText::phraseSpans(typed);
    std::vector<text::HamText::PhraseSpan> spans = text::HamText::phraseSpans(rest);
    for (text::HamText::PhraseSpan& span : spans) span.start += typed.size() - rest.size();
    return spans;
}

protocol::Record BroadcastChat::helloRecord(uint32_t time)
{
    protocol::Hello hello;
    hello.takes = settings_.takes;
    hello.acceptsSessions = settings_.acceptsSessions;
    hello.hearsCalls = link_.hearsCalls();
    hello.locator = settings_.locator;
    hello.software = settings_.software;
    hello.apps = settings_.apps;
    if (hello.apps.size() > protocol::MAX_HELLO_APPS) hello.apps.resize(protocol::MAX_HELLO_APPS);
    return numbering_.record(hello, time);
}

bool BroadcastChat::helloDue(uint64_t nowMs) const
{
    return !helloSent_ || nowMs >= helloMs_ + HELLO_EVERY_MS;
}

std::vector<std::string> BroadcastChat::split(const std::string& text, const std::string& to, size_t firstRoom)
{
    // A Text of these bytes, with a header like ours: its seq and time are
    // fixed-size, so any will do for measuring.
    auto bytes = [&](const std::string& piece) {
        protocol::Record r;
        r.header.callsign = settings_.callsign;
        protocol::Text t;
        t.text = piece;
        t.to = to;
        t.ackWanted = !to.empty();
        r.body = t;
        return encodeRecord(r).size();
    };

    std::vector<std::string> out;
    size_t at = 0;
    size_t room = firstRoom;
    while (at < text.size())
    {
        size_t budget = protocol::MAX_BROADCAST_FRAME - 1 - room;
        std::string rest = text.substr(at);
        if (bytes(rest) <= budget)
        {
            out.push_back(rest);
            break;
        }
        // The longest start that fits: coded text grows with its length,
        // near enough, so halve the gap until it closes.
        size_t lo = 0, hi = rest.size();
        while (lo + 1 < hi)
        {
            size_t mid = characterStart(rest, (lo + hi) / 2);
            if (mid <= lo) mid = lo + 1;
            if (bytes(rest.substr(0, mid)) <= budget) lo = mid;
            else hi = mid;
        }
        size_t cut = characterStart(rest, lo);
        if (cut == 0) cut = std::min(rest.size(), (size_t)1);
        // Between words, if there is a space in the second half.
        size_t space = rest.rfind(' ', cut);
        if (space != std::string::npos && space > cut / 2 && space < cut)
        {
            out.push_back(rest.substr(0, space));
            at += space + 1;
        }
        else
        {
            out.push_back(rest.substr(0, cut));
            at += cut;
        }
        room = 0;
    }
    return out;
}

std::vector<uint64_t> BroadcastChat::send(const std::string& typed, const std::string& mode, uint64_t nowMs)
{
    std::vector<uint64_t> ids;
    if (settings_.callsign.empty() || blank(typed) || typed.size() > MAX_TYPED) return ids;

    std::string to, text = typed;
    std::string call, rest;
    if (addressee(typed, call, rest))
    {
        to = call;
        text = rest;
    }

    uint32_t time = seconds(nowMs);
    std::vector<protocol::Record> first;
    if (helloDue(nowMs)) first.push_back(helloRecord(time));
    size_t room = first.empty() ? 0 : protocol::encodeRecord(first.front()).size();

    std::vector<std::vector<uint8_t>> frames;
    std::vector<uint64_t> made;
    std::vector<protocol::Record> items;
    for (const std::string& piece : split(text, to, room))
    {
        protocol::Text t;
        t.text = piece;
        t.to = to;
        t.ackWanted = !to.empty();
        protocol::Record record = numbering_.record(t, time);
        std::vector<protocol::Record> records = frames.empty() ? first : std::vector<protocol::Record>();
        records.push_back(record);
        std::vector<uint8_t> frame = protocol::encodeFrame(records);
        if (frame.empty()) continue;
        frames.push_back(std::move(frame));

        Message m;
        m.id = nextId_++;
        m.ours = true;
        m.from = settings_.callsign;
        m.to = to;
        m.ackWanted = t.ackWanted;
        m.text = piece;
        m.seq = record.header.seq;
        m.time = time;
        m.atMs = nowMs;
        m.state = State::Queued;
        m.mode = mode;
        records_[m.id] = record;
        items.push_back(record);
        messages_.push_back(m);
        made.push_back(m.id);
    }
    if (frames.empty()) return ids;

    // Plugins' messages waiting for a burst going anyway ride in this one.
    std::vector<uint32_t> riderSeqs;
    bool riders = false;
    if (takeRiders_)
    {
        std::vector<protocol::App> apps = takeRiders_(nowMs);
        riders = !apps.empty();
        std::vector<protocol::Record> carried;
        for (const protocol::App& app : apps)
        {
            protocol::Record r;
            r.body = app;
            r.header.callsign = settings_.callsign;
            r.header.time = time;
            if (protocol::encodeRecord(r).empty())
            {
                riderSeqs.push_back(0);
                continue;
            }
            r = numbering_.record(app, time);
            riderSeqs.push_back(r.header.seq);
            if (protocol::isItem(r)) items.push_back(r);
            carried.push_back(std::move(r));
        }
        for (std::vector<uint8_t>& frame : packFrames(carried)) frames.push_back(std::move(frame));
    }

    if (!first.empty())
    {
        helloSent_ = true;
        helloMs_ = nowMs;
    }
    uint64_t burst = broadcast(frames, mode, nowMs, link::snippet(typed));
    if (riders && ridersWent_) ridersWent_(burst, riderSeqs, nowMs);
    if (!first.empty()) helloBurst_ = burst;
    for (Message& m : messages_)
    {
        if (std::find(made.begin(), made.end(), m.id) == made.end()) continue;
        m.burst = burst;
        if (log_ != nullptr) log_->added(m);
    }
    if (onItems_ && burst != 0) onItems_(items, burst, mode, nowMs);
    trim();
    version_++;
    return made;
}

bool BroadcastChat::checkIn(const std::string& mode, uint64_t nowMs)
{
    if (settings_.callsign.empty()) return false;
    uint32_t time = seconds(nowMs);
    if (!canCallRoll())
    {
        // A plain check-in, a Hello alone, with a row that says why it
        // calls no roll: with none, Request roll call looked dead (issue
        // #263).
        std::string why = whyNoRollCall();
        std::vector<uint8_t> frame = protocol::encodeFrame({helloRecord(time)});
        if (frame.empty()) return false;
        uint64_t burst = broadcast({frame}, mode, nowMs, "check-in");
        if (burst == 0) return false;
        helloSent_ = true;
        helloMs_ = nowMs;
        Message m;
        m.id = nextId_++;
        m.kind = Message::Kind::RollCall;
        m.ours = true;
        m.from = settings_.callsign;
        m.atMs = nowMs;
        m.time = time;
        m.state = State::Queued;
        m.burst = burst;
        m.mode = mode;
        m.roll = Message::Roll::NoWindow;
        m.answerWhy = why;
        m.dialHz = dialHz_;
        messages_.push_back(m);
        trim();
        version_++;
        return true;
    }

    // A round number of our own, never 0, never the last one.
    rollRound_ = (uint16_t)(rollRound_ * 40503u + (uint16_t)(nowMs ^ (nowMs >> 16)) + 1u);
    if (rollRound_ == 0) rollRound_ = 1;
    // By Hand call where the net hears them: a few seconds of air in
    // place of a record's burst.
    if (callsRoll(nowMs) && callRoll(mode, time, nowMs)) return true;
    protocol::RollCall roll;
    roll.round = rollRound_;
    roll.delayTenths = (uint8_t)(ROLL_CALL_DELAY_S * 10.0 + 0.5);
    int channels = link_.handChannels();
    roll.channels = (uint8_t)channels;
    // Everyone answers every round (Jeff, 2026-11-15): the in list goes
    // empty. The RollCall goes alone, its header naming us (Jeff,
    // 2026-12-01): 19 bytes, one codeword, where with the Hello it took
    // three in the FSK modes. The Hello rides in our next burst when due.
    std::vector<uint8_t> frame = protocol::encodeFrame({numbering_.record(roll, time)});
    if (frame.empty()) return false;

    link::HostLink::HandWindow window;
    window.delayS = ROLL_CALL_DELAY_S;
    window.tag = protocol::rollCallTag(settings_.callsign, roll.round);
    for (int c = 0; c < channels; c++) window.channels.push_back(c);
    uint64_t burst = broadcast({frame}, mode, nowMs, "roll call", &window);
    if (burst == 0) return false;

    Message m;
    m.id = nextId_++;
    m.kind = Message::Kind::RollCall;
    m.ours = true;
    m.from = settings_.callsign;
    m.atMs = nowMs;
    m.time = time;
    m.state = State::Queued;
    m.burst = burst;
    m.mode = mode;
    m.roll = Message::Roll::Calling;
    m.round = roll.round;
    m.rollTag = window.tag;
    m.rollChannels = channels;
    m.dialHz = dialHz_;
    messages_.push_back(m);
    trim();
    version_++;
    return true;
}

bool BroadcastChat::callRoll(const std::string& mode, uint32_t time, uint64_t nowMs)
{
    // A call carries 12 bits of round.
    uint16_t round = (uint16_t)(rollRound_ & protocol::CALL_ROUND_MASK);
    if (round == 0) round = 1;
    bool wide = rollCallWide(nowMs);
    link::HostLink::CallRequest call;
    call.delayS = ROLL_CALL_DELAY_S;
    call.tag = protocol::rollCallTag(settings_.callsign, round);
    call.channels = wide ? link_.wideHandChannels() : link_.handChannels();
    call.client = protocol::callClient(protocol::CALL_KIND_ROLL, round);
    call.form = callForm(nowMs);
    call.wide = wide;
    uint64_t burst = link_.handCall(call, "roll call", nowMs);
    if (burst == 0) return false;

    Message m;
    m.id = nextId_++;
    m.kind = Message::Kind::RollCall;
    m.ours = true;
    m.from = settings_.callsign;
    m.atMs = nowMs;
    m.time = time;
    m.state = State::Queued;
    m.burst = burst;
    m.mode = mode;
    m.roll = Message::Roll::Calling;
    m.round = round;
    m.rollTag = call.tag;
    m.rollChannels = call.channels;
    m.rollByCall = true;
    m.rollWide = wide;
    m.dialHz = dialHz_;
    messages_.push_back(m);
    trim();
    version_++;
    return true;
}

void BroadcastChat::rollByRecord(Message& row, uint64_t nowMs)
{
    // The same round, as a RollCall record under HAND LISTEN, as a host
    // before calls takes it.
    uint64_t id = row.id;
    protocol::RollCall roll;
    roll.round = row.round;
    roll.delayTenths = (uint8_t)(ROLL_CALL_DELAY_S * 10.0 + 0.5);
    int channels = link_.handChannels();
    roll.channels = (uint8_t)channels;
    std::vector<uint8_t> frame = protocol::encodeFrame({numbering_.record(roll, seconds(nowMs))});
    link::HostLink::HandWindow window;
    window.delayS = ROLL_CALL_DELAY_S;
    window.tag = protocol::rollCallTag(settings_.callsign, roll.round);
    for (int c = 0; c < channels; c++) window.channels.push_back(c);
    std::string mode = row.mode;
    uint64_t burst = frame.empty() ? 0 : broadcast({frame}, mode, nowMs, "roll call", &window);
    Message* m = findMessage(id);
    if (m == nullptr) return;
    m->rollByCall = false;
    m->rollWide = false;
    m->rollTag = window.tag;
    m->rollChannels = channels;
    if (burst == 0)
    {
        m->state = State::NotSent;
        m->roll = Message::Roll::Done;
    }
    else
    {
        m->burst = burst;
        m->state = State::Queued;
    }
    version_++;
}

bool BroadcastChat::callsRoll(uint64_t nowMs) const
{
    if (!link_.takesCalls()) return false;
    // Every Ragtime heard lately hears calls, and one has been: a station
    // whose host can't would miss the round, and one whose Hello hasn't
    // come yet may be such a one.
    bool any = false;
    for (const auto& peer : peers_)
    {
        if (nowMs > peer.second.lastMs + CALL_NET_MS) continue;
        if (!peer.second.hearsCalls) return false;
        any = true;
    }
    return any;
}

bool BroadcastChat::rollCallWide(uint64_t nowMs) const
{
    if (link_.wideHandChannels() < link::HAND_WIDE_CHANNELS) return false;
    size_t net = 0;
    for (const auto& peer : peers_)
    {
        if (nowMs <= peer.second.lastMs + CALL_NET_MS) net++;
    }
    return net <= WIDE_NET_MAX;
}

link::CallForm BroadcastChat::callForm(uint64_t nowMs) const
{
    // Reach for the weakest station heard lately; DUP when none is known.
    std::optional<double> weakest;
    for (const auto& s : snrs_)
    {
        if (nowMs > s.second.second + CALL_NET_MS) continue;
        if (!weakest || s.second.first < *weakest) weakest = s.second.first;
    }
    if (!weakest) return link::CallForm::Dup;
    if (*weakest >= CALL_FAST_DB) return link::CallForm::Fast;
    if (*weakest >= CALL_NORMAL_DB) return link::CallForm::Normal;
    return link::CallForm::Dup;
}

bool BroadcastChat::canCallRoll() const
{
    return whyNoRollCall().empty();
}

bool BroadcastChat::rollUnderWay() const
{
    return std::any_of(messages_.begin(), messages_.end(), [](const Message& m) {
        return m.kind == Message::Kind::RollCall && m.ours
               && (m.roll == Message::Roll::Calling || m.roll == Message::Roll::Listening)
               && m.state != State::NotSent && m.state != State::Cancelled;
    });
}

std::string BroadcastChat::whyNoRollCall() const
{
    if (settings_.callsign.empty()) return tr("no callsign set");
    if (link_.plainKiss()) return tr("this modem has no Hands (KISS without extensions, not data2g-host)");
    // Before asking about Hands: with no link up, blaming PR #146 sent
    // the operator after the wrong thing (issue #263).
    if (!link_.commandConnected()) return tr("Ragtime isn't connected to data2g-host's command port");
    if (!link_.groupOpen()) return tr("data2g-host hasn't opened the D2G group yet");
    if (link_.handsMissing()) return tr("this data2g-host does no Hands: it is older than Data2G PR #146");
    if (!link_.handsSeen()) return tr("data2g-host hasn't said yet whether it does Hands (Data2G PR #146)");
    if (link_.handChannels() <= 0) return tr("no Hand channels");
    if (pluginWindowOpen()) return tr("a plugin's Hand window is open");
    // Data2G keeps a ragchew's bursts going through a Hand window, ours
    // and the partner's, and they run over the Hands (Spud's roll calls,
    // 2026-12-04).
    if (link_.sessionState() != link::HostLink::SessionState::None)
        return tr("you're in a ragchew, whose bursts don't stop for Hands: leave it first");
    if (link_.windowQueued()) return tr("a seal's Hand window is waiting to go");
    for (const Message& m : messages_)
    {
        if (m.kind == Message::Kind::RollCall && m.ours
            && (m.roll == Message::Roll::Calling || m.roll == Message::Roll::Listening)
            && m.state != State::NotSent && m.state != State::Cancelled)
            return tr("a roll call of ours is still under way");
    }
    return std::string();
}

std::vector<Message::Hand> BroadcastChat::takeHandCheckIns()
{
    std::vector<Message::Hand> out;
    out.swap(checkIns_);
    return out;
}

std::vector<std::string> BroadcastChat::takeHandNotes()
{
    std::vector<std::string> out;
    out.swap(handNotes_);
    return out;
}

Message* BroadcastChat::activeRoll()
{
    for (auto it = messages_.rbegin(); it != messages_.rend(); ++it)
    {
        if (it->kind == Message::Kind::RollCall && it->ours
            && (it->roll == Message::Roll::Calling || it->roll == Message::Roll::Listening))
            return &*it;
    }
    return nullptr;
}

std::string BroadcastChat::findCall(uint32_t hash) const
{
    for (const std::string& call : calls_)
    {
        if (protocol::handCallHash(call) == hash) return call;
    }
    if (callFinder_) return callFinder_(hash);
    return std::string();
}

void BroadcastChat::answerRollCall(const protocol::Record& record, const protocol::RollCall& roll,
                                   const std::optional<link::HandRef>& ref, uint64_t nowMs)
{
    HeardRoll heard;
    heard.from = record.header.callsign;
    heard.seq = record.header.seq;
    heard.time = record.header.time;
    heard.round = roll.round;
    heard.delayS = roll.delayTenths / 10.0;
    heard.channels = roll.channels;
    heard.tag = protocol::rollCallTag(heard.from, roll.round);
    answerRoll(heard, ref, nowMs);
}

void BroadcastChat::callHeard(const Event& event, uint64_t nowMs)
{
    // Only a roll call's: what a call of another kind asks isn't ours yet.
    const link::HandCall& call = event.handCall;
    if ((call.client >> 12) != protocol::CALL_KIND_ROLL) return;
    HeardRoll heard;
    heard.round = (uint16_t)(call.client & protocol::CALL_ROUND_MASK);
    if (heard.round == 0) return;
    heard.from = call.call;
    if (heard.from.size() == 7 && heard.from[0] == '#')
    {
        // A call that isn't standard comes as the hash a Hand carries.
        std::string named = findCall((uint32_t)std::strtoul(heard.from.c_str() + 1, nullptr, 16));
        if (!named.empty()) heard.from = named;
    }
    else if (!heard.from.empty() && heard.from != settings_.callsign)
    {
        calls_.insert(heard.from);
    }
    heard.time = seconds(nowMs);
    heard.delayS = call.delayS;
    heard.channels = call.channels;
    heard.tag = call.tag;
    heard.wide = call.wide;
    answerRoll(heard, event.handRef, nowMs);
}

void BroadcastChat::answerRoll(const HeardRoll& roll, const std::optional<link::HandRef>& ref, uint64_t nowMs)
{
    const std::string& from = roll.from;
    const std::string& me = settings_.callsign;
    if (from.empty() || from == me) return;
    // No clock check and no in list (Jeff, 2026-11-15): a roll call heard
    // now, with its burst's reference, is answered, and the host refuses
    // a slot already past. Once a round, though it be heard twice.
    if (answered_.count({from, roll.round}) != 0) return;
    answered_.insert({from, roll.round});

    // Its row in the list, so what we did about it stays in sight (Spud,
    // 2026-11-15: a note on the status line went at the next one).
    Message row;
    row.id = nextId_++;
    row.kind = Message::Kind::RollCall;
    row.from = from;
    row.seq = roll.seq;
    row.time = roll.time;
    row.atMs = nowMs;
    row.state = State::Heard;
    row.roll = Message::Roll::Done;
    row.round = roll.round;
    row.rollChannels = roll.channels;
    row.rollWide = roll.wide;
    row.dialHz = dialHz_;
    row.mode = heardMode_;
    row.answer = Message::Answer::NotAnswered;
    auto add = [&](const std::string& why) {
        row.answerWhy = why;
        messages_.push_back(row);
        trim();
        version_++;
    };

    if (!settings_.answerRollCalls) return add(tr("Check in by Hand is off in Settings"));
    if (me.empty()) return add(tr("no callsign set"));
    if (!ref) return add(tr("data2g-host gave its burst no Hand reference"));
    // Stations in a ragchew raise no hand.
    if (link_.sessionState() != link::HostLink::SessionState::None) return add(tr("we're in a ragchew"));
    // The host sends one Hand at a time: a roll call heard while ours for
    // another waits goes unanswered.
    if (handTo_.empty() && handWaiting())
    {
        handNotes_.push_back(subst(tr("Heard {0}'s roll call while a plugin's Hand waits to go: one at a time"), {from}));
        return add(tr("a plugin's Hand was still waiting to go"));
    }
    if (!handTo_.empty())
    {
        handNotes_.push_back(
            subst(tr("Heard {0}'s roll call while our Hand for {1}'s waits to go: one at a time"), {from, handTo_}));
        return add(subst(tr("our Hand for {0}'s roll call was still waiting to go"), {handTo_}));
    }
    int width = std::min(roll.channels, roll.wide ? link_.wideHandChannels() : link_.handChannels());
    if (width <= 0) return add(tr("data2g-host has no Hand channels"));
    protocol::HandCheckIn hand;
    hand.call = me;
    hand.locator = settings_.locator;
    hand.snr = ref->snr;
    hand.acceptsSessions = settings_.acceptsSessions;
    hand.narrow = link_.handChannels() <= 8;
    uint64_t payload = protocol::packHand(hand);
    if (payload == 0) return add(tr("our callsign doesn't fit in a Hand"));
    int channel = protocol::rollCallChannel(me, roll.round, width);
    if (!link_.handSend(ref->id, roll.tag, roll.delayS, channel, payload, nowMs, roll.wide))
        return add(tr("data2g-host couldn't take it"));
    handTo_ = from;
    handRow_ = row.id;
    row.answer = Message::Answer::Waiting;
    row.answerChannel = channel;
    add(std::string());
}

void BroadcastChat::handSettled(Message::Answer answer, const std::string& why)
{
    for (Message& m : messages_)
    {
        if (m.id != handRow_ || m.kind != Message::Kind::RollCall || m.ours) continue;
        if (m.answer == Message::Answer::Waiting)
        {
            m.answer = answer;
            m.answerWhy = why;
            version_++;
        }
    }
    handTo_.clear();
    handRow_ = 0;
}

void BroadcastChat::onHandEvent(const Event& event, uint64_t nowMs)
{
    switch (event.type)
    {
        case Event::Type::HandSent:
            if (!handTo_.empty()) handNotes_.push_back(subst(tr("Checked in by Hand to {0}'s roll call"), {handTo_}));
            handSettled(Message::Answer::Sent);
            break;
        case Event::Type::HandDropped:
            if (!handTo_.empty())
                handNotes_.push_back(subst(tr("Our Hand for {0}'s roll call didn't go: the radio was busy"), {handTo_}));
            handSettled(Message::Answer::Dropped);
            break;
        case Event::Type::Refused:
            if (event.text.rfind("HAND SEND", 0) == 0 && !handTo_.empty())
            {
                handNotes_.push_back(subst(tr("data2g-host wouldn't send our Hand for {0}'s roll call"), {handTo_}));
                handSettled(Message::Answer::Refused);
            }
            else if (event.text.rfind("HAND CALL", 0) == 0)
            {
                // A host before calls, or one that won't: the round goes
                // as a record.
                Message* m = activeRoll();
                if (m != nullptr && m->rollByCall && m->roll == Message::Roll::Calling) rollByRecord(*m, nowMs);
            }
            else if (event.text.rfind("HAND LISTEN", 0) == 0)
            {
                if (Message* m = activeRoll())
                {
                    m->roll = Message::Roll::NoWindow;
                    version_++;
                }
            }
            break;
        case Event::Type::HandArmed:
            // The window waits on our check-in's burst.
            break;
        case Event::Type::HandShort:
            if (Message* m = activeRoll())
            {
                m->windowShort = true;
                version_++;
            }
            break;
        case Event::Type::HandLost:
            for (Message& m : messages_)
            {
                if (m.kind != Message::Kind::RollCall || !m.ours || m.burst != event.id) continue;
                if (m.roll == Message::Roll::Calling || m.roll == Message::Roll::Listening)
                {
                    m.roll = Message::Roll::Lost;
                    armed_.erase(m.burst);
                    version_++;
                }
            }
            break;
        case Event::Type::HandEnd:
            if (Message* m = activeRoll())
            {
                if (m->roll == Message::Roll::Listening)
                {
                    m->roll = Message::Roll::Done;
                    version_++;
                }
            }
            break;
        case Event::Type::HandHeard:
        {
            Message* m = activeRoll();
            if (m == nullptr) break;
            std::optional<protocol::HandCheckIn> heard = protocol::unpackHand(event.handPayload);
            // Not a Ragtime Hand of this version: a false decode, or
            // someone else's.
            if (!heard) break;
            Message::Hand h;
            h.call = heard->call;
            if (heard->hash)
            {
                h.hash = *heard->hash;
                h.call = findCall(h.hash);
            }
            // A call in the wrong channel is a false decode (or a
            // station with a stale round): dropped.
            if (!h.call.empty() && !protocol::rollCallChannelFits(h.call, m->round, event.number, m->rollChannels, m->rollWide))
                break;
            if (!h.call.empty() && h.call == settings_.callsign) break;
            bool again = std::any_of(m->hands.begin(), m->hands.end(), [&](const Message::Hand& o) {
                return !h.call.empty() ? o.call == h.call : o.call.empty() && o.hash == h.hash;
            });
            if (again) break;
            h.locator = heard->locator;
            h.snr = event.snr;
            h.theyHear = heard->snr;
            h.acceptsSessions = heard->acceptsSessions;
            h.automatic = heard->automatic;
            h.narrow = heard->narrow;
            h.channel = event.number;
            m->hands.push_back(h);
            if (!h.call.empty()) checkIns_.push_back(h);
            version_++;
            break;
        }
        default:
            break;
    }
}

bool BroadcastChat::announce(protocol::Status::State state, const std::string& partner, const std::string& mode,
                             uint64_t nowMs)
{
    using StatusState = protocol::Status::State;
    if (settings_.callsign.empty()) return false;
    if (state == StatusState::Qrv)
    {
        if (!qrlOut_) return false;
        qrlOut_ = false;
        // Nobody heard the QRL: nothing to take back on the air.
        if (link_.cancel(qrlBurst_)) return false;
    }
    protocol::Status status;
    status.state = state;
    if (state == StatusState::Qrl) status.partner = protocol::normalCallsign(partner);
    std::vector<uint8_t> frame = protocol::encodeFrame({numbering_.record(status, seconds(nowMs))});
    if (frame.empty()) return false;
    uint64_t id = link_.broadcast({frame}, mode, nowMs, state == StatusState::Qrl ? "QRL" : "QRV");
    if (state == StatusState::Qrl)
    {
        qrlBurst_ = id;
        qrlOut_ = id != 0;
    }
    return id != 0;
}

uint64_t BroadcastChat::closeDown(const std::string& mode, uint64_t nowMs)
{
    if (settings_.callsign.empty()) return 0;
    protocol::Status status;
    status.state = protocol::Status::State::Qrt;
    std::vector<uint8_t> frame = protocol::encodeFrame({numbering_.record(status, seconds(nowMs))});
    if (frame.empty()) return 0;
    uint64_t id = link_.broadcast({frame}, mode, nowMs, "QRT");
    if (id == 0) return 0;
    qrlOut_ = false;
    addNote(settings_.callsign, std::string(), tr("QRT, closing down"), std::string(), true, nowMs);
    return id;
}

uint64_t BroadcastChat::announceQsy(uint64_t hz, protocol::Status::Width width, const std::string& mode,
                                    uint64_t nowMs)
{
    if (settings_.callsign.empty() || hz == 0 || hz > UINT32_MAX) return 0;
    protocol::Status status;
    status.state = protocol::Status::State::Qsy;
    status.qsyHz = (uint32_t)hz;
    status.qsyWidth = width;
    std::vector<uint8_t> frame = protocol::encodeFrame({numbering_.record(status, seconds(nowMs))});
    if (frame.empty()) return 0;
    uint64_t id = link_.broadcast({frame}, mode, nowMs, "QSY");
    if (id == 0) return 0;
    qrlOut_ = false;
    addNote(settings_.callsign, std::string(), subst(tr("QSY to {0}"), {qsyWhere(hz, width)}), std::string(), true,
            nowMs);
    return id;
}

uint64_t BroadcastChat::ping(const std::string& call, const std::string& mode, uint64_t nowMs)
{
    std::string to = protocol::normalCallsign(call);
    if (settings_.callsign.empty() || to.empty() || to == settings_.callsign) return 0;
    if (++pingNumber_ == 0) pingNumber_ = 1;
    protocol::Ping p;
    p.to = to;
    p.number = pingNumber_;
    // The mode it goes in, so the Pong comes back in it: the gear is
    // tried both ways.
    p.mode = mode.empty() ? link_.groupMode() : mode;
    std::vector<uint8_t> frame = protocol::encodeFrame({numbering_.record(p, seconds(nowMs))});
    if (frame.empty()) return 0;

    Message m;
    m.id = nextId_++;
    m.kind = Message::Kind::Ping;
    m.ours = true;
    m.from = settings_.callsign;
    m.to = to;
    m.time = seconds(nowMs);
    m.atMs = nowMs;
    m.state = State::Queued;
    m.mode = mode;
    m.pingNumber = p.number;
    m.burst = broadcast({frame}, mode, nowMs, "ping " + to);
    if (m.burst == 0) m.state = State::NotSent;
    messages_.push_back(std::move(m));
    trim();
    version_++;
    return messages_.back().id;
}

bool BroadcastChat::pingGoingOut(const std::string& call) const
{
    for (const Message& m : messages_)
    {
        if (m.kind != Message::Kind::Ping || !m.ours || m.to != call) continue;
        if (m.state == State::Queued || m.state == State::Sending || m.state == State::Held) return true;
    }
    return false;
}

void BroadcastChat::tick(uint64_t nowMs)
{
    // Plain text whose sender the host never named.
    for (size_t i = 0; i < plainWaiting_.size();)
    {
        if (nowMs < plainWaiting_[i].atMs + PLAIN_CALL_MS)
        {
            i++;
            continue;
        }
        addPlain(std::string(), plainWaiting_[i].text, plainWaiting_[i].mode, plainWaiting_[i].atMs);
        plainWaiting_.erase(plainWaiting_.begin() + (long)i);
    }

    // A window the host never closed (the link dropped, an old host).
    for (Message& m : messages_)
    {
        if (m.kind == Message::Kind::RollCall && m.roll == Message::Roll::Listening && nowMs >= m.windowEndMs)
        {
            m.roll = Message::Roll::Done;
            version_++;
        }
    }
    for (size_t i = 0; i < pongsDue_.size();)
    {
        if (pongsDue_[i].untilMs > nowMs)
        {
            i++;
            continue;
        }
        PongDue due = pongsDue_[i];
        pongsDue_.erase(pongsDue_.begin() + (long)i);
        sendPong(due, std::nullopt, nowMs);
    }
    // Reactions that found nothing to ride with go alone.
    if (!reactionsDue_.empty() && !settings_.callsign.empty() && nowMs >= reactionsSinceMs_ + REACTION_RIDE_MS
        && (loneReactionsMs_ == 0 || nowMs >= loneReactionsMs_ + REACTION_LONE_GAP_MS))
    {
        if (broadcast({}, std::string(), nowMs, std::string()) != 0) loneReactionsMs_ = nowMs;
    }
    for (Message& m : messages_)
    {
        if (m.kind != Message::Kind::Ping || !m.ours || m.state != State::Sent || m.unanswered) continue;
        if (nowMs < m.dueMs) continue;
        m.unanswered = true;
        ackHeard(m.id, nowMs);
        version_++;
    }
}

void BroadcastChat::onPing(const protocol::Record& record, const protocol::Ping& ping, uint64_t nowMs)
{
    const std::string& from = record.header.callsign;
    if (settings_.callsign.empty() || ping.to != settings_.callsign) return;
    // Every Ping gets its Pong, however soon after the last: an operator
    // pinging again most likely lost the last Pong to a fade or too fast
    // a gear, and pings come no faster than their bursts go. The same
    // Ping heard twice is answered once, and a newer one isn't answered
    // while our Pong to that station is still going out: that Pong is its
    // answer.
    auto last = ponged_.find(from);
    if (last != ponged_.end() && last->second == std::make_pair(ping.number, record.header.time)) return;
    for (const PongDue& due : pongsDue_)
    {
        if (due.to == from) return;
    }
    for (const Message& m : messages_)
    {
        if (m.kind == Message::Kind::Ping && !m.ours && m.from == from
            && (m.state == State::Queued || m.state == State::Sending || m.state == State::Held))
            return;
    }
    ponged_[from] = {ping.number, record.header.time};

    PongDue due;
    due.to = from;
    due.number = ping.number;
    due.mode = ping.mode;
    due.untilMs = nowMs + PONG_SNR_WAIT_MS;

    Message m;
    m.id = nextId_++;
    m.kind = Message::Kind::Ping;
    m.from = from;
    m.to = settings_.callsign;
    m.seq = record.header.seq;
    m.time = record.header.time;
    m.atMs = nowMs;
    m.state = State::Queued;
    m.pingNumber = ping.number;
    m.mode = heardMode_;
    m.weHear = recentSnr(from, nowMs);
    due.row = m.id;
    messages_.push_back(std::move(m));
    trim();
    version_++;

    // The host's figure for the Ping's burst may be here already, or come
    // in a moment.
    if (std::optional<double> snr = recentSnr(from, nowMs))
        sendPong(due, snr, nowMs);
    else
        pongsDue_.push_back(due);
}

void BroadcastChat::sendPong(const PongDue& due, std::optional<double> snr, uint64_t nowMs)
{
    protocol::Pong p;
    p.to = due.to;
    p.number = due.number;
    p.snr = snr;
    // Back in the Ping's mode, so a Pong says the gear works both ways;
    // the group's when our host doesn't offer it.
    std::string mode = findMode(link_.modes(), due.mode).valid() ? due.mode : std::string();
    std::vector<uint8_t> frame = protocol::encodeFrame({numbering_.record(p, seconds(nowMs))});
    uint64_t burst = frame.empty() ? 0 : broadcast({frame}, mode, nowMs, "pong " + due.to);
    for (Message& m : messages_)
    {
        if (m.id != due.row) continue;
        m.burst = burst;
        m.mode = mode.empty() ? link_.groupMode() : mode;
        if (burst == 0) m.state = State::NotSent;
        version_++;
    }
}

void BroadcastChat::onPong(const protocol::Record& record, const protocol::Pong& pong, uint64_t nowMs)
{
    const std::string& from = record.header.callsign;
    if (settings_.callsign.empty() || pong.to != settings_.callsign) return;
    for (Message& m : messages_)
    {
        if (m.kind != Message::Kind::Ping || !m.ours || m.to != from || m.pingNumber != pong.number) continue;
        if (m.state == State::Acknowledged || m.state == State::Cancelled) continue;
        // Its own Sent may be on its way still: the Pong says it went.
        if (m.sentMs == 0) m.sentMs = nowMs;
        m.state = State::Acknowledged;
        m.unanswered = false;
        m.answeredMs = nowMs;
        m.theyHear = pong.snr;
        m.weHear = recentSnr(from, nowMs);
        ackHeard(m.id, nowMs);
        version_++;
    }
}

void BroadcastChat::plainHeard(const std::vector<uint8_t>& frame, const std::string& mode,
                               const std::optional<std::string>& from, uint64_t nowMs)
{
    text::PlainLines lines;
    lines.feed(frame, nowMs);
    lines.flush();
    bool named = lastCallMs_ != 0 && nowMs <= lastCallMs_ + PLAIN_CALL_MS;
    for (std::string& line : lines.take())
    {
        // The host named the burst's sender with the frames (Data2G PR
        // #512): no guessing from BCAST HEARD's timing. Empty when the
        // burst's control was lost, so unknown.
        if (from)
            addPlain(*from, line, mode, nowMs);
        else if (named)
            addPlain(lastCall_, line, mode, nowMs);
        else
            plainWaiting_.push_back({std::move(line), mode, nowMs});
    }
}

void BroadcastChat::heardCall(const std::string& call, uint64_t nowMs)
{
    if (call.empty()) return;
    lastCall_ = call;
    lastCallMs_ = nowMs;
    // Plain text that came just before the host named its sender.
    for (size_t i = 0; i < plainWaiting_.size();)
    {
        if (nowMs > plainWaiting_[i].atMs + PLAIN_CALL_MS)
        {
            i++;
            continue;
        }
        addPlain(call, plainWaiting_[i].text, plainWaiting_[i].mode, plainWaiting_[i].atMs);
        plainWaiting_.erase(plainWaiting_.begin() + (long)i);
    }
}

void BroadcastChat::addPlain(const std::string& from, const std::string& text, const std::string& mode,
                             uint64_t atMs)
{
    if (!from.empty() && from == settings_.callsign) return;
    Message m;
    m.id = nextId_++;
    m.from = from;
    m.text = text;
    m.plain = true;
    m.time = seconds(atMs);
    m.atMs = atMs;
    m.state = State::Heard;
    m.mode = mode;
    auto at = placeFor(m);
    if (log_ != nullptr) log_->added(m, at != messages_.end() ? at->id : 0);
    messages_.insert(at, std::move(m));
    trim();
    version_++;
}

void BroadcastChat::heardSnr(const std::string& call, double dB, uint64_t nowMs)
{
    snrs_[call] = {dB, nowMs};
    for (size_t i = 0; i < pongsDue_.size();)
    {
        if (pongsDue_[i].to != call)
        {
            i++;
            continue;
        }
        PongDue due = pongsDue_[i];
        pongsDue_.erase(pongsDue_.begin() + (long)i);
        sendPong(due, dB, nowMs);
    }
    // A figure that came just after its Pong (or its Ping) was taken.
    for (Message& m : messages_)
    {
        if (m.kind != Message::Kind::Ping || m.weHear) continue;
        bool pong = m.ours && m.to == call && m.state == State::Acknowledged
                    && nowMs <= m.answeredMs + PONG_SNR_WAIT_MS;
        bool ping = !m.ours && m.from == call && nowMs <= m.atMs + PONG_SNR_WAIT_MS;
        if (!pong && !ping) continue;
        m.weHear = dB;
        version_++;
    }
}

std::optional<double> BroadcastChat::recentSnr(const std::string& call, uint64_t nowMs) const
{
    auto it = snrs_.find(call);
    if (it == snrs_.end() || nowMs > it->second.second + SNR_SAME_BURST_MS) return std::nullopt;
    return it->second.first;
}

Message* BroadcastChat::findMine(uint64_t id)
{
    for (Message& m : messages_)
    {
        if (m.id == id) return m.ours ? &m : nullptr;
    }
    return nullptr;
}

Message* BroadcastChat::findMessage(uint64_t id)
{
    for (Message& m : messages_)
    {
        if (m.id == id) return &m;
    }
    return nullptr;
}

const Message* BroadcastChat::find(uint64_t id) const
{
    for (const Message& m : messages_)
    {
        if (m.id == id) return &m;
    }
    return nullptr;
}

bool BroadcastChat::cancel(uint64_t id)
{
    Message* m = findMine(id);
    if (m == nullptr || m->state != State::Queued) return false;
    uint64_t burst = m->burst;
    if (!link_.cancel(burst)) return false;
    reactionsSettled(burst, false, 0);
    for (Message& other : messages_)
    {
        if (!other.ours || other.burst != burst) continue;
        other.state = State::Cancelled;
        if (other.kind == Message::Kind::RollCall) other.roll = Message::Roll::Done;
        logState(other);
    }
    version_++;
    return true;
}

bool BroadcastChat::canResend(const Message& message) const
{
    if (message.kind != Message::Kind::Text || !message.ours) return false;
    // One from the log is rebuilt under its own callsign and number.
    if (message.past && (message.from != settings_.callsign || message.seq == 0)) return false;
    return message.state == State::Sent || message.state == State::NotSent || message.state == State::Cancelled
           || message.state == State::Acknowledged;
}

bool BroadcastChat::resend(uint64_t id, const std::string& mode, uint64_t nowMs)
{
    Message* m = findMine(id);
    if (m == nullptr || !canResend(*m)) return false;
    auto record = records_.find(id);
    if (record == records_.end())
    {
        if (!m->past) return false;
        // The same record as the first time: the same callsign, number,
        // time and text, so a station that heard it lists it once.
        protocol::Text t;
        t.text = m->text;
        t.to = m->to;
        t.ackWanted = m->ackWanted;
        t.edited = m->edited;
        protocol::Record r;
        r.body = t;
        r.header.callsign = m->from;
        r.header.seq = m->seq;
        r.header.time = m->time;
        record = records_.emplace(id, std::move(r)).first;
    }
    std::vector<uint8_t> frame = protocol::encodeFrame({record->second});
    if (frame.empty()) return false;
    m->state = State::Queued;
    m->mode = mode;
    m->burst = broadcast({frame}, mode, nowMs, link::snippet(m->to.empty() ? m->text : "@" + m->to + " " + m->text) + " again");
    if (onItems_ && m->burst != 0) onItems_({record->second}, m->burst, mode, nowMs);
    if (m->past)
    {
        // It goes again in this run, so this run's log has it.
        m->past = false;
        if (log_ != nullptr) log_->added(*m);
    }
    else
    {
        logState(*m);
    }
    version_++;
    return true;
}

uint64_t BroadcastChat::sendApps(const std::vector<protocol::App>& apps, const std::string& mode, uint64_t nowMs,
                                 const std::string& label, std::vector<uint32_t>* seqs,
                                 const link::HostLink::HandWindow* window)
{
    if (seqs != nullptr) seqs->assign(apps.size(), 0);
    if (settings_.callsign.empty() || apps.empty()) return 0;
    uint32_t time = seconds(nowMs);
    std::vector<protocol::Record> records;
    // Not ahead of a Hand window's record: the window is armed on the
    // burst's first frame, which the Hello could take alone (as with a
    // roll call, it rides in our next burst instead).
    bool hello = window == nullptr && helloDue(nowMs);
    if (hello) records.push_back(helloRecord(time));
    std::vector<protocol::Record> items;
    size_t coded = 0;
    for (size_t i = 0; i < apps.size(); i++)
    {
        // Only one that will code takes a number: a sealed one takes an
        // item's, and a seal would list a number that never went.
        protocol::Record r;
        r.body = apps[i];
        r.header.callsign = settings_.callsign;
        r.header.time = time;
        if (protocol::encodeRecord(r).empty()) continue;
        r = numbering_.record(apps[i], time);
        if (seqs != nullptr) (*seqs)[i] = r.header.seq;
        if (protocol::isItem(r)) items.push_back(r);
        records.push_back(std::move(r));
        coded++;
    }
    if (coded == 0) return 0;
    std::vector<std::vector<uint8_t>> frames = packFrames(records);
    if (frames.empty()) return 0;
    // A plugin can have its next message ready as its last goes, and the
    // far end its answer as soon as it hears that: without the gap both
    // keyed together, the far end's start unheard here while our host
    // listened again after transmitting (Spud's reports, 2026-12-03).
    // With a Hand window too: the window waits with it.
    uint64_t burst = broadcast(std::move(frames), mode, nowMs, label, window, true);
    if (burst != 0 && hello)
    {
        helloSent_ = true;
        helloMs_ = nowMs;
        helloBurst_ = burst;
    }
    if (onItems_ && burst != 0 && !items.empty()) onItems_(items, burst, mode, nowMs);
    return burst;
}

void BroadcastChat::noteNewer(const std::string& call, int version, uint64_t nowMs)
{
    // Once an hour a station: it may send many bursts we can't read.
    auto it = newerNotedMs_.find(call);
    if (it != newerNotedMs_.end() && nowMs - it->second < NEWER_NOTE_MS) return;
    newerNotedMs_[call] = nowMs;
    std::string text;
    if (call.empty())
        text = version > 0 ? subst(tr("A station is sending on D2G in a newer Data2G format (version {0}) that this "
                                      "data2g-host can't read. Update data2g-host to read it."),
                                   {std::to_string(version)})
                           : tr("A station is sending on D2G in a form this data2g-host can't read. Update "
                                "data2g-host to read it.");
    else
        text = version > 0 ? subst(tr("Sending on D2G in a newer Data2G format (version {0}) that this data2g-host "
                                      "can't read. Update data2g-host to read it."),
                                   {std::to_string(version)})
                           : tr("Sending on D2G in a form this data2g-host can't read. Update data2g-host to read it.");
    addNote(call, std::string(), text, std::string(), false, nowMs);
}

uint64_t BroadcastChat::addNote(const std::string& from, const std::string& to, const std::string& text,
                                const std::string& appName, bool ours, uint64_t nowMs, uint16_t app,
                                uint32_t appTime, std::vector<uint8_t> appData)
{
    Message m;
    m.id = nextId_++;
    m.kind = Message::Kind::Note;
    m.ours = ours;
    m.from = from;
    m.to = to;
    m.text = text;
    m.appName = appName;
    m.app = app;
    m.appTime = appTime;
    m.appData = std::move(appData);
    m.atMs = nowMs;
    m.time = seconds(nowMs);
    m.state = State::Heard;
    messages_.push_back(m);
    trim();
    version_++;
    return m.id;
}

bool BroadcastChat::setNote(uint64_t id, const std::string& text)
{
    for (Message& m : messages_)
    {
        if (m.id != id) continue;
        if (m.kind != Message::Kind::Note) return false;
        m.text = text;
        version_++;
        return true;
    }
    return false;
}

protocol::Record BroadcastChat::record(protocol::Body body, uint32_t time, uint32_t item)
{
    return numbering_.record(std::move(body), time, item);
}

uint64_t BroadcastChat::addFile(uint64_t file, bool ours, const std::string& from, const std::string& name,
                                uint64_t nowMs)
{
    Message m;
    m.id = nextId_++;
    m.ours = ours;
    m.from = from;
    m.text = name;
    m.time = seconds(nowMs);
    m.atMs = nowMs;
    m.state = State::Heard;
    m.kind = Message::Kind::File;
    m.file = file;
    if (log_ != nullptr) log_->added(m);
    messages_.push_back(std::move(m));
    trim();
    version_++;
    return messages_.back().id;
}

void BroadcastChat::fileEnded(uint64_t file, const std::string& outcome, const std::string& path, bool picture,
                              bool voice)
{
    if (file == 0) return;
    for (Message& m : messages_)
    {
        if (m.file != file) continue;
        m.picture = picture;
        m.voice = voice;
        if (log_ != nullptr) log_->fileEnded(m, outcome, path);
    }
}

std::vector<protocol::Record> BroadcastChat::onEvent(const Event& event, uint64_t nowMs)
{
    std::vector<protocol::Record> heard;
    switch (event.type)
    {
        case Event::Type::GroupOpen:
            // A fresh start with the host: the next message says hello,
            // and no Hand of ours waits there.
            helloSent_ = false;
            handSettled(Message::Answer::NotAnswered, tr("the link to data2g-host started again before it went"));
            break;
        case Event::Type::Burst:
        {
            if (event.burstState == BurstState::Sent || event.burstState == BurstState::NotSent)
                reactionsSettled(event.id, event.burstState == BurstState::Sent, nowMs);
            if (ackBursts_.count(event.id) != 0)
            {
                if (event.burstState == BurstState::Sent || event.burstState == BurstState::NotSent)
                    ackBursts_.erase(event.id);
                break;
            }
            for (Message& m : messages_)
            {
                // Ours, and the Pongs we answer pings with.
                if (m.burst != event.id || (!m.ours && m.kind != Message::Kind::Ping)) continue;
                if (m.state == State::Cancelled || m.state == State::Acknowledged) continue;
                State state = fromBurst(event.burstState);
                if (state == m.state) continue;
                m.state = state;
                if (state == State::Sent) m.aired = true;
                if (state == State::Sent && m.ackWanted) holdForAck(m, nowMs);
                if (m.kind == Message::Kind::RollCall && m.roll == Message::Roll::Calling)
                {
                    if (state == State::Sent && armed_.count(m.burst) != 0)
                    {
                        m.roll = Message::Roll::Listening;
                        // A call is Sent as it keys: its own length comes first.
                        m.windowEndMs = nowMs
                                        + (uint64_t)((ROLL_CALL_DELAY_S + link::HAND_SECONDS + link::HAND_SEARCH_S
                                                      + link::HAND_DELAY_MAX_S
                                                      + (m.rollByCall ? link::HAND_CALL_MAX_S : 0.0))
                                                     * 1000.0);
                    }
                    else if (state == State::Sent)
                    {
                        m.roll = Message::Roll::NoWindow;
                    }
                    else if (state == State::NotSent)
                    {
                        m.roll = Message::Roll::Done;
                    }
                    if (state == State::Sent || state == State::NotSent) armed_.erase(m.burst);
                }
                if (state == State::Sent && m.ours && m.kind == Message::Kind::Ping)
                {
                    m.sentMs = nowMs;
                    m.dueMs = nowMs + pongWaitMs(findMode(link_.modes(), m.mode, link_.groupMode()));
                    hold(m.id, m.dueMs, nowMs);
                }
                logState(m);
                version_++;
            }
            break;
        }
        case Event::Type::ModeUsed:
            for (Message& m : messages_)
            {
                if (m.ours && m.state == State::Sending)
                {
                    m.mode = event.text;
                    version_++;
                }
            }
            break;
        case Event::Type::HeardFrom:
            if (event.snr) heardSnr(event.text, *event.snr, nowMs);
            heardCall(event.text, nowMs);
            break;
        case Event::Type::Newer:
            noteNewer(event.text, event.count, nowMs);
            break;
        case Event::Type::Heard:
        {
            if (!protocol::decodeFrame(event.frame, heard) && heard.empty())
            {
                // Not Ragtime's: shown if it reads as text (issue #274).
                if (text::looksLikePlainText(event.frame))
                    plainHeard(event.frame, event.rxMode, event.rxFrom, nowMs);
                else
                    foreign_++;
            }
            // The rows it makes carry the gear it came in, when the host
            // says (Data2G PR #455).
            heardMode_ = event.rxMode;
            for (const protocol::Record& r : heard)
            {
                onRecord(r, nowMs);
                if (const protocol::RollCall* roll = r.as<protocol::RollCall>())
                    answerRollCall(r, *roll, event.handRef, nowMs);
            }
            heardMode_.clear();
            flushAcks(std::string(), nowMs);
            break;
        }
        case Event::Type::HandArmed:
            armed_.insert(event.id);
            break;
        case Event::Type::CallHeard:
            callHeard(event, nowMs);
            break;
        case Event::Type::HandSent:
        case Event::Type::HandDropped:
        case Event::Type::HandHeard:
        case Event::Type::HandShort:
        case Event::Type::HandEnd:
        case Event::Type::HandLost:
        case Event::Type::Refused:
            onHandEvent(event, nowMs);
            break;
        default:
            break;
    }
    return heard;
}

void BroadcastChat::onRebuilt(const protocol::Record& record, uint64_t nowMs)
{
    onRecord(record, nowMs);
    flushAcks(std::string(), nowMs);
}

void BroadcastChat::onRecord(const protocol::Record& record, uint64_t nowMs)
{
    const std::string& from = record.header.callsign;
    if (from.empty() || from == settings_.callsign) return;
    calls_.insert(from);
    Peer& peer = peers_[from];
    peer.lastMs = std::max(peer.lastMs, nowMs);
    if (const protocol::Hello* hello = record.as<protocol::Hello>()) peer.hearsCalls = hello->hearsCalls;

    // A station closing down or moving says so in the tab as well as in
    // the station list.
    if (const protocol::Status* status = record.as<protocol::Status>())
    {
        if (status->state == protocol::Status::State::Qrt)
            addNote(from, std::string(), tr("QRT, closing down"), std::string(), false, nowMs);
        else if (status->state == protocol::Status::State::Qsy)
        {
            const uint64_t id = addNote(from, std::string(),
                                        subst(tr("QSY to {0}"), {qsyWhere(status->qsyHz, status->qsyWidth)}),
                                        std::string(), false, nowMs);
            for (Message& m : messages_)
                if (m.id == id)
                {
                    m.qsyHz = status->qsyHz;
                    m.qsyWidth = status->qsyWidth;
                }
        }
        return;
    }

    if (const protocol::Text* text = record.as<protocol::Text>())
    {
        bool toMe = !settings_.callsign.empty() && text->to == settings_.callsign;
        // Asked again: our Ack went missing, so it goes again.
        if (toMe && text->ackWanted)
        {
            protocol::Ack ack;
            ack.to = from;
            ack.item = record.header.seq;
            acksDue_.push_back(numbering_.record(ack, seconds(nowMs)));
        }
        ItemKey key{from, record.header.seq, record.header.time};
        if (!seen_.insert(key).second)
        {
            // The same line again: a fix of it, or a copy.
            if (text->edited) onEdit(from, record, *text);
            return;
        }
        Message m;
        m.id = nextId_++;
        m.from = from;
        m.to = text->to;
        m.ackWanted = text->ackWanted;
        m.text = text->text;
        m.edited = text->edited;
        m.seq = record.header.seq;
        m.time = record.header.time;
        m.atMs = nowMs;
        m.state = State::Heard;
        m.mode = heardMode_;
        auto at = placeFor(m);
        if (log_ != nullptr) log_->added(m, at != messages_.end() ? at->id : 0);
        Message& line = *messages_.insert(at, std::move(m));
        // Reactions that came before it.
        for (auto e = early_.begin(); e != early_.end();)
        {
            if (e->first.first != from || e->first.second != line.seq)
            {
                ++e;
                continue;
            }
            if (protocol::setReaction(line.reactions, e->second.call, e->second.code) && log_ != nullptr)
                log_->reacted(line, e->second.call, e->second.code);
            e = early_.erase(e);
        }
        trim();
        version_++;
    }
    else if (const protocol::Reaction* reaction = record.as<protocol::Reaction>())
    {
        onReaction(from, *reaction, nowMs);
    }
    else if (const protocol::Ping* ping = record.as<protocol::Ping>())
    {
        onPing(record, *ping, nowMs);
    }
    else if (const protocol::Pong* pong = record.as<protocol::Pong>())
    {
        onPong(record, *pong, nowMs);
    }
    else if (const protocol::Ack* ack = record.as<protocol::Ack>())
    {
        if (ack->to != settings_.callsign) return;
        for (Message& m : messages_)
        {
            if (m.ours && !m.past && m.to == from && m.seq == ack->item && m.state != State::Acknowledged)
            {
                m.state = State::Acknowledged;
                ackHeard(m.id, nowMs);
                logState(m);
                version_++;
            }
        }
    }
}

void BroadcastChat::onEdit(const std::string& from, const protocol::Record& record, const protocol::Text& text)
{
    for (Message& m : messages_)
    {
        if (m.kind != Message::Kind::Text || m.ours || m.from != from || m.seq != record.header.seq
            || m.time != record.header.time)
            continue;
        // A copy of the fix we hold changes nothing; a later fix replaces
        // it (the seal's repairs bring the last one).
        if (m.edited && m.text == text.text && m.to == text.to && m.ackWanted == text.ackWanted) return;
        if (!m.edited) m.firstText = typedForm(m);
        m.edited = true;
        m.text = text.text;
        m.to = text.to;
        m.ackWanted = text.ackWanted;
        if (log_ != nullptr) log_->edited(m);
        version_++;
        return;
    }
}

std::string BroadcastChat::typedForm(const Message& m)
{
    return m.to.empty() ? m.text : "@" + m.to + " " + m.text;
}

bool BroadcastChat::editWaits(const Message& m) const
{
    return m.kind == Message::Kind::Text && m.ours && !m.past
           && (m.state == State::Sending || m.state == State::Held);
}

bool BroadcastChat::canEdit(const Message& m) const
{
    if (m.kind != Message::Kind::Text || !m.ours || m.past || m.seq == 0) return false;
    if (settings_.callsign.empty() || m.from != settings_.callsign) return false;
    if (records_.count(m.id) == 0) return false;
    switch (m.state)
    {
        case State::Queued:
        case State::Sent:
        case State::NotSent:
        case State::Cancelled:
        case State::Acknowledged:
            break;
        default:
            return false;
    }
    // Never on the air: nobody holds it, so nothing to keep.
    if (!m.aired) return true;
    return !draftCheck_ || draftCheck_(m.seq, m.time);
}

BroadcastChat::EditResult BroadcastChat::edit(uint64_t id, const std::string& typed, const std::string& mode,
                                              uint64_t nowMs)
{
    Message* m = findMine(id);
    if (m == nullptr) return EditResult::Final;
    if (editWaits(*m)) return EditResult::Busy;
    if (!canEdit(*m)) return EditResult::Final;
    if (blank(typed) || typed.size() > MAX_TYPED) return EditResult::Unchanged;

    std::string to, text = typed;
    std::string call, rest;
    if (addressee(typed, call, rest))
    {
        to = call;
        text = rest;
    }
    if (blank(text) || (text == m->text && to == m->to)) return EditResult::Unchanged;

    auto stored = records_.find(id);
    protocol::Record record = stored->second;
    protocol::Text t;
    t.text = text;
    t.to = to;
    t.ackWanted = !to.empty();
    // Heard already: the fix says so, and the seal will list it.
    t.edited = m->aired || m->edited;
    record.body = t;
    std::vector<uint8_t> frame = protocol::encodeFrame({record});
    if (frame.empty() || frame.size() > protocol::MAX_BROADCAST_FRAME) return EditResult::TooLong;

    uint64_t old = m->burst;
    bool queued = m->state == State::Queued;
    // Still ours (not yet the host's): its burst is made again with the fix.
    if (queued && !link_.cancel(old)) return EditResult::Busy;

    std::string before = typedForm(*m);
    stored->second = record;
    if (t.edited && !m->edited) m->firstText = before;
    m->edited = t.edited;
    m->text = text;
    m->to = to;
    m->ackWanted = t.ackWanted;
    if (log_ != nullptr) log_->edited(*m);

    std::vector<std::vector<uint8_t>> frames;
    std::vector<protocol::Record> items;
    std::vector<Message*> lines;
    std::string burstMode = mode;
    if (queued)
    {
        // The burst's lines go again, in their order, with the Hello it
        // carried, and its reactions wait to ride again.
        reactionsSettled(old, false, nowMs);
        burstMode = m->mode;
        for (Message& line : messages_)
        {
            if (!line.ours || line.burst != old || line.state != State::Queued) continue;
            auto r = records_.find(line.id);
            if (r == records_.end()) continue;
            lines.push_back(&line);
            items.push_back(r->second);
        }
        std::vector<protocol::Record> first;
        if (old != 0 && old == helloBurst_) first.push_back(helloRecord(seconds(nowMs)));
        for (size_t i = 0; i < items.size(); i++)
        {
            std::vector<protocol::Record> records = i == 0 ? first : std::vector<protocol::Record>();
            records.push_back(items[i]);
            std::vector<uint8_t> f = protocol::encodeFrame(records);
            if (f.size() > protocol::MAX_BROADCAST_FRAME && records.size() > 1)
            {
                frames.push_back(protocol::encodeFrame({records.front()}));
                f = protocol::encodeFrame({items[i]});
            }
            frames.push_back(std::move(f));
        }
    }
    else
    {
        lines.push_back(m);
        items.push_back(record);
        frames.push_back(std::move(frame));
    }

    uint64_t burst = broadcast(frames, burstMode, nowMs, link::snippet(typedForm(*m)) + (queued ? "" : " (fixed)"));
    if (queued && old == helloBurst_) helloBurst_ = burst;
    for (Message* line : lines)
    {
        line->burst = burst;
        line->mode = burstMode;
        line->state = burst != 0 ? State::Queued : State::NotSent;
        logState(*line);
    }
    if (onItems_ && burst != 0) onItems_(items, burst, burstMode, nowMs);
    version_++;
    return EditResult::Edited;
}

bool BroadcastChat::canReact(const Message& m) const
{
    return m.kind == Message::Kind::Text && !m.ours && m.seq != 0 && !m.from.empty() && !settings_.callsign.empty()
           && m.from != settings_.callsign;
}

bool BroadcastChat::react(uint64_t id, uint8_t code, uint64_t nowMs)
{
    Message* m = findMessage(id);
    if (m == nullptr || !canReact(*m) || protocol::reactionEntry(code) == nullptr) return false;
    if (code == (m->myWaiting != 0 ? m->myWaiting : m->myReaction)) return false;
    auto out = reactionsOut_.find(id);
    if (out != reactionsOut_.end() ? out->second == code : code == m->myReaction)
    {
        // Back to the one on the air, or going: nothing more need go.
        reactionsDue_.erase(id);
        m->myWaiting = out != reactionsOut_.end() ? code : 0;
        version_++;
        return true;
    }
    m->myWaiting = code;
    if (reactionsDue_.empty()) reactionsSinceMs_ = nowMs;
    reactionsDue_.insert(id);
    version_++;
    return true;
}

bool BroadcastChat::unreact(uint64_t id)
{
    Message* m = findMessage(id);
    if (m == nullptr || reactionsDue_.erase(id) == 0) return false;
    // One already with the host still goes.
    auto out = reactionsOut_.find(id);
    m->myWaiting = out != reactionsOut_.end() ? out->second : 0;
    version_++;
    return true;
}

std::vector<BroadcastChat::ReactionNote> BroadcastChat::takeReactionNotes()
{
    std::vector<ReactionNote> notes;
    notes.swap(reactionNotes_);
    return notes;
}

uint64_t BroadcastChat::broadcast(std::vector<std::vector<uint8_t>> frames, const std::string& mode, uint64_t nowMs,
                                  const std::string& label, const link::HostLink::HandWindow* window, bool yields)
{
    // Our reactions waiting, in frames of their own after the burst's: a
    // frame is cut where a codeword ends anyway, so they cost what they
    // weigh, about 21 bytes each.
    std::vector<std::pair<uint64_t, uint8_t>> taken;
    std::vector<protocol::Record> frame;
    size_t bytes = 1;
    uint32_t time = seconds(nowMs);
    for (uint64_t id : reactionsDue_)
    {
        const Message* m = findMessage(id);
        if (m == nullptr || m->myWaiting == 0) continue;
        protocol::Reaction r;
        r.to = m->from;
        r.item = m->seq;
        r.code = m->myWaiting;
        protocol::Record record = numbering_.record(r, time);
        size_t size = protocol::encodeRecord(record).size();
        if (size == 0) continue;
        if (!frame.empty() && bytes + size > protocol::MAX_BROADCAST_FRAME)
        {
            frames.push_back(protocol::encodeFrame(frame));
            frame.clear();
            bytes = 1;
        }
        frame.push_back(record);
        bytes += size;
        taken.emplace_back(id, r.code);
    }
    if (!frame.empty()) frames.push_back(protocol::encodeFrame(frame));
    frames.erase(std::remove_if(frames.begin(), frames.end(), [](const std::vector<uint8_t>& f) { return f.empty(); }),
                 frames.end());
    // Any left were for lines gone from the list.
    if (taken.empty()) reactionsDue_.clear();
    if (frames.empty()) return 0;

    std::string reactions = taken.size() == 1 ? std::string("reaction") : std::to_string(taken.size()) + " reactions";
    std::string what = taken.empty() ? label : label.empty() ? reactions : label + " + " + reactions;
    // A seal of ours rides last, when it fits (broadcast::Seals). If a
    // window it asked for can't be had, the burst goes as it was.
    std::vector<std::vector<uint8_t>> own;
    std::optional<link::HostLink::HandWindow> sealWindow;
    bool sealRode = false;
    if (sealRide_)
    {
        own = frames;
        sealRode = sealRide_(frames, mode, sealWindow, window != nullptr, nowMs);
    }
    const link::HostLink::HandWindow* w = window != nullptr ? window : sealWindow ? &*sealWindow : nullptr;
    std::string shown = sealRode ? what + ", sealed" : what;
    uint64_t burst = w != nullptr ? link_.broadcast(frames, mode, nowMs, shown, *w, yields)
                                  : link_.broadcast(frames, mode, nowMs, shown, yields);
    if (sealRode) sealRode_(burst);
    if (sealRode && burst == 0 && sealWindow) burst = link_.broadcast(own, mode, nowMs, what, yields);
    if (burst == 0 || taken.empty()) return burst;
    reactionBursts_[burst] = taken;
    for (const auto& t : taken) reactionsOut_[t.first] = t.second;
    reactionsDue_.clear();
    return burst;
}

void BroadcastChat::reactionsSettled(uint64_t burst, bool sent, uint64_t nowMs)
{
    auto it = reactionBursts_.find(burst);
    if (it == reactionBursts_.end()) return;
    std::vector<std::pair<uint64_t, uint8_t>> taken = std::move(it->second);
    reactionBursts_.erase(it);
    for (const auto& t : taken)
    {
        auto out = reactionsOut_.find(t.first);
        if (out != reactionsOut_.end() && out->second == t.second) reactionsOut_.erase(out);
        Message* m = findMessage(t.first);
        if (m == nullptr) continue;
        if (sent)
        {
            m->myReaction = t.second;
            if (m->myWaiting == t.second && reactionsDue_.count(t.first) == 0) m->myWaiting = 0;
            if (log_ != nullptr) log_->weReacted(*m, t.second);
        }
        else if (m->myWaiting == t.second && reactionsDue_.count(t.first) == 0)
        {
            // Not sent, or taken back with what it rode with: it waits
            // again, to ride with the next or go alone.
            if (reactionsDue_.empty()) reactionsSinceMs_ = nowMs;
            reactionsDue_.insert(t.first);
        }
    }
    version_++;
}

void BroadcastChat::onReaction(const std::string& from, const protocol::Reaction& reaction, uint64_t nowMs)
{
    for (auto it = messages_.rbegin(); it != messages_.rend(); ++it)
    {
        Message& m = *it;
        if (m.kind != Message::Kind::Text || m.seq == 0 || m.from != reaction.to || m.seq != reaction.item) continue;
        if (protocol::setReaction(m.reactions, from, reaction.code))
        {
            if (log_ != nullptr) log_->reacted(m, from, reaction.code);
            if (!settings_.callsign.empty() && m.from == settings_.callsign)
                reactionNotes_.push_back(ReactionNote{from, reaction.code, m.id});
            version_++;
        }
        // The station an @message went to reacting to it: it has the line,
        // as an Ack would say.
        if (m.ours && !m.past && m.ackWanted && m.to == from && m.state != State::Acknowledged
            && m.state != State::Cancelled)
        {
            m.state = State::Acknowledged;
            ackHeard(m.id, nowMs);
            logState(m);
            version_++;
        }
        return;
    }
    // Its line not heard yet (it may come repaired): kept for it.
    early_.push_back({{reaction.to, reaction.item}, protocol::Reacted{from, reaction.code}});
    while (early_.size() > MAX_EARLY_REACTIONS) early_.pop_front();
}

void BroadcastChat::flushAcks(const std::string& mode, uint64_t nowMs)
{
    if (acksDue_.empty()) return;
    std::vector<std::vector<uint8_t>> frames;
    std::vector<protocol::Record> frame;
    size_t bytes = 1;
    for (const protocol::Record& ack : acksDue_)
    {
        size_t size = protocol::encodeRecord(ack).size();
        if (!frame.empty() && bytes + size > protocol::MAX_BROADCAST_FRAME)
        {
            frames.push_back(protocol::encodeFrame(frame));
            frame.clear();
            bytes = 1;
        }
        frame.push_back(ack);
        bytes += size;
    }
    frames.push_back(protocol::encodeFrame(frame));
    const std::string label = acksDue_.size() == 1 ? std::string("ack") : std::to_string(acksDue_.size()) + " acks";
    acksDue_.clear();
    frames.erase(std::remove_if(frames.begin(), frames.end(), [](const std::vector<uint8_t>& f) { return f.empty(); }),
                 frames.end());
    uint64_t id = broadcast(frames, mode, nowMs, label);
    if (id != 0) ackBursts_.insert(id);
}

// Its Ack goes as soon as the station decodes it, in a burst of one
// codeword or so: a listening window's worth lets it in before a file's next
// burst. A mode we can't time holds nothing beyond the usual gap.
void BroadcastChat::holdForAck(const Message& m, uint64_t nowMs)
{
    link::ModeInfo info = findMode(link_.modes(), m.mode, link_.groupMode());
    if (!info.valid()) return;
    hold(m.id, nowMs + listeningWindowMs(info), nowMs);
}

void BroadcastChat::hold(uint64_t id, uint64_t untilMs, uint64_t nowMs)
{
    ackHolds_[id] = untilMs;
    uint64_t until = 0;
    for (auto it = ackHolds_.begin(); it != ackHolds_.end();)
    {
        if (it->second <= nowMs)
        {
            it = ackHolds_.erase(it);
            continue;
        }
        until = std::max(until, it->second);
        ++it;
    }
    link_.holdYielding(until, nowMs);
}

void BroadcastChat::ackHeard(uint64_t id, uint64_t nowMs)
{
    if (ackHolds_.erase(id) == 0) return;
    uint64_t until = 0;
    for (const auto& h : ackHolds_)
    {
        if (h.second > nowMs) until = std::max(until, h.second);
    }
    link_.holdYielding(until, nowMs);
}

void BroadcastChat::setLog(BroadcastLog* log, uint64_t nowMs)
{
    log_ = log;
    if (log_ == nullptr)
    {
        pages_ = history::Pages<Message>();
        return;
    }
    pages_ = log_->history();
    std::deque<Message> rows;
    std::vector<Message> page = pages_.older(HISTORY_PAGE);
    keepUnder(page);
    for (Message& m : page)
    {
        m.id = nextId_++;
        // Heard again (a station re-sending it), it isn't listed twice.
        if (m.kind == Message::Kind::Text && !m.ours) seen_.insert(ItemKey{m.from, m.seq, m.time});
        rows.push_back(std::move(m));
    }
    for (Message& m : messages_) rows.push_back(std::move(m));
    messages_ = std::move(rows);
    trim();
    log_->began(nowMs);
    for (const Message& m : messages_)
    {
        if (!m.past && m.kind != Message::Kind::Rule) log_->added(m);
    }
    version_++;
}

void BroadcastChat::keepUnder(std::vector<Message>& page)
{
    // A rule is never the list's first row: one heading the page goes
    // back, to end the page before it.
    size_t rules = 0;
    while (rules < page.size() && page[rules].kind == Message::Kind::Rule) rules++;
    if (rules == 0) return;
    pages_.giveBack(std::vector<Message>(page.begin(), page.begin() + (std::ptrdiff_t)rules));
    page.erase(page.begin(), page.begin() + (std::ptrdiff_t)rules);
}

size_t BroadcastChat::loadOlder()
{
    if (log_ == nullptr) return 0;
    std::vector<Message> page = pages_.older(HISTORY_PAGE);
    keepUnder(page);
    for (auto it = page.rbegin(); it != page.rend(); ++it)
    {
        it->id = nextId_++;
        if (it->kind == Message::Kind::Text && !it->ours) seen_.insert(ItemKey{it->from, it->seq, it->time});
        messages_.push_front(std::move(*it));
    }
    if (!page.empty()) version_++;
    return page.size();
}

size_t BroadcastChat::loadThrough(const std::function<bool(const Message&)>& match)
{
    for (size_t i = messages_.size(); i-- > 0;)
        if (match(messages_[i])) return i;
    for (;;)
    {
        holdHistory(true);
        size_t came = loadOlder();
        if (came == 0) return NOT_FOUND;
        for (size_t i = came; i-- > 0;)
            if (match(messages_[i])) return i;
    }
}

void BroadcastChat::holdHistory(bool hold)
{
    if (hold == holdingHistory_) return;
    holdingHistory_ = hold;
    if (hold) return;
    size_t before = messages_.size();
    trim();
    if (messages_.size() != before) version_++;
}

void BroadcastChat::closeLog(uint64_t nowMs)
{
    if (log_ == nullptr) return;
    log_->ended(nowMs);
    log_ = nullptr;
}

void BroadcastChat::logState(const Message& m)
{
    if (log_ != nullptr && !m.past) log_->settled(m);
}

std::deque<Message>::iterator BroadcastChat::placeFor(const Message& m)
{
    // Plain text has no numbers: it goes at the end, and is no mark for
    // the lines that have.
    if (m.plain) return messages_.end();
    // Numbers wrap after 0xFFFFFF: later means up to half the range on.
    auto later = [&m](const Message& o) {
        uint32_t ahead = (o.seq - m.seq) & 0xFFFFFF;
        return o.kind == Message::Kind::Text && !o.plain && !o.past && o.from == m.from && ahead != 0
               && ahead < 0x800000;
    };
    auto at = std::find_if(messages_.begin(), messages_.end(), later);
    if (at == messages_.end()) return at;
    // Up past the others' lines made after it, as far as the sender's
    // line before it, the rule, or the past.
    while (at != messages_.begin())
    {
        const Message& above = *std::prev(at);
        if (above.past || above.kind == Message::Kind::Rule || above.from == m.from || above.time <= m.time) break;
        --at;
    }
    return at;
}

void BroadcastChat::trim()
{
    // The oldest go back to the log's pages, to come again when scrolled
    // up to; a rule left first goes with them.
    std::vector<Message> dropped;
    while ((!holdingHistory_ && messages_.size() > MAX_MESSAGES)
           || (!messages_.empty() && messages_.front().kind == Message::Kind::Rule))
    {
        records_.erase(messages_.front().id);
        Message m = std::move(messages_.front());
        messages_.pop_front();
        m.past = true;
        // Notes aren't kept: scrolled back up to, they aren't there.
        if (m.kind != Message::Kind::Note) dropped.push_back(std::move(m));
    }
    if (log_ != nullptr && !dropped.empty()) pages_.giveBack(std::move(dropped));
}

} // namespace broadcast
} // namespace ragtime
