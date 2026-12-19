// Plugins on the air: App records through BroadcastChat (one burst, after
// a Hello naming the apps), through SessionChat (into the stream, then
// transmitted and delivered by the BUFFER count), and the Switchboard
// between them and the plugins' Links: sends let go and settled, records
// heard handed to their plugin once, notices shown with the plugin or
// without, and a record that asks for its plugin held while it starts.
// The host is played by hand and the clock is simulated.
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "Check.h"
#include "ragtime/broadcast/BroadcastChat.h"
#include "ragtime/broadcast/Seals.h"
#include "ragtime/json/Json.h"
#include "ragtime/link/Data2GLink.h"
#include "ragtime/link/HostLink.h"
#include "ragtime/plugin/Link.h"
#include "ragtime/plugin/Switchboard.h"
#include "ragtime/protocol/Records.h"
#include "ragtime/protocol/Stream.h"
#include "ragtime/session/SessionChat.h"

using namespace ragtime;
using namespace ragtime::plugin;
using link::HostLink;
using session::SessionChat;

namespace
{

const uint64_t T0 = 1792627200000; // 2026-10-22 00:00 UTC

// A pretend plugin: what Ragtime wrote it, as JSON.
struct Plugin
{
    std::vector<json::Value> got;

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

    // The states the message went through, in order.
    std::vector<std::string> states(double id) const
    {
        std::vector<std::string> out;
        for (const json::Value* p : all("send.state"))
        {
            if (p != nullptr && p->numberAt("id") && *p->numberAt("id") == id) out.push_back(*p->stringAt("state"));
        }
        return out;
    }
};

Manifest manifest(uint16_t app, const std::string& name)
{
    Manifest m;
    m.id = "x";
    m.name = name;
    m.version = "1.0";
    m.app = app;
    m.run = {"true"};
    return m;
}

Conditions up(bool session = false)
{
    Conditions c;
    c.callsign = "AG7EW";
    c.hostUp = true;
    c.sessionUp = session;
    if (session) c.partner = "W1AW";
    return c;
}

// The plugin says hello and the operator uses it, so it may send.
// (Its answer to hello is the first line it got.)
void start(Link& link, uint16_t app, uint64_t nowMs, bool session = false)
{
    link.setStation({"AG7EW", "CN85pm"});
    link.setConditions(up(session), "", nowMs);
    link.onLine("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"hello\",\"params\":{\"api\":1,\"app\":" + std::to_string(app)
                    + "}}",
                nowMs);
    link.menuInvoked("new", "K7ABC", "stations", nowMs);
}

// The frames HostLink handed the host's KISS port, each with its tag.
struct Kiss
{
    std::vector<std::vector<protocol::Record>> frames;
    std::vector<uint16_t> tags;
};

Kiss kissOut(HostLink& link)
{
    Kiss k;
    std::vector<uint8_t> out = link.takeKissOutput();
    link::KissDecoder decoder;
    std::vector<link::KissFrame> frames;
    decoder.feed(out.data(), out.size(), frames);
    for (const link::KissFrame& f : frames)
    {
        if (f.payload.size() < 2) continue;
        std::vector<protocol::Record> records;
        protocol::decodeFrame(f.payload.data() + 2, f.payload.size() - 2, records);
        k.frames.push_back(records);
        k.tags.push_back((uint16_t)((f.payload[0] << 8) | f.payload[1]));
    }
    return k;
}

//-------------------------------------------------------------------------

void testAppsOnTheGroup()
{
    uint64_t now = T0;
    HostLink host({"AG7EW", true, false});
    host.commandUp(now);
    std::string open = "OK\rOK\rWRONG\rWRONG\rOK\rOK\rBCAST PORT 2\rOK\r";
    host.commandBytes(open.data(), open.size(), now);
    host.takeKissOutput();
    broadcast::BroadcastChat chat(host);
    broadcast::BroadcastChat::Settings s;
    s.callsign = "AG7EW";
    s.apps = {4};
    chat.setSettings(s, 0);

    std::vector<Notice> notices;
    std::vector<std::string> labels;
    Switchboard::Air air;
    air.broadcast = [&](const std::vector<protocol::App>& apps, const std::string& label, uint64_t nowMs,
                        std::vector<uint32_t>& seqs) {
        labels.push_back(label);
        return chat.sendApps(apps, "", nowMs, label, &seqs);
    };
    air.notice = [&](const Notice& n) { notices.push_back(n); };
    Switchboard board(air);
    board.setCallsign("AG7EW");

    Plugin p;
    Link link(manifest(4, "Tic-tac-toe"), p.callbacks());
    board.add(&link);
    start(link, 4, now);
    link.outbox().setAirtime([](size_t) { return 2.0; });   // a fast gear

    link.onLine(R"({"jsonrpc":"2.0","id":2,"method":"send","params":{"path":"broadcast","to":"K7ABC","data":"AQID","notice":"invites K7ABC to tic-tac-toe","start":true}})",
                now);
    board.pump(now);
    CHECK_EQ(board.onTheirWay(), (size_t)1);
    CHECK(labels.size() == 1 && labels[0] == "Tic-tac-toe");
    CHECK(notices.size() == 1 && notices[0].ours && notices[0].from == "AG7EW" && notices[0].to == "K7ABC"
          && notices[0].text == "invites K7ABC to tic-tac-toe" && notices[0].path == Path::Broadcast);
    // The notice keeps what it came with, for notice.opened when its name is clicked.
    CHECK(notices.size() == 1 && notices[0].app == 4 && notices[0].time == (uint32_t)(now / 1000)
          && notices[0].data == std::vector<uint8_t>({1, 2, 3}));

    // On the air: a Hello naming the app first, then the App record.
    Kiss k = kissOut(host);
    uint32_t made = 0;
    CHECK_EQ(k.frames.size(), (size_t)1);
    if (k.frames.size() == 1)
    {
        const auto& f = k.frames[0];
        CHECK_EQ(f.size(), (size_t)2);
        const protocol::Hello* hello = f.size() == 2 ? f[0].as<protocol::Hello>() : nullptr;
        CHECK(hello != nullptr && hello->apps == std::vector<uint16_t>{4});
        const protocol::App* app = f.size() == 2 ? f[1].as<protocol::App>() : nullptr;
        CHECK(app != nullptr);
        if (app != nullptr)
        {
            CHECK_EQ(app->app, (uint16_t)4);
            CHECK_EQ(app->to, std::string("K7ABC"));
            CHECK(app->start);
            CHECK(app->data == std::vector<uint8_t>({1, 2, 3}));
            CHECK_EQ(f[1].header.callsign, std::string("AG7EW"));
            made = f[1].header.time;
        }
    }

    // The host sends it: transmitted.
    std::vector<uint8_t> ack = link::kissEncodeAckMode(2, k.tags.empty() ? 0 : k.tags[0], {});
    host.kissBytes(ack.data(), ack.size(), now + 2000);
    for (const HostLink::Event& e : host.takeEvents())
    {
        chat.onEvent(e, now + 2000);
        if (e.type == HostLink::Event::Type::Burst
            && (e.burstState == HostLink::BurstState::Sent || e.burstState == HostLink::BurstState::NotSent))
            board.burstSettled(e.id, e.burstState == HostLink::BurstState::Sent, (uint32_t)((now + 2000) / 1000),
                               now + 2000);
    }
    std::vector<std::string> states = p.states(1);
    CHECK(!states.empty() && states.back() == "transmitted");
    CHECK_EQ(board.onTheirWay(), (size_t)0);
    // It says the record's header time, which the far end hears as `time`.
    const json::Value* settled = p.all("send.state").back();
    CHECK(made != 0 && settled->numberAt("made") && *settled->numberAt("made") == (double)made);

    // A burst the host never takes: not_sent, and the airtime given back.
    link.onLine(R"({"jsonrpc":"2.0","id":3,"method":"send","params":{"path":"broadcast","data":"BAU="}})", now + 40000);
    board.pump(now + 40000);
    CHECK_EQ(board.onTheirWay(), (size_t)1);
    CHECK_EQ(kissOut(host).frames.size(), (size_t)1);
    host.tick(now + 40000 + HostLink::NOT_SENT_MS + 1000);
    for (const HostLink::Event& e : host.takeEvents())
    {
        if (e.type == HostLink::Event::Type::Burst && e.burstState == HostLink::BurstState::NotSent)
            board.burstSettled(e.id, false, 0, now + 220000);
    }
    states = p.states(2);
    CHECK(!states.empty() && states.back() == "rejected");
    const json::Value* last = p.all("send.state").back();
    CHECK(last != nullptr && *last->stringAt("reason") == "not_sent" && *last->stringAt("retry") == "when_ready");
}

void testHearingApps()
{
    uint64_t now = T0;
    std::vector<Notice> notices;
    std::vector<uint16_t> starts;
    bool canStart = true;
    Switchboard::Air air;
    air.notice = [&](const Notice& n) { notices.push_back(n); };
    air.startWanted = [&](uint16_t app) {
        starts.push_back(app);
        return canStart;
    };
    Switchboard board(air);
    board.setCallsign("AG7EW");

    Plugin p;
    Link link(manifest(4, "Tic-tac-toe"), p.callbacks());
    board.add(&link);
    start(link, 4, now);

    protocol::Numbering theirs("K7ABC");
    protocol::App app;
    app.app = 4;
    app.to = "AG7EW";
    app.notice = "invites AG7EW to tic-tac-toe";
    app.data = {9, 8};
    protocol::Record r = theirs.record(app, (uint32_t)(now / 1000));
    board.heard(Path::Broadcast, r, (uint32_t)(now / 1000), 3.5, "FN31", now);
    board.heard(Path::Broadcast, r, (uint32_t)(now / 1000) + 5, 3.5, "FN31", now + 5000);  // again
    std::vector<const json::Value*> heard = p.all("message");
    CHECK_EQ(heard.size(), (size_t)1);
    if (heard.size() == 1)
    {
        CHECK_EQ(*heard[0]->stringAt("from"), std::string("K7ABC"));
        CHECK(*heard[0]->boolAt("for_me"));
        CHECK_EQ(*heard[0]->stringAt("data"), std::string("CQg="));
        CHECK_EQ(*heard[0]->numberAt("snr"), 3.5);
        CHECK_EQ(*heard[0]->stringAt("locator"), std::string("FN31"));
    }
    CHECK_EQ(notices.size(), (size_t)1);
    if (!notices.empty())
        CHECK(!notices[0].ours && notices[0].from == "K7ABC" && notices[0].name == "Tic-tac-toe"
              && notices[0].text == "invites AG7EW to tic-tac-toe");
    if (!notices.empty())
    {
        CHECK(notices[0].app == 4 && notices[0].time == r.header.time
              && notices[0].data == std::vector<uint8_t>({9, 8}));
        // Its name clicked: the plugin hears notice.opened with the message's bytes.
        const Notice& n = notices[0];
        link.noticeOpened(n.path, n.from, n.to, n.text, n.time, n.data, n.ours, now + 6000);
        std::vector<const json::Value*> opened = p.all("notice.opened");
        CHECK_EQ(opened.size(), (size_t)1);
        if (opened.size() == 1)
        {
            CHECK_EQ(*opened[0]->stringAt("path"), std::string("broadcast"));
            CHECK_EQ(*opened[0]->stringAt("from"), std::string("K7ABC"));
            CHECK_EQ(*opened[0]->stringAt("to"), std::string("AG7EW"));
            CHECK_EQ(*opened[0]->stringAt("notice"), std::string("invites AG7EW to tic-tac-toe"));
            CHECK_EQ(*opened[0]->stringAt("data"), std::string("CQg="));
            CHECK_EQ(*opened[0]->numberAt("time"), (double)r.header.time);
            CHECK(!*opened[0]->boolAt("ours"));
        }
    }

    // Another app's notice shows by the table's name; its bytes go nowhere.
    protocol::App arcade;
    arcade.app = 1;
    arcade.notice = "challenges the net";
    board.heard(Path::Broadcast, theirs.record(arcade, (uint32_t)(now / 1000)), 0, std::nullopt, "", now);
    CHECK(notices.size() == 2 && notices[1].name == "Radio Arcade");
    CHECK(starts.empty());      // it didn't ask for a start
    CHECK_EQ(p.all("message").size(), (size_t)1);
    CHECK_EQ(appName(0xF001), std::string("app 61441"));

    // One that asks for a start, for us: held while the plugin starts.
    arcade.start = true;
    arcade.to = "AG7EW";
    arcade.notice.clear();
    arcade.data = {1};
    board.heard(Path::Broadcast, theirs.record(arcade, (uint32_t)(now / 1000)), 0, std::nullopt, "", now);
    CHECK(starts.size() == 1 && starts[0] == 1);
    Plugin q;
    Link ra(manifest(1, "Radio Arcade"), q.callbacks());
    board.add(&ra);
    board.pump(now + 1000);
    CHECK(q.all("message").empty());    // no hello yet
    start(ra, 1, now + 2000);
    board.pump(now + 2000);
    CHECK_EQ(q.all("message").size(), (size_t)1);
    board.pump(now + 3000);
    CHECK_EQ(q.all("message").size(), (size_t)1);

    // For another station, or with no plugin to start: not held.
    board.remove(&ra);
    arcade.to = "W1AW";
    board.heard(Path::Broadcast, theirs.record(arcade, (uint32_t)(now / 1000)), 0, std::nullopt, "", now + 4000);
    CHECK_EQ(starts.size(), (size_t)1);
    canStart = false;
    arcade.to.clear();
    board.heard(Path::Broadcast, theirs.record(arcade, (uint32_t)(now / 1000)), 0, std::nullopt, "", now + 5000);
    CHECK_EQ(starts.size(), (size_t)2);
    board.add(&ra);
    board.pump(now + 6000);
    CHECK_EQ(q.all("message").size(), (size_t)1);

    // Our own record, heard back: nobody's business.
    protocol::Numbering mine("AG7EW");
    board.heard(Path::Broadcast, mine.record(app, (uint32_t)(now / 1000)), 0, std::nullopt, "", now + 7000);
    CHECK_EQ(p.all("message").size(), (size_t)1);
}

void testAppsInARagchew()
{
    uint64_t now = T0;
    HostLink host({"AG7EW", true, false});
    host.commandUp(now);
    std::string open = "OK\rOK\rWRONG\rWRONG\rOK\rOK\rBCAST PORT 2\rOK\r";
    host.commandBytes(open.data(), open.size(), now);
    host.takeCommandOutput();
    SessionChat chat(host);
    SessionChat::Settings s;
    s.callsign = "AG7EW";
    s.apps = {4, 1};
    chat.setSettings(s);
    chat.dataPort(true, now);

    std::vector<uint8_t> written;
    auto pump = [&]() {
        for (const HostLink::Event& e : host.takeEvents()) chat.onEvent(e, now);
        std::vector<uint8_t> out = chat.takeDataOutput(now);
        written.insert(written.end(), out.begin(), out.end());
        host.takeCommandOutput();
    };
    auto say = [&](const std::string& lines) {
        host.commandBytes(lines.data(), lines.size(), now);
        pump();
    };

    // No ragchew: nothing goes.
    protocol::App app;
    app.app = 4;
    app.data = {3, 1, 4};
    CHECK_EQ(chat.sendApp(app, now), (uint64_t)0);

    CHECK(chat.call("W1AW", now));
    pump();
    say("OK\rCONNECTED AG7EW W1AW 2300\r");
    protocol::Numbering far("W1AW");
    protocol::Hello hello;
    hello.acceptsSessions = true;
    hello.apps = {4};
    std::vector<uint8_t> opening = protocol::streamOpening(far.record(hello, (uint32_t)(now / 1000)));
    chat.dataBytes(opening.data(), opening.size(), now);
    CHECK(chat.theirHello().apps == std::vector<uint16_t>{4});

    // The Switchboard, with the ragchew as its session path.
    std::vector<Notice> notices;
    Switchboard::Air air;
    air.session = [&](const protocol::App& a, uint64_t nowMs) { return chat.sendApp(a, nowMs); };
    air.notice = [&](const Notice& n) { notices.push_back(n); };
    Switchboard board(air);
    board.setCallsign("AG7EW");
    Plugin p;
    Link link(manifest(4, "Tic-tac-toe"), p.callbacks());
    board.add(&link);
    start(link, 4, now, true);

    link.onLine(R"({"jsonrpc":"2.0","id":2,"method":"send","params":{"path":"session","data":"AwEE","notice":"plays the centre"}})",
                now);
    board.pump(now);
    pump();
    CHECK(notices.size() == 1 && notices[0].path == Path::Session && notices[0].ours);

    // In our stream: our Hello with the apps, then the App record.
    protocol::StreamReader reader;
    std::vector<protocol::Record> ours;
    reader.feed(written, ours);
    CHECK_EQ(ours.size(), (size_t)2);
    if (ours.size() == 2)
    {
        CHECK(ours[0].as<protocol::Hello>() && ours[0].as<protocol::Hello>()->apps == std::vector<uint16_t>({4, 1}));
        const protocol::App* a = ours[1].as<protocol::App>();
        CHECK(a != nullptr && a->app == 4 && a->data == std::vector<uint8_t>({3, 1, 4})
              && a->notice == "plays the centre");
    }

    auto progress = [&]() {
        for (const SessionChat::AppProgress& pr : chat.takeAppProgress())
        {
            if (pr.what == SessionChat::AppProgress::What::Transmitted)
                board.sessionTransmitted(pr.id, (uint32_t)(now / 1000));
            else
                board.sessionDelivered(pr.id);
        }
    };
    // The host reads it: transmitted; the far end acknowledges: delivered.
    say("BUFFER " + std::to_string(written.size()) + "\r");
    progress();
    std::vector<std::string> states = p.states(1);
    CHECK(!states.empty() && states.back() == "transmitted");
    if (ours.size() == 2)
    {
        const json::Value* last = p.all("send.state").back();
        CHECK(last->numberAt("made") && *last->numberAt("made") == (double)ours[1].header.time);
    }
    now += 5000;
    say("BUFFER 0\r");
    progress();
    states = p.states(1);
    CHECK(!states.empty() && states.back() == "delivered");
    CHECK_EQ(board.onTheirWay(), (size_t)0);

    // Theirs, from the stream: kept for the plugins.
    protocol::App back;
    back.app = 4;
    back.data = {3, 2, 0};
    std::vector<uint8_t> bytes = protocol::encodeRecord(far.record(back, (uint32_t)(now / 1000)));
    chat.dataBytes(bytes.data(), bytes.size(), now);
    std::vector<protocol::Record> apps = chat.takeApps();
    CHECK_EQ(apps.size(), (size_t)1);
    for (const protocol::Record& r : apps) board.heard(Path::Session, r, (uint32_t)(now / 1000), std::nullopt, "", now);
    std::vector<const json::Value*> heard = p.all("message");
    CHECK(heard.size() == 1 && *heard[0]->stringAt("path") == "session" && *heard[0]->stringAt("data") == "AwIA");
    CHECK(chat.takeApps().empty());
    // The App record isn't a message in the tab.
    CHECK(chat.messages().empty() || chat.messages().back().kind != session::Message::Kind::Text);

    // Paused: it waits; let go, it goes.
    chat.setPaused(true, now);
    uint64_t id = chat.sendApp(back, now);
    CHECK(id != 0);
    size_t before = written.size();
    pump();
    CHECK_EQ(written.size(), before);
    chat.setPaused(false, now);
    pump();
    CHECK(written.size() > before);

    // The ragchew ends with it unread: nothing more about it.
    say("DISCONNECTED\r");
    board.sessionEnded();
    CHECK(chat.takeAppProgress().empty());
    CHECK_EQ(chat.sendApp(back, now), (uint64_t)0);

    // A note in the tab is a note.
    uint64_t note = chat.addNote("W1AW", "played the centre", "Tic-tac-toe", false, now);
    CHECK(chat.find(note) != nullptr && chat.find(note)->kind == session::Message::Kind::Note);
}

void testNotesOnTheGroup()
{
    HostLink host({"AG7EW", true, false});
    broadcast::BroadcastChat chat(host);
    broadcast::BroadcastChat::Settings s;
    s.callsign = "AG7EW";
    chat.setSettings(s, 0);
    uint64_t id = chat.addNote("K7ABC", "AG7EW", "invites AG7EW to tic-tac-toe", "Tic-tac-toe", false, T0);
    const broadcast::Message* m = chat.find(id);
    CHECK(m != nullptr && m->kind == broadcast::Message::Kind::Note && m->appName == "Tic-tac-toe"
          && m->to == "AG7EW");
    // No callsign, or nothing: no burst.
    CHECK_EQ(chat.sendApps({}, "", T0, ""), (uint64_t)0);
}



// Sealed sends (docs/PLUGINS.md, "Sealed sends"): a plugin whose manifest
// asks for seals sends one sealed; it goes as an item, its seal lists it
// (zeros in the list, its digest on the end), and the plugin hears
// `sealed` once that seal has gone. Without the manifest's word or the
// operator's, a sealed send is refused.
void testSealedSends()
{
    uint64_t now = T0;
    HostLink host({"AG7EW", true, false});
    host.commandUp(now);
    std::string open = "OK\rOK\rWRONG\rWRONG\rOK\rOK\rBCAST PORT 2\rOK\r";
    host.commandBytes(open.data(), open.size(), now);
    host.takeKissOutput();
    broadcast::BroadcastChat chat(host);
    broadcast::BroadcastChat::Settings s;
    s.callsign = "AG7EW";
    s.apps = {3};
    chat.setSettings(s, 0);
    broadcast::Seals seals(host, chat);
    seals.setChain("AG7EW", broadcast::Seals::Chain());
    chat.onItems([&](const std::vector<protocol::Record>& items, uint64_t burst, const std::string& mode,
                     uint64_t at) { seals.going(items, burst, mode, at); });

    Switchboard::Air air;
    air.broadcast = [&](const std::vector<protocol::App>& apps, const std::string& label, uint64_t nowMs,
                        std::vector<uint32_t>& seqs) { return chat.sendApps(apps, "", nowMs, label, &seqs); };
    air.sealed = [&](uint32_t seq) {
        broadcast::Seals::Mark m = seals.ourMark(seq).mark;
        return m == broadcast::Seals::Mark::Sealed || m == broadcast::Seals::Mark::Held
               || m == broadcast::Seals::Mark::Repairing;
    };
    Switchboard board(air);
    board.setCallsign("AG7EW");
    auto settle = [&](uint64_t at) {
        for (const HostLink::Event& e : host.takeEvents())
        {
            chat.onEvent(e, at);
            seals.onEvent(e, at);
            if (e.type == HostLink::Event::Type::Burst
                && (e.burstState == HostLink::BurstState::Sent || e.burstState == HostLink::BurstState::NotSent))
                board.burstSettled(e.id, e.burstState == HostLink::BurstState::Sent, (uint32_t)(at / 1000), at);
        }
    };
    auto ackAll = [&](const Kiss& k, uint64_t at) {
        for (uint16_t tag : k.tags)
        {
            std::vector<uint8_t> ack = link::kissEncodeAckMode(2, tag, {});
            host.kissBytes(ack.data(), ack.size(), at);
        }
        settle(at);
    };

    Manifest m = manifest(3, "Telautograph");
    m.seals = true;
    Plugin p;
    Link link(m, p.callbacks());
    link.setSeals(true);
    board.add(&link);
    start(link, 3, now);
    link.outbox().setAirtime([](size_t) { return 2.0; });
    CHECK(!p.got.empty() && p.got[0].objectAt("result") && *p.got[0].objectAt("result")->boolAt("seals"));

    link.onLine(R"({"jsonrpc":"2.0","id":2,"method":"send","params":{"path":"broadcast","data":"AQID","sealed":true}})",
                now);
    board.pump(now);
    Kiss k = kissOut(host);
    protocol::Record sent;
    bool found = false;
    for (const auto& f : k.frames)
    {
        for (const protocol::Record& r : f)
        {
            const protocol::App* a = r.as<protocol::App>();
            if (a == nullptr) continue;
            CHECK(a->sealed);
            sent = r;
            found = true;
        }
    }
    CHECK(found);
    // An item: the first number, where an App record unsealed takes the
    // newest item's (0 here).
    CHECK_EQ(sent.header.seq, (uint32_t)1);
    CHECK(protocol::isItem(sent));
    ackAll(k, now + 2000);
    std::vector<std::string> states = p.states(1);
    CHECK(!states.empty() && states.back() == "transmitted");

    // A minute's quiet: the seal goes, listing it.
    for (uint64_t t = now + 3000; t < now + 3000 + broadcast::Seals::RIDE_QUIET_MS + 5000; t += 1000)
    {
        host.tick(t);
        seals.tick(t);
        settle(t);
    }
    uint64_t later = now + 3000 + broadcast::Seals::RIDE_QUIET_MS + 5000;
    k = kissOut(host);
    const protocol::Seal* seal = nullptr;
    protocol::Record sealRecord;
    for (const auto& f : k.frames)
    {
        for (const protocol::Record& r : f)
        {
            if (r.as<protocol::Seal>() != nullptr) sealRecord = r;
        }
    }
    seal = sealRecord.as<protocol::Seal>();
    CHECK(seal != nullptr);
    if (seal != nullptr)
    {
        CHECK_EQ(seal->firstItem, (uint32_t)1);
        CHECK(seal->items.size() == 1 && protocol::listedAs(*seal, 0, protocol::recordDigest(sent)));
        CHECK(seal->apps.size() == 1 && seal->apps[0].places == std::vector<uint8_t>{0} && seal->apps[0].app == 3
              && seal->apps[0].subRoot == protocol::sealSubRoot(3, {protocol::recordHash(sent)}));
        CHECK(seal->root == protocol::sealRoot({protocol::recordHash(sent)}, seal->apps));
    }
    board.pump(later);
    states = p.states(1);
    CHECK(!states.empty() && states.back() == "transmitted");      // the seal not yet gone
    ackAll(k, later + 2000);
    board.pump(later + 2000);
    states = p.states(1);
    CHECK(!states.empty() && states.back() == "sealed");

    // The operator says no: limits says so, and a sealed send is refused.
    link.setSeals(false);
    const json::Value* limits = p.all("limits").empty() ? nullptr : p.all("limits").back();
    CHECK(limits != nullptr && limits->boolAt("seals") && !*limits->boolAt("seals"));
    link.onLine(R"({"jsonrpc":"2.0","id":3,"method":"send","params":{"path":"broadcast","data":"AQID","sealed":true}})",
                later + 3000);
    const json::Value* answer = nullptr;
    for (const json::Value& v : p.got)
    {
        if (v.numberAt("id") && *v.numberAt("id") == 3) answer = v.objectAt("result");
    }
    CHECK(answer != nullptr && *answer->stringAt("state") == "rejected" && *answer->stringAt("reason") == "no_seals"
          && *answer->stringAt("retry") == "no");

    // A manifest that doesn't ask for seals never gets them.
    Plugin q;
    Link plain(manifest(4, "Tic-tac-toe"), q.callbacks());
    plain.setSeals(true);
    CHECK(!plain.seals());
    start(plain, 4, now);
    CHECK(!q.got.empty() && q.got[0].objectAt("result") && !*q.got[0].objectAt("result")->boolAt("seals"));

    // Heard sealed, and mended: the message says both.
    protocol::Numbering theirs("K7ABC");
    protocol::App app;
    app.app = 3;
    app.sealed = true;
    app.data = {7};
    protocol::Record r = theirs.record(app, (uint32_t)(now / 1000));
    CHECK_EQ(r.header.seq, (uint32_t)1);
    board.heard(Path::Broadcast, r, (uint32_t)(now / 1000), std::nullopt, "", now, true);
    std::vector<const json::Value*> heard = p.all("message");
    CHECK_EQ(heard.size(), (size_t)1);
    if (heard.size() == 1)
    {
        CHECK(heard[0]->boolAt("sealed") && *heard[0]->boolAt("sealed"));
        CHECK(heard[0]->boolAt("repaired") && *heard[0]->boolAt("repaired"));
    }
}

// Messages sent with ride_s wait for a burst going anyway: a chat line's,
// or another message's; with none by their time, they go alone.
void testRidingAlong()
{
    uint64_t now = T0;
    HostLink host({"AG7EW", true, false});
    host.commandUp(now);
    std::string open = "OK\rOK\rWRONG\rWRONG\rOK\rOK\rBCAST PORT 2\rOK\r";
    host.commandBytes(open.data(), open.size(), now);
    host.takeKissOutput();
    broadcast::BroadcastChat chat(host);
    broadcast::BroadcastChat::Settings s;
    s.callsign = "AG7EW";
    s.apps = {3};
    chat.setSettings(s, 0);

    Switchboard::Air air;
    air.broadcast = [&](const std::vector<protocol::App>& apps, const std::string& label, uint64_t nowMs,
                        std::vector<uint32_t>& seqs) { return chat.sendApps(apps, "", nowMs, label, &seqs); };
    Switchboard board(air);
    board.setCallsign("AG7EW");
    chat.onRiders([&](uint64_t nowMs) { return board.takeRiders(nowMs); },
                  [&](uint64_t burst, const std::vector<uint32_t>& seqs, uint64_t nowMs) {
                      board.ridersWent(burst, seqs, nowMs);
                  });

    Plugin p;
    Link link(manifest(3, "Telautograph"), p.callbacks());
    board.add(&link);
    start(link, 3, now);
    link.outbox().setAirtime([](size_t) { return 2.0; });

    // What went on the air: the App records' data, and the Text lines'.
    auto aired = [&](uint64_t t, std::vector<std::vector<uint8_t>>& apps, std::vector<std::string>& texts) {
        Kiss k = kissOut(host);
        for (const auto& f : k.frames)
            for (const protocol::Record& r : f)
            {
                if (const protocol::App* a = r.as<protocol::App>()) apps.push_back(a->data);
                if (const protocol::Text* x = r.as<protocol::Text>()) texts.push_back(x->text);
            }
        for (uint16_t tag : k.tags)
        {
            std::vector<uint8_t> ack = link::kissEncodeAckMode(2, tag, {});
            host.kissBytes(ack.data(), ack.size(), t);
        }
        for (const HostLink::Event& e : host.takeEvents())
        {
            chat.onEvent(e, t);
            if (e.type == HostLink::Event::Type::Burst
                && (e.burstState == HostLink::BurstState::Sent || e.burstState == HostLink::BurstState::NotSent))
                board.burstSettled(e.id, e.burstState == HostLink::BurstState::Sent, (uint32_t)(t / 1000), t);
        }
        return k.frames.size();
    };

    // A message that would ride: nothing goes on its own.
    link.onLine(R"({"jsonrpc":"2.0","id":2,"method":"send","params":{"path":"broadcast","data":"AQ==","ride_s":120}})",
                now);
    board.pump(now);
    std::vector<std::vector<uint8_t>> apps;
    std::vector<std::string> texts;
    CHECK_EQ(aired(now, apps, texts), (size_t)0);
    CHECK_EQ(board.onTheirWay(), (size_t)0);
    std::vector<std::string> states = p.states(1);
    CHECK(!states.empty() && states.back() == "queued");

    // A chat line goes: the message rides in its burst.
    chat.send("CQ D2G", "", now + 5000);
    aired(now + 5000, apps, texts);
    CHECK(texts == std::vector<std::string>({"CQ D2G"}));
    CHECK(apps == std::vector<std::vector<uint8_t>>({{1}}));
    states = p.states(1);
    CHECK(!states.empty() && states.back() == "transmitted");

    // Another message goes on its own: one waiting to ride goes with it.
    apps.clear();
    link.onLine(R"({"jsonrpc":"2.0","id":3,"method":"send","params":{"path":"broadcast","data":"Ag==","ride_s":60}})",
                now + 50000);
    board.pump(now + 50000);
    CHECK_EQ(aired(now + 50000, apps, texts), (size_t)0);
    link.onLine(R"({"jsonrpc":"2.0","id":4,"method":"send","params":{"path":"broadcast","data":"Aw=="}})", now + 60000);
    board.pump(now + 60000);
    aired(now + 60000, apps, texts);
    CHECK(apps == std::vector<std::vector<uint8_t>>({{3}, {2}}));
    CHECK(!p.states(2).empty() && p.states(2).back() == "transmitted");

    // Nothing going by its time: it goes alone then.
    apps.clear();
    link.onLine(R"({"jsonrpc":"2.0","id":5,"method":"send","params":{"path":"broadcast","data":"BA==","ride_s":30}})",
                now + 100000);
    board.pump(now + 100000);
    board.pump(now + 120000);
    CHECK_EQ(aired(now + 120000, apps, texts), (size_t)0);
    board.pump(now + 131000);
    aired(now + 131000, apps, texts);
    CHECK(apps == std::vector<std::vector<uint8_t>>({{4}}));

    // ride_s past 600, or not a number: refused.
    size_t errors = 0;
    link.onLine(R"({"jsonrpc":"2.0","id":6,"method":"send","params":{"path":"broadcast","data":"BQ==","ride_s":601}})",
                now + 140000);
    link.onLine(R"({"jsonrpc":"2.0","id":7,"method":"send","params":{"path":"broadcast","data":"BQ==","ride_s":"soon"}})",
                now + 140000);
    for (const json::Value& v : p.got)
        if (v.objectAt("error") != nullptr) errors++;
    CHECK_EQ(errors, (size_t)2);
}

} // namespace

