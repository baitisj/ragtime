// Plugins' core (docs/PLUGINS.md): JSON, base64, the App record, the room
// a message has, manifests, menus, the outbox with its send states and
// budget, and the JSON-RPC link, played against a pretend plugin.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "Check.h"
#include "ragtime/json/Json.h"
#include "ragtime/plugin/Base64.h"
#include "ragtime/plugin/Link.h"
#include "ragtime/plugin/Manifest.h"
#include "ragtime/plugin/Menu.h"
#include "ragtime/plugin/Outbox.h"
#include "ragtime/plugin/Room.h"
#include "ragtime/plugin/Rpc.h"
#include "ragtime/protocol/Records.h"
#include "ragtime/protocol/Stream.h"

using namespace ragtime;
using namespace ragtime::plugin;

namespace
{

void testJson()
{
    json::Value v = json::Value::object();
    v.set("a", json::Value::of(1));
    v.set("b", json::Value::of("line\none \"quoted\" \x01"));
    v.set("c", json::Value::array().push(json::Value::of(true)).push(json::Value::null()).push(json::Value::of(2.5)));
    v.set("a", json::Value::of(-7));    // replaces
    std::string text = json::write(v);
    CHECK_EQ(text, std::string("{\"a\":-7,\"b\":\"line\\none \\\"quoted\\\" \\u0001\",\"c\":[true,null,2.5]}"));
    CHECK(text.find('\n') == std::string::npos);

    json::Value back;
    std::string error;
    CHECK(json::parse(text, back, &error));
    CHECK_EQ(*back.stringAt("b"), std::string("line\none \"quoted\" \x01"));
    CHECK_EQ(*back.numberAt("a"), -7.0);
    CHECK(back.arrayAt("c") != nullptr);
    CHECK(!back.numberAt("b"));
    CHECK(back.objectAt("a") == nullptr);

    CHECK_EQ(json::write(json::Value::of(0.1)), std::string("0.1"));
    CHECK_EQ(json::write(json::Value::of(1795905000.0)), std::string("1795905000"));
    CHECK_EQ(json::write(json::Value::of(NAN)), std::string("null"));
    CHECK_EQ(json::write(json::Value::of("é ✓")), std::string("\"é ✓\""));
}

void testBase64()
{
    std::vector<uint8_t> out;
    CHECK_EQ(base64Encode({}), std::string(""));
    CHECK_EQ(base64Encode({'f'}), std::string("Zg=="));
    CHECK_EQ(base64Encode({'f', 'o'}), std::string("Zm8="));
    CHECK_EQ(base64Encode({'f', 'o', 'o'}), std::string("Zm9v"));
    CHECK_EQ(base64Encode({'f', 'o', 'o', 'b', 'a', 'r'}), std::string("Zm9vYmFy"));
    CHECK(base64Decode("Zm9vYmE=", out));
    CHECK_EQ(std::string(out.begin(), out.end()), std::string("fooba"));
    CHECK(base64Decode("", out) && out.empty());
    CHECK(!base64Decode("Zm9", out));       // not a multiple of 4
    CHECK(!base64Decode("Zm=v", out));      // = in the middle
    CHECK(!base64Decode("Zm9v\n", out));
    CHECK(!base64Decode("Z===", out));
    CHECK(!base64Decode("Zg==Zg==", out));  // = before the end

    std::vector<uint8_t> all;
    for (int i = 0; i < 256; i++) all.push_back((uint8_t)i);
    CHECK(base64Decode(base64Encode(all), out));
    CHECK(out == all);
}

// A sealed App record (docs/PROTOCOL.md, "Apps" and "Seal"): flag bit 3,
// an item's number, and a seal that lists it by its tag and gives its
// place and its app's sub-root on the end.
void testSealedAppRecord()
{
    protocol::Numbering mine("AG7EW");
    protocol::Text t;
    t.text = "hi";
    CHECK_EQ(mine.record(t, 1795905000).header.seq, (uint32_t)1);
    protocol::App app;
    app.app = 3;
    app.data = {5, 6};
    protocol::Record plain = mine.record(app, 1795905000);
    CHECK_EQ(plain.header.seq, (uint32_t)1);     // the newest item's
    CHECK(!protocol::isItem(plain));
    app.sealed = true;
    protocol::Record sealed = mine.record(app, 1795905000);
    CHECK_EQ(sealed.header.seq, (uint32_t)2);    // an item's own
    CHECK(protocol::isItem(sealed));
    std::vector<uint8_t> bytes = protocol::encodeRecord(sealed);
    // type, length, callsign 4, seq 3, time 4, then app and flags.
    CHECK(bytes.size() == 1 + 1 + 4 + 3 + 4 + 2 + 1 + 2 && bytes[13] == 0x00 && bytes[14] == 0x03
          && bytes[15] == 0x08);
    std::vector<protocol::Record> back;
    CHECK(protocol::decodeFrame(protocol::encodeFrame({sealed}), back));
    CHECK(back.size() == 1 && back[0].as<protocol::App>() && back[0].as<protocol::App>()->sealed
          && protocol::isItem(back[0]));

    // The seal: a Text and the App record, both listed by their tags, the
    // App record's place and its app's sub-root on the end.
    protocol::Seal seal;
    seal.number = 1;
    seal.firstItem = 1;
    protocol::Digest d1{}, d2 = protocol::recordDigest(sealed);
    d1[0] = 0xAA;
    seal.items = {d1, d2};
    protocol::SealApp sa;
    sa.app = 3;
    sa.places = {1};
    sa.subRoot = protocol::sealSubRoot(3, {protocol::recordHash(sealed)});
    seal.apps.push_back(sa);
    protocol::Record r = mine.record(seal, 1795905010);
    std::vector<uint8_t> coded = protocol::encodeRecord(r);
    protocol::Seal bare = seal;
    bare.apps.clear();
    protocol::Record old = r;
    old.body = bare;
    std::vector<uint8_t> oldCoded = protocol::encodeRecord(old);
    // The same bytes as a seal without it but the flags, then count, app,
    // places and sub-root.
    CHECK_EQ(coded.size(), oldCoded.size() + 1 + 2 + 1 + 1 + 16);
    CHECK(std::equal(oldCoded.begin() + 16, oldCoded.end(), coded.begin() + 16));
    CHECK_EQ(coded[15] & 0x08, 0x08);
    back.clear();
    CHECK(protocol::decodeFrame(protocol::encodeFrame({r}), back));
    const protocol::Seal* got = back.size() == 1 ? back[0].as<protocol::Seal>() : nullptr;
    CHECK(got != nullptr);
    if (got != nullptr)
    {
        CHECK(got->items.size() == 2 && got->items[1] == protocol::sealTag(d2));
        CHECK(got->apps.size() == 1 && got->apps[0].places == sa.places && got->apps[0].app == 3
              && got->apps[0].subRoot == sa.subRoot);
        CHECK(protocol::listedAs(*got, 0, d1));
        CHECK(protocol::listedAs(*got, 1, d2));
        CHECK(!protocol::sealedAppAt(*got, 0));
        CHECK(protocol::sealedAppAt(*got, 1) && *protocol::sealedAppAt(*got, 1) == 3);
    }
    // One with no App records has no apps part.
    back.clear();
    CHECK(protocol::decodeFrame(protocol::encodeFrame({old}), back));
    CHECK(back.size() == 1 && back[0].as<protocol::Seal>() && back[0].as<protocol::Seal>()->apps.empty());
    // A place past the list is never sent.
    seal.apps[0].places = {2};
    r.body = seal;
    CHECK(protocol::encodeRecord(r).empty());
}

void testAppRecord()
{
    protocol::Record r;
    r.header.callsign = "AG7EW";
    r.header.seq = 12;
    r.header.time = 1795905000;
    protocol::App app;
    app.app = 4;
    app.to = "K7ABC";
    app.notice = "invites K7ABC to tic-tac-toe";
    app.start = true;
    app.data = {1, 2, 3, 0, 0};
    r.body = app;
    std::vector<uint8_t> frame = protocol::encodeFrame({r});
    CHECK(!frame.empty());
    std::vector<protocol::Record> back;
    CHECK(protocol::decodeFrame(frame, back));
    CHECK_EQ(back.size(), (size_t)1);
    const protocol::App* got = back[0].as<protocol::App>();
    CHECK(got != nullptr);
    if (got != nullptr)
    {
        CHECK_EQ(got->app, (uint16_t)4);
        CHECK_EQ(got->to, std::string("K7ABC"));
        CHECK_EQ(got->notice, app.notice);
        CHECK(got->start);
        CHECK(got->data == app.data);
    }
    CHECK_EQ((int)back[0].type(), 0x50);

    // Bare: no to, no notice, no data.
    protocol::App bare;
    bare.app = 1;
    r.body = bare;
    std::vector<uint8_t> bytes = protocol::encodeRecord(r);
    // type, length, callsign 4, seq 3, time 4, app 2, flags 1.
    CHECK_EQ(bytes.size(), (size_t)(1 + 1 + 4 + 3 + 4 + 2 + 1));
    back.clear();
    CHECK(protocol::decodeFrame(protocol::encodeFrame({r}), back));
    CHECK(back.size() == 1 && back[0].as<protocol::App>() && back[0].as<protocol::App>()->data.empty());

    // App 0 and 0xFFFF are never sent; a notice over 48 bytes isn't either.
    bare.app = 0;
    r.body = bare;
    CHECK(protocol::encodeRecord(r).empty());
    bare.app = 0xFFFF;
    r.body = bare;
    CHECK(protocol::encodeRecord(r).empty());
    bare.app = 2;
    bare.notice = std::string(49, 'x');
    r.body = bare;
    CHECK(protocol::encodeRecord(r).empty());

    // Hello's apps.
    protocol::Hello hello;
    hello.locator = "CN85pm";
    hello.apps = {1, 4};
    r.body = hello;
    back.clear();
    CHECK(protocol::decodeFrame(protocol::encodeFrame({r}), back));
    const protocol::Hello* h = back.empty() ? nullptr : back[0].as<protocol::Hello>();
    CHECK(h != nullptr);
    if (h != nullptr)
    {
        CHECK(h->apps == std::vector<uint16_t>({1, 4}));
        CHECK(h->software.empty());
        CHECK_EQ(h->locator, std::string("CN85pm"));
    }
    hello.apps.clear();
    hello.software = "Ragtime 0.5.0";
    r.body = hello;
    back.clear();
    CHECK(protocol::decodeFrame(protocol::encodeFrame({r}), back));
    h = back.empty() ? nullptr : back[0].as<protocol::Hello>();
    CHECK(h != nullptr && h->apps.empty() && h->software == "Ragtime 0.5.0");
}

// A message of exactly the room, with the longest to, fills a frame.
void checkRoom(const std::string& call)
{
    size_t room = broadcastRoom(call);
    protocol::Record r;
    r.header.callsign = call;
    r.header.seq = 0xFFFFFF;
    r.header.time = 0xFFFFFFFF;
    protocol::App app;
    app.app = 0xFFFE;
    app.to = "VE7/KC2ABC";      // 10 characters
    app.data.assign(room, 0x55);
    r.body = app;
    std::vector<uint8_t> frame = protocol::encodeFrame({r});
    CHECK_EQ(frame.size(), protocol::MAX_BROADCAST_FRAME);
    // A notice takes from the same room.
    app.data.assign(room - 11, 0x55);
    app.notice = "0123456789";
    r.body = app;
    CHECK(protocol::encodeFrame({r}).size() <= protocol::MAX_BROADCAST_FRAME);
}

void testRoom()
{
    CHECK_EQ(broadcastRoom("AG7EW"), (size_t)229);
    CHECK_EQ(broadcastRoom("VE7/KC2ABC"), (size_t)225);
    CHECK_EQ(broadcastRoom("K7A"), (size_t)229);  // 3 characters pack as 6, like 5
    CHECK_EQ(broadcastRoom("K7"), (size_t)231);
    CHECK_EQ(broadcastRoom(""), MIN_BROADCAST_ROOM);
    checkRoom("AG7EW");
    checkRoom("VE7/KC2ABC");
    checkRoom("K7A");
    checkRoom("K7");
    CHECK_EQ(roomTaken(10, ""), (size_t)10);
    CHECK_EQ(roomTaken(10, "abc"), (size_t)14);
}

void testManifest()
{
    Manifest m;
    std::string error;
    CHECK(parseManifest(R"({"id":"tictactoe","name":"Tic-tac-toe","version":"1.0.0","api":1,"app":4,
        "run":["python3","-m","tictactoe.ragtime"],"start":"with_ragtime","uses":["broadcast","menu"],
        "url":"https://example.org"})",
                        m, error));
    CHECK_EQ(m.id, std::string("tictactoe"));
    CHECK_EQ(m.app, (uint16_t)4);
    CHECK_EQ(m.run.size(), (size_t)3);
    CHECK(m.start == Manifest::Start::WithRagtime);
    CHECK_EQ(m.uses.size(), (size_t)2);
    CHECK(!m.locator);
    CHECK(parseManifest(R"({"id":"websdr","name":"x","version":"1","api":1,"app":9,"run":["x"],"locator":true})", m,
                        error));
    CHECK(m.locator);
    CHECK(!parseManifest(R"({"id":"websdr","name":"x","version":"1","api":1,"app":9,"run":["x"],"locator":"yes"})", m,
                         error));

    CHECK(!parseManifest("not json", m, error));
    CHECK(!parseManifest(R"({"id":"Bad Id","name":"x","version":"1","api":1,"app":4,"run":["x"]})", m, error));
    CHECK(!parseManifest(R"({"id":"x","name":"x","version":"1","api":1,"app":0,"run":["x"]})", m, error));
    CHECK(!parseManifest(R"({"id":"x","name":"x","version":"1","api":1,"app":65535,"run":["x"]})", m, error));
    CHECK(!parseManifest(R"({"id":"x","name":"x","version":"1","api":1,"app":3,"run":[]})", m, error));
    CHECK(!parseManifest(R"({"id":"x","name":"x","version":"1","api":1,"app":3,"run":["x"],"start":"now"})", m,
                         error));
    CHECK(!error.empty());

    CHECK(validPluginId("radio-arcade"));
    CHECK(!validPluginId("-x"));
    CHECK(!validPluginId("a/b"));
    CHECK_EQ(resolveProgram("python3", "/p/x"), std::string("python3"));
    CHECK_EQ(resolveProgram("bin/game", "/p/x"), std::string("/p/x/bin/game"));
    CHECK_EQ(resolveProgram("./game", "/p/x/"), std::string("/p/x/game"));
    CHECK_EQ(resolveProgram("/usr/bin/game", "/p/x"), std::string("/usr/bin/game"));
    CHECK_EQ(resolveProgram("C:\\game.exe", "/p/x"), std::string("C:\\game.exe"));
}

