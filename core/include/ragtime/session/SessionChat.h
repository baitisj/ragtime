// The Session tab's engine: one ragchew at a time, entered on purpose and
// left on purpose (docs/PROTOCOL.md,
// "Sessions").
//
// A session starts only when the operator presses Call or one comes in,
// and ends only on Leave, Leave now, the far end leaving, or the host
// giving the link up. Nothing else here opens or closes one, and a quiet
// link shows as quiet, not closed.
//
// - Call: CONNECT through HostLink. The host calls up to five times; each
//   call keys the transmitter, so the host's PTT reports count the tries
//   ("Calling W1AW, try 2 of 5"). A host that never answers is given up
//   on after CALL_GIVE_UP_MS.
// - Connected: a fresh Numbering, and 0xA0 and our Hello on the data
//   port. The far end's stream is read with protocol::StreamReader, ready
//   from the end of the last session, since its Hello can come before
//   CONNECTED does.
// - Messages: typed text becomes a Text record in the stream. It is Sent
//   once written, and Delivered once the host's BUFFER count shows the far
//   end's modem has acknowledged its last byte (StreamAccount, below).
// - Reactions (react()): an emoji or ham word from the palette on one of
//   the far end's messages, written into the stream at once (it always
//   arrives, and costs about 21 bytes), or when Pause sending lifts.
// - Plain text (issue #274; docs/PROTOCOL.md, "Plain text"): a far end
//   whose stream doesn't open with 0xA0 isn't Ragtime, a terminal or
//   another chat client, perhaps. Its bytes are shown as lines of text
//   (text::PlainLines), unless they look binary, and what the operator
//   types goes to it as plain UTF-8 lines ending in LF; no files,
//   reactions, plugins' records or farewell go to it.
// - Leave: a Status QRV goes into the stream first, so the far end can say
//   "Session ended by AG7EW" rather than "Link lost"; once the host has
//   read it, DISCONNECT, which waits for what is unacknowledged. Leave now
//   is ABORT.
// - Endings: a host since Data2G PR #122 says why a session ended (busy,
//   not listening, refused, idle, the far end's host, link lost or
//   failed), and the strip says so. With an older host the reason is
//   guessed, as before: the far end's farewell, our own Leave, and how
//   long the link was quiet.
//
// - History: with a SessionLog, a call or a session shows what was said
//   with that station before, each earlier session closed by a rule, and
//   the log carries on below. It shows the newest HISTORY_PAGE rows, and
//   loadOlder() puts the page before them in front, back to the station's
//   first session; past MAX_MESSAGES the oldest go back to the log's
//   pages, but not while the history is held.
//
// Files (package G) and anything else that rides in a session plug in as
// a SessionTraffic. No sockets and no clock: the app hands in the data
// port's bytes and HostLink's events, and writes what this gives back.
#ifndef RAGTIME_SESSION_SESSION_CHAT_H
#define RAGTIME_SESSION_SESSION_CHAT_H

#include <cstddef>
#include <functional>
#include <cstdint>
#include <deque>
#include <string>
#include <utility>
#include <vector>

#include "ragtime/history/History.h"
#include "ragtime/link/HostLink.h"
#include "ragtime/protocol/Reactions.h"
#include "ragtime/Translate.h"
#include "ragtime/protocol/Records.h"
#include "ragtime/protocol/Stream.h"
#include "ragtime/session/StreamLog.h"
#include "ragtime/text/PlainText.h"

namespace ragtime
{
namespace session
{

class SessionLog;

// How much of our session stream the host has read and the far end's
// modem has acknowledged, from the host's BUFFER reports. BUFFER n is the
// bytes the host has read from us that the far end has not yet
// acknowledged. Every figure here is a lower bound, so nothing is ever
// counted delivered before it is:
//
// - A count that rose by k means the host read at least k more bytes
//   (acknowledgements only lower it).
// - Of what the host has read, all but n is acknowledged.
// - BUFFER 0 says everything read is acknowledged. One that comes
//   SETTLE_MS or more after a write settles that write as well: the host
//   reads its data port as bytes come and answers each read with a count,
//   so a 0 that late is not from before it read them. (One read that
//   takes an acknowledgement bigger than itself in the same step lowers
//   the count instead of raising it; this is what settles it.)
class StreamAccount
{
public:
    static constexpr uint64_t SETTLE_MS = 2000;