// An App record's burst yields as a file's does: right behind a burst of
// ours it waits HostLink::YIELD_GAP_MS from that burst's Sent, so the
// station it went to can answer first, and a chat line typed meanwhile
// goes ahead of it. (Two stations playing a game used to key together:
// each had its next message ready as its last went.)
void testAppsYield()
{
    const uint64_t gap = HostLink::YIELD_GAP_MS;
    uint64_t now = T0;
    HostLink host({"AG7EW", true, false});
    host.commandUp(now);
    std::string open = "OK\rOK\rWRONG\rWRONG\rOK\rOK\rBCAST PORT 2\rOK\r";
    host.commandBytes(open.data(), open.size(), now);
    host.takeKissOutput();
    host.setYieldSlots(1);  // the gap alone, counted exactly
    broadcast::BroadcastChat chat(host);
    broadcast::BroadcastChat::Settings s;
    s.callsign = "AG7EW";
    s.apps = {4};
    chat.setSettings(s, 0);
    auto sent = [&](const Kiss& k, uint64_t at) {
        for (uint16_t tag : k.tags)
        {
            std::vector<uint8_t> ack = link::kissEncodeAckMode(2, tag, {});
            host.kissBytes(ack.data(), ack.size(), at);
        }
        for (const HostLink::Event& e : host.takeEvents()) chat.onEvent(e, at);
    };

    protocol::App app;
    app.app = 4;
    app.to = "K7ABC";
    app.data = {1};
    // Nothing of ours went lately: the first goes at once.
    uint64_t first = chat.sendApps({app}, "", now, "Tic-tac-toe");
    CHECK(first != 0);
    Kiss k = kissOut(host);
    CHECK_EQ(k.frames.size(), (size_t)1);
    sent(k, now + 2000);
    CHECK(host.burstState(first) == HostLink::BurstState::Sent);

    // The next, ready as the first went, waits the gap.
    app.data = {2};
    uint64_t second = chat.sendApps({app}, "", now + 2100, "Tic-tac-toe");
    CHECK(second != 0);
    CHECK(kissOut(host).frames.empty());
    CHECK(host.burstState(second) == HostLink::BurstState::Queued);
    host.tick(now + 2000 + gap - 1);
    CHECK(kissOut(host).frames.empty());

    // A line the operator types meanwhile doesn't wait, and goes first.
    CHECK(!chat.send("good game", "", now + 3000).empty());
    k = kissOut(host);
    CHECK_EQ(k.frames.size(), (size_t)1);
    CHECK(host.burstState(second) == HostLink::BurstState::Queued);
    sent(k, now + 4000);

    // Then the App record, the gap after the line's Sent.
    host.tick(now + 4000 + gap - 1);
    CHECK(kissOut(host).frames.empty());
    host.tick(now + 4000 + gap);
    k = kissOut(host);
    CHECK_EQ(k.frames.size(), (size_t)1);
    const protocol::App* got = !k.frames.empty() && !k.frames[0].empty() ? k.frames[0].back().as<protocol::App>()
                                                                           : nullptr;
    CHECK(got != nullptr && got->data == std::vector<uint8_t>({2}));
    CHECK(host.burstState(second) == HostLink::BurstState::Sending);
}

