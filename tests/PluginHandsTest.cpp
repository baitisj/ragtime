// Plugins' Hands (docs/PLUGINS.md, "Hands"; docs/PROTOCOL.md, "Plugins'
// Hands"): the App record's window, the plugin's 63 bits, the Outbox's
// rules for a send asking for a window, and the Switchboard between the
// plugins and the host: a window opened after a plugin's message, the
// Hands heard in it handed to that plugin, and a plugin answering a window
// heard. The host is played by hand and the clock is simulated.
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "Check.h"
#include "ragtime/broadcast/BroadcastChat.h"
#include "ragtime/json/Json.h"
#include "ragtime/link/Data2GLink.h"
#include "ragtime/link/HostLink.h"
#include "ragtime/plugin/Link.h"
#include "ragtime/plugin/Outbox.h"
#include "ragtime/plugin/Room.h"
#include "ragtime/plugin/Switchboard.h"
#include "ragtime/protocol/Hands.h"
#include "ragtime/protocol/Records.h"

using namespace ragtime;
using namespace ragtime::plugin;
using link::HostLink;
using Type = HostLink::Event::Type;

namespace
{

const uint64_t T0 = 1792627200000; // 2026-10-22 00:00 UTC

struct Plugin
{
    std::vector<json::Value> got;
    std::function<std::string(const std::string&, uint16_t, uint32_t, int&)> raise;

    Link::Callbacks callbacks()
    {
        Link::Callbacks cb;
        cb.write = [this](const std::string& line) {
            json::Value v;
            CHECK(json::parse(line.substr(0, line.size() - 1), v, nullptr));
            got.push_back(v);
        };
        cb.requestCall = [](const std::string&, const std::string&) { return std::string(); };
        cb.chatNote = [](const std::string&, const std::string&, const std::string&) {};
        cb.menuChanged = []() {};
        cb.raiseHand = [this](const std::string& from, uint16_t round, uint32_t value, int& channel) {
            return raise ? raise(from, round, value, channel) : std::string("hands_unavailable");
        };
        return cb;
    }

    std::vector<const json::Value*> all(const std::string& name) const
    {
        std::vector<const json::Value*> out;
        for (const json::Value& v : got)
        {
            const std::string* m = v.stringAt("method");
            if (m != nullptr && *m == name) out.push_back(v.objectAt("params"));
        }
        return out;
    }