    // Our bytes have gone to the data port.
    void wrote(size_t bytes, uint64_t nowMs);
    // The host's BUFFER report.
    void buffer(int count, uint64_t nowMs);
    // A cut: the host dropped these bytes, from at in our stream, and
    // they never go; of what we wrote, the last unread it had yet to read.
    // Counts that follow leave the dropped ones out.
    void dropped(uint64_t at, uint64_t bytes, uint64_t unread, uint64_t nowMs);
    void reset();

    uint64_t written() const { return written_; }
    uint64_t read() const { return read_; }
    uint64_t acknowledged() const { return acked_; }
    // The host's latest count: bytes waiting for the far end.
    int waiting() const { return count_; }

private:
    struct Write
    {
        uint64_t end;
        uint64_t atMs;
    };
    std::deque<Write> writes_;      // not yet settled
    uint64_t written_ = 0;
    uint64_t read_ = 0;
    uint64_t acked_ = 0;
    int count_ = 0;
};

// One message in the Session tab.
struct Message
{
    enum class State
    {
        Heard,          // the far end's
        Queued,         // ours, not yet written (Pause sending)
        Sent,           // written into the session
        Delivered,      // the far end's modem has acknowledged it
        NotDelivered,   // the session ended first
    };

    // A row is a message, a file that went in a session (from the log), or
    // the rule drawn where an earlier session ended.
    enum class Kind
    {
        Text,
        File,
        Rule,
        Note,           // a plugin's line (docs/PLUGINS.md): an App record's notice,
                        // ours or heard, or a chat.note; not kept in the log
    };

    uint64_t id = 0;
    Kind kind = Kind::Text;
    bool ours = false;
    std::string from;
    std::string text;           // the exact UTF-8
    uint32_t seq = 0;
    uint32_t time = 0;          // the record's, Unix seconds
    uint64_t atMs = 0;          // when we made or heard it
    State state = State::Heard;
    uint64_t streamEnd = 0;     // ours, once written: where its record ends in our stream
    bool past = false;          // from an earlier session with the peer, read from the SessionLog
    uint64_t beganMs = 0;       // a rule: when that session began (atMs: when it ended); 0 if not known
    // A file row: where it was saved or sent from (UTF-8, "" if not known),
    // and whether it is an inline picture, shown under its line, or a
    // voice message, its voice card under its line.
    std::string path;
    bool picture = false;
    bool voice = false;
    // A file row: all of it came and matched the digest its offer carried
    // (files::checkedWhole), so it has the seal badge as a live card does.
    bool checked = false;
    // A text row in plain text, not a record: a line from a far end that
    // isn't speaking Ragtime, or ours to it (seq 0).
    bool plain = false;

    // Reactions (docs/PROTOCOL.md, "Reactions"): the far end's, and ours,
    // written or waiting for Pause sending to lift.
    std::vector<protocol::Reacted> reactions;
    uint8_t myReaction = 0;
    uint8_t myWaiting = 0;

    // A note row: the plugin's name, shown after the text, and for a
    // notice the record it came with (app 0 for a chat.note).
    std::string appName;
    uint16_t app = 0;
    uint32_t appTime = 0;
    std::vector<uint8_t> appData;
};

// "Queued", "Sent", "Delivered", "Not delivered"; "" for one heard.
std::string stateLabel(Message::State state);

// What else rides in a session beside its messages: session files
// (package G). Records SessionChat doesn't take itself go to it, and it
// writes its own records into the stream. Every call names the peer.
class SessionTraffic
{
public:
    virtual ~SessionTraffic() = default;

