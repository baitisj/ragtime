// The Broadcast tab's engine: messages on the D2G group, both ways
// (docs/PROTOCOL.md, "Broadcast").
//
// Typed text becomes Text records, numbered by the station's broadcast
// Numbering (kept across restarts by the app), packed into frames and
// handed to HostLink as one burst. Each message then shows Queued,
// Sending, Waiting for the session to go idle, Sent or Not sent from the
// host's ACKMODE reports, as HostLink settles its burst.
//
// - "@W1AW hello" addresses the message to W1AW and asks for an Ack. W1AW
//   answers on the group by itself, and the message shows Acknowledged.
// - A message too long for one frame goes as several Texts, split between
//   words, one frame each, all in one burst.
// - Ping (ping()): a Ping to one station, which answers with a Pong by
//   itself, in the Ping's mode, saying the S/N it heard us at; we read the
//   S/N we hear the Pong at from the host. The row shows both. A Ping to
//   us is answered the same way, once the host has said how well it heard
//   it. Never retried by itself: Ping again is the operator's, at once if
//   they like (no Pong soon most likely means too fast a gear or a fade).
// - Reactions (react()): an emoji or ham word from the palette on a
//   station's line. Ours waits up to REACTION_RIDE_MS to ride in our next
//   burst (a message, Acks, a check-in, a ping), then goes alone, at most
//   one lone burst every REACTION_LONE_GAP_MS. One per station per line, a
//   later one replacing it. A reaction from the station an @message went
//   to counts as its Ack.
// - Check in calls the roll (docs/PROTOCOL.md, "Roll calls"): our Hello
//   goes with a RollCall record and a Hand window after it, once the host
//   has shown it does Hands, and every Ragtime that hears it checks in
//   back by Hand. The window's row lists who did. A roll call heard from
//   another station is answered by Hand the same way, by itself, unless
//   we are in a ragchew or answering is turned off.
// - A Hello rides along in the first frame after the group opens, after
//   the station's settings change, and at most every 10 minutes after
//   that, so the station list learns locators without a burst of its own.
// - History: with a BroadcastLog, the tab opens with what was said before,
//   a rule where Ragtime last closed, and the log carries on below. It
//   opens with the newest HISTORY_PAGE rows, and loadOlder() puts the page
//   before them in front, back to the start of the history (the list asks
//   as the operator scrolls near its top). Past MAX_MESSAGES the oldest
//   rows go back to the log's pages, but not while the history is held
//   (the operator reading up there).
// - Plain text (issue #274; docs/PROTOCOL.md, "Plain text"): a frame
//   heard on the group that isn't Ragtime's but reads as UTF-8 text is
//   shown as a plain line, its sender the call the host's RXFROM frame
//   named ahead of it (Data2G PR #512), or from an older host the call
//   BCAST HEARD named just before or just after it (PLAIN_CALL_MS), else
//   unknown.
//   Nothing is ever sent in plain text on D2G.
//
// No sockets and no clock: the time is passed in, and HostLink is the
// socket-free one the app feeds.
#ifndef RAGTIME_BROADCAST_BROADCAST_CHAT_H
#define RAGTIME_BROADCAST_BROADCAST_CHAT_H

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "ragtime/history/History.h"
#include "ragtime/link/HostLink.h"
#include "ragtime/protocol/Hands.h"
#include "ragtime/protocol/Reactions.h"
#include "ragtime/protocol/Records.h"
#include "ragtime/protocol/Stream.h"
#include "ragtime/text/HamText.h"

namespace ragtime
{
namespace broadcast
{

struct Message
{
    enum class State
    {
        Heard,          // someone else's
        Queued,         // ours, still with us (Pause sending, or waiting its turn)
        Sending,        // with the host, waiting for a clear channel
        Held,           // with the host, held by a session until it goes idle
        Sent,
        NotSent,        // the host dropped it, the link closed, or two minutes passed
        Cancelled,      // taken back before it went
        Acknowledged,   // addressed, and the station's Ack came back
    };

    // A row is a message, a broadcast file (a live card, or one line from
    // the log), or the rule drawn where Ragtime last closed.
    enum class Kind
    {
        Text,
        File,
        Rule,
        Ping,           // a ping of ours and its pong, or a station's ping to us and our pong
        RollCall,       // our check-in that called the roll, and the Hands that answered
                        // it; or a station's roll call we heard, and our Hand
                        // for it
        Note,           // a plugin's line (docs/PLUGINS.md): an App record's notice,
                        // ours or heard, or a chat.note; appName names the plugin.
                        // Not kept in the log
    };

    // A roll call row's course.
    enum class Roll
    {
        Calling,        // the check-in waits to go, its window asked for
        Listening,      // gone, with the window open after it
        Done,           // the window has closed
        NoWindow,       // the host wouldn't open the window: a plain check-in
        Lost,           // the host's armed window gave up before the check-in
                        // went (it waits HAND_ARM_EXPIRE_S): no Hands heard
    };

