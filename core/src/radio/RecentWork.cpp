#include "ragtime/radio/RecentWork.h"
#include "ragtime/Translate.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <utility>

#include "ragtime/broadcast/Stations.h"
#include "ragtime/globus/Globe.h"
#include "ragtime/radio/Bands.h"

namespace ragtime
{
namespace radio
{

namespace
{

constexpr uint64_t HOUR_MS = 60ull * 60 * 1000;

std::string days(size_t n)
{
    return subst(trn("{0} day", "{0} days", (unsigned long)n), {std::to_string(n)});
}

// Within HOUR_SPREAD of the hour now, round midnight.
bool atThisHour(uint64_t ms, int hour)
{
    int h = (int)(ms / HOUR_MS % 24);
    int apart = (h - hour + 24) % 24;
    return apart <= HOUR_SPREAD || apart >= 24 - HOUR_SPREAD;
}

} // namespace

const char* workOrderLabel(WorkOrder order)
{
    switch (order)
    {
    case WorkOrder::LikelyNow: return RT_N_("Likely now");
    case WorkOrder::MostWorked: return RT_N_("Most worked");
    case WorkOrder::Latest: return RT_N_("Latest");
    }
    return "";
}

RecentWork recentWork(const std::vector<PathEntry>& entries, uint64_t nowMs, size_t span, const std::string& bandNow,
                      WorkOrder order)
{
    RecentWork work;
    work.days = span;
    work.hour = (int)(nowMs / HOUR_MS % 24);
    work.band = bandNow;
    uint64_t since = nowMs > span * PathLog::DAY_MS ? nowMs - span * PathLog::DAY_MS : 0;

    struct Gather
    {
        std::set<uint64_t> heard, hour, worked;
        std::map<std::string, std::set<uint64_t>> hourBands;
        uint64_t lastHeardMs = 0, lastWorkedMs = 0;
        std::string locator;
        uint64_t locatorMs = 0;
        std::optional<double> snrDb;
        uint64_t snrMs = 0;
        // The newest heard burst's band and the newest contact's, each
        // with the dial read.
        std::string heardBand, workedBand;
        uint64_t heardBandMs = 0, workedBandMs = 0;
    };
    std::map<std::string, Gather> byCall;
    for (const PathEntry& e : entries)
    {
        if (e.call.empty() || e.atMs < since || e.atMs > nowMs + HOUR_MS) continue;
        Gather& g = byCall[e.call];
        uint64_t day = e.atMs / PathLog::DAY_MS;
        if (!e.locator.empty() && e.atMs >= g.locatorMs)
        {
            g.locator = e.locator;
            g.locatorMs = e.atMs;
        }
        if (e.locatorOnly) continue;
        // A heard-by line's S/N is ours at the station, not its at ours.
        if (e.snrDb && !e.heardBy && e.atMs >= g.snrMs)
        {
            g.snrDb = e.snrDb;
            g.snrMs = e.atMs;
        }
        // A session's bursts are work as well as bursts heard.
        if (e.worked || e.session)
        {
            g.worked.insert(day);
            g.lastWorkedMs = std::max(g.lastWorkedMs, e.atMs);
        }
        if (!e.band.empty())
        {
            std::string& band = e.worked ? g.workedBand : g.heardBand;
            uint64_t& bandMs = e.worked ? g.workedBandMs : g.heardBandMs;
            if (e.atMs >= bandMs)
            {
                band = e.band;
                bandMs = e.atMs;
            }
        }
        if (e.worked) continue;
        g.heard.insert(day);
        g.lastHeardMs = std::max(g.lastHeardMs, e.atMs);
        if (!atThisHour(e.atMs, work.hour)) continue;
        if (!bandNow.empty() && !e.band.empty() && e.band != bandNow) continue;
        g.hour.insert(day);
        if (!e.band.empty()) g.hourBands[e.band].insert(day);
    }

    for (auto& [call, g] : byCall)
    {
        // Only its locator came (it is in the log with a burst, unless
        // that burst is older than the span).
        if (g.heard.empty() && g.worked.empty()) continue;
        WorkRow row;
        row.call = call;
        row.heardDays = g.heard.size();
        row.hourDays = g.hour.size();
        row.workedDays = g.worked.size();
        size_t most = 0;
        for (const auto& [band, d] : g.hourBands)
        {
            // Most days, and the lower band on a tie.
            if (d.size() > most || (d.size() == most && bandOrder(band) < bandOrder(row.hourBand)))
            {
                most = d.size();
                row.hourBand = band;
            }
        }
        row.lastBand = g.heardBand.empty() ? g.workedBand : g.heardBand;
        row.lastHeardMs = g.lastHeardMs;
        row.lastWorkedMs = g.lastWorkedMs;
        row.onNow = g.lastHeardMs != 0 && g.lastHeardMs + ON_NOW_MS >= nowMs;
        row.score = (1 + row.workedDays) * (1 + row.hourDays);
        row.locator = g.locator;
        row.snrDb = g.snrDb;
        work.rows.push_back(std::move(row));
    }

    auto latest = [](const WorkRow& r) { return std::max(r.lastHeardMs, r.lastWorkedMs); };
    std::sort(work.rows.begin(), work.rows.end(), [&](const WorkRow& a, const WorkRow& b) {
        switch (order)
        {
        case WorkOrder::LikelyNow:
            return std::make_tuple(b.score, b.hourDays, b.workedDays, latest(b), a.call)
                   < std::make_tuple(a.score, a.hourDays, a.workedDays, latest(a), b.call);
        case WorkOrder::MostWorked:
            return std::make_tuple(b.workedDays, b.lastWorkedMs, b.heardDays, a.call)
                   < std::make_tuple(a.workedDays, a.lastWorkedMs, a.heardDays, b.call);
        case WorkOrder::Latest:
            break;
        }
        return std::make_tuple(latest(b), a.call) < std::make_tuple(latest(a), b.call);
    });
    return work;
}

std::string workLine(const WorkRow& row, const std::string& shownBand)
{
    std::string line;
    if (row.hourDays > 0)
    {
        line = subst(tr("At this hour {0}"), {days(row.hourDays)});
        if (!row.hourBand.empty() && row.hourBand != shownBand) line += ", " + row.hourBand;
    }
    if (row.workedDays > 0)
        line += line.empty() ? subst(tr("Worked {0}"), {days(row.workedDays)})
                             : " \xc2\xb7 " + subst(tr("worked {0}"), {std::to_string(row.workedDays)});
    if (line.empty()) line = subst(tr("Heard {0}"), {days(row.heardDays)});
    return line;
}

std::string hourSpan(int hour)
{
    char text[32];
    std::snprintf(text, sizeof text, "%02d00\xe2\x80\x93%02d00Z", (hour - HOUR_SPREAD + 24) % 24,
                  (hour + HOUR_SPREAD + 1) % 24);
    return text;
}

std::string workPlace(const WorkRow& row, const std::string& homeLocator)
{
    globus::LatLon there;
    if (!globus::locatorCentre(row.locator, there)) return "";
    std::string place = globus::tidyLocator(row.locator);
    globus::LatLon home;
    if (globus::locatorCentre(homeLocator, home))
    {
        place += " \xc2\xb7 " + globus::withThousands(std::lround(globus::distanceKm(home, there))) + " km \xc2\xb7 "
                 + std::to_string(std::lround(globus::bearingDegrees(home, there)) % 360) + "\xc2\xb0";
    }
    return place;
}

std::string workTip(const WorkRow& row, const RecentWork& work, uint64_t nowMs, const std::string& homeLocator)
{
    std::string tip = row.call;
    if (row.onNow) tip += tr(", on now");
    tip += "\n";
    std::string place = workPlace(row, homeLocator);
    tip += place.empty() ? tr("No locator heard from it.") : subst(tr("Last at {0}."), {place});
    tip += "\n";
    if (row.heardDays == 0)
    {
        tip += subst(tr("Not heard in the last {0}."), {days(work.days)});
    }
    else
    {
        tip += subst(tr("Heard on {0} of the last {1}, last {2}."),
                     {std::to_string(row.heardDays), days(work.days), broadcast::heardAgo(row.lastHeardMs, nowMs)});
        if (!row.lastBand.empty()) tip += " " + subst(tr("Last on {0}."), {row.lastBand});
        tip += "\n" + subst(tr("At this hour ({0}): "), {hourSpan(work.hour) + (work.band.empty() ? "" : ", " + work.band)});
        if (row.hourDays == 0)
            tip += tr("never.");
        else
            tip += (row.hourBand.empty() || !work.band.empty()
                        ? days(row.hourDays)
                        : subst(tr("{0}, most on {1}"), {days(row.hourDays), row.hourBand}))
                   + ".";
    }
    if (row.workedDays > 0)
    {
        tip += "\n" + subst(tr("Worked on {0}, last {1}."),
                            {days(row.workedDays), broadcast::heardAgo(row.lastWorkedMs, nowMs)});
        if (row.heardDays == 0 && !row.lastBand.empty()) tip += " " + subst(tr("Last on {0}."), {row.lastBand});
    }
    else
        tip += "\n" + tr("Not worked: no session or message with it.");
    tip += "\n" + subst(tr("Likely now: (1 + {0} worked) \xc3\x97 (1 + {1} at this hour) = {2}."),
                        {std::to_string(row.workedDays), std::to_string(row.hourDays), std::to_string(row.score)});
    return tip;
}

} // namespace radio
} // namespace ragtime
