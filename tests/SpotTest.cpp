// Spotting to PSKReporter: the IPFIX bytes, the Spotter's rules, the MQTT
// codec and the feed's spots (core/src/spot/, docs/PSKREPORTER.md).
#include "Check.h"

#include "ragtime/radio/PathLog.h"
#include "ragtime/spot/Feed.h"
#include "ragtime/spot/Ipfix.h"
#include "ragtime/spot/Mqtt.h"
#include "ragtime/spot/Spotter.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdint>
#include <string>
#include <vector>

using namespace ragtime;
using namespace ragtime::spot;

namespace
{

using Bytes = std::vector<uint8_t>;

Bytes bytes(std::initializer_list<int> list)
{
    Bytes out;
    for (int b : list) out.push_back(static_cast<uint8_t>(b));
    return out;
}

Bytes slice(const Bytes& b, size_t from, size_t n)
{
    return Bytes(b.begin() + static_cast<std::ptrdiff_t>(from), b.begin() + static_cast<std::ptrdiff_t>(from + n));
}

std::string text(const Bytes& b)
{
    return std::string(b.begin(), b.end());
}

Receiver us()
{
    Receiver r;
    r.callsign = "AG7EW";
    r.locator = "CN87ux";
    r.software = "Ragtime 0.5.0";
    return r;
}

constexpr uint64_t T0 = 1796220000000ull;     // 2026-12-02, in ms
constexpr uint64_t DIAL = 14105000;

Heard heard(const std::string& call, uint64_t atMs, double snr = -10, const std::string& locator = "")
{
    Heard h;
    h.atMs = atMs;
    h.call = call;
    h.snrDb = snr;
    h.dialHz = DIAL;
    h.locator = locator;
    return h;
}

// A Spotter with the dial read long before T0.
Spotter spotter(uint32_t seed = 7)
{
    Spotter s(seed, T0);
    s.setReceiver(us());
    s.dial(DIAL, T0 - 60000);
    return s;
}

std::vector<Decoded> decodeAll(const std::vector<Bytes>& datagrams)
{
    std::vector<Decoded> out;
    for (const Bytes& d : datagrams)
    {
        Decoded x;
        std::string why;
        CHECK(decodeDatagram(d, x, &why));
        if (!why.empty()) std::fprintf(stderr, "decode: %s\n", why.c_str());
        out.push_back(x);
    }
    return out;
}

//-------------------------------------------------------------------------
// IPFIX
//-------------------------------------------------------------------------

void testTemplates()
{
    Bytes t = IpfixWriter::templateSets(false);
    // The receiver's options template, as pskdev spells it.
    Bytes receiver = bytes({0x00, 0x03, 0x00, 0x24, 0x99, 0x92, 0x00, 0x03, 0x00, 0x01,
                            0x80, 0x02, 0xff, 0xff, 0x00, 0x00, 0x76, 0x8f,
                            0x80, 0x04, 0xff, 0xff, 0x00, 0x00, 0x76, 0x8f,
                            0x80, 0x08, 0xff, 0xff, 0x00, 0x00, 0x76, 0x8f, 0x00, 0x00});
    CHECK(slice(t, 0, receiver.size()) == receiver);
    // The senders' template: 7 fields, no IMD, flowStartSeconds without
    // the enterprise bit.
    Bytes sender = bytes({0x00, 0x02, 0x00, 0x3c, 0x99, 0x93, 0x00, 0x07,
                          0x80, 0x01, 0xff, 0xff, 0x00, 0x00, 0x76, 0x8f,
                          0x80, 0x05, 0x00, 0x04, 0x00, 0x00, 0x76, 0x8f,
                          0x80, 0x06, 0x00, 0x01, 0x00, 0x00, 0x76, 0x8f,
                          0x80, 0x0a, 0xff, 0xff, 0x00, 0x00, 0x76, 0x8f,
                          0x80, 0x0b, 0x00, 0x01, 0x00, 0x00, 0x76, 0x8f,
                          0x80, 0x03, 0xff, 0xff, 0x00, 0x00, 0x76, 0x8f,
                          0x00, 0x96, 0x00, 0x04});
    CHECK_EQ(t.size(), receiver.size() + sender.size());
    CHECK(slice(t, receiver.size(), sender.size()) == sender);

    // With an antenna, pskdev's four-field receiver: 0x2c long.
    Bytes a = IpfixWriter::templateSets(true);
    CHECK_EQ(a[3], 0x2c);
    CHECK_EQ(a[7], 4);
}

void testRecords()
{
    Bytes r = IpfixWriter::receiverSet(us());
    // 99 92, length, then 5 AG7EW, 6 CN87ux, 13 "Ragtime 0.5.0": 31, padded to 32.
    CHECK_EQ(r.size(), 32u);
    CHECK(slice(r, 0, 4) == bytes({0x99, 0x92, 0x00, 0x20}));
    CHECK_EQ(r[4], 5);
    CHECK_EQ(text(slice(r, 5, 5)), std::string("AG7EW"));
    CHECK_EQ(r[31], 0);

    Report k;
    k.callsign = "K1ABC";
    k.frequencyHz = 14106500;
    k.snrDb = -12;
    k.mode = "DATA2G";
    k.atSeconds = 0x6a2e1f00;
    k.locator = "FN42";
    Bytes s = IpfixWriter::senderRecord(k, false);
    Bytes want = bytes({5, 'K', '1', 'A', 'B', 'C', 0x00, 0xd7, 0x3f, 0x84, 0xf4,
                        6, 'D', 'A', 'T', 'A', '2', 'G', 0x01, 4, 'F', 'N', '4', '2',
                        0x6a, 0x2e, 0x1f, 0x00});
    CHECK(s == want);
    // A test report says so; the S/N stays inside a signed byte.
    k.snrDb = -300;
    Bytes t = IpfixWriter::senderRecord(k, true);
    CHECK_EQ(t[10], 0x80);
    CHECK_EQ(t[18], 0x81);

    // A long string is cut at 254 bytes, never inside a character.
    Bytes out;
    putString(out, std::string(253, 'a') + "\xc3\xa9");
    CHECK_EQ(out[0], 253);
    CHECK_EQ(out.size(), 254u);
}

void testDatagram()
{
    IpfixWriter w(0x01020304);
    Report a;
    a.callsign = "K1ABC";
    a.frequencyHz = 14106500;
    a.snrDb = 3;
    a.mode = "DATA2G";
    a.atSeconds = 1796220000;
    Report b = a;
    b.callsign = "W7GTM/P";
    b.locator = "DN17";
    Bytes d = w.datagram(us(), {a, b}, 1796220100, true, false);
    CHECK(slice(d, 0, 2) == bytes({0x00, 0x0a}));
    CHECK_EQ(static_cast<size_t>(d[2] << 8 | d[3]), d.size());
    CHECK_EQ(d.size() % 4, 0u);
    CHECK(slice(d, 12, 4) == bytes({1, 2, 3, 4}));
    CHECK(slice(d, 8, 4) == bytes({0, 0, 0, 0}));
    // The receiver and two senders were counted.
    CHECK_EQ(w.sequence(), 3u);

    Decoded x;
    std::string why;
    CHECK(decodeDatagram(d, x, &why));
    CHECK(x.templates);
    CHECK_EQ(x.receiver.callsign, std::string("AG7EW"));
    CHECK_EQ(x.receiver.software, std::string("Ragtime 0.5.0"));
    CHECK_EQ(x.reports.size(), 2u);
    CHECK_EQ(x.reports[1].callsign, std::string("W7GTM/P"));
    CHECK_EQ(x.reports[1].locator, std::string("DN17"));
    CHECK_EQ(x.reports[0].snrDb, 3);
    CHECK_EQ(x.sources[0], 1);

    // The next one counts on, with no templates.
    Bytes e = w.datagram(us(), {a}, 1796220400, false, false);
    CHECK(slice(e, 8, 4) == bytes({0, 0, 0, 3}));
    CHECK(decodeDatagram(e, x, &why));
    CHECK(!x.templates);

    // An antenna rides in the receiver record and reads back.
    Receiver ant = us();
    ant.antenna = "EFHW at 30 ft";
    Bytes f = w.datagram(ant, {a}, 1796220700, false, false);
    CHECK(decodeDatagram(f, x, &why));
    CHECK_EQ(x.receiver.antenna, std::string("EFHW at 30 ft"));

    // Broken bytes are refused.
    Bytes cut(d.begin(), d.end() - 4);
    CHECK(!decodeDatagram(cut, x, &why));
}

//-------------------------------------------------------------------------
// The Spotter's rules
//-------------------------------------------------------------------------

void testFrequency()
{
    CHECK(sidebandOf("PKTUSB") == Sideband::Usb);
    CHECK(sidebandOf("usb") == Sideband::Usb);
    CHECK(sidebandOf("LSB") == Sideband::Lsb);
    CHECK(sidebandOf("FMN") == Sideband::Fm);
    CHECK(sidebandOf("CW") == Sideband::Other);
    CHECK(sidebandOf("") == Sideband::Unknown);
    CHECK(signalHz(14105000, Sideband::Usb) == std::optional<uint64_t>(14106500));
    CHECK(signalHz(7105000, Sideband::Lsb) == std::optional<uint64_t>(7103500));
    CHECK(signalHz(146550000, Sideband::Fm) == std::optional<uint64_t>(146550000));
    CHECK(signalHz(14105000, Sideband::Unknown) == std::optional<uint64_t>(14106500));
    CHECK(!signalHz(50300000, Sideband::Unknown));
    CHECK(!signalHz(14105000, Sideband::Other));
    CHECK(!signalHz(0, Sideband::Usb));
}

void testRules()
{
    Spotter s = spotter();
    CHECK(s.heard(heard("AG7EW", T0)) == Verdict::OwnCall);
    CHECK(s.heard(heard("73", T0)) == Verdict::NotACallsign);
    CHECK(s.heard(heard("", T0)) == Verdict::NotACallsign);
    Heard noDial = heard("K1ABC", T0);
    noDial.dialHz = 0;
    CHECK(s.heard(noDial) == Verdict::NoDial);
    Heard cw = heard("K1ABC", T0);
    cw.sideband = Sideband::Other;
    CHECK(s.heard(cw) == Verdict::NotOnABand);

    // The dial moves: a burst heard under it, or just after, is left out.
    s.dial(DIAL + 1000, T0);
    Heard moved = heard("K1ABC", T0 + 1000);
    moved.dialHz = DIAL + 1000;
    CHECK(s.heard(moved) == Verdict::DialMoving);
    CHECK(s.heard(heard("K1ABC", T0 + 1000)) == Verdict::DialMoving);   // the old dial
    moved.atMs = T0 + Spotter::DIAL_SETTLE_MS;
    CHECK(s.heard(moved) == Verdict::Queued);

    // Outside the amateur bands.
    Spotter t = spotter();
    t.dial(15000000, T0 - 60000);
    Heard wwv = heard("K1ABC", T0);
    wwv.dialHz = 15000000;
    CHECK(t.heard(wwv) == Verdict::NotOnABand);
}

void testBatch()
{
    Spotter s = spotter();
    // The first send comes 5 to 6 minutes in.
    CHECK(s.nextSendMs() >= T0 + Spotter::INTERVAL_MS);
    CHECK(s.nextSendMs() <= T0 + Spotter::INTERVAL_MS + Spotter::JITTER_MS);

    CHECK(s.heard(heard("K1ABC", T0 + 1000, -14)) == Verdict::Queued);
    CHECK(s.heard(heard("K1ABC", T0 + 2000, -18, "FN42ab")) == Verdict::Merged);
    CHECK(s.heard(heard("w7gtm", T0 + 3000, 2.6)) == Verdict::Queued);
    CHECK_EQ(s.queued(), 2u);
    CHECK(s.tick(s.nextSendMs() - 1).empty());

    uint64_t at = s.nextSendMs();
    std::vector<Decoded> sent = decodeAll(s.tick(at));
    CHECK_EQ(sent.size(), 1u);
    if (sent.size() != 1) return;
    CHECK(sent[0].templates);
    CHECK_EQ(sent[0].exportSeconds, static_cast<uint32_t>(at / 1000));
    CHECK_EQ(sent[0].reports.size(), 2u);
    if (sent[0].reports.size() != 2) return;
    const Report& k = sent[0].reports[0];
    CHECK_EQ(k.callsign, std::string("K1ABC"));
    CHECK_EQ(k.frequencyHz, 14106500u);
    CHECK_EQ(k.snrDb, -14);                         // the better of the two
    CHECK_EQ(k.locator, std::string("FN42"));       // four characters only
    CHECK_EQ(k.mode, std::string("DATA2G"));
    CHECK_EQ(k.atSeconds, static_cast<uint32_t>((T0 + 2000) / 1000));
    CHECK_EQ(sent[0].reports[1].callsign, std::string("W7GTM"));
    CHECK_EQ(sent[0].reports[1].snrDb, 3);
    CHECK_EQ(s.queued(), 0u);
    CHECK_EQ(s.lastSentReports(), 2u);
    // The next send 5 to 6 minutes on.
    CHECK(s.nextSendMs() >= at + Spotter::INTERVAL_MS);
    CHECK(s.nextSendMs() <= at + Spotter::INTERVAL_MS + Spotter::JITTER_MS);

    // Within the hour: K1ABC isn't reported again on 20 m; W7GTM, sent
    // with no locator, is once its locator comes.
    CHECK(s.heard(heard("K1ABC", T0 + 600000)) == Verdict::Repeat);
    CHECK(s.heard(heard("W7GTM", T0 + 600000)) == Verdict::Repeat);
    CHECK(s.heard(heard("W7GTM", T0 + 600000, -1, "DN17")) == Verdict::Queued);
    // On another band it is news.
    s.dial(7105000, T0 + 600000);
    Heard forty = heard("K1ABC", T0 + 700000);
    forty.dialHz = 7105000;
    CHECK(s.heard(forty) == Verdict::Queued);
    // An hour after, 20 m again.
    s.dial(DIAL, T0 + 3000000);
    CHECK(s.heard(heard("K1ABC", T0 + 2000 + Spotter::REPEAT_MS)) == Verdict::Merged);
}

// A plugin moves where we hear from (docs/PLUGINS.md, "Where reports
// come from"): spots heard before go from where they were heard, and a
// station heard again from the new place is news there.
void testMovedReceiver()
{
    Spotter s = spotter();
    CHECK(s.heard(heard("K1ABC", T0 + 1000, -14)) == Verdict::Queued);
    CHECK(s.heard(heard("W7GTM", T0 + 2000, -3)) == Verdict::Queued);
    Receiver websdr = us();
    websdr.locator = "JO22ab";
    s.setReceiver(websdr);
    CHECK(s.heard(heard("DL1XYZ", T0 + 3000, -9)) == Verdict::Queued);
    // K1ABC again, now from the WebSDR: the newer kept, its S/N its own.
    CHECK(s.heard(heard("K1ABC", T0 + 4000, -20)) == Verdict::Merged);

    std::vector<Decoded> sent = decodeAll(s.tick(s.nextSendMs()));
    CHECK_EQ(sent.size(), 2u);
    if (sent.size() != 2) return;
    // Where we are now first, then where we were.
    CHECK_EQ(sent[0].receiver.locator, std::string("JO22ab"));
    CHECK_EQ(sent[0].reports.size(), 2u);
    CHECK_EQ(sent[1].receiver.locator, std::string("CN87ux"));
    CHECK_EQ(sent[1].reports.size(), 1u);
    if (sent[0].reports.size() == 2)
    {
        CHECK_EQ(sent[0].reports[0].callsign, std::string("DL1XYZ"));
        CHECK_EQ(sent[0].reports[1].callsign, std::string("K1ABC"));
        CHECK_EQ(sent[0].reports[1].snrDb, -20);
    }
    if (sent[1].reports.size() == 1) CHECK_EQ(sent[1].reports[0].callsign, std::string("W7GTM"));
    CHECK_EQ(s.lastSentReports(), 3u);

    // Back home: W7GTM was reported from home within the hour, K1ABC wasn't.
    s.setReceiver(us());
    CHECK(s.heard(heard("W7GTM", T0 + 600000)) == Verdict::Repeat);
    CHECK(s.heard(heard("K1ABC", T0 + 600000)) == Verdict::Queued);
    // And from the WebSDR again, K1ABC was.
    s.setReceiver(websdr);
    CHECK(s.heard(heard("DL1XYZ", T0 + 610000)) == Verdict::Repeat);
}

void testTemplatesSchedule()
{
    Spotter s = spotter();
    uint64_t now = T0;
    std::vector<bool> templates;
    for (int i = 0; i < 5; i++)
    {
        s.heard(heard("K" + std::to_string(i) + "ABC", s.nextSendMs() - 1000));
        now = s.nextSendMs();
        std::vector<Decoded> d = decodeAll(s.tick(now));
        CHECK_EQ(d.size(), 1u);
        if (!d.empty()) templates.push_back(d[0].templates);
    }
    CHECK(templates == std::vector<bool>({true, true, true, false, false}));
    // An hour after the last of the first three, they go again, once.
    while (s.nextSendMs() < T0 + 2 * Spotter::TEMPLATES_EVERY_MS)
    {
        s.heard(heard("N" + std::to_string(templates.size()) + "XYZ", s.nextSendMs() - 1000));
        now = s.nextSendMs();
        std::vector<Decoded> d = decodeAll(s.tick(now));
        if (!d.empty()) templates.push_back(d[0].templates);
    }
    size_t with = static_cast<size_t>(std::count(templates.begin(), templates.end(), true));
    CHECK(with >= 4u && with <= 5u);
    CHECK(templates.size() > 12u);

    // A new receiver starts them over.
    Receiver moved = us();
    moved.locator = "CN88";
    s.setReceiver(moved);
    s.heard(heard("W1AW", s.nextSendMs() - 1000));
    std::vector<Decoded> d = decodeAll(s.tick(s.nextSendMs()));
    CHECK(!d.empty() && d[0].templates);
}

void testOverflowAndQuit()
{
    Spotter s = spotter();
    for (int i = 0; i < 200; i++)
    {
        char call[16];
        std::snprintf(call, sizeof call, "W%dA%c%c", i % 10, 'A' + i / 26 % 26, 'A' + i % 26);
        CHECK(s.heard(heard(call, T0 + 1000, -5, "FN42")) == Verdict::Queued);
    }
    std::vector<Bytes> out = s.tick(s.nextSendMs());
    CHECK(out.size() >= 2u);
    size_t reports = 0;
    for (const Bytes& d : out) CHECK(d.size() <= MAX_DATAGRAM);
    for (const Decoded& d : decodeAll(out)) reports += d.reports.size();
    CHECK_EQ(reports, 200u);

    // Quitting soon after a send sends nothing; later, what is queued.
    uint64_t at = s.lastSentMs();
    s.heard(heard("W1AW", at + 1000));
    CHECK(s.flush(at + 30000).empty());
    CHECK_EQ(s.flush(at + Spotter::QUIT_GAP_MS).size(), 1u);
    CHECK_EQ(s.queued(), 0u);

    // No callsign or locator of our own: nothing goes.
    Spotter n(3, T0);
    n.dial(DIAL, T0 - 60000);
    CHECK(n.heard(heard("W1AW", T0)) == Verdict::Queued);
    CHECK(n.tick(n.nextSendMs()).empty());

    // A test run marks every report.
    Spotter t = spotter();
    t.setTest(true);
    t.heard(heard("W1AW", T0));
    std::vector<Decoded> d = decodeAll(t.tick(t.nextSendMs()));
    CHECK(!d.empty() && !d[0].sources.empty() && d[0].sources[0] == (SOURCE_AUTOMATIC | SOURCE_TEST));
}

//-------------------------------------------------------------------------
// MQTT
//-------------------------------------------------------------------------

void testMqttPackets()
{
    Bytes c = mqttConnect("ragtime-AG7EW-0000002a", 60);
    Bytes head = bytes({0x10, 0x22, 0x00, 0x04, 'M', 'Q', 'T', 'T', 0x04, 0x02, 0x00, 0x3c, 0x00, 0x16});
    CHECK(slice(c, 0, head.size()) == head);
    CHECK_EQ(text(slice(c, head.size(), c.size() - head.size())), std::string("ragtime-AG7EW-0000002a"));

    Bytes s = mqttSubscribe(1, {"a/b"});
    CHECK(s == bytes({0x82, 0x08, 0x00, 0x01, 0x00, 0x03, 'a', '/', 'b', 0x00}));
    CHECK(mqttPingRequest() == bytes({0xc0, 0x00}));
    CHECK(mqttDisconnect() == bytes({0xe0, 0x00}));

    Bytes len;
    putRemainingLength(len, 321);
    CHECK(len == bytes({0xc1, 0x02}));
    len.clear();
    putRemainingLength(len, 127);
    CHECK(len == bytes({0x7f}));
}

Bytes publish(const std::string& topic, const std::string& payload)
{
    Bytes body;
    body.push_back(static_cast<uint8_t>(topic.size() >> 8));
    body.push_back(static_cast<uint8_t>(topic.size()));
    body.insert(body.end(), topic.begin(), topic.end());
    body.insert(body.end(), payload.begin(), payload.end());
    Bytes out{0x30};
    putRemainingLength(out, body.size());
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

void testMqttReader()
{
    MqttReader r;
    std::string payload(200, 'x');
    Bytes p = publish("pskr/x", payload);
    // Byte by byte, as a slow link might.
    MqttPacket got;
    size_t packets = 0;
    for (uint8_t b : p)
    {
        r.add(&b, 1);
        while (r.next(got)) packets++;
    }
    CHECK_EQ(packets, 1u);
    CHECK_EQ(got.type, 3);
    CHECK_EQ(got.body.size(), 2u + 6 + 200);

    // A length past four bytes, or too long, breaks the stream.
    MqttReader bad;
    Bytes broken = bytes({0x30, 0xff, 0xff, 0xff, 0xff, 0x01});
    bad.add(broken.data(), broken.size());
    CHECK(!bad.next(got));
    CHECK(bad.broken());
    MqttReader huge;
    Bytes big = bytes({0x30, 0xff, 0xff, 0x7f});
    huge.add(big.data(), big.size());
    CHECK(!huge.next(got));
    CHECK(huge.broken());
}

void testMqttSession()
{
    MqttSession m("ragtime-AG7EW-1", {"t/one", "t/two"}, 60);
    m.opened(1000);
    Bytes out = m.takeOutgoing();
    CHECK(!out.empty() && out[0] == 0x10);

    Bytes connack = bytes({0x20, 0x02, 0x00, 0x00});
    m.received(connack.data(), connack.size(), 1100);
    std::vector<MqttSession::Event> e = m.takeEvents();
    CHECK(e.size() == 1 && e[0].kind == MqttSession::Event::Kind::Up);
    CHECK(m.up());
    out = m.takeOutgoing();
    CHECK(!out.empty() && out[0] == 0x82);

    Bytes suback = bytes({0x90, 0x04, 0x00, 0x01, 0x00, 0x00});
    m.received(suback.data(), suback.size(), 1200);
    e = m.takeEvents();
    CHECK(e.size() == 1 && e[0].kind == MqttSession::Event::Kind::Subscribed);

    Bytes p = publish("pskr/filter/v2raw/20m/DATA2G/AG7EW/K1ABC", "{\"sq\":1}");
    Bytes two = p;
    two.insert(two.end(), p.begin(), p.end());
    m.received(two.data(), two.size(), 1300);
    e = m.takeEvents();
    CHECK_EQ(e.size(), 2u);
    CHECK(!e.empty() && e[0].kind == MqttSession::Event::Kind::Message);
    CHECK(!e.empty() && e[0].payload == "{\"sq\":1}");
    CHECK(!e.empty() && e[0].topic == "pskr/filter/v2raw/20m/DATA2G/AG7EW/K1ABC");

    // A ping at three quarters of the keep-alive after the last send.
    m.tick(1200 + 44000);
    CHECK(m.takeOutgoing().empty());
    m.tick(1200 + 45000);
    CHECK(m.takeOutgoing() == mqttPingRequest());
    m.tick(1200 + 46000);
    CHECK(m.takeOutgoing().empty());     // one at a time
    Bytes pong = bytes({0xd0, 0x00});
    m.received(pong.data(), pong.size(), 50000);
    // Silent for one and a half keep-alives: down.
    m.tick(50000 + 89000);
    e = m.takeEvents();
    CHECK(e.empty());
    m.takeOutgoing();
    m.tick(50000 + 90000);
    e = m.takeEvents();
    CHECK(e.size() == 1 && e[0].kind == MqttSession::Event::Kind::Down);
    CHECK(!m.up());

    // Refused.
    MqttSession r("x", {"t"}, 60);
    r.opened(0);
    Bytes refused = bytes({0x20, 0x02, 0x00, 0x02});
    r.received(refused.data(), refused.size(), 10);
    e = r.takeEvents();
    CHECK(e.size() == 2 && e[0].kind == MqttSession::Event::Kind::Refused
          && e[1].kind == MqttSession::Event::Kind::Down);

    // A goodbye on quitting.
    MqttSession q("x", {"t"}, 60);
    q.opened(0);
    q.takeOutgoing();
    q.close();
    CHECK(q.takeOutgoing() == mqttDisconnect());
}

//-------------------------------------------------------------------------
// The feed
//-------------------------------------------------------------------------

void testFeed()
{
    CHECK_EQ(topicCall("f/m0lte/p"), std::string("F.M0LTE.P"));
    CHECK_EQ(heardUsTopic("AG7EW/P"), std::string("pskr/filter/v2raw/+/+/AG7EW.P/#"));
    CHECK_EQ(ourReportsTopic("AG7EW"), std::string("pskr/filter/v2raw/+/DATA2G/+/AG7EW/#"));
    CHECK_EQ(feedClientId("AG7EW", 0x3f9a2c1b), std::string("ragtime-AG7EW-3f9a2c1b"));

    // The feed page's example, as DATA2G.
    std::string json = "{\"sq\":75156832672,\"f\":14106500,\"md\":\"DATA2G\",\"rp\":-7,\"t\":1795388475,"
                       "\"t_tx\":1795388470,\"sc\":\"AG7EW\",\"sl\":\"CN87ux\",\"rc\":\"N9EAT\","
                       "\"rl\":\"EN41WT12\",\"sa\":291,\"ra\":291,\"b\":\"20m\"}";
    FeedSpot f;
    CHECK(parseFeedSpot(json, f));
    CHECK_EQ(f.sequence, 75156832672ull);
    CHECK_EQ(f.atSeconds, 1795388470u);
    CHECK(f.snrDb == std::optional<int>(-7));
    CHECK(isData2G(f));
    CHECK(!parseFeedSpot("{\"sc\":\"A\"}", f));
    CHECK(!parseFeedSpot("not json", f));

    CHECK(parseFeedSpot(json, f));
    std::optional<radio::PathEntry> e = heardByEntry(f, "ag7ew");
    CHECK(e.has_value());
    if (e)
    {
        CHECK(e->heardBy);
        CHECK_EQ(e->call, std::string("N9EAT"));
        CHECK_EQ(e->band, std::string("20 m"));
        CHECK_EQ(e->dialHz, 14105000u);
        CHECK_EQ(e->locator, std::string("EN41wt"));
        CHECK_EQ(e->atMs, 1795388470000ull);
        CHECK(e->snrDb == std::optional<double>(-7));

        // The path log keeps it, and the strips and locators leave it out.
        std::string line = radio::pathLine(*e);
        radio::PathEntry back;
        CHECK(radio::parsePathLine(line, back));
        CHECK(back.heardBy && !back.worked && !back.session && !back.locatorOnly);
        radio::PathLog log;
        log.add(*e);
        CHECK_EQ(log.lastLocator("N9EAT"), std::string());
        radio::PathStrip strip = radio::pathStrip(log.of("N9EAT", 0), "N9EAT", e->atMs + 1000, 7);
        CHECK(strip.bands.empty());
    }
    // Not of us, not by someone else, or another mode: no line.
    FeedSpot other = f;
    other.sender = "K1ABC";
    CHECK(!heardByEntry(other, "AG7EW"));
    FeedSpot self = f;
    self.receiver = "AG7EW";
    CHECK(!heardByEntry(self, "AG7EW"));
    FeedSpot ft8 = f;
    ft8.mode = "FT8";
    CHECK(!heardByEntry(ft8, "AG7EW"));

    SeenSpots seen;
    CHECK(seen.fresh(1));
    CHECK(!seen.fresh(1));
    for (uint64_t i = 2; i < 2 + SeenSpots::KEEP; i++) seen.fresh(i);
    CHECK(seen.fresh(1));       // long forgotten
}

} // namespace

int main()
{
    testTemplates();
    testRecords();
    testDatagram();
    testFrequency();
    testRules();
    testBatch();
    testMovedReceiver();
    testTemplatesSchedule();
    testOverflowAndQuit();
    testMqttPackets();
    testMqttReader();
    testMqttSession();
    testFeed();
    return ragtime_test::finish();
}