    // Our answer to a station's roll call (a RollCall row not ours).
    enum class Answer
    {
        Waiting,        // our Hand is with the host, waiting for its slot
        Sent,           // our Hand went: we checked in
        Dropped,        // the host dropped it: the radio was busy
        Refused,        // the host wouldn't send it
        NotAnswered,    // no Hand raised; answerWhy says why
    };

    // A station that checked in by Hand to our roll call.
    struct Hand
    {
        std::string call;           // empty when only a hash came, of no call we know
        uint32_t hash = 0;          // then its protocol::handCallHash
        std::string locator;
        std::optional<double> snr;          // its Hand, as our host heard it
        std::optional<double> theyHear;     // our roll call, as its host heard it
        bool acceptsSessions = false;
        bool automatic = false;
        bool narrow = false;
        int channel = 0;
    };

    uint64_t id = 0;            // this list's own number
    Kind kind = Kind::Text;
    bool ours = false;
    std::string from;
    std::string to;             // addressed to one station, or empty
    bool ackWanted = false;
    std::string text;           // the exact UTF-8
    // Fixed before its seal (docs/PROTOCOL.md, "Edits"): shown edited,
    // with what it first said ("@W1AW hello" when it was addressed); empty
    // when it came fixed already. Ours: aired once it has been on the air,
    // so a fix goes marked as one.
    bool edited = false;
    std::string firstText;
    bool aired = false;
    uint32_t seq = 0;
    uint32_t time = 0;          // the record's, Unix seconds
    uint64_t atMs = 0;          // when we made or heard it
    State state = State::Heard;
    uint64_t burst = 0;         // ours: HostLink's burst id
    std::string mode;           // the mode it went (or is going) out in, when known;
                                // a heard row's, the mode it came in, from a host
                                // since Data2G PR #455
    // A broadcast file's card rather than a message: BroadcastFiles' id
    // for it, with text the file's name. 0 for a file line from the log.
    uint64_t file = 0;
    bool past = false;          // from before Ragtime last closed, read from the BroadcastLog
    std::string outcome;        // a file line from the log: how it ended, when known
    // A file line from the log: where it was saved or sent from ("" if not
    // known), and whether it is an inline picture or a voice message, shown
    // under its line from that file.
    std::string path;
    bool picture = false;
    bool voice = false;

    // A ping row (Kind::Ping): ours to `to`, or `from`'s to us. State is
    // its burst's (ours: the Ping's; theirs: our Pong's), and Acknowledged
    // once the Pong came back. Not kept in the log.
    uint16_t pingNumber = 0;
    std::optional<double> theyHear; // ours: the S/N its Pong says it heard our Ping at
    std::optional<double> weHear;   // the S/N our host heard its Pong (ours) or its Ping (theirs) at
    uint64_t sentMs = 0;            // ours: when the Ping went
    uint64_t dueMs = 0;             // ours: when it counts as unanswered
    uint64_t answeredMs = 0;        // ours: when the Pong came
    bool unanswered = false;        // ours: no Pong by dueMs (a late one still counts)

    // A roll call row (Kind::RollCall). Ours: state is its burst's. A
    // station's (not ours): Heard, with roll Done from the start, and our
    // answer, the channel our Hand goes in (answerChannel) or why none.
    Roll roll = Roll::Calling;
    uint16_t round = 0;
    int rollTag = 0;
    int rollChannels = 0;
    bool rollByCall = false;        // called by Hand call (Data2G PR #506), not a RollCall record
    bool rollWide = false;          // WIDE Hands (Data2G PR #521)
    std::vector<Hand> hands;        // in the order heard
    bool windowShort = false;       // the window's head was missed (our own burst ran into it)
    uint64_t windowEndMs = 0;       // Listening: done by then even if the host never says
    Answer answer = Answer::Waiting;
    int answerChannel = 0;
    std::string answerWhy;
    // The radio's dial when the row was made (ours: the roll called;
    // theirs: the roll call heard), shown in its line with its band
    // (issue #234). 0 when not known: no rig, or none on the Android app.
    uint64_t dialHz = 0;
    // A heard QSY's note (Kind::Note, not ours): where the station went,
    // for the line's Follow link (Ben K1PDX's idea, Jeff 2026-12-07).
    // 0 on every other row.
    uint64_t qsyHz = 0;
    protocol::Status::Width qsyWidth = protocol::Status::Width::Unknown;

    // A text line's reactions (docs/PROTOCOL.md, "Reactions"): the
    // stations', one each, and ours, on the air or waiting to go.
    std::vector<protocol::Reacted> reactions;
    uint8_t myReaction = 0;         // ours, sent
    uint8_t myWaiting = 0;          // ours, chosen and not yet sent

