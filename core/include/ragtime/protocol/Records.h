// Ragtime's records, protocol v0 (docs/PROTOCOL.md): what each one holds,
// and how records go into a broadcast frame or a session's byte stream.
//
// Every record starts with its type and length, then the sender's
// callsign, a sequence number and the time, so a listener who fades in
// mid-stream knows who it is. No sockets here, and no clock: the time is
// whatever the caller puts in the header.
#ifndef RAGTIME_PROTOCOL_RECORDS_H
#define RAGTIME_PROTOCOL_RECORDS_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "ragtime/protocol/Fields.h"

namespace ragtime
{
namespace protocol
{

constexpr int VERSION = 0;

// A frame, and a session's byte stream, open with this byte: 0xA in the
// top nibble for Ragtime, the protocol version in the bottom one. It also
// means no frame is ever all zeros.
constexpr uint8_t FRAME_BYTE = 0xA0 | VERSION;

// The longest frame Ragtime puts on the D2G group (v0). Glissando's frames
// were this size on the air; larger ones wait on a check with Data2G.
constexpr size_t MAX_BROADCAST_FRAME = 255;

enum class RecordType : uint8_t
{
    Hello = 0x01,
    Status = 0x02,
    RollCall = 0x03,
    Text = 0x10,
    Ack = 0x11,
    Ping = 0x12,
    Pong = 0x13,
    Reaction = 0x14,
    FileOffer = 0x20,
    FileAnswer = 0x21,
    FileData = 0x22,
    FileSaved = 0x23,
    FileCancel = 0x24,
    FileAnnounce = 0x30,
    FilePiece = 0x31,
    Seal = 0x40,
    // 0x41 was 0.1's RepairRequest, with lists of pieces; it is skipped
    // now as a type unknown, so a 0.1 station still chats with us.
    RepairRefused = 0x42,
    RepairRequest = 0x43,
    ItemParity = 0x44,
    // 0x45 was Ragtime 0.4's SealRound, beside a Seal; the Seal carries its
    // round itself now, and 0x45 is skipped as a type unknown.
    App = 0x50,
};

// Which header sequence number a record carries (docs/PROTOCOL.md,
// "Sequence numbers"): items take the next number, a record that carries
// part of an item has its item's, and the rest the newest item's.
bool isItem(RecordType type);
bool isPartOfItem(RecordType type);

struct Header
{
    std::string callsign;
    uint32_t seq = 0;       // 24 bits
    uint32_t time = 0;      // Unix seconds, UTC
};

// The records each end takes, in a Hello.
enum Takes : uint8_t
{
    TAKES_TEXT = 0x01,              // Text and Ack
    TAKES_STATUS = 0x02,
    TAKES_SESSION_FILES = 0x04,     // FileOffer .. FileCancel
    TAKES_BROADCAST_FILES = 0x08,   // FileAnnounce, FilePiece
    TAKES_SEALS = 0x10,             // Seal, RepairRequest, RepairRefused, ItemParity
    TAKES_PINGS = 0x20,             // Ping and Pong (Ragtime 0.2.0 on)
    TAKES_REACTIONS = 0x40,         // Reaction (Ragtime 0.2.0 on)
    TAKES_ALL_V0 = 0x7F,
};

struct Hello
{
    uint8_t version = VERSION;
    bool acceptsSessions = false;
    bool automatic = false;         // nobody at the controls (Stage 2 gives it its rules)
    uint8_t takes = TAKES_ALL_V0;
    std::string locator;            // 4 or 6 characters, or empty
    std::string software;           // "Ragtime 0.1.0", or empty
    // The plugins running here, by app number (docs/PROTOCOL.md, "Apps"),
    // at most MAX_HELLO_APPS; sent only when there is one.
    std::vector<uint16_t> apps;
};

constexpr size_t MAX_HELLO_APPS = 16;

// A check-in that calls the roll (docs/PROTOCOL.md, "Roll calls"): it
// rides beside its sender's Hello, and every Ragtime that hears it
// checks in back by Hand (protocol/Hands.h) in the window after it.
struct RollCall
{
    uint16_t round = 0;             // the sender's own number for it, never 0
    uint8_t delayTenths = 30;       // the Hands go this long after the burst ends, in 0.1 s
    uint8_t channels = 40;          // the window's channels, the first so many (8, 20 or 40)
    std::vector<uint16_t> in;       // rollCallHash of each station already in: they stay quiet
};

// The most stations a roll call lists as in.
constexpr size_t MAX_ROLL_CALL_IN = 64;

struct Status
{
    enum class State : uint8_t
    {
        Qrv = 0,    // available
        Qrl = 1,    // in a session (with partner, when named)
        Qrt = 2,    // closing down
        Qsy = 3,    // moving to another frequency (qsyHz)
    };
    // The 500 Hz switch at the new frequency, on a QSY.
    enum class Width : uint8_t
    {
        Unknown = 0,
        Narrow = 1,     // 500 Hz
        Wide = 2,
    };
    State state = State::Qrv;
    std::string partner;    // QRL only
    uint32_t qsyHz = 0;     // QSY only: the new dial frequency, USB, in Hz
    Width qsyWidth = Width::Unknown;
};

// How a Text's characters are coded: the low nibble of its flags.
constexpr uint8_t CODING_TABLE_0 = 0;   // HamText, text table 0
constexpr uint8_t CODING_RAW = 15;      // the UTF-8 bytes as they are

struct Text
{
    std::string text;           // the exact UTF-8 bytes typed
    std::string to;             // addressed to one station, or empty
    bool ackWanted = false;     // only with to: the station answers with an Ack
    // A correction: the same item (seq and time) sent again with its text
    // fixed before its seal went (docs/PROTOCOL.md, "Edits").
    bool edited = false;
    // Decoded: how it was coded. Encoded: left alone, the shorter of
    // table 0 and raw is chosen.
    uint8_t coding = CODING_TABLE_0;
};

struct Ack
{
    std::string to;             // who sent the Text
    uint32_t item = 0;          // its sequence number
};

// A station asking another how well it hears us: the station answers with
// a Pong, by itself, in the mode named (docs/PROTOCOL.md, "Pings").
struct Ping
{
    std::string to;
    uint16_t number = 0;        // the sender's own count, so a Pong names its Ping
    std::string mode;           // the Data2G mode it went in; empty for the group's
};

// The answer to a Ping: the S/N the Ping was heard at.
struct Pong
{
    std::string to;             // who sent the Ping
    uint16_t number = 0;        // the Ping's
    std::optional<double> snr;  // as repairSnrCode codes it, in a byte of its own; none without a figure
};

// A station's reaction to a line: an emoji or a ham word from the
// published palette (protocol/Reactions.h), never free text, so it stays
// one byte (docs/PROTOCOL.md, "Reactions").
struct Reaction
{
    std::string to;             // who sent the line
    uint32_t item = 0;          // its sequence number
    uint8_t code = 0;           // its palette entry; 0 is never sent
};

constexpr size_t MAX_FILE_NAME = 200;

// What a file is: FileOffer's and FileAnnounce's optional last byte
// (docs/PROTOCOL.md, "Pictures"). A receiver that doesn't know a kind
// takes the file as a plain one.
constexpr uint8_t FILE_PLAIN = 0;
// An inline picture: a JPEG 2000 codestream, shown among the messages as
// it comes, any first part of it a softer whole.
constexpr uint8_t FILE_PICTURE = 1;
// An inline picture coded with Cool-chic (docs/PICTURE_CODEC.md): shown
// the same way once its network's weights have come, its latent grids
// coarsest first. Ragtime 0.2 takes it as a plain file.
constexpr uint8_t FILE_COOLCHIC = 2;
// A voice message: a .sot file, sotto's frames behind a small header
// (ragtime/voice/Voice.h, docs/PROTOCOL.md "Voice"). Ragtime 0.2 takes it
// as a plain file.
constexpr uint8_t FILE_VOICE = 3;
inline bool isVoiceKind(uint8_t kind)
{
    return kind == FILE_VOICE;
}
// Either kind of inline picture.
inline bool isPictureKind(uint8_t kind)
{
    return kind == FILE_PICTURE || kind == FILE_COOLCHIC;
}
// The kind an inline picture's bytes go as: a JPEG 2000 codestream (SOC,
// then SIZ) is FILE_PICTURE, anything else FILE_COOLCHIC.
uint8_t pictureKindOf(const uint8_t* bytes, size_t length);

struct FileOffer
{
    uint32_t size = 0;
    Digest digest{};            // of the whole file
    std::string name;           // UTF-8, at most MAX_FILE_NAME bytes
    uint8_t kind = FILE_PLAIN;  // sent only when not FILE_PLAIN
};

struct FileAnswer
{
    uint32_t offer = 0;         // the offer's sequence number
    bool accept = false;
    uint32_t from = 0;          // accepted: the bytes already held, so only the rest comes
};

// The header's seq is the offer's.
struct FileData
{
    uint32_t offset = 0;
    std::vector<uint8_t> bytes;
};

struct FileSaved
{
    uint32_t offer = 0;
};

enum class CancelReason : uint8_t
{
    SenderStopped = 0x01,       // the sending operator cancelled it
    SenderFailed = 0x02,        // the file could not be read
    SenderExpired = 0x03,       // the offer went unanswered
    ReceiverStopped = 0x81,     // the receiving operator cancelled it
    ReceiverFailed = 0x82,      // the file could not be written, or did not check
    ReceiverExpired = 0x83,
    // The receiver has enough of a picture: it keeps what came, softer,
    // and the rest needn't go. An older sender takes it as 0x81.
    ReceiverHasEnough = 0x84,
};
constexpr uint8_t CANCEL_FROM_RECEIVER = 0x80;

struct FileCancel
{
    uint32_t offer = 0;
    uint8_t reason = 0;         // a CancelReason
};

struct FileAnnounce
{
    uint32_t size = 0;
    uint16_t pieceBytes = 0;
    Digest digest{};
    std::string name;
    uint8_t kind = FILE_PLAIN;  // sent only when not FILE_PLAIN
};

// The header's seq is the announce's. An index at or past the file's
// piece count names a parity piece (docs/PROTOCOL.md, "Parity"): the
// pieces are the data symbols, named by their indexes, and this is the
// parity symbol named by its own, files::parity::symbolLength(piece size)
// bytes long.
struct FilePiece
{
    uint16_t index = 0;
    std::vector<uint8_t> bytes;
};

struct Record;

// A seal (docs/PROTOCOL.md, "Seals and repair"): the table of contents of
// what a station sent since its last seal. Each item is named by a tag,
// the first SEAL_TAG_BYTES of its record digest (the whole digest in a
// wide copy), and the root proves the whole list once every item is held.
constexpr size_t SEAL_TAG_BYTES = 4;
constexpr size_t SEAL_ROOT_BYTES = 16;
constexpr size_t SEAL_SIGNATURE_BYTES = 64;
using Hash = std::array<uint8_t, 32>;
using SealRoot = std::array<uint8_t, SEAL_ROOT_BYTES>;

// The Hand window a seal opens for repair requests (docs/PROTOCOL.md,
// "Repairs by Hand"): delay after the burst, over the first so many
// channels. The seal's number is the round.
struct SealHands
{
    uint8_t delayTenths = 30;
    uint8_t channels = 40;
};

// The sealed App records of one app among a seal's items: their places
// (counted from 0 at the first item) and the sub-root over them, so a
// station that doesn't run the app checks the root without them.
struct SealApp
{
    uint16_t app = 0;
    std::vector<uint8_t> places;
    SealRoot subRoot{};
};

// What a signed seal will vouch for (docs/PROTOCOL.md, "Seal", vouches):
// the calls its station made and the Hands it sent since its last seal.
// Laid out now, filled once seals are signed (Stage 2).
struct VouchCall
{
    uint8_t kind = 0;               // 0 roll call, 2 plugin round
    uint16_t round = 0;
    uint8_t tag = 0;
};
struct VouchAnswer
{
    uint8_t kind = 0;               // 0 to 15
    uint32_t caller = 0;            // packed into 28 bits, as a Hand packs a call
    uint16_t round = 0;
    uint8_t channel = 0;
};
struct SealVouches
{
    std::vector<VouchCall> calls;
    std::vector<VouchAnswer> answers;
};

// The signature slot (docs/PROTOCOL.md, "Seal", signature): a key id and
// an Ed25519 signature, always last. Laid out now, filled once keys exist
// (Stage 2).
struct SealSignature
{
    uint16_t keyId = 0;
    std::array<uint8_t, SEAL_SIGNATURE_BYTES> bytes{};
};

struct Seal
{
    uint16_t number = 0;            // 1 to 65535, then 1 again
    bool start = false;             // the first since its station started
    bool again = false;             // a copy sent again: it opens no window
    bool wide = false;              // whole digests in items, not tags
    uint32_t firstItem = 0;
    SealRoot root{};
    // firstItem, firstItem + 1, ...: each item's record digest, of which
    // only the first SEAL_TAG_BYTES go on the air unless wide (decoded,
    // the rest are zeros); all zeros for an item that never went.
    std::vector<Digest> items;
    std::optional<SealHands> round;
    std::vector<SealApp> apps;      // rising app numbers
    std::optional<SealVouches> vouches;
    std::vector<uint8_t> later;     // parts of a later version, kept as they came
    std::optional<SealSignature> signature;
};

// An item's tag in a seal: its digest's first bytes, the rest zeros.
Digest sealTag(const Digest& digest);
// The seal names nothing at index (an item that never went).
bool listedNone(const Seal& seal, size_t index);
// The digest held matches what the seal lists at index: its tag, or its
// whole digest in a wide copy. Never for a place that names nothing.
bool listedAs(const Seal& seal, size_t index, const Digest& held);
// The app number of the sealed App record at index, if it is one.
std::optional<uint16_t> sealedAppAt(const Seal& seal, size_t index);

// The whole SHA-256 of a record's canonical form, whose first DIGEST_BYTES
// are its record digest.
Hash recordHash(const Record& record);
// A seal's root over its items' hashes (none for an item that never went,
// and for every app's place: those count through the apps' sub-roots).
SealRoot sealRoot(const std::vector<std::optional<Hash>>& items, const std::vector<SealApp>& apps);
// An app's sub-root over its items' hashes, in place order.
SealRoot sealSubRoot(uint16_t app, const std::vector<Hash>& items);
// A seal's own name: the record digest of it in tag form, not again, with
// no key id or signature, so a wide copy, a copy sent again and a signed
// seal are all named alike.
Digest sealDigest(const Record& record);

struct RepairRequest
{
    std::string to;             // whose seal
    uint16_t seal = 0;
    Digest sealDigest{};        // zeros when asking for a seal not heard
    bool wantSeal = false;      // send the seal itself again
    bool wantWide = false;      // send it wide: its root didn't check
    // The S/N the asker measured on the seal's sender, the lowest of its
    // recent bursts, so repairs go in a gear the asker can copy; none when
    // it has no figure. It rides in the flags byte's bits 1 to 7
    // (repairSnrCode).
    std::optional<double> snr;
    std::vector<bool> missingItems;     // one per item in the seal
    // How many repair symbols for those items the asker wants: as many as
    // it lacks, and more for what it expects to lose (files::parity::wantFor),
    // up to REPAIR_ITEMS_WANT_MAX: its byte's top bit is wantWide.
    uint8_t itemsWant = 0;
    // For each file in the seal it lacks pieces of: the file's sequence
    // number, and how many parity pieces it wants.
    std::vector<std::pair<uint32_t, uint16_t>> files;
};

// A RepairRequest's S/N as its 7-bit code: 0 for none, else 1 to 127 for
// REPAIR_SNR_LOWEST_DB to REPAIR_SNR_LOWEST_DB + 63 dB in half-dB steps,
// rounded to the nearest and held at both ends.
constexpr uint8_t REPAIR_ITEMS_WANT_MAX = 127;
constexpr double REPAIR_SNR_LOWEST_DB = -24.0;
constexpr double REPAIR_SNR_STEP_DB = 0.5;
uint8_t repairSnrCode(std::optional<double> dB);
std::optional<double> repairSnr(uint8_t code);

// Why a seal's sender won't repair what was asked for.
enum class RefusalReason : uint8_t
{
    StoppedSharing = 0,     // the operator closed its repairs
    Cancelled = 1,          // the operator cancelled the file
    NotHeld = 2,            // the sender no longer holds it (expired, or lost in a restart)
    Closed = 3,             // the seal is out of its sensitivity window
};

// The seal's sender saying no, once for every station that asked: the
// reason holds for these files under the seal, or for everything under it
// (files empty).
struct RepairRefused
{
    uint16_t seal = 0;
    uint8_t reason = 0;         // a RefusalReason; another is a refusal all the same
    std::vector<uint32_t> files;
};

// Parity over items a seal lists (docs/PROTOCOL.md, "Parity"): the
// items it covers, each as its encoded record padded with zeros to the
// length of bytes, are the data symbols, named by their places in the
// seal; this is the parity symbol named ITEM_PARITY_BASE + index. A
// listener holding all but k of the items covered rebuilds them from any
// k of these over the same items.
constexpr uint16_t ITEM_PARITY_BASE = 256;

struct ItemParity
{
    uint16_t seal = 0;
    std::vector<bool> items;    // the items it covers, one per item in the seal
    uint16_t index = 0;
    std::vector<uint8_t> bytes;
};

// A plugin's traffic (docs/PROTOCOL.md, "Apps", and docs/PLUGINS.md):
// bytes Ragtime never reads, routed by app number to the plugin. Not an
// item, unless sent sealed: then it is numbered as an item, listed in a
// seal and repaired, as a sealed Text is (on D2G only).
constexpr size_t MAX_APP_NOTICE = 48;
constexpr uint16_t APP_NONE = 0;
constexpr uint16_t APP_RESERVED = 0xFFFF;

// An App record's Hand window (docs/PROTOCOL.md, "Plugins' Hands"): its
// sender listens for Hands delay after the burst, over the first so many
// channels, and the plugins that heard it may answer in them.
struct AppHands
{
    uint16_t round = 0;             // the sender's own number for it, never 0
    uint8_t delayTenths = 50;       // the Hands go this long after the burst ends, in 0.1 s
    uint8_t channels = 40;          // the window's channels, the first so many (8, 20 or 40)
};

struct App
{
    uint16_t app = APP_NONE;    // never APP_NONE or APP_RESERVED
    std::string to;             // the station it is for, or empty
    std::string notice;         // words shown to people, at most MAX_APP_NOTICE bytes, or empty
    bool start = false;         // a receiver with the plugin, not running, starts it
    bool sealed = false;        // an item: numbered, sealed and repaired
    std::optional<AppHands> hands;  // a Hand window after its burst (never sealed)
    std::vector<uint8_t> data;  // the plugin's bytes, any length
};

// A type this version doesn't know: kept as it came, so it can be passed
// on or shown.
struct Unknown
{
    uint8_t type = 0;
    std::vector<uint8_t> body;
};

using Body = std::variant<Unknown, Hello, Status, Text, Ack, FileOffer, FileAnswer, FileData, FileSaved,
                          FileCancel, FileAnnounce, FilePiece, Seal, RepairRequest, RepairRefused, ItemParity,
                          Ping, Pong, Reaction, RollCall, App>;

struct Record
{
    Header header;
    Body body;

