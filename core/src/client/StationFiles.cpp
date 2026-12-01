#include "ragtime/client/Station.h"
#include "ragtime/client/View.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <stdexcept>

namespace ragtime::client {
namespace {
void atomicText(const std::string& path, const std::string& text) {
    std::ofstream out(path + ".tmp", std::ios::binary | std::ios::trunc);
    out.write(text.data(), (std::streamsize)text.size()); out.close();
    if (!out) throw std::runtime_error("Cannot save file transfer history");
    std::filesystem::rename(path + ".tmp", path);
}
}

void Station::loadFileState(uint64_t now) {
    std::ifstream in(directory_ + "/files.log", std::ios::binary);
    if (in) {
        std::string text((std::istreambuf_iterator<char>(in)), {});
        std::vector<files::KeptPart> kept;
        if (!files::loadFilesText(text, fileHistory_, kept, &fileLogOther_))
            throw std::runtime_error("Cannot read file transfer history");
        sessionFiles_.restoreKept(kept, now);
    }
    std::filesystem::create_directories(directory_ + "/received");
    std::ifstream chainFile(directory_ + "/seal-chain");
    broadcast::Seals::Chain chain;
    unsigned number = 0, byte = 0;
    if (chainFile >> number && number <= 65535) {
        chain.number = (uint16_t)number;
        for (auto& b : chain.digest) { if (!(chainFile >> byte) || byte > 255) return; b = (uint8_t)byte; }
        seals_.setChain(link_.settings().callsign, chain);
    }
}

void Station::saveFileState() {
    const auto text = files::saveFilesText(fileHistory_, sessionFiles_.keptParts(), fileLogOther_);
    const auto chain = seals_.chain();
    std::ostringstream seal;
    seal << chain.number;
    for (auto b : chain.digest) seal << ' ' << (unsigned)b;
    const auto signature = text + '\0' + seal.str();
    if (signature == savedFileState_) return;
    atomicText(directory_ + "/files.log", text);
    atomicText(directory_ + "/seal-chain", seal.str());
    savedFileState_ = signature;
}

void Station::collectFiles(uint64_t now) {
    for (const auto& e : fileTraffic_.takeEvents()) {
        if (e.type != files::FileTraffic::Event::Type::Finished) continue;
        const auto& f = e.finished;
        session::Message line;
        line.kind = session::Message::Kind::File; line.ours = f.outgoing;
        line.from = f.outgoing ? link_.settings().callsign : f.peer;
        line.atMs = f.atMs; line.text = f.name + ": " + files::resultLabel(f);
        line.path = f.path; line.checked = files::checkedWhole(f) && !e.partKept;
        line.picture = f.picture; line.voice = f.voice;
        sessionLog_.file(f.peer, line);
        // Above every id SessionChat gives out, so the list's keys stay unique.
        line.id = (uint64_t(1) << 62) + sessionFileLines_.size();
        if (f.peer == session_.peer()) sessionFileLines_.push_back(line);
    }
    for (const auto& e : broadcastFiles_.takeEvents()) {
        broadcast::BroadcastFile f;
        if (!broadcastFiles_.find(e.id, now, f)) continue;
        using Type = broadcast::BroadcastFiles::Event::Type;
        if (e.type == Type::Announced || e.type == Type::Sending)
            broadcast_.addFile(f.id, f.outgoing, f.from, f.name, now);
        else if (e.type == Type::Saved)
            broadcast_.fileEnded(f.id, "Saved", f.path, f.picture, f.voice);
        else if (e.type == Type::Ended)
            broadcast_.fileEnded(f.id, broadcast::stateLabel(f.state), f.outgoing ? f.path : std::string(), f.picture, f.voice);
        else broadcast_.fileChanged();
    }
    for (auto& f : broadcastFiles_.takeFinished()) fileHistory_.add(std::move(f));
}

bool Station::fileAction(const std::string& action, const std::string& value, uint64_t now) {
    std::string error;
    // picture-*: the file is an inline picture's codestream (kind 0x01);
    // voice-*: a voice message, a .sot file (kind 0x03).
    const bool picture = action == "picture-broadcast" || action == "picture-offer";
    const bool voice = action == "voice-broadcast" || action == "voice-offer";
    const bool offer = action == "file-offer" || action == "picture-offer" || action == "voice-offer";
    if (action == "file-broadcast" || offer || picture || voice) {
        std::string path = value, peer;
        if (offer) {
            auto split = value.find('\0');
            if (split == std::string::npos) throw std::invalid_argument("Missing file recipient");
            peer = value.substr(0, split); path = value.substr(split + 1);
            if (session_.phase() != session::SessionChat::Phase::Connected || session_.peer() != peer)
                throw std::runtime_error("Call the selected station before sending a file");
        } else if (!link_.groupOpen()) return false;
        const auto base = std::filesystem::weakly_canonical(directory_);
        const auto source = std::filesystem::weakly_canonical(files::pathFromUtf8(path));
        const auto relative = source.lexically_relative(base);
        if (relative.empty() || *relative.begin() == ".." || !std::filesystem::is_regular_file(source))
            throw std::invalid_argument("Choose an app-private imported file");
        auto id = offer ? sessionFiles_.offer(peer, path, now, error, picture, voice)
                        : broadcastFiles_.send(path, broadcastMode(), now, error, picture, voice);
        if (!id && !error.empty()) throw std::runtime_error(error);
        fileTraffic_.update(now);
        return id != 0;
    }
    FileEngines engines{sessionFiles_, broadcastFiles_, fileHistory_, fileTraffic_, session_, directory_ + "/received"};
    const bool ok = keyedFileAction(engines, action, value, now, error);
    if (!ok && !error.empty()) throw std::runtime_error(error);
    return ok;
}
} // namespace ragtime::client