    // A note row (Kind::Note): the plugin's name, shown after the text,
    // and for a notice the record it came with (app 0 for a chat.note),
    // handed to the plugin when its name is clicked.
    std::string appName;
    uint16_t app = 0;
    uint32_t appTime = 0;
    std::vector<uint8_t> appData;

    // A plain text line (Kind::Text, seq 0): a frame of UTF-8 text from a
    // client that isn't Ragtime, its from the call the host heard it from,
    // or empty when the host didn't say.
    bool plain = false;
};

// "Queued", "Sending", "Waiting for the session to go idle", "Sent",
// "Not sent", "Cancelled", "Acknowledged"; "" for one heard.
std::string stateLabel(Message::State state);

// The ping row's words: "Ping W1AW, waiting for its pong", "Pong from W1AW
// in 12 s: it hears us at −8.0 dB, we hear it at −3.5 dB", "W1AW pinged
// us; we hear it at −3.5 dB. Pong sent".
std::string pingLine(const Message& m);

// The roll call row's words: "Your check-in, calling the roll (40 Hand
// channels), queued", "Roll call: listening for Hands", "Roll call: 2
// checked in by Hand: W1AW (FN31, −8 dB), KC2G (FN20, −12 dB)". A
// station's: "AG7EW called the roll: checked in by Hand (Hand channel
// 12)", or "...: not answered, we're in a ragchew". With the dial known,
// the band and frequency follow the roll: "Roll call on 20 m at 14.105
// MHz: 2 checked in by Hand: ...", "AG7EW called the roll on 20 m at
// 14.105 MHz: checked in by Hand (Hand channel 12)".
std::string rollCallLine(const Message& m);

// Hands go this long after the roll call's burst ends: time for every
// host to decode it and its Ragtime to answer (Data2G's advice).
constexpr double ROLL_CALL_DELAY_S = 3.0;
// A roll call goes by Hand call (Data2G PR #506, a burst of 3.24 to
// 6.44 s in place of one codeword of a record, 14.8 s at the floor) only
// when every Ragtime heard this recently said in its Hello that its host
// hears calls, and one has been.
constexpr uint64_t CALL_NET_MS = 30 * 60 * 1000;
// The call's form by the weakest station heard lately: FAST from this S/N
// up, NORMAL from the next, DUP below it or with none heard (Data2G's
// docs/hand-burst.md: 10% failure at -5.5, -6.3 and -9.6 dB on mid-latitude
// fading).
constexpr double CALL_FAST_DB = 3.0;
constexpr double CALL_NORMAL_DB = -3.0;
// A roll call by call asks for WIDE Hands, which ride fast fading the
// others don't, in a net this small (WIDE has half the channels) and with
// the 500 Hz switch off (it gives WIDE only 4).
constexpr size_t WIDE_NET_MAX = 10;

// A Pong waits this long for the host to say how well it heard the Ping
// (its BCAST HEARD may come just before or just after the frame), then goes
// without a figure.
constexpr uint64_t PONG_SNR_WAIT_MS = 3000;
// A plain text frame takes the call of a BCAST HEARD this close to it,
// before or after: the command port and the KISS port each tell of the
// same burst at once, and two bursts are never this close.
constexpr uint64_t PLAIN_CALL_MS = 500;
// A host's S/N for a station this recent is the burst just heard.
constexpr uint64_t SNR_SAME_BURST_MS = 2000;
// A Ping is unanswered after this long, at least: twice the listening
// window in its mode, after the Pong's wait for its figure.
constexpr uint64_t MIN_PONG_WAIT_MS = 20 * 1000;
uint64_t pongWaitMs(const link::ModeInfo& mode);

// A reaction waits this long to ride with our next burst, then goes alone;
// lone ones go at most this often, all that wait in one burst.
constexpr uint64_t REACTION_RIDE_MS = 30 * 1000;
constexpr uint64_t REACTION_LONE_GAP_MS = 60 * 1000;
// Reactions heard before their line (it may come later, repaired), kept
// for so many lines.
constexpr size_t MAX_EARLY_REACTIONS = 200;

// How often a Hello rides along with our messages.
constexpr uint64_t HELLO_EVERY_MS = 10 * 60 * 1000;
// A station heard on D2G in a format data2g-host can't read (BCAST NEWER)
// gets a note in the tab at most this often.
constexpr uint64_t NEWER_NOTE_MS = 60 * 60 * 1000;
// The longest message taken at once, in bytes: about a screenful, a few
// frames.
constexpr size_t MAX_TYPED = 2000;
// Messages kept in the list; the oldest go first, back to the log's
// pages, unless the history is held.
constexpr size_t MAX_MESSAGES = 2000;
// The rows of history read in at once: the newest at the start, then a
// page more each time the list asks.
constexpr size_t HISTORY_PAGE = 500;

class BroadcastLog;

class BroadcastChat
{
public:
    struct Settings
    {
        std::string callsign;
        std::string locator;
        bool acceptsSessions = true;
        std::string software;       // "Ragtime 0.1.0"
        bool answerRollCalls = true;    // check in by Hand to the roll calls heard
        uint8_t takes = protocol::TAKES_ALL_V0; // adapters can advertise a smaller feature set
        std::vector<uint16_t> apps;     // the plugins running here, for the Hello (PROTOCOL.md, "Apps")
    };