// A plugin's burst with a Hand window yields too, its window asked for
// only when it may go, and no Hello goes ahead of it: the window is armed
// on the burst's first frame.
void testHandsBurstYields()
{
    const uint64_t gap = HostLink::YIELD_GAP_MS;
    uint64_t now = T0;
    HostLink host({"AG7EW", true, false});
    host.setYieldSlots(1);
    host.commandUp(now);
    std::string open = "OK\rOK\rWRONG\rWRONG\rOK\rOK\rBCAST PORT 2\rOK\r";
    host.commandBytes(open.data(), open.size(), now);
    host.takeKissOutput();
    host.takeCommandOutput();
    broadcast::BroadcastChat chat(host);
    broadcast::BroadcastChat::Settings s;
    s.callsign = "AG7EW";
    s.apps = {4};
    chat.setSettings(s, 0);

    // Something of ours just went.
    host.broadcast({{0xA0, 1}}, "", now, "hi");
    Kiss k = kissOut(host);
    for (uint16_t tag : k.tags)
    {
        std::vector<uint8_t> ack = link::kissEncodeAckMode(2, tag, {});
        host.kissBytes(ack.data(), ack.size(), now + 1000);
    }
    host.takeEvents();

    protocol::App app;
    app.app = 4;
    app.data = {9};
    link::HostLink::HandWindow window;
    window.delayS = 5.0;
    window.tag = 7;
    window.channels = {0, 1, 2, 3, 4, 5, 6, 7};
    uint64_t burst = chat.sendApps({app}, "", now + 1100, "Tic-tac-toe", nullptr, &window);
    CHECK(burst != 0);
    CHECK(host.takeCommandOutput().find("HAND LISTEN") == std::string::npos);
    host.tick(now + 1000 + gap - 1);
    CHECK(host.takeCommandOutput().find("HAND LISTEN") == std::string::npos);
    CHECK(kissOut(host).frames.empty());
    host.tick(now + 1000 + gap);
    CHECK(host.takeCommandOutput().find("HAND LISTEN") != std::string::npos);
    std::string ok = "OK\r";
    host.commandBytes(ok.data(), ok.size(), now + 1000 + gap);
    k = kissOut(host);
    CHECK_EQ(k.frames.size(), (size_t)1);
    if (!k.frames.empty())
    {
        // The App record alone, though a Hello was due.
        CHECK_EQ(k.frames[0].size(), (size_t)1);
        CHECK(!k.frames[0].empty() && k.frames[0][0].as<protocol::App>() != nullptr);
    }
}

int main()
{
    testAppsOnTheGroup();
    testHearingApps();
    testAppsInARagchew();
    testNotesOnTheGroup();
    testSealedSends();
    testRidingAlong();
    testAppsYield();
    testHandsBurstYields();
    return ragtime_test::finish();
}