    uint8_t type() const;
    template <typename T>
    const T* as() const { return std::get_if<T>(&body); }
    template <typename T>
    T* as() { return std::get_if<T>(&body); }
};

// The record is an item: a Text, FileOffer or FileAnnounce, or an App
// record sent sealed.
bool isItem(const Record& record);

//-------------------------------------------------------------------------
// Encoding
//-------------------------------------------------------------------------

// Appends the record. False, with nothing appended, if a field can't be
// coded: a callsign that isn't one, a name too long, a record over
// MAX_RECORD_LENGTH.
bool encodeRecord(const Record& record, std::vector<uint8_t>& out);
std::vector<uint8_t> encodeRecord(const Record& record);

// FRAME_BYTE and the records; empty if one can't be coded.
std::vector<uint8_t> encodeFrame(const std::vector<Record>& records);

// The record's digest (docs/PROTOCOL.md, "Digests"): SHA-256 of its
// canonical form, first 12 bytes. A Text's canonical form has its UTF-8,
// never the coded bits, so a new text table never changes a digest.
Digest recordDigest(const Record& record);

//-------------------------------------------------------------------------
// Decoding
//-------------------------------------------------------------------------

enum class DecodeResult
{
    Ok,
    Short,          // the record is not all here yet (a stream still arriving)
    Malformed,      // its length is right, its body isn't: skipped
    Invalid,        // type 0 or a bad length: nothing after it can be trusted
};

// Decodes the record at [at, end), moving at past it unless Short or
// Invalid. A type this version doesn't know is Ok, as Unknown.
DecodeResult decodeRecord(const uint8_t*& at, const uint8_t* end, Record& out);

// A broadcast frame's records. False if it doesn't open with FRAME_BYTE
// or breaks off; the records before the break are still given.
bool decodeFrame(const uint8_t* bytes, size_t length, std::vector<Record>& out);
inline bool decodeFrame(const std::vector<uint8_t>& frame, std::vector<Record>& out)
{
    return decodeFrame(frame.data(), frame.size(), out);
}

} // namespace protocol
} // namespace ragtime

#endif