    // The answer to request id.
    const json::Value* answer(double id) const
    {
        for (const json::Value& v : got)
        {
            if (v.member("method") == nullptr && v.numberAt("id") && *v.numberAt("id") == id)
                return v.objectAt("result");
        }
        return nullptr;
    }
};

Manifest manifest(uint16_t app, bool hands)
{
    Manifest m;
    m.id = "poll";
    m.name = "Poll";
    m.version = "1.0";
    m.app = app;
    m.run = {"true"};
    m.hands = hands;
    return m;
}

Conditions up(bool hands = true)
{
    Conditions c;
    c.callsign = "AG7EW";
    c.hostUp = true;
    c.handsHere = hands;
    return c;
}

void start(Link& link, uint16_t app, uint64_t nowMs, const std::string& call = "AG7EW")
{
    link.setStation({call, "CN85pm"});
    Conditions c = up();
    c.callsign = call;
    link.setConditions(c, "", nowMs);
    link.onLine("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"hello\",\"params\":{\"api\":1,\"app\":" + std::to_string(app)
                    + "}}",
                nowMs);
    link.menuInvoked("new", "K7ABC", "stations", nowMs);
}

HostLink::Event event(Type type)
{
    HostLink::Event e;
    e.type = type;
    return e;
}

//-------------------------------------------------------------------------

void testRecordAndBits()
{
    // The window rides in the App record, after the notice, before the data.
    protocol::App a;
    a.app = 7;
    a.notice = "poll: lunch?";
    a.hands = protocol::AppHands{513, 50, 20};
    a.data = {1, 2, 3};
    protocol::Record r;
    r.header.callsign = "AG7EW";
    r.header.seq = 5;
    r.header.time = 1792627200;
    r.body = a;
    std::vector<uint8_t> coded = protocol::encodeRecord(r);
    CHECK(!coded.empty());
    protocol::Record back;
    const uint8_t* at = coded.data();
    CHECK(protocol::decodeRecord(at, coded.data() + coded.size(), back) == protocol::DecodeResult::Ok);
    const protocol::App* b = back.as<protocol::App>();
    CHECK(b != nullptr && b->hands && b->hands->round == 513 && b->hands->delayTenths == 50
          && b->hands->channels == 20 && b->notice == a.notice && b->data == a.data);

    // Never sealed, and never a round 0.
    a.sealed = true;
    r.body = a;
    CHECK(protocol::encodeRecord(r).empty());
    a.sealed = false;
    a.hands->round = 0;
    r.body = a;
    CHECK(protocol::encodeRecord(r).empty());

    // The 63 bits: version 2, the call, the plugin's 32.
    protocol::AppHand h;
    h.call = "W1AW";
    h.value = 0xDEADBEEF;
    uint64_t bits = protocol::packAppHand(h);
    CHECK(bits != 0 && (bits >> 63) == 0 && ((bits >> 60) & 7) == 2);
    std::optional<protocol::AppHand> u = protocol::unpackAppHand(bits);
    CHECK(u && u->call == "W1AW" && !u->hash && u->value == 0xDEADBEEF);
    // A call that isn't standard goes as its hash.
    h.call = "VE3/W1AW";
    u = protocol::unpackAppHand(protocol::packAppHand(h));
    CHECK(u && u->call.empty() && u->hash && *u->hash == protocol::handCallHash("VE3/W1AW"));
    // A roll call's Hand, or a repair's, is not a plugin's.
    protocol::HandCheckIn c;
    c.call = "W1AW";
    CHECK(!protocol::unpackAppHand(protocol::packHand(c)));
    CHECK(!protocol::unpackHand(protocol::packAppHand(h)));

    // Channels and tags differ by app and round, and from a roll call's.
    CHECK(protocol::appHandTag("AG7EW", 7, 513) != protocol::appHandTag("AG7EW", 8, 513)
          || protocol::appHandTag("AG7EW", 7, 513) != protocol::appHandTag("AG7EW", 7, 514));
    int ch = protocol::appHandChannel("W1AW", 7, 513, 20);
    CHECK(ch >= 0 && ch < 20);
    CHECK(protocol::appHandChannelFits("W1AW", 7, 513, ch, 40));
    CHECK(protocol::appHandChannelFits("W1AW", 7, 513, protocol::appHandChannel("W1AW", 7, 513, 8), 40));
    // Fixed vectors, the same in the Python package's tests
    // (test_plugin.py, Hands.test_channels_follow_the_core).
    CHECK_EQ(protocol::appHandChannel("K7ABC", 0xF000, 1, 8), 7);
    CHECK_EQ(protocol::appHandChannel("K7ABC", 0xF000, 1, 20), 15);
    CHECK_EQ(protocol::appHandChannel("K7ABC", 0xF000, 1, 40), 15);
    CHECK_EQ(protocol::appHandTag("AG7EW", 0xF000, 1), 45);
    CHECK_EQ(protocol::appHandChannel("VE3XYZ", 3, 513, 40), 36);
    CHECK_EQ(protocol::appHandTag("VE3XYZ", 3, 513), 218);
}

void testOutboxRules()
{
    uint64_t now = T0;
    Outbox box;
    box.setAirtime([](size_t) { return 2.0; });
    box.operatorActive(now);
    Send s;
    s.data = {1};
    s.hands = HandsAsk{};

    // Not allowed, no Hands here, in a ragchew, sealed, numbers out of range.
    CHECK(box.submit(s, up(), now).reason == Reason::NoHands);
    box.setHands(true);
    Submitted r = box.submit(s, up(false), now);
    CHECK(r.reason == Reason::HandsUnavailable && r.retry == Retry::WhenReady);
    Send bad = s;
    bad.path = Path::Session;
    Conditions session = up();
    session.sessionUp = true;
    session.partner = "W1AW";
    CHECK(box.submit(bad, session, now).reason == Reason::BadHands);
    bad = s;
    bad.sealed = true;
    CHECK(box.submit(bad, up(), now).reason == Reason::BadHands);
    bad = s;
    bad.hands->delayS = 2.0;
    CHECK(box.submit(bad, up(), now).reason == Reason::BadHands);
    bad.hands->delayS = 25.0;
    CHECK(box.submit(bad, up(), now).reason == Reason::BadHands);
    bad = s;
    bad.hands->channels = 12;
    CHECK(box.submit(bad, up(), now).reason == Reason::BadHands);
    // Four bytes less room for the window's fields.
    bad = s;
    bad.data.assign(MIN_BROADCAST_ROOM - HANDS_FIELDS + 1, 7);
    CHECK(box.submit(bad, up(), now).reason == Reason::TooBig);

    // Accepted: it waits while no window can be had, and holds what
    // comes after it.
    Send plain;
    plain.data = {2};
    CHECK(box.submit(s, up(), now).state == SendState::Accepted);
    CHECK(box.submit(plain, up(), now).state == SendState::Accepted);
    CHECK(box.release(up(), now, false, false).empty());
    // Riding along never takes it.
    for (const Release& x : box.release(up(), now, true, true)) CHECK(!x.send.hands);
    // A window free: it goes, and its window is paid for as airtime.
    std::vector<Release> out = box.release(up(), now, false, true);
    CHECK(out.size() == 1 && out[0].send.hands);
    double window = handsWindowSeconds(HandsAsk{});
    CHECK(window > 16.0 && window < 18.0);
    CHECK(box.secondsLeft(now) <= box.limits().seconds - 2.0 - window - 2.0 + 0.001);

    // Two asking for windows: one at a time.
    Outbox two;
    two.setHands(true);
    two.operatorActive(now);
    CHECK(two.submit(s, up(), now).state == SendState::Accepted);
    CHECK(two.submit(s, up(), now).state == SendState::Accepted);
    CHECK_EQ(two.release(up(), now, false, true).size(), (size_t)1);
}

// A Switchboard on a pretend host.
struct Air
{
    std::vector<protocol::App> listened;
    std::vector<Switchboard::Air::Window> windows;
    bool free = true;
    struct Raised
    {
        int ref, tag;
        double delayS;
        int channel;
        uint64_t payload;
    };
    std::vector<Raised> raised;
    std::string raiseWhy;
    uint64_t nextBurst = 100;

