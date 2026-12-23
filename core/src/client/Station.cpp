#include "ragtime/client/Station.h"
#include "ragtime/client/View.h"
#include "Json.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <utility>

#include "ragtime/picture/Picture.h"
#include "ragtime/protocol/Fields.h"

namespace ragtime::client
{
namespace
{
std::string checkedCall(const std::string& value)
{
    auto call = protocol::normalCallsign(value);
    if (call.empty()) throw std::invalid_argument("Enter a callsign of 1–10 letters, digits, / or -");
    return call;
}
} // namespace

Station::Station(const std::string& call, const std::string& locator,
                 const std::string& directory, uint64_t now, const Options& options)
    : link_({checkedCall(call), true, false, link::HostLink::RAGCHEW_IDLE_TIMEOUT_S}), broadcast_(link_),
      stations_(), seals_(link_, broadcast_), broadcastFiles_(link_, broadcast_, seals_), session_(link_),
      fileTraffic_(sessionFiles_, fileHistory_), directory_(directory), now_(now)
{
    if (directory.empty()) throw std::invalid_argument("An app-private storage directory is required");
    std::filesystem::create_directories(directory_);
    std::ifstream(directory_ + "/number") >> savedNumber_;
    if (savedNumber_ > 0xffffff) savedNumber_ = 0;
    broadcast_.setSettings({link_.settings().callsign, locator, true, options.program, false,
                           protocol::TAKES_TEXT | protocol::TAKES_STATUS | protocol::TAKES_SEALS | protocol::TAKES_PINGS |
                           protocol::TAKES_SESSION_FILES | protocol::TAKES_BROADCAST_FILES, {}}, savedNumber_);
    broadcastLog_.setPath(directory_ + "/broadcast.log");
    broadcast_.setLog(&broadcastLog_, now);
    session_.setSettings({link_.settings().callsign, locator, true, options.program,
                         protocol::TAKES_TEXT | protocol::TAKES_STATUS | protocol::TAKES_SESSION_FILES, {}});
    sessionLog_.setFolder(directory_ + "/sessions");
    session_.setLog(&sessionLog_);
    session_.setTraffic(&fileTraffic_);
    loadFileState(now);
    loadGear();
    // Pictures up to 64 KB come without asking, from anyone, and show as
    // they come, as on the desktop.
    if (options.pictures)
    {
        sessionFiles_.setAutoPictures(directory_ + "/received", picture::AUTO_PICTURE_BYTES);
        broadcastFiles_.setAutoPictures(directory_ + "/received", picture::AUTO_PICTURE_BYTES);
    }
    broadcastFiles_.setPartsFolder(directory_ + "/broadcast-parts", now);
    stations_.setMyCallsign(link_.settings().callsign);
    stations_.setHome(locator);
    // Match desktop's default: unsealed outgoing chat, incoming seals repaired.
    seals_.setSealText(false);
    broadcast_.onItems([this](const auto& records, uint64_t burst, const auto& mode, uint64_t at) {
        seals_.going(records, burst, mode, at);
    });
}
Station::~Station()
{
    // Destructors must not allow filesystem failures to cross JNI.
    try {
        disconnected(now_); sessionFiles_.stopAll("Ragtime was closed");
        fileTraffic_.update(now_); collectFiles(now_); saveFileState();
        broadcastFiles_.saveParts(now_); broadcast_.closeLog(now_); saveNumber();
    } catch (...) {}
}
void Station::connected(uint64_t now) { now_ = now; link_.commandUp(now); events(now); }
void Station::disconnected(uint64_t now)
{
    now_ = now;
    link_.commandDown(now);
    session_.dataPort(false, now);
    events(now);
    link_.takeCommandOutput();
    link_.takeKissOutput();
    session_.takeDataOutput(now);
    saveNumber();
}
void Station::dataPort(bool up, uint64_t now) { now_ = now; session_.dataPort(up, now); events(now); }
void Station::receive(int port, const std::vector<uint8_t>& bytes, uint64_t now)
{
    now_ = now;
    if (port == 0) link_.kissBytes(bytes.data(), bytes.size(), now);
    else if (port == 1) link_.commandBytes((const char*)bytes.data(), bytes.size(), now);
    else if (port == 2)
    {
        link_.sessionHeard(now);
        for (const auto& record : session_.dataBytes(bytes.data(), bytes.size(), now)) stations_.onRecord(record, now);
    }
    else throw std::invalid_argument("Unknown host port");
    events(now);
}
std::vector<uint8_t> Station::output(int port, uint64_t now)
{
    if (port == 0) return link_.takeKissOutput();
    if (port == 1) { auto text = link_.takeCommandOutput(); return {text.begin(), text.end()}; }
    if (port == 2) return session_.takeDataOutput(now);
    throw std::invalid_argument("Unknown host port");
}
void Station::events(uint64_t now)
{
    for (const auto& event : link_.takeEvents())
    {
        session_.onEvent(event, now);
        seals_.onEvent(event, now);
        broadcastFiles_.onEvent(event, now);
        using Type = link::HostLink::Event::Type;
        if (event.type == Type::ModesChanged) hostModes();
        if (event.type == Type::HeardFrom) stations_.heard(event.text, now, event.snr);
        if (event.type == Type::SessionSnr) stations_.heard(event.peer, now, event.snr);
        for (const auto& record : broadcast_.onEvent(event, now))
        {
            stations_.onRecord(record, now);
            if (event.type == Type::Heard && event.handRef) stations_.heard(record.header.callsign, now, event.handRef->snr);
            seals_.onRecord(record, now);
            broadcastFiles_.onRecord(record, now);
        }
        for (const auto& hand : broadcast_.takeHandCheckIns())
        {
            stations_.handCheckIn(hand.call, hand.locator, hand.acceptsSessions, hand.automatic, now);
            stations_.heard(hand.call, now, hand.snr);
        }
    }
    for (auto rebuilt = seals_.takeRebuilt(); !rebuilt.empty(); rebuilt = seals_.takeRebuilt())
        for (const auto& record : rebuilt) {
            broadcast_.onRebuilt(record, now); stations_.onRecord(record, now);
            seals_.onRecord(record, now); broadcastFiles_.onRecord(record, now);
        }
    for (const auto& event : session_.takeEvents())
    {
        using Type = session::SessionChat::Event::Type;
        if (event.type == Type::Calling) stations_.setPartner(event.peer, false, now);
        if (event.type == Type::Started)
        {
            sessionFileLines_.clear(); // the log just read has them
            stations_.setPartner(event.peer, true, now);
            broadcast_.announce(protocol::Status::State::Qrl, event.peer, broadcastMode(), now);
        }
        if (event.type == Type::Ended)
        {
            stations_.setPartner("", false, now);
            broadcast_.announce(protocol::Status::State::Qrv, "", broadcastMode(), now);
        }
    }
    fileTraffic_.setMode(broadcast::findMode(link_.modes(), session_.mode()));
    fileTraffic_.setCuts(link_.data2g());
    updateGear(now);
    collectFiles(now); saveFileState(); saveNumber();
}
void Station::tick(uint64_t now)
{
    now_ = now;
    link_.tick(now); broadcast_.tick(now); session_.tick(now); seals_.tick(now);
    broadcastFiles_.tick(now); fileTraffic_.tick(now); events(now);
}
bool Station::action(const std::string& name, const std::string& value, uint64_t now)
{
    now_ = now;
    bool ok = false;
    if (name.compare(0, 5, "file-") == 0 || name.compare(0, 8, "picture-") == 0 || name.compare(0, 6, "voice-") == 0) ok = fileAction(name, value, now);
    else if (name == "gear" || name.compare(0, 5, "gear-") == 0) ok = gearAction(name, value);
    else if (name == "broadcast") ok = link_.groupOpen() && !broadcast_.send(value, broadcastMode(), now).empty();
    else if (name == "session") ok = session_.send(value, now) != 0;
    else if (name == "call") ok = session_.call(checkedCall(value), now);
    else if (name == "leave") ok = session_.leave(now);
    else if (name == "abort") ok = session_.leaveNow(now);
    else if (name == "pause") { link_.setPaused(value == "true", now); session_.setPaused(value == "true", now); ok = true; }
    else if (name == "narrow") { link_.setNarrow(value == "true", now); ok = true; }
    else if (name == "checkin") ok = link_.groupOpen() && broadcast_.checkIn(broadcastMode(), now);
    else throw std::invalid_argument("Unknown action");
    events(now);
    return ok;
}
std::vector<uint8_t> Station::pictureBytes(const std::string& key, uint64_t) const
{
    std::vector<uint8_t> out;
    if (key.size() < 3 || key[1] != ':') return out;
    if (key[0] == 'p')
    {
        // A finished picture: only ever a file of this station's own.
        const auto base = std::filesystem::weakly_canonical(directory_);
        const auto path = std::filesystem::weakly_canonical(files::pathFromUtf8(key.substr(2)));
        const auto relative = path.lexically_relative(base);
        if (relative.empty() || *relative.begin() == ".." || !std::filesystem::is_regular_file(path)) return out;
        if (std::filesystem::file_size(path) > picture::MAX_PICTURE_BYTES) return out;
        std::ifstream in(path, std::ios::binary);
        out.assign(std::istreambuf_iterator<char>(in), {});
        return out;
    }
    return livePictureBytes(sessionFiles_, broadcastFiles_, key);
}
void Station::saveNumber()
{
    if (savedNumber_ == broadcast_.newestItem()) return;
    // Reserve numbering before output is taken: a restart cannot reuse an aired item.
    auto temporary = directory_ + "/number.tmp";
    std::ofstream out(temporary, std::ios::trunc);
    out << broadcast_.newestItem() << '\n';
    out.close();
    if (!out) throw std::runtime_error("Cannot save broadcast numbering");
    std::filesystem::rename(temporary, directory_ + "/number");
    savedNumber_ = broadcast_.newestItem();
}
std::string Station::snapshot(uint64_t now) const
{
    return client::snapshot({link_, broadcast_, session_, stations_, sessionFiles_, broadcastFiles_, fileTraffic_,
                             fileHistory_, gearshift_, sessionFileLines_, autoWaiting(), nullptr}, now);
}

ragtime::json::Value Station::deskState(const std::vector<std::string>& sections, uint64_t now) const
{
    return client::deskState({link_, broadcast_, session_, stations_, sessionFiles_, broadcastFiles_, fileTraffic_,
                              fileHistory_, gearshift_, sessionFileLines_, autoWaiting(), nullptr},
                             sections, broadcast_.settings().callsign, broadcast_.settings().locator, now);
}
} // namespace ragtime::client
