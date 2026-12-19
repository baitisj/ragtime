// The Broadcast tab's engine and the station list: two stations, each a
// BroadcastChat on its own HostLink, joined by a little host in memory
// that answers the command lines and carries every ACKMODE frame to the
// other station. No sockets, so it runs everywhere the core builds.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

#include "Check.h"
#include "ragtime/broadcast/Airtime.h"
#include "ragtime/broadcast/BroadcastChat.h"
#include "ragtime/broadcast/BroadcastLog.h"
#include "ragtime/broadcast/Stations.h"
#include "ragtime/link/Data2GLink.h"
#include "ragtime/link/HostLink.h"
#include "ragtime/link/Reconnect.h"
#include "ragtime/protocol/Records.h"

using namespace ragtime;
using broadcast::BroadcastChat;
using broadcast::Column;
using broadcast::Message;
using broadcast::Stations;
using link::HostLink;
using State = Message::State;

namespace
{

uint64_t now = 1792627200000; // 2026-10-22 00:00 UTC

constexpr int GROUP_PORT = 2;

struct End
{
    explicit End(const std::string& call, const std::string& locator) : link({call, true, false}), chat(link)
    {
        BroadcastChat::Settings s;
        s.callsign = call;
        s.locator = locator;
        s.software = "Ragtime test";
        chat.setSettings(s, 0);
        stations.setMyCallsign(call);
        stations.setHome(locator);
    }

    // Hands every event to the chat and the station list, as the app does.
    void events()
    {
        for (const HostLink::Event& e : link.takeEvents())
        {
            if (e.type == HostLink::Event::Type::HeardFrom) stations.heard(e.text, now);
            for (const protocol::Record& r : chat.onEvent(e, now))
            {
                stations.onRecord(r, now);
                heard.push_back(r);
            }
        }
    }