    // The far end's Hello has come: what it takes is in takes.
    virtual void greeted(const std::string& peer, const protocol::Hello& hello) = 0;
    // A record from the far end that isn't Hello, Status or Text.
    virtual void onRecord(const std::string& peer, const protocol::Record& record, uint64_t nowMs) = 0;
    // Of a FileData still arriving, these bytes of the file are in, from
    // offset in it.
    virtual void arriving(const std::string& peer, uint32_t offer, uint32_t offset, const uint8_t* data,
                          size_t bytes) = 0;
    // Records to write now, appended to out, numbered by the session's
    // numbering; streamOffset is where out's first byte will sit in our
    // stream. Called whenever SessionChat writes, and on every tick.
    virtual void write(const std::string& peer, protocol::Numbering& numbering, uint64_t streamOffset,
                       uint64_t nowMs, std::vector<uint8_t>& out) = 0;
    // The far end's modem has acknowledged our stream up to here.
    virtual void acknowledged(const std::string& peer, uint64_t streamAcked) = 0;
    // We are leaving: the last records to write before the farewell.
    virtual void leaving(const std::string& peer, protocol::Numbering& numbering, uint64_t nowMs,
                         std::vector<uint8_t>& out) = 0;
    // When the host can cut (DATA2G ON), asked before each write: true
    // once for each time what the host holds of ours should be dropped
    // (a file stopped with its bytes still going out).
    virtual bool wantsCut(const std::string& peer)
    {
        (void)peer;
        return false;
    }
    // A cut was made: our stream from streamFrom on never went, though
    // the record it fell in is finished all the same. The FileData records
    // that began there are gone; what they carried may go again.
    virtual void cut(const std::string& peer, uint64_t streamFrom)
    {
        (void)peer;
        (void)streamFrom;
    }
    virtual void ended(const std::string& peer, uint64_t nowMs) = 0;
    // Something is still moving with the peer: Leave asks first.
    virtual bool busy(const std::string& peer) const = 0;
};

class SessionChat
{
public:
    enum class Phase
    {
        None,           // no session yet
        Calling,
        Connected,
        Leaving,        // Leave or Leave now pressed
        Ended,          // the last one has ended; its messages stay readable
    };

    // Why the last session ended.
    enum class Ending
    {
        NoAnswer,       // five calls, or CALL_GIVE_UP_MS, with no answer
        Refused,        // the host wouldn't make the call
        Cancelled,      // we stopped the call
        Left,           // we left
        LeftThere,      // the far end left: its farewell came
        LinkLost,       // the host ended it, with no farewell from the far end
        HostLost,       // the command port closed
        DataLost,       // the session data port closed
        // From the reasons hosts since Data2G PR #122 give:
        Busy,           // the far end is in another session
        NotListening,   // the far end isn't taking sessions
        RefusedThere,   // the far end's host refused the call (another version, or its operator)
        IdleClosed,     // our host closed it: no data either way for its idle timeout
        ClosedThere,    // the far end's host closed it, with no farewell
        ClosedHere,     // our host closed it for another of its clients (DISCONNECTED CLIENT, not ours)
    };

    struct Event
    {
        enum class Type
        {
            Calling,        // peer
            Started,        // peer, incoming: the tab pops open
            Ended,          // peer, ending
            Heard,          // a message from the far end: id
            Reacted,        // the far end reacted to one of our messages: id, code
        } type = Type::Started;
        std::string peer;
        bool incoming = false;
        Ending ending = Ending::LinkLost;
        uint64_t id = 0;
        uint8_t code = 0;
    };

    struct Settings
    {
        std::string callsign;
        std::string locator;
        bool acceptsSessions = true;
        std::string software;       // "Ragtime 0.1.0"
        uint8_t takes = protocol::TAKES_ALL_V0;
        std::vector<uint16_t> apps;     // the plugins running here, for the Hello
    };

    // How a plugin's App record in the stream fares: the host has read it
    // (it goes in the next burst), then the far end's modem acknowledged it.
    struct AppProgress
    {
        enum class What
        {
            Transmitted,
            Delivered,
        };
        uint64_t id = 0;
        What what = What::Transmitted;
    };