void testMenu()
{
    json::Value items;
    std::string error, why;
    CHECK(json::parse(R"([{"id":"new","label":"New game","items":[{"id":"x","label":"Play X"}]},
                          {"id":"auto","label":"Auto-answer","check":true,"needs":"session"}])",
                      items, &error));
    std::vector<MenuItem> parsed;
    CHECK(parseMenuItems(items, parsed, why));
    CHECK_EQ(parsed.size(), (size_t)2);
    CHECK_EQ(parsed[0].items.size(), (size_t)1);
    CHECK(parsed[1].check && *parsed[1].check);
    CHECK(parsed[1].needs == MenuItem::Needs::Session);

    CHECK(json::parse(R"([{"id":"a","label":"A","items":[{"id":"b","label":"B","items":[]}]}])", items, &error));
    CHECK(!parseMenuItems(items, parsed, why));     // two levels deep
    CHECK(json::parse(R"([{"id":"a","label":"A\nB"}])", items, &error));
    CHECK(!parseMenuItems(items, parsed, why));
    CHECK(json::parse(R"([{"id":"a","label":"A","needs":"radio"}])", items, &error));
    CHECK(!parseMenuItems(items, parsed, why));
    json::Value many = json::Value::array();
    for (int i = 0; i < 13; i++)
    {
        json::Value item = json::Value::object();
        item.set("id", json::Value::of("i" + std::to_string(i)));
        item.set("label", json::Value::of("Item"));
        many.push(item);
    }
    CHECK(!parseMenuItems(many, parsed, why));

    PluginMenu menu;
    CHECK(menu.empty());
    for (int i = 0; i < 32; i++) CHECK(menu.setFor("K7A" + std::string(1, (char)('A' + i % 26)) + std::to_string(i / 26), {MenuItem{}}));
    CHECK(!menu.setFor("W1AW", {MenuItem{}}));
    CHECK(menu.setFor("K7AA0", {}));                 // removed
    CHECK(menu.setFor("W1AW", {MenuItem{}}));
    CHECK(menu.forStation("K7AA0").empty());
    CHECK_EQ(menu.forStation("W1AW").size(), (size_t)1);
}

Conditions up()
{
    Conditions c;
    c.callsign = "AG7EW";
    c.hostUp = true;
    return c;
}

Send bytes(size_t n, Path path = Path::Broadcast)
{
    Send s;
    s.path = path;
    s.data.assign(n, 7);
    return s;
}

