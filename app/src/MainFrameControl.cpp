// The control socket's commands (ragtimectl): each does what the menu,
// button or entry line for it does, on the GUI thread, and answers one
// JSON object. Nothing here keys the rig or sets it beyond what the
// window itself can: a sent line queues as a typed one does, and a QSY is
// the dial's own tune.

#include "MainFrame.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <optional>
#include <sstream>
#include <string>

#include <wx/checkbox.h>

#include "ConnectionBar.h"
#include "HostConnection.h"
#include "RigControl.h"
#include "ragtime/json/Json.h"
#include "ragtime/radio/Bands.h"

using namespace ragtime;

namespace
{
json::Value answer(bool ok)
{
    json::Value v = json::Value::object();
    v.set("ok", json::Value::of(ok));
    return v;
}

std::string fail(const std::string& why)
{
    json::Value v = answer(false);
    v.set("error", json::Value::of(why));
    return json::write(v);
}

std::string lower(std::string s)
{
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::optional<bool> onOff(const std::string& word)
{
    const std::string w = lower(word);
    if (w == "on" || w == "1" || w == "true" || w == "yes") return true;
    if (w == "off" || w == "0" || w == "false" || w == "no") return false;
    return std::nullopt;
}

json::Value gearJson(const gearbox::Gear& g)
{
    json::Value v = json::Value::object();
    v.set("number", json::Value::of(g.number));
    v.set("name", json::Value::of(g.name));
    v.set("mode", json::Value::of(g.mode));
    v.set("bps", json::Value::of(g.bitsPerSecond));
    v.set("needs_db", json::Value::of(g.threshold));
    v.set("width_hz", json::Value::of(g.widthHz));
    return v;
}
} // namespace

std::string MainFrame::controlStatus()
{
    json::Value v = answer(true);
    v.set("call", json::Value::of(prefs_.callsign));
    if (std::optional<uint64_t> hz = rig_ ? rig_->dialHz() : std::nullopt)
    {
        v.set("dial_hz", json::Value::of(*hz));
        v.set("band", json::Value::of(radio::bandOf(*hz)));
    }
    v.set("receive_only", json::Value::of(held_));
    if (held_) v.set("receive_only_why", json::Value::of(heldWhy_));
    v.set("paused", json::Value::of(paused_));
    const bool tripped = rig_ && rig_->swrTripped();
    v.set("swr_tripped", json::Value::of(tripped));
    if (tripped) v.set("swr_trip", json::Value::of(rig_->tripText()));
    v.set("auto_alc", json::Value::of(autoAlc_.enabled()));
    v.set("group_open", json::Value::of(link_.groupOpen()));
    v.set("session", json::Value::of(session_.active()));
    v.set("gear_auto", json::Value::of(gearshift_.isAuto()));
    if (std::optional<gearbox::Gear> g = gearshift_.current()) v.set("gear", gearJson(*g));
    if (std::optional<double> path = gearshift_.pathSnr())
    {
        json::Value p = json::Value::object();
        p.set("db", json::Value::of(*path));
        p.set("from", json::Value::of(gearshift_.snrFrom()));
        v.set("path", p);
    }
    v.set("roll_call", json::Value::of(chat_.whyNoRollCall().empty() ? std::string("ready") : chat_.whyNoRollCall()));
    v.set("note", json::Value::of(note_));
    return json::write(v);
}

std::string MainFrame::controlStations()
{
    const uint64_t now = HostConnection::nowMs();
    json::Value list = json::Value::array();
    for (const broadcast::Station* s : stations_.sorted(broadcast::Column::Heard, true, now))
    {
        json::Value st = json::Value::object();
        st.set("call", json::Value::of(s->call));
        st.set("status", json::Value::of(stations_.status(*s, now).word));
        st.set("heard_s_ago", json::Value::of(static_cast<double>((now - s->lastHeardMs) / 1000)));
        if (!s->snrs.empty()) st.set("snr", json::Value::of(s->snrs.back().second));
        if (!s->locator.empty()) st.set("locator", json::Value::of(s->locator));
        if (std::optional<double> km = stations_.distanceKm(*s)) st.set("km", json::Value::of(std::round(*km)));
        st.set("sessions", json::Value::of(s->acceptsSessions));
        list.items.push_back(st);
    }
    json::Value v = answer(true);
    v.set("stations", list);
    return json::write(v);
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
    std::string arg = lower(rest);

    if (verb == "status") return controlStatus();
    if (verb == "stations") return controlStations();

    if (verb == "send")
    {
        if (rest.empty()) return fail("nothing to send");
        if (!link_.groupOpen()) return fail("not on D2G (no host link)");
        if (!sendTyped(rest)) return fail("Ragtime refused the line");
        json::Value v = answer(true);
        v.set("queued", json::Value::of(rest));
        if (held_) v.set("held", json::Value::of("receive only: " + heldWhy_));
        else if (paused_) v.set("held", json::Value::of("paused"));
        return json::write(v);
    }
    if (verb == "rollcall")
    {
        if (prefs_.callsign.empty()) return fail("no callsign set");
        if (held_) return fail("receive only: " + heldWhy_);
        const std::string why = chat_.whyNoRollCall();
        checkIn();
        json::Value v = answer(true);
        v.set("sent", json::Value::of(why.empty() ? "roll call" : "check-in only: " + why));
        return json::write(v);
    }
    if (verb == "pause")
    {
        std::optional<bool> on = onOff(arg);
        if (!on) return fail("pause on|off");
        setPaused(*on);
        return controlStatus();
    }
    if (verb == "clear-trip")
    {
        if (!rig_ || !rig_->swrTripped()) return fail("no SWR trip to clear");
        // The menu's own steps, without its dialog: ragtimectl's caller
        // is the one who checked the antenna.
        rig_->clearSwrTrip();
        host_->recorder().note("rig SWR trip cleared (control socket)", HostConnection::nowMs());
        applySendGuard();
        note_ = "SWR trip cleared: sending allowed again";
        showStatus();
        showMeters();
        return controlStatus();
    }
    if (verb == "qsy")
    {
        double mhz = 0;
        try
        {
            mhz = std::stod(arg);
        }
        catch (...)
        {
            return fail("qsy MHZ, as 7.110");
        }
        if (mhz < 0.1 || mhz > 500) return fail("qsy MHZ, as 7.110");
        if (!rig_ || !rig_->canTune()) return fail("Ragtime can't tune the rig now");
        tuneRig(static_cast<uint64_t>(std::llround(mhz * 1e6)), "control socket");
        json::Value v = answer(true);
        v.set("tuning_hz", json::Value::of(static_cast<uint64_t>(std::llround(mhz * 1e6))));
        return json::write(v);
    }
    if (verb == "autoalc")
    {
        std::optional<bool> on = onOff(arg);
        if (!on) return fail("autoalc on|off");
        bar_->autoAlc->SetValue(*on);
        setAutoAlc(*on);
        return controlStatus();
    }
    if (verb == "gear")
    {
        if (arg.empty() || arg == "list")
        {
            json::Value list = json::Value::array();
            for (const gearbox::Gear& g : gearshift_.ladder()) list.items.push_back(gearJson(g));
            json::Value v = answer(true);
            v.set("auto", json::Value::of(gearshift_.isAuto()));
            if (std::optional<gearbox::Gear> g = gearshift_.current()) v.set("current", gearJson(*g));
            v.set("ladder", list);
            return json::write(v);
        }
        if (arg == "auto")
            gearshift_.setAuto(true);
        else
        {
            // A short name (G2C), a Data2G mode, or a ladder number.
            bool picked = false;
            for (const gearbox::Gear& g : gearshift_.ladder())
                if (lower(g.name) == arg || lower(g.mode) == arg || std::to_string(g.number) == arg)
                {
                    gearshift_.setAuto(false);
                    picked = gearshift_.selectGear(g.number);
                    break;
                }
            if (!picked) return fail("no gear " + rest + " (try: gear list)");
        }
        gearChanged();
        return controlStatus();
    }
    if (verb == "help" || verb.empty())
    {
        json::Value v = answer(true);
        v.set("commands", json::Value::of("status | stations | send TEXT | rollcall | pause on|off | clear-trip | "
                                          "qsy MHZ | autoalc on|off | gear [list|auto|NAME|NUMBER]"));
        return json::write(v);
    }
    return fail("unknown command " + verb + " (try: help)");
}