    // The host calls five times.
    static constexpr int CALL_TRIES = 5;
    // A call the host hasn't settled in this long is stopped (a host that
    // never answers a CONNECT).
    static constexpr uint64_t CALL_GIVE_UP_MS = 180 * 1000;
    // Our bytes waiting this long with nothing back from the far end: the
    // strip says "Link quiet".
    static constexpr uint64_t QUIET_MS = 30 * 1000;
    // Leave waits this long for the host to read the farewell before it
    // sends DISCONNECT anyway.
    static constexpr uint64_t FAREWELL_WAIT_MS = 10 * 1000;
    // The far end's farewell and the host's DISCONNECTED come on different
    // ports, in either order: for this long after a session ends without
    // one, the far end's stream is still read, and a farewell found there
    // turns "Link lost" into "Session ended by W1AW".
    static constexpr uint64_t AFTERGLOW_MS = 1000;
    // data2g-host hangs up a session with no data either way for 5 minutes
    // (Data2G's IDLE_CLOSE_S, docs/DATA2G.md "Sessions"), or what TIMEOUT
    // set. A host since Data2G PR #122 says so (IDLE); with an older one,
    // or when the far end's host hangs up (PEER), a session that ends after
    // about that long without data is taken as that, not as a lost link:
    // from 5 s short of it (the far end's host may count from a little
    // earlier) to 30 s past it (the hosts' goodbyes).
    static constexpr uint64_t HOST_IDLE_CLOSE_MS = 300 * 1000;
    static constexpr uint64_t HOST_IDLE_EARLY_MS = 5 * 1000;
    static constexpr uint64_t HOST_IDLE_LATE_MS = 30 * 1000;
    // Messages kept in the tab; the oldest go first, back to the log's
    // pages, unless the history is held.
    static constexpr size_t MAX_MESSAGES = 2000;
    // The rows of history read in at once: the newest first, then a page
    // more each time the tab asks.
    static constexpr size_t HISTORY_PAGE = 500;
    // The longest message taken at once, in bytes.
    static constexpr size_t MAX_TYPED = 2000;
    // A cut (CLEANTXBUFFER, docs/PROTOCOL.md "Cuts") is asked for once
    // nothing has gone to the data port for this long, so the host has
    // read all of it.
    static constexpr uint64_t CUT_QUIET_MS = 500;
    // A message cuts in ahead of file bytes when more than this waits at
    // the host.
    static constexpr int CUT_FOR_CHAT_BYTES = 1024;
    // A cut the host hasn't answered in this long is taken as made of
    // nothing.
    static constexpr uint64_t CUT_ANSWER_MS = 10 * 1000;
    // Plain text that began this little before a session did is that
    // session's far end, a step ahead of CONNECTED; older, it is the last
    // session's late bytes, and the new session starts clean.
    static constexpr uint64_t PLAIN_EARLY_MS = 5 * 1000;

    explicit SessionChat(link::HostLink& link);

    void setSettings(const Settings& settings);
    const Settings& settings() const { return settings_; }
    void setTraffic(SessionTraffic* traffic) { traffic_ = traffic; }
    // Where sessions are kept: a call or a session shows what was said
    // with the station before, and its own messages are added. None: each
    // session starts with an empty tab.
    void setLog(SessionLog* log) { log_ = log; }

    // The page of the station's history before the tab's first row, put in
    // front of it, marked past: how many rows came (0 at the start of the
    // history, or with no log).
    size_t loadOlder();
    // True while the log has rows from before the tab's first.
    bool olderInLog() const { return log_ != nullptr && pages_.more(); }
    // While held, no old row is dropped: the operator is reading up there.
    // Let go, the tab goes back to MAX_MESSAGES rows.
    void holdHistory(bool hold);
    // Pages of the log's history put in front, as loadOlder() does, until
    // a row match() takes is in messages(): its index there, the newest
    // such row (rows already shown are looked at first), or NOT_FOUND
    // when the history ends first. Loading holds the history
    // (holdHistory(true)), so the row stays until the tab lets go.
    // Match on the row's atMs, from and seq: they are the same in every
    // file of the history.
    size_t loadThrough(const std::function<bool(const Message&)>& match);
    static constexpr size_t NOT_FOUND = static_cast<size_t>(-1);

    //---------------------------------------------------------------------
    // The operator
    //---------------------------------------------------------------------