    explicit BroadcastChat(link::HostLink& link);

    // A change makes the next message carry a Hello. A new callsign starts
    // its own numbering at newestItem.
    void setSettings(const Settings& settings, uint32_t newestItem);
    const Settings& settings() const { return settings_; }

    // Where the chat is kept: what it holds already goes in front of
    // what this run says, which is added as it happens. None: the tab
    // starts empty.
    void setLog(BroadcastLog* log, uint64_t nowMs);
    // Ragtime is closing: the log's rule goes here.
    void closeLog(uint64_t nowMs);

    // The page of the log's history before the list's first row, put in
    // front of it, greyed and marked past: how many rows came (0 at the
    // start of the history, or with no log).
    size_t loadOlder();
    // True while the log has rows from before the list's first.
    bool olderInLog() const { return log_ != nullptr && pages_.more(); }
    // While held, no old row is dropped: the operator is reading up there.
    // Let go, the list goes back to MAX_MESSAGES rows.
    void holdHistory(bool hold);
    // Pages of the log's history put in front, as loadOlder() does, until
    // a row match() takes is in messages(): its index there, the newest
    // such row (rows already shown are looked at first), or NOT_FOUND
    // when the history ends first. Loading holds the history
    // (holdHistory(true)), so the row stays until the list lets go.
    // Match on the row's atMs, from and seq: they are the same in every
    // file of the history.
    size_t loadThrough(const std::function<bool(const Message&)>& match);
    static constexpr size_t NOT_FOUND = static_cast<size_t>(-1);

    // The newest broadcast item's number, for the app to keep.
    uint32_t newestItem() const { return numbering_.newestItem(); }

    // A record of ours for the group, numbered by the broadcast numbering:
    // a FileAnnounce takes the next item number, a FilePiece its file's
    // (item), and anything else the newest item's.
    protocol::Record record(protocol::Body body, uint32_t time, uint32_t item = 0);

    // Told of every burst of our items the chat hands HostLink, first time
    // or again, so they can be sealed (broadcast::Seals).
    using ItemsFn = std::function<void(const std::vector<protocol::Record>& items, uint64_t burst,
                                       const std::string& mode, uint64_t nowMs)>;
    void onItems(ItemsFn fn) { onItems_ = std::move(fn); }
    // Plugins' messages that ride along in a chat line's burst
    // (plugin::Switchboard::takeRiders): take gives their App records as
    // the burst is made, went its id (0 if it didn't go) and each one's
    // number, in order.
    using RidersFn = std::function<std::vector<protocol::App>(uint64_t nowMs)>;
    using RidersWentFn = std::function<void(uint64_t burst, const std::vector<uint32_t>& seqs, uint64_t nowMs)>;
    void onRiders(RidersFn take, RidersWentFn went)
    {
        takeRiders_ = std::move(take);
        ridersWent_ = std::move(went);
    }

    // A seal of ours riding at the end of each burst the chat hands
    // HostLink (broadcast::Seals sets these): ride may add its records to
    // frames and, when windowTaken is false, a Hand window for its
    // SealRound; rode then gives the burst's id (0 if it didn't go).
    using SealRideFn = std::function<bool(std::vector<std::vector<uint8_t>>& frames, const std::string& mode,
                                          std::optional<link::HostLink::HandWindow>& window, bool windowTaken,
                                          uint64_t nowMs)>;
    using SealRodeFn = std::function<void(uint64_t burst)>;
    void onSealRide(SealRideFn ride, SealRodeFn rode)
    {
        sealRide_ = std::move(ride);
        sealRode_ = std::move(rode);
    }

    // A broadcast file's card among the messages, ours or heard; file is
    // BroadcastFiles' id for it. Returns the card's message id.
    uint64_t addFile(uint64_t file, bool ours, const std::string& from, const std::string& name, uint64_t nowMs);
    // Something a file card shows has changed.
    void fileChanged() { version_++; }
    // A file card's file has ended, as outcome ("Saved", "Sent"), for the
    // log to show next time: with the file's path ("" if not kept) and, for
    // an inline picture or a voice message, which, so the log shows it
    // under its line from that file.
    void fileEnded(uint64_t file, const std::string& outcome, const std::string& path = std::string(),
                   bool picture = false, bool voice = false);

