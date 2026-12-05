// The desktop seat's wire (docs/ANDROID.md, "The desktop seat"): a phone
// seated on a desktop Ragtime over the LAN. The desktop keeps the engines,
// data2g-host and the radio; the phone shows its snapshot and sends its
// actions. TCP, one JSON object per line: the snapshot (whole, then only
// the members that changed) one way, actions the other, and byte requests
// and uploads in chunks for pictures, voice and files.
//
// Pairing: the desktop shows a six-digit code while its Phones dialog is
// open, and the phone proves it knows it with HMAC-SHA256 over both ends'
// nonces; each end then derives a token the phone keeps for next time, and
// neither the code nor the token ever crosses the wire. Nothing is
// encrypted (Part 97 spirit, and a home LAN): someone recording the
// pairing exchange could try the million codes against it, so pair on a
// network you trust.
//
// Socket-free, as every engine is: the owner moves bytes in and out
// (receive, output) and calls tick.
#ifndef RAGTIME_CLIENT_WIRE_H
#define RAGTIME_CLIENT_WIRE_H

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "ragtime/json/Json.h"
#include "ragtime/plugin/Rpc.h"

namespace ragtime::client
{
namespace wire
{
constexpr int VERSION = 1;
constexpr uint16_t DEFAULT_PORT = 8340;
// mDNS service type the desktop answers for.
constexpr const char* SERVICE = "_ragtime._tcp";
// Raw bytes per chunk of a byte request or an upload (64 KB as base64).
constexpr size_t CHUNK_BYTES = 48 * 1024;
// The most a phone may upload in one file: the 300 KB cap on any item over HF.
constexpr size_t MAX_UPLOAD_BYTES = 300 * 1024;
// The most the desktop hands back for one byte request.
constexpr size_t MAX_GET_BYTES = 1024 * 1024;
// Tries at the code before the desktop closes pairing (a new code then).
constexpr int PAIR_TRIES = 5;
// The snapshot goes at most this often.
constexpr uint64_t SNAPSHOT_GAP_MS = 250;
// A ping when the line has been quiet this long, and the end of it after DEAD_MS.
constexpr uint64_t PING_MS = 15000;
constexpr uint64_t DEAD_MS = 45000;
// A phone that hasn't paired or resumed this long after connecting is let go.
constexpr uint64_t HANDSHAKE_MS = 10000;
// Longest line each end takes: the phone takes whole snapshots.
constexpr size_t SERVER_MAX_LINE = 1024 * 1024;
constexpr size_t CLIENT_MAX_LINE = 8 * 1024 * 1024;

// HMAC-SHA256 (RFC 2104) of message under key, as lower-case hex.
std::string hmacHex(const std::string& key, const std::string& message);
// count random bytes as hex, from std::random_device.
std::string randomHex(size_t count);
// A six-digit pairing code, "042917".
std::string newCode();
// The path inside a file action's value: the value, or what follows its
// recipient and NUL for an offer. Empty for an action that sends no file.
std::string sentPath(const std::string& action, const std::string& value);
// Every "path" member's value anywhere in a snapshot.
void collectPaths(const json::Value& value, std::set<std::string>& out);
} // namespace wire

// What the desktop serves: MainFrame on the desktop, a client::Station in
// the tests.
class Desk
{
public:
    virtual ~Desk() = default;
    // The snapshot, one JSON object (client::snapshot).
    virtual std::string deskSnapshot(uint64_t now) = 0;
    // An action as Raggety names it (docs/ANDROID.md). False when it can't,
    // with error saying why when there is a reason; it may throw too.
    virtual bool deskAction(const std::string& name, const std::string& value, uint64_t now, std::string& error) = 0;
    // A live picture's bytes as they stand ("s:ID", "b:ID").
    virtual std::vector<uint8_t> deskLiveBytes(const std::string& key) = 0;
    // Where the phone's uploads are written. Files sent on a phone's say-so
    // come only from here.
    virtual std::string deskUploadFolder() = 0;
};

// One phone paired with this desktop.
struct Phone
{
    std::string id;      // 16 hex digits, the desktop's name for it
    std::string name;    // what the phone calls itself, "Pixel 8"
    std::string token;   // the shared key, 64 hex digits
    uint64_t lastSeenMs = 0;
};

// The desktop's side of pairing: the code while pairing is open, and the
// phones paired. Kept by the app (Prefs), one per desktop.
class Pairing
{
public:
    // Pairing open with this code, the tries counted afresh.
    void open(const std::string& code);
    void close();
    bool isOpen() const { return !code_.empty(); }
    const std::string& code() const { return code_; }
    int triesLeft() const { return isOpen() ? wire::PAIR_TRIES - tries_ : 0; }

    const std::vector<Phone>& phones() const { return phones_; }
    bool forget(const std::string& id);
    Phone* find(const std::string& id);
    void add(const Phone& phone);
    void seen(const std::string& id, uint64_t now);

    // A wrong code: counted, and pairing closed after PAIR_TRIES.
    void wrongCode();