void testOutboxChecks()
{
    Outbox box;
    box.setRoom(229, 4096);
    box.operatorActive(0);
    Conditions c = up();

    CHECK(box.submit(bytes(229), c, 1).state == SendState::Accepted);
    Submitted r = box.submit(bytes(230), c, 1);
    CHECK(r.state == SendState::Rejected && r.reason == Reason::TooBig && r.retry == Retry::No);
    Send s = bytes(220);
    s.notice = "too long for the room";
    CHECK(box.submit(s, c, 1).reason == Reason::TooBig);
    s = bytes(1);
    s.notice = std::string(49, 'n');
    CHECK(box.submit(s, c, 1).reason == Reason::BadNotice);
    s.notice = "two\nlines";
    CHECK(box.submit(s, c, 1).reason == Reason::BadNotice);
    s = bytes(1);
    s.to = "not a call";
    CHECK(box.submit(s, c, 1).reason == Reason::BadTo);
    CHECK(box.submit(Send(), c, 1).reason == Reason::TooBig);   // nothing at all

    r = box.submit(bytes(1, Path::Session), c, 1);
    CHECK(r.reason == Reason::NoSession && r.retry == Retry::WhenReady);
    c.sessionUp = true;
    c.partner = "K7ABC";
    s = bytes(1, Path::Session);
    s.to = "W1AW";
    CHECK(box.submit(s, c, 1).reason == Reason::BadTo);
    s.to = "K7ABC";
    CHECK(box.submit(s, c, 1).state == SendState::Accepted);
    CHECK(box.submit(bytes(4096, Path::Session), c, 1).state == SendState::Accepted);

    Conditions down = c;
    down.hostUp = false;
    r = box.submit(bytes(1), down, 1);
    CHECK(r.reason == Reason::HostDown && r.retry == Retry::WhenReady);

    // At most 8 waiting.
    for (int i = 0; i < 5; i++) CHECK(box.submit(bytes(1), c, 1).state == SendState::Accepted);
    r = box.submit(bytes(1), c, 1);
    CHECK(r.reason == Reason::QueueFull && r.retry == Retry::After && r.afterS > 0);
    CHECK_EQ(box.waiting(), (size_t)8);
}

void testOutboxStates()
{
    Outbox box;
    box.setAirtime([](size_t bytes) { return (double)bytes / 10.0; });    // 10 bytes a second
    box.operatorActive(0);
    Conditions c = up();
    uint64_t id = box.submit(bytes(50), c, 1000).id;
    std::vector<Release> out = box.release(c, 1000);
    CHECK_EQ(out.size(), (size_t)1);
    CHECK_EQ(out[0].id, id);
    std::vector<Change> ch = box.takeChanges();
    CHECK(ch.size() == 1 && ch[0].state == SendState::Queued && ch[0].why == QueuedWhy::Channel);
    CHECK(box.release(c, 1100).empty());            // with the host already
    CHECK(box.takeChanges().empty());               // nothing new to say
    box.transmitted(id, 1795905000);
    ch = box.takeChanges();
    CHECK(ch.size() == 1 && ch[0].state == SendState::Transmitted && ch[0].time == 1795905000u);
    CHECK_EQ(box.waiting(), (size_t)0);
    box.delivered(id);                              // never on D2G
    CHECK(box.takeChanges().empty());

    // The host drops one: rejected, retry when ready, airtime back.
    double before = box.secondsLeft(2000);
    id = box.submit(bytes(50), c, 2000).id;
    CHECK_EQ(box.release(c, 2000).size(), (size_t)1);
    CHECK(box.secondsLeft(2000) < before);
    box.takeChanges();
    box.failed(id, Reason::NotSent, 2500);
    ch = box.takeChanges();
    CHECK(ch.size() == 1 && ch[0].state == SendState::Rejected && ch[0].reason == Reason::NotSent &&
          ch[0].retry == Retry::WhenReady);
    CHECK(std::fabs(box.secondsLeft(2500) - before) < 1e-9);

    // A ragchew: transmitted, then delivered.
    c.sessionUp = true;
    c.partner = "K7ABC";
    id = box.submit(bytes(10, Path::Session), c, 3000).id;
    CHECK_EQ(box.release(c, 3000).size(), (size_t)1);
    box.transmitted(id, 1795905010);
    box.delivered(id);
    ch = box.takeChanges();
    CHECK(ch.size() == 3 && ch[2].state == SendState::Delivered);
    // A file busies the stream: the next waits, why session.
    c.sessionBusy = true;
    uint64_t waiting = box.submit(bytes(10, Path::Session), c, 3100).id;
    CHECK(box.release(c, 3100).empty());
    ch = box.takeChanges();
    CHECK(ch.size() == 1 && ch[0].why == QueuedWhy::Session);
    c.sessionBusy = false;
    uint64_t gone = box.submit(bytes(10, Path::Session), c, 3200).id;
    CHECK_EQ(box.release(c, 3200).size(), (size_t)2);
    box.transmitted(gone, 1795905020);
    box.takeChanges();
    // The ragchew ends: one transmitted, never delivered; one not yet gone... both reported.
    box.transmitted(waiting, 1795905021);
    uint64_t late = box.submit(bytes(10, Path::Session), c, 3300).id;
    std::vector<uint64_t> undelivered = box.sessionEnded();
    CHECK_EQ(undelivered.size(), (size_t)2);
    ch = box.takeChanges();
    bool lateRejected = false;
    for (const Change& x : ch)
    {
        if (x.id == late && x.state == SendState::Rejected && x.reason == Reason::SessionEnded) lateRejected = true;
    }
    CHECK(lateRejected);
}

void testOutboxHolds()
{
    Limits limits;
    Outbox box(limits);
    box.operatorActive(0);
    Conditions c = up();
    c.held = Hold::Paused;
    uint64_t id = box.submit(bytes(10), c, 1000).id;
    CHECK(box.release(c, 1000).empty());
    std::vector<Change> ch = box.takeChanges();
    CHECK(ch.size() == 1 && ch[0].why == QueuedWhy::Held && ch[0].held == Hold::Paused);
    CHECK(box.release(c, 2000).empty());
    CHECK(box.takeChanges().empty());               // the same hold isn't told again
    c.held = Hold::SwrTrip;
    CHECK(box.release(c, 3000).empty());
    ch = box.takeChanges();
    CHECK(ch.size() == 1 && ch[0].held == Hold::SwrTrip);
    // Two minutes held (from its latest hold): rejected.
    box.tick(3000 + limits.heldMaxMs - 1);
    CHECK(box.takeChanges().empty());
    box.tick(3000 + limits.heldMaxMs);
    ch = box.takeChanges();
    CHECK(ch.size() == 1 && ch[0].id == id && ch[0].reason == Reason::Held && ch[0].retry == Retry::WhenReady);

    // The host gone: held, host_down.
    c.held = Hold::None;
    c.hostUp = true;
    id = box.submit(bytes(10), c, 400000).id;
    c.hostUp = false;
    CHECK(box.release(c, 400000).empty());
    ch = box.takeChanges();
    CHECK(ch.size() == 1 && ch[0].held == Hold::HostDown);
    c.hostUp = true;
    CHECK_EQ(box.release(c, 400500).size(), (size_t)1);

    // Away: the operator last acted over 10 minutes ago.
    Outbox away;
    away.setAirtime([](size_t) { return 1.0; });
    away.operatorActive(0);
    uint64_t later = limits.presentMs + 1000;
    id = away.submit(bytes(10), up(), later).id;
    CHECK(away.release(up(), later).empty());
    ch = away.takeChanges();
    CHECK(ch.size() == 1 && ch[0].held == Hold::Away);
    // But an answer to the far end goes.
    away.heardForMe(later + 10);
    uint64_t reply = away.submit(bytes(10), up(), later + 20).id;
    std::vector<Release> out = away.release(up(), later + 20);
    CHECK(out.size() == 1 && out[0].id == reply);
    // The operator comes back: the held one goes.
    away.operatorActive(later + 30);
    out = away.release(up(), later + 40000);
    CHECK(out.size() == 1 && out[0].id == id);
}