    // "@W1AW" at the start of typed text: the station, and the text after
    // it. False when it isn't addressed.
    static bool addressee(const std::string& typed, std::string& call, std::string& rest);
    // The ham phrases send() will code as one symbol each, as spans of
    // typed (an "@W1AW" in front goes in the record's To, not its text),
    // for the entry line to show as they are typed.
    static std::vector<text::HamText::PhraseSpan> phrases(const std::string& typed);

    // Sends typed text in mode (empty: the group's mode as it stands).
    // Returns the messages it became; none for blank text, text over
    // MAX_TYPED, or no callsign set.
    std::vector<uint64_t> send(const std::string& typed, const std::string& mode, uint64_t nowMs);

    // A Hand of ours waits to go, a roll call's or a plugin's (the host
    // sends one at a time).
    bool handWaiting() const { return !handTo_.empty() || (pluginHandWaiting_ && pluginHandWaiting_()); }
    // A plugin's Hand window is asked for or open: no roll call, and no
    // seal round, until it is over.
    bool pluginWindowOpen() const { return pluginWindowOpen_ && pluginWindowOpen_(); }
    // The plugins' side of that (plugin::Switchboard's handWaiting and
    // windowOpen).
    void setPluginHands(std::function<bool()> handWaiting, std::function<bool()> windowOpen)
    {
        pluginHandWaiting_ = std::move(handWaiting);
        pluginWindowOpen_ = std::move(windowOpen);
    }
    // A roll call of ours is calling or listening for its Hands.
    bool rollUnderWay() const;
    // A station's call from a Hand's 22-bit hash, if we have heard it.
    std::string findCall(uint32_t hash) const;

    // Check in: a Hello of its own, calling the roll when it can
    // (canCallRoll), with a roll call row. False with no callsign set.
    bool checkIn(const std::string& mode, uint64_t nowMs);
    // Whether a check-in now would call the roll: the host has shown it
    // does Hands, and no roll call of ours is still under way.
    bool canCallRoll() const;
    // Whether it would go by Hand call (with WIDE Hands, rollCallWide):
    // our host takes calls, and the net hears them (CALL_NET_MS).
    bool callsRoll(uint64_t nowMs) const;
    bool rollCallWide(uint64_t nowMs) const;
    // Why not, in words for a tooltip; empty when it can.
    std::string whyNoRollCall() const;
    // The stations that checked in by Hand since last asked, with a call
    // we know, for the station list and the path log.
    std::vector<Message::Hand> takeHandCheckIns();
    // Lines for the status bar about our own Hands: "Checked in by Hand
    // to W1AW's roll call".
    std::vector<std::string> takeHandNotes();
    // Puts a call back from the 22-bit hash a Hand carries for a call
    // that isn't standard: the app's, from the station list and the path
    // log. Calls heard here are tried first.
    using CallFinder = std::function<std::string(uint32_t hash)>;
    void setCallFinder(CallFinder fn) { callFinder_ = std::move(fn); }
    // The radio's dial as the app reads it (none: no rig, or not read
    // yet), given to each roll call row as it is made (Message::dialHz).
    void setDial(std::optional<uint64_t> hz) { dialHz_ = hz.value_or(0); }

    // Pings call in mode (empty: the group's mode as it stands). Returns
    // the ping's row; 0 with no callsign set, or call not a callsign or
    // our own.
    uint64_t ping(const std::string& call, const std::string& mode, uint64_t nowMs);
    // A ping of ours to call hasn't gone out yet (queued, sending or
    // held). One waiting for its Pong doesn't count: the operator may
    // ping again at once.
    bool pingGoingOut(const std::string& call) const;
    // Moves the pings on: Pongs that waited long enough for their figure
    // go, and Pings with no Pong by their time show as unanswered.
    void tick(uint64_t nowMs);

    // Our session state on the group: a
    // QRL naming the partner on entering a session, a QRV on leaving it.
    // A QRV goes only after a QRL; a QRL still queued when the session ends
    // is taken back instead, and then no QRV is needed. False when nothing
    // went.
    bool announce(protocol::Status::State state, const std::string& partner, const std::string& mode,
                  uint64_t nowMs);

    // A QRT (closing down) or a QSY (moving to hz, the dial on USB) to the
    // group, alone in its burst, with a line of ours in the tab. Returns
    // the burst, whose Sent or NotSent says it went; 0 when nothing went
    // (no callsign, or the host took nothing). A QRL of ours still out
    // needs no QRV after either.
    uint64_t closeDown(const std::string& mode, uint64_t nowMs);
    uint64_t announceQsy(uint64_t hz, protocol::Status::Width width, const std::string& mode, uint64_t nowMs);