    Switchboard::Air air()
    {
        Switchboard::Air a;
        a.broadcast = [this](const std::vector<protocol::App>&, const std::string&, uint64_t, std::vector<uint32_t>& seqs) {
            seqs.clear();
            return nextBurst++;
        };
        a.listen = [this](const protocol::App& app, const std::string&, uint64_t, const Switchboard::Air::Window& w) {
            listened.push_back(app);
            windows.push_back(w);
            return nextBurst++;
        };
        a.windowFree = [this](uint64_t) { return free; };
        a.handChannels = []() { return 40; };
        a.raise = [this](int ref, int tag, double delayS, int channel, uint64_t payload, uint64_t) {
            if (!raiseWhy.empty()) return raiseWhy;
            raised.push_back({ref, tag, delayS, channel, payload});
            return std::string();
        };
        a.findCall = [](uint32_t hash) {
            return hash == protocol::handCallHash("VE3/K7ABC") ? std::string("VE3/K7ABC") : std::string();
        };
        return a;
    }
};

void testOurWindow()
{
    uint64_t now = T0;
    Air pretend;
    pretend.free = false;
    Switchboard board(pretend.air());
    board.setCallsign("AG7EW");
    Plugin p;
    Link link(manifest(7, true), p.callbacks());
    board.add(&link);
    link.setHands(true);
    start(link, 7, now);
    link.outbox().setAirtime([](size_t) { return 2.0; });
    // The hello's answer says it may.
    CHECK(p.answer(1) != nullptr && p.answer(1)->member("hands") && p.answer(1)->member("hands")->boolean);

    link.onLine(R"({"jsonrpc":"2.0","id":2,"method":"send","params":{"path":"broadcast","data":"AQ==","hands":{"delay_s":6,"channels":20}}})",
                now);
    const json::Value* a = p.answer(2);
    CHECK(a != nullptr && *a->stringAt("state") == "accepted");
    // A roll call's window is open: it waits.
    board.pump(now);
    CHECK(pretend.listened.empty());
    pretend.free = true;
    board.pump(now + 1000);
    CHECK_EQ(pretend.listened.size(), (size_t)1);
    CHECK(board.windowOpen());
    uint16_t round = 0;
    if (pretend.listened.size() == 1)
    {
        const protocol::App& app = pretend.listened[0];
        CHECK(app.hands && app.hands->delayTenths == 60 && app.hands->channels == 20 && app.hands->round != 0);
        round = app.hands ? app.hands->round : 0;
        CHECK(pretend.windows[0].channels == 20 && pretend.windows[0].delayS == 6.0
              && pretend.windows[0].tag == protocol::appHandTag("AG7EW", 7, round));
    }
    // One window at a time.
    link.onLine(R"({"jsonrpc":"2.0","id":3,"method":"send","params":{"path":"broadcast","data":"Ag==","hands":{}}})",
                now + 1000);
    board.pump(now + 1500);
    CHECK_EQ(pretend.listened.size(), (size_t)1);

    // The host arms it, the burst goes, and Hands come.
    HostLink::Event armed = event(Type::HandArmed);
    armed.id = 100;
    board.onEvent(armed, now + 1600);
    board.burstSettled(100, true, (uint32_t)((now + 4000) / 1000), now + 4000);
    auto hand = [&](const std::string& call, uint32_t value, int channel) {
        protocol::AppHand h;
        h.call = call;
        h.value = value;
        HostLink::Event e = event(Type::HandHeard);
        e.handPayload = protocol::packAppHand(h);
        e.number = channel;
        e.snr = -14.0;
        e.value = 220;
        return e;
    };
    int w1aw = protocol::appHandChannel("W1AW", 7, round, 20);
    board.onEvent(hand("W1AW", 3, w1aw), now + 20000);
    board.onEvent(hand("W1AW", 3, w1aw), now + 20000);                  // twice: once
    board.onEvent(hand("KC2G", 1, (protocol::appHandChannel("KC2G", 7, round, 20) + 1) % 20), now + 20000);  // wrong channel
    board.onEvent(hand("VE3/K7ABC", 5, protocol::appHandChannel("VE3/K7ABC", 7, round, 8)), now + 20000);
    protocol::HandCheckIn rollCall;
    rollCall.call = "N0CALL";
    HostLink::Event other = event(Type::HandHeard);
    other.handPayload = protocol::packHand(rollCall);
    board.onEvent(other, now + 20000);                                  // not a plugin's
    board.onEvent(event(Type::HandEnd), now + 21000);
    CHECK(!board.windowOpen());

    std::vector<const json::Value*> heard = p.all("hands.heard");
    CHECK_EQ(heard.size(), (size_t)2);
    if (heard.size() == 2)
    {
        CHECK(*heard[0]->stringAt("from") == "W1AW" && *heard[0]->numberAt("value") == 3
              && *heard[0]->numberAt("snr") == -14.0 && *heard[0]->numberAt("late_ms") == 220
              && *heard[0]->numberAt("id") == 1 && *heard[0]->numberAt("round") == round);
        CHECK(*heard[1]->stringAt("from") == "VE3/K7ABC" && *heard[1]->numberAt("value") == 5);
    }
    std::vector<const json::Value*> ended = p.all("hands.end");
    CHECK(ended.size() == 1 && *ended[0]->stringAt("outcome") == "done" && *ended[0]->numberAt("heard") == 2);

    // The next goes now, and its window is refused: no_window.
    board.pump(now + 40000);
    CHECK_EQ(pretend.listened.size(), (size_t)2);
    HostLink::Event refused = event(Type::Refused);
    refused.text = "HAND LISTEN 5.000 9 0001 0";
    board.onEvent(refused, now + 40100);
    ended = p.all("hands.end");
    CHECK(ended.size() == 2 && *ended[1]->stringAt("outcome") == "no_window");
}

void testTheirWindow()
{
    uint64_t now = T0;
    Air pretend;
    Switchboard board(pretend.air());
    board.setCallsign("W1AW");
    Plugin p;
    Link link(manifest(7, true), p.callbacks());
    p.raise = [&](const std::string& from, uint16_t round, uint32_t value, int& channel) {
        return board.raise(&link, from, round, value, now + 1500, channel);
    };
    board.add(&link);
    start(link, 7, now, "W1AW");
    link.setHands(true);

    protocol::App a;
    a.app = 7;
    a.hands = protocol::AppHands{4242, 50, 40};
    a.data = {9};
    protocol::Record r;
    r.header.callsign = "AG7EW";
    r.header.time = (uint32_t)(now / 1000);
    r.body = a;
    link::HandRef ref;
    ref.id = 17;
    board.heard(Path::Broadcast, r, (uint32_t)(now / 1000), -9.0, "CN85", now, false, ref);
    std::vector<const json::Value*> msgs = p.all("message");
    CHECK_EQ(msgs.size(), (size_t)1);
    const json::Value* w = msgs.empty() ? nullptr : msgs[0]->objectAt("hands");
    CHECK(w != nullptr && *w->numberAt("round") == 4242 && *w->numberAt("delay_s") == 5.0
          && w->member("can_raise")->boolean && *w->numberAt("raise_within_s") == 4.0);

    // The plugin raises its hand: our call and its 32 bits, in our channel,
    // under the caller's tag.
    link.onLine(R"({"jsonrpc":"2.0","id":5,"method":"hands.raise","params":{"from":"AG7EW","round":4242,"value":4294967295}})",
                now + 1500);
    const json::Value* ans = p.answer(5);
    CHECK(ans != nullptr && *ans->stringAt("state") == "waiting");
    CHECK_EQ(pretend.raised.size(), (size_t)1);
    if (pretend.raised.size() == 1)
    {
        const Air::Raised& x = pretend.raised[0];
        CHECK(x.ref == 17 && x.delayS == 5.0 && x.tag == protocol::appHandTag("AG7EW", 7, 4242)
              && x.channel == protocol::appHandChannel("W1AW", 7, 4242, 40));
        std::optional<protocol::AppHand> h = protocol::unpackAppHand(x.payload);
        CHECK(h && h->call == "W1AW" && h->value == 0xFFFFFFFFu);
    }
    CHECK(board.handWaiting());
    board.onEvent(event(Type::HandSent), now + 5000);
    CHECK(!board.handWaiting());
    std::vector<const json::Value*> raised = p.all("hands.raised");
    CHECK(raised.size() == 1 && *raised[0]->stringAt("state") == "sent" && *raised[0]->stringAt("from") == "AG7EW");

    // Once a window; none for a window never heard; a value too big.
    link.onLine(R"({"jsonrpc":"2.0","id":6,"method":"hands.raise","params":{"from":"AG7EW","round":4242,"value":1}})",
                now + 1600);
    CHECK(p.answer(6) != nullptr && *p.answer(6)->stringAt("reason") == "raised");
    link.onLine(R"({"jsonrpc":"2.0","id":7,"method":"hands.raise","params":{"from":"AG7EW","round":4243,"value":1}})",
                now + 1600);
    CHECK(p.answer(7) != nullptr && *p.answer(7)->stringAt("reason") == "no_window");
    link.onLine(R"({"jsonrpc":"2.0","id":8,"method":"hands.raise","params":{"from":"AG7EW","round":4242,"value":4294967296}})",
                now + 1600);
    CHECK(p.answer(8) == nullptr);   // refused as bad params, with an error

    // Too late, and a window that came with no reference.
    a.hands->round = 4300;
    r.body = a;
    board.heard(Path::Broadcast, r, (uint32_t)(now / 1000), -9.0, "CN85", now - 10000, false, ref);
    link.onLine(R"({"jsonrpc":"2.0","id":9,"method":"hands.raise","params":{"from":"AG7EW","round":4300,"value":1}})",
                now + 1600);
    CHECK(p.answer(9) != nullptr && *p.answer(9)->stringAt("reason") == "too_late");
    a.hands->round = 4301;
    r.header.time++;
    r.body = a;
    board.heard(Path::Broadcast, r, (uint32_t)(now / 1000), -9.0, "CN85", now + 1000, false, std::nullopt);
    msgs = p.all("message");
    w = msgs.empty() ? nullptr : msgs.back()->objectAt("hands");
    CHECK(w != nullptr && !w->member("can_raise")->boolean && *w->stringAt("why") == "no_reference");

    // A plugin that may not: the window shows, but it can't raise.
    link.setHands(false);
    link.onLine(R"({"jsonrpc":"2.0","id":10,"method":"hands.raise","params":{"from":"AG7EW","round":4301,"value":1}})",
                now + 1600);
    CHECK(p.answer(10) != nullptr && *p.answer(10)->stringAt("reason") == "no_hands");
    // Its manifest doesn't ask: setHands can't turn it on.
    Plugin q;
    Link other(manifest(7, false), q.callbacks());
    start(other, 7, now, "W1AW");
    other.setHands(true);
    CHECK(!other.hands());
}

void testChatWindow()
{
    // BroadcastChat sends a plugin's record with its window armed first,
    // and a roll call waits while a plugin's window is open.
    uint64_t now = T0;
    HostLink host({"AG7EW", true, false});
    host.commandUp(now);
    std::string open = "OK\rOK\rWRONG\rWRONG\rOK\rOK\rBCAST PORT 2\rOK\rREF 1 1.00 0.0 0.0\r";
    host.commandBytes(open.data(), open.size(), now);
    host.takeKissOutput();
    host.takeCommandOutput();
    host.takeEvents();
    CHECK(host.handsSeen());
    broadcast::BroadcastChat chat(host);
    broadcast::BroadcastChat::Settings s;
    s.callsign = "AG7EW";
    chat.setSettings(s, 0);
    bool open_ = false;
    chat.setPluginHands([]() { return false; }, [&]() { return open_; });

    protocol::App a;
    a.app = 7;
    a.hands = protocol::AppHands{99, 50, 40};
    a.data = {1};
    HostLink::HandWindow window;
    window.delayS = 5.0;
    window.tag = protocol::appHandTag("AG7EW", 7, 99);
    for (int c = 0; c < 40; c++) window.channels.push_back(c);
    std::vector<uint32_t> seqs;
    uint64_t burst = chat.sendApps({a}, "", now, "Poll, Hands", &seqs, &window);
    CHECK(burst != 0);
    std::string out = host.takeCommandOutput();
    CHECK(out.find("HAND LISTEN 5.000 ") != std::string::npos);
    CHECK(host.windowBusy());
    open_ = true;
    CHECK(!chat.canCallRoll());
    CHECK(chat.whyNoRollCall() == "a plugin's Hand window is open");
}

} // namespace

int main()
{
    testRecordAndBits();
    testOutboxRules();
    testOurWindow();
    testTheirWindow();
    testChatWindow();
    return ragtime_test::finish();
}