    HostLink link;
    BroadcastChat chat;
    Stations stations;
    link::KissDecoder kiss;
    std::vector<protocol::Record> heard;
    bool hold = false;          // the host keeps our frames
    bool dropNext = false;      // the host drops our next frames
    bool twice = false;         // the other end hears our next frames twice
    // How the other end's host hears our bursts: the S/N on its HEARD
    // (none: no figure, as a host from before Data2G PR #98), and whether
    // the HEARD comes a step after the frames rather than before.
    std::optional<double> snr;
    bool heardLate = false;
    std::string late;           // command bytes for this end, held a step
};

// The host in memory: OK to everything, the group's port, a MODES list,
// and every ACKMODE frame carried to the other end and acknowledged.
void step(End& a, End& b)
{
    for (End* end : {&a, &b})
    {
        if (end->late.empty()) continue;
        end->link.commandBytes(end->late.data(), end->late.size(), now);
        end->late.clear();
    }
    for (End* end : {&a, &b})
    {
        End& other = end == &a ? b : a;
        std::string lines = end->link.takeCommandOutput();
        std::string replies;
        size_t at = 0;
        while (at < lines.size())
        {
            size_t cr = lines.find('\r', at);
            std::string line = lines.substr(at, cr - at);
            at = cr + 1;
            if (line.compare(0, 10, "BCAST OPEN") == 0)
                replies += "BCAST PORT " + std::to_string(GROUP_PORT) + "\r";
            else if (line == "MODES")
                replies += "MODE qpsk-r1/3 2300 32 64 1.50 20.00\rMODE fsk16r25-r1/3 500 8 32 4.00 60.00\rOK\r";
            else
                replies += "OK\r";
        }
        if (!replies.empty()) end->link.commandBytes(replies.data(), replies.size(), now);

        if (end->hold) continue;
        std::vector<uint8_t> out = end->link.takeKissOutput();
        std::vector<link::KissFrame> frames;
        end->kiss.feed(out.data(), out.size(), frames);
        if (frames.empty()) continue;
        if (end->dropNext)
        {
            end->dropNext = false;
            std::string dropped = "BCAST " + std::to_string(GROUP_PORT) + " DROPPED 1\r";
            end->link.commandBytes(dropped.data(), dropped.size(), now);
            continue;
        }
        std::string heard = "PTT ON\rMODE qpsk-r1/3\r";
        end->link.commandBytes(heard.data(), heard.size(), now);
        std::string from = "BCAST " + std::to_string(GROUP_PORT) + " HEARD " + end->link.settings().callsign;
        if (end->snr) from += " " + std::to_string(*end->snr);
        from += "\r";
        if (end->heardLate)
            other.late += from;
        else
            other.link.commandBytes(from.data(), from.size(), now);
        for (const link::KissFrame& f : frames)
        {
            if (f.command != link::KISS_ACKMODE || f.payload.size() < 2) continue;
            std::vector<uint8_t> data(f.payload.begin() + 2, f.payload.end());
            CHECK(data.size() <= protocol::MAX_BROADCAST_FRAME);
            std::vector<uint8_t> kiss = link::kissEncode(GROUP_PORT, data);
            other.link.kissBytes(kiss.data(), kiss.size(), now);
            if (end->twice) other.link.kissBytes(kiss.data(), kiss.size(), now);
            uint16_t tag = (uint16_t)((f.payload[0] << 8) | f.payload[1]);
            std::vector<uint8_t> ack = link::kissEncodeAckMode(GROUP_PORT, tag, {});
            end->link.kissBytes(ack.data(), ack.size(), now);
        }
        end->twice = false;
        std::string off = "PTT OFF\r";
        end->link.commandBytes(off.data(), off.size(), now);
    }
    a.link.tick(now);
    b.link.tick(now);
    a.events();
    b.events();
    a.chat.tick(now);
    b.chat.tick(now);
}

void settle(End& a, End& b, int steps = 8)
{
    for (int i = 0; i < steps; i++)
    {
        now += 100;
        step(a, b);
    }
}

const Message* last(const End& end)
{
    return end.chat.messages().empty() ? nullptr : &end.chat.messages().back();
}

bool heardHello(const End& end)
{
    for (const protocol::Record& r : end.heard)
    {
        if (r.as<protocol::Hello>() != nullptr) return true;
    }
    return false;
}

void testAddressee()
{
    std::string call, rest;
    CHECK(BroadcastChat::addressee("@w1aw hello there", call, rest));
    CHECK_EQ(call, std::string("W1AW"));
    CHECK_EQ(rest, std::string("hello there"));
    CHECK(BroadcastChat::addressee("  @KC2G: are you there?", call, rest));
    CHECK_EQ(call, std::string("KC2G"));
    CHECK_EQ(rest, std::string("are you there?"));
    CHECK(!BroadcastChat::addressee("@W1AW", call, rest));      // nothing to say
    CHECK(!BroadcastChat::addressee("hello @W1AW", call, rest));
    CHECK(!BroadcastChat::addressee("@ hello", call, rest));
    CHECK(!BroadcastChat::addressee("@W1AW_X hi", call, rest)); // not a callsign
}

void testPhrasesTyped()
{
    using ragtime::text::HamText::PhraseSpan;
    auto has = [](const std::vector<PhraseSpan>& spans, size_t start, size_t length) {
        for (const PhraseSpan& span : spans)
            if (span.start == start && span.length == length) return true;
        return false;
    };
    // Unaddressed: the phrases of the whole line.
    std::vector<PhraseSpan> spans = BroadcastChat::phrases("CQ CQ de AG7EW");
    CHECK(has(spans, 0, 5));
    std::vector<PhraseSpan> whole = ragtime::text::HamText::phraseSpans("CQ CQ de AG7EW");
    CHECK_EQ(spans.size(), whole.size());
    for (size_t i = 0; i < spans.size() && i < whole.size(); i++)
        CHECK(spans[i].start == whole[i].start && spans[i].length == whole[i].length);
    // Addressed: the "@W1AW, " goes in the To, so only the rest is coded,
    // and the spans stay where the operator sees them.
    spans = BroadcastChat::phrases("@W1AW, CQ CQ");
    CHECK_EQ(spans.size(), (size_t)1);
    CHECK(has(spans, 7, 5));
    // UTF-8 before a phrase: offsets are bytes, and no phrase starts inside
    // a character.
    spans = BroadcastChat::phrases("\xc3\xa9t\xc3\xa9 CQ CQ");
    CHECK(has(spans, 6, 5));
    CHECK(BroadcastChat::phrases("").empty());
}

void testMessageBothWays()
{
    End a("TEST1", "CN87ux"), b("TEST2", "FN31pr");
    a.link.commandUp(now);
    b.link.commandUp(now);
    settle(a, b);
    CHECK(a.link.groupOpen());
    CHECK(b.link.groupOpen());

    std::vector<uint64_t> ids = a.chat.send("CQ CQ de TEST1", "", now);
    CHECK_EQ(ids.size(), (size_t)1);
    const Message* mine = a.chat.find(ids[0]);
    CHECK(mine != nullptr && mine->ours);
    settle(a, b);
    CHECK(mine->state == State::Sent);
    CHECK_EQ(mine->mode, std::string("qpsk-r1/3"));
    CHECK_EQ(a.chat.newestItem(), (uint32_t)1);

    const Message* heard = last(b);
    CHECK(heard != nullptr);
    if (heard)
    {
        CHECK_EQ(heard->from, std::string("TEST1"));
        CHECK_EQ(heard->text, std::string("CQ CQ de TEST1"));
        CHECK(heard->state == State::Heard);
        CHECK_EQ(heard->seq, (uint32_t)1);
    }
    // The first message carried a Hello: the station list has the locator.
    CHECK(heardHello(b));
    const broadcast::Station* s = b.stations.find("TEST1");
    CHECK(s != nullptr);
    if (s)
    {
        CHECK_EQ(s->locator, std::string("CN87ux"));
        CHECK_EQ(s->software, std::string("Ragtime test"));
        CHECK_EQ(s->texts, (size_t)1);
        CHECK_EQ(b.stations.cell(*s, Column::Status, now), std::string("\xe2\x97\x8f QRV"));
        CHECK_EQ(b.stations.cell(*s, Column::Locator, now), std::string("CN87ux"));
        CHECK(!b.stations.cell(*s, Column::Distance, now).empty());
    }
    CHECK(b.stations.find("TEST2") == nullptr);     // never ourselves

    // The next one within 10 minutes goes without a Hello.
    b.heard.clear();
    a.chat.send("second", "", now);
    settle(a, b);
    CHECK(!heardHello(b));
    CHECK_EQ(b.chat.messages().size(), (size_t)2);

    // Ten minutes on, it says hello again.
    now += broadcast::HELLO_EVERY_MS;
    b.heard.clear();
    a.chat.send("third", "", now);
    settle(a, b);
    CHECK(heardHello(b));

    // A change of locator says hello at once.
    b.heard.clear();
    BroadcastChat::Settings settings = a.chat.settings();
    settings.locator = "CN88";
    a.chat.setSettings(settings, a.chat.newestItem());
    a.chat.send("moved", "", now);
    settle(a, b);
    CHECK(heardHello(b));
    s = b.stations.find("TEST1");
    CHECK(s != nullptr && s->locator == "CN88");
    CHECK_EQ(a.chat.newestItem(), (uint32_t)4);
}

// QRT and QSY (Jeff, 2026-12-05): each goes alone, says so in both tabs,
// and the station list shows it until the station is heard again.
void testQrtAndQsy()
{
    End a("TEST1", "CN87ux"), b("TEST2", "FN31pr");
    a.link.commandUp(now);
    b.link.commandUp(now);
    settle(a, b);
    a.chat.send("CQ CQ de TEST1", "", now);
    settle(a, b);

    uint64_t burst = a.chat.announceQsy(7110000, protocol::Status::Width::Narrow, "", now);
    CHECK(burst != 0);
    const Message* ours = a.chat.messages().empty() ? nullptr : &a.chat.messages().back();
    CHECK(ours != nullptr && ours->kind == Message::Kind::Note && ours->ours &&
          ours->text == "QSY to 7.110 MHz (500 Hz)");
    // Our own QSY's line offers nothing to follow.
    CHECK(ours != nullptr && ours->qsyHz == 0);
    settle(a, b);
    const Message* heard = b.chat.messages().empty() ? nullptr : &b.chat.messages().back();
    CHECK(heard != nullptr && heard->kind == Message::Kind::Note && heard->from == "TEST1" &&
          heard->text == "QSY to 7.110 MHz (500 Hz)");
    // A heard one keeps where the station went, for the Follow link.
    CHECK(heard != nullptr && heard->qsyHz == 7110000 && heard->qsyWidth == protocol::Status::Width::Narrow);
    const broadcast::Station* s = b.stations.find("TEST1");
    CHECK(s != nullptr);
    if (s)
    {
        CHECK_EQ(b.stations.status(*s, now).word, std::string("QSY 7.110"));
        CHECK(!b.stations.status(*s, now).filled);
    }

    // Heard here again: back.
    now += 1000;
    a.chat.send("back on this one", "", now);
    settle(a, b);
    s = b.stations.find("TEST1");
    CHECK(s != nullptr && b.stations.status(*s, now).word == "QRV");

    now += 1000;
    CHECK(a.chat.closeDown("", now) != 0);
    settle(a, b);
    heard = b.chat.messages().empty() ? nullptr : &b.chat.messages().back();
    CHECK(heard != nullptr && heard->kind == Message::Kind::Note && heard->text == "QRT, closing down");
    s = b.stations.find("TEST1");
    CHECK(s != nullptr && b.stations.status(*s, now).word == "QRT");
}

void testAddressedAndAcknowledged()
{
    End a("TEST1", "CN87"), b("TEST2", "FN31");
    a.link.commandUp(now);
    b.link.commandUp(now);
    settle(a, b);

    std::vector<uint64_t> ids = a.chat.send("@test2 are you there?", "", now);
    CHECK_EQ(ids.size(), (size_t)1);
    const Message* mine = a.chat.find(ids[0]);
    CHECK(mine != nullptr && mine->to == "TEST2" && mine->ackWanted);
    CHECK_EQ(mine->text, std::string("are you there?"));
    settle(a, b);
    // TEST2 heard it addressed to it, and acknowledged it on the group.
    const Message* heard = last(b);
    CHECK(heard != nullptr && heard->to == "TEST2" && heard->text == "are you there?");
    CHECK(mine->state == State::Acknowledged);

    // Re-sent once acknowledged: TEST2 acknowledges it again, and doesn't
    // list it twice.
    size_t listed = b.chat.messages().size();
    CHECK(a.chat.resend(ids[0], "", now));
    CHECK(mine->state == State::Queued);
    settle(a, b);
    CHECK(mine->state == State::Acknowledged);
    CHECK_EQ(b.chat.messages().size(), listed);

    // A message for someone else gets no Ack from TEST2.
    ids = a.chat.send("@W1AW hello", "", now);
    settle(a, b);
    CHECK(a.chat.find(ids[0])->state == State::Sent);
}

void testLongMessageSplits()
{
    End a("TEST1", "CN87"), b("TEST2", "FN31");
    a.link.commandUp(now);
    b.link.commandUp(now);
    settle(a, b);

    std::string text;
    while (text.size() < 1500) text += "the quick brown fox jumps over the lazy dog, \xc3\xa9t\xc3\xa9 ";
    text.resize(1500);
    std::vector<uint64_t> ids = a.chat.send(text, "", now);
    CHECK(ids.size() >= 3);
    settle(a, b, 20);
    std::string joined;
    size_t parts = 0;
    for (const Message& m : b.chat.messages())
    {
        if (!joined.empty()) joined += m.text.empty() || text[joined.size()] != ' ' ? "" : " ";
        joined += m.text;
        parts++;
    }
    CHECK_EQ(parts, ids.size());
    CHECK_EQ(joined, text);
    for (uint64_t id : ids) CHECK(a.chat.find(id)->state == State::Sent);

    CHECK(a.chat.send(std::string(broadcast::MAX_TYPED + 1, 'x'), "", now).empty());
    CHECK(a.chat.send("   ", "", now).empty());
}

void testPauseCancelResend()
{
    End a("TEST1", "CN87"), b("TEST2", "FN31");
    a.link.commandUp(now);
    b.link.commandUp(now);
    settle(a, b);

    a.link.setPaused(true, now);
    std::vector<uint64_t> ids = a.chat.send("held back", "", now);
    settle(a, b);
    const Message* m = a.chat.find(ids[0]);
    CHECK(m->state == State::Queued);
    CHECK(a.chat.cancel(ids[0]));
    settle(a, b);
    CHECK(m->state == State::Cancelled);
    CHECK(b.chat.messages().empty());

    a.link.setPaused(false, now);
    CHECK(a.chat.resend(ids[0], "", now));
    settle(a, b);
    CHECK(m->state == State::Sent);
    CHECK_EQ(b.chat.messages().size(), (size_t)1);

    // Dropped by the host: Not sent; sent again it is the same item, and a
    // station that heard the first copy doesn't list it twice.
    a.dropNext = true;
    ids = a.chat.send("dropped", "", now);
    settle(a, b);
    m = a.chat.find(ids[0]);
    CHECK(m->state == State::NotSent);
    CHECK(a.chat.resend(ids[0], "", now));
    settle(a, b);
    CHECK(m->state == State::Sent);
    CHECK_EQ(b.chat.messages().size(), (size_t)2);
    // Re-sent once Sent: still one line at TEST2.
    CHECK(a.chat.resend(ids[0], "", now));
    CHECK(a.chat.resend(ids[0], "", now) == false);     // not while it is still going
    settle(a, b);
    CHECK(m->state == State::Sent);
    CHECK_EQ(b.chat.messages().size(), (size_t)2);

    // A burst the host holds too long is Not sent.
    a.hold = true;
    ids = a.chat.send("into the void", "", now);
    settle(a, b);
    m = a.chat.find(ids[0]);
    CHECK(m->state == State::Sending);
    now += HostLink::NOT_SENT_MS + 1000;
    settle(a, b);
    CHECK(m->state == State::NotSent);
}

// A long history opens with its newest page, and older pages come in front
// as the list asks, back to its first row; past MAX_MESSAGES the oldest go
// back to the pages, but not while the history is held.
void testHistoryByPages()
{
    std::filesystem::path dir = std::filesystem::temp_directory_path() / "ragtime-broadcast-pages-test";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::string path = (dir / "broadcast.log").string();
    const size_t RUNS = 13, PER_RUN = 199;      // 13 rules: 2600 rows
    {
        broadcast::BroadcastLog log(path);
        uint64_t t = 1792627200000;
        uint64_t id = 1;
        for (size_t r = 0; r < RUNS; r++)
        {
            log.began(t);
            for (size_t i = 0; i < PER_RUN; i++)
            {
                Message m;
                m.id = id;
                m.from = "W1AW";
                m.seq = (uint32_t)id++;
                m.atMs = t += 1000;
                m.time = (uint32_t)(t / 1000);
                m.text = "line " + std::to_string(m.seq);
                log.added(m);
            }
            log.ended(t += 1000);
        }
    }
    auto inOrder = [](const std::deque<Message>& rows) {
        uint64_t last = 0;
        for (const Message& m : rows)
        {
            if (m.atMs < last) return false;
            last = m.atMs;
        }
        return !rows.empty() && rows.front().kind != Message::Kind::Rule;
    };

    End a("TEST1", "CN87"), b("TEST2", "FN31");
    broadcast::BroadcastLog log(path);
    a.chat.setLog(&log, now);
    const auto& rows = a.chat.messages();
    CHECK_EQ(rows.size(), broadcast::HISTORY_PAGE);
    CHECK(inOrder(rows));
    CHECK(rows.back().kind == Message::Kind::Rule);
    CHECK(a.chat.olderInLog());

    // Reading up: held, older pages come in front, nothing dropped.
    a.chat.holdHistory(true);
    size_t all = rows.size();
    size_t pages = 0;
    while (size_t n = a.chat.loadOlder())
    {
        all += n;
        pages++;
        CHECK(inOrder(rows));
    }
    CHECK_EQ(all, RUNS * (PER_RUN + 1));
    CHECK_EQ(rows.size(), all);
    CHECK(!a.chat.olderInLog());
    CHECK_EQ(rows.front().text, std::string("line 1"));
    CHECK(pages >= 4);
    // Every rule sits between runs: none first, one after each run.
    size_t rules = 0;
    for (const Message& m : rows) rules += m.kind == Message::Kind::Rule;
    CHECK_EQ(rules, RUNS);

    // Back at the bottom: the list goes back to MAX_MESSAGES rows, and the
    // ones dropped come again, in order, when scrolled up to.
    a.chat.holdHistory(false);
    CHECK(rows.size() <= broadcast::MAX_MESSAGES);
    CHECK(rows.size() >= broadcast::MAX_MESSAGES - 1);
    CHECK(rows.front().kind != Message::Kind::Rule);
    CHECK(a.chat.olderInLog());
    a.chat.holdHistory(true);
    while (a.chat.loadOlder() != 0) {}
    CHECK_EQ(rows.size(), all);
    CHECK(inOrder(rows));
    CHECK_EQ(rows.front().text, std::string("line 1"));
    a.chat.holdHistory(false);

    // A row far back, found by its sender, number and time: pages come in
    // front until it is there, held while the operator looks at it.
    CHECK(rows.size() <= broadcast::MAX_MESSAGES);
    auto lineNumbered = [](uint32_t seq) {
        return [seq](const Message& m) { return m.kind == Message::Kind::Text && m.from == "W1AW" && m.seq == seq; };
    };
    size_t at = a.chat.loadThrough(lineNumbered(7));
    CHECK(at != BroadcastChat::NOT_FOUND);
    CHECK(at < rows.size() && rows[at].seq == 7);
    CHECK(inOrder(rows));
    // Shown already: found where it is, with nothing loaded.
    size_t count = rows.size();
    size_t later = a.chat.loadThrough(lineNumbered(2000));
    CHECK(later > at && later < rows.size() && rows[later].seq == 2000);
    CHECK_EQ(rows.size(), count);
    // Not in the history: every page comes, and it isn't found.
    CHECK(a.chat.loadThrough(lineNumbered(99999)) == BroadcastChat::NOT_FOUND);
    CHECK_EQ(rows.size(), all);
    CHECK(!a.chat.olderInLog());
    a.chat.holdHistory(false);
    std::filesystem::remove_all(dir, ec);
}

void testHistory()
{
    std::filesystem::path dir = std::filesystem::temp_directory_path() / "ragtime-broadcast-history-test";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::string path = (dir / "broadcast.log").string();

    uint32_t newest = 0;
    {
        End a("TEST1", "CN87"), b("TEST2", "FN31");
        broadcast::BroadcastLog log(path);
        a.chat.setLog(&log, now);
        CHECK(a.chat.messages().empty());
        a.link.commandUp(now);
        b.link.commandUp(now);
        settle(a, b);
        a.chat.send("CQ CQ de TEST1", "", now);
        settle(a, b);
        b.chat.send("@TEST1 gm, QRV", "", now);
        settle(a, b);
        a.chat.addFile(7, false, "TEST2", "net.txt", now);
        a.chat.fileEnded(7, "Saved");
        a.dropNext = true;
        a.chat.send("lost in the noise", "", now);
        settle(a, b);
        CHECK_EQ(a.chat.messages().size(), (size_t)4);
        newest = a.chat.newestItem();
        now += 60000;
        a.chat.closeLog(now);
    }

    // Ragtime opens again: what was said, greyed, a rule, and on below.
    End a("TEST1", "CN87"), b("TEST2", "FN31");
    BroadcastChat::Settings s = a.chat.settings();
    a.chat.setSettings(s, newest);
    broadcast::BroadcastLog log(path);
    now += 60000;
    a.chat.setLog(&log, now);
    const auto& rows = a.chat.messages();
    CHECK_EQ(rows.size(), (size_t)5);
    if (rows.size() == 5)
    {
        CHECK(rows[0].past && rows[0].ours && rows[0].state == State::Sent);
        CHECK_EQ(rows[0].text, std::string("CQ CQ de TEST1"));
        CHECK(rows[1].past && !rows[1].ours && rows[1].to == "TEST1" && rows[1].ackWanted);
        CHECK(rows[2].kind == Message::Kind::File && rows[2].outcome == "Saved" && rows[2].file == 0);
        CHECK(rows[3].state == State::NotSent);
        CHECK(rows[4].kind == Message::Kind::Rule);
        CHECK(a.chat.canResend(rows[3]));
        CHECK(!a.chat.canResend(rows[1]) && !a.chat.canResend(rows[2]) && !a.chat.canResend(rows[4]));
    }
    a.link.commandUp(now);
    b.link.commandUp(now);
    settle(a, b);

    // TEST2 says it again: not listed twice.
    b.chat.send("@TEST1 gm, QRV", "", now);
    settle(a, b);
    CHECK_EQ(a.chat.messages().size(), (size_t)6);
    CHECK_EQ(a.chat.messages().back().text, std::string("gm, QRV"));
    CHECK(!a.chat.messages().back().past);

    // Our lost line from last time goes again, as the same item.
    uint64_t lost = rows[3].id;
    CHECK(a.chat.resend(lost, "", now));
    settle(a, b);
    const Message* m = a.chat.find(lost);
    CHECK(m != nullptr && m->state == State::Sent && !m->past);
    const Message* there = last(b);
    CHECK(there != nullptr && there->text == "lost in the noise" && there->seq == newest);

    // A past line of ours under another callsign stays put.
    s.callsign = "TEST3";
    a.chat.setSettings(s, 0);
    CHECK(!a.chat.canResend(rows[0]));

    // This run's lines are in the log for next time, the re-sent one too.
    a.chat.closeLog(now);
    std::vector<Message> again = log.load(100);
    CHECK_EQ(again.size(), (size_t)8);
    if (again.size() == 8)
    {
        CHECK(again[4].kind == Message::Kind::Rule);
        CHECK_EQ(again[5].text, std::string("gm, QRV"));
        CHECK_EQ(again[6].text, std::string("lost in the noise"));
        CHECK(again[6].state == State::Sent);
        CHECK(again[7].kind == Message::Kind::Rule);
    }
    std::filesystem::remove_all(dir, ec);
}

void testDuplicateFrame()
{
    End a("TEST1", "CN87"), b("TEST2", "FN31");
    b.link.commandUp(now);
    settle(a, b);
    protocol::Numbering numbering("W1AW");
    protocol::Text text;
    text.text = "QST QST";
    std::vector<uint8_t> frame = protocol::encodeFrame({numbering.record(text, 1792627200)});
    std::vector<uint8_t> kiss = link::kissEncode(GROUP_PORT, frame);
    b.link.kissBytes(kiss.data(), kiss.size(), now);
    b.link.kissBytes(kiss.data(), kiss.size(), now);
    std::vector<uint8_t> foreign = link::kissEncode(GROUP_PORT, {0x55, 0x01, 0x02});
    b.link.kissBytes(foreign.data(), foreign.size(), now);
    b.events();
    CHECK_EQ(b.chat.messages().size(), (size_t)1);
    CHECK_EQ(b.chat.foreignFrames(), (size_t)1);
    CHECK(b.stations.find("W1AW") != nullptr);
}

// A frame that isn't Ragtime's but reads as text (issue #274): shown as
// a plain line, its sender the call the host's HEARD names next to it,
// either side, or unknown; a frame that isn't text is still dropped.
void testPlainTextFrames()
{
    End a("TEST1", "CN87"), b("TEST2", "FN31");
    b.link.commandUp(now);
    settle(a, b);
    size_t rows = b.chat.messages().size();
    auto heardFrom = [&](const std::string& call) {
        std::string line = "BCAST " + std::to_string(GROUP_PORT) + " HEARD " + call + " -3.0\r";
        b.link.commandBytes(line.data(), line.size(), now);
    };
    auto frame = [&](const std::string& text) {
        std::vector<uint8_t> kiss = link::kissEncode(GROUP_PORT, std::vector<uint8_t>(text.begin(), text.end()));
        b.link.kissBytes(kiss.data(), kiss.size(), now);
    };

    // The HEARD first, then the frame: two lines.
    heardFrom("W1AW");
    frame("CQ CQ de W1AW\r\nQRV for a chat");
    b.events();
    CHECK_EQ(b.chat.messages().size(), rows + 2);
    const Message& cq = b.chat.messages()[rows];
    CHECK(cq.plain && cq.from == "W1AW" && cq.text == "CQ CQ de W1AW" && cq.seq == 0 && cq.state == State::Heard);
    CHECK_EQ(b.chat.messages()[rows + 1].text, std::string("QRV for a chat"));
    CHECK(!b.chat.canReact(cq));
    // Not a station heard on Ragtime's account.
    CHECK(b.heard.empty() || b.heard.back().header.callsign != "W1AW");

    // The frame, then its HEARD a moment later.
    now += 5000;
    frame("second burst");
    b.events();
    b.chat.tick(now);
    CHECK_EQ(b.chat.messages().size(), rows + 2);
    now += 100;
    heardFrom("K1ABC");
    b.events();
    CHECK_EQ(b.chat.messages().size(), rows + 3);
    CHECK(b.chat.messages().back().from == "K1ABC" && b.chat.messages().back().text == "second burst");

    // A frame the host names nobody for: unknown, once the wait is over.
    now += 5000;
    frame("who said this?");
    b.events();
    b.chat.tick(now + broadcast::PLAIN_CALL_MS - 1);
    CHECK_EQ(b.chat.messages().size(), rows + 3);
    b.chat.tick(now + broadcast::PLAIN_CALL_MS);
    CHECK_EQ(b.chat.messages().size(), rows + 4);
    CHECK(b.chat.messages().back().plain && b.chat.messages().back().from.empty());

    // Not text: dropped, as before.
    size_t foreign = b.chat.foreignFrames();
    std::vector<uint8_t> junk = link::kissEncode(GROUP_PORT, {0x55, 0x01, 0x02, 0xFF});
    b.link.kissBytes(junk.data(), junk.size(), now);
    b.events();
    CHECK_EQ(b.chat.foreignFrames(), foreign + 1);
    CHECK_EQ(b.chat.messages().size(), rows + 4);

    // A host since Data2G PR #512 names the sender with the frames
    // (RXFROM): no wait, and no BCAST HEARD needed.
    auto rxFrom = [&](const std::string& text) {
        std::vector<uint8_t> sub{link::KISS_RXFROM};
        sub.insert(sub.end(), text.begin(), text.end());
        std::vector<uint8_t> kiss = link::kissEncodeSetHardware(0, sub);
        b.link.kissBytes(kiss.data(), kiss.size(), now);
    };
    now += 5000;
    rxFrom("RXFROM N0CALL");
    frame("named by the host");
    b.events();
    CHECK_EQ(b.chat.messages().size(), rows + 5);
    CHECK(b.chat.messages().back().plain && b.chat.messages().back().from == "N0CALL");
    // ... even when another station's HEARD came just before it.
    now += 5000;
    heardFrom("K1ABC");
    rxFrom("RXFROM N0CALL");
    frame("still N0CALL's");
    b.events();
    CHECK_EQ(b.chat.messages().size(), rows + 6);
    CHECK(b.chat.messages().back().from == "N0CALL");
    // "RXFROM" alone: the burst's header was lost, so unknown, at once,
    // and a HEARD just after it names nobody's line.
    now += 5000;
    rxFrom("RXFROM");
    frame("header lost");
    b.events();
    CHECK_EQ(b.chat.messages().size(), rows + 7);
    CHECK(b.chat.messages().back().from.empty());
    now += 100;
    heardFrom("K1ABC");
    b.events();
    CHECK_EQ(b.chat.messages().size(), rows + 7);
    CHECK(b.chat.messages().back().from.empty() && b.chat.messages().back().text == "header lost");
    // A REF clears the sender: the next burst's frame waits for its HEARD again.
    std::string ref = "REF 3 1.00 0.0 1.0";
    std::vector<uint8_t> refSub{link::KISS_REF};
    refSub.insert(refSub.end(), ref.begin(), ref.end());
    std::vector<uint8_t> refKiss = link::kissEncodeSetHardware(0, refSub);
    now += 5000;
    b.link.kissBytes(refKiss.data(), refKiss.size(), now);
    frame("an older host's");
    b.events();
    CHECK_EQ(b.chat.messages().size(), rows + 7);
    now += 100;
    heardFrom("W1AW");
    b.events();
    CHECK_EQ(b.chat.messages().size(), rows + 8);
    CHECK(b.chat.messages().back().from == "W1AW");

    // A later line of Ragtime's from W1AW goes below the plain ones.
    protocol::Numbering numbering("W1AW");
    protocol::Text t;
    t.text = "now in Ragtime";
    std::vector<uint8_t> kiss = link::kissEncode(GROUP_PORT, protocol::encodeFrame({numbering.record(t, (uint32_t)(now / 1000))}));
    b.link.kissBytes(kiss.data(), kiss.size(), now);
    b.events();
    CHECK(b.chat.messages().back().text == "now in Ragtime" && !b.chat.messages().back().plain);

    // The log keeps a line's plain mark.
    std::filesystem::path dir = std::filesystem::temp_directory_path() / "ragtime-broadcast-plain-test";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::string path = (dir / "broadcast.log").string();
    {
        broadcast::BroadcastLog log(path);
        log.began(now);
        log.added(cq);
        log.added(b.chat.messages().back());
        log.ended(now + 1000);
    }
    std::ifstream in(path, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    std::vector<Message> back = broadcast::parseBroadcastLog(text.str(), 100);
    size_t plain = 0, ragtime = 0;
    for (const Message& m : back)
    {
        if (m.kind != Message::Kind::Text) continue;
        if (m.plain && m.text == "CQ CQ de W1AW") plain++;
        if (!m.plain && m.text == "now in Ragtime") ragtime++;
    }
    CHECK(plain == 1 && ragtime == 1);
    std::filesystem::remove_all(dir, ec);
}

void testStations()
{
    using broadcast::heardAgo;
    CHECK_EQ(heardAgo(0, 5000), std::string("just now"));
    CHECK_EQ(heardAgo(0, 45000), std::string("45 s ago"));
    CHECK_EQ(heardAgo(0, 12 * 60000 + 5000), std::string("12 min ago"));
    CHECK_EQ(heardAgo(0, 125 * 60000), std::string("2 h 5 min ago"));
    CHECK_EQ(heardAgo(0, 3 * 3600000), std::string("3 h ago"));
    CHECK_EQ(heardAgo(0, 75ull * 3600000), std::string("3 days ago"));

    Stations list;
    list.setMyCallsign("AG7EW");
    list.setHome("CN87ux");
    uint64_t t = 1000000;

    auto hello = [&](const std::string& call, const std::string& locator, bool sessions) {
        protocol::Numbering n(call);
        protocol::Hello h;
        h.locator = locator;
        h.acceptsSessions = sessions;
        list.onRecord(n.record(h, 0), t);
    };
    auto status = [&](const std::string& call, protocol::Status::State state, const std::string& partner) {
        protocol::Numbering n(call);
        protocol::Status s;
        s.state = state;
        s.partner = partner;
        list.onRecord(n.record(s, 0), t);
    };

    hello("W1AW", "FN31pr", true);
    t += 1000;
    hello("KC2G", "FN20", false);
    t += 1000;
    list.heard("JA1XYZ", t);                    // no Hello yet
    t += 1000;
    hello("AG7EW", "CN87", true);               // ourselves: never listed
    CHECK_EQ(list.stations().size(), (size_t)3);

    const broadcast::Station* w1aw = list.find("w1aw");
    CHECK(w1aw != nullptr);
    CHECK_EQ(list.cell(*w1aw, Column::Distance, t), std::string("3,900 km"));
    CHECK_EQ(list.cell(*w1aw, Column::Bearing, t), std::string("81\xc2\xb0"));
    CHECK_EQ(list.whereLine(*w1aw), std::string("FN31pr \xc2\xb7 3,900 km"));
    CHECK_EQ(list.whereLine(*list.find("JA1XYZ")), std::string("no locator"));
    CHECK_EQ(list.status(*list.find("KC2G"), t).word, std::string("No sessions"));
    CHECK(!list.status(*list.find("KC2G"), t).filled);

    // A QRL names the partner; stale after 20 minutes; QRV clears it.
    status("W1AW", protocol::Status::State::Qrl, "KC2G");
    CHECK_EQ(list.status(*w1aw, t).word, std::string("QSO w/ KC2G"));
    CHECK_EQ(list.cell(*w1aw, Column::Status, t + 25 * 60000), std::string("\xe2\x97\x8b QRL? 25 min ago"));
    status("W1AW", protocol::Status::State::Qrv, "");
    CHECK_EQ(list.status(*w1aw, t).word, std::string("QRV"));
    status("W1AW", protocol::Status::State::Qrt, "");
    CHECK_EQ(list.status(*w1aw, t).word, std::string("QRT"));
    t += 1000;
    protocol::Numbering n("W1AW");
    protocol::Text text;
    text.text = "back again";
    list.onRecord(n.record(text, 0), t);
    CHECK_EQ(list.status(*w1aw, t).word, std::string("QRV"));

    // Sorting: Heard newest first; Distance nearest first, no locator last
    // either way; Call alphabetical.
    std::vector<const broadcast::Station*> s = list.sorted(Column::Heard, true, t);
    CHECK_EQ(s[0]->call, std::string("W1AW"));
    CHECK_EQ(s[1]->call, std::string("JA1XYZ"));
    s = list.sorted(Column::Distance, true, t);
    CHECK_EQ(s[0]->call, std::string("KC2G"));     // FN20 is a little nearer CN87 than FN31
    CHECK_EQ(s[1]->call, std::string("W1AW"));
    CHECK_EQ(s[2]->call, std::string("JA1XYZ"));
    s = list.sorted(Column::Distance, false, t);
    CHECK_EQ(s[0]->call, std::string("W1AW"));
    CHECK_EQ(s[2]->call, std::string("JA1XYZ"));
    s = list.sorted(Column::Call, true, t);
    CHECK_EQ(s[0]->call, std::string("JA1XYZ"));
    CHECK_EQ(s[2]->call, std::string("W1AW"));
    s = list.sorted(Column::Status, true, t);
    CHECK_EQ(s[2]->call, std::string("KC2G"));      // No sessions after QRV

    // Columns by key; every column shows at first.
    Column c = Column::Call;
    CHECK(broadcast::columnFromKey("distance", c) && c == Column::Distance);
    CHECK(broadcast::columnFromKey("snr", c) && c == Column::Snr);
    CHECK(!broadcast::columnFromKey("nope", c));
    CHECK_EQ(broadcast::defaultColumns().size(), (size_t)broadcast::COLUMN_COUNT);

    // SNR: none until a host since Data2G PR #98 reports one.
    CHECK(!list.weakestPath(t));
    CHECK_EQ(list.cell(*w1aw, Column::Snr, t), std::string());
    list.heard("W1AW", t, 9.0);
    list.heard("W1AW", t, 7.0);
    list.heard("KC2G", t, -4.04);
    list.heard("JA1XYZ", t);                    // an older host: no SNR
    CHECK_EQ(list.cell(*w1aw, Column::Snr, t), std::string("+7.0 dB"));
    CHECK_EQ(list.cell(*list.find("KC2G"), Column::Snr, t), std::string("\xe2\x88\x92" "4.0 dB"));
    s = list.sorted(Column::Snr, true, t);
    CHECK_EQ(s[0]->call, std::string("KC2G"));
    CHECK_EQ(s[1]->call, std::string("W1AW"));
    CHECK_EQ(s[2]->call, std::string("JA1XYZ"));  // no SNR last either way
    s = list.sorted(Column::Snr, false, t);
    CHECK_EQ(s[0]->call, std::string("W1AW"));
    CHECK_EQ(s[2]->call, std::string("JA1XYZ"));

    // Band and Frequency: the dial where each was last heard, none
    // before the app reads one (issue #234).
    CHECK(broadcast::columnFromKey("frequency", c) && c == Column::Frequency);
    CHECK_EQ(list.cell(*w1aw, Column::Frequency, t), std::string());
    list.setDial(7074500);
    list.heard("KC2G", t, -4.04);              // the same burst: still heard here
    list.setDial(14105000);
    list.heard("W1AW", t, 7.0);                 // the same burst too
    list.setDial(std::nullopt);
    CHECK_EQ(list.cell(*list.find("W1AW"), Column::Band, t), std::string("20 m"));
    CHECK_EQ(list.cell(*list.find("W1AW"), Column::Frequency, t), std::string("14.105 MHz"));
    CHECK_EQ(list.cell(*list.find("KC2G"), Column::Band, t), std::string("40 m"));
    CHECK_EQ(list.cell(*list.find("JA1XYZ"), Column::Band, t), std::string());
    s = list.sorted(Column::Band, true, t);
    CHECK_EQ(s[0]->call, std::string("KC2G"));     // 40 m before 20 m
    CHECK_EQ(s[1]->call, std::string("W1AW"));
    CHECK_EQ(s[2]->call, std::string("JA1XYZ"));   // not known: last
    s = list.sorted(Column::Frequency, false, t);
    CHECK_EQ(s[0]->call, std::string("W1AW"));
    CHECK_EQ(s[2]->call, std::string("JA1XYZ"));

    // Auto's path: the weakest station heard lately, by its mean.
    std::optional<broadcast::PathReport> path = list.weakestPath(t);
    CHECK(path && path->call == "KC2G" && path->bursts == 1);
    t += 10 * 60000;
    list.heard("W1AW", t, -8.0);                // W1AW's mean: (9 + 7 - 8) / 3
    path = list.weakestPath(t);
    CHECK(path && path->call == "KC2G");
    t += 6 * 60000;                             // KC2G's report is 16 min old
    path = list.weakestPath(t);
    CHECK(path && path->call == "W1AW" && path->bursts == 3 && std::fabs(path->dB - 8.0 / 3.0) < 1e-9);
    t += broadcast::PATH_WINDOW_MS;
    CHECK(!list.weakestPath(t));
    // Heard again after so long, the old bursts are forgotten.
    list.heard("W1AW", t, 2.0);
    path = list.weakestPath(t);
    CHECK(path && path->bursts == 1 && path->dB == 2.0);
    // One station's path over the last few minutes, for a picture's gear.
    t += 60000;
    list.heard("w1aw", t, -4.0);
    t += 4 * 60000;
    list.heard("W1AW", t, -6.0);
    path = list.pathFrom("W1AW", t, 5 * 60000);   // the last three
    CHECK(path && path->bursts == 3 && std::fabs(path->dB - (2.0 - 4.0 - 6.0) / 3.0) < 1e-9);
    path = list.pathFrom("W1AW", t, 2 * 60000);   // only the last
    CHECK(path && path->bursts == 1 && path->dB == -6.0);
    CHECK(!list.pathFrom("W1AW", t + 3 * 60000, 2 * 60000));
    CHECK(!list.pathFrom("JA1XYZ", t, 5 * 60000)); // heard with no SNR
    CHECK(!list.pathFrom("G4XYZ", t, 5 * 60000));  // never heard

    // One burst told twice, by its HEARD line and by the Hand reference on
    // its frames, in either order, counts once; the next burst counts.
    t += 60000;
    CHECK(list.heard("W1AW", t, 3.5));
    CHECK(!list.heard("W1AW", t + 200, 3.5));
    CHECK(list.heard("W1AW", t + 300, 3.4));        // another burst, another figure
    CHECK(list.heard("W1AW", t + broadcast::SAME_BURST_MS + 400, 3.4)); // the same figure, later
    path = list.pathFrom("W1AW", t + broadcast::SAME_BURST_MS + 400, 60000);
    CHECK(path && path->bursts == 3);
    CHECK(list.heard("JA1XYZ", t));                 // no SNR: heard, nothing to tell apart
    CHECK(list.heard("JA1XYZ", t));
    CHECK(!list.heard("", t, 1.0));
}

void testReconnect()
{
    link::Reconnect r;
    CHECK(!r.waiting());
    r.failed(0);
    CHECK(r.waiting() && !r.due(1999) && r.due(2000));
    CHECK_EQ(r.secondsLeft(0), 2);
    CHECK_EQ(r.secondsLeft(1001), 1);
    r.trying();
    r.failed(2000);
    CHECK_EQ(r.secondsLeft(2000), 4);
    r.failed(0);
    r.failed(0);
    r.failed(0);
    r.failed(0);
    CHECK_EQ(r.secondsLeft(0), 30);
    CHECK_EQ(r.failures(), 6);
    r.connected();
    CHECK(!r.waiting() && r.failures() == 0);
}

} // namespace

// An addressed message holds a file's bursts off for its Ack: until the
// Ack comes, or a listening window in its mode has passed.
void testAnAckHoldsFilesOff()
{
    End a("TEST1", "CN87"), b("TEST2", "FN31");
    a.link.commandUp(now);
    b.link.commandUp(now);
    settle(a, b);
    CHECK_EQ(a.link.yieldHold(), (uint64_t)0);

    // Acknowledged: the hold is lifted.
    b.hold = true;
    std::vector<uint64_t> ids = a.chat.send("@test2 are you there?", "", now);
    settle(a, b, 2);
    CHECK(a.chat.find(ids[0])->state == State::Sent);
    uint64_t sentAt = a.link.lastSentMs();
    CHECK(sentAt != 0);
    CHECK(a.link.yieldHold() > sentAt);
    // A file's burst waits for it.
    uint64_t piece = a.link.broadcast({{0xA0, 1}}, "", now, "piece", true);
    settle(a, b, 2);
    CHECK(a.link.burstState(piece) == HostLink::BurstState::Queued);
    b.hold = false;
    settle(a, b);
    CHECK(a.chat.find(ids[0])->state == State::Acknowledged);
    CHECK_EQ(a.link.yieldHold(), (uint64_t)0);

    // No Ack: the hold runs out by itself, a listening window after.
    ids = a.chat.send("@W1AW hello", "", now);
    settle(a, b, 2);
    CHECK(a.chat.find(ids[0])->state == State::Sent);
    uint64_t window = a.link.yieldHold() - a.link.lastSentMs();
    CHECK(window >= 4000 && window <= 20000);

    // A message for nobody holds nothing.
    a.link.holdYielding(0, now);
    a.chat.send("cq cq", "", now);
    settle(a, b, 2);
    CHECK_EQ(a.link.yieldHold(), (uint64_t)0);
}

const Message* pingRow(const End& end, bool ours)
{
    const Message* found = nullptr;
    for (const Message& m : end.chat.messages())
    {
        if (m.kind == Message::Kind::Ping && m.ours == ours) found = &m;
    }
    return found;
}

void testPingAndPong()
{
    End a("TEST1", "CN87"), b("TEST2", "FN31");
    a.link.commandUp(now);
    b.link.commandUp(now);
    settle(a, b);
    a.snr = -7.5;   // TEST2's host hears TEST1 at -7.5 dB
    b.snr = 3.0;    // and TEST1's hears TEST2 at +3.0

    CHECK_EQ(a.chat.ping("TEST1", "", now), (uint64_t)0);   // never ourselves
    uint64_t id = a.chat.ping("test2", "fsk16r25-r1/3", now);
    CHECK(id != 0);
    const Message* mine = a.chat.find(id);
    CHECK(mine != nullptr && mine->kind == Message::Kind::Ping && mine->to == "TEST2");
    CHECK(mine->state == State::Queued);
    CHECK_EQ(broadcast::pingLine(*mine), std::string("Ping TEST2, queued"));
    CHECK(a.chat.pingGoingOut("TEST2"));
    CHECK_EQ(link::channelLine(a.link).find("ping TEST2") != std::string::npos, true);
    settle(a, b);

    // TEST2 heard it, said how well, and answered in the Ping's mode.
    const protocol::Ping* heard = nullptr;
    for (const protocol::Record& r : b.heard)
        if (r.as<protocol::Ping>() != nullptr) heard = r.as<protocol::Ping>();
    CHECK(heard != nullptr && heard->to == "TEST2" && heard->mode == "fsk16r25-r1/3");
    const Message* theirs = pingRow(b, false);
    CHECK(theirs != nullptr && theirs->from == "TEST1" && theirs->state == State::Sent);
    CHECK(theirs->weHear && std::fabs(*theirs->weHear + 7.5) < 0.01);
    CHECK_EQ(theirs->mode, std::string("fsk16r25-r1/3"));
    CHECK_EQ(broadcast::pingLine(*theirs), std::string("TEST1 pinged us; we hear it at \xE2\x88\x92" "7.5 dB. Pong sent"));

    // The Pong came back: both figures on our row.
    CHECK(mine->state == State::Acknowledged);
    CHECK(mine->theyHear && std::fabs(*mine->theyHear + 7.5) < 0.01);
    CHECK(mine->weHear && std::fabs(*mine->weHear - 3.0) < 0.01);
    CHECK(!a.chat.pingGoingOut("TEST2"));
    std::string line = broadcast::pingLine(*mine);
    CHECK(line.find("Pong from TEST2 in ") == 0);
    CHECK(line.find("it hears us at \xE2\x88\x92" "7.5 dB, we hear it at +3.0 dB") != std::string::npos);
    // It no longer holds a file's bursts off.
    CHECK_EQ(a.link.yieldHold(), (uint64_t)0);

    // Pinged again at once: answered again, with no wait (Jeff,
    // 2026-11-03: a missing Pong most likely means too fast a gear or a
    // fade, so the next try shouldn't be held off).
    size_t rows = b.chat.messages().size();
    id = a.chat.ping("TEST2", "", now);
    settle(a, b);
    CHECK(a.chat.find(id)->state == State::Acknowledged);
    CHECK_EQ(b.chat.messages().size(), rows + 1);

    // The same Ping heard twice is answered once.
    a.twice = true;
    id = a.chat.ping("TEST2", "", now);
    settle(a, b);
    CHECK(a.chat.find(id)->state == State::Acknowledged);
    CHECK_EQ(b.chat.messages().size(), rows + 2);
    size_t pongs = 0;
    for (const protocol::Record& r : a.heard)
        if (r.as<protocol::Pong>() != nullptr) pongs++;
    CHECK_EQ(pongs, (size_t)3);
}

// A ping still waiting for its Pong doesn't hold the next one off; one
// still going out does.
void testPingAgainAtOnce()
{
    End a("TEST1", "CN87"), b("TEST2", "FN31");
    a.link.commandUp(now);
    b.link.commandUp(now);
    settle(a, b);
    a.snr = -9.0;

    // The first Ping is lost to a fade.
    a.dropNext = true;
    uint64_t first = a.chat.ping("TEST2", "", now);
    CHECK(a.chat.pingGoingOut("TEST2"));
    settle(a, b);
    CHECK(a.chat.find(first)->state == State::NotSent);
    CHECK(!a.chat.pingGoingOut("TEST2"));

    // Heard, but its Pong lost on the way back.
    b.dropNext = true;
    uint64_t second = a.chat.ping("TEST2", "", now);
    settle(a, b);
    const Message* m = a.chat.find(second);
    CHECK(m->state == State::Sent && !m->unanswered);
    CHECK(!a.chat.pingGoingOut("TEST2"));

    // Pinged again a moment later, well inside the Pong wait: TEST2
    // answers this one too, and only this row is filled.
    uint64_t third = a.chat.ping("TEST2", "", now);
    CHECK(third != 0);
    settle(a, b);
    CHECK(a.chat.find(third)->state == State::Acknowledged);
    CHECK(a.chat.find(second)->state != State::Acknowledged);
    const Message* there = pingRow(b, false);
    CHECK(there != nullptr && there->state == State::Sent);
}

void testPongWaitsForItsFigure()
{
    End a("TEST1", "CN87"), b("TEST2", "FN31");
    a.link.commandUp(now);
    b.link.commandUp(now);
    settle(a, b);

    // TEST2's host says how well it heard the Ping only after the frame:
    // the Pong waits for it.
    a.snr = -12.0;
    a.heardLate = true;
    uint64_t id = a.chat.ping("TEST2", "", now);
    settle(a, b);
    const Message* mine = a.chat.find(id);
    CHECK(mine->state == State::Acknowledged);
    CHECK(mine->theyHear && std::fabs(*mine->theyHear + 12.0) < 0.01);
    // No S/N from TEST1's host for the Pong (b.snr unset).
    CHECK(!mine->weHear);
    CHECK(broadcast::pingLine(*mine).find("our host gave no S/N for it") != std::string::npos);

    // A host that gives no figure: the Pong goes without one after a wait.
    // (Later, so TEST2's host's last figure is an old burst's.)
    now += 10 * 1000;
    a.snr.reset();
    a.heardLate = false;
    id = a.chat.ping("TEST2", "", now);
    settle(a, b);
    mine = a.chat.find(id);
    CHECK(mine->state == State::Sent);
    for (int i = 0; i < 40 && mine->state != State::Acknowledged; i++) settle(a, b, 1);
    CHECK(mine->state == State::Acknowledged);
    CHECK(!mine->theyHear);
    CHECK(broadcast::pingLine(*mine).find("it gave no S/N for us") != std::string::npos);
}

void testPingUnanswered()
{
    End a("TEST1", "CN87"), b("TEST2", "FN31");
    a.link.commandUp(now);
    b.link.commandUp(now);
    settle(a, b);

    uint64_t id = a.chat.ping("W1AW", "", now);
    settle(a, b);
    const Message* mine = a.chat.find(id);
    CHECK(mine->state == State::Sent && !mine->unanswered);
    CHECK_EQ(broadcast::pingLine(*mine), std::string("Ping W1AW, waiting for its pong"));
    // A file's bursts wait while it does.
    CHECK(a.link.yieldHold() >= mine->dueMs);
    uint64_t wait = mine->dueMs - mine->sentMs;
    CHECK(wait >= broadcast::MIN_PONG_WAIT_MS);
    // The qpsk mode's window: 3 one-codeword bursts and 4 s, twice, after
    // the Pong's own wait.
    link::ModeInfo qpsk = broadcast::findMode(a.link.modes(), "qpsk-r1/3");
    CHECK_EQ(broadcast::pongWaitMs(qpsk),
             std::max(broadcast::MIN_PONG_WAIT_MS, broadcast::PONG_SNR_WAIT_MS + 2 * broadcast::listeningWindowMs(qpsk)));

    now += wait;
    settle(a, b, 1);
    CHECK(mine->unanswered && mine->state == State::Sent);
    CHECK(!a.chat.pingGoingOut("W1AW"));
    CHECK_EQ(broadcast::pingLine(*mine), "No pong from W1AW in " + std::to_string((wait + 500) / 1000) + " s");
}

// The line of from's with that text.
const Message* lineOf(const End& end, const std::string& from, const std::string& text)
{
    for (const Message& m : end.chat.messages())
    {
        if (m.kind == Message::Kind::Text && m.from == from && m.text == text) return &m;
    }
    return nullptr;
}

uint8_t reactionBy(const Message* m, const std::string& call)
{
    if (m == nullptr) return 0;
    for (const protocol::Reacted& r : m->reactions)
    {
        if (r.call == call) return r.code;
    }
    return 0;
}

void testReactions()
{
    std::filesystem::path dir = std::filesystem::temp_directory_path() / "ragtime-broadcast-reactions-test";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::string path = (dir / "broadcast.log").string();

    {
        End a("TEST1", "CN87"), b("TEST2", "FN31");
        broadcast::BroadcastLog log(path);
        b.chat.setLog(&log, now);
        a.link.commandUp(now);
        b.link.commandUp(now);
        settle(a, b);
        a.chat.send("CQ CQ de TEST1", "", now);
        settle(a, b);
        const Message* line = lineOf(b, "TEST1", "CQ CQ de TEST1");
        const Message* ours = lineOf(a, "TEST1", "CQ CQ de TEST1");
        CHECK(line != nullptr && ours != nullptr);
        if (line == nullptr || ours == nullptr) return;

        // Not on our own line, nor with a code outside the palette.
        CHECK(!a.chat.canReact(*ours));
        CHECK(!a.chat.react(ours->id, 1, now));
        CHECK(b.chat.canReact(*line));
        CHECK(!b.chat.react(line->id, 0, now));
        CHECK(!b.chat.react(line->id, 200, now));

        // A thumbs up waits to ride with TEST2's next line.
        CHECK(b.chat.react(line->id, 1, now));
        CHECK(!b.chat.react(line->id, 1, now));     // the same again does nothing
        CHECK_EQ(line->myWaiting, (uint8_t)1);
        CHECK_EQ(b.chat.reactionsWaiting(), (size_t)1);
        settle(a, b);
        CHECK(ours->reactions.empty());
        b.chat.send("gm all", "", now);
        settle(a, b);
        CHECK_EQ(reactionBy(ours, "TEST2"), (uint8_t)1);
        CHECK_EQ(line->myReaction, (uint8_t)1);
        CHECK_EQ(line->myWaiting, (uint8_t)0);
        CHECK_EQ(b.chat.reactionsWaiting(), (size_t)0);
        std::vector<BroadcastChat::ReactionNote> notes = a.chat.takeReactionNotes();
        CHECK(notes.size() == 1 && notes[0].from == "TEST2" && notes[0].code == 1 && notes[0].message == ours->id);
        CHECK(a.chat.takeReactionNotes().empty());

        // A later one replaces it. With nothing to ride with, it goes alone
        // after REACTION_RIDE_MS.
        CHECK(b.chat.react(line->id, 13, now));
        now += broadcast::REACTION_RIDE_MS - 2000;
        settle(a, b);
        CHECK_EQ(reactionBy(ours, "TEST2"), (uint8_t)1);
        now += 2000;
        settle(a, b);
        CHECK_EQ(reactionBy(ours, "TEST2"), (uint8_t)13);
        CHECK_EQ(ours->reactions.size(), (size_t)1);
        CHECK_EQ(line->myReaction, (uint8_t)13);

        // Lone bursts go at most every REACTION_LONE_GAP_MS.
        CHECK(b.chat.react(line->id, 2, now));
        now += broadcast::REACTION_RIDE_MS;
        settle(a, b);
        CHECK_EQ(reactionBy(ours, "TEST2"), (uint8_t)13);
        now += broadcast::REACTION_LONE_GAP_MS - broadcast::REACTION_RIDE_MS;
        settle(a, b);
        CHECK_EQ(reactionBy(ours, "TEST2"), (uint8_t)2);

        // One still waiting can be taken back; one on the air can't.
        CHECK(b.chat.react(line->id, 3, now));
        CHECK(b.chat.reactionWaiting(line->id));
        CHECK(b.chat.unreact(line->id));
        CHECK_EQ(line->myWaiting, (uint8_t)0);
        CHECK_EQ(line->myReaction, (uint8_t)2);
        CHECK(!b.chat.unreact(line->id));
        // Choosing the one on the air while another waits takes that back.
        CHECK(b.chat.react(line->id, 4, now));
        CHECK(b.chat.react(line->id, 2, now));
        CHECK(!b.chat.reactionWaiting(line->id));
        CHECK_EQ(line->myWaiting, (uint8_t)0);

        // A reaction rides with our Acks too. TEST1's @line to TEST2: its
        // Ack is lost, and TEST2's reaction, riding with the next, counts
        // as one.
        a.chat.takeReactionNotes();
        std::vector<uint64_t> ids = a.chat.send("@TEST2 are you there?", "", now);
        b.dropNext = true;
        settle(a, b);
        const Message* asked = a.chat.find(ids[0]);
        CHECK(asked != nullptr && asked->state == State::Sent);
        const Message* there = lineOf(b, "TEST1", "are you there?");
        CHECK(there != nullptr);
        if (there != nullptr) CHECK(b.chat.react(there->id, 15, now));
        b.chat.checkIn("", now);
        settle(a, b);
        CHECK(asked != nullptr && asked->state == State::Acknowledged);
        CHECK_EQ(reactionBy(asked, "TEST2"), (uint8_t)15);

        // Cancelled with the message it rode with, it waits again.
        b.link.setPaused(true, now);
        CHECK(b.chat.react(line->id, 6, now));
        std::vector<uint64_t> held = b.chat.send("never mind", "", now);
        settle(a, b);
        CHECK_EQ(b.chat.reactionsWaiting(), (size_t)0);
        CHECK(b.chat.cancel(held[0]));
        CHECK(b.chat.reactionWaiting(line->id));
        b.link.setPaused(false, now);
        now += broadcast::REACTION_LONE_GAP_MS;
        settle(a, b);
        CHECK_EQ(reactionBy(ours, "TEST2"), (uint8_t)6);
        CHECK_EQ(line->myReaction, (uint8_t)6);

        now += 60000;
        b.chat.closeLog(now);
    }

    // Ragtime opens again: the reactions are kept with their lines.
    {
        End b("TEST2", "FN31");
        broadcast::BroadcastLog log(path);
        b.chat.setLog(&log, now);
        const Message* line = lineOf(b, "TEST1", "CQ CQ de TEST1");
        CHECK(line != nullptr && line->past);
        if (line != nullptr) CHECK_EQ(line->myReaction, (uint8_t)6);
        const Message* there = lineOf(b, "TEST1", "are you there?");
        if (there != nullptr) CHECK_EQ(there->myReaction, (uint8_t)15);
        // A past line still takes one.
        if (line != nullptr) CHECK(b.chat.canReact(*line));
    }

    // A reaction heard before its line (the line repaired later) waits for
    // it.
    {
        End c("TEST3", "DM79");
        protocol::Record reaction;
        reaction.header.callsign = "TEST4";
        reaction.header.seq = 3;
        reaction.header.time = (uint32_t)(now / 1000);
        reaction.body = protocol::Reaction{"TEST5", 9, 7};
        c.chat.onRebuilt(reaction, now);
        protocol::Record text;
        text.header.callsign = "TEST5";
        text.header.seq = 9;
        text.header.time = (uint32_t)(now / 1000);
        protocol::Text t;
        t.text = "late but whole";
        text.body = t;
        c.chat.onRebuilt(text, now);
        CHECK_EQ(reactionBy(lineOf(c, "TEST5", "late but whole"), "TEST4"), (uint8_t)7);
    }
    std::filesystem::remove_all(dir, ec);
}

// Edits (docs/PROTOCOL.md, "Edits"): a line of ours fixed before its seal.
// Here there are no seals, so nothing closes the window but the check.
void testEdits()
{
    End a("TEST1", "CN87"), b("TEST2", "FN31");
    a.link.commandUp(now);
    b.link.commandUp(now);
    settle(a, b);

    std::vector<uint64_t> ids = a.chat.send("helo world", "", now);
    settle(a, b);
    const Message* mine = a.chat.find(ids[0]);
    CHECK(mine->state == State::Sent && mine->aired);
    size_t listed = b.chat.messages().size();
    const Message* heard = last(b);
    CHECK(heard != nullptr && heard->text == "helo world" && !heard->edited);
    protocol::Record first = heard != nullptr ? b.heard.back() : protocol::Record();

    // On the air: the same item goes again, fixed and marked so.
    CHECK(a.chat.canEdit(*mine));
    CHECK(a.chat.edit(ids[0], "hello world", "", now) == BroadcastChat::EditResult::Edited);
    CHECK(mine->state == State::Queued && mine->edited);
    CHECK_EQ(mine->text, std::string("hello world"));
    CHECK_EQ(mine->firstText, std::string("helo world"));
    CHECK(a.chat.edit(ids[0], "hello world", "", now) == BroadcastChat::EditResult::Unchanged);
    settle(a, b);
    CHECK(mine->state == State::Sent);
    CHECK_EQ(a.chat.newestItem(), (uint32_t)1);     // no new number
    CHECK_EQ(b.chat.messages().size(), listed);
    heard = last(b);
    CHECK(heard != nullptr && heard->text == "hello world" && heard->edited && heard->firstText == "helo world");
    CHECK(a.chat.edit(ids[0], "hello world", "", now) == BroadcastChat::EditResult::Unchanged);
    CHECK(a.chat.edit(ids[0], "   ", "", now) == BroadcastChat::EditResult::Unchanged);

    // A late copy of the first text changes nothing, and neither does the
    // fix heard again.
    b.chat.onRebuilt(first, now);
    CHECK(last(b)->text == "hello world");
    CHECK(a.chat.resend(ids[0], "", now));
    settle(a, b);
    CHECK_EQ(b.chat.messages().size(), listed);
    CHECK(last(b)->text == "hello world" && last(b)->firstText == "helo world");

    // Fixed twice: the latest wins, the first text stays the first.
    CHECK(a.chat.edit(ids[0], "hello, world", "", now) == BroadcastChat::EditResult::Edited);
    settle(a, b);
    CHECK(last(b)->text == "hello, world" && last(b)->firstText == "helo world");
    CHECK_EQ(mine->firstText, std::string("helo world"));

    // Still Queued: the text is swapped before it goes, and nobody sees an
    // edit, as nobody saw the typo.
    a.link.setPaused(true, now);
    ids = a.chat.send("qeued up", "", now);
    settle(a, b);
    const Message* queued = a.chat.find(ids[0]);
    CHECK(queued->state == State::Queued && !queued->aired);
    CHECK(a.chat.edit(ids[0], "queued up", "", now) == BroadcastChat::EditResult::Edited);
    CHECK(!queued->edited && queued->state == State::Queued);
    a.link.setPaused(false, now);
    settle(a, b);
    CHECK(queued->state == State::Sent);
    CHECK_EQ(b.chat.messages().size(), listed + 1);
    CHECK(last(b)->text == "queued up" && !last(b)->edited);

    // The callsign is the worst typo: fixed, the right station acks it.
    ids = a.chat.send("@TEST3 you there?", "", now);
    settle(a, b);
    const Message* addressed = a.chat.find(ids[0]);
    CHECK(addressed->state == State::Sent);
    CHECK(a.chat.edit(ids[0], "@test2 you there?", "", now) == BroadcastChat::EditResult::Edited);
    CHECK_EQ(BroadcastChat::typedForm(*addressed), std::string("@TEST2 you there?"));
    settle(a, b);
    CHECK(addressed->state == State::Acknowledged);
    CHECK(last(b)->to == "TEST2" && last(b)->firstText == "@TEST3 you there?");

    // Too long for the line's one frame.
    CHECK(a.chat.edit(ids[0], std::string(400, 'x'), "", now) == BroadcastChat::EditResult::TooLong);
    CHECK_EQ(addressed->text, std::string("you there?"));

    // Once final (its seal gone, here the check says so), no more: but a
    // line never on the air is still the operator's to change.
    a.chat.setDraftCheck([](uint32_t, uint32_t) { return false; });
    CHECK(!a.chat.canEdit(*mine));
    CHECK(a.chat.edit(mine->id, "hi world", "", now) == BroadcastChat::EditResult::Final);
    a.link.setPaused(true, now);
    ids = a.chat.send("not yet gone", "", now);
    CHECK(a.chat.canEdit(*a.chat.find(ids[0])));

    // With the host: wait until it has gone.
    a.link.setPaused(false, now);
    a.hold = true;
    settle(a, b);
    const Message* held = a.chat.find(ids[0]);
    CHECK(held->state == State::Sending);
    CHECK(!a.chat.canEdit(*held) && a.chat.editWaits(*held));
    CHECK(a.chat.edit(ids[0], "now gone", "", now) == BroadcastChat::EditResult::Busy);
}

// A line heard carries the gear it came in when the host names it (Data2G
// PR #455's RXMODE frame ahead of its burst's frames), and none from an
// older host.
void testHeardInAGear()
{
    End a("TEST1", "CN87"), b("TEST2", "FN31");
    b.link.commandUp(now);
    settle(a, b);
    protocol::Numbering numbering("W1AW");
    protocol::Text text;
    text.text = "QST QST";
    std::string rx = "RXMODE n10-qpsk-r1/3";
    std::vector<uint8_t> sub{link::KISS_RXMODE};
    sub.insert(sub.end(), rx.begin(), rx.end());
    std::vector<uint8_t> in = link::kissEncodeSetHardware(0, sub);
    std::vector<uint8_t> frame = link::kissEncode(GROUP_PORT, protocol::encodeFrame({numbering.record(text, 1792627200)}));
    in.insert(in.end(), frame.begin(), frame.end());
    b.link.kissBytes(in.data(), in.size(), now);
    b.events();
    CHECK_EQ(b.chat.messages().size(), (size_t)1);
    CHECK_EQ(b.chat.messages().back().mode, std::string("n10-qpsk-r1/3"));
    CHECK(!b.chat.messages().back().ours);

    // The same host, a burst with no RXMODE before it (its REF clears the last).
    std::string ref = "REF 2 1.00 0.0 1.0";
    std::vector<uint8_t> refSub{link::KISS_REF};
    refSub.insert(refSub.end(), ref.begin(), ref.end());
    in = link::kissEncodeSetHardware(0, refSub);
    text.text = "CQ CQ";
    frame = link::kissEncode(GROUP_PORT, protocol::encodeFrame({numbering.record(text, 1792627210)}));
    in.insert(in.end(), frame.begin(), frame.end());
    b.link.kissBytes(in.data(), in.size(), now + 1000);
    b.events();
    CHECK_EQ(b.chat.messages().size(), (size_t)2);
    CHECK(b.chat.messages().back().mode.empty());
}

// A station heard in a Data2G format the host can't read (BCAST NEWER,
// Data2G issue #468): a note, once an hour a station.
void testNewerFormat()
{
    End a("TEST1", "CN87"), b("TEST2", "FN31");
    b.link.commandUp(now);
    settle(a, b);
    size_t before = b.chat.messages().size();
    std::string lines = "BCAST " + std::to_string(GROUP_PORT) + " NEWER K2XYZ -3.0 ver=4\r";
    b.link.commandBytes(lines.data(), lines.size(), now);
    b.events();
    CHECK_EQ(b.chat.messages().size(), before + 1);
    const Message* note = b.chat.messages().empty() ? nullptr : &b.chat.messages().back();
    CHECK(note != nullptr && note->kind == Message::Kind::Note && note->from == "K2XYZ" &&
          note->text.find("version 4") != std::string::npos && note->text.find("data2g-host") != std::string::npos);
    // Again soon: no second note. Another station: its own.
    now += 60 * 1000;
    b.link.commandBytes(lines.data(), lines.size(), now);
    std::string other = "BCAST " + std::to_string(GROUP_PORT) + " NEWER 1.0\r";
    b.link.commandBytes(other.data(), other.size(), now);
    b.events();
    CHECK_EQ(b.chat.messages().size(), before + 2);
    CHECK(b.chat.messages().back().from.empty() &&
          b.chat.messages().back().text.find("A station") == 0);
    // An hour on: noted again.
    now += broadcast::NEWER_NOTE_MS;
    b.link.commandBytes(lines.data(), lines.size(), now);
    b.events();
    CHECK_EQ(b.chat.messages().size(), before + 3);
}

int main()
{
    testAddressee();
    testNewerFormat();
    testHeardInAGear();
    testPhrasesTyped();
    testMessageBothWays();
    testAddressedAndAcknowledged();
    testAnAckHoldsFilesOff();
    testQrtAndQsy();
    testPingAndPong();
    testPongWaitsForItsFigure();
    testPingUnanswered();
    testPingAgainAtOnce();
    testLongMessageSplits();
    testPauseCancelResend();
    testDuplicateFrame();
    testPlainTextFrames();
    testHistory();
    testHistoryByPages();
    testStations();
    testReconnect();
    testReactions();
    testEdits();
    return ragtime_test::finish();
}