    // Plugins' App records (docs/PLUGINS.md) for the group, in one burst,
    // after a Hello when one is due. Each is numbered here: a sealed one as
    // an item, handed to onItems with the burst so it is sealed. Returns
    // the burst, whose Sent or NotSent settles them; 0 with no callsign set
    // or nothing that could be coded. seqs, when given, gets each one's
    // number in order (0 for one that couldn't be coded).
    // window, when given, is a plugin's Hand window after the burst
    // (docs/PLUGINS.md, "Hands"): 0 if it can't be had, and no Hello goes
    // with it. The burst yields (HostLink::YIELD_GAP_MS): it goes no
    // sooner than 4 s after our last burst was sent, so the station that
    // burst went to has the channel for its answer, and a chat line typed
    // meanwhile goes ahead of it.
    uint64_t sendApps(const std::vector<protocol::App>& apps, const std::string& mode, uint64_t nowMs,
                      const std::string& label, std::vector<uint32_t>* seqs = nullptr,
                      const link::HostLink::HandWindow* window = nullptr);
    // A plugin's line in the tab (Kind::Note): a notice, ours or heard, or
    // a chat.note. Returns its row.
    uint64_t addNote(const std::string& from, const std::string& to, const std::string& text,
                     const std::string& appName, bool ours, uint64_t nowMs, uint16_t app = 0,
                     uint32_t appTime = 0, std::vector<uint8_t> appData = {});
    // A plugin's line given new words (a card shown again under its id):
    // false when the row is gone or isn't a plugin's.
    bool setNote(uint64_t id, const std::string& text);

    // Takes back a message HostLink hasn't handed to the host yet (with the
    // rest of its burst). False once the host has it.
    bool cancel(uint64_t id);
    // Re-send: one of our messages goes again, once it has settled (Sent,
    // Not sent, Cancelled or Acknowledged). It goes as the same record, so
    // a station that heard it the first time doesn't list it twice, and an
    // addressed one is acknowledged again. False while it is still going.
    // One from the log goes again too, if it was sent under the callsign
    // set now.
    bool resend(uint64_t id, const std::string& mode, uint64_t nowMs);
    bool canResend(const Message& message) const;

    // Edits (docs/PROTOCOL.md, "Edits"): one of our lines fixed before
    // its seal. Still Queued, its text is swapped before it goes; on the
    // air, the same record (number and time) goes again with the new text,
    // marked edited, in a burst of its own; Not sent or Cancelled, fixed
    // and sent. It stays editable while it is a draft: the check the app
    // sets (Seals::draft) says so for a line that has been on the air.
    using DraftFn = std::function<bool(uint32_t seq, uint32_t time)>;
    void setDraftCheck(DraftFn fn) { draftCheck_ = std::move(fn); }
    enum class EditResult
    {
        Edited,
        Unchanged,      // the same text, or blank
        TooLong,        // it wouldn't fit the line's one frame
        Busy,           // with the host (Sending, Held): wait until it has gone
        Final,          // sealed (or a seal would have gone), from the log, or not ours
    };
    // The line can be fixed now (Edit... in its menu). One with the host
    // can't for now, though it may be once it has gone: editWaits().
    bool canEdit(const Message& message) const;
    bool editWaits(const Message& message) const;
    // typed as send() takes it ("@W1AW hello"); mode for the fix's burst.
    EditResult edit(uint64_t id, const std::string& typed, const std::string& mode, uint64_t nowMs);
    // What the entry line shows to fix it: "@W1AW hello" for one addressed.
    static std::string typedForm(const Message& message);

    // Reactions. A text line of another station's, with a number, takes
    // one: of ours and the rule, pings and files, none.
    bool canReact(const Message& message) const;
    // Our reaction to the line: it waits to ride with our next burst
    // (REACTION_RIDE_MS). A code not in the palette, or the one we gave
    // already, does nothing (false). Choosing the one on the air while
    // another waits takes the waiting one back.
    bool react(uint64_t id, uint8_t code, uint64_t nowMs);
    // Takes back our reaction still waiting to go; false once it has gone,
    // as what is on the air has been said.
    bool unreact(uint64_t id);
    // Ours waiting to go, not yet given to the host: all of them, and the
    // line's, which unreact() can take back.
    size_t reactionsWaiting() const { return reactionsDue_.size(); }
    bool reactionWaiting(uint64_t id) const { return reactionsDue_.count(id) != 0; }
    // A station's reaction to one of our lines, for the status bar.
    struct ReactionNote
    {
        std::string from;
        uint8_t code = 0;
        uint64_t message = 0;
    };
    std::vector<ReactionNote> takeReactionNotes();

