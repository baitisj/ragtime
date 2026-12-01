// The desktop seat's wire (client::Wire): a Station on a fake data2g-host as
// the desk, and a phone seated on it in memory. Pairing with the code, a
// wrong code and the tries running out, resuming with the token, the
// snapshot whole and then in parts, actions, uploads sent as files, byte
// requests, and what a phone may not ask for.
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "ragtime/client/Mdns.h"
#include "ragtime/client/Station.h"
#include "ragtime/client/Wire.h"
#include "Check.h"
#include "FakeHost.h"
#include "Phone.h"

using namespace ragtime;
using namespace ragtime_test;

namespace
{
// A Station serving a phone, as MainFrame does on the desktop.
struct StationDesk : client::Desk
{
    explicit StationDesk(Phone& p) : phone(p) {}
    std::string deskSnapshot(uint64_t t) override { return phone.client.snapshot(t); }
    bool deskAction(const std::string& name, const std::string& value, uint64_t t, std::string&) override
    {
        return phone.client.action(name, value, t);
    }
    std::vector<uint8_t> deskLiveBytes(const std::string& key) override { return phone.client.pictureBytes(key, now); }
    std::string deskUploadFolder() override { return phone.folder + "/seat"; }
    Phone& phone;
};

void trade(client::SeatHost& host, client::SeatClient& seat)
{
    host.receive(seat.output(), now);
    seat.receive(host.output(), now);
    host.tick(now);
    seat.tick(now);
}

template <typename Done>
bool run(FakeAir& air, std::vector<Phone*> phones, std::vector<std::pair<client::SeatHost*, client::SeatClient*>> seats,
         Done done, int steps = 6000)
{
    for (int i = 0; i < steps; i++)
    {
        if (done()) return true;
        air.step(1);
        for (Phone* p : phones) p->pump();
        for (auto& s : seats) trade(*s.first, *s.second);
        now += 10;
    }
    return done();
}

// A desk whose snapshot the test writes, for the wire's own rules.
struct ScriptDesk : client::Desk
{
    std::string snap = "{\"a\":1,\"b\":2}";
    std::string folder;
    std::string deskSnapshot(uint64_t) override { return snap; }
    bool deskAction(const std::string&, const std::string&, uint64_t, std::string&) override
    {
        snap = "{\"a\":5,\"b\":2}";
        return true;
    }
    std::vector<uint8_t> deskLiveBytes(const std::string&) override
    {
        return std::vector<uint8_t>(client::wire::MAX_GET_BYTES + 1, 1);
    }
    std::string deskUploadFolder() override { return folder; }
};

// How many lines of out have "t" as type.
size_t count(const std::string& out, const std::string& type)
{
    size_t n = 0;
    for (auto at = out.find("\"t\":\"" + type + "\""); at != std::string::npos; at = out.find("\"t\":\"" + type + "\"", at + 1)) n++;
    return n;
}

std::vector<uint8_t> bytesOf(const std::string& text) { return std::vector<uint8_t>(text.begin(), text.end()); }

// The path of the first "files" row named so whose key starts with kind.
std::string pathIn(const std::string& snapshot, const std::string& name)
{
    auto at = snapshot.find("\"name\":\"" + name + "\"");
    while (at != std::string::npos)
    {
        const auto start = snapshot.rfind('{', at), end = snapshot.find('}', at);
        const Row row{snapshot.substr(start, end - start + 1)};
        if (row.text("key").rfind("h:", 0) == 0 && !row.text("path").empty()) return row.text("path");
        at = snapshot.find("\"name\":\"" + name + "\"", end);
    }
    return {};
}
} // namespace