void testOutboxBudget()
{
    Limits limits;
    limits.seconds = 10.0;
    Outbox box(limits);
    box.setAirtime([](size_t) { return 4.0; });     // 4 s each
    Conditions c = up();
    box.operatorActive(0);
    uint64_t a = box.submit(bytes(10), c, 1000).id;
    uint64_t b = box.submit(bytes(10), c, 1000).id;
    uint64_t third = box.submit(bytes(10), c, 1000).id;
    std::vector<Release> out = box.release(c, 1000);
    CHECK_EQ(out.size(), (size_t)2);                // 8 s of 10
    CHECK(out.size() == 2 && out[0].id == a && out[1].id == b);
    std::vector<Change> ch = box.takeChanges();
    CHECK_EQ(ch.size(), (size_t)3);
    CHECK(ch.size() == 3 && ch[2].id == third && ch[2].why == QueuedWhy::Budget);
    // Room again when the first falls out of the window.
    CHECK(ch.size() == 3 && std::fabs(ch[2].afterS - 600.0) < 1.0);
    CHECK(std::fabs(box.secondsLeft(1000) - 2.0) < 1e-9);
    // The wait counting down as the clock runs is not news: no new line
    // for it each second.
    for (uint64_t ms = 2000; ms < 60000; ms += 1000) CHECK(box.release(c, ms).empty());
    CHECK(box.takeChanges().empty());
    CHECK(box.release(c, 1000 + limits.windowMs - 1).empty());
    out = box.release(c, 1000 + limits.windowMs);
    CHECK(out.size() == 1 && out[0].id == third);

    // Sends the operator didn't just ask for: one burst every 30 s.
    Outbox quiet(limits);
    quiet.setAirtime([](size_t) { return 0.5; });
    quiet.operatorActive(0);
    uint64_t t = 60000;                             // well after the operator acted, still present
    quiet.submit(bytes(1), c, t);
    quiet.submit(bytes(1), c, t);                   // rides the same burst
    CHECK_EQ(quiet.release(c, t).size(), (size_t)2);
    quiet.submit(bytes(1), c, t + 1000);
    CHECK(quiet.release(c, t + 1000).empty());
    ch = quiet.takeChanges();
    CHECK(!ch.empty() && ch.back().why == QueuedWhy::Throttle && ch.back().afterS >= 29.0);
    CHECK_EQ(quiet.release(c, t + limits.unpromptedGapMs).size(), (size_t)1);
    // One the operator just asked for goes at once.
    quiet.operatorActive(t + 31000);
    quiet.submit(bytes(1), c, t + 32000);
    CHECK_EQ(quiet.release(c, t + 32000).size(), (size_t)1);

    // A game: the far end's moves, sent to us by name, are answered at
    // once, move after move, with the operator present; each pays its
    // airtime all the same.
    Outbox game(limits);
    game.setAirtime([](size_t) { return 0.5; });
    game.operatorActive(0);
    uint64_t g = 60000;
    for (int move = 0; move < 4; move++)
    {
        uint64_t at = g + (uint64_t)move * 5000;
        game.heardForMe(at, true);
        game.submit(bytes(1), c, at + 1000);
        CHECK_EQ(game.release(c, at + 1000).size(), (size_t)1);
    }
    CHECK(std::fabs(game.secondsLeft(g + 20000) - (limits.seconds - 2.0)) < 1e-9);
    // A broadcast to nobody in particular is no move of ours to answer,
    // and an answer sent 10 s or more after the move is unprompted.
    Outbox open(limits);
    open.setAirtime([](size_t) { return 0.5; });
    open.operatorActive(0);
    open.heardForMe(g, false);
    open.submit(bytes(1), c, g + 1000);
    CHECK_EQ(open.release(c, g + 1000).size(), (size_t)1);
    open.heardForMe(g + 2000, false);
    open.submit(bytes(1), c, g + 3000);
    CHECK(open.release(c, g + 3000).empty());
    Outbox late(limits);
    late.setAirtime([](size_t) { return 0.5; });
    late.operatorActive(0);
    late.submit(bytes(1), c, g);
    CHECK_EQ(late.release(c, g).size(), (size_t)1);
    late.heardForMe(g + 1000, true);
    late.submit(bytes(1), c, g + 1000 + limits.promptedMs);
    CHECK(late.release(c, g + 1000 + limits.promptedMs).empty());
    // With the operator away, answers keep the 30 s gap.
    Outbox away(limits);
    away.setAirtime([](size_t) { return 0.5; });
    away.operatorActive(0);
    uint64_t gone = limits.presentMs + 1000;
    away.heardForMe(gone, true);
    away.submit(bytes(1), c, gone + 500);
    CHECK_EQ(away.release(c, gone + 500).size(), (size_t)1);
    away.heardForMe(gone + 2000, true);
    away.submit(bytes(1), c, gone + 2500);
    CHECK(away.release(c, gone + 2500).empty());
    CHECK_EQ(away.release(c, gone + 500 + limits.unpromptedGapMs).size(), (size_t)1);

    // Stopping rejects what hasn't gone.
    Outbox stopping;
    stopping.operatorActive(0);
    stopping.submit(bytes(1), c, 1);
    stopping.stop();
    ch = stopping.takeChanges();
    CHECK(ch.size() == 1 && ch[0].reason == Reason::Stopped);
}

// A pretend plugin on the far end of a Link: the lines Ragtime wrote it.
struct Plugin
{
    std::vector<json::Value> got;
    std::string requestedCall;
    int menuChanges = 0;
    std::vector<std::string> notes;
    std::vector<Card> cards;

    Link::Callbacks callbacks()
    {
        Link::Callbacks cb;
        cb.write = [this](const std::string& line) {
            CHECK(!line.empty() && line.back() == '\n');
            CHECK(line.find('\n') == line.size() - 1);
            json::Value v;
            std::string error;
            CHECK(json::parse(line.substr(0, line.size() - 1), v, &error));
            got.push_back(v);
        };
        cb.requestCall = [this](const std::string& call, const std::string&) {
            requestedCall = call;
            return std::string();
        };
        cb.chatNote = [this](const std::string&, const std::string& text, const std::string&) {
            notes.push_back(text);
        };
        cb.chatCard = [this](const Card& card) { cards.push_back(card); };
        cb.menuChanged = [this]() { menuChanges++; };
        return cb;
    }

    // The last line with this method, or the answer to this id.
    const json::Value* method(const std::string& name) const
    {
        for (auto it = got.rbegin(); it != got.rend(); ++it)
        {
            const std::string* m = it->stringAt("method");
            if (m != nullptr && *m == name) return &*it;
        }
        return nullptr;
    }
    const json::Value* answer(double id) const
    {
        for (auto it = got.rbegin(); it != got.rend(); ++it)
        {
            auto n = it->numberAt("id");
            if (n && *n == id && it->member("method") == nullptr) return &*it;
        }
        return nullptr;
    }
    size_t count(const std::string& name) const
    {
        size_t n = 0;
        for (const json::Value& v : got)
        {
            const std::string* m = v.stringAt("method");
            if (m != nullptr && *m == name) n++;
        }
        return n;
    }
};

Manifest tictactoe()
{
    Manifest m;
    m.id = "tictactoe";
    m.name = "Tic-tac-toe";
    m.version = "1.0.0";
    m.app = 4;
    m.run = {"python3"};
    return m;
}

// What transport's budget tells: used, the refill clocks, the override
// left; and a queued message told budget from throttle.
void testOutboxBudgetClocks()
{
    Limits limits;
    limits.seconds = 10.0;
    Conditions c = up();
    Outbox box(limits);
    box.setAirtime([](size_t) { return 3.0; });
    box.operatorActive(0);
    // The operator just acted: sends skip the gap for 10 s.
    CHECK_EQ(box.promptedLeftMs(4000), (uint64_t)6000);
    CHECK_EQ(box.promptedLeftMs(10000), (uint64_t)0);
    CHECK_EQ(box.nextRefillMs(0), (uint64_t)0);
    CHECK_EQ(box.fullRefillMs(0), (uint64_t)0);
    box.submit(bytes(1), c, 1000);
    CHECK_EQ(box.release(c, 1000).size(), (size_t)1);
    box.submit(bytes(1), c, 61000);
    CHECK_EQ(box.release(c, 61000).size(), (size_t)1);
    CHECK(std::fabs(box.secondsUsed(70000) - 6.0) < 1e-9);
    CHECK_EQ(box.spends(70000), (size_t)2);
    CHECK_EQ(box.nextRefillMs(70000), (uint64_t)(1000 + limits.windowMs - 70000));
    CHECK_EQ(box.fullRefillMs(70000), (uint64_t)(61000 + limits.windowMs - 70000));
    uint64_t later = 1000 + limits.windowMs;
    CHECK(std::fabs(box.secondsUsed(later) - 3.0) < 1e-9);
    CHECK_EQ(box.nextRefillMs(later), (uint64_t)60000);
    CHECK_EQ(box.fullRefillMs(later), (uint64_t)60000);
    later = 61000 + limits.windowMs;
    CHECK(box.secondsUsed(later) < 1e-9 && box.spends(later) == 0);
    CHECK(box.nextRefillMs(later) == 0 && box.fullRefillMs(later) == 0);

    // Room in the budget, but an unasked burst just went: throttle.
    box.operatorActive(later - 20000);      // present, nothing just asked for
    box.submit(bytes(1), c, later);
    CHECK_EQ(box.release(c, later).size(), (size_t)1);
    box.submit(bytes(1), c, later + 1000);
    CHECK(box.release(c, later + 1000).empty());
    std::vector<Change> ch = box.takeChanges();
    CHECK(!ch.empty() && ch.back().why == QueuedWhy::Throttle && std::fabs(ch.back().afterS - 29.0) < 1e-9);
    CHECK_EQ(box.release(c, later + limits.unpromptedGapMs).size(), (size_t)1);

    // The budget ending later than the gap: budget.
    Limits small = limits;
    small.seconds = 4.0;
    Outbox tight(small);
    tight.setAirtime([](size_t) { return 3.0; });
    tight.operatorActive(0);
    tight.submit(bytes(1), c, 100000);
    CHECK_EQ(tight.release(c, 100000).size(), (size_t)1);
    tight.submit(bytes(1), c, 101000);
    CHECK(tight.release(c, 101000).empty());
    ch = tight.takeChanges();
    CHECK(!ch.empty() && ch.back().why == QueuedWhy::Budget && ch.back().afterS > 500.0);

    // An answer to a message sent to us by name, operator present.
    Outbox game(limits);
    game.operatorActive(0);
    game.heardForMe(200000, true);
    CHECK_EQ(game.promptedLeftMs(203000), (uint64_t)7000);
    // The operator away: no override.
    game.heardForMe(limits.presentMs + 1000, true);
    CHECK_EQ(game.promptedLeftMs(limits.presentMs + 2000), (uint64_t)0);

    // Unrestricted, what it spends is still used, past the budget.
    Outbox loose(limits);
    loose.setAirtime([](size_t) { return 4.0; });
    loose.setUnrestricted(true);
    loose.operatorActive(0);
    for (int i = 0; i < 4; i++) loose.submit(bytes(1), c, 60000);
    CHECK_EQ(loose.release(c, 60000).size(), (size_t)4);
    CHECK(std::fabs(loose.secondsUsed(60000) - 16.0) < 1e-9);
    CHECK(std::fabs(loose.secondsLeft(60000) - limits.seconds) < 1e-9);
}

