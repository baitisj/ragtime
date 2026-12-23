#include "ragtime/client/View.h"
#include "Json.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

#include "ragtime/files/FileRows.h"
#include "ragtime/radio/Bands.h"
#include "ragtime/radio/HotFrequencies.h"

namespace ragtime::client
{
std::string snapshot(const Engines& e, uint64_t now)
{
    std::ostringstream out;
    out << "{\"ready\":" << json::boolean(e.link.groupOpen()) << ",\"ptt\":" << json::boolean(e.link.ptt())
        << ",\"busy\":" << json::boolean(e.link.busy()) << ",\"paused\":" << json::boolean(e.link.paused())
        << ",\"narrow\":" << json::boolean(e.link.settings().narrow) << ",\"dataUp\":" << json::boolean(e.session.dataUp())
        << ",\"mode\":" << json::quoted(e.link.lastDataMode().empty() ? e.link.groupMode() : e.link.lastDataMode())
        << ",\"channel\":" << json::quoted(link::channelLine(e.link)) << ",\"peer\":" << json::quoted(e.session.peer())
        << ",\"active\":" << json::boolean(e.session.active()) << ",\"phase\":" << (int)e.session.phase()
        << ",\"incoming\":" << json::boolean(e.session.incoming())
        << ",\"sessionStatus\":" << json::quoted(e.session.strip(now).text) << ",\"broadcast\":[";
    bool first = true;
    for (const auto& m : e.broadcast.messages())
    {
        if (!first) out << ',';
        first = false;
        std::string text = m.text;
        if (m.kind == broadcast::Message::Kind::Ping) text = broadcast::pingLine(m);
        if (m.kind == broadcast::Message::Kind::RollCall) text = broadcast::rollCallLine(m);
        // A file's card: still with the file engine (its key, for a picture's
        // bytes as they come), or a line from the log (its path).
        std::string file;
        bool isPicture = m.picture;
        bool isVoice = m.voice;
        broadcast::BroadcastFile live;
        if (m.kind == broadcast::Message::Kind::File && m.file != 0 && e.broadcastFiles.find(m.file, now, live))
        {
            file = "b:" + std::to_string(m.file);
            isPicture = live.picture;
            isVoice = live.voice;
        }
        out << "{\"id\":" << m.id << ",\"from\":" << json::quoted(m.from) << ",\"text\":" << json::quoted(text)
            << ",\"to\":" << json::quoted(m.to) << ",\"ours\":" << json::boolean(m.ours) << ",\"time\":" << m.atMs
            << ",\"state\":" << json::quoted(m.kind == broadcast::Message::Kind::File ? m.outcome : broadcast::stateLabel(m.state)) << ",\"kind\":" << (int)m.kind
            << ",\"file\":" << json::quoted(file) << ",\"path\":" << json::quoted(m.path) << ",\"picture\":" << json::boolean(isPicture)
            << ",\"voice\":" << json::boolean(isVoice) << ",\"plain\":" << json::boolean(m.plain) << '}';
    }
    out << "],\"session\":["; first = true;
    auto sessionRow = [&](const session::Message& m, const std::string& file) {
        if (!first) out << ',';
        first = false;
        out << "{\"id\":" << m.id << ",\"from\":" << json::quoted(m.from) << ",\"text\":" << json::quoted(m.text)
            << ",\"ours\":" << json::boolean(m.ours) << ",\"time\":" << m.atMs
            << ",\"state\":" << json::quoted(m.kind == session::Message::Kind::File ? std::string() : session::stateLabel(m.state))
            << ",\"kind\":" << (int)m.kind << ",\"past\":" << json::boolean(m.past)
            << ",\"file\":" << json::quoted(file) << ",\"path\":" << json::quoted(m.path) << ",\"picture\":" << json::boolean(m.picture)
            << ",\"voice\":" << json::boolean(m.voice) << ",\"plain\":" << json::boolean(m.plain) << '}';
    };
    // This ragchew's files go in among its lines, by time: the finished
    // ones, and the pictures still coming or going, which show as they do.
    std::vector<std::pair<session::Message, std::string>> lines;
    for (const auto& line : e.sessionFileLines) lines.push_back({line, std::string()});
    for (const auto& r : e.fileTraffic.rows(now))
    {
        const auto* t = e.sessionFiles.transfer(r.id);
        if (t == nullptr || !t->picture || r.look == files::FileRow::Look::Kept || r.peer != e.session.peer()) continue;
        session::Message line;
        line.id = (uint64_t(1) << 61) + r.id;
        line.kind = session::Message::Kind::File;
        line.ours = r.outgoing;
        line.from = r.outgoing ? e.link.settings().callsign : r.peer;
        line.atMs = r.atMs;
        line.text = r.name + ": " + r.state;
        line.picture = true;
        lines.push_back({line, "s:" + std::to_string(r.id)});
    }
    std::stable_sort(lines.begin(), lines.end(), [](const auto& a, const auto& b) { return a.first.atMs < b.first.atMs; });
    auto file = lines.begin();
    for (const auto& m : e.session.messages())
    {
        for (; file != lines.end() && file->first.atMs < m.atMs; ++file) sessionRow(file->first, file->second);
        sessionRow(m, std::string());
    }
    for (; file != lines.end(); ++file) sessionRow(file->first, file->second);
    out << "],\"stations\":["; first = true;
    for (const auto* s : e.stations.sorted(broadcast::Column::Heard, true, now))
    {
        if (!first) out << ',';
        first = false;
        out << "{\"call\":" << json::quoted(s->call) << ",\"where\":" << json::quoted(e.stations.whereLine(*s))
            << ",\"status\":" << json::quoted(e.stations.cell(*s, broadcast::Column::Status, now))
            << ",\"heard\":" << json::quoted(broadcast::heardAgo(s->lastHeardMs, now))
            << ",\"snr\":" << json::quoted(e.stations.cell(*s, broadcast::Column::Snr, now)) << '}';
    }
    return out.str() + "],\"files\":" + fileSnapshot(e, now) + ",\"gear\":" + gearSnapshot(e.gearshift, e.autoWaiting)
           + (e.rig != nullptr ? ",\"rig\":" + rigSnapshot(*e.rig) : std::string())
           + (e.hot != nullptr ? ",\"hot\":" + hotSnapshot(*e.hot) : std::string()) + "}";
}

std::string hotSnapshot(const std::string& text)
{
    const radio::HotFrequencyList list = radio::parseHotFrequencies(text);
    std::ostringstream out;
    out << "{\"entries\":[";
    bool first = true;
    for (const radio::HotFrequency& f : list.entries)
    {
        if (!first) out << ',';
        first = false;
        out << "{\"hz\":" << f.hz << ",\"band\":" << json::quoted(radio::bandOf(f.hz))
            << ",\"width\":" << json::quoted(radio::hotWidthLabel(f.width)) << ",\"note\":" << json::quoted(f.note) << '}';
    }
    out << "],\"problems\":[";
    first = true;
    for (const std::string& problem : list.problems)
    {
        if (!first) out << ',';
        first = false;
        out << json::quoted(problem);
    }
    out << "],\"text\":" << json::quoted(text) << '}';
    return out.str();
}

std::optional<QsyAsk> qsyAsk(const std::string& value)
{
    const size_t space = value.find(' ');
    const std::string digits = value.substr(0, space);
    if (digits.empty() || digits.size() > 9 || digits.find_first_not_of("0123456789") != std::string::npos)
        return std::nullopt;
    QsyAsk ask;
    ask.hz = std::stoull(digits);
    if (ask.hz < 100000 || ask.hz > 500000000) return std::nullopt;
    if (space != std::string::npos)
    {
        const std::optional<radio::HotWidth> width = radio::parseHotWidth(value.substr(space + 1));
        if (!width) return std::nullopt;
        ask.narrow = *width == radio::HotWidth::Narrow;
    }
    return ask;
}

std::string rigSnapshot(const Rig& rig)
{
    std::ostringstream out;
    out << "{\"dial\":" << rig.dialHz << ",\"band\":" << json::quoted(rig.dialHz ? radio::bandOf(rig.dialHz) : std::string())
        << ",\"canTune\":" << json::boolean(rig.canTune) << ",\"hasTuner\":" << json::boolean(rig.hasTuner)
        << ",\"tunerRefusal\":" << json::quoted(rig.tunerRefusal) << ",\"receiveOnly\":" << json::boolean(rig.receiveOnly)
        << ",\"receiveOnlyWhy\":" << json::quoted(rig.receiveOnlyWhy) << ",\"swrTripped\":" << json::boolean(rig.swrTripped)
        << ",\"swrTrip\":" << json::quoted(rig.swrTrip) << ",\"swr\":";
    if (rig.swr)
        out << std::round(*rig.swr * 10) / 10;
    else
        out << "null";
    out << ",\"autoAlc\":" << json::boolean(rig.autoAlc) << ",\"txLevel\":";
    if (rig.txLevelDb)
        out << std::round(*rig.txLevelDb * 10) / 10;
    else
        out << "null";
    out << '}';
    return out.str();
}

std::string fileSnapshot(const Engines& e, uint64_t now)
{
    std::ostringstream out;
    out << '[';
    bool first = true;
    auto add = [&](const std::string& key, const std::string& via, const std::string& name,
                   const std::string& peer, const std::string& state, const std::string& path,
                   uint64_t size, uint64_t done, uint64_t at, bool ours, bool live, bool checked,
                   bool receive, bool decline, bool cancel, bool resume, bool forget, const std::string& error,
                   bool picture, bool voice) {
        if (!first) out << ',';
        first = false;
        out << "{\"key\":" << json::quoted(key) << ",\"via\":" << json::quoted(via) << ",\"name\":" << json::quoted(name)
            << ",\"peer\":" << json::quoted(peer) << ",\"state\":" << json::quoted(state) << ",\"path\":" << json::quoted(path)
            << ",\"size\":" << size << ",\"done\":" << done << ",\"time\":" << at
            << ",\"ours\":" << json::boolean(ours) << ",\"live\":" << json::boolean(live) << ",\"checked\":" << json::boolean(checked)
            << ",\"receive\":" << json::boolean(receive) << ",\"decline\":" << json::boolean(decline) << ",\"cancel\":" << json::boolean(cancel)
            << ",\"resume\":" << json::boolean(resume) << ",\"forget\":" << json::boolean(forget) << ",\"error\":" << json::quoted(error)
            << ",\"picture\":" << json::boolean(picture) << ",\"voice\":" << json::boolean(voice) << '}';
    };
    for (const auto& r : e.fileTraffic.rows(now)) {
        const auto* t = e.sessionFiles.transfer(r.id);
        const bool kept = r.look == files::FileRow::Look::Kept;
        const bool asking = !kept && t && t->state == files::FileTransfer::State::Asking;
        add(std::string(kept ? "k:" : "s:") + std::to_string(r.id), "Session", r.name, r.peer, r.state,
            "", r.size, r.done, r.atMs, r.outgoing, !kept, false, asking, asking, !kept,
            kept && r.outgoing && e.session.peer() == r.peer && e.session.phase() == session::SessionChat::Phase::Connected,
            kept, t ? t->error : std::string(), t != nullptr && t->picture, t != nullptr && t->voice);
    }
    for (const auto& r : e.broadcastFiles.rows(now)) {
        broadcast::BroadcastFile f;
        if (!e.broadcastFiles.find(r.id, now, f)) continue;
        using S = broadcast::BroadcastFile::State;
        const bool receive = !f.outgoing && (f.state == S::Heard || f.state == S::Incomplete);
        add("b:" + std::to_string(r.id), "Broadcast", r.name, r.peer, r.state, "", r.size, r.done,
            r.atMs, r.outgoing, true, f.complete, receive, receive,
            f.outgoing || f.state == S::Receiving, false, false, f.error, f.picture, f.voice);
    }
    for (const auto& f : e.fileHistory.entries()) {
        const bool saved = f.result == files::FinishedFile::Result::Saved;
        const bool sent = f.result == files::FinishedFile::Result::Sent;
        add("h:" + std::to_string(f.id), f.via == files::Via::Session ? "Session" : "Broadcast",
            f.name, f.peer, files::resultLabel(f), saved || sent ? f.path : std::string(), f.size,
            saved || sent ? f.size : 0, f.atMs, f.outgoing, false,
            files::checkedWhole(f) || (f.via == files::Via::Broadcast && saved),
            false, false, false, false, true, f.reason, f.picture, f.voice);
    }
    return out.str() + ']';
}

std::string gearSnapshot(const gearbox::Gearshift& gearshift, bool autoWaiting)
{
    std::ostringstream out;
    // No gear is in effect while Auto waits to hear a station.
    const std::optional<gearbox::Gear> current = autoWaiting ? std::nullopt : gearshift.current();
    const std::optional<double> snr = gearshift.pathSnr();
    out << "{\"auto\":" << json::boolean(gearshift.isAuto()) << ",\"waiting\":" << json::boolean(autoWaiting && !gearshift.ladder().empty()) << ",\"path\":" << json::quoted(gearbox::pathKey(gearshift.path()))
        << ",\"pathLabel\":" << json::quoted(gearbox::pathLabel(gearshift.path()))
        << ",\"hostThresholds\":" << json::boolean(gearshift.hostThresholds())
        << ",\"mode\":" << json::quoted(current ? current->mode : std::string())
        << ",\"label\":" << json::quoted(current ? gearbox::gearLabel(*current) : std::string())
        << ",\"speed\":" << json::quoted(current ? gearbox::formatSpeed(current->bitsPerSecond) : std::string())
        << ",\"bps\":" << (current ? std::lround(current->bitsPerSecond) : 0L)
        << ",\"snr\":" << json::quoted(snr ? gearbox::formatDb(*snr) : std::string())
        << ",\"snrFrom\":" << json::quoted(gearshift.snrFrom()) << ",\"snrBursts\":" << gearshift.snrBursts()
        << ",\"paths\":[";
    bool first = true;
    for (gearbox::Path path : gearbox::ALL_PATHS)
    {
        if (!first) out << ',';
        first = false;
        out << "{\"key\":" << json::quoted(gearbox::pathKey(path)) << ",\"label\":" << json::quoted(gearbox::pathLabel(path)) << '}';
    }
    out << "],\"ladder\":[";
    first = true;
    for (const gearbox::Gear& gear : gearshift.ladder())
    {
        if (!first) out << ',';
        first = false;
        // How far short the weakest path is for this gear, with Auto's margin.
        const double shortBy = snr ? gearbox::dbShort(gear.threshold, *snr) : 0.0;
        out << "{\"mode\":" << json::quoted(gear.mode) << ",\"label\":" << json::quoted(gearbox::gearLabel(gear))
            << ",\"speed\":" << json::quoted(gearbox::formatSpeed(gear.bitsPerSecond))
            << ",\"needs\":" << json::quoted(gearbox::formatDb(gear.threshold))
            << ",\"perKb\":" << json::quoted(gearbox::formatDuration(gearbox::secondsPerKilobyte(gear.bitsPerSecond)))
            << ",\"width\":" << gear.widthHz
            << ",\"short\":" << json::quoted(shortBy > 0.0 ? gearbox::formatDb(shortBy) : std::string())
            << ",\"current\":" << json::boolean(current && current->mode == gear.mode) << '}';
    }
    out << "]}";
    return out.str();
}

namespace
{
ragtime::json::Value orNull(std::optional<double> v, double scale = 10.0)
{
    return v ? ragtime::json::Value::of(std::round(*v * scale) / scale) : ragtime::json::Value::null();
}

ragtime::json::Value hzOrNull(uint64_t hz) { return hz != 0 ? ragtime::json::Value::of(hz) : ragtime::json::Value::null(); }

ragtime::json::Value seconds(uint64_t ms) { return ms != 0 ? ragtime::json::Value::of(ms / 1000) : ragtime::json::Value::null(); }
} // namespace

ragtime::json::Value deskState(const Engines& e, const std::vector<std::string>& sections, const std::string& call,
                      const std::string& locator, uint64_t now)
{
    ragtime::json::Value out = ragtime::json::Value::object();
    for (const std::string& section : sections)
    {
        ragtime::json::Value v = ragtime::json::Value::object();
        if (section == "station")
        {
            v.set("call", ragtime::json::Value::of(call));
            v.set("locator", ragtime::json::Value::of(locator));
        }
        else if (section == "link")
        {
            v.set("ready", ragtime::json::Value::of(e.link.groupOpen()));
            v.set("transmitting", ragtime::json::Value::of(e.link.ptt()));
            v.set("busy", ragtime::json::Value::of(e.link.busy()));
            v.set("paused", ragtime::json::Value::of(e.link.paused()));
            v.set("narrow", ragtime::json::Value::of(e.link.settings().narrow));
            v.set("mode", ragtime::json::Value::of(e.link.lastDataMode().empty() ? e.link.groupMode() : e.link.lastDataMode()));
        }
        else if (section == "rig")
        {
            if (e.rig == nullptr)
            {
                out.set(section, ragtime::json::Value::null());
                continue;
            }
            const Rig& r = *e.rig;
            v.set("dial_hz", hzOrNull(r.dialHz));
            v.set("band", ragtime::json::Value::of(r.dialHz ? radio::bandOf(r.dialHz) : std::string()));
            v.set("receive_only", ragtime::json::Value::of(r.receiveOnly));
            v.set("receive_only_why", ragtime::json::Value::of(r.receiveOnlyWhy));
            v.set("swr_tripped", ragtime::json::Value::of(r.swrTripped));
            v.set("swr", orNull(r.swr));
            v.set("auto_alc", ragtime::json::Value::of(r.autoAlc));
            v.set("tx_level_db", orNull(r.txLevelDb));
            v.set("has_tuner", ragtime::json::Value::of(r.hasTuner));
        }
        else if (section == "gear")
        {
            const std::optional<gearbox::Gear> current = e.autoWaiting ? std::nullopt : e.gearshift.current();
            v.set("auto", ragtime::json::Value::of(e.gearshift.isAuto()));
            v.set("mode", ragtime::json::Value::of(current ? current->mode : std::string()));
            v.set("name", ragtime::json::Value::of(current ? current->name : std::string()));
            v.set("bps", ragtime::json::Value::of(current ? (int64_t)std::lround(current->bitsPerSecond) : (int64_t)0));
            v.set("path_snr_db", orNull(e.gearshift.pathSnr()));
            v.set("snr_from", ragtime::json::Value::of(e.gearshift.snrFrom()));
        }
        else if (section == "stations")
        {
            ragtime::json::Value list = ragtime::json::Value::array();
            for (const auto* st : e.stations.sorted(broadcast::Column::Heard, true, now))
            {
                ragtime::json::Value one = ragtime::json::Value::object();
                one.set("call", ragtime::json::Value::of(st->call));
                one.set("heard_s", seconds(st->lastHeardMs));
                one.set("snr_db", orNull(st->snrDb));
                one.set("locator", ragtime::json::Value::of(st->locator));
                one.set("dial_hz", hzOrNull(st->dialHz));
                one.set("band", ragtime::json::Value::of(st->dialHz ? radio::bandOf(st->dialHz) : std::string()));
                list.push(std::move(one));
            }
            out.set(section, std::move(list));
            continue;
        }
        else if (section == "ragchew")
        {
            v.set("active", ragtime::json::Value::of(e.session.active()));
            v.set("peer", ragtime::json::Value::of(e.session.peer()));
            v.set("status", ragtime::json::Value::of(e.session.strip(now).text));
        }
        else continue;
        out.set(section, std::move(v));
    }
    return out;
}

std::vector<uint8_t> livePictureBytes(const files::SessionFiles& sessionFiles,
                                      const broadcast::BroadcastFiles& broadcastFiles, const std::string& key)
{
    std::vector<uint8_t> out;
    if (key.size() < 3 || key[1] != ':' || (key[0] != 's' && key[0] != 'b')) return out;
    size_t used = 0;
    uint64_t id = 0;
    try { id = std::stoull(key.substr(2), &used); } catch (const std::exception&) { return out; }
    if (used != key.size() - 2) return out;
    if (key[0] == 's') sessionFiles.pictureBytes(id, out);
    else broadcastFiles.pictureBytes(id, out);
    return out;
}

bool keyedFileAction(FileEngines& e, const std::string& action, const std::string& key, uint64_t now,
                     std::string& error)
{
    if (key.size() < 3 || key[1] != ':') throw std::invalid_argument("Invalid file reference");
    size_t used = 0;
    const auto id = std::stoull(key.substr(2), &used);
    if (used != key.size() - 2) throw std::invalid_argument("Invalid file reference");
    bool ok = false;
    if (key[0] == 's') {
        const auto* t = e.sessionFiles.transfer(id);
        if (!t) return false;
        if (action == "file-receive") {
            auto path = t->keptPath;
            if (path.empty()) path = files::utf8FromPath(files::freeSavePath(files::pathFromUtf8(e.receivedFolder), files::safeFileName(t->name)));
            ok = !path.empty() && e.sessionFiles.accept(id, path, error);
        } else if (action == "file-decline") ok = e.sessionFiles.decline(id);
        else if (action == "file-cancel") ok = e.sessionFiles.cancel(id);
    } else if (key[0] == 'b') {
        broadcast::BroadcastFile f;
        if (!e.broadcastFiles.find(id, now, f)) return false;
        if (action == "file-receive") {
            auto path = f.path;
            if (path.empty()) path = files::utf8FromPath(files::freeSavePath(files::pathFromUtf8(e.receivedFolder), files::safeFileName(f.name)));
            ok = !path.empty() && e.broadcastFiles.receive(id, path, now, error);
        } else if (action == "file-decline") ok = e.broadcastFiles.ignore(id);
        else if (action == "file-cancel") ok = f.outgoing ? e.broadcastFiles.cancel(id) : e.broadcastFiles.stop(id, now);
    } else if (key[0] == 'k') {
        if (action == "file-forget") ok = e.sessionFiles.deleteKept(id);
        else if (action == "file-resume") {
            for (const auto& p : e.sessionFiles.keptParts())
                if (p.id == id && p.outgoing && e.session.phase() == session::SessionChat::Phase::Connected && e.session.peer() == p.peer)
                    ok = e.sessionFiles.offer(p.peer, p.path, now, error) != 0;
        }
    } else if (key[0] == 'h' && action == "file-forget") ok = e.fileHistory.remove(id);
    e.fileTraffic.update(now);
    return ok;
}

bool gearAction(gearbox::Gearshift& gearshift, const std::string& action, const std::string& value)
{
    bool ok = false;
    if (action == "gear-auto")
    {
        gearshift.setAuto(value == "true");
        ok = true;
    }
    else if (action == "gear")
    {
        // By Data2G's name: a gear on the ladder. It turns Auto off.
        for (const gearbox::Gear& gear : gearshift.ladder())
        {
            if (gear.mode == value) ok = gearshift.selectMode(value);
        }
    }
    else if (action == "gear-path")
    {
        if (auto path = gearbox::pathFromKey(value))
        {
            gearshift.setPath(*path);
            ok = true;
        }
    }
    else throw std::invalid_argument("Unknown action");
    return ok;
}
} // namespace ragtime::client
