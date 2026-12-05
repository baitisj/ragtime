#include "ragtime/broadcast/Stations.h"
#include "ragtime/Translate.h"

#include <algorithm>
#include <cmath>

#include "ragtime/globus/Globe.h"
#include "ragtime/radio/Bands.h"

namespace ragtime
{
namespace broadcast
{

namespace
{

struct ColumnName
{
    Column column;
    const char* label;
    const char* key;
};

constexpr ColumnName COLUMN_NAMES[COLUMN_COUNT] = {
    {Column::Call, RT_N_("Call"), "call"},
    {Column::Status, RT_N_("Status"), "status"},
    {Column::Heard, RT_N_("Heard"), "heard"},
    {Column::Locator, RT_N_("Locator"), "locator"},
    {Column::Distance, RT_N_("Distance"), "distance"},
    {Column::Bearing, RT_N_("Bearing"), "bearing"},
    {Column::Key, RT_N_("Key"), "key"},
    {Column::Services, RT_N_("Services"), "services"},
    {Column::Snr, "SNR", "snr"},
    {Column::Band, RT_N_("Band"), "band"},
    {Column::Frequency, RT_N_("Frequency"), "frequency"},
};

const char* const DOT_FILLED = "\xe2\x97\x8f";  // ●
const char* const DOT_HOLLOW = "\xe2\x97\x8b";  // ○

// The order the Status column sorts in: available first.
int statusRank(const StatusView& view)
{
    if (view.word == "QRV") return 0;
    if (view.word.compare(0, 4, "QRL ") == 0 || view.word == "QRL") return 1;
    if (view.word.compare(0, 4, "QRL?") == 0) return 2;
    if (view.word == tr("No sessions")) return 3;
    return 4;
}

} // namespace

std::string qsyWhere(uint64_t hz, protocol::Status::Width width)
{
    std::string where = radio::formatMHz(hz);
    if (width == protocol::Status::Width::Narrow) return subst(tr("{0} (500 Hz)"), {where});
    if (width == protocol::Status::Width::Wide) return subst(tr("{0} (wide)"), {where});
    return where;
}

std::string columnLabel(Column column)
{
    return tr(COLUMN_NAMES[(int)column].label);
}

const char* columnKey(Column column)
{
    return COLUMN_NAMES[(int)column].key;
}

bool columnFromKey(const std::string& key, Column& out)
{
    for (const ColumnName& name : COLUMN_NAMES)
    {
        if (key == name.key)
        {
            out = name.column;
            return true;
        }
    }
    return false;
}

std::vector<Column> defaultColumns()
{
    return std::vector<Column>(ALL_COLUMNS.begin(), ALL_COLUMNS.end());
}

std::string heardAgo(uint64_t thenMs, uint64_t nowMs)
{
    uint64_t s = nowMs > thenMs ? (nowMs - thenMs) / 1000 : 0;
    if (s < 10) return tr("just now");
    if (s < 60) return subst(tr("{0} s ago"), {std::to_string(s)});
    uint64_t min = s / 60;
    if (min < 60) return subst(tr("{0} min ago"), {std::to_string(min)});
    uint64_t h = min / 60;
    if (h < 48)
    {
        std::string out = std::to_string(h) + " h";
        if (h < 10 && min % 60 != 0) out += " " + std::to_string(min % 60) + " min";
        return subst(tr("{0} ago"), {out});
    }
    return subst(trn("{0} day ago", "{0} days ago", (unsigned long)(h / 24)), {std::to_string(h / 24)});
}

//-------------------------------------------------------------------------
// The list
//-------------------------------------------------------------------------

void Stations::setMyCallsign(const std::string& callsign)
{
    me_ = protocol::normalCallsign(callsign);
    stations_.erase(std::remove_if(stations_.begin(), stations_.end(),
                                   [this](const Station& s) { return !me_.empty() && s.call == me_; }),
                    stations_.end());
    version_++;
}

void Stations::setHome(const std::string& locator)
{
    home_ = globus::tidyLocator(locator);
    version_++;
}

void Stations::clear()
{
    stations_.clear();
    if (!partner_.empty()) touch(partner_, 0);
    version_++;
}

void Stations::setPartner(const std::string& call, bool connected, uint64_t nowMs)
{
    std::string normal = protocol::normalCallsign(call);
    if (normal == me_) normal.clear();
    if (normal == partner_ && connected == partnerConnected_) return;
    partner_ = normal;
    partnerConnected_ = connected;
    if (!partner_.empty() && find(partner_) == nullptr) touch(partner_, nowMs);
    version_++;
}

const Station* Stations::find(const std::string& call) const
{
    std::string normal = protocol::normalCallsign(call);
    for (const Station& s : stations_)
    {
        if (s.call == normal) return &s;
    }
    return nullptr;
}

Station& Stations::touch(const std::string& call, uint64_t nowMs)
{
    version_++;
    for (Station& s : stations_)
    {
        if (s.call == call)
        {
            s.lastHeardMs = std::max(s.lastHeardMs, nowMs);
            return s;
        }
    }
    Station& s = stations_.emplace_back();
    s.call = call;
    s.firstHeardMs = nowMs;
    s.lastHeardMs = nowMs;
    return s;
}

Station& Stations::heardNow(const std::string& call, uint64_t nowMs)
{
    Station& s = touch(call, nowMs);
    // Only the latest hearing names the dial: a record told late (a
    // repair, say) leaves it.
    if (nowMs >= s.lastHeardMs) s.dialHz = dialHz_;
    return s;
}

bool Stations::heard(const std::string& call, uint64_t nowMs, std::optional<double> snr)
{
    std::string normal = protocol::normalCallsign(call);
    if (normal.empty() || normal == me_) return false;
    Station& s = heardNow(normal, nowMs);
    if (!snr || !std::isfinite(*snr)) return true;
    // One burst, told twice: by its HEARD line and by the Hand reference
    // its frames came with, in either order, with the same figure.
    if (s.snrDb && nowMs < s.snrMs + SAME_BURST_MS && std::fabs(*s.snrDb - *snr) < 0.05) return false;
    // A path heard long ago has changed since.
    if (s.snrDb && nowMs > s.snrMs + PATH_WINDOW_MS) s.path.clear();
    s.snrDb = snr;
    s.snrMs = nowMs;
    s.path.record(*snr);
    s.snrs.emplace_back(nowMs, *snr);
    while (!s.snrs.empty() && nowMs > s.snrs.front().first + PATH_WINDOW_MS) s.snrs.pop_front();
    return true;
}

std::optional<PathReport> Stations::pathFrom(const std::string& call, uint64_t nowMs, uint64_t windowMs) const
{
    std::string normal = protocol::normalCallsign(call);
    for (const Station& s : stations_)
    {
        if (s.call != normal) continue;
        double sum = 0.0;
        size_t n = 0;
        for (const auto& snr : s.snrs)
        {
            if (nowMs > snr.first + std::min(windowMs, PATH_WINDOW_MS)) continue;
            sum += snr.second;
            n++;
        }
        if (n == 0) return std::nullopt;
        return PathReport{s.call, sum / (double)n, n};
    }
    return std::nullopt;
}

std::optional<PathReport> Stations::weakestPath(uint64_t nowMs) const
{
    std::optional<PathReport> weakest;
    for (const Station& s : stations_)
    {
        if (!s.snrDb || nowMs > s.snrMs + PATH_WINDOW_MS) continue;
        std::optional<double> dB = s.path.average();
        if (!dB || (weakest && *dB >= weakest->dB)) continue;
        weakest = PathReport{s.call, *dB, s.path.count()};
    }
    return weakest;
}

void Stations::handCheckIn(const std::string& call, const std::string& locator, bool acceptsSessions,
                           bool automatic, uint64_t nowMs)
{
    if (call.empty() || call == me_) return;
    Station& s = heardNow(call, nowMs);
    if (!s.helloHeard) s.takes = protocol::TAKES_ALL_V0;
    s.helloHeard = true;
    s.acceptsSessions = acceptsSessions;
    s.automatic = automatic;
    std::string tidy = globus::tidyLocator(locator);
    // A Hand gives only the square: a finer locator in it stays.
    if (!tidy.empty() && s.locator.compare(0, tidy.size(), tidy) != 0) s.locator = tidy;
    s.handMs = nowMs;
    s.lastTrafficMs = nowMs;
    version_++;
}

void Stations::onRecord(const protocol::Record& record, uint64_t nowMs)
{
    const std::string& call = record.header.callsign;
    if (call.empty() || call == me_) return;
    Station& s = heardNow(call, nowMs);

    if (const protocol::Hello* hello = record.as<protocol::Hello>())
    {
        s.helloHeard = true;
        s.acceptsSessions = hello->acceptsSessions;
        s.automatic = hello->automatic;
        s.takes = hello->takes;
        std::string locator = globus::tidyLocator(hello->locator);
        if (!locator.empty()) s.locator = locator;
        s.software = hello->software;
        s.lastTrafficMs = nowMs;
    }
    else if (const protocol::Status* status = record.as<protocol::Status>())
    {
        s.statusHeard = true;
        s.state = status->state;
        s.partner = status->state == protocol::Status::State::Qrl ? status->partner : std::string();
        s.qsyHz = status->state == protocol::Status::State::Qsy ? status->qsyHz : 0;
        s.qsyWidth = status->qsyWidth;
        s.statusMs = nowMs;
    }
    else
    {
        s.lastTrafficMs = nowMs;
        if (record.as<protocol::Text>() != nullptr) s.texts++;
    }
}

//-------------------------------------------------------------------------
// What the columns show
//-------------------------------------------------------------------------

StatusView Stations::status(const Station& s, uint64_t nowMs) const
{
    using State = protocol::Status::State;
    StatusView view;
    if (!partner_.empty() && s.call == partner_)
    {
        // "QSO w/" and the other end's call, ours here, as on every row in
        // a session (Jeff, 2026-10-23).
        view.word = partnerConnected_ ? (me_.empty() ? std::string("QSO") : "QSO w/ " + me_) : tr("Calling");
        view.how = subst(partnerConnected_ ? tr("Our own session with {0}") : tr("We're calling {0}"), {s.call});
        return view;
    }
    std::string ago = s.statusHeard ? heardAgo(s.statusMs, nowMs) : std::string();
    // A QRL naming us, with no session of ours with it up: that session has
    // ended, though its QRV hasn't come (lost to the fade that ended it, or
    // it hasn't noticed yet). It isn't busy for us, so Call and Ping stay
    // open (Jeff, 2026-11-14: Ping stayed greyed after a session dropped).
    bool oursOver = s.statusHeard && s.state == State::Qrl && !me_.empty() && protocol::normalCallsign(s.partner) == me_;
    if (oursOver)
    {
        view.word = "QRV";
        view.how = subst(tr("Its QRL {0} named us, but our session with {1} has ended"), {ago, s.call});
        return view;
    }
    if (s.statusHeard && s.state == State::Qrl)
    {
        if (nowMs > s.statusMs && nowMs - s.statusMs > QRL_STALE_MS)
        {
            uint64_t min = (nowMs - s.statusMs) / 60000;
            view.word = "QRL? " + subst(tr("{0} min ago"), {std::to_string(min)});
            view.filled = false;
            view.how = subst(tr("From {0}'s QRL {1}, nothing since: probably free again"), {s.call, ago});
        }
        else
        {
            view.word = s.partner.empty() ? "QRL" : "QSO w/ " + s.partner;
            view.how = subst(tr("From {0}'s QRL, {1}"), {s.call, ago});
        }
        return view;
    }
    if (s.statusHeard && s.state == State::Qrt && s.lastTrafficMs <= s.statusMs)
    {
        view.word = "QRT";
        view.filled = false;
        view.how = subst(tr("From {0}'s QRT, {1}"), {s.call, ago});
        return view;
    }
    // A QSY: gone to another frequency, until it is heard here again.
    if (s.statusHeard && s.state == State::Qsy && s.lastTrafficMs <= s.statusMs)
    {
        std::string mhz = radio::formatMHz(s.qsyHz);
        view.word = "QSY " + mhz.substr(0, mhz.find(' '));
        view.filled = false;
        view.how = subst(tr("From {0}'s QSY {1}: moved to {2}"), {s.call, ago, qsyWhere(s.qsyHz, s.qsyWidth)});
        return view;
    }
    if (s.helloHeard && !s.acceptsSessions)
    {
        view.word = tr("No sessions");
        view.filled = false;
        view.how = subst(s.handMs != 0 ? tr("{0}'s Hand says it isn't taking sessions")
                                       : tr("{0}'s check-in says it isn't taking sessions"),
                         {s.call});
        return view;
    }
    view.word = "QRV";
    if (s.statusHeard && s.state == State::Qrv)
        view.how = subst(tr("From {0}'s QRV, {1}"), {s.call, ago});
    else
        view.how = subst(s.handMs != 0 && s.handMs >= s.lastHeardMs
                             ? tr("Checked in by Hand to our roll call {0}, with no QRL since")
                             : tr("Heard on the D2G group {0}, with no QRL since"),
                         {heardAgo(s.lastHeardMs, nowMs)});
    return view;
}

std::optional<double> Stations::distanceKm(const Station& s) const
{
    globus::LatLon from, to;
    if (!globus::locatorCentre(home_, from) || !globus::locatorCentre(s.locator, to)) return std::nullopt;
    return globus::distanceKm(from, to);
}

std::optional<double> Stations::bearingDegrees(const Station& s) const
{
    globus::LatLon from, to;
    if (!globus::locatorCentre(home_, from) || !globus::locatorCentre(s.locator, to)) return std::nullopt;
    return globus::bearingDegrees(from, to);
}

std::string Stations::cell(const Station& s, Column column, uint64_t nowMs) const
{
    switch (column)
    {
        case Column::Call:
            return s.call;
        case Column::Status:
        {
            StatusView view = status(s, nowMs);
            return std::string(view.filled ? DOT_FILLED : DOT_HOLLOW) + " " + view.word;
        }
        case Column::Heard:
            return heardAgo(s.lastHeardMs, nowMs);
        case Column::Locator:
            return s.locator;
        case Column::Distance:
        {
            std::optional<double> km = distanceKm(s);
            return km ? globus::withThousands(std::lround(*km)) + " km" : std::string();
        }
        case Column::Bearing:
        {
            std::optional<double> deg = bearingDegrees(s);
            if (!deg) return std::string();
            long rounded = std::lround(*deg) % 360;
            return std::to_string(rounded) + "\xc2\xb0";
        }
        case Column::Key:
            return std::string();
        case Column::Services:
            return s.automatic ? tr("automatic") : std::string();
        case Column::Snr:
            return s.snrDb ? gearbox::formatDb(*s.snrDb) : std::string();
        case Column::Band:
            return s.dialHz != 0 ? radio::bandOf(s.dialHz) : std::string();
        case Column::Frequency:
            return s.dialHz != 0 ? radio::formatMHz(s.dialHz) : std::string();
    }
    return std::string();
}

std::string Stations::whereLine(const Station& s) const
{
    if (s.locator.empty()) return tr("no locator");
    std::string out = s.locator;
    std::optional<double> km = distanceKm(s);
    if (km) out += " \xc2\xb7 " + globus::withThousands(std::lround(*km)) + " km";
    return out;
}

std::vector<const Station*> Stations::sorted(Column column, bool ascending, uint64_t nowMs) const
{
    std::vector<const Station*> out;
    out.reserve(stations_.size());
    for (const Station& s : stations_) out.push_back(&s);

    // Each column's key: missing values sort last whichever way, and ties
    // fall back to the newest heard.
    auto compare = [&](const Station* a, const Station* b) -> int {
        auto numbers = [](std::optional<double> x, std::optional<double> y) {
            if (!x || !y) return 0;
            return *x < *y ? -1 : (*x > *y ? 1 : 0);
        };
        switch (column)
        {
            case Column::Snr:
                return numbers(a->snrDb, b->snrDb);
            case Column::Call:
            case Column::Key:
                return a->call.compare(b->call);
            case Column::Status:
                return statusRank(status(*a, nowMs)) - statusRank(status(*b, nowMs));
            case Column::Heard:
                return a->lastHeardMs > b->lastHeardMs ? -1 : (a->lastHeardMs < b->lastHeardMs ? 1 : 0);
            case Column::Locator:
                return a->locator.compare(b->locator);
            case Column::Distance:
                return numbers(distanceKm(*a), distanceKm(*b));
            case Column::Bearing:
                return numbers(bearingDegrees(*a), bearingDegrees(*b));
            case Column::Services:
                return (int)b->automatic - (int)a->automatic;
            case Column::Band:
            {
                size_t x = radio::bandOrder(radio::bandOf(a->dialHz)), y = radio::bandOrder(radio::bandOf(b->dialHz));
                return x < y ? -1 : (x > y ? 1 : 0);
            }
            case Column::Frequency:
                return a->dialHz < b->dialHz ? -1 : (a->dialHz > b->dialHz ? 1 : 0);
        }
        return 0;
    };
    auto missing = [&](const Station* s) {
        switch (column)
        {
            case Column::Locator:
                return s->locator.empty();
            case Column::Distance:
                return !distanceKm(*s).has_value();
            case Column::Bearing:
                return !bearingDegrees(*s).has_value();
            case Column::Services:
                return !s->automatic;
            case Column::Snr:
                return !s->snrDb.has_value();
            case Column::Band:
                return s->dialHz == 0 || radio::bandOf(s->dialHz).empty();
            case Column::Frequency:
                return s->dialHz == 0;
            default:
                return false;
        }
    };

    std::stable_sort(out.begin(), out.end(), [&](const Station* a, const Station* b) {
        // The session partner is pinned at the top.
        bool pa = !partner_.empty() && a->call == partner_, pb = !partner_.empty() && b->call == partner_;
        if (pa != pb) return pa;
        bool ma = missing(a), mb = missing(b);
        if (ma != mb) return mb;
        int c = ma ? 0 : compare(a, b);
        if (c != 0) return ascending ? c < 0 : c > 0;
        if (a->lastHeardMs != b->lastHeardMs) return a->lastHeardMs > b->lastHeardMs;
        return a->call < b->call;
    });
    return out;
}

} // namespace broadcast
} // namespace ragtime