    // Call: false if the host or the data port isn't up, or a session is.
    bool call(const std::string& peer, uint64_t nowMs);
    // Leave: the farewell, then DISCONNECT. While calling, stops the call.
    bool leave(uint64_t nowMs);
    // Leave now: ABORT.
    bool leaveNow(uint64_t nowMs);
    // Sends typed text into the session; 0 for blank text, text over
    // MAX_TYPED, or no session up.
    uint64_t send(const std::string& typed, uint64_t nowMs);
    // Re-send: the text of one of our messages goes again as a new message,
    // in this session or a later one (the stream already resends what the
    // link loses, so the same record again would only be a duplicate). 0
    // for a message still Queued, or no session up.
    uint64_t resend(uint64_t id, uint64_t nowMs);
    static bool canResend(const Message& message)
    {
        return message.kind == Message::Kind::Text && message.ours && message.state != Message::State::Queued;
    }
    // Reactions: one of the far end's messages in this session takes one,
    // once its Hello says it takes them.
    bool canReact(const Message& message) const;
    // Our reaction to the message: into the stream at once, or when Pause
    // sending lifts. False for a code not in the palette, or the one given.
    bool react(uint64_t id, uint8_t code, uint64_t nowMs);
    // A plugin's App record (docs/PLUGINS.md) into the stream, ahead of
    // file data as a message goes: its id for takeAppProgress(), or 0 with
    // no session connected. One the session ends under before it is
    // delivered just stops being reported.
    uint64_t sendApp(const protocol::App& app, uint64_t nowMs);
    std::vector<AppProgress> takeAppProgress();
    // App records the far end sent, for the plugins.
    std::vector<protocol::Record> takeApps();
    // A plugin's line in the tab (Kind::Note). Returns its row.
    uint64_t addNote(const std::string& from, const std::string& text, const std::string& appName, bool ours,
                     uint64_t nowMs, uint16_t app = 0, uint32_t appTime = 0, std::vector<uint8_t> appData = {});
    // A plugin's line given new words (a card shown again under its id):
    // false when the row is gone or isn't a plugin's.
    bool setNote(uint64_t id, const std::string& text);

    // Pause sending: new messages wait as Queued.
    void setPaused(bool paused, uint64_t nowMs);
    bool paused() const { return paused_; }

    //---------------------------------------------------------------------
    // The ports
    //---------------------------------------------------------------------

    // Every HostLink event goes here.
    void onEvent(const link::HostLink::Event& event, uint64_t nowMs);
    // The data port's bytes. Returns the far end's records read, for the
    // station list; none before the session is up (they wait for it).
    std::vector<protocol::Record> dataBytes(const uint8_t* bytes, size_t length, uint64_t nowMs);
    // What to write to the data port.
    std::vector<uint8_t> takeDataOutput(uint64_t nowMs);
    // The data port connected or closed. Closed under a session, the
    // session ends: its BUFFER counts can't be matched to anything more.
    void dataPort(bool up, uint64_t nowMs);
    bool dataUp() const { return dataUp_; }
    // The timers: the call's give-up, the farewell's wait.
    void tick(uint64_t nowMs);

    std::vector<Event> takeEvents();

    //---------------------------------------------------------------------
    // What the tab shows
    //---------------------------------------------------------------------

