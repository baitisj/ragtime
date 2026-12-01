#include "ragtime/client/Wire.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <system_error>

#include "ragtime/files/SessionFiles.h"
#include "ragtime/files/Sha256.h"
#include "ragtime/plugin/Base64.h"

namespace ragtime::client
{
namespace wire
{
std::string hmacHex(const std::string& key, const std::string& message)
{
    constexpr size_t BLOCK = 64;
    std::array<uint8_t, BLOCK> padded{};
    if (key.size() > BLOCK)
    {
        const auto digest = files::Sha256::of(reinterpret_cast<const uint8_t*>(key.data()), key.size());
        std::copy(digest.begin(), digest.end(), padded.begin());
    }
    else std::copy(key.begin(), key.end(), padded.begin());
    std::array<uint8_t, BLOCK> inner{}, outer{};
    for (size_t i = 0; i < BLOCK; i++)
    {
        inner[i] = (uint8_t)(padded[i] ^ 0x36);
        outer[i] = (uint8_t)(padded[i] ^ 0x5c);
    }
    files::Sha256 hash;
    hash.update(inner.data(), inner.size());
    hash.update(reinterpret_cast<const uint8_t*>(message.data()), message.size());
    const auto first = hash.finish();
    hash.update(outer.data(), outer.size());
    hash.update(first.data(), first.size());
    return files::Sha256::hex(hash.finish());
}

std::string randomHex(size_t count)
{
    static constexpr char HEX[] = "0123456789abcdef";
    std::random_device random;
    std::string out;
    for (size_t i = 0; i < count; i++)
    {
        const unsigned byte = random() & 0xffu;
        out += HEX[byte >> 4];
        out += HEX[byte & 15];
    }
    return out;
}

std::string newCode()
{
    std::random_device random;
    char code[8];
    std::snprintf(code, sizeof code, "%06u", (unsigned)(random() % 1000000u));
    return code;
}

std::string sentPath(const std::string& action, const std::string& value)
{
    if (action == "file-broadcast" || action == "picture-broadcast" || action == "voice-broadcast") return value;
    if (action == "file-offer" || action == "picture-offer" || action == "voice-offer")
    {
        const auto split = value.find('\0');
        return split == std::string::npos ? std::string() : value.substr(split + 1);
    }
    return std::string();
}

void collectPaths(const json::Value& value, std::set<std::string>& out)
{
    if (value.isObject())
    {
        for (size_t i = 0; i < value.keys.size() && i < value.items.size(); i++)
        {
            if (value.keys[i] == "path" && value.items[i].isString() && !value.items[i].string.empty())
                out.insert(value.items[i].string);
            else collectPaths(value.items[i], out);
        }
    }
    else if (value.isArray())
    {
        for (const auto& item : value.items) collectPaths(item, out);
    }
}
} // namespace wire

namespace
{
// Equal, in a time that doesn't tell how much matched.
bool sameProof(const std::string& a, const std::string& b)
{
    if (a.size() != b.size()) return false;
    unsigned diff = 0;
    for (size_t i = 0; i < a.size(); i++) diff |= (unsigned char)a[i] ^ (unsigned char)b[i];
    return diff == 0;
}

bool isHex(const std::string& text, size_t least, size_t most)
{
    if (text.size() < least || text.size() > most) return false;
    return std::all_of(text.begin(), text.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

std::string text(const json::Value& message, const char* key)
{
    const std::string* value = message.stringAt(key);
    return value ? *value : std::string();
}

uint64_t number(const json::Value& message, const char* key)
{
    const auto value = message.numberAt(key);
    return value && *value >= 0 ? (uint64_t)*value : 0;
}

// Inside folder, and a file there.
bool fileUnder(const std::string& folder, const std::string& path)
{
    std::error_code error;
    const auto base = std::filesystem::weakly_canonical(files::pathFromUtf8(folder), error);
    if (error) return false;
    const auto source = std::filesystem::weakly_canonical(files::pathFromUtf8(path), error);
    if (error) return false;
    const auto relative = source.lexically_relative(base);
    return !relative.empty() && *relative.begin() != ".." && std::filesystem::is_regular_file(source, error);
}

std::string clean(const std::string& name)
{
    std::string out;
    for (char c : name)
        if (c != '\t' && c != '\n' && c != '\r') out += c;
    return out.substr(0, 64);
}
} // namespace

// ---- Pairing ----

void Pairing::open(const std::string& code)
{
    code_ = code;
    tries_ = 0;
}

void Pairing::close()
{
    code_.clear();
    tries_ = 0;
}

bool Pairing::forget(const std::string& id)
{
    const auto before = phones_.size();
    phones_.erase(std::remove_if(phones_.begin(), phones_.end(), [&](const Phone& p) { return p.id == id; }), phones_.end());
    if (phones_.size() == before) return false;
    changes_++;
    return true;
}

Phone* Pairing::find(const std::string& id)
{
    for (auto& p : phones_)
        if (p.id == id) return &p;
    return nullptr;
}

void Pairing::add(const Phone& phone)
{
    forget(phone.id);
    phones_.push_back(phone);
    changes_++;
}

void Pairing::seen(const std::string& id, uint64_t now)
{
    if (Phone* p = find(id))
    {
        p->lastSeenMs = now;
        changes_++;
    }
}

void Pairing::wrongCode()
{
    if (++tries_ >= wire::PAIR_TRIES) close();
}

std::string Pairing::save() const
{
    std::string out;
    for (const auto& p : phones_)
        out += p.id + '\t' + p.token + '\t' + std::to_string(p.lastSeenMs) + '\t' + clean(p.name) + '\n';
    return out;
}

void Pairing::load(const std::string& text)
{
    phones_.clear();
    size_t start = 0;
    while (start < text.size())
    {
        auto end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        const std::string line = text.substr(start, end - start);
        start = end + 1;
        std::vector<std::string> fields;
        size_t from = 0;
        for (int i = 0; i < 3; i++)
        {
            const auto tab = line.find('\t', from);
            if (tab == std::string::npos) break;
            fields.push_back(line.substr(from, tab - from));
            from = tab + 1;
        }
        if (fields.size() != 3 || !isHex(fields[0], 16, 16) || !isHex(fields[1], 64, 64)) continue;
        Phone phone;
        phone.id = fields[0];
        phone.token = fields[1];
        try { phone.lastSeenMs = std::stoull(fields[2]); } catch (const std::exception&) { phone.lastSeenMs = 0; }
        phone.name = clean(line.substr(from));
        phones_.push_back(phone);
    }
    changes_++;
}

// ---- SeatHost ----

SeatHost::SeatHost(Desk& desk, Pairing& pairing, const std::string& program, const std::string& call, uint64_t now)
    : desk_(desk), pairing_(pairing), nonce_(wire::randomHex(16)), now_(now), startMs_(now), heardMs_(now), sentMs_(now)
{
    json::Value hello = json::Value::object();
    hello.set("t", json::Value::of("hello"))
        .set("seat", json::Value::of(wire::VERSION))
        .set("program", json::Value::of(program))
        .set("call", json::Value::of(call))
        .set("nonce", json::Value::of(nonce_))
        .set("pairing", json::Value::of(pairing_.isOpen()));
    send(hello);
}

void SeatHost::receive(const char* bytes, size_t length, uint64_t now)
{
    now_ = now;
    heardMs_ = now;
    in_.append(bytes, length);
    for (const auto& text : in_.takeLines())
    {
        if (finished_) break;
        line(text, now);
    }
    // A line past the limit was dropped whole: what it asked for would
    // never be answered, so the connection ends instead.
    if (!finished_ && in_.overlong() > 0) refuse("A line too long", "protocol");
}

std::string SeatHost::output()
{
    std::string out;
    out.swap(out_);
    return out;
}

void SeatHost::send(const json::Value& message)
{
    out_ += json::write(message);
    out_ += '\n';
    sentMs_ = now_;
}

void SeatHost::refuse(const std::string& why, const char* reason)
{
    json::Value message = json::Value::object();
    message.set("t", json::Value::of("refused")).set("why", json::Value::of(why)).set("reason", json::Value::of(reason));
    send(message);
    finished_ = true;
}

void SeatHost::tick(uint64_t now)
{
    now_ = now;
    if (finished_) return;
    if (now > heardMs_ + wire::DEAD_MS)
    {
        finished_ = true;
        return;
    }
    if (!welcomed_ && now > startMs_ + wire::HANDSHAKE_MS)
    {
        refuse("Too slow to pair or resume", "protocol");
        return;
    }
    // Forgotten in the Phones window while seated: off it goes.
    if (welcomed_ && pairing_.find(phoneId_) == nullptr)
    {
        refuse("Not paired: this computer forgot the phone", "not-paired");
        return;
    }
    if (welcomed_ && (lastSnapshotMs_ == 0 || now >= lastSnapshotMs_ + wire::SNAPSHOT_GAP_MS))
    {
        snapshot(now, false);
        lastSnapshotMs_ = now;
    }
    if (now > sentMs_ + wire::PING_MS)
    {
        json::Value ping = json::Value::object();
        ping.set("t", json::Value::of("ping"));
        send(ping);
    }
}

void SeatHost::line(const std::string& textLine, uint64_t now)
{
    json::Value message;
    if (!json::parse(textLine, message, nullptr) || !message.isObject())
    {
        refuse("A line that isn't JSON", "protocol");
        return;
    }
    const std::string t = text(message, "t");
    if (t == "ping")
    {
        json::Value pong = json::Value::object();
        pong.set("t", json::Value::of("pong"));
        send(pong);
        return;
    }
    if (t == "pong") return;
    if (!welcomed_)
    {
        if (t == "pair" || t == "resume") hello(message, now);
        else refuse("Pair or resume first", "protocol");
        return;
    }
    if (t == "act") act(message, now);
    else if (t == "get") get(message);
    else if (t == "put") put(message);
    else if (t == "resync") snapshot(now, true);
    else if (t == "bye") finished_ = true;
    // Anything else is from a newer phone: let it go.
}

void SeatHost::hello(const json::Value& message, uint64_t now)
{
    const std::string t = text(message, "t");
    const std::string theirs = text(message, "nonce");
    const std::string proof = text(message, "proof");
    if (!isHex(theirs, 32, 64) || !isHex(proof, 64, 64))
    {
        refuse("A malformed proof", "protocol");
        return;
    }
    if (t == "pair")
    {
        if (!pairing_.isOpen())
        {
            refuse("Pairing is closed: open Phones in the computer's Settings", "pairing-closed");
            return;
        }
        const std::string& code = pairing_.code();
        if (!sameProof(proof, wire::hmacHex(code, "pair|" + nonce_ + "|" + theirs)))
        {
            pairing_.wrongCode();
            if (pairing_.isOpen()) refuse("Wrong code", "wrong-code");
            else refuse("Wrong code too often: pairing is closed", "pairing-closed");
            return;
        }
        Phone phone;
        phone.id = wire::randomHex(8);
        phone.name = clean(text(message, "name"));
        if (phone.name.empty()) phone.name = "Phone";
        phone.token = wire::hmacHex(code, "token|" + nonce_ + "|" + theirs);
        phone.lastSeenMs = now;
        pairing_.add(phone);
        // One code, one phone: the next one gets a code of its own.
        pairing_.open(wire::newCode());
        phoneId_ = phone.id;
        phoneName_ = phone.name;
        key_ = phone.token;
    }
    else
    {
        Phone* phone = pairing_.find(text(message, "id"));
        if (phone == nullptr || !sameProof(proof, wire::hmacHex(phone->token, "resume|" + nonce_ + "|" + theirs)))
        {
            refuse("Not paired", "not-paired");
            return;
        }
        pairing_.seen(phone->id, now);
        phoneId_ = phone->id;
        phoneName_ = phone->name;
        key_ = phone->token;
    }
    welcomed_ = true;
    json::Value welcome = json::Value::object();
    welcome.set("t", json::Value::of("welcome"))
        .set("id", json::Value::of(phoneId_))
        .set("proof", json::Value::of(wire::hmacHex(key_, "server|" + theirs + "|" + nonce_)));
    send(welcome);
    snapshot(now, true);
    lastSnapshotMs_ = now;
}

void SeatHost::act(const json::Value& message, uint64_t now)
{
    const uint64_t id = number(message, "id");
    const std::string name = text(message, "name");
    const std::string value = text(message, "value");
    bool ok = false;
    std::string error;
    const std::string path = wire::sentPath(name, value);
    if (!path.empty() && !fileUnder(desk_.deskUploadFolder(), path))
        error = "Only a file the phone has uploaded can be sent from it";
    else
    {
        try { ok = desk_.deskAction(name, value, now, error); }
        catch (const std::exception& e) { error = e.what(); }
    }
    // What the action did goes first, so a phone that has its answer has
    // the snapshot that shows it too (TCP keeps the order).
    snapshot(now, false);
    lastSnapshotMs_ = now;
    json::Value done = json::Value::object();
    done.set("t", json::Value::of("done")).set("id", json::Value::of(id)).set("ok", json::Value::of(ok))
        .set("error", json::Value::of(error));
    send(done);
}

void SeatHost::get(const json::Value& message)
{
    const uint64_t id = number(message, "id");
    const std::string key = text(message, "key");
    size_t from = (size_t)number(message, "from");
    std::vector<uint8_t> bytes;
    std::string error;
    if (key.size() > 2 && key[1] == ':' && key[0] == 'p')
    {
        // Only a file the phone's snapshots have named.
        const std::string path = key.substr(2);
        std::error_code failed;
        if (paths_.count(path) == 0 || !files::pathFromUtf8(path).is_absolute()) error = "Not a file this phone has been shown";
        else if (!std::filesystem::is_regular_file(files::pathFromUtf8(path), failed)) error = "The file is gone";
        else if (std::filesystem::file_size(files::pathFromUtf8(path), failed) > wire::MAX_GET_BYTES) error = "The file is too big to fetch";
        else
        {
            std::ifstream in(files::pathFromUtf8(path), std::ios::binary);
            bytes.assign(std::istreambuf_iterator<char>(in), {});
        }
    }
    else if (key.size() > 2 && key[1] == ':' && (key[0] == 's' || key[0] == 'b'))
    {
        bytes = desk_.deskLiveBytes(key);
        if (bytes.size() > wire::MAX_GET_BYTES)
        {
            bytes.clear();
            error = "The picture is too big to fetch";
        }
    }
    else error = "Unknown key";
    from = std::min(from, bytes.size());
    do
    {
        const size_t count = std::min(wire::CHUNK_BYTES, bytes.size() - from);
        json::Value chunk = json::Value::object();
        chunk.set("t", json::Value::of("bytes")).set("id", json::Value::of(id))
            .set("total", json::Value::of((uint64_t)bytes.size())).set("from", json::Value::of((uint64_t)from))
            .set("data", json::Value::of(plugin::base64Encode(std::vector<uint8_t>(bytes.begin() + (std::ptrdiff_t)from,
                                                                                    bytes.begin() + (std::ptrdiff_t)(from + count)))))
            .set("last", json::Value::of(from + count >= bytes.size()));
        if (!error.empty()) chunk.set("error", json::Value::of(error));
        send(chunk);
        from += count;
    } while (from < bytes.size());
}

void SeatHost::put(const json::Value& message)
{
    const uint64_t id = number(message, "id");
    auto answer = [&](bool ok, const std::string& error, const std::string& path) {
        json::Value done = json::Value::object();
        done.set("t", json::Value::of("put-done")).set("id", json::Value::of(id)).set("ok", json::Value::of(ok))
            .set("error", json::Value::of(error)).set("path", json::Value::of(path));
        send(done);
        uploads_.erase(id);
    };
    const size_t from = (size_t)number(message, "from");
    if (from == 0)
    {
        if (uploads_.size() >= 4 && uploads_.count(id) == 0)
        {
            answer(false, "Too many uploads at once", "");
            return;
        }
        uploads_[id] = Upload{text(message, "name"), {}};
    }
    auto it = uploads_.find(id);
    // The rest of an upload already answered (refused at its first chunk,
    // or since): answered once is enough.
    if (it == uploads_.end() && from != 0) return;
    if (it == uploads_.end() || it->second.bytes.size() != from)
    {
        answer(false, "Upload out of order", "");
        return;
    }
    std::vector<uint8_t> data;
    if (!plugin::base64Decode(text(message, "data"), data))
    {
        answer(false, "Bad upload data", "");
        return;
    }
    if (it->second.bytes.size() + data.size() > wire::MAX_UPLOAD_BYTES)
    {
        answer(false, "Too big: 300 KB at most", "");
        return;
    }
    it->second.bytes.insert(it->second.bytes.end(), data.begin(), data.end());
    if (message.boolAt("last").value_or(false))
    {
        std::error_code failed;
        const auto folder = files::pathFromUtf8(desk_.deskUploadFolder());
        std::filesystem::create_directories(folder, failed);
        const auto path = files::freeSavePath(folder, files::safeFileName(it->second.name.empty() ? "upload" : it->second.name));
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(it->second.bytes.data()), (std::streamsize)it->second.bytes.size());
        out.close();
        if (path.empty() || !out) answer(false, "The computer could not save the upload", "");
        else answer(true, "", files::utf8FromPath(path));
    }
}

void SeatHost::snapshot(uint64_t now, bool whole)
{
    const std::string snapText = desk_.deskSnapshot(now);
    if (!whole && snapText == sentText_) return;
    json::Value value;
    if (!json::parse(snapText, value, nullptr) || !value.isObject()) return;
    wire::collectPaths(value, paths_);
    json::Value message = json::Value::object();
    message.set("t", json::Value::of("snap"));
    std::map<std::string, std::string> members;
    json::Value changed = json::Value::object();
    for (size_t i = 0; i < value.keys.size() && i < value.items.size(); i++)
    {
        const std::string written = json::write(value.items[i]);
        auto old = sent_.find(value.keys[i]);
        if (old == sent_.end() || old->second != written) changed.set(value.keys[i], value.items[i]);
        members[value.keys[i]] = written;
    }
    // A member gone since the last one can't be said in a part: whole, then.
    bool gone = false;
    for (const auto& member : sent_) gone = gone || members.count(member.first) == 0;
    const bool sendWhole = whole || sent_.empty() || gone;
    if (!sendWhole && changed.keys.empty()) return;
    message.set("rev", json::Value::of(++rev_));
    if (sendWhole) message.set("whole", json::Value::of(true)).set("snapshot", value);
    else message.set("base", json::Value::of(rev_ - 1)).set("changed", changed);
    send(message);
    sentText_ = snapText;
    sent_.swap(members);
}

// ---- SeatClient ----

SeatClient::SeatClient(const std::string& name, const std::string& code, const std::string& id, const std::string& token)
    : name_(name), code_(code), id_(id), token_(token), clientNonce_(wire::randomHex(16))
{
}

void SeatClient::receive(const std::string& bytes, uint64_t now)
{
    if (state_ == State::Refused) return;
    now_ = now;
    heardMs_ = now;
    in_.append(bytes);
    for (const auto& text : in_.takeLines())
    {
        if (state_ == State::Refused) return;
        line(text, now);
    }
    if (in_.overlong() > 0) refused("The computer sent a line too long to read", "protocol");
}

void SeatClient::refused(const std::string& why, const std::string& reason)
{
    state_ = State::Refused;
    why_ = why;
    reason_ = reason;
}

std::string SeatClient::output()
{
    std::string out;
    out.swap(out_);
    return out;
}

void SeatClient::send(const json::Value& message)
{
    out_ += json::write(message);
    out_ += '\n';
    sentMs_ = now_;
}

void SeatClient::tick(uint64_t now)
{
    now_ = now;
    if (state_ == State::Ready && now > sentMs_ + wire::PING_MS)
    {
        json::Value ping = json::Value::object();
        ping.set("t", json::Value::of("ping"));
        send(ping);
    }
}

std::string SeatClient::snapshot() const { return json::write(snapshot_); }

void SeatClient::line(const std::string& textLine, uint64_t)
{
    json::Value message;
    if (!json::parse(textLine, message, nullptr) || !message.isObject()) return;
    const std::string t = text(message, "t");
    if (t == "hello" && state_ == State::Hello)
    {
        serverNonce_ = text(message, "nonce");
        if (number(message, "seat") != (uint64_t)wire::VERSION)
        {
            refused("This computer's Ragtime speaks another version of the seat: update both", "version");
            return;
        }
        if (!isHex(serverNonce_, 32, 64))
        {
            refused("The computer sent a malformed hello", "protocol");
            return;
        }
        deskCall_ = text(message, "call");
        deskProgram_ = text(message, "program");
        json::Value prove = json::Value::object();
        prove.set("nonce", json::Value::of(clientNonce_));
        if (!code_.empty())
        {
            token_ = wire::hmacHex(code_, "token|" + serverNonce_ + "|" + clientNonce_);
            prove.set("t", json::Value::of("pair")).set("name", json::Value::of(name_))
                .set("proof", json::Value::of(wire::hmacHex(code_, "pair|" + serverNonce_ + "|" + clientNonce_)));
        }
        else
        {
            prove.set("t", json::Value::of("resume")).set("id", json::Value::of(id_))
                .set("proof", json::Value::of(wire::hmacHex(token_, "resume|" + serverNonce_ + "|" + clientNonce_)));
        }
        send(prove);
        state_ = State::Proving;
    }
    else if (t == "welcome" && state_ == State::Proving)
    {
        if (!sameProof(text(message, "proof"), wire::hmacHex(token_, "server|" + clientNonce_ + "|" + serverNonce_)))
        {
            refused("The computer did not prove it knows the code", "protocol");
            return;
        }
        id_ = text(message, "id");
        state_ = State::Ready;
    }
    else if (t == "refused")
    {
        refused(text(message, "why"), text(message, "reason"));
        if (!code_.empty()) token_.clear();
    }
    else if (t == "ping")
    {
        json::Value pong = json::Value::object();
        pong.set("t", json::Value::of("pong"));
        send(pong);
    }
    else if (t == "snap" && state_ == State::Ready)
    {
        const uint64_t rev = number(message, "rev");
        if (message.boolAt("whole").value_or(false))
        {
            if (const json::Value* whole = message.objectAt("snapshot"))
            {
                snapshot_ = *whole;
                rev_ = rev;
                resyncing_ = false;
            }
        }
        else if (resyncing_) {} // parts before the whole that was asked for
        else if (number(message, "base") != rev_)
        {
            json::Value resync = json::Value::object();
            resync.set("t", json::Value::of("resync"));
            send(resync);
            resyncing_ = true;
        }
        else if (const json::Value* changed = message.objectAt("changed"))
        {
            for (size_t i = 0; i < changed->keys.size() && i < changed->items.size(); i++)
                snapshot_.set(changed->keys[i], changed->items[i]);
            rev_ = rev;
        }
    }
    else if (t == "done" || t == "put-done")
    {
        Done done;
        done.ok = message.boolAt("ok").value_or(false);
        done.error = text(message, "error");
        done.path = text(message, "path");
        done_[number(message, "id")] = std::move(done);
    }
    else if (t == "bytes")
    {
        const uint64_t id = number(message, "id");
        if (message.stringAt("error"))
        {
            Done done;
            done.error = text(message, "error");
            done_[id] = std::move(done);
            getting_.erase(id);
            return;
        }
        std::vector<uint8_t> data;
        plugin::base64Decode(text(message, "data"), data);
        auto& bytes = getting_[id];
        bytes.insert(bytes.end(), data.begin(), data.end());
        if (message.boolAt("last").value_or(false))
        {
            Done done;
            done.ok = true;
            done.bytes = std::move(bytes);
            done_[id] = std::move(done);
            getting_.erase(id);
        }
    }
}

uint64_t SeatClient::act(const std::string& name, const std::string& value)
{
    const uint64_t id = nextId_++;
    json::Value message = json::Value::object();
    message.set("t", json::Value::of("act")).set("id", json::Value::of(id)).set("name", json::Value::of(name))
        .set("value", json::Value::of(value));
    send(message);
    return id;
}

uint64_t SeatClient::get(const std::string& key)
{
    const uint64_t id = nextId_++;
    json::Value message = json::Value::object();
    message.set("t", json::Value::of("get")).set("id", json::Value::of(id)).set("key", json::Value::of(key))
        .set("from", json::Value::of(0));
    send(message);
    return id;
}

uint64_t SeatClient::put(const std::string& name, const std::vector<uint8_t>& bytes)
{
    const uint64_t id = nextId_++;
    size_t from = 0;
    do
    {
        const size_t count = std::min(wire::CHUNK_BYTES, bytes.size() - from);
        json::Value message = json::Value::object();
        message.set("t", json::Value::of("put")).set("id", json::Value::of(id)).set("name", json::Value::of(name))
            .set("size", json::Value::of((uint64_t)bytes.size())).set("from", json::Value::of((uint64_t)from))
            .set("data", json::Value::of(plugin::base64Encode(std::vector<uint8_t>(bytes.begin() + (std::ptrdiff_t)from,
                                                                                    bytes.begin() + (std::ptrdiff_t)(from + count)))))
            .set("last", json::Value::of(from + count >= bytes.size()));
        send(message);
        from += count;
    } while (from < bytes.size());
    return id;
}

std::optional<SeatClient::Done> SeatClient::take(uint64_t id)
{
    auto it = done_.find(id);
    if (it == done_.end()) return std::nullopt;
    Done done = std::move(it->second);
    done_.erase(it);
    return done;
}
} // namespace ragtime::client