// Unrestrict airtime (Settings > Plugins): no budget and no gap between
// unasked bursts, the airtime still counted; the holds still hold.
void testOutboxUnrestricted()
{
    Limits limits;
    limits.seconds = 10.0;
    Conditions c = up();
    Outbox box(limits);
    box.setAirtime([](size_t) { return 4.0; });
    box.operatorActive(0);
    box.setUnrestricted(true);
    CHECK(box.unrestricted());
    uint64_t t = 60000;                     // present, but nothing just asked for
    for (int i = 0; i < 5; i++) box.submit(bytes(10), c, t);
    CHECK_EQ(box.release(c, t).size(), (size_t)5);     // 20 s of a 10 s budget
    box.submit(bytes(10), c, t + 1000);
    CHECK_EQ(box.release(c, t + 1000).size(), (size_t)1);  // no 30 s gap
    // It says the whole budget is there, as a plugin weighing its sends sees.
    CHECK(std::fabs(box.secondsLeft(t + 1000) - limits.seconds) < 1e-9);
    // Restricted again, what it spent counts.
    box.setUnrestricted(false);
    CHECK(box.secondsLeft(t + 1000) < 1e-9);
    box.submit(bytes(10), c, t + 2000);
    CHECK(box.release(c, t + 2000).empty());
    std::vector<Change> ch = box.takeChanges();
    CHECK(!ch.empty() && ch.back().why == QueuedWhy::Budget);
    // Ticked again, it goes at once.
    box.setUnrestricted(true);
    CHECK_EQ(box.release(c, t + 3000).size(), (size_t)1);

    // A hold still holds it: paused, and the operator away.
    Outbox held(limits);
    held.setAirtime([](size_t) { return 1.0; });
    held.setUnrestricted(true);
    held.operatorActive(0);
    Conditions paused = up();
    paused.held = Hold::Paused;
    held.submit(bytes(1), paused, 1000);
    CHECK(held.release(paused, 1000).empty());
    Outbox away(limits);
    away.setAirtime([](size_t) { return 1.0; });
    away.setUnrestricted(true);
    away.operatorActive(0);
    uint64_t later = limits.presentMs + 1000;
    away.submit(bytes(1), c, later);
    CHECK(away.release(c, later).empty());
    ch = away.takeChanges();
    CHECK(!ch.empty() && ch.back().held == Hold::Away);
}

void testLinkHello()
{
    Plugin p;
    Link link(tictactoe(), p.callbacks());
    link.setStation({"AG7EW", "CN85pm"});
    link.setConditions(up(), "n10-r1/2", 0);
    CHECK(p.got.empty());       // nothing before hello

    link.onLine(R"({"jsonrpc":"2.0","id":1,"method":"send","params":{"path":"broadcast","data":""}})", 0);
    CHECK(p.answer(1) && p.answer(1)->objectAt("error") &&
          *p.answer(1)->objectAt("error")->numberAt("code") == (double)NOT_STARTED);

    link.onLine(R"({"jsonrpc":"2.0","id":2,"method":"hello","params":{"api":2,"app":4}})", 0);
    CHECK(*p.answer(2)->objectAt("error")->numberAt("code") == (double)API_NOT_SPOKEN);
    CHECK(!link.started());
    CHECK(!link.problem().empty());
    link.onLine(R"({"jsonrpc":"2.0","id":3,"method":"hello","params":{"api":1,"app":1}})", 0);
    CHECK(*p.answer(3)->objectAt("error")->numberAt("code") == (double)WRONG_APP);

    link.onLine(R"({"jsonrpc":"2.0","id":4,"method":"hello","params":{"api":1,"app":4,"name":"TTT","version":"0.1","max_data":224}})",
                0);
    CHECK(link.started());
    const json::Value* r = p.answer(4) ? p.answer(4)->objectAt("result") : nullptr;
    CHECK(r != nullptr);
    if (r != nullptr)
    {
        CHECK_EQ(*r->numberAt("api"), 1.0);
        CHECK_EQ(*r->stringAt("call"), std::string("AG7EW"));
        CHECK_EQ(*r->stringAt("locator"), std::string("CN85pm"));
        CHECK_EQ(*r->objectAt("max_data")->numberAt("broadcast"), 224.0);
        CHECK_EQ(*r->objectAt("max_data")->numberAt("session"), 224.0);
    }
    CHECK_EQ(link.name(), std::string("TTT"));
    const json::Value* t = p.method("transport");
    CHECK(t != nullptr);
    if (t != nullptr)
    {
        const json::Value* params = t->objectAt("params");
        CHECK_EQ(*params->stringAt("host"), std::string("up"));
        CHECK_EQ(*params->objectAt("broadcast")->stringAt("mode"), std::string("n10-r1/2"));
        // Nobody has used the plugin yet: away.
        CHECK_EQ(*params->objectAt("broadcast")->stringAt("held"), std::string("away"));
        CHECK(!*params->objectAt("session")->boolAt("up"));
    }
    // The same conditions again: no new transport line.
    size_t transports = p.count("transport");
    link.setConditions(up(), "n10-r1/2", 10);
    CHECK_EQ(p.count("transport"), transports);
    Conditions c = up();
    c.held = Hold::Paused;
    link.setConditions(c, "n10-r1/2", 20);
    CHECK_EQ(p.count("transport"), transports + 1);

    // A new callsign: station, and limits when the room moves.
    link.setStation({"VE7/KC2ABC", "CN85"});
    CHECK(p.method("station") != nullptr);
    CHECK(p.method("limits") == nullptr);       // 224 is under 225 either way
}

void testLinkSendAndHear()
{
    Plugin p;
    Link link(tictactoe(), p.callbacks());
    link.setStation({"AG7EW", "CN85pm"});
    link.setConditions(up(), "", 0);
    link.onLine(R"({"jsonrpc":"2.0","id":1,"method":"hello","params":{"api":1,"app":4}})", 0);
    link.menuInvoked("new", "K7ABC", "stations", 100);
    CHECK(p.method("menu.invoked") != nullptr);

    link.onLine(R"({"jsonrpc":"2.0","id":2,"method":"send","params":{"path":"broadcast","to":"K7ABC","data":"AQID","notice":"invites K7ABC to tic-tac-toe","start":true}})",
                200);
    const json::Value* r = p.answer(2) ? p.answer(2)->objectAt("result") : nullptr;
    CHECK(r != nullptr && *r->stringAt("state") == "accepted");
    double id = r != nullptr ? *r->numberAt("id") : 0;
    std::vector<Release> out = link.release(300);
    CHECK_EQ(out.size(), (size_t)1);
    if (!out.empty())
    {
        CHECK_EQ(out[0].send.to, std::string("K7ABC"));
        CHECK(out[0].send.data == std::vector<uint8_t>({1, 2, 3}));
        CHECK(out[0].send.start);
    }
    const json::Value* s = p.method("send.state");
    CHECK(s && *s->objectAt("params")->stringAt("state") == "queued" &&
          *s->objectAt("params")->stringAt("why") == "channel" && *s->objectAt("params")->numberAt("id") == id);
    link.transmitted((uint64_t)id, 1795905000, 1795904996);
    s = p.method("send.state");
    CHECK(s && *s->objectAt("params")->stringAt("state") == "transmitted");
    // The record's header time, as the far end's message has it.
    CHECK(s && *s->objectAt("params")->numberAt("made") == 1795904996.0);

    // Bad params: errors, not rejections.
    link.onLine(R"({"jsonrpc":"2.0","id":3,"method":"send","params":{"path":"broadcast","data":"!!"}})", 400);
    CHECK(*p.answer(3)->objectAt("error")->numberAt("code") == (double)INVALID_PARAMS);
    link.onLine(R"({"jsonrpc":"2.0","id":4,"method":"send","params":{"path":"air","data":""}})", 400);
    CHECK(*p.answer(4)->objectAt("error")->numberAt("code") == (double)INVALID_PARAMS);
    // Too big: a rejection, retry no.
    std::string big = base64Encode(std::vector<uint8_t>(300, 1));
    link.onLine("{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"send\",\"params\":{\"path\":\"broadcast\",\"data\":\"" + big +
                    "\"}}",
                400);
    r = p.answer(5) ? p.answer(5)->objectAt("result") : nullptr;
    CHECK(r && *r->stringAt("state") == "rejected" && *r->stringAt("reason") == "too_big" &&
          *r->stringAt("retry") == "no");

    // Heard: once, however often it comes.
    Heard h;
    h.header.callsign = "K7ABC";
    h.header.seq = 9;
    h.header.time = 1795905100;
    h.app.app = 4;
    h.app.to = "AG7EW";
    h.app.data = {9, 8, 7};
    h.heardS = 1795905101;
    h.snr = -7.25;
    h.locator = "DN06";
    link.heard(h, 500);
    link.heard(h, 600);
    CHECK_EQ(p.count("message"), (size_t)1);
    const json::Value* m = p.method("message");
    CHECK(m != nullptr);
    if (m != nullptr)
    {
        const json::Value* params = m->objectAt("params");
        CHECK_EQ(*params->stringAt("from"), std::string("K7ABC"));
        CHECK(*params->boolAt("for_me"));
        CHECK_EQ(*params->stringAt("data"), std::string("CQgH"));
        CHECK_EQ(*params->stringAt("path"), std::string("broadcast"));
        CHECK_EQ(*params->numberAt("snr"), -7.3);
        CHECK_EQ(*params->stringAt("locator"), std::string("DN06"));
    }
    // Another app's: not this plugin's.
    h.app.app = 1;
    h.header.seq = 10;
    link.heard(h, 700);
    CHECK_EQ(p.count("message"), (size_t)1);

    // Ragchews.
    Conditions c = up();
    c.sessionUp = true;
    c.partner = "K7ABC";
    link.setConditions(c, "", 800);
    link.sessionStarted("K7ABC", true);
    const json::Value* sess = p.method("session");
    CHECK(sess && *sess->objectAt("params")->stringAt("state") == "started" &&
          *sess->objectAt("params")->boolAt("has_app"));
    link.onLine(R"({"jsonrpc":"2.0","id":6,"method":"send","params":{"path":"session","data":"AQ=="}})", 900);
    double sid = *p.answer(6)->objectAt("result")->numberAt("id");
    CHECK_EQ(link.release(900).size(), (size_t)1);
    link.transmitted((uint64_t)sid, 1795905200);
    link.sessionEnded("K7ABC", "left_there");
    sess = p.method("session");
    CHECK(sess && *sess->objectAt("params")->stringAt("reason") == "left_there");
    const json::Value* undelivered = sess ? sess->objectAt("params")->arrayAt("undelivered") : nullptr;
    CHECK(undelivered && undelivered->items.size() == 1 && undelivered->items[0].number == sid);
}