    Phase phase() const { return phase_; }
    // A session is up or being called: the tab is live.
    bool active() const { return phase_ == Phase::Calling || phase_ == Phase::Connected || phase_ == Phase::Leaving; }
    const std::string& peer() const { return peer_; }
    bool incoming() const { return incoming_; }
    // "try 2 of 5": 1 to CALL_TRIES.
    int callTry() const;
    // When the phase began: the call, the connection, the leaving, the end.
    uint64_t sinceMs() const { return sinceMs_; }
    uint64_t connectedMs() const { return connectedMs_; }
    uint64_t lastHeardMs() const { return lastHeardMs_; }
    // Our bytes wait and nothing has come back for QUIET_MS.
    bool quiet(uint64_t nowMs) const;
    // Since anything last came back, while bytes wait.
    uint64_t quietForMs(uint64_t nowMs) const;
    int bandwidthHz() const { return bandwidthHz_; }
    const std::string& mode() const { return mode_; }
    Ending ending() const { return ending_; }
    // The far end's stream isn't Ragtime's.
    bool foreign() const { return reader_.foreign(); }
    // ... and is plain text: its lines are shown, and ours go as lines.
    bool plainText() const { return reader_.plain(); }
    // ... that turned out to be binary, and isn't shown.
    bool plainBinary() const { return reader_.plain() && plain_.binary(); }
    bool greeted() const { return reader_.greeted(); }
    const protocol::StreamReader& reader() const { return reader_; }
    const protocol::Hello& theirHello() const { return reader_.hello(); }
    // Something rides in the session (files): Leave should ask first.
    bool trafficBusy() const;
    // A cut is under way: nothing is written until it is mended.
    bool cutting() const { return cutting_ != Cutting::None; }
    // Cuts made this session, and bytes they kept off the air.
    int cuts() const { return cuts_; }
    uint64_t cutBytes() const { return cutBytes_; }

    const StreamAccount& stream() const { return account_; }
    const protocol::Numbering& numbering() const { return numbering_; }

    const std::deque<Message>& messages() const { return messages_; }
    const Message* find(uint64_t id) const;
    // Goes up with every change, so a view knows when to redraw.
    uint64_t version() const { return version_; }

    // The status strip: "Calling W1AW, try 2 of 5", "Connected to W1AW ·
    // 14 min · 2300 Hz · 312 bytes waiting · heard 12 s ago", "Link quiet ·
    // 1:10 · data2g-host is still retrying", "Leaving, waiting for 312
    // bytes to be acknowledged", "Session ended by W1AW at 14:32".
    struct Strip
    {
        std::string text;
        bool amber = false;     // Link quiet
        bool live = false;      // a session is up or being called
        // In the typing line, in red, once a session has lost its link:
        // LOST_HINT. The far end may still hear a broadcast (Jeff,
        // 2026-11-14). Empty otherwise.
        std::string hint;
    };
    static constexpr const char* LOST_HINT = RT_N_("Session lost; try Broadcast");
    // utcOffsetS turns the clock times into local time.
    Strip strip(uint64_t nowMs, long utcOffsetS = 0) const;

private:
    void begin(const std::string& peer, bool incoming, int bandwidth, uint64_t nowMs);
    void finish(Ending ending, uint64_t nowMs);
    void write(const std::vector<uint8_t>& bytes, uint64_t nowMs, uint64_t message = 0);
    void writeQueued(uint64_t nowMs);
    void writeFarewell(uint64_t nowMs);
    bool canCut() const;
    void startCut(uint64_t nowMs);
    void stepCut(uint64_t nowMs);
    void onClean(const link::CommandEvent::Clean& clean, uint64_t nowMs);
    void dropCut(uint64_t from, uint64_t to, uint64_t unread, uint64_t nowMs);
    void mend(uint64_t nowMs);
    void endCut();
    void onRecord(const protocol::Record& record, uint64_t nowMs);
    void onReaction(const protocol::Record& record, const protocol::Reaction& reaction);
    void writeReactions(uint64_t nowMs);
    void settle();
    void checkFarewell(uint64_t nowMs);
    void heard(uint64_t nowMs);
    void trim();
    // Rules heading a page of history go back to the pages.
    void keepUnder(std::vector<Message>& page);
    void endAfterglow(uint64_t nowMs);
    void resetReader();
    // A plain far end's lines into the tab (up: the session is, so the
    // files are told it takes none).
    void showPlain(uint64_t nowMs, bool up);
    void flushPlain(uint64_t nowMs);
    bool isPlainMessage(uint64_t id) const;
    void endLog();
    void showHistory(const std::string& peer);
    void logState(const Message& m);
    void emit(Event event) { events_.push_back(std::move(event)); }
    void changed() { version_++; }

    link::HostLink& link_;
    Settings settings_;
    SessionTraffic* traffic_ = nullptr;
    SessionLog* log_ = nullptr;
    history::Pages<Message> pages_;     // the station's rows older than the tab's
    bool holdingHistory_ = false;
    uint64_t logEndMs_ = 0;         // a session's end, kept back through the afterglow

