#include "ragtime/protocol/Records.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <type_traits>

#include "ragtime/files/Sha256.h"
#include "ragtime/text/HamText.h"

namespace ragtime
{
namespace protocol
{

namespace
{

constexpr uint8_t HELLO_ACCEPTS_SESSIONS = 0x01;
constexpr uint8_t HELLO_AUTOMATIC = 0x02;

constexpr uint8_t TEXT_CODING_MASK = 0x0F;
constexpr uint8_t TEXT_ADDRESSED = 0x10;
constexpr uint8_t TEXT_ACK_WANTED = 0x20;
constexpr uint8_t TEXT_EDITED = 0x40;

constexpr uint8_t SEAL_ROUND = 0x01;
constexpr uint8_t SEAL_SIGNED = 0x02;
constexpr uint8_t SEAL_WIDE = 0x04;
constexpr uint8_t SEAL_APPS = 0x08;
constexpr uint8_t SEAL_VOUCHES = 0x10;
constexpr uint8_t SEAL_START = 0x20;
constexpr uint8_t SEAL_AGAIN = 0x40;
constexpr uint8_t SEAL_LATER = 0x80;
constexpr uint32_t VOUCH_CALLER_MASK = 0x0FFFFFFF;
constexpr int VOUCH_KIND_SHIFT = 28;

constexpr uint8_t REPAIR_WANT_SEAL = 0x01;
constexpr uint8_t REPAIR_WANT_WIDE = 0x80;
constexpr int REPAIR_SNR_SHIFT = 1;
constexpr uint8_t REPAIR_SNR_CODES = 127;

constexpr uint8_t APP_TO = 0x01;
constexpr uint8_t APP_NOTICE = 0x02;
constexpr uint8_t APP_START = 0x04;
constexpr uint8_t APP_SEALED = 0x08;
constexpr uint8_t APP_HANDS = 0x10;

constexpr uint32_t MAX_SEQ = 0xFFFFFF;

bool putShortString(std::vector<uint8_t>& out, const std::string& text, size_t limit)
{
    if (text.size() > limit || text.size() > 255) return false;
    out.push_back((uint8_t)text.size());
    out.insert(out.end(), text.begin(), text.end());
    return true;
}

void putDigest(std::vector<uint8_t>& out, const Digest& digest)
{
    out.insert(out.end(), digest.begin(), digest.end());
}

// A seal's apps as PROTOCOL.md has them: rising app numbers, each with at
// least one place, its places rising, below the count, in no other app.
bool validApps(const Seal& seal)
{
    std::vector<bool> taken(seal.items.size(), false);
    for (size_t i = 0; i < seal.apps.size(); i++)
    {
        const SealApp& a = seal.apps[i];
        if ((i > 0 && a.app <= seal.apps[i - 1].app) || a.places.empty() || a.places.size() > 255) return false;
        for (size_t j = 0; j < a.places.size(); j++)
        {
            uint8_t place = a.places[j];
            if (place >= seal.items.size() || taken[place] || (j > 0 && place <= a.places[j - 1])) return false;
            taken[place] = true;
        }
    }
    return true;
}

// The body's bytes. canonical: a Text's UTF-8 as it is, whatever coding
// would be chosen on the air (recordDigest).
bool encodeBody(const Body& body, std::vector<uint8_t>& out, bool canonical)
{
    return std::visit(
        [&](const auto& b) -> bool {
            using T = std::decay_t<decltype(b)>;
            if constexpr (std::is_same_v<T, Unknown>)
            {
                out.insert(out.end(), b.body.begin(), b.body.end());
                return true;
            }
            else if constexpr (std::is_same_v<T, Hello>)
            {
                out.push_back(b.version);
                out.push_back((uint8_t)((b.acceptsSessions ? HELLO_ACCEPTS_SESSIONS : 0) |
                                        (b.automatic ? HELLO_AUTOMATIC : 0)));
                out.push_back(b.takes);
                putNumber(out, packLocator(b.locator), 4);
                if (b.apps.size() > MAX_HELLO_APPS) return false;
                if ((!b.software.empty() || !b.apps.empty()) && !putShortString(out, b.software, 64)) return false;
                if (!b.apps.empty())
                {
                    out.push_back((uint8_t)b.apps.size());
                    for (uint16_t app : b.apps) putNumber(out, app, 2);
                }
                return true;
            }
            else if constexpr (std::is_same_v<T, RollCall>)
            {
                if (b.round == 0 || b.delayTenths == 0 || b.channels == 0 || b.in.size() > MAX_ROLL_CALL_IN)
                    return false;
                putNumber(out, b.round, 2);
                out.push_back(b.delayTenths);
                out.push_back(b.channels);
                out.push_back((uint8_t)b.in.size());
                for (uint16_t hash : b.in) putNumber(out, hash, 2);
                return true;
            }
            else if constexpr (std::is_same_v<T, Status>)
            {
                out.push_back((uint8_t)b.state);
                if (b.state == Status::State::Qsy)
                {
                    if (b.qsyHz == 0) return false;
                    putNumber(out, b.qsyHz, 4);
                    out.push_back((uint8_t)b.qsyWidth);
                    return true;
                }
                if (!b.partner.empty() && !putCallsign(out, b.partner)) return false;
                return true;
            }
            else if constexpr (std::is_same_v<T, Text>)
            {
                std::vector<uint8_t> coded;
                uint8_t coding = CODING_RAW;
                if (!canonical)
                {
                    coded = text::HamText::encode(b.text);
                    if (coded.size() <= b.text.size()) coding = CODING_TABLE_0;
                }
                bool addressed = !b.to.empty();
                out.push_back((uint8_t)(coding | (addressed ? TEXT_ADDRESSED : 0) |
                                        (addressed && b.ackWanted ? TEXT_ACK_WANTED : 0) |
                                        (b.edited ? TEXT_EDITED : 0)));
                if (addressed && !putCallsign(out, b.to)) return false;
                if (coding == CODING_RAW) out.insert(out.end(), b.text.begin(), b.text.end());
                else out.insert(out.end(), coded.begin(), coded.end());
                return true;
            }
            else if constexpr (std::is_same_v<T, Ack>)
            {
                if (!putCallsign(out, b.to) || b.item > MAX_SEQ) return false;
                putNumber(out, b.item, 3);
                return true;
            }
            else if constexpr (std::is_same_v<T, Ping>)
            {
                if (!putCallsign(out, b.to)) return false;
                putNumber(out, b.number, 2);
                return putShortString(out, b.mode, 255);
            }
            else if constexpr (std::is_same_v<T, Pong>)
            {
                if (!putCallsign(out, b.to)) return false;
                putNumber(out, b.number, 2);
                out.push_back(repairSnrCode(b.snr));
                return true;
            }
            else if constexpr (std::is_same_v<T, Reaction>)
            {
                if (!putCallsign(out, b.to) || b.item > MAX_SEQ || b.code == 0) return false;
                putNumber(out, b.item, 3);
                out.push_back(b.code);
                return true;
            }
            else if constexpr (std::is_same_v<T, FileOffer>)
            {
                putNumber(out, b.size, 4);
                putDigest(out, b.digest);
                if (!putShortString(out, b.name, MAX_FILE_NAME)) return false;
                if (b.kind != FILE_PLAIN) out.push_back(b.kind);
                return true;
            }
            else if constexpr (std::is_same_v<T, FileAnswer>)
            {
                if (b.offer > MAX_SEQ) return false;
                putNumber(out, b.offer, 3);
                out.push_back(b.accept ? 0 : 1);
                if (b.accept) putNumber(out, b.from, 4);
                return true;
            }
            else if constexpr (std::is_same_v<T, FileData>)
            {
                putNumber(out, b.offset, 4);
                out.insert(out.end(), b.bytes.begin(), b.bytes.end());
                return true;
            }
            else if constexpr (std::is_same_v<T, FileSaved>)
            {
                if (b.offer > MAX_SEQ) return false;
                putNumber(out, b.offer, 3);
                return true;
            }
            else if constexpr (std::is_same_v<T, FileCancel>)
            {
                if (b.offer > MAX_SEQ) return false;
                putNumber(out, b.offer, 3);
                out.push_back(b.reason);
                return true;
            }
            else if constexpr (std::is_same_v<T, FileAnnounce>)
            {
                putNumber(out, b.size, 4);
                putNumber(out, b.pieceBytes, 2);
                putDigest(out, b.digest);
                if (!putShortString(out, b.name, MAX_FILE_NAME)) return false;
                if (b.kind != FILE_PLAIN) out.push_back(b.kind);
                return true;
            }
            else if constexpr (std::is_same_v<T, FilePiece>)
            {
                putNumber(out, b.index, 2);
                out.insert(out.end(), b.bytes.begin(), b.bytes.end());
                return true;
            }
            else if constexpr (std::is_same_v<T, Seal>)
            {
                if (b.number == 0 || b.firstItem > MAX_SEQ || b.items.size() > 255 || !validApps(b)) return false;
                uint8_t flags = (uint8_t)((b.round ? SEAL_ROUND : 0) | (b.signature ? SEAL_SIGNED : 0) |
                                          (b.wide ? SEAL_WIDE : 0) | (!b.apps.empty() ? SEAL_APPS : 0) |
                                          (b.vouches ? SEAL_VOUCHES : 0) | (b.start ? SEAL_START : 0) |
                                          (b.again ? SEAL_AGAIN : 0) | (!b.later.empty() ? SEAL_LATER : 0));
                putNumber(out, b.number, 2);
                out.push_back(flags);
                putNumber(out, b.firstItem, 3);
                out.push_back((uint8_t)b.items.size());
                out.insert(out.end(), b.root.begin(), b.root.end());
                const size_t entry = b.wide ? DIGEST_BYTES : SEAL_TAG_BYTES;
                for (const Digest& d : b.items) out.insert(out.end(), d.begin(), d.begin() + (std::ptrdiff_t)entry);
                if (b.round)
                {
                    if (b.round->delayTenths == 0 || b.round->channels == 0) return false;
                    out.push_back(b.round->delayTenths);
                    out.push_back(b.round->channels);
                }
                if (!b.apps.empty())
                {
                    out.push_back((uint8_t)b.apps.size());
                    for (const SealApp& app : b.apps)
                    {
                        putNumber(out, app.app, 2);
                        out.push_back((uint8_t)app.places.size());
                        out.insert(out.end(), app.places.begin(), app.places.end());
                        out.insert(out.end(), app.subRoot.begin(), app.subRoot.end());
                    }
                }
                if (b.vouches)
                {
                    if (b.vouches->calls.size() > 255 || b.vouches->answers.size() > 255) return false;
                    out.push_back((uint8_t)b.vouches->calls.size());
                    for (const VouchCall& c : b.vouches->calls)
                    {
                        out.push_back(c.kind);
                        putNumber(out, c.round, 2);
                        out.push_back(c.tag);
                    }
                    out.push_back((uint8_t)b.vouches->answers.size());
                    for (const VouchAnswer& v : b.vouches->answers)
                    {
                        if (v.kind > 15 || v.caller > VOUCH_CALLER_MASK) return false;
                        putNumber(out, ((uint32_t)v.kind << VOUCH_KIND_SHIFT) | v.caller, 4);
                        putNumber(out, v.round, 2);
                        out.push_back(v.channel);
                    }
                }
                // A later version's part: its length byte, then its bytes.
                if (!b.later.empty())
                {
                    if (b.later.size() > 256 || (size_t)b.later[0] + 1 != b.later.size()) return false;
                    out.insert(out.end(), b.later.begin(), b.later.end());
                }
                if (b.signature)
                {
                    putNumber(out, b.signature->keyId, 2);
                    out.insert(out.end(), b.signature->bytes.begin(), b.signature->bytes.end());
                }
                return true;
            }
            else if constexpr (std::is_same_v<T, RepairRequest>)
            {
                if (!putCallsign(out, b.to) || b.missingItems.size() > 255) return false;
                putNumber(out, b.seal, 2);
                putDigest(out, b.sealDigest);
                if (b.itemsWant > REPAIR_ITEMS_WANT_MAX) return false;
                out.push_back((uint8_t)((b.wantSeal ? REPAIR_WANT_SEAL : 0) | (repairSnrCode(b.snr) << REPAIR_SNR_SHIFT)));
                out.push_back((uint8_t)b.missingItems.size());
                std::vector<uint8_t> bitmap((b.missingItems.size() + 7) / 8, 0);
                for (size_t i = 0; i < b.missingItems.size(); i++)
                {
                    if (b.missingItems[i]) bitmap[i / 8] |= (uint8_t)(0x80 >> (i % 8));
                }
                out.insert(out.end(), bitmap.begin(), bitmap.end());
                out.push_back((uint8_t)(b.itemsWant | (b.wantWide ? REPAIR_WANT_WIDE : 0)));
                for (const auto& file : b.files)
                {
                    if (file.first > MAX_SEQ) return false;
                    putNumber(out, file.first, 3);
                    putNumber(out, file.second, 2);
                }
                return true;
            }
            else if constexpr (std::is_same_v<T, RepairRefused>)
            {
                if (b.files.size() > 255) return false;
                putNumber(out, b.seal, 2);
                out.push_back(b.reason);
                out.push_back((uint8_t)b.files.size());
                for (uint32_t seq : b.files)
                {
                    if (seq > MAX_SEQ) return false;
                    putNumber(out, seq, 3);
                }
                return true;
            }
            else if constexpr (std::is_same_v<T, ItemParity>)
            {
                if (b.items.size() > 255) return false;
                putNumber(out, b.seal, 2);
                out.push_back((uint8_t)b.items.size());
                std::vector<uint8_t> bitmap((b.items.size() + 7) / 8, 0);
                for (size_t i = 0; i < b.items.size(); i++)
                {
                    if (b.items[i]) bitmap[i / 8] |= (uint8_t)(0x80 >> (i % 8));
                }
                out.insert(out.end(), bitmap.begin(), bitmap.end());
                putNumber(out, b.index, 2);
                out.insert(out.end(), b.bytes.begin(), b.bytes.end());
                return true;
            }
            else if constexpr (std::is_same_v<T, App>)
            {
                if (b.app == APP_NONE || b.app == APP_RESERVED) return false;
                // A window is for one burst: never sealed and repaired.
                if (b.hands && (b.sealed || b.hands->round == 0 || b.hands->delayTenths == 0 || b.hands->channels == 0))
                    return false;
                putNumber(out, b.app, 2);
                out.push_back((uint8_t)((b.to.empty() ? 0 : APP_TO) | (b.notice.empty() ? 0 : APP_NOTICE) |
                                        (b.start ? APP_START : 0) | (b.sealed ? APP_SEALED : 0) |
                                        (b.hands ? APP_HANDS : 0)));
                if (!b.to.empty() && !putCallsign(out, b.to)) return false;
                if (!b.notice.empty() && !putShortString(out, b.notice, MAX_APP_NOTICE)) return false;
                if (b.hands)
                {
                    putNumber(out, b.hands->round, 2);
                    out.push_back(b.hands->delayTenths);
                    out.push_back(b.hands->channels);
                }
                out.insert(out.end(), b.data.begin(), b.data.end());
                return true;
            }
        },
        body);
}

bool putHeader(const Record& record, std::vector<uint8_t>& out)
{
    if (record.header.seq > MAX_SEQ || !putCallsign(out, record.header.callsign)) return false;
    putNumber(out, record.header.seq, 3);
    putNumber(out, record.header.time, 4);
    return true;
}

template <typename T>
DecodeResult decoded(Record& out, T&& body)
{
    out.body = std::forward<T>(body);
    return DecodeResult::Ok;
}

DecodeResult decodeBody(uint8_t type, Reader& in, Record& out)
{
    switch ((RecordType)type)
    {
        case RecordType::Hello:
        {
            Hello b;
            uint8_t flags = 0;
            if (!in.u8(b.version) || !in.u8(flags) || !in.u8(b.takes)) return DecodeResult::Malformed;
            b.acceptsSessions = (flags & HELLO_ACCEPTS_SESSIONS) != 0;
            b.automatic = (flags & HELLO_AUTOMATIC) != 0;
            uint32_t locator = 0;
            if (!in.done() && !in.u32(locator)) return DecodeResult::Malformed;
            b.locator = unpackLocator(locator);
            if (!in.done() && !in.shortString(b.software)) return DecodeResult::Malformed;
            if (!in.done())
            {
                uint8_t count = 0;
                if (!in.u8(count)) return DecodeResult::Malformed;
                for (uint8_t i = 0; i < count; i++)
                {
                    uint16_t app = 0;
                    if (!in.u16(app)) return DecodeResult::Malformed;
                    if (b.apps.size() < MAX_HELLO_APPS) b.apps.push_back(app);
                }
                // Anything after is a later version's, left alone.
            }
            return decoded(out, std::move(b));
        }
        case RecordType::Status:
        {
            Status b;
            uint8_t state = 0;
            if (!in.u8(state)) return DecodeResult::Malformed;
            b.state = (Status::State)state;
            if (b.state == Status::State::Qsy)
            {
                // The new frequency, then the width; anything after is a
                // later version's.
                uint8_t width = 0;
                if (!in.u32(b.qsyHz) || b.qsyHz == 0) return DecodeResult::Malformed;
                if (!in.done() && in.u8(width) && width <= (uint8_t)Status::Width::Wide)
                    b.qsyWidth = (Status::Width)width;
                return decoded(out, std::move(b));
            }
            if (!in.done() && !in.callsign(b.partner)) return DecodeResult::Malformed;
            return decoded(out, std::move(b));
        }
        case RecordType::RollCall:
        {
            RollCall b;
            uint8_t count = 0;
            if (!in.u16(b.round) || !in.u8(b.delayTenths) || !in.u8(b.channels) || !in.u8(count))
                return DecodeResult::Malformed;
            if (b.round == 0 || b.delayTenths == 0 || b.channels == 0) return DecodeResult::Malformed;
            for (uint8_t i = 0; i < count; i++)
            {
                uint16_t hash = 0;
                if (!in.u16(hash)) return DecodeResult::Malformed;
                b.in.push_back(hash);
            }
            // Anything after is a later version's, left alone.
            return decoded(out, std::move(b));
        }
        case RecordType::Text:
        {
            Text b;
            uint8_t flags = 0;
            if (!in.u8(flags)) return DecodeResult::Malformed;
            if ((flags & TEXT_ADDRESSED) != 0 && !in.callsign(b.to)) return DecodeResult::Malformed;
            b.ackWanted = (flags & TEXT_ACK_WANTED) != 0 && !b.to.empty();
            b.edited = (flags & TEXT_EDITED) != 0;
            b.coding = flags & TEXT_CODING_MASK;
            std::vector<uint8_t> rest = in.rest();
            if (b.coding == CODING_RAW) b.text.assign(rest.begin(), rest.end());
            else if (b.coding == CODING_TABLE_0) b.text = text::HamText::decode(rest);
            else return DecodeResult::Malformed; // a table this version doesn't have
            return decoded(out, std::move(b));
        }
        case RecordType::Ack:
        {
            Ack b;
            if (!in.callsign(b.to) || !in.u24(b.item)) return DecodeResult::Malformed;
            return decoded(out, std::move(b));
        }
        case RecordType::Ping:
        {
            Ping b;
            if (!in.callsign(b.to) || !in.u16(b.number) || !in.shortString(b.mode)) return DecodeResult::Malformed;
            return decoded(out, std::move(b));
        }
        case RecordType::Pong:
        {
            Pong b;
            uint8_t code = 0;
            if (!in.callsign(b.to) || !in.u16(b.number) || !in.u8(code)) return DecodeResult::Malformed;
            b.snr = repairSnr(code);
            return decoded(out, std::move(b));
        }
        case RecordType::Reaction:
        {
            Reaction b;
            if (!in.callsign(b.to) || !in.u24(b.item) || !in.u8(b.code) || b.code == 0) return DecodeResult::Malformed;
            return decoded(out, std::move(b));
        }
        case RecordType::FileOffer:
        {
            FileOffer b;
            if (!in.u32(b.size) || !in.digest(b.digest) || !in.shortString(b.name)) return DecodeResult::Malformed;
            if (!in.done() && !in.u8(b.kind)) return DecodeResult::Malformed;
            return decoded(out, std::move(b));
        }
        case RecordType::FileAnswer:
        {
            FileAnswer b;
            uint8_t answer = 0;
            if (!in.u24(b.offer) || !in.u8(answer)) return DecodeResult::Malformed;
            b.accept = answer == 0;
            if (b.accept && !in.done() && !in.u32(b.from)) return DecodeResult::Malformed;
            return decoded(out, std::move(b));
        }
        case RecordType::FileData:
        {
            FileData b;
            if (!in.u32(b.offset)) return DecodeResult::Malformed;
            b.bytes = in.rest();
            return decoded(out, std::move(b));
        }
        case RecordType::FileSaved:
        {
            FileSaved b;
            if (!in.u24(b.offer)) return DecodeResult::Malformed;
            return decoded(out, std::move(b));
        }
        case RecordType::FileCancel:
        {
            FileCancel b;
            if (!in.u24(b.offer) || !in.u8(b.reason)) return DecodeResult::Malformed;
            return decoded(out, std::move(b));
        }
        case RecordType::FileAnnounce:
        {
            FileAnnounce b;
            if (!in.u32(b.size) || !in.u16(b.pieceBytes) || !in.digest(b.digest) || !in.shortString(b.name))
            {
                return DecodeResult::Malformed;
            }
            if (b.pieceBytes == 0) return DecodeResult::Malformed;
            if (!in.done() && !in.u8(b.kind)) return DecodeResult::Malformed;
            return decoded(out, std::move(b));
        }
        case RecordType::FilePiece:
        {
            FilePiece b;
            if (!in.u16(b.index)) return DecodeResult::Malformed;
            b.bytes = in.rest();
            return decoded(out, std::move(b));
        }
        case RecordType::Seal:
        {
            Seal b;
            uint8_t flags = 0, count = 0;
            if (!in.u16(b.number) || !in.u8(flags) || !in.u24(b.firstItem) || !in.u8(count) || b.number == 0)
                return DecodeResult::Malformed;
            std::vector<uint8_t> root;
            if (!in.bytes(root, SEAL_ROOT_BYTES)) return DecodeResult::Malformed;
            std::copy(root.begin(), root.end(), b.root.begin());
            b.start = (flags & SEAL_START) != 0;
            b.again = (flags & SEAL_AGAIN) != 0;
            b.wide = (flags & SEAL_WIDE) != 0;
            const size_t entry = b.wide ? DIGEST_BYTES : SEAL_TAG_BYTES;
            b.items.resize(count);
            for (Digest& d : b.items)
            {
                std::vector<uint8_t> bytes;
                if (!in.bytes(bytes, entry)) return DecodeResult::Malformed;
                std::copy(bytes.begin(), bytes.end(), d.begin());
            }
            if ((flags & SEAL_ROUND) != 0)
            {
                SealHands round;
                if (!in.u8(round.delayTenths) || !in.u8(round.channels) || round.delayTenths == 0
                    || round.channels == 0)
                    return DecodeResult::Malformed;
                b.round = round;
            }
            if ((flags & SEAL_APPS) != 0)
            {
                uint8_t apps = 0;
                if (!in.u8(apps) || apps == 0) return DecodeResult::Malformed;
                for (uint8_t i = 0; i < apps; i++)
                {
                    SealApp app;
                    uint8_t n = 0;
                    std::vector<uint8_t> sub;
                    if (!in.u16(app.app) || !in.u8(n) || !in.bytes(app.places, n) || !in.bytes(sub, SEAL_ROOT_BYTES))
                        return DecodeResult::Malformed;
                    std::copy(sub.begin(), sub.end(), app.subRoot.begin());
                    b.apps.push_back(std::move(app));
                }
                if (!validApps(b)) return DecodeResult::Malformed;
            }
            if ((flags & SEAL_VOUCHES) != 0)
            {
                SealVouches vouches;
                uint8_t calls = 0, answers = 0;
                if (!in.u8(calls)) return DecodeResult::Malformed;
                for (uint8_t i = 0; i < calls; i++)
                {
                    VouchCall c;
                    if (!in.u8(c.kind) || !in.u16(c.round) || !in.u8(c.tag)) return DecodeResult::Malformed;
                    vouches.calls.push_back(c);
                }
                if (!in.u8(answers)) return DecodeResult::Malformed;
                for (uint8_t i = 0; i < answers; i++)
                {
                    VouchAnswer v;
                    uint32_t packed = 0;
                    if (!in.u32(packed) || !in.u16(v.round) || !in.u8(v.channel)) return DecodeResult::Malformed;
                    v.kind = (uint8_t)(packed >> VOUCH_KIND_SHIFT);
                    v.caller = packed & VOUCH_CALLER_MASK;
                    vouches.answers.push_back(v);
                }
                b.vouches = std::move(vouches);
            }
            if ((flags & SEAL_LATER) != 0)
            {
                uint8_t length = 0;
                std::vector<uint8_t> part;
                if (!in.u8(length) || !in.bytes(part, length)) return DecodeResult::Malformed;
                b.later.push_back(length);
                b.later.insert(b.later.end(), part.begin(), part.end());
            }
            if ((flags & SEAL_SIGNED) != 0)
            {
                SealSignature signature;
                std::vector<uint8_t> bytes;
                if (!in.u16(signature.keyId) || !in.bytes(bytes, SEAL_SIGNATURE_BYTES)) return DecodeResult::Malformed;
                std::copy(bytes.begin(), bytes.end(), signature.bytes.begin());
                b.signature = signature;
            }
            // Nothing follows the signature, or the last part.
            if (!in.done()) return DecodeResult::Malformed;
            return decoded(out, std::move(b));
        }
        case RecordType::RepairRequest:
        {
            RepairRequest b;
            uint8_t flags = 0, count = 0;
            if (!in.callsign(b.to) || !in.u16(b.seal) || !in.digest(b.sealDigest) || !in.u8(flags) ||
                !in.u8(count))
            {
                return DecodeResult::Malformed;
            }
            b.wantSeal = (flags & REPAIR_WANT_SEAL) != 0;
            b.snr = repairSnr((uint8_t)(flags >> REPAIR_SNR_SHIFT));
            std::vector<uint8_t> bitmap;
            if (!in.bytes(bitmap, ((size_t)count + 7) / 8)) return DecodeResult::Malformed;
            b.missingItems.resize(count);
            for (size_t i = 0; i < count; i++) b.missingItems[i] = (bitmap[i / 8] & (0x80 >> (i % 8))) != 0;
            uint8_t want = 0;
            if (!in.u8(want)) return DecodeResult::Malformed;
            b.itemsWant = (uint8_t)(want & REPAIR_ITEMS_WANT_MAX);
            b.wantWide = (want & REPAIR_WANT_WIDE) != 0;
            while (!in.done())
            {
                std::pair<uint32_t, uint16_t> file;
                if (!in.u24(file.first) || !in.u16(file.second)) return DecodeResult::Malformed;
                b.files.push_back(file);
            }
            return decoded(out, std::move(b));
        }
        case RecordType::RepairRefused:
        {
            RepairRefused b;
            uint8_t count = 0;
            if (!in.u16(b.seal) || !in.u8(b.reason) || !in.u8(count)) return DecodeResult::Malformed;
            b.files.resize(count);
            for (uint32_t& seq : b.files)
            {
                if (!in.u24(seq)) return DecodeResult::Malformed;
            }
            return decoded(out, std::move(b));
        }
        case RecordType::ItemParity:
        {
            ItemParity b;
            uint8_t count = 0;
            if (!in.u16(b.seal) || !in.u8(count)) return DecodeResult::Malformed;
            std::vector<uint8_t> bitmap;
            if (!in.bytes(bitmap, ((size_t)count + 7) / 8) || !in.u16(b.index)) return DecodeResult::Malformed;
            b.items.resize(count);
            for (size_t i = 0; i < count; i++) b.items[i] = (bitmap[i / 8] & (0x80 >> (i % 8))) != 0;
            b.bytes = in.rest();
            return decoded(out, std::move(b));
        }
        case RecordType::App:
        {
            App b;
            uint8_t flags = 0;
            if (!in.u16(b.app) || !in.u8(flags)) return DecodeResult::Malformed;
            if (b.app == APP_NONE || b.app == APP_RESERVED) return DecodeResult::Malformed;
            if ((flags & APP_TO) != 0 && !in.callsign(b.to)) return DecodeResult::Malformed;
            if ((flags & APP_NOTICE) != 0 && !in.shortString(b.notice)) return DecodeResult::Malformed;
            b.start = (flags & APP_START) != 0;
            b.sealed = (flags & APP_SEALED) != 0;
            if ((flags & APP_HANDS) != 0)
            {
                AppHands h;
                if (!in.u16(h.round) || !in.u8(h.delayTenths) || !in.u8(h.channels)) return DecodeResult::Malformed;
                if (b.sealed || h.round == 0 || h.delayTenths == 0 || h.channels == 0) return DecodeResult::Malformed;
                b.hands = h;
            }
            b.data = in.rest();
            return decoded(out, std::move(b));
        }
    }
    Unknown b;
    b.type = type;
    b.body = in.rest();
    return decoded(out, std::move(b));
}

} // namespace

uint8_t repairSnrCode(std::optional<double> dB)
{
    if (!dB) return 0;
    double steps = std::round((*dB - REPAIR_SNR_LOWEST_DB) / REPAIR_SNR_STEP_DB);
    steps = std::min(std::max(steps, 0.0), (double)(REPAIR_SNR_CODES - 1));
    return (uint8_t)(1 + (int)steps);
}

std::optional<double> repairSnr(uint8_t code)
{
    if (code == 0 || code > REPAIR_SNR_CODES) return std::nullopt;
    return REPAIR_SNR_LOWEST_DB + (code - 1) * REPAIR_SNR_STEP_DB;
}

bool isItem(RecordType type)
{
    return type == RecordType::Text || type == RecordType::FileOffer || type == RecordType::FileAnnounce;
}

bool isItem(const Record& record)
{
    if (const App* app = record.as<App>()) return app->sealed;
    return isItem((RecordType)record.type());
}

Digest sealTag(const Digest& digest)
{
    Digest tag{};
    std::copy(digest.begin(), digest.begin() + (std::ptrdiff_t)SEAL_TAG_BYTES, tag.begin());
    return tag;
}

bool listedNone(const Seal& seal, size_t index)
{
    if (index >= seal.items.size()) return true;
    const Digest& d = seal.items[index];
    return std::all_of(d.begin(), d.end(), [](uint8_t v) { return v == 0; });
}

bool listedAs(const Seal& seal, size_t index, const Digest& held)
{
    if (listedNone(seal, index)) return false;
    return seal.wide ? seal.items[index] == held : seal.items[index] == sealTag(held);
}

std::optional<uint16_t> sealedAppAt(const Seal& seal, size_t index)
{
    for (const SealApp& a : seal.apps)
    {
        if (std::find(a.places.begin(), a.places.end(), (uint8_t)index) != a.places.end()) return a.app;
    }
    return std::nullopt;
}

SealRoot sealRoot(const std::vector<std::optional<Hash>>& items, const std::vector<SealApp>& apps)
{
    static const char label[] = "ragtime/seal-root/1";
    files::Sha256 sha;
    sha.update((const uint8_t*)label, sizeof(label));     // with its zero byte
    std::vector<bool> app(items.size(), false);
    for (const SealApp& a : apps)
    {
        for (uint8_t place : a.places)
        {
            if (place < app.size()) app[place] = true;
        }
    }
    const Hash none{};
    for (size_t i = 0; i < items.size(); i++)
    {
        const Hash& h = !app[i] && items[i] ? *items[i] : none;
        sha.update(h.data(), h.size());
    }
    std::vector<uint8_t> tail{0xFF, (uint8_t)apps.size()};
    for (const SealApp& a : apps)
    {
        putNumber(tail, a.app, 2);
        tail.push_back((uint8_t)a.places.size());
        tail.insert(tail.end(), a.places.begin(), a.places.end());
        tail.insert(tail.end(), a.subRoot.begin(), a.subRoot.end());
    }
    sha.update(tail);
    files::Sha256::Digest full = sha.finish();
    SealRoot root{};
    std::copy(full.begin(), full.begin() + (std::ptrdiff_t)SEAL_ROOT_BYTES, root.begin());
    return root;
}

SealRoot sealSubRoot(uint16_t app, const std::vector<Hash>& items)
{
    static const char label[] = "ragtime/app-root/1";
    files::Sha256 sha;
    sha.update((const uint8_t*)label, sizeof(label));
    std::vector<uint8_t> number;
    putNumber(number, app, 2);
    sha.update(number);
    for (const Hash& h : items) sha.update(h.data(), h.size());
    files::Sha256::Digest full = sha.finish();
    SealRoot root{};
    std::copy(full.begin(), full.begin() + (std::ptrdiff_t)SEAL_ROOT_BYTES, root.begin());
    return root;
}

bool isPartOfItem(RecordType type)
{
    return type == RecordType::FileData || type == RecordType::FilePiece;
}

uint8_t Record::type() const
{
    return std::visit(
        [](const auto& b) -> uint8_t {
            using T = std::decay_t<decltype(b)>;
            if constexpr (std::is_same_v<T, Unknown>) return b.type;
            else if constexpr (std::is_same_v<T, Hello>) return (uint8_t)RecordType::Hello;
            else if constexpr (std::is_same_v<T, Status>) return (uint8_t)RecordType::Status;
            else if constexpr (std::is_same_v<T, RollCall>) return (uint8_t)RecordType::RollCall;
            else if constexpr (std::is_same_v<T, Text>) return (uint8_t)RecordType::Text;
            else if constexpr (std::is_same_v<T, Ack>) return (uint8_t)RecordType::Ack;
            else if constexpr (std::is_same_v<T, Ping>) return (uint8_t)RecordType::Ping;
            else if constexpr (std::is_same_v<T, Pong>) return (uint8_t)RecordType::Pong;
            else if constexpr (std::is_same_v<T, Reaction>) return (uint8_t)RecordType::Reaction;
            else if constexpr (std::is_same_v<T, FileOffer>) return (uint8_t)RecordType::FileOffer;
            else if constexpr (std::is_same_v<T, FileAnswer>) return (uint8_t)RecordType::FileAnswer;
            else if constexpr (std::is_same_v<T, FileData>) return (uint8_t)RecordType::FileData;
            else if constexpr (std::is_same_v<T, FileSaved>) return (uint8_t)RecordType::FileSaved;
            else if constexpr (std::is_same_v<T, FileCancel>) return (uint8_t)RecordType::FileCancel;
            else if constexpr (std::is_same_v<T, FileAnnounce>) return (uint8_t)RecordType::FileAnnounce;
            else if constexpr (std::is_same_v<T, FilePiece>) return (uint8_t)RecordType::FilePiece;
            else if constexpr (std::is_same_v<T, Seal>) return (uint8_t)RecordType::Seal;
            else if constexpr (std::is_same_v<T, RepairRequest>) return (uint8_t)RecordType::RepairRequest;
            else if constexpr (std::is_same_v<T, RepairRefused>) return (uint8_t)RecordType::RepairRefused;
            else if constexpr (std::is_same_v<T, ItemParity>) return (uint8_t)RecordType::ItemParity;
            else return (uint8_t)RecordType::App;
        },
        body);
}

bool encodeRecord(const Record& record, std::vector<uint8_t>& out)
{
    uint8_t type = record.type();
    if (type == 0) return false;
    std::vector<uint8_t> inner;
    if (!putHeader(record, inner) || !encodeBody(record.body, inner, false)) return false;
    if (inner.size() > MAX_RECORD_LENGTH) return false;
    out.push_back(type);
    putLength(out, inner.size());
    out.insert(out.end(), inner.begin(), inner.end());
    return true;
}

std::vector<uint8_t> encodeRecord(const Record& record)
{
    std::vector<uint8_t> out;
    encodeRecord(record, out);
    return out;
}

std::vector<uint8_t> encodeFrame(const std::vector<Record>& records)
{
    std::vector<uint8_t> out(1, FRAME_BYTE);
    for (const Record& record : records)
    {
        if (!encodeRecord(record, out)) return {};
    }
    return out;
}

Hash recordHash(const Record& record)
{
    std::vector<uint8_t> canonical(1, record.type());
    putHeader(record, canonical);
    encodeBody(record.body, canonical, true);
    return files::Sha256::of(canonical);
}

Digest recordDigest(const Record& record)
{
    Hash full = recordHash(record);
    Digest digest{};
    std::copy(full.begin(), full.begin() + (std::ptrdiff_t)DIGEST_BYTES, digest.begin());
    return digest;
}

Digest sealDigest(const Record& record)
{
    Record named = record;
    if (Seal* seal = named.as<Seal>())
    {
        seal->wide = false;
        seal->again = false;
        seal->signature.reset();
        for (Digest& d : seal->items) d = sealTag(d);
    }
    return recordDigest(named);
}

DecodeResult decodeRecord(const uint8_t*& at, const uint8_t* end, Record& out)
{
    if (at >= end) return DecodeResult::Short;
    uint8_t type = at[0];
    if (type == 0) return DecodeResult::Invalid;
    size_t length = 0, fieldBytes = 0;
    switch (readLength(at + 1, end, length, fieldBytes))
    {
        case LengthRead::Short:
            return DecodeResult::Short;
        case LengthRead::Invalid:
            return DecodeResult::Invalid;
        case LengthRead::Ok:
            break;
    }
    const uint8_t* inner = at + 1 + fieldBytes;
    if ((size_t)(end - inner) < length) return DecodeResult::Short;
    const uint8_t* next = inner + length;
    at = next;

    Reader in(inner, next);
    Record record;
    if (!in.callsign(record.header.callsign) || !in.u24(record.header.seq) || !in.u32(record.header.time))
    {
        return DecodeResult::Malformed;
    }
    DecodeResult result = decodeBody(type, in, record);
    if (result == DecodeResult::Ok) out = std::move(record);
    return result;
}

bool decodeFrame(const uint8_t* bytes, size_t length, std::vector<Record>& out)
{
    if (length < 1 || bytes[0] != FRAME_BYTE) return false;
    const uint8_t* at = bytes + 1;
    const uint8_t* end = bytes + length;
    while (at < end)
    {
        Record record;
        switch (decodeRecord(at, end, record))
        {
            case DecodeResult::Ok:
                out.push_back(std::move(record));
                break;
            case DecodeResult::Malformed:
                break;
            case DecodeResult::Short:
            case DecodeResult::Invalid:
                return false;
        }
    }
    return true;
}

uint8_t pictureKindOf(const uint8_t* bytes, size_t length)
{
    // A JPEG 2000 codestream's SOC and SIZ markers (picture::isCodestream).
    const bool j2k = length >= 4 && bytes[0] == 0xFF && bytes[1] == 0x4F && bytes[2] == 0xFF && bytes[3] == 0x51;
    return j2k ? FILE_PICTURE : FILE_COOLCHIC;
}

} // namespace protocol
} // namespace ragtime