void testLinkOtherCalls()
{
    Plugin p;
    Link link(tictactoe(), p.callbacks());
    link.setStation({"AG7EW", ""});
    link.setConditions(up(), "", 0);
    link.onLine(R"({"jsonrpc":"2.0","id":1,"method":"hello","params":{"api":1,"app":4}})", 0);

    link.onLine(R"({"jsonrpc":"2.0","id":2,"method":"menu.set","params":{"items":[{"id":"play","label":"Play tic-tac-toe..."}]}})",
                0);
    CHECK(p.answer(2)->objectAt("result") != nullptr);
    CHECK_EQ(link.menu().shared().size(), (size_t)1);
    link.onLine(R"({"jsonrpc":"2.0","id":3,"method":"menu.set_for","params":{"call":"K7ABC","items":[{"id":"move","label":"Your move"}]}})",
                0);
    CHECK_EQ(link.menu().forStation("K7ABC").size(), (size_t)1);
    CHECK_EQ(p.menuChanges, 2);
    link.onLine(R"({"jsonrpc":"2.0","id":4,"method":"menu.set","params":{"items":"no"}})", 0);
    CHECK(p.answer(4)->objectAt("error") != nullptr);

    link.onLine(R"({"jsonrpc":"2.0","id":5,"method":"session.request_call","params":{"call":"K7ABC","why":"a game"}})", 0);
    CHECK_EQ(p.requestedCall, std::string("K7ABC"));
    CHECK(*p.answer(5)->objectAt("result")->boolAt("asked"));
    link.onLine(R"({"jsonrpc":"2.0","id":6,"method":"session.request_call","params":{"call":"AG7EW"}})", 0);
    CHECK(!*p.answer(6)->objectAt("result")->boolAt("asked"));

    link.onLine(R"({"jsonrpc":"2.0","id":7,"method":"chat.note","params":{"tab":"broadcast","text":"K7ABC played the centre"}})",
                1000);
    link.onLine(R"({"jsonrpc":"2.0","id":8,"method":"chat.note","params":{"tab":"broadcast","text":"too soon"}})", 1500);
    CHECK_EQ(p.notes.size(), (size_t)1);
    CHECK(p.answer(8)->objectAt("result") != nullptr);   // dropped, not refused

    link.onLine(R"({"jsonrpc":"2.0","id":9,"method":"transport.get"})", 2000);
    CHECK(p.answer(9)->objectAt("result")->stringAt("host") != nullptr);
    link.onLine(R"({"jsonrpc":"2.0","id":10,"method":"no.such"})", 2000);
    CHECK(*p.answer(10)->objectAt("error")->numberAt("code") == (double)METHOD_NOT_FOUND);
    link.onLine(R"({"jsonrpc":"2.0","id":11,"method":"ping"})", 2000);
    CHECK(p.answer(11)->objectAt("result") != nullptr);

    // Pings: one now, then not answering once it has waited too long.
    link.tick(3000);
    const json::Value* ping = p.method("ping");
    CHECK(ping != nullptr);
    double pingId = ping ? *ping->numberAt("id") : 0;
    link.tick(3000 + PING_WAIT_MS);
    CHECK(!link.answering());
    link.onLine("{\"jsonrpc\":\"2.0\",\"id\":" + json::write(json::Value::of(pingId)) + ",\"result\":{}}", 14000);
    CHECK(link.answering());

    // Lines that aren't JSON-RPC: ten in a minute and it misbehaves.
    for (int i = 0; i < 9; i++) link.onLine("print debugging", 20000 + i);
    CHECK(!link.misbehaving());
    link.onLine("{\"jsonrpc\":\"1.0\"}", 20010);
    CHECK(link.misbehaving());

    // Shutdown asks, and rejects what waits.
    link.onLine(R"({"jsonrpc":"2.0","id":12,"method":"operator.active"})", 30000);
    link.onLine(R"({"jsonrpc":"2.0","id":13,"method":"send","params":{"path":"broadcast","data":"AQ=="}})", 30000);
    link.shutdown();
    const json::Value* sd = p.method("shutdown");
    CHECK(sd != nullptr);
    const json::Value* st = p.method("send.state");
    CHECK(st && *st->objectAt("params")->stringAt("reason") == "stopped");
    link.onLine("{\"jsonrpc\":\"2.0\",\"id\":" + json::write(*sd->member("id")) + ",\"result\":{}}", 30100);
    CHECK(link.shutdownAnswered());
    CHECK(link.release(30200).empty());
}

void testRpc()
{
    Message m = parseMessage(R"({"jsonrpc":"2.0","id":"a","method":"x","params":[1]})");
    CHECK(m.kind == Message::Kind::Request && m.id.isString() && m.params.isArray());
    m = parseMessage(R"({"jsonrpc":"2.0","method":"x"})");
    CHECK(m.kind == Message::Kind::Notification);
    m = parseMessage(R"({"jsonrpc":"2.0","id":1,"result":null})");
    CHECK(m.kind == Message::Kind::Result);
    m = parseMessage(R"({"jsonrpc":"2.0","id":1,"error":{"code":-1,"message":"no"}})");
    CHECK(m.kind == Message::Kind::Error && m.errorCode == -1 && m.errorMessage == "no");
    CHECK(parseMessage("[]").errorCode == INVALID_REQUEST);
    CHECK(parseMessage("{").errorCode == PARSE_ERROR);
    CHECK(parseMessage(R"({"jsonrpc":"2.0","id":{},"method":"x"})").kind == Message::Kind::Invalid);
    CHECK(parseMessage(R"({"jsonrpc":"2.0","method":"x","params":3})").kind == Message::Kind::Invalid);

    LineBuffer lines(16);
    lines.append("{\"a\":1}\r\n{\"b\"");
    std::vector<std::string> got = lines.takeLines();
    CHECK(got.size() == 1 && got[0] == "{\"a\":1}");
    lines.append(":2}\n");
    got = lines.takeLines();
    CHECK(got.size() == 1 && got[0] == "{\"b\":2}");
    lines.append(std::string(40, 'x') + "\nok\n");
    got = lines.takeLines();
    CHECK(got.size() == 1 && got[0] == "ok");
    CHECK_EQ(lines.overlong(), (size_t)1);

    CHECK_EQ(notificationLine("x", json::Value::null()), std::string("{\"jsonrpc\":\"2.0\",\"method\":\"x\"}\n"));
}

} // namespace