    Phase phase_ = Phase::None;
    std::string peer_;
    bool incoming_ = false;
    int tries_ = 0;
    bool pttOn_ = false;
    uint64_t sinceMs_ = 0;
    uint64_t connectedMs_ = 0;
    uint64_t lastHeardMs_ = 0;
    uint64_t waitingSinceMs_ = 0;   // the latest time something came back, or our bytes began to wait
    int bandwidthHz_ = 0;
    std::string mode_;
    Ending ending_ = Ending::LinkLost;
    link::CommandEvent::Disconnect why_;    // the host's reason for the ending, if it gave one
    uint64_t idleCloseMs_ = HOST_IDLE_CLOSE_MS;     // our host's idle timeout as the session ended
    bool cancelling_ = false;       // we stopped the call
    bool gaveUp_ = false;           // CALL_GIVE_UP_MS ran out
    bool dataLost_ = false;
    bool farewellHeard_ = false;
    bool greetedTold_ = false;
    bool farewellPending_ = false;  // written; DISCONNECT once the host has read it
    uint64_t farewellEnd_ = 0;
    uint64_t farewellMs_ = 0;
    uint64_t afterglowUntilMs_ = 0;  // ended without a farewell: still reading until then
    bool dataUp_ = false;
    bool paused_ = false;

    protocol::Numbering numbering_;
    protocol::StreamReader reader_;
    text::PlainLines plain_;        // a plain far end's lines
    uint64_t plainSinceMs_ = 0;     // when the reader found the stream plain
    bool binaryTold_ = false;
    std::vector<protocol::Record> early_;   // the far end's, read before the session was up
    StreamAccount account_;
    std::vector<uint8_t> out_;
    std::vector<std::pair<size_t, uint64_t>> outMessages_;   // where in out_ a message's record starts

    // Cuts. Host offsets count every byte the data port took this
    // session, cut ones too; stream offsets, the far end's, leave cut ones
    // out.
    enum class Cutting
    {
        None,
        Quiet,      // waiting for the host to have read all we wrote
        Asked,      // CLEANTXBUFFER sent
        Settling,   // bytes on air when it was cut: waiting for SETTLED
    };
    StreamLog sent_;                // our stream, from the first record not yet acknowledged
    Cutting cutting_ = Cutting::None;
    uint64_t hostWritten_ = 0;
    uint64_t hostDropped_ = 0;      // host offset less stream offset, past the last cut
    uint64_t cutBase_ = 0;          // hostDropped_ when this cut began
    std::vector<std::pair<uint64_t, uint64_t>> cutRanges_;    // host offsets cut this time
    bool limbo_ = false;
    int cutTries_ = 0;
    uint64_t cutAskedMs_ = 0;
    uint64_t lastWriteMs_ = 0;
    bool leaveAfterCut_ = false;
    int cuts_ = 0;
    uint64_t cutBytes_ = 0;
    std::deque<std::pair<uint64_t, std::vector<uint8_t>>> queued_;  // messages paused, by id, coded
    std::vector<uint64_t> reactionsHeld_;   // messages whose myWaiting waits for Pause sending to lift
    // Plugins' App records of ours not yet delivered, by the id sendApp
    // gave (from nextId_, as messages' are, so the stream log follows
    // them through cuts).
    struct AppOut
    {
        uint64_t id = 0;
        uint64_t streamEnd = 0;
        bool written = false;
        bool transmitted = false;
    };
    std::deque<AppOut> appsOut_;
    std::vector<AppProgress> appProgress_;
    std::vector<protocol::Record> appsHeard_;

    std::deque<Message> messages_;
    std::vector<Event> events_;
    uint64_t nextId_ = 1;
    uint64_t version_ = 0;
};

// "14 min", "1 h 5 min", "less than a minute".
std::string sessionLength(uint64_t ms);
// "1:10", "12:05", "1:02:03".
std::string clockLength(uint64_t ms);
// "14:32", in the offset's time.
std::string clockTime(uint64_t unixMs, long utcOffsetS);

} // namespace session
} // namespace ragtime

#endif