    // Every HostLink event goes here: bursts settling, frames heard, the
    // group opening.
    // Returns the records heard in a frame (for the station list, and the
    // broadcast files to come), every one of them, ours to answer or not.
    std::vector<protocol::Record> onEvent(const link::HostLink::Event& event, uint64_t nowMs);
    // A record rebuilt from parity (Seals::takeRebuilt), taken as if heard.
    void onRebuilt(const protocol::Record& record, uint64_t nowMs);

    const std::deque<Message>& messages() const { return messages_; }
    const Message* find(uint64_t id) const;
    // Goes up with every change, so a view knows when to redraw.
    uint64_t version() const { return version_; }
    // Frames heard that weren't Ragtime's, or broke off.
    size_t foreignFrames() const { return foreign_; }

private:
    using ItemKey = std::tuple<std::string, uint32_t, uint32_t>;  // call, seq, time

    void onRecord(const protocol::Record& record, uint64_t nowMs);
    // A line heard again under the same name with its text fixed.
    void onEdit(const std::string& from, const protocol::Record& record, const protocol::Text& text);
    Message* findMine(uint64_t id);
    protocol::Record helloRecord(uint32_t time);
    bool helloDue(uint64_t nowMs) const;
    // Splits text into pieces that each fit a frame beside `room` other
    // bytes, between words where it can.
    std::vector<std::string> split(const std::string& text, const std::string& to, size_t firstRoom);
    void trim();
    // Rules heading a page of history go back to the pages.
    void keepUnder(std::vector<Message>& page);
    // Where a line heard goes: in its place among its sender's lines (one
    // repaired, or heard late, slots in above the sender's later ones), by
    // the record's time among the others' there; the end when it is the
    // sender's newest.
    std::deque<Message>::iterator placeFor(const Message& m);
    void flushAcks(const std::string& mode, uint64_t nowMs);
    // Hands frames to HostLink as one burst, with our reactions waiting
    // packed in after them. yields: it waits its turn as a file's does
    // (HostLink::YIELD_GAP_MS), for plugins' App records.
    uint64_t broadcast(std::vector<std::vector<uint8_t>> frames, const std::string& mode, uint64_t nowMs,
                       const std::string& label, const link::HostLink::HandWindow* window = nullptr,
                       bool yields = false);
    // Roll calls (docs/PROTOCOL.md, "Roll calls").
    void answerRollCall(const protocol::Record& record, const protocol::RollCall& roll,
                        const std::optional<link::HandRef>& ref, uint64_t nowMs);
    // A roll call heard, by record or by Hand call, as answered.
    struct HeardRoll
    {
        std::string from;           // net control: "#" and six hex digits from a call the host couldn't name
        uint32_t seq = 0;
        uint32_t time = 0;
        uint16_t round = 0;
        double delayS = ROLL_CALL_DELAY_S;
        int channels = 0;
        int tag = 0;
        bool wide = false;
    };
    void answerRoll(const HeardRoll& roll, const std::optional<link::HandRef>& ref, uint64_t nowMs);
    void callHeard(const link::HostLink::Event& event, uint64_t nowMs);
    // Our roll call by Hand call: false if the host wouldn't queue it.
    bool callRoll(const std::string& mode, uint32_t time, uint64_t nowMs);
    // Our roll call m, refused as a call, goes as a RollCall record.
    void rollByRecord(Message& m, uint64_t nowMs);
    link::CallForm callForm(uint64_t nowMs) const;
    void onHandEvent(const link::HostLink::Event& event, uint64_t nowMs);
    Message* activeRoll();
    // Our Hand for handTo_'s roll call is settled: its row says how.
    void handSettled(Message::Answer answer, const std::string& why = std::string());
    // A burst of ours settled or was taken back: its reactions are on the
    // air, or wait again.
    void reactionsSettled(uint64_t burst, bool sent, uint64_t nowMs);
    void onReaction(const std::string& from, const protocol::Reaction& reaction, uint64_t nowMs);
    Message* findMessage(uint64_t id);
    void onPing(const protocol::Record& record, const protocol::Ping& ping, uint64_t nowMs);
    void onPong(const protocol::Record& record, const protocol::Pong& pong, uint64_t nowMs);
    void heardSnr(const std::string& call, double dB, uint64_t nowMs);
    // A frame of plain text heard (issue #274): its lines, waiting a
    // moment for the host to say whose burst it was.
    void plainHeard(const std::vector<uint8_t>& frame, const std::string& mode, const std::optional<std::string>& from,
                    uint64_t nowMs);
    void heardCall(const std::string& call, uint64_t nowMs);
    void addPlain(const std::string& from, const std::string& text, const std::string& mode, uint64_t atMs);
    // The host heard a station on D2G in a format it can't read (BCAST
    // NEWER, Data2G issue #468): a note in the tab, at most once an hour
    // for each station (NEWER_NOTE_MS).
    void noteNewer(const std::string& call, int version, uint64_t nowMs);
    // The host's S/N for call's burst just heard, if it has said.
    std::optional<double> recentSnr(const std::string& call, uint64_t nowMs) const;
    struct PongDue
    {
        std::string to;
        uint16_t number = 0;
        std::string mode;           // the Ping's
        uint64_t untilMs = 0;       // goes without a figure then
        uint64_t row = 0;
    };
    void sendPong(const PongDue& due, std::optional<double> snr, uint64_t nowMs);
    void logState(const Message& m);
    // A file's bursts hold off while an addressed message waits for its
    // Ack, and a ping for its Pong.
    void holdForAck(const Message& m, uint64_t nowMs);
    void hold(uint64_t id, uint64_t untilMs, uint64_t nowMs);
    void ackHeard(uint64_t id, uint64_t nowMs);