// station.report_locator (docs/PLUGINS.md, "Where reports come from").
void testLinkReportLocator()
{
    Plugin p;
    std::vector<std::string> asked;
    Link::Callbacks cb = p.callbacks();
    cb.reportLocator = [&asked](const std::string& locator) {
        asked.push_back(locator);
        return std::string();
    };
    Manifest m = tictactoe();
    m.locator = true;
    Link link(m, cb);
    link.setStation({"AG7EW", "CN85pm"});
    link.onLine(R"({"jsonrpc":"2.0","id":1,"method":"hello","params":{"api":1,"app":4}})", 0);
    const json::Value* r = p.answer(1) ? p.answer(1)->objectAt("result") : nullptr;
    CHECK(r != nullptr && r->boolAt("locator_override") && !*r->boolAt("locator_override"));
    CHECK(r != nullptr && r->stringAt("report_locator") && r->stringAt("report_locator")->empty());

    // Not ticked: refused, and the app never asked.
    link.onLine(R"({"jsonrpc":"2.0","id":2,"method":"station.report_locator","params":{"locator":"JO22ab"}})", 0);
    r = p.answer(2) ? p.answer(2)->objectAt("result") : nullptr;
    CHECK(r != nullptr && !*r->boolAt("set") && *r->stringAt("reason") == "not_allowed");
    CHECK(asked.empty());

    link.setLocatorOverride(true);
    CHECK(link.locatorOverride());
    const json::Value* limits = p.method("limits");
    CHECK(limits != nullptr && *limits->objectAt("params")->boolAt("locator_override"));
    // Tidied, then handed to the app.
    link.onLine(R"({"jsonrpc":"2.0","id":3,"method":"station.report_locator","params":{"locator":"jo22AB"}})", 0);
    r = p.answer(3) ? p.answer(3)->objectAt("result") : nullptr;
    CHECK(r != nullptr && *r->boolAt("set"));
    CHECK(asked.size() == 1 && asked[0] == "JO22ab");
    // Not a 4- or 6-character locator, or with spaces: refused.
    for (const char* bad : {R"("JO")", R"("JO22a")", R"("ZZ22ab")", R"(" JO22")", R"("JO22ab12")"})
    {
        link.onLine(std::string(R"({"jsonrpc":"2.0","id":4,"method":"station.report_locator","params":{"locator":)") +
                        bad + "}}",
                    0);
        r = p.answer(4) ? p.answer(4)->objectAt("result") : nullptr;
        CHECK(r != nullptr && !*r->boolAt("set") && *r->stringAt("reason") == "bad_locator");
    }
    link.onLine(R"({"jsonrpc":"2.0","id":5,"method":"station.report_locator","params":{"locator":7}})", 0);
    CHECK(p.answer(5) && p.answer(5)->objectAt("error"));
    CHECK_EQ(asked.size(), (size_t)1);
    // null or "": the operator's own again.
    link.onLine(R"({"jsonrpc":"2.0","id":6,"method":"station.report_locator","params":{"locator":null}})", 0);
    CHECK(asked.size() == 2 && asked[1].empty());

    // The app sets it in the station: the plugin hears report_locator.
    link.setStation({"AG7EW", "CN85pm", "JO22ab"});
    const json::Value* st = p.method("station");
    CHECK(st != nullptr && *st->objectAt("params")->stringAt("report_locator") == "JO22ab");
    CHECK(*st->objectAt("params")->stringAt("locator") == "CN85pm");

    // A manifest that doesn't ask: never, ticked or not.
    Plugin q;
    Link plain(tictactoe(), q.callbacks());
    plain.setLocatorOverride(true);
    CHECK(!plain.locatorOverride());

    // Unrestricted: transport's budget says so.
    link.setConditions(up(), "n10-r1/2", 0);
    link.setUnrestricted(true);
    link.setConditions(up(), "n10-r1/2", 10);
    const json::Value* t = p.method("transport");
    CHECK(t != nullptr && t->objectAt("params")->objectAt("budget")->boolAt("unrestricted"));
}

// state.get (docs/PLUGINS.md, "Reading the station"): only for a plugin
// whose manifest asks ("desk": "read") and that the operator lets read.
void testLinkStateGet()
{
    // The manifest: "read" only.
    Manifest m;
    std::string error;
    const std::string base = R"({"id":"scout","name":"Scout","version":"1","api":1,"app":4,"run":["x"])";
    CHECK(parseManifest(base + R"(,"desk":"read"})", m, error));
    CHECK(m.deskRead);
    CHECK(parseManifest(base + "}", m, error) && !m.deskRead);
    CHECK(!parseManifest(base + R"(,"desk":"operate"})", m, error));
    CHECK(!parseManifest(base + R"(,"desk":true})", m, error));

    Plugin p;
    std::vector<std::vector<std::string>> asked;
    Link::Callbacks cb = p.callbacks();
    cb.deskState = [&asked](const std::vector<std::string>& sections) {
        asked.push_back(sections);
        json::Value v = json::Value::object();
        for (const std::string& s : sections) v.set(s, json::Value::object());
        return v;
    };
    Manifest scout = tictactoe();
    scout.deskRead = true;
    Link link(scout, cb);
    link.setStation({"AG7EW", "CN85pm"});
    link.onLine(R"({"jsonrpc":"2.0","id":1,"method":"hello","params":{"api":1,"app":4}})", 0);
    const json::Value* r = p.answer(1) ? p.answer(1)->objectAt("result") : nullptr;
    CHECK(r != nullptr && r->boolAt("desk_read") && !*r->boolAt("desk_read"));

    // Not ticked: refused, and the app never asked.
    link.onLine(R"({"jsonrpc":"2.0","id":2,"method":"state.get","params":{"sections":["rig"]}})", 0);
    const json::Value* e = p.answer(2) ? p.answer(2)->objectAt("error") : nullptr;
    CHECK(e != nullptr && *e->numberAt("code") == NOT_ALLOWED);
    CHECK(asked.empty());

    link.setDeskRead(true);
    CHECK(link.deskRead());
    const json::Value* limits = p.method("limits");
    CHECK(limits != nullptr && *limits->objectAt("params")->boolAt("desk_read"));
    link.onLine(R"({"jsonrpc":"2.0","id":3,"method":"state.get","params":{"sections":["rig","gear","rig"]}})", 0);
    r = p.answer(3) ? p.answer(3)->objectAt("result") : nullptr;
    CHECK(r != nullptr && r->objectAt("rig") && r->objectAt("gear") && !r->member("stations"));
    CHECK(asked.size() == 1 && asked[0] == std::vector<std::string>({"rig", "gear"}));
    // No sections: all of them, in order.
    link.onLine(R"({"jsonrpc":"2.0","id":4,"method":"state.get"})", 0);
    CHECK(asked.size() == 2 && asked[1] == deskSections());
    // A section that isn't one, or not a list: refused.
    link.onLine(R"({"jsonrpc":"2.0","id":5,"method":"state.get","params":{"sections":["dial"]}})", 0);
    e = p.answer(5) ? p.answer(5)->objectAt("error") : nullptr;
    CHECK(e != nullptr && *e->numberAt("code") == INVALID_PARAMS);
    link.onLine(R"({"jsonrpc":"2.0","id":6,"method":"state.get","params":{"sections":"rig"}})", 0);
    e = p.answer(6) ? p.answer(6)->objectAt("error") : nullptr;
    CHECK(e != nullptr && *e->numberAt("code") == INVALID_PARAMS);
    CHECK_EQ(asked.size(), (size_t)2);

    // A manifest that doesn't ask: never, ticked or not.
    Plugin q;
    Link plain(tictactoe(), q.callbacks());
    plain.setDeskRead(true);
    CHECK(!plain.deskRead());
    plain.onLine(R"({"jsonrpc":"2.0","id":1,"method":"hello","params":{"api":1,"app":4}})", 0);
    plain.onLine(R"({"jsonrpc":"2.0","id":2,"method":"state.get"})", 0);
    e = q.answer(2) ? q.answer(2)->objectAt("error") : nullptr;
    CHECK(e != nullptr && *e->numberAt("code") == NOT_ALLOWED);
}