int main()
{
    // HMAC-SHA256, RFC 4231 test cases 1 and 2.
    CHECK_EQ(client::wire::hmacHex(std::string(20, '\x0b'), "Hi There"),
             std::string("b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7"));
    CHECK_EQ(client::wire::hmacHex("Jefe", "what do ya want for nothing?"),
             std::string("5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"));
    // A key longer than the block is hashed first (test case 6).
    CHECK_EQ(client::wire::hmacHex(std::string(131, '\xaa'), "Test Using Larger Than Block-Size Key - Hash Key First"),
             std::string("60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54"));
    const std::string code = client::wire::newCode();
    CHECK(code.size() == 6 && code.find_first_not_of("0123456789") == std::string::npos);
    CHECK_EQ(client::wire::sentPath("file-offer", std::string("W1AW") + '\0' + "/x/y.bin"), std::string("/x/y.bin"));
    CHECK_EQ(client::wire::sentPath("file-receive", "s:3"), std::string());

    // mDNS: a phone's question is for us, and our answer names the seat.
    {
        client::mdns::Service service;
        service.instance = "Ragtime AG7EW/P";
        service.host = client::mdns::hostLabel("Ragtime AG7EW/P");
        CHECK_EQ(service.host, std::string("ragtime-ag7ew-p"));
        service.port = client::wire::DEFAULT_PORT;
        service.address = {192, 168, 1, 20};
        service.txt = {"seat=1", "call=AG7EW/P"};
        std::vector<uint8_t> question = client::mdns::query();
        auto asked = client::mdns::asks(question, service, client::mdns::PORT);
        CHECK(asked.asks && !asked.unicast);
        question[question.size() - 2] |= 0x80; // QU: answer me directly
        CHECK(client::mdns::asks(question, service, client::mdns::PORT).unicast);
        CHECK(client::mdns::asks(client::mdns::query("_ipp._tcp"), service, client::mdns::PORT).asks == false);
        auto oneShot = client::mdns::query();
        oneShot[0] = 0x12;
        oneShot[1] = 0x34;
        asked = client::mdns::asks(oneShot, service, 50000);
        CHECK(asked.asks && asked.unicast && asked.id == 0x1234);
        const auto reply = client::mdns::answer(service, 120, asked.id);
        CHECK(reply[0] == 0x12 && reply[1] == 0x34);
        CHECK(!client::mdns::asks(reply, service, client::mdns::PORT).asks); // an answer asks nothing
        const auto seen = client::mdns::found(reply);
        CHECK(seen.has_value());
        CHECK_EQ(seen->instance, std::string("Ragtime AG7EW/P"));
        CHECK_EQ(seen->port, client::wire::DEFAULT_PORT);
        CHECK(seen->address == service.address);
        CHECK(!client::mdns::found(question).has_value());
        CHECK(!client::mdns::found(std::vector<uint8_t>(reply.begin(), reply.begin() + 40)).has_value());
    }

    const auto base = std::filesystem::temp_directory_path() /
        ("ragtime-seat-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    FakeAir air;
    FakeHost hostA(air), hostB(air);
    for (FakeHost* h : {&hostA, &hostB}) h->setIdleBroadcastMs(1);
    Phone a("TESTA", (base / "a").string(), hostA.kissPort(), hostA.commandPort());
    Phone b("TESTB", (base / "b").string(), hostB.kissPort(), hostB.commandPort());
    std::vector<Phone*> both = {&a, &b};
    CHECK(run(air, both, {}, [&] { return a.has("ready", "true") && b.has("ready", "true"); }));

    StationDesk desk(a);
    client::Pairing pairing;

    // Pairing closed: refused.
    {
        client::SeatHost host(desk, pairing, "Ragtime test", "TESTA", now);
        client::SeatClient seat("Pixel", "123456", "", "");
        CHECK(run(air, both, {{&host, &seat}}, [&] { return seat.state() == client::SeatClient::State::Refused; }, 50));
        CHECK(seat.why().find("Pairing is closed") == 0);
        CHECK_EQ(seat.reason(), std::string("pairing-closed"));
        CHECK(host.finished());
    }

    pairing.open("123456");
    // A wrong code: refused and counted.
    {
        client::SeatHost host(desk, pairing, "Ragtime test", "TESTA", now);
        client::SeatClient seat("Pixel", "654321", "", "");
        CHECK(run(air, both, {{&host, &seat}}, [&] { return seat.state() == client::SeatClient::State::Refused; }, 50));
        CHECK_EQ(seat.why(), std::string("Wrong code"));
        CHECK_EQ(seat.reason(), std::string("wrong-code"));
        CHECK(seat.token().empty());
        CHECK_EQ(pairing.triesLeft(), client::wire::PAIR_TRIES - 1);
        CHECK(pairing.phones().empty());
    }

    // The right code: paired, the token the same at both ends, a new code
    // for the next phone, and the snapshot whole.
    client::SeatHost host(desk, pairing, "Ragtime test", "TESTA", now);
    client::SeatClient seat("Pixel", "123456", "", "");
    CHECK(run(air, both, {{&host, &seat}}, [&] { return seat.state() == client::SeatClient::State::Ready && seat.rev() > 0; }, 50));
    CHECK_EQ(seat.deskCall(), std::string("TESTA"));
    CHECK_EQ(pairing.phones().size(), (size_t)1);
    CHECK_EQ(pairing.phones()[0].token, seat.token());
    CHECK_EQ(pairing.phones()[0].id, seat.id());
    CHECK_EQ(pairing.phones()[0].name, std::string("Pixel"));
    CHECK_EQ(host.phoneName(), std::string("Pixel"));
    CHECK(pairing.isOpen() && pairing.code() != "123456");
    CHECK(seat.snapshot().find("\"ready\":true") != std::string::npos);
    const std::string phoneId = seat.id(), token = seat.token();

    // An action: a broadcast line, heard by the other station, and the
    // phone's snapshot following in parts.
    const uint64_t revBefore = seat.rev();
    const uint64_t said = seat.act("broadcast", "hello from the phone");
    std::optional<client::SeatClient::Done> done;
    CHECK(run(air, both, {{&host, &seat}}, [&] { return (done = seat.take(said)).has_value(); }, 50));
    CHECK(done->ok);
    CHECK(run(air, both, {{&host, &seat}}, [&] {
        return b.client.snapshot(now).find("hello from the phone") != std::string::npos &&
               seat.snapshot().find("hello from the phone") != std::string::npos;
    }));
    CHECK(seat.rev() > revBefore);
    // Within the snapshot gap, the phone's merged copy is the desk's own.
    CHECK(run(air, both, {{&host, &seat}}, [&] { return seat.snapshot() == a.client.snapshot(now); }, 100));

    // An unknown action fails with the reason.
    const uint64_t odd = seat.act("juggle", "");
    CHECK(run(air, both, {{&host, &seat}}, [&] { return (done = seat.take(odd)).has_value(); }, 50));
    CHECK(!done->ok && done->error == "Unknown action");

    // A file the phone has: uploaded, then offered in a ragchew from the
    // desk, received and saved at the other end.
    const uint64_t calling = seat.act("call", "TESTB");
    CHECK(run(air, both, {{&host, &seat}}, [&] { return (done = seat.take(calling)).has_value(); }, 50));
    CHECK(done->ok);
    CHECK(run(air, both, {{&host, &seat}}, [&] { return a.has("phase", "2") && b.has("phase", "2"); }));
    std::string note;
    for (int i = 0; i < 70000; i++) note += (char)((i * 37 + (i >> 7)) & 0xff); // two chunks
    const uint64_t up = seat.put("note.bin", bytesOf(note));
    CHECK(run(air, both, {{&host, &seat}}, [&] { return (done = seat.take(up)).has_value(); }, 50));
    CHECK(done->ok);
    const std::string uploaded = done->path;
    CHECK(uploaded.find(a.folder + "/seat/") == 0);
    const uint64_t offered = seat.act("file-offer", std::string("TESTB") + '\0' + uploaded);
    CHECK(run(air, both, {{&host, &seat}}, [&] { return (done = seat.take(offered)).has_value(); }, 50));
    CHECK(done->ok);
    CHECK(run(air, both, {{&host, &seat}}, [&] { return b.row("note.bin", "s").flag("receive"); }));
    CHECK(b.client.action("file-receive", b.row("note.bin", "s").text("key"), now));
    CHECK(run(air, both, {{&host, &seat}}, [&] { return !pathIn(seat.snapshot(), "note.bin").empty(); }, 20000));
    // The phone fetches the sent file back by the path its snapshot named.
    const uint64_t fetched = seat.get("p:" + pathIn(seat.snapshot(), "note.bin"));
    CHECK(run(air, both, {{&host, &seat}}, [&] { return (done = seat.take(fetched)).has_value(); }, 50));
    CHECK(done->ok);
    CHECK(done->bytes == bytesOf(note));

    // What a phone may not do: fetch a file no snapshot named, send a file
    // it didn't upload, upload more than 300 KB.
    const auto secret = base / "a" / "number";
    const uint64_t peek = seat.get("p:" + secret.string());
    CHECK(run(air, both, {{&host, &seat}}, [&] { return (done = seat.take(peek)).has_value(); }, 50));
    CHECK(!done->ok && done->error.find("Not a file") == 0);
    const uint64_t sneak = seat.act("file-offer", std::string("TESTB") + '\0' + secret.string());
    CHECK(run(air, both, {{&host, &seat}}, [&] { return (done = seat.take(sneak)).has_value(); }, 50));
    CHECK(!done->ok && done->error.find("uploaded") != std::string::npos);
    const uint64_t huge = seat.put("huge.bin", std::vector<uint8_t>(client::wire::MAX_UPLOAD_BYTES + 1, 7));
    CHECK(run(air, both, {{&host, &seat}}, [&] { return (done = seat.take(huge)).has_value(); }, 50));
    CHECK(!done->ok);
    CHECK(!std::filesystem::exists(base / "a" / "seat" / "huge.bin"));
    // A live picture key with nothing behind it: no bytes, no error.
    const uint64_t none = seat.get("b:999");
    CHECK(run(air, both, {{&host, &seat}}, [&] { return (done = seat.take(none)).has_value(); }, 50));
    CHECK(done->ok && done->bytes.empty());
    CHECK(!host.finished());

    // Back again with the token: no code needed. A wrong token is refused.
    {
        client::SeatHost again(desk, pairing, "Ragtime test", "TESTA", now);
        client::SeatClient phone("Pixel", "", phoneId, token);
        CHECK(run(air, both, {{&again, &phone}}, [&] { return phone.state() == client::SeatClient::State::Ready && phone.rev() > 0; }, 50));
        CHECK(phone.snapshot().find("hello from the phone") != std::string::npos);
        client::SeatHost third(desk, pairing, "Ragtime test", "TESTA", now);
        client::SeatClient stranger("Pixel", "", phoneId, std::string(64, 'a'));
        CHECK(run(air, both, {{&third, &stranger}}, [&] { return stranger.state() == client::SeatClient::State::Refused; }, 50));
        CHECK_EQ(stranger.why(), std::string("Not paired"));
        CHECK_EQ(stranger.reason(), std::string("not-paired"));
    }

    // The phones kept as text, and read back.
    client::Pairing kept;
    kept.load(pairing.save() + "garbage line\n");
    CHECK_EQ(kept.phones().size(), (size_t)1);
    CHECK_EQ(kept.phones()[0].token, token);
    CHECK_EQ(kept.phones()[0].name, std::string("Pixel"));
    CHECK(kept.forget(phoneId) && kept.phones().empty());

    // Five wrong codes close pairing.
    for (int i = 0; i < client::wire::PAIR_TRIES; i++)
    {
        client::SeatHost h(desk, pairing, "Ragtime test", "TESTA", now);
        client::SeatClient s("Guess", "000000" == pairing.code() ? "111111" : "000000", "", "");
        CHECK(run(air, both, {{&h, &s}}, [&] { return s.state() == client::SeatClient::State::Refused; }, 50));
    }
    CHECK(!pairing.isOpen());

    // A line that isn't JSON ends the connection; silence does too.
    {
        client::SeatHost h(desk, pairing, "Ragtime test", "TESTA", now);
        h.receive(std::string("nonsense\n"), now);
        CHECK(h.finished());
        client::SeatHost quiet(desk, pairing, "Ragtime test", "TESTA", now);
        quiet.tick(now + client::wire::DEAD_MS + 1);
        CHECK(quiet.finished());
    }
    // The wire's own rules, on a desk the test writes.
    {
        ScriptDesk script;
        script.folder = (base / "script").string();
        client::Pairing pairs;
        pairs.open("222222");
        uint64_t t = now;
        client::SeatHost h(script, pairs, "Ragtime test", "TESTA", t);
        client::SeatClient s("Pixel", "222222", "", "");
        auto swap = [&] {
            h.receive(s.output(), t);
            s.receive(h.output(), t);
        };
        swap();
        swap();
        CHECK(s.state() == client::SeatClient::State::Ready);
        CHECK_EQ(s.snapshot(), script.snap);

        // An action's snapshot goes before its answer.
        s.act("anything", "");
        h.receive(s.output(), t);
        std::string out = h.output();
        CHECK(out.find("\"t\":\"snap\"") < out.find("\"t\":\"done\""));
        s.receive(out, t);
        CHECK_EQ(s.snapshot(), script.snap);

        // A member gone: the whole snapshot, so the phone loses it too.
        script.snap = "{\"a\":5}";
        t += client::wire::SNAPSHOT_GAP_MS;
        h.tick(t);
        out = h.output();
        CHECK(out.find("\"whole\":true") != std::string::npos);
        s.receive(out, t);
        CHECK_EQ(s.snapshot(), script.snap);

        // Parts that don't follow on: one resync, the rest let go until
        // the whole comes.
        s.receive("{\"t\":\"snap\",\"rev\":90,\"base\":89,\"changed\":{\"a\":7}}\n"
                  "{\"t\":\"snap\",\"rev\":91,\"base\":90,\"changed\":{\"a\":8}}\n", t);
        out = s.output();
        CHECK_EQ(count(out, "resync"), (size_t)1);
        CHECK_EQ(s.snapshot(), script.snap);
        h.receive(out, t);
        s.receive(h.output(), t);
        CHECK_EQ(s.snapshot(), script.snap);
        s.receive("{\"t\":\"snap\",\"rev\":99,\"base\":98,\"changed\":{\"a\":9}}\n", t);
        CHECK_EQ(count(s.output(), "resync"), (size_t)1); // asks again once the whole came

        // An upload refused at its first chunk is answered once.
        h.receive("{\"t\":\"put\",\"id\":40,\"name\":\"x\",\"from\":0,\"data\":\"!!\",\"last\":false}\n"
                  "{\"t\":\"put\",\"id\":40,\"name\":\"x\",\"from\":49152,\"data\":\"AA==\",\"last\":true}\n", t);
        CHECK_EQ(count(h.output(), "put-done"), (size_t)1);

        // A live picture too big to fetch is an error, not a part of it.
        const uint64_t big = s.get("b:1");
        h.receive(s.output(), t);
        s.receive(h.output(), t);
        auto got = s.take(big);
        CHECK(got.has_value() && !got->ok && got->error.find("too big") != std::string::npos);

        // Forgotten in the Phones window: refused at once, to pair again.
        CHECK(pairs.forget(s.id()));
        h.tick(t);
        s.receive(h.output(), t);
        CHECK(h.finished());
        CHECK(s.state() == client::SeatClient::State::Refused);
        CHECK_EQ(s.reason(), std::string("not-paired"));
        // Nothing after a refusal counts.
        s.receive("{\"t\":\"snap\",\"rev\":1,\"whole\":true,\"snapshot\":{\"z\":1}}\n", t);
        CHECK_EQ(s.snapshot(), script.snap);

        // A desktop speaking another version of the seat.
        client::SeatClient newer("Pixel", "222222", "", "");
        newer.receive("{\"t\":\"hello\",\"seat\":2,\"nonce\":\"" + std::string(32, 'a') + "\"}\n", t);
        CHECK(newer.state() == client::SeatClient::State::Refused);
        CHECK_EQ(newer.reason(), std::string("version"));
        CHECK(newer.output().empty());

        // A phone that never pairs or resumes, and one sending a line too long.
        client::SeatHost slow(script, pairs, "Ragtime test", "TESTA", t);
        slow.receive(std::string("{\"t\":\"ping\"}\n"), t + client::wire::HANDSHAKE_MS);
        slow.tick(t + client::wire::HANDSHAKE_MS + 1);
        CHECK(slow.finished());
        CHECK(slow.output().find("\"reason\":\"protocol\"") != std::string::npos);
        client::SeatHost greedy(script, pairs, "Ragtime test", "TESTA", t);
        greedy.receive(std::string(client::wire::SERVER_MAX_LINE + 10, 'x') + "\n", t);
        CHECK(greedy.finished());
    }
    std::filesystem::remove_all(base);
    return ragtime_test::finish();
}