    link::HostLink& link_;
    ItemsFn onItems_;
    SealRideFn sealRide_;
    SealRodeFn sealRode_;
    RidersFn takeRiders_;
    RidersWentFn ridersWent_;
    BroadcastLog* log_ = nullptr;
    history::Pages<Message> pages_;     // the log's rows older than the list's
    bool holdingHistory_ = false;
    Settings settings_;
    protocol::Numbering numbering_;
    std::deque<Message> messages_;
    std::map<uint64_t, protocol::Record> records_;  // ours, by message id, for resending
    std::set<ItemKey> seen_;
    std::set<uint64_t> ackBursts_;
    std::vector<protocol::Record> acksDue_;
    std::map<uint64_t, uint64_t> ackHolds_;         // message id: until when its Ack (or Pong) holds files off

    std::set<uint64_t> reactionsDue_;               // message ids whose myWaiting goes with our next burst
    uint64_t reactionsSinceMs_ = 0;                 // when the oldest of them was chosen
    uint64_t loneReactionsMs_ = 0;                  // when reactions last went alone
    std::map<uint64_t, std::vector<std::pair<uint64_t, uint8_t>>> reactionBursts_;  // burst: (message, code)
    std::map<uint64_t, uint8_t> reactionsOut_;      // message id: its code with the host
    std::deque<std::pair<std::pair<std::string, uint32_t>, protocol::Reacted>> early_;  // (line's call, seq): reaction
    std::vector<ReactionNote> reactionNotes_;

    uint16_t pingNumber_ = 0;
    std::vector<PongDue> pongsDue_;                 // waiting for the host's figure
    std::map<std::string, std::pair<uint16_t, uint32_t>> ponged_;  // station: the last Ping we answered (number, time)
    std::map<std::string, std::pair<double, uint64_t>> snrs_;   // station: its last burst's S/N, and when
    uint64_t nextId_ = 1;
    uint64_t version_ = 0;
    size_t foreign_ = 0;
    // The last call the host heard a group burst from, and when.
    std::string lastCall_;
    uint64_t lastCallMs_ = 0;
    struct PlainLine
    {
        std::string text;
        std::string mode;
        uint64_t atMs = 0;
    };
    std::vector<PlainLine> plainWaiting_;   // for the host to name the sender

    uint64_t qrlBurst_ = 0;         // our latest QRL's burst
    bool qrlOut_ = false;           // a QRL has gone (or is going) with no QRV since

    // Roll calls: ours (the row), those we checked in to, and the calls
    // heard, to put a Hand's hash back to a call.
    uint16_t rollRound_ = 0;
    // Each Ragtime heard on D2G: when last, and whether its Hello says its
    // host hears Hand calls (none heard: no).
    struct Peer
    {
        uint64_t lastMs = 0;
        bool hearsCalls = false;
    };
    std::map<std::string, Peer> peers_;
    std::set<std::pair<std::string, uint16_t>> answered_;   // (net control, round) we answered
    std::string handTo_;                            // net control our Hand waiting to go answers
    uint64_t handRow_ = 0;                          // the row of that station's roll call
    std::vector<Message::Hand> checkIns_;
    std::vector<std::string> handNotes_;
    std::set<std::string> calls_;                   // every call heard on the group
    std::map<std::string, uint64_t> newerNotedMs_;  // when each station's NEWER note last went in the tab
    std::set<uint64_t> armed_;                      // bursts whose window the host took
    CallFinder callFinder_;
    uint64_t dialHz_ = 0;                           // setDial's, 0 when not known
    std::string heardMode_;                         // the mode of the burst being read, while its records are
    std::function<bool()> pluginHandWaiting_;
    std::function<bool()> pluginWindowOpen_;

    DraftFn draftCheck_;
    uint64_t helloBurst_ = 0;       // the burst of messages our latest Hello rode in

    bool helloSent_ = false;        // since the group opened or the settings changed
    uint64_t helloMs_ = 0;
};

} // namespace broadcast
} // namespace ragtime

#endif