// transport's budget clocks: sent with what is now, and transport goes
// again when a spend comes or goes or the override ends, never as the
// clocks count down.
void testLinkBudgetClocks()
{
    Plugin p;
    Link link(tictactoe(), p.callbacks());
    link.setStation({"AG7EW", "CN85pm"});
    link.setConditions(up(), "", 0);
    link.onLine(R"({"jsonrpc":"2.0","id":1,"method":"hello","params":{"api":1,"app":4}})", 0);
    auto transports = [&p]() {
        size_t n = 0;
        for (const json::Value& v : p.got)
        {
            const std::string* m = v.stringAt("method");
            if (m != nullptr && *m == "transport") n++;
        }
        return n;
    };
    auto budget = [&p]() {
        const json::Value* t = p.method("transport");
        return t != nullptr ? t->objectAt("params")->objectAt("budget") : nullptr;
    };
    const json::Value* b = budget();
    CHECK(b != nullptr && *b->numberAt("limit_s") == 60.0 && *b->numberAt("used_s") == 0.0);
    CHECK(b != nullptr && *b->numberAt("next_refill_s") == 0.0 && *b->numberAt("full_refill_s") == 0.0);
    CHECK(b != nullptr && *b->numberAt("override_remaining_s") == 0.0);

    // The operator acts: the override starts.
    link.menuInvoked("new", "K7ABC", "stations", 100);
    link.setConditions(up(), "", 200);
    b = budget();
    CHECK(b != nullptr && *b->numberAt("override_remaining_s") > 9.0 && *b->numberAt("override_remaining_s") <= 10.0);
    link.onLine(R"({"jsonrpc":"2.0","id":2,"method":"send","params":{"path":"broadcast","data":"AQID"}})", 300);
    CHECK_EQ(link.release(300).size(), (size_t)1);
    link.setConditions(up(), "", 400);
    b = budget();
    double used = b != nullptr ? *b->numberAt("used_s") : 0.0;
    CHECK(used > 0.0);
    CHECK(b != nullptr && std::fabs(*b->numberAt("seconds_left") - (60.0 - used)) < 0.11);
    CHECK(b != nullptr && std::fabs(*b->numberAt("next_refill_s") - 599.9) < 1e-9);
    CHECK(b != nullptr && std::fabs(*b->numberAt("full_refill_s") - 599.9) < 1e-9);
    size_t n = transports();
    // Counting down is not news.
    for (uint64_t ms = 1000; ms < 10000; ms += 1000) link.setConditions(up(), "", ms);
    CHECK_EQ(transports(), n);
    // The override ends: news.
    link.setConditions(up(), "", 10200);
    CHECK_EQ(transports(), n + 1);
    b = budget();
    CHECK(b != nullptr && *b->numberAt("override_remaining_s") == 0.0);
    CHECK(b != nullptr && std::fabs(*b->numberAt("next_refill_s") - 590.1) < 1e-9);
    for (uint64_t ms = 11000; ms < 600000; ms += 7000) link.setConditions(up(), "", ms);
    CHECK_EQ(transports(), n + 1);
    // The spend falls out of the window: news.
    link.setConditions(up(), "", 600300);
    CHECK_EQ(transports(), n + 2);
    b = budget();
    CHECK(b != nullptr && *b->numberAt("used_s") == 0.0 && *b->numberAt("next_refill_s") == 0.0);
    // transport.get has the clocks too.
    link.onLine(R"({"jsonrpc":"2.0","id":3,"method":"transport.get"})", 600400);
    const json::Value* got = p.answer(3) ? p.answer(3)->objectAt("result") : nullptr;
    CHECK(got != nullptr && got->objectAt("budget")->numberAt("full_refill_s").has_value());

    // Unrestricted, the override has no end: null.
    link.setUnrestricted(true);
    link.setConditions(up(), "", 600500);
    b = budget();
    CHECK(b != nullptr && b->member("override_remaining_s") != nullptr && b->member("override_remaining_s")->isNull());
    CHECK(b != nullptr && *b->boolAt("unrestricted"));
}

void testLinkCards()
{
    Plugin p;
    Link link(tictactoe(), p.callbacks());
    link.setStation({"AG7EW", ""});
    link.setConditions(up(), "", 0);
    link.onLine(R"({"jsonrpc":"2.0","id":1,"method":"hello","params":{"api":1,"app":4}})", 0);
    CHECK(*p.answer(1)->objectAt("result")->boolAt("cards"));

    // A card with a picture and buttons.
    link.onLine(R"({"jsonrpc":"2.0","id":2,"method":"chat.card","params":{"tab":"broadcast","text":"K7ABC played","id":"game-1","call":"K7ABC",)"
                R"("picture":{"width":120,"height":40,"ops":[["brush","@highlight"],["rect",0,0,120,40]]},)"
                R"("buttons":[{"id":"open","label":"Open"},{"id":"resign","label":"Resign"}]}})",
                1000);
    CHECK(p.answer(2)->objectAt("result") != nullptr);
    CHECK_EQ(p.cards.size(), (size_t)1);
    if (!p.cards.empty())
    {
        const Card& c = p.cards[0];
        CHECK_EQ(c.tab, std::string("broadcast"));
        CHECK_EQ(c.id, std::string("game-1"));
        CHECK_EQ(c.call, std::string("K7ABC"));
        CHECK(c.width == 120 && c.height == 40 && c.ops.size() == 2 && !c.update);
        CHECK(c.background.theme == ThemeColour::Window);
        CHECK(c.buttons.size() == 2 && c.buttons[1].id == "resign" && c.buttons[1].label == "Resign");
    }

    // Refused: buttons with no id, nothing to show, too wide, five buttons, a bad tab.
    link.onLine(R"({"jsonrpc":"2.0","id":3,"method":"chat.card","params":{"tab":"broadcast","text":"x","buttons":[{"id":"a","label":"A"}]}})",
                5000);
    link.onLine(R"({"jsonrpc":"2.0","id":4,"method":"chat.card","params":{"tab":"broadcast","text":""}})", 5000);
    link.onLine(R"({"jsonrpc":"2.0","id":5,"method":"chat.card","params":{"tab":"broadcast","text":"x","picture":{"width":481,"height":9,"ops":[]}}})",
                5000);
    link.onLine(R"({"jsonrpc":"2.0","id":6,"method":"chat.card","params":{"tab":"broadcast","text":"x","id":"c","buttons":[)"
                R"({"id":"a","label":"A"},{"id":"b","label":"B"},{"id":"c","label":"C"},{"id":"d","label":"D"},{"id":"e","label":"E"}]}})",
                5000);
    link.onLine(R"({"jsonrpc":"2.0","id":7,"method":"chat.card","params":{"tab":"files","text":"x"}})", 5000);
    for (int id = 3; id <= 7; id++)
        CHECK(p.answer(id) && p.answer(id)->objectAt("error") &&
              *p.answer(id)->objectAt("error")->numberAt("code") == (double)INVALID_PARAMS);
    CHECK_EQ(p.cards.size(), (size_t)1);

    // Sent again under its id: an update, shown at once, then held to one per CARD_UPDATE_MS, the latest kept.
    link.onLine(R"({"jsonrpc":"2.0","id":8,"method":"chat.card","params":{"tab":"broadcast","text":"K7ABC won","id":"game-1"}})",
                6000);
    CHECK(p.cards.size() == 2 && p.cards.back().update && p.cards.back().text == "K7ABC won");
    link.onLine(R"({"jsonrpc":"2.0","id":9,"method":"chat.card","params":{"tab":"broadcast","text":"one","id":"game-1"}})", 6050);
    link.onLine(R"({"jsonrpc":"2.0","id":10,"method":"chat.card","params":{"tab":"broadcast","text":"two","id":"game-1"}})", 6100);
    CHECK_EQ(p.cards.size(), (size_t)2);
    link.tick(6100);
    CHECK_EQ(p.cards.size(), (size_t)2);
    link.tick(6000 + CARD_UPDATE_MS);
    CHECK(p.cards.size() == 3 && p.cards.back().text == "two" && p.cards.back().update);
    link.tick(7000);
    CHECK_EQ(p.cards.size(), (size_t)3);

    // A new card shares the notes' gap: too soon after the last, it's dropped, not refused.
    link.onLine(R"({"jsonrpc":"2.0","id":11,"method":"chat.card","params":{"tab":"session","text":"new"}})", 7000);
    link.onLine(R"({"jsonrpc":"2.0","id":12,"method":"chat.card","params":{"tab":"session","text":"too soon"}})", 7500);
    CHECK(p.cards.size() == 4 && p.cards.back().text == "new" && !p.cards.back().update);
    CHECK(p.answer(12)->objectAt("result") != nullptr);

    // Clicks go back to the plugin.
    link.cardClicked("broadcast", "game-1", "open", 8000);
    const json::Value* click = p.method("card.clicked");
    CHECK(click != nullptr);
    if (click != nullptr)
    {
        const json::Value* params = click->objectAt("params");
        CHECK_EQ(*params->stringAt("tab"), std::string("broadcast"));
        CHECK_EQ(*params->stringAt("id"), std::string("game-1"));
        CHECK_EQ(*params->stringAt("button"), std::string("open"));
    }
    link.cardClicked("broadcast", "", "", 8100);    // no id: nothing to tell
    CHECK_EQ(p.count("card.clicked"), (size_t)1);
}

int main()
{
    testJson();
    testBase64();
    testLinkStateGet();
    testAppRecord();
    testSealedAppRecord();
    testRoom();
    testManifest();
    testMenu();
    testRpc();
    testOutboxChecks();
    testOutboxStates();
    testOutboxHolds();
    testOutboxBudget();
    testOutboxUnrestricted();
    testOutboxBudgetClocks();
    testLinkHello();
    testLinkSendAndHear();
    testLinkOtherCalls();
    testLinkCards();
    testLinkReportLocator();
    testLinkBudgetClocks();
    return ragtime_test::finish();
}