    // The phones as text, one per line (id, token, last seen, name, by
    // tabs), and back. load ignores lines it can't read.
    std::string save() const;
    void load(const std::string& text);
    // Bumped whenever the phones change, for the app to save them.
    uint64_t changes() const { return changes_; }

private:
    std::string code_;
    int tries_ = 0;
    std::vector<Phone> phones_;
    uint64_t changes_ = 0;
};

// The desktop's end of one phone's connection.
class SeatHost
{
public:
    SeatHost(Desk& desk, Pairing& pairing, const std::string& program, const std::string& call, uint64_t now);

    void receive(const char* bytes, size_t length, uint64_t now);
    void receive(const std::string& bytes, uint64_t now) { receive(bytes.data(), bytes.size(), now); }
    // What to write to the socket.
    std::string output();
    // The snapshot when it has changed, and the pings.
    void tick(uint64_t now);
    // The connection should go (refused, a bad line, or silence); output
    // still holds the last words.
    bool finished() const { return finished_; }
    bool welcomed() const { return welcomed_; }
    const std::string& phoneId() const { return phoneId_; }
    const std::string& phoneName() const { return phoneName_; }

private:
    void line(const std::string& text, uint64_t now);
    void hello(const json::Value& message, uint64_t now);
    void send(const json::Value& message);
    // reason, for the phone to act on: not-paired, wrong-code,
    // pairing-closed or protocol (docs/ANDROID.md).
    void refuse(const std::string& why, const char* reason);
    void act(const json::Value& message, uint64_t now);
    void get(const json::Value& message);
    void put(const json::Value& message);
    void snapshot(uint64_t now, bool whole);

    Desk& desk_;
    Pairing& pairing_;
    plugin::LineBuffer in_{wire::SERVER_MAX_LINE};
    std::string out_;
    std::string nonce_;
    std::string key_;
    bool welcomed_ = false;
    bool finished_ = false;
    std::string phoneId_, phoneName_;
    uint64_t now_ = 0, startMs_ = 0, heardMs_ = 0, sentMs_ = 0, lastSnapshotMs_ = 0;
    uint64_t rev_ = 0;
    // The last snapshot sent, whole and member by member as JSON text.
    std::string sentText_;
    std::map<std::string, std::string> sent_;
    // Paths the phone may ask for: those its snapshots have named.
    std::set<std::string> paths_;
    struct Upload
    {
        std::string name;
        std::vector<uint8_t> bytes;
    };
    std::map<uint64_t, Upload> uploads_;
};

// The phone's end, in C++: for the tests and the bench's probe. Raggety's
// RemoteSeat.kt speaks the same lines.
class SeatClient
{
public:
    enum class State
    {
        Hello,   // waiting for the desktop's hello
        Proving, // pair or resume sent
        Ready,   // welcomed: snapshots and actions
        Refused, // see why()
    };
    // name: what the phone calls itself. code: the pairing code, or empty to
    // resume as id with token.
    SeatClient(const std::string& name, const std::string& code, const std::string& id, const std::string& token);

    void receive(const std::string& bytes, uint64_t now);
    std::string output();
    void tick(uint64_t now);

    State state() const { return state_; }
    const std::string& why() const { return why_; }
    // Why in a word, from the desktop's refusal (or "version", "protocol").
    const std::string& reason() const { return reason_; }
    const std::string& id() const { return id_; }
    const std::string& token() const { return token_; }
    const std::string& deskCall() const { return deskCall_; }
    const std::string& deskProgram() const { return deskProgram_; }
    bool dead(uint64_t now) const { return heardMs_ != 0 && now > heardMs_ + wire::DEAD_MS; }

    uint64_t rev() const { return rev_; }
    // The snapshot as it stands, merged from whole and partial ones.
    std::string snapshot() const;

    struct Done
    {
        bool ok = false;
        std::string error;
        std::string path;                // an upload's path on the desktop
        std::vector<uint8_t> bytes;      // a byte request's bytes
    };
    // Each returns the request's id; its answer comes from take(id).
    uint64_t act(const std::string& name, const std::string& value);
    uint64_t get(const std::string& key);
    uint64_t put(const std::string& name, const std::vector<uint8_t>& bytes);
    std::optional<Done> take(uint64_t id);

private:
    void line(const std::string& text, uint64_t now);
    void send(const json::Value& message);

    std::string name_, code_, id_, token_;
    State state_ = State::Hello;
    void refused(const std::string& why, const std::string& reason);

    std::string why_, reason_, deskCall_, deskProgram_;
    std::string serverNonce_, clientNonce_;
    plugin::LineBuffer in_{wire::CLIENT_MAX_LINE};
    std::string out_;
    uint64_t now_ = 0, heardMs_ = 0, sentMs_ = 0;
    uint64_t rev_ = 0;
    // A resync asked for and the whole snapshot not yet come: ask only once.
    bool resyncing_ = false;
    json::Value snapshot_ = json::Value::object();
    uint64_t nextId_ = 1;
    std::map<uint64_t, Done> done_;
    std::map<uint64_t, std::vector<uint8_t>> getting_;
};
} // namespace ragtime::client
#endif
