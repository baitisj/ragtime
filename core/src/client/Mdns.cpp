#include "ragtime/client/Mdns.h"

#include <cctype>
#include <cstddef>

namespace ragtime::client::mdns
{
namespace
{
constexpr uint16_t TYPE_A = 1, TYPE_PTR = 12, TYPE_TXT = 16, TYPE_SRV = 33, TYPE_ANY = 255;
constexpr uint16_t CLASS_IN = 1, CACHE_FLUSH = 0x8000;

std::string lower(std::string text)
{
    for (char& c : text) c = (char)std::tolower((unsigned char)c);
    return text;
}

struct Reader
{
    const std::vector<uint8_t>& p;
    size_t at = 0;
    bool bad = false;

    uint16_t u16()
    {
        if (at + 2 > p.size()) { bad = true; return 0; }
        const uint16_t v = (uint16_t)((p[at] << 8) | p[at + 1]);
        at += 2;
        return v;
    }
    uint32_t u32()
    {
        const uint32_t high = u16();
        return (high << 16) | u16();
    }
    // A name, its labels joined by dots, following compression pointers.
    std::string name()
    {
        std::string out;
        size_t pos = at;
        bool jumped = false;
        for (int hops = 0; hops < 64; hops++)
        {
            if (pos >= p.size()) break;
            const uint8_t len = p[pos];
            if (len == 0)
            {
                if (!jumped) at = pos + 1;
                return out;
            }
            if ((len & 0xc0) == 0xc0)
            {
                if (pos + 1 >= p.size()) break;
                const size_t target = (size_t)((len & 0x3f) << 8 | p[pos + 1]);
                if (!jumped) at = pos + 2;
                jumped = true;
                pos = target;
                continue;
            }
            if ((len & 0xc0) != 0 || pos + 1 + len > p.size()) break;
            if (!out.empty()) out += '.';
            out.append(reinterpret_cast<const char*>(&p[pos + 1]), len);
            pos += 1 + (size_t)len;
        }
        bad = true;
        return out;
    }
};

void put16(std::vector<uint8_t>& out, uint16_t v)
{
    out.push_back((uint8_t)(v >> 8));
    out.push_back((uint8_t)v);
}

void put32(std::vector<uint8_t>& out, uint32_t v)
{
    put16(out, (uint16_t)(v >> 16));
    put16(out, (uint16_t)v);
}

void putLabel(std::vector<uint8_t>& out, const std::string& label)
{
    const size_t n = label.size() > 63 ? 63 : label.size();
    out.push_back((uint8_t)n);
    out.insert(out.end(), label.begin(), label.begin() + (std::ptrdiff_t)n);
}

// A dotted name; instance, if given, goes first as one label whatever it holds.
void putName(std::vector<uint8_t>& out, const std::string& dotted, const std::string& instance = std::string())
{
    if (!instance.empty()) putLabel(out, instance);
    size_t start = 0;
    while (start < dotted.size())
    {
        size_t dot = dotted.find('.', start);
        if (dot == std::string::npos) dot = dotted.size();
        putLabel(out, dotted.substr(start, dot - start));
        start = dot + 1;
    }
    out.push_back(0);
}

void record(std::vector<uint8_t>& out, uint16_t type, uint16_t klass, uint32_t ttl, const std::vector<uint8_t>& data)
{
    put16(out, type);
    put16(out, klass);
    put32(out, ttl);
    put16(out, (uint16_t)data.size());
    out.insert(out.end(), data.begin(), data.end());
}
} // namespace

std::string hostLabel(const std::string& call)
{
    std::string out;
    for (char c : call)
    {
        const unsigned char u = (unsigned char)c;
        if (std::isalnum(u)) out += (char)std::tolower(u);
        else if (!out.empty() && out.back() != '-') out += '-';
    }
    while (!out.empty() && out.back() == '-') out.pop_back();
    return out.substr(0, 63);
}

Asked asks(const std::vector<uint8_t>& packet, const Service& service, uint16_t fromPort)
{
    Asked result;
    Reader r{packet};
    result.id = r.u16();
    const uint16_t flags = r.u16();
    const uint16_t questions = r.u16();
    r.u16();
    r.u16();
    r.u16();
    if (r.bad || (flags & 0x8000) != 0) return result; // a response, not a query
    const std::string type = lower(service.type + ".local");
    const std::string instance = lower(service.instance + "." + service.type + ".local");
    const std::string host = lower(service.host + ".local");
    for (uint16_t q = 0; q < questions && !r.bad; q++)
    {
        const std::string name = lower(r.name());
        const uint16_t qtype = r.u16();
        const uint16_t qclass = r.u16();
        if (r.bad) break;
        const bool any = qtype == TYPE_ANY;
        if ((name == type && (qtype == TYPE_PTR || any)) ||
            (name == instance && (qtype == TYPE_SRV || qtype == TYPE_TXT || any)) ||
            (name == host && (qtype == TYPE_A || any)))
        {
            result.asks = true;
            if (qclass & 0x8000) result.unicast = true;
        }
    }
    if (fromPort != PORT) result.unicast = true;
    if (fromPort == PORT) result.id = 0;
    return result;
}

std::vector<uint8_t> answer(const Service& service, uint32_t ttl, uint16_t id)
{
    std::vector<uint8_t> out;
    put16(out, id);
    put16(out, 0x8400); // a response, authoritative
    put16(out, 0);
    put16(out, 4);
    put16(out, 0);
    put16(out, 0);
    const std::string type = service.type + ".local";
    const std::string host = service.host + ".local";
    std::vector<uint8_t> data;
    // PTR: the type names the instance.
    putName(out, type);
    putName(data, type, service.instance);
    record(out, TYPE_PTR, CLASS_IN, ttl, data);
    // SRV: the instance's port and computer.
    putName(out, type, service.instance);
    data.clear();
    put16(data, 0);
    put16(data, 0);
    put16(data, service.port);
    putName(data, host);
    record(out, TYPE_SRV, CLASS_IN | CACHE_FLUSH, ttl, data);
    // TXT.
    putName(out, type, service.instance);
    data.clear();
    for (const std::string& t : service.txt) putLabel(data, t.size() > 255 ? t.substr(0, 255) : t);
    if (data.empty()) data.push_back(0);
    record(out, TYPE_TXT, CLASS_IN | CACHE_FLUSH, ttl, data);
    // A: the computer's address.
    putName(out, host);
    data.assign(service.address.begin(), service.address.end());
    record(out, TYPE_A, CLASS_IN | CACHE_FLUSH, ttl, data);
    return out;
}

std::vector<uint8_t> query(const std::string& type)
{
    std::vector<uint8_t> out;
    put16(out, 0);
    put16(out, 0);
    put16(out, 1);
    put16(out, 0);
    put16(out, 0);
    put16(out, 0);
    putName(out, type + ".local");
    put16(out, TYPE_PTR);
    put16(out, CLASS_IN);
    return out;
}

std::optional<Found> found(const std::vector<uint8_t>& packet, const std::string& type)
{
    Reader r{packet};
    r.u16();
    const uint16_t flags = r.u16();
    const uint16_t questions = r.u16();
    const uint16_t answers = r.u16();
    const uint16_t authority = r.u16();
    const uint16_t additional = r.u16();
    if (r.bad || (flags & 0x8000) == 0) return std::nullopt;
    for (uint16_t q = 0; q < questions && !r.bad; q++)
    {
        r.name();
        r.u16();
        r.u16();
    }
    const std::string wanted = lower(type + ".local");
    std::string instanceName, target;
    Found f;
    bool havePort = false, haveAddress = false;
    struct A { std::string name; std::array<uint8_t, 4> address; };
    std::vector<A> addresses;
    struct Srv { std::string name; uint16_t port; std::string target; };
    std::vector<Srv> services;
    const int total = answers + authority + additional;
    for (int i = 0; i < total && !r.bad; i++)
    {
        const std::string name = r.name();
        const uint16_t rtype = r.u16();
        r.u16();
        r.u32();
        const uint16_t length = r.u16();
        if (r.bad || r.at + length > packet.size()) return std::nullopt;
        const size_t end = r.at + length;
        if (rtype == TYPE_PTR && lower(name) == wanted)
        {
            Reader d{packet, r.at};
            instanceName = d.name();
        }
        else if (rtype == TYPE_SRV)
        {
            Reader d{packet, r.at};
            d.u16();
            d.u16();
            const uint16_t port = d.u16();
            services.push_back({lower(name), port, lower(d.name())});
        }
        else if (rtype == TYPE_A && length == 4)
        {
            addresses.push_back({lower(name), {packet[r.at], packet[r.at + 1], packet[r.at + 2], packet[r.at + 3]}});
        }
        r.at = end;
    }
    if (instanceName.empty()) return std::nullopt;
    for (const auto& s : services)
    {
        if (s.name != lower(instanceName)) continue;
        f.port = s.port;
        f.host = s.target;
        havePort = true;
    }
    for (const auto& a : addresses)
    {
        if (havePort && a.name == f.host)
        {
            f.address = a.address;
            haveAddress = true;
        }
    }
    if (!havePort || !haveAddress) return std::nullopt;
    const auto dot = instanceName.size() > wanted.size() ? instanceName.size() - wanted.size() - 1 : 0;
    f.instance = instanceName.substr(0, dot);
    return f;
}
} // namespace ragtime::client::mdns
