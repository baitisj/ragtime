// The control socket's commands (ragtimectl, docs/CONTROL_SOCKET.md): the
// desk with a second way in. Every command that does something is a desk
// action (MainFrame::deskAction, the same one a seated phone calls), and
// every answer that reads the station is picked out of the desk's
// snapshot, so ragtimectl and Raggety can't come to disagree about what a
// roll call or a QSY means. This file only turns ragtimectl's friendly
// words (MHz, on and off, a gear by short name or number) into desk
// actions, and the snapshot into short answers.

#include "MainFrame.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>

#include "HostConnection.h"
#include "ragtime/json/Json.h"

using namespace ragtime;

namespace
{
std::string ok() { return "{\"ok\":true}"; }

std::string fail(const std::string& why)
{
    json::Value v = json::Value::object();
    v.set("ok", json::Value::of(false));
    v.set("error", json::Value::of(why));
    return json::write(v);
}

std::string lower(std::string s)
{
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// on and off as the desk takes them, "true" and "false".
std::optional<std::string> onOff(const std::string& word)
{
    const std::string w = lower(word);
    if (w == "on" || w == "1" || w == "true" || w == "yes") return std::string("true");
    if (w == "off" || w == "0" || w == "false" || w == "no") return std::string("false");
    return std::nullopt;
}

// An answer: ok, then the members of `from` named in `keys` that it has.
json::Value pick(const json::Value& from, std::initializer_list<const char*> keys)
{
    json::Value v = json::Value::object();
    v.set("ok", json::Value::of(true));
    for (const char* key : keys)
        if (const json::Value* m = from.member(key)) v.set(key, *m);
    return v;
}
} // namespace

std::string MainFrame::controlDesk(const std::string& name, const std::string& value)
{
    std::string error;
    try
    {
        if (deskAction(name, value, HostConnection::nowMs(), error)) return ok();
    }
    catch (const std::invalid_argument& e)
    {
        error = e.what();
    }
    return fail(error.empty() ? "Ragtime refused " + name : error);
}

std::string MainFrame::controlStatus()
{
    json::Value snap;
    if (!json::parse(deskSnapshot(HostConnection::nowMs()), snap, nullptr)) return fail("no snapshot");
    // Everything but the long lists (the chat, files and stations), and
    // the gear without its ladder: "gear list" gives that.
    json::Value v = pick(snap, {"ready", "ptt", "busy", "paused", "narrow", "mode", "channel", "active", "peer",
                                "sessionStatus", "rig"});
    if (const json::Value* gear = snap.objectAt("gear"))
        v.set("gear", pick(*gear, {"auto", "waiting", "mode", "label", "speed", "bps", "snr", "snrFrom", "pathLabel"}));
    return json::write(v);
}

std::string MainFrame::controlStations()
{
    json::Value snap;
    if (!json::parse(deskSnapshot(HostConnection::nowMs()), snap, nullptr)) return fail("no snapshot");
    return json::write(pick(snap, {"stations"}));
}

std::string MainFrame::controlCommand(const std::string& line)
{
    std::istringstream in(line);
    std::string verb;
    in >> verb;
    verb = lower(verb);
    std::string rest;
    std::getline(in, rest);
    rest.erase(0, std::min(rest.find_first_not_of(' '), rest.size()));
    const std::string arg = lower(rest);

    // Reading the station.
    if (verb == "status") return controlStatus();
    if (verb == "stations") return controlStations();
    if (verb == "snapshot") return "{\"ok\":true,\"snapshot\":" + deskSnapshot(HostConnection::nowMs()) + "}";

    // Any desk action by its own name, as a phone sends it.
    if (verb == "desk")
    {
        const size_t space = rest.find(' ');
        if (rest.empty()) return fail("desk NAME [VALUE]");
        return controlDesk(rest.substr(0, space), space == std::string::npos ? std::string() : rest.substr(space + 1));
    }

    // ragtimectl's words for desk actions.
    if (verb == "send")
    {
        if (rest.empty()) return fail("nothing to send");
        return controlDesk("broadcast", rest);
    }
    if (verb == "rollcall") return controlDesk("checkin", "");
    if (verb == "pause" || verb == "narrow" || verb == "autoalc")
    {
        const std::optional<std::string> on = onOff(arg);
        if (!on) return fail(verb + " on|off");
        return controlDesk(verb == "autoalc" ? "auto-alc" : verb, *on);
    }
    if (verb == "clear-trip") return controlDesk("clear-trip", "");
    if (verb == "tune") return controlDesk("atu-tune", "");
    if (verb == "qsy")
    {
        double mhz = 0;
        try
        {
            mhz = std::stod(arg);
        }
        catch (const std::exception&)
        {
            return fail("qsy MHZ, as 7.110");
        }
        if (!(mhz >= 0.1 && mhz <= 500)) return fail("qsy MHZ, as 7.110");
        return controlDesk("qsy", std::to_string(static_cast<uint64_t>(std::llround(mhz * 1e6))));
    }
    if (verb == "gear")
    {
        if (arg.empty() || arg == "list")
        {
            json::Value snap;
            if (!json::parse(deskSnapshot(HostConnection::nowMs()), snap, nullptr)) return fail("no snapshot");
            return json::write(pick(snap, {"gear"}));
        }
        if (arg == "auto") return controlDesk("gear-auto", "true");
        // A short name (G2C), a Data2G mode or a ladder number: the desk
        // takes the Data2G mode.
        for (const gearbox::Gear& g : gearshift_.ladder())
            if (lower(g.name) == arg || lower(g.mode) == arg || std::to_string(g.number) == arg)
                return controlDesk("gear", g.mode);
        return fail("no gear " + rest + " (try: gear list)");
    }
    if (verb == "help" || verb.empty())
    {
        json::Value v = json::Value::object();
        v.set("ok", json::Value::of(true));
        v.set("commands", json::Value::of("status | stations | snapshot | send TEXT | rollcall | pause on|off | "
                                          "narrow on|off | clear-trip | tune | qsy MHZ | autoalc on|off | "
                                          "gear [list|auto|NAME|NUMBER] | desk NAME [VALUE]"));
        return json::write(v);
    }
    return fail("unknown command " + verb + " (try: help)");
}
