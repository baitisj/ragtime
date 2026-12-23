#include "ragtime/plugin/Link.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <utility>

#include "ragtime/globus/Globe.h"
#include "ragtime/plugin/Base64.h"
#include "ragtime/plugin/Room.h"
#include "ragtime/plugin/Rpc.h"
#include "ragtime/Version.h"
#include "ragtime/protocol/Fields.h"

namespace ragtime::plugin
{

namespace
{

json::Value obj()
{
    return json::Value::object();
}

uint64_t fnv1a(const std::vector<uint8_t>& bytes, const std::string& more)
{
    uint64_t h = 1469598103934665603ull;
    for (uint8_t b : bytes)
    {
        h ^= b;
        h *= 1099511628211ull;
    }
    for (char c : more)
    {
        h ^= (uint8_t)c;
        h *= 1099511628211ull;
    }
    return h;
}

bool validCall(const std::string& call)
{
    std::vector<uint8_t> packed;
    return !call.empty() && call.size() <= 10 && protocol::putCallsign(packed, call);
}

bool plainText(const std::string& s)
{
    for (char c : s)
    {
        unsigned char u = (unsigned char)c;
        if (u < 0x20 || u == 0x7F) return false;
    }
    return true;
}

size_t characters(const std::string& s)
{
    size_t n = 0;
    for (char c : s)
    {
        if (((unsigned char)c & 0xC0) != 0x80) n++;
    }
    return n;
}

} // namespace

Link::Link(Manifest manifest, Callbacks callbacks, Limits limits)
    : manifest_(std::move(manifest)), callbacks_(std::move(callbacks)), outbox_(limits)
{
    updateRoom();
}

void Link::write(const std::string& line)
{
    if (callbacks_.write) callbacks_.write(line);
}

void Link::notify(const std::string& method, const json::Value& params)
{
    write(notificationLine(method, params));
}

void Link::answer(const json::Value& id, const json::Value& result)
{
    write(resultLine(id, result));
}

void Link::refuse(const json::Value& id, int code, const std::string& message)
{
    write(errorLine(id, code, message));
}

uint64_t Link::request(const std::string& method, const json::Value& params)
{
    uint64_t id = nextRequest_++;
    pending_[id] = method;
    write(requestLine(json::Value::of(id), method, params));
    return id;
}

void Link::updateRoom()
{
    size_t broadcast = broadcastRoom(station_.call);
    size_t session = SESSION_ROOM;
    if (pluginMax_ > 0)
    {
        broadcast = std::min(broadcast, pluginMax_);
        session = std::min(session, pluginMax_);
    }
    maxBroadcast_ = broadcast;
    maxSession_ = session;
    outbox_.setRoom(broadcast, session);
}

json::Value Link::maxDataValue() const
{
    json::Value v = obj();
    v.set("broadcast", json::Value::of((uint64_t)maxBroadcast_));
    v.set("session", json::Value::of((uint64_t)maxSession_));
    return v;
}

void Link::setStation(const Station& station)
{
    bool changed = station.call != station_.call || station.locator != station_.locator
                   || station.reportLocator != station_.reportLocator;
    size_t oldBroadcast = maxBroadcast_;
    station_ = station;
    conditions_.callsign = station.call;
    updateRoom();
    if (!started_ || !changed) return;
    json::Value s = obj();
    s.set("call", json::Value::of(station_.call));
    s.set("locator", json::Value::of(station_.locator));
    s.set("report_locator", json::Value::of(station_.reportLocator));
    notify("station", s);
    if (maxBroadcast_ != oldBroadcast) notifyLimits();
}

void Link::notifyLimits()
{
    json::Value l = obj();
    l.set("max_data", maxDataValue());
    l.set("seals", json::Value::of(outbox_.seals()));
    l.set("hands", json::Value::of(outbox_.hands()));
    l.set("locator_override", json::Value::of(locatorOverride_));
    l.set("desk_read", json::Value::of(deskRead_));
    notify("limits", l);
}

void Link::setTheme(const Theme& theme, uint64_t nowMs)
{
    if (theme == theme_) return;
    theme_ = theme;
    if (!started_ || stopping_) return;
    json::Value t = obj();
    t.set("theme", themeValue(theme_));
    notify("theme.changed", t);
    // Everything painted was painted for the old theme.
    std::vector<std::pair<std::string, std::string>> layers;
    for (const auto& [key, lp] : paints_)
        if (tabs_.count(key.first) != 0 && lp.width > 0 && lp.height > 0) layers.push_back(key);
    for (const auto& [tab, layer] : layers)
    {
        const LayerPaint& lp = paints_[{tab, layer}];
        paint(tab, layer, lp.width, lp.height, lp.scale, nowMs);
    }
}

void Link::setSeals(bool may)
{
    may = may && manifest_.seals;
    if (may == outbox_.seals()) return;
    outbox_.setSeals(may);
    if (started_) notifyLimits();
}

void Link::setHands(bool may)
{
    may = may && manifest_.hands;
    if (may == outbox_.hands()) return;
    outbox_.setHands(may);
    if (started_) notifyLimits();
}

void Link::setLocatorOverride(bool may)
{
    may = may && manifest_.locator;
    if (may == locatorOverride_) return;
    locatorOverride_ = may;
    if (started_) notifyLimits();
}

void Link::setDeskRead(bool may)
{
    may = may && manifest_.deskRead;
    if (may == deskRead_) return;
    deskRead_ = may;
    if (started_) notifyLimits();
}

const std::vector<std::string>& deskSections()
{
    static const std::vector<std::string> sections = {"station", "link", "rig", "gear", "stations", "ragchew"};
    return sections;
}

namespace
{

// Milliseconds as seconds, rounded up to a tenth.
json::Value tenthsUp(uint64_t ms)
{
    return json::Value::of((double)((ms + 99) / 100) / 10.0);
}

} // namespace

json::Value Link::transportValue(uint64_t nowMs, bool forChange) const
{
    const Conditions& c = conditions_;
    bool hostUp = c.hostUp && !c.callsign.empty();
    Hold hold = !hostUp ? Hold::HostDown : c.held;
    if (hold == Hold::None && !outbox_.operatorPresent(nowMs)) hold = Hold::Away;

    json::Value v = obj();
    v.set("host", json::Value::of(hostUp ? "up" : "down"));
    json::Value b = obj();
    b.set("ready", json::Value::of(hold == Hold::None));
    if (hold != Hold::None) b.set("held", json::Value::of(holdName(hold)));
    if (!mode_.empty()) b.set("mode", json::Value::of(mode_));
    v.set("broadcast", b);
    json::Value s = obj();
    s.set("up", json::Value::of(c.sessionUp));
    if (c.sessionUp)
    {
        s.set("partner", json::Value::of(c.partner));
        s.set("ready", json::Value::of(hold == Hold::None && !c.sessionBusy));
        if (hold != Hold::None) s.set("held", json::Value::of(holdName(hold)));
    }
    else
    {
        s.set("ready", json::Value::of(false));
    }
    v.set("session", s);
    json::Value budget = obj();
    budget.set("seconds_left", json::Value::of(std::floor(outbox_.secondsLeft(nowMs) * 10.0) / 10.0));
    budget.set("limit_s", json::Value::of(outbox_.limits().seconds));
    budget.set("used_s", json::Value::of(std::ceil(outbox_.secondsUsed(nowMs) * 10.0 - 1e-9) / 10.0));
    budget.set("window_s", json::Value::of((uint64_t)(outbox_.limits().windowMs / 1000)));
    double rate = outbox_.bytesPerSecond();
    if (rate > 0.0) budget.set("bytes_per_s", json::Value::of(std::floor(rate * 10.0) / 10.0));
    if (outbox_.unrestricted()) budget.set("unrestricted", json::Value::of(true));
    // The clocks count down with time alone. transport goes again when
    // what they lead to happens (a spend falls out of the window, the
    // override ends), not as they count, so the change key has, in
    // their place, what would end them.
    uint64_t promptedMs = outbox_.promptedLeftMs(nowMs);
    if (forChange)
    {
        budget.set("spends", json::Value::of((uint64_t)outbox_.spends(nowMs)));
        budget.set("override", json::Value::of(promptedMs > 0));
    }
    else
    {
        budget.set("next_refill_s", tenthsUp(outbox_.nextRefillMs(nowMs)));
        budget.set("full_refill_s", tenthsUp(outbox_.fullRefillMs(nowMs)));
        // Unrestricted, the override has no end: null.
        if (outbox_.unrestricted()) budget.set("override_remaining_s", json::Value::null());
        else budget.set("override_remaining_s", tenthsUp(promptedMs));
    }
    v.set("budget", budget);
    return v;
}

void Link::setConditions(const Conditions& conditions, const std::string& mode, uint64_t nowMs)
{
    conditions_ = conditions;
    conditions_.callsign = station_.call;
    mode_ = mode;
    if (!started_) return;
    std::string key = json::write(transportValue(nowMs, true));
    if (key == lastTransport_) return;
    lastTransport_ = key;
    notify("transport", transportValue(nowMs));
}

void Link::onLine(const std::string& line, uint64_t nowMs)
{
    if (line.empty()) return;
    lastNowMs_ = nowMs;
    Message m = parseMessage(line);
    switch (m.kind)
    {
    case Message::Kind::Invalid:
        refuse(json::Value::null(), m.errorCode, m.errorMessage);
        badLine(m.errorMessage, nowMs);
        return;
    case Message::Kind::Request: handleRequest(m, nowMs); break;
    case Message::Kind::Notification: handleNotification(m, nowMs); break;
    case Message::Kind::Result:
    case Message::Kind::Error: handleAnswer(m); break;
    }
    flushChanges();
}

void Link::badLine(const std::string& why, uint64_t nowMs)
{
    problem_ = "a line that isn't JSON-RPC: " + why;
    badLines_.push_back(nowMs);
    while (!badLines_.empty() && nowMs - badLines_.front() >= BAD_LINES_MS) badLines_.pop_front();
    if (badLines_.size() >= MAX_BAD_LINES)
    {
        misbehaving_ = true;
        problem_ = "stopped: too many lines that weren't JSON-RPC (" + why + ")";
    }
}

void Link::handleRequest(const Message& m, uint64_t nowMs)
{
    if (m.method == "hello")
    {
        hello(m);
        if (started_)
        {
            lastTransport_.clear();
            setConditions(conditions_, mode_, nowMs);
        }
        return;
    }
    if (m.method == "ping")
    {
        answer(m.id, obj());
        return;
    }
    if (!started_)
    {
        refuse(m.id, NOT_STARTED, "hello first");
        return;
    }
    if (!m.params.isNull() && !m.params.isObject())
    {
        refuse(m.id, INVALID_PARAMS, "params must be an object");
        return;
    }
    if (m.method == "send") send(m, nowMs);
    else if (m.method == "transport.get") answer(m.id, transportValue(nowMs));
    else if (m.method == "menu.set") menuSet(m, false);
    else if (m.method == "menu.set_for") menuSet(m, true);
    else if (m.method == "menu.set_globus" || m.method.compare(0, 7, "globus.") == 0) globusMethod(m);
    else if (m.method == "chat.note") chatNote(m, nowMs);
    else if (m.method == "chat.card") chatCard(m, nowMs);
    else if (m.method == "session.request_call") requestCall(m);
    else if (m.method == "hands.raise") raiseHand(m, nowMs);
    else if (m.method == "station.report_locator") reportLocator(m);
    else if (m.method == "state.get") stateGet(m);
    else if (m.method == "operator.active")
    {
        outbox_.operatorActive(nowMs);
        answer(m.id, obj());
        setConditions(conditions_, mode_, nowMs);
    }
    else if (m.method.compare(0, 4, "tab.") == 0) tabMethod(m, nowMs, true);
    else refuse(m.id, METHOD_NOT_FOUND, "no method " + m.method);
}

void Link::handleNotification(const Message& m, uint64_t nowMs)
{
    // Plugins have no notifications for Ragtime in API version 1 but
    // these, as requests that want no answer; others are ignored.
    if (!started_) return;
    if (m.method == "operator.active")
    {
        outbox_.operatorActive(nowMs);
        setConditions(conditions_, mode_, nowMs);
    }
    else if (m.method.compare(0, 4, "tab.") == 0 && (m.params.isNull() || m.params.isObject()))
    {
        tabMethod(m, nowMs, false);
    }
}

void Link::handleAnswer(const Message& m)
{
    if (!m.id.isNumber()) return;
    uint64_t id = (uint64_t)m.id.number;
    if (paintAsked_.count(id) != 0)
    {
        pending_.erase(id);
        painted(id, m, lastNowMs_);
        return;
    }
    if (globusPaintAsked_.count(id) != 0)
    {
        pending_.erase(id);
        globusPainted(id, m);
        return;
    }
    auto it = pending_.find(id);
    if (it == pending_.end()) return;
    std::string method = it->second;
    pending_.erase(it);
    if (method == "ping" && id == pingId_)
    {
        answering_ = true;
        pingId_ = 0;
    }
    else if (method == "shutdown")
    {
        shutdownAnswered_ = true;
    }
}

void Link::hello(const Message& m)
{
    if (!m.params.isObject())
    {
        refuse(m.id, INVALID_PARAMS, "hello needs params");
        return;
    }
    auto api = m.params.numberAt("api");
    auto app = m.params.numberAt("app");
    if (!api || !app)
    {
        refuse(m.id, INVALID_PARAMS, "hello needs api and app");
        return;
    }
    if (*api != (double)API_VERSION)
    {
        problem_ = "speaks plugin API " + json::write(json::Value::of(*api)) + "; this Ragtime speaks 1";
        refuse(m.id, API_NOT_SPOKEN, problem_);
        return;
    }
    if (*app != (double)manifest_.app)
    {
        problem_ = "says it is app " + json::write(json::Value::of(*app)) + ", its plugin.json says " +
                   std::to_string(manifest_.app);
        refuse(m.id, WRONG_APP, problem_);
        return;
    }
    if (const json::Value* max = m.params.member("max_data"))
    {
        if (!max->isNumber() || max->number < 1 || max->number != std::floor(max->number))
        {
            refuse(m.id, INVALID_PARAMS, "max_data must be a whole number of bytes");
            return;
        }
        pluginMax_ = (size_t)std::min(max->number, 1.0e9);
    }
    if (const std::string* name = m.params.stringAt("name")) name_ = *name;
    if (const std::string* version = m.params.stringAt("version")) version_ = *version;
    commit_.clear();
    if (const std::string* commit = m.params.stringAt("commit"))
    {
        if (!validCommit(*commit))
        {
            refuse(m.id, INVALID_PARAMS, "commit must be a git commit: 4 to 40 hex digits");
            return;
        }
        for (char c : *commit) commit_ += (char)std::tolower((unsigned char)c);
    }
    if (name_.empty()) name_ = manifest_.name;
    updateRoom();
    started_ = true;
    problem_.clear();

    json::Value r = obj();
    r.set("api", json::Value::of(API_VERSION));
    r.set("ragtime", json::Value::of(versionString()));
    r.set("call", json::Value::of(station_.call));
    r.set("locator", json::Value::of(station_.locator));
    r.set("max_data", maxDataValue());
    r.set("seals", json::Value::of(outbox_.seals()));
    r.set("hands", json::Value::of(outbox_.hands()));
    r.set("locator_override", json::Value::of(locatorOverride_));
    r.set("desk_read", json::Value::of(deskRead_));
    r.set("report_locator", json::Value::of(station_.reportLocator));
    // It has tabs and cards (docs/PLUGINS.md, "Tabs", "Cards in chat").
    r.set("tabs", json::Value::of(true));
    r.set("cards", json::Value::of(true));
    // Layers, clicks, hover and menu items on Globus (docs/PLUGINS.md, "Globus"),
    // and painted layers ("Painted layers").
    r.set("globus", json::Value::of(true));
    r.set("globus_paint", json::Value::of(true));
    r.set("theme", themeValue(theme_));
    answer(m.id, r);
}

bool Link::commitDiffers() const
{
    if (commit_.empty() || manifest_.commit.empty()) return false;
    size_t n = std::min(commit_.size(), manifest_.commit.size());
    return commit_.compare(0, n, manifest_.commit, 0, n) != 0;
}

void Link::send(const Message& m, uint64_t nowMs)
{
    const json::Value& p = m.params;
    Send s;
    const std::string* path = p.stringAt("path");
    if (path == nullptr || (*path != "broadcast" && *path != "session"))
    {
        refuse(m.id, INVALID_PARAMS, "path must be \"broadcast\" or \"session\"");
        return;
    }
    s.path = *path == "session" ? Path::Session : Path::Broadcast;
    if (const json::Value* data = p.member("data"))
    {
        if (!data->isString() || !base64Decode(data->string, s.data))
        {
            refuse(m.id, INVALID_PARAMS, "data must be base64");
            return;
        }
    }
    if (const json::Value* to = p.member("to"))
    {
        if (!to->isString())
        {
            refuse(m.id, INVALID_PARAMS, "to must be a string");
            return;
        }
        s.to = to->string;
    }
    if (const json::Value* notice = p.member("notice"))
    {
        if (!notice->isString())
        {
            refuse(m.id, INVALID_PARAMS, "notice must be a string");
            return;
        }
        s.notice = notice->string;
    }
    if (const json::Value* start = p.member("start"))
    {
        if (!start->isBool())
        {
            refuse(m.id, INVALID_PARAMS, "start must be true or false");
            return;
        }
        s.start = start->boolean;
    }
    if (const json::Value* sealed = p.member("sealed"))
    {
        if (!sealed->isBool())
        {
            refuse(m.id, INVALID_PARAMS, "sealed must be true or false");
            return;
        }
        s.sealed = sealed->boolean;
    }
    if (const json::Value* ride = p.member("ride_s"))
    {
        if (!ride->isNumber() || ride->number < 0 || ride->number > MAX_RIDE_S)
        {
            refuse(m.id, INVALID_PARAMS, "ride_s must be a number of seconds from 0 to 600");
            return;
        }
        s.rideS = (uint32_t)ride->number;
    }
    if (const json::Value* hands = p.member("hands"))
    {
        if (!hands->isObject())
        {
            refuse(m.id, INVALID_PARAMS, "hands must be an object");
            return;
        }
        HandsAsk ask;
        if (const json::Value* delay = hands->member("delay_s"))
        {
            if (!delay->isNumber())
            {
                refuse(m.id, INVALID_PARAMS, "hands.delay_s must be a number of seconds");
                return;
            }
            ask.delayS = delay->number;
        }
        if (const json::Value* channels = hands->member("channels"))
        {
            if (!channels->isNumber() || channels->number != std::floor(channels->number))
            {
                refuse(m.id, INVALID_PARAMS, "hands.channels must be 8, 20 or 40");
                return;
            }
            ask.channels = (int)std::max(-1.0, std::min(channels->number, 1000.0));
        }
        s.hands = ask;
    }
    Submitted r = outbox_.submit(std::move(s), conditions_, nowMs);
    json::Value v = obj();
    v.set("id", json::Value::of(r.id));
    v.set("state", json::Value::of(stateName(r.state)));
    if (r.state == SendState::Rejected)
    {
        v.set("reason", json::Value::of(reasonName(r.reason)));
        v.set("retry", json::Value::of(retryName(r.retry)));
        if (r.retry == Retry::After) v.set("after_s", json::Value::of(r.afterS));
    }
    answer(m.id, v);
}

void Link::menuSet(const Message& m, bool forStation)
{
    const json::Value* items = m.params.member("items");
    if (items == nullptr)
    {
        refuse(m.id, INVALID_PARAMS, "items missing");
        return;
    }
    std::vector<MenuItem> parsed;
    std::string why;
    if (!parseMenuItems(*items, parsed, why))
    {
        refuse(m.id, INVALID_PARAMS, why);
        return;
    }
    if (forStation)
    {
        const std::string* call = m.params.stringAt("call");
        if (call == nullptr || !validCall(*call))
        {
            refuse(m.id, INVALID_PARAMS, "call must be a callsign");
            return;
        }
        if (!menu_.setFor(*call, std::move(parsed)))
        {
            refuse(m.id, INVALID_PARAMS, "items for more than 32 stations");
            return;
        }
    }
    else
    {
        menu_.setShared(std::move(parsed));
    }
    answer(m.id, obj());
    if (callbacks_.menuChanged) callbacks_.menuChanged();
}

void Link::globusMethod(const Message& m)
{
    std::string why;
    if (m.method == "globus.layer")
    {
        GlobusLayer layer;
        bool painted = false;
        std::string id;
        if (parseGlobusLayer(m.params, layer, why))
        {
            painted = layer.painted;
            id = layer.id;
        }
        if (id.empty() || !globus_.set(std::move(layer), why))
        {
            refuse(m.id, INVALID_PARAMS, why);
            return;
        }
        if (!painted) forgetGlobusPaint(id);
    }
    else if (m.method == "globus.remove")
    {
        const std::string* layer = m.params.stringAt("layer");
        if (layer == nullptr)
        {
            refuse(m.id, INVALID_PARAMS, "layer missing");
            return;
        }
        globus_.remove(*layer);
        forgetGlobusPaint(*layer);
    }
    else if (m.method == "globus.listen")
    {
        std::optional<bool> on = m.params.boolAt("on");
        const json::Value* hover = m.params.member("hover");
        if (!on || (hover != nullptr && !hover->isBool()))
        {
            refuse(m.id, INVALID_PARAMS, "on must be true or false, and hover too when given");
            return;
        }
        globusClicks_ = *on;
        bool hears = hover != nullptr && hover->boolean;
        if (hears != globusHover_) hoverGate_.reset();
        globusHover_ = hears;
    }
    else if (m.method == "menu.set_globus")
    {
        const json::Value* items = m.params.member("items");
        std::vector<MenuItem> parsed;
        if (items == nullptr)
        {
            refuse(m.id, INVALID_PARAMS, "items missing");
            return;
        }
        if (!parseMenuItems(*items, parsed, why, true))
        {
            refuse(m.id, INVALID_PARAMS, why);
            return;
        }
        globusMenu_ = std::move(parsed);
    }
    else
    {
        refuse(m.id, METHOD_NOT_FOUND, "no method " + m.method);
        return;
    }
    answer(m.id, obj());
    if (callbacks_.globusChanged) callbacks_.globusChanged();
}

namespace
{

// A spot's place, and what is there, in a notification's params.
void putSpot(json::Value& v, const GlobusSpot& spot)
{
    v.set("lat", json::Value::of(spot.lat));
    v.set("lon", json::Value::of(spot.lon));
    v.set("locator", json::Value::of(spot.locator));
    if (!spot.markId.empty())
    {
        json::Value mark = json::Value::object();
        mark.set("layer", json::Value::of(spot.markLayer));
        mark.set("id", json::Value::of(spot.markId));
        v.set("mark", mark);
    }
}

} // namespace

void Link::globusClicked(const GlobusSpot& spot, uint64_t nowMs)
{
    if (!hearsGlobusClicks() || spot.off) return;
    outbox_.operatorActive(nowMs);
    json::Value v = obj();
    putSpot(v, spot);
    v.set("shift", json::Value::of(spot.shift));
    v.set("ctrl", json::Value::of(spot.ctrl));
    v.set("alt", json::Value::of(spot.alt));
    if (!spot.station.empty()) v.set("station", json::Value::of(spot.station));
    notify("globus.clicked", v);
    setConditions(conditions_, mode_, nowMs);
}

void Link::globusHovered(const GlobusSpot& spot, uint64_t nowMs)
{
    if (!hearsGlobusHover()) return;
    if (std::optional<GlobusSpot> now = hoverGate_.offer(spot, nowMs)) sendHover(*now);
}

void Link::sendHover(const GlobusSpot& spot)
{
    json::Value v = obj();
    if (spot.off)
    {
        v.set("off", json::Value::of(true));
    }
    else
    {
        putSpot(v, spot);
        if (!spot.station.empty()) v.set("station", json::Value::of(spot.station));
    }
    notify("globus.hover", v);
}

void Link::globusMenuInvoked(const std::string& item, const GlobusSpot& spot, uint64_t nowMs)
{
    outbox_.operatorActive(nowMs);
    if (!started_) return;
    json::Value v = obj();
    v.set("item", json::Value::of(item));
    v.set("call", json::Value::of(spot.station));
    v.set("from", json::Value::of("globus"));
    putSpot(v, spot);
    notify("menu.invoked", v);
    setConditions(conditions_, mode_, nowMs);
}

bool Link::paintGlobus(const std::string& layer, const GlobusFrame& frame, uint64_t nowMs)
{
    if (!started_ || stopping_) return false;
    const GlobusLayer* l = globus_.find(layer);
    if (l == nullptr || !l->painted) return false;
    auto out = globusPaints_.find(layer);
    if (out != globusPaints_.end() && out->second.first != 0)
    {
        if (nowMs - out->second.second < PAINT_WAIT_MS) return false;
        globusPaintAsked_.erase(out->second.first);
    }
    json::Value v = globusFrameValue(layer, frame);
    v.set("theme", themeValue(theme_));
    uint64_t id = request("globus.paint", v);
    globusPaints_[layer] = {id, nowMs};
    globusPaintAsked_[id] = layer;
    return true;
}

void Link::globusPainted(uint64_t id, const Message& m)
{
    auto asked = globusPaintAsked_.find(id);
    std::string layer = asked->second;
    globusPaintAsked_.erase(asked);
    auto out = globusPaints_.find(layer);
    if (out == globusPaints_.end() || out->second.first != id) return;     // the layer went meanwhile
    out->second.first = 0;
    std::vector<PaintOp> ops;
    if (m.kind == Message::Kind::Error)
    {
        problem_ = "its paint of the globe's " + layer + " failed: " + m.errorMessage;
    }
    else
    {
        const json::Value* list = m.result.isObject() ? m.result.arrayAt("ops") : nullptr;
        std::string error;
        if (list == nullptr) problem_ = "its paint of the globe's " + layer + " gave no ops";
        else if (!parsePaint(*list, ops, error, MAX_GLOBUS_PAINT_OPS))
            problem_ = "its paint of the globe's " + layer + ": " + error;
    }
    if (callbacks_.globusPainted) callbacks_.globusPainted(layer, std::move(ops));
}

void Link::forgetGlobusPaint(const std::string& layer)
{
    auto out = globusPaints_.find(layer);
    if (out == globusPaints_.end()) return;
    if (out->second.first != 0) globusPaintAsked_.erase(out->second.first);
    globusPaints_.erase(out);
}

void Link::chatNote(const Message& m, uint64_t nowMs)
{
    const std::string* tab = m.params.stringAt("tab");
    const std::string* text = m.params.stringAt("text");
    if (tab == nullptr || (*tab != "broadcast" && *tab != "session") || text == nullptr || text->empty() ||
        characters(*text) > MAX_NOTE || !plainText(*text))
    {
        refuse(m.id, INVALID_PARAMS, "chat.note needs tab and text, plain, at most 200 characters");
        return;
    }
    std::string call;
    if (const std::string* c = m.params.stringAt("call")) call = *c;
    answer(m.id, obj());
    if (notedEver_ && nowMs - lastNoteMs_ < NOTE_GAP_MS) return;    // dropped
    notedEver_ = true;
    lastNoteMs_ = nowMs;
    if (callbacks_.chatNote) callbacks_.chatNote(*tab, *text, call);
}

void Link::chatCard(const Message& m, uint64_t nowMs)
{
    const json::Value& p = m.params;
    Card card;
    std::string error;
    const std::string* tab = p.stringAt("tab");
    const std::string* text = p.stringAt("text");
    if (tab == nullptr || (*tab != "broadcast" && *tab != "session"))
        error = "chat.card needs tab, broadcast or session";
    else if (text == nullptr || characters(*text) > MAX_NOTE || !plainText(*text))
        error = "a card's text is plain, at most 200 characters";
    if (error.empty())
    {
        card.tab = *tab;
        card.text = *text;
        if (const std::string* c = p.stringAt("call")) card.call = *c;
        if (const json::Value* id = p.member("id"); id != nullptr && !id->isNull())
        {
            if (!id->isString() || !validTabId(id->string)) error = "a card's id is letters, digits and -_.: (32 at most)";
            else card.id = id->string;
        }
    }
    if (const json::Value* pic = p.member("picture"); error.empty() && pic != nullptr && !pic->isNull())
    {
        const json::Value* w = pic->isObject() ? pic->member("width") : nullptr;
        const json::Value* h = pic->isObject() ? pic->member("height") : nullptr;
        const json::Value* ops = pic->isObject() ? pic->member("ops") : nullptr;
        if (w == nullptr || h == nullptr || !w->isNumber() || !h->isNumber() || w->number < 1 || h->number < 1 ||
            w->number > MAX_CARD_WIDTH || h->number > MAX_CARD_HEIGHT)
            error = "a card's picture is 1 to 480 units wide and 1 to 360 high";
        else if (ops == nullptr)
            error = "a card's picture needs ops";
        else if (parsePaint(*ops, card.ops, error, MAX_CARD_OPS))
        {
            card.width = (int)w->number;
            card.height = (int)h->number;
            card.background.theme = ThemeColour::Window;
            if (const json::Value* bg = pic->member("background"); bg != nullptr && !parseColour(*bg, card.background))
                error = "a card's background is a colour";
        }
        else
            error = "a card's picture: " + error;
    }
    if (const json::Value* buttons = p.member("buttons"); error.empty() && buttons != nullptr && !buttons->isNull())
    {
        if (!buttons->isArray() || buttons->items.size() > MAX_CARD_BUTTONS) error = "a card has at most 4 buttons";
        for (size_t i = 0; error.empty() && i < buttons->items.size(); i++)
        {
            const json::Value& b = buttons->items[i];
            const std::string* id = b.isObject() ? b.stringAt("id") : nullptr;
            const std::string* label = b.isObject() ? b.stringAt("label") : nullptr;
            if (id == nullptr || !validTabId(*id) || label == nullptr || label->empty() ||
                characters(*label) > MAX_CARD_LABEL || !plainText(*label))
                error = "a card's button has an id and a label of at most 24 characters";
            else
                card.buttons.push_back({*id, *label});
        }
    }
    if (error.empty() && card.text.empty() && card.width == 0) error = "a card needs text or a picture";
    if (error.empty() && card.id.empty() && !card.buttons.empty()) error = "a card with buttons needs an id";
    if (!error.empty())
    {
        refuse(m.id, INVALID_PARAMS, error);
        return;
    }
    answer(m.id, obj());

    if (!card.id.empty() && cardShownMs_.count(card.id))
    {
        // An update: replaces the card in place, at most every CARD_UPDATE_MS.
        card.update = true;
        if (nowMs - cardShownMs_[card.id] < CARD_UPDATE_MS)
        {
            cardsHeld_[card.id] = std::move(card);
            return;
        }
        cardsHeld_.erase(card.id);
        showCard(std::move(card), nowMs);
        return;
    }
    // A new card is a new line: no more often than notes.
    if (notedEver_ && nowMs - lastNoteMs_ < NOTE_GAP_MS) return;    // dropped
    notedEver_ = true;
    lastNoteMs_ = nowMs;
    if (!card.id.empty())
    {
        cardIds_.push_back(card.id);
        if (cardIds_.size() > CARDS_REMEMBERED)
        {
            cardShownMs_.erase(cardIds_.front());
            cardsHeld_.erase(cardIds_.front());
            cardIds_.pop_front();
        }
    }
    showCard(std::move(card), nowMs);
}

void Link::showCard(Card card, uint64_t nowMs)
{
    if (!card.id.empty()) cardShownMs_[card.id] = nowMs;
    if (callbacks_.chatCard) callbacks_.chatCard(card);
}

void Link::cardClicked(const std::string& tab, const std::string& id, const std::string& button, uint64_t nowMs)
{
    outbox_.operatorActive(nowMs);
    if (!started_ || id.empty()) return;
    json::Value v = obj();
    v.set("tab", json::Value::of(tab));
    v.set("id", json::Value::of(id));
    v.set("button", json::Value::of(button));
    notify("card.clicked", v);
    setConditions(conditions_, mode_, nowMs);
}

void Link::reportLocator(const Message& m)
{
    // {"locator": "JO22ab"}, or "" or null for the operator's own again.
    std::string locator;
    const json::Value* given = m.params.member("locator");
    if (given != nullptr && !given->isNull())
    {
        if (!given->isString())
        {
            refuse(m.id, INVALID_PARAMS, "locator must be a string or null");
            return;
        }
        locator = given->string;
    }
    std::string reason;
    if (!locator.empty())
    {
        std::string tidy = globus::tidyLocator(locator);
        if (tidy.size() != locator.size()) reason = "bad_locator";
        locator = tidy;
    }
    if (reason.empty() && !locatorOverride_) reason = "not_allowed";
    if (reason.empty()) reason = callbacks_.reportLocator ? callbacks_.reportLocator(locator) : "not_allowed";
    json::Value r = obj();
    r.set("set", json::Value::of(reason.empty()));
    if (!reason.empty()) r.set("reason", json::Value::of(reason));
    answer(m.id, r);
}

void Link::stateGet(const Message& m)
{
    // {"sections": ["rig", "gear"]}, or every section when none is named.
    std::vector<std::string> sections;
    if (const json::Value* asked = m.params.member("sections"))
    {
        if (!asked->isArray())
        {
            refuse(m.id, INVALID_PARAMS, "sections must be a list of names");
            return;
        }
        for (const json::Value& name : asked->items)
        {
            const auto& known = deskSections();
            if (!name.isString() || std::find(known.begin(), known.end(), name.string) == known.end())
            {
                refuse(m.id, INVALID_PARAMS,
                       "no section " + (name.isString() ? name.string : json::write(name))
                           + " (station, link, rig, gear, stations, ragchew)");
                return;
            }
            if (std::find(sections.begin(), sections.end(), name.string) == sections.end())
                sections.push_back(name.string);
        }
    }
    if (sections.empty()) sections = deskSections();
    if (!manifest_.deskRead)
    {
        refuse(m.id, NOT_ALLOWED, "its plugin.json doesn't ask for \"desk\": \"read\"");
        return;
    }
    if (!deskRead_)
    {
        refuse(m.id, NOT_ALLOWED, "May read the station is unticked");
        return;
    }
    json::Value state = callbacks_.deskState ? callbacks_.deskState(sections) : obj();
    if (!state.isObject()) state = obj();
    answer(m.id, state);
}

void Link::requestCall(const Message& m)
{
    const std::string* call = m.params.stringAt("call");
    std::string why;
    if (const std::string* w = m.params.stringAt("why")) why = *w;
    json::Value r = obj();
    std::string reason;
    if (call == nullptr || !validCall(*call) || *call == station_.call) reason = "bad_call";
    else if (!plainText(why) || characters(why) > 80) reason = "bad_why";
    else if (callbacks_.requestCall) reason = callbacks_.requestCall(*call, why);
    else reason = "host_down";
    r.set("asked", json::Value::of(reason.empty()));
    if (!reason.empty()) r.set("reason", json::Value::of(reason));
    answer(m.id, r);
}

void Link::raiseHand(const Message& m, uint64_t nowMs)
{
    (void)nowMs;
    const json::Value& p = m.params;
    const std::string* from = p.stringAt("from");
    auto round = p.numberAt("round");
    auto value = p.numberAt("value");
    if (from == nullptr || !round || !value)
    {
        refuse(m.id, INVALID_PARAMS, "hands.raise needs from, round and value");
        return;
    }
    if (*round < 1 || *round > 65535 || *round != std::floor(*round))
    {
        refuse(m.id, INVALID_PARAMS, "round must be the window's, from its message");
        return;
    }
    if (*value < 0 || *value > 4294967295.0 || *value != std::floor(*value))
    {
        refuse(m.id, INVALID_PARAMS, "value must be a whole number from 0 to 4294967295");
        return;
    }
    std::string why;
    int channel = -1;
    if (!outbox_.hands()) why = "no_hands";
    else if (!callbacks_.raiseHand) why = "hands_unavailable";
    else why = callbacks_.raiseHand(*from, (uint16_t)*round, (uint32_t)*value, channel);
    json::Value r = obj();
    r.set("state", json::Value::of(why.empty() ? "waiting" : "refused"));
    if (why.empty()) r.set("channel", json::Value::of(channel));
    else r.set("reason", json::Value::of(why));
    answer(m.id, r);
}

void Link::handHeard(const HandHeard& hand)
{
    if (!started_ || stopping_) return;
    json::Value v = obj();
    v.set("id", json::Value::of(hand.id));
    v.set("round", json::Value::of((uint64_t)hand.round));
    if (!hand.call.empty()) v.set("from", json::Value::of(hand.call));
    if (hand.hash) v.set("hash", json::Value::of((uint64_t)*hand.hash));
    v.set("value", json::Value::of((uint64_t)hand.value));
    if (hand.snr) v.set("snr", json::Value::of(std::round(*hand.snr * 10.0) / 10.0));
    v.set("channel", json::Value::of(hand.channel));
    v.set("late_ms", json::Value::of(hand.lateMs));
    notify("hands.heard", v);
}

void Link::handsEnded(uint64_t id, uint16_t round, const std::string& outcome, size_t heard, int shortMs)
{
    if (!started_ || stopping_) return;
    json::Value v = obj();
    v.set("id", json::Value::of(id));
    v.set("round", json::Value::of((uint64_t)round));
    v.set("outcome", json::Value::of(outcome));
    v.set("heard", json::Value::of((uint64_t)heard));
    if (shortMs > 0) v.set("short_ms", json::Value::of(shortMs));
    notify("hands.end", v);
}

void Link::handRaised(const std::string& from, uint16_t round, const std::string& state, int channel)
{
    if (!started_ || stopping_) return;
    json::Value v = obj();
    v.set("from", json::Value::of(from));
    v.set("round", json::Value::of((uint64_t)round));
    v.set("state", json::Value::of(state));
    v.set("channel", json::Value::of(channel));
    notify("hands.raised", v);
}

void Link::heard(const Heard& h, uint64_t nowMs)
{
    // Before hello nothing is handed over, and nothing remembered, so a
    // record held while the plugin starts comes once it has.
    if (h.app.app != manifest_.app || !started_) return;
    HeardKey key{h.header.callsign, h.header.seq, h.header.time,
                 fnv1a(h.app.data, h.app.to + '\x01' + h.app.notice + (h.app.start ? "\x01" : "\x00")
                                       + (h.app.sealed ? "\x01" : "\x00")
                                       + (h.app.hands ? "\x01" + std::to_string(h.app.hands->round) : std::string()))};
    if (std::find(heardOrder_.begin(), heardOrder_.end(), key) != heardOrder_.end()) return;
    heardOrder_.push_back(key);
    while (heardOrder_.size() > HEARD_REMEMBERED) heardOrder_.pop_front();

    bool forMe = h.app.to.empty() || h.app.to == station_.call;
    if (forMe && h.header.callsign != station_.call)
        outbox_.heardForMe(nowMs, !h.app.to.empty() || h.path == Path::Session);
    json::Value v = obj();
    v.set("path", json::Value::of(pathName(h.path)));
    v.set("from", json::Value::of(h.header.callsign));
    if (!h.app.to.empty()) v.set("to", json::Value::of(h.app.to));
    v.set("for_me", json::Value::of(forMe));
    v.set("data", json::Value::of(base64Encode(h.app.data)));
    if (!h.app.notice.empty()) v.set("notice", json::Value::of(h.app.notice));
    v.set("start", json::Value::of(h.app.start));
    if (h.app.sealed) v.set("sealed", json::Value::of(true));
    if (h.repaired) v.set("repaired", json::Value::of(true));
    v.set("time", json::Value::of(h.header.time));
    v.set("heard", json::Value::of(h.heardS));
    if (h.snr) v.set("snr", json::Value::of(std::round(*h.snr * 10.0) / 10.0));
    if (!h.locator.empty()) v.set("locator", json::Value::of(h.locator));
    if (h.hands)
    {
        json::Value w = obj();
        w.set("round", json::Value::of((uint64_t)h.hands->round));
        w.set("delay_s", json::Value::of(std::round(h.hands->delayS * 10.0) / 10.0));
        w.set("channels", json::Value::of(h.hands->channels));
        bool can = h.hands->cannot.empty() && outbox_.hands();
        w.set("can_raise", json::Value::of(can));
        if (can) w.set("raise_within_s", json::Value::of(std::floor(h.hands->raiseWithinS * 10.0) / 10.0));
        else w.set("why", json::Value::of(!h.hands->cannot.empty() ? h.hands->cannot : std::string("no_hands")));
        v.set("hands", w);
    }
    notify("message", v);
}

void Link::sessionStarted(const std::string& partner, std::optional<bool> hasApp)
{
    if (!started_) return;
    json::Value v = obj();
    v.set("state", json::Value::of("started"));
    v.set("partner", json::Value::of(partner));
    if (hasApp) v.set("has_app", json::Value::of(*hasApp));
    notify("session", v);
}

void Link::sessionEnded(const std::string& partner, const std::string& reason)
{
    std::vector<uint64_t> undelivered = outbox_.sessionEnded();
    flushChanges();
    if (!started_) return;
    json::Value v = obj();
    v.set("state", json::Value::of("ended"));
    v.set("partner", json::Value::of(partner));
    if (!reason.empty()) v.set("reason", json::Value::of(reason));
    if (!undelivered.empty())
    {
        json::Value ids = json::Value::array();
        for (uint64_t id : undelivered) ids.push(json::Value::of(id));
        v.set("undelivered", ids);
    }
    notify("session", v);
}

void Link::menuInvoked(const std::string& item, const std::string& call, const std::string& from, uint64_t nowMs)
{
    outbox_.operatorActive(nowMs);
    if (!started_) return;
    json::Value v = obj();
    v.set("item", json::Value::of(item));
    v.set("call", json::Value::of(call));
    v.set("from", json::Value::of(from));
    notify("menu.invoked", v);
    setConditions(conditions_, mode_, nowMs);
}

void Link::raiseWindow(uint64_t nowMs)
{
    outbox_.operatorActive(nowMs);
    if (!started_) return;
    notify("window.raise", obj());
    setConditions(conditions_, mode_, nowMs);
}

void Link::noticeOpened(Path path, const std::string& from, const std::string& to, const std::string& text,
                        uint32_t time, const std::vector<uint8_t>& data, bool ours, uint64_t nowMs)
{
    outbox_.operatorActive(nowMs);
    if (!started_) return;
    json::Value v = obj();
    v.set("path", json::Value::of(pathName(path)));
    v.set("from", json::Value::of(from));
    if (!to.empty()) v.set("to", json::Value::of(to));
    v.set("notice", json::Value::of(text));
    v.set("time", json::Value::of(time));
    v.set("data", json::Value::of(base64Encode(data)));
    v.set("ours", json::Value::of(ours));
    notify("notice.opened", v);
    setConditions(conditions_, mode_, nowMs);
}

std::vector<Release> Link::release(uint64_t nowMs, bool riding, bool handsFree)
{
    if (!started_ || stopping_) return {};
    std::vector<Release> out = outbox_.release(conditions_, nowMs, riding, handsFree);
    flushChanges();
    return out;
}

void Link::transmitted(uint64_t id, uint32_t timeS, uint32_t madeS)
{
    outbox_.transmitted(id, timeS, madeS);
    flushChanges();
}

void Link::delivered(uint64_t id)
{
    outbox_.delivered(id);
    flushChanges();
}

void Link::sealed(uint64_t id)
{
    outbox_.sealed(id);
    flushChanges();
}

void Link::failed(uint64_t id, Reason reason, uint64_t nowMs)
{
    outbox_.failed(id, reason, nowMs);
    flushChanges();
}

void Link::tick(uint64_t nowMs)
{
    outbox_.tick(nowMs);
    flushChanges();
    if (!started_ || stopping_) return;
    // A hover that waited out HOVER_GAP_MS.
    if (globusHover_)
    {
        if (std::optional<GlobusSpot> spot = hoverGate_.due(nowMs)) sendHover(*spot);
    }
    // Card updates that waited out CARD_UPDATE_MS.
    for (auto it = cardsHeld_.begin(); it != cardsHeld_.end();)
    {
        if (nowMs - cardShownMs_[it->first] < CARD_UPDATE_MS)
        {
            ++it;
            continue;
        }
        Card card = std::move(it->second);
        it = cardsHeld_.erase(it);
        showCard(std::move(card), nowMs);
    }
    if (pingId_ != 0 && nowMs - pingSentMs_ >= PING_WAIT_MS && answering_)
    {
        answering_ = false;
        problem_ = "not answering";
    }
    if (pingId_ == 0 && (!pingedEver_ || nowMs - lastPingMs_ >= PING_EVERY_MS))
    {
        pingedEver_ = true;
        lastPingMs_ = nowMs;
        pingSentMs_ = nowMs;
        pingId_ = request("ping", json::Value::null());
    }
    // The budget and presence change with time alone.
    setConditions(conditions_, mode_, nowMs);
}

// --- Tabs ---------------------------------------------------------------------

void Link::tabMethod(const Message& m, uint64_t nowMs, bool isRequest)
{
    const json::Value& p = m.params;
    std::string tab = p.isObject() && p.stringAt("tab") != nullptr ? *p.stringAt("tab") : std::string();
    std::string error;
    json::Value result = obj();
    bool deferred = false;      // answered later: a form or a popup
    if (m.method == "tab.open")
    {
        bool opened = false;
        error = tabOpen(p, opened);
    }
    else if (m.method == "tab.update")
    {
        error = tabUpdate(p);
    }
    else if (m.method == "tab.close")
    {
        if (tabs_.erase(tab) == 0) error = "no tab " + tab;
        else
        {
            for (auto it = paints_.begin(); it != paints_.end();)
                it = it->first.first == tab ? paints_.erase(it) : std::next(it);
            if (callbacks_.tabGone) callbacks_.tabGone(tab);
        }
    }
    else if (m.method == "tab.refresh")
    {
        auto it = tabs_.find(tab);
        std::vector<std::string> layers;
        if (it == tabs_.end()) error = "no tab " + tab;
        else if (const json::Value* list = p.arrayAt("layers"))
        {
            for (const json::Value& l : list->items)
            {
                const auto& known = it->second.canvas.layers;
                if (l.isString() && std::find(known.begin(), known.end(), l.string) != known.end())
                    layers.push_back(l.string);
                else error = "no such layer";
            }
        }
        if (error.empty() && callbacks_.tabRefresh) callbacks_.tabRefresh(tab, layers);
    }
    else if (m.method == "tab.image")
    {
        const std::string* id = p.stringAt("image");
        const std::string* png = p.stringAt("png");
        std::vector<uint8_t> bytes;
        if (id == nullptr || !validTabId(*id)) error = "image needs an id";
        else if (png == nullptr || !base64Decode(*png, bytes) || bytes.empty()) error = "png isn't base64";
        else if (bytes.size() > MAX_IMAGE_BYTES) error = "a picture is 2 MB at most";
        else
        {
            size_t total = bytes.size();
            for (const auto& [other, size] : images_)
                if (other != *id) total += size;
            if (total > MAX_IMAGES_BYTES) error = "a plugin's pictures are 16 MB at most";
            else
            {
                error = callbacks_.image ? callbacks_.image(*id, bytes) : std::string("no pictures here");
                if (error.empty()) images_[*id] = bytes.size();
            }
        }
    }
    else if (m.method == "tab.ask" || m.method == "tab.popup")
    {
        if (!isRequest) error = m.method + " wants an answer: send it as a request";
        else if (!tab.empty() && tabs_.count(tab) == 0) error = "no tab " + tab;
        else if (asks_.size() >= MAX_ASKS) error = "busy: " + std::to_string(MAX_ASKS) + " are up already";
        else if (m.method == "tab.ask")
        {
            Form form;
            if (parseForm(p, form, error) && callbacks_.ask)
            {
                uint64_t token = nextToken_++;
                asks_[token] = m.id;
                deferred = true;
                callbacks_.ask(token, tab, form);
            }
            else if (error.empty()) error = "no forms here";
        }
        else
        {
            std::vector<PopupItem> items;
            const json::Value* list = p.arrayAt("items");
            if (list == nullptr) error = "popup needs items";
            else if (parsePopup(*list, items, error) && callbacks_.popup)
            {
                uint64_t token = nextToken_++;
                asks_[token] = m.id;
                deferred = true;
                callbacks_.popup(token, tab, items);
            }
            else if (error.empty()) error = "no popups here";
        }
    }
    else if (m.method == "tab.measure")
    {
        FontSpec font;
        const json::Value* texts = p.arrayAt("texts");
        if (!isRequest) error = "tab.measure wants an answer: send it as a request";
        else if (!p.isObject() || p.member("font") == nullptr || !parseFontSpec(*p.member("font"), font))
            error = "measure needs a font: {size, bold, italic, family}";
        else if (texts == nullptr || texts->items.size() > MAX_MEASURE) error = "measure needs texts, 200 at most";
        else
        {
            std::vector<std::string> words;
            for (const json::Value& t : texts->items)
                words.push_back(t.isString() ? (t.string.size() > 4000 ? t.string.substr(0, 4000) : t.string)
                                             : std::string());
            std::vector<std::pair<double, double>> sizes =
                callbacks_.measure ? callbacks_.measure(font, words) : std::vector<std::pair<double, double>>();
            if (sizes.size() != words.size()) error = "can't measure here";
            json::Value list = json::Value::array();
            for (const auto& [w, h] : sizes)
            {
                json::Value one = json::Value::array();
                one.push(json::Value::of(w));
                one.push(json::Value::of(h));
                list.push(one);
            }
            result.set("sizes", list);
        }
    }
    else if (m.method == "tab.bell")
    {
        if (callbacks_.bell) callbacks_.bell();
    }
    else
    {
        if (isRequest) refuse(m.id, METHOD_NOT_FOUND, "no method " + m.method);
        return;
    }
    (void)nowMs;
    if (deferred) return;
    if (isRequest)
    {
        if (error.empty()) answer(m.id, result);
        else refuse(m.id, INVALID_PARAMS, error);
    }
    else if (!error.empty())
    {
        problem_ = m.method + ": " + error;
    }
}

std::string Link::tabOpen(const json::Value& p, bool& opened)
{
    const std::string* tab = p.isObject() ? p.stringAt("tab") : nullptr;
    if (tab == nullptr || !validTabId(*tab)) return "a tab needs an id: letters, digits and -_.: (32 at most)";
    TabLayout layout;
    std::string error;
    if (!parseLayout(p, layout, error)) return error;
    auto it = tabs_.find(*tab);
    opened = it == tabs_.end();
    if (opened && tabs_.size() >= MAX_TABS) return "a plugin has 8 tabs at most";
    bool focus = p.boolAt("focus").value_or(opened);
    tabs_[*tab] = layout;
    if (!opened)
    {
        // Layers it no longer has are forgotten.
        for (auto pit = paints_.begin(); pit != paints_.end();)
        {
            const auto& layers = layout.canvas.layers;
            bool gone = pit->first.first == *tab
                        && std::find(layers.begin(), layers.end(), pit->first.second) == layers.end();
            pit = gone ? paints_.erase(pit) : std::next(pit);
        }
    }
    if (callbacks_.tabChanged) callbacks_.tabChanged(*tab, tabs_[*tab], opened, focus);
    return std::string();
}

std::string Link::tabUpdate(const json::Value& p)
{
    const std::string* tab = p.isObject() ? p.stringAt("tab") : nullptr;
    if (tab == nullptr) return "which tab?";
    auto it = tabs_.find(*tab);
    if (it == tabs_.end()) return "no tab " + *tab;
    std::string error;
    if (!applyUpdate(p, it->second, error)) return error;
    if (callbacks_.tabChanged) callbacks_.tabChanged(*tab, it->second, false, p.boolAt("focus").value_or(false));
    return std::string();
}

void Link::paint(const std::string& tab, const std::string& layer, double width, double height, double scale,
                 uint64_t nowMs)
{
    if (!started_ || stopping_ || tabs_.count(tab) == 0) return;
    LayerPaint& lp = paints_[{tab, layer}];
    lp.width = width, lp.height = height, lp.scale = scale;
    if (lp.asked != 0 && nowMs - lp.askedMs < PAINT_WAIT_MS)
    {
        lp.again = true;
        return;
    }
    sendPaint(tab, layer, nowMs);
}

void Link::sendPaint(const std::string& tab, const std::string& layer, uint64_t nowMs)
{
    LayerPaint& lp = paints_[{tab, layer}];
    if (lp.asked != 0) paintAsked_.erase(lp.asked);
    json::Value v = obj();
    v.set("tab", json::Value::of(tab));
    v.set("layer", json::Value::of(layer));
    v.set("width", json::Value::of(lp.width));
    v.set("height", json::Value::of(lp.height));
    v.set("scale", json::Value::of(lp.scale));
    v.set("theme", themeValue(theme_));
    lp.again = false;
    lp.askedMs = nowMs;
    lp.asked = request("tab.paint", v);
    paintAsked_[lp.asked] = {tab, layer};
}

void Link::painted(uint64_t id, const Message& m, uint64_t nowMs)
{
    auto asked = paintAsked_.find(id);
    std::pair<std::string, std::string> key = asked->second;
    paintAsked_.erase(asked);
    auto lp = paints_.find(key);
    if (lp == paints_.end() || lp->second.asked != id) return;     // the tab or layer went meanwhile
    lp->second.asked = 0;
    std::vector<PaintOp> ops;
    if (m.kind == Message::Kind::Error)
    {
        problem_ = "its paint of " + key.first + " failed: " + m.errorMessage;
    }
    else
    {
        const json::Value* list = m.result.isObject() ? m.result.arrayAt("ops") : nullptr;
        std::string error;
        if (list == nullptr) problem_ = "its paint of " + key.first + " gave no ops";
        else if (!parsePaint(*list, ops, error)) problem_ = "its paint of " + key.first + ": " + error;
    }
    if (callbacks_.painted) callbacks_.painted(key.first, key.second, std::move(ops));
    if (lp->second.again) sendPaint(key.first, key.second, nowMs);
}

void Link::touched(uint64_t nowMs)
{
    outbox_.operatorActive(nowMs);
    setConditions(conditions_, mode_, nowMs);
}

void Link::pointer(const std::string& tab, const PointerEvent& e, uint64_t nowMs)
{
    if (!started_ || stopping_ || tabs_.count(tab) == 0) return;
    if (e.what != "move" && e.what != "leave") touched(nowMs);
    json::Value v = obj();
    v.set("tab", json::Value::of(tab));
    v.set("what", json::Value::of(e.what));
    static const char* const buttons[] = {"", "left", "middle", "right"};
    v.set("button", json::Value::of(std::string(e.button >= 1 && e.button <= 3 ? buttons[e.button] : "")));
    v.set("x", json::Value::of(e.x));
    v.set("y", json::Value::of(e.y));
    if (e.what == "wheel") v.set("wheel", json::Value::of(e.wheel));
    v.set("shift", json::Value::of(e.shift));
    v.set("ctrl", json::Value::of(e.ctrl));
    v.set("alt", json::Value::of(e.alt));
    notify("tab.pointer", v);
}

void Link::key(const std::string& tab, const KeyEvent& e, uint64_t nowMs)
{
    if (!started_ || stopping_ || tabs_.count(tab) == 0) return;
    touched(nowMs);
    json::Value v = obj();
    v.set("tab", json::Value::of(tab));
    v.set("key", json::Value::of(e.key));
    if (!e.text.empty()) v.set("text", json::Value::of(e.text));
    v.set("shift", json::Value::of(e.shift));
    v.set("ctrl", json::Value::of(e.ctrl));
    v.set("alt", json::Value::of(e.alt));
    v.set("repeat", json::Value::of(e.repeat));
    notify("tab.key", v);
}

void Link::control(const std::string& tab, const std::string& id, const json::Value& value, uint64_t nowMs,
                   const std::string& what)
{
    auto it = tabs_.find(tab);
    if (!started_ || stopping_ || it == tabs_.end()) return;
    touched(nowMs);
    // The operator's choice is kept, so a layout sent again before the
    // plugin hears of it shows it still.
    for (std::vector<Control>* row : {&it->second.toolbar, &it->second.side, &it->second.bottom})
    {
        for (Control& c : *row)
        {
            if (c.id != id) continue;
            if (c.kind == Control::Kind::Choice && value.isString()) c.value = value.string;
            if (c.kind == Control::Kind::Check && value.isBool()) c.checked = value.boolean;
            if (c.kind == Control::Kind::Slider && value.isNumber()) c.number = value.number;
            if ((c.kind == Control::Kind::List || c.kind == Control::Kind::Table) && value.isString())
                c.value = value.string;
        }
    }
    json::Value v = obj();
    v.set("tab", json::Value::of(tab));
    v.set("control", json::Value::of(id));
    v.set("value", value);
    if (!what.empty()) v.set("what", json::Value::of(what));
    notify("tab.control", v);
}

void Link::closeTab(const std::string& tab, uint64_t nowMs)
{
    if (tabs_.erase(tab) == 0) return;
    for (auto it = paints_.begin(); it != paints_.end();)
        it = it->first.first == tab ? paints_.erase(it) : std::next(it);
    if (!started_ || stopping_) return;
    touched(nowMs);
    json::Value v = obj();
    v.set("tab", json::Value::of(tab));
    notify("tab.closed", v);
}

void Link::answerAsk(uint64_t token, const std::optional<json::Value>& values, uint64_t nowMs)
{
    auto it = asks_.find(token);
    if (it == asks_.end()) return;
    json::Value id = it->second;
    asks_.erase(it);
    if (!started_ || stopping_) return;
    touched(nowMs);
    json::Value r = obj();
    if (values) r.set("values", *values);
    else r.set("cancelled", json::Value::of(true));
    answer(id, r);
}

void Link::answerPopup(uint64_t token, const std::string& item, uint64_t nowMs)
{
    auto it = asks_.find(token);
    if (it == asks_.end()) return;
    json::Value id = it->second;
    asks_.erase(it);
    if (!started_ || stopping_) return;
    touched(nowMs);
    json::Value r = obj();
    r.set("item", item.empty() ? json::Value::null() : json::Value::of(item));
    answer(id, r);
}

void Link::shutdown()
{
    if (stopping_) return;
    stopping_ = true;
    outbox_.stop();
    flushChanges();
    request("shutdown", json::Value::null());
}

void Link::flushChanges()
{
    std::vector<Change> changes = outbox_.takeChanges();
    if (!started_) return;
    for (const Change& c : changes)
    {
        json::Value v = obj();
        v.set("id", json::Value::of(c.id));
        v.set("state", json::Value::of(stateName(c.state)));
        if (c.state == SendState::Queued)
        {
            v.set("why", json::Value::of(whyName(c.why)));
            if (c.why == QueuedWhy::Held) v.set("held", json::Value::of(holdName(c.held)));
            if ((c.why == QueuedWhy::Budget || c.why == QueuedWhy::Throttle) && c.afterS > 0) v.set("after_s", json::Value::of(c.afterS));
        }
        else if (c.state == SendState::Transmitted)
        {
            v.set("time", json::Value::of(c.time));
            if (c.made != 0) v.set("made", json::Value::of(c.made));
        }
        else if (c.state == SendState::Rejected)
        {
            v.set("reason", json::Value::of(reasonName(c.reason)));
            v.set("retry", json::Value::of(retryName(c.retry)));
            if (c.retry == Retry::After) v.set("after_s", json::Value::of(c.afterS));
        }
        notify("send.state", v);
    }
}

} // namespace ragtime::plugin
