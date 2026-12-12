#include "ragtime/text/PlainText.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ragtime
{
namespace text
{

namespace
{

// The length of the UTF-8 character at p, and its code point; 0 when the
// bytes there aren't one (a stray continuation byte, an overlong form, a
// surrogate, past U+10FFFF, or cut short).
size_t utf8At(const uint8_t* p, size_t left, uint32_t& cp)
{
    uint8_t b = p[0];
    if (b < 0x80)
    {
        cp = b;
        return 1;
    }
    size_t n = 0;
    uint32_t min = 0;
    if ((b & 0xE0) == 0xC0)
    {
        n = 2;
        cp = b & 0x1F;
        min = 0x80;
    }
    else if ((b & 0xF0) == 0xE0)
    {
        n = 3;
        cp = b & 0x0F;
        min = 0x800;
    }
    else if ((b & 0xF8) == 0xF0)
    {
        n = 4;
        cp = b & 0x07;
        min = 0x10000;
    }
    else
    {
        return 0;
    }
    if (left < n) return 0;
    for (size_t i = 1; i < n; i++)
    {
        if ((p[i] & 0xC0) != 0x80) return 0;
        cp = (cp << 6) | (p[i] & 0x3F);
    }
    if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return 0;
    return n;
}

bool isControl(uint32_t cp)
{
    return cp < 0x20 || cp == 0x7F || (cp >= 0x80 && cp <= 0x9F);
}

bool isBlank(const std::string& line)
{
    return std::all_of(line.begin(), line.end(), [](char c) { return c == ' ' || c == '\t'; });
}

} // namespace

std::string cleanPlain(const uint8_t* bytes, size_t length)
{
    std::string out;
    out.reserve(length);
    bool bad = false;   // in a run of bytes that aren't UTF-8
    size_t i = 0;
    while (i < length)
    {
        uint32_t cp = 0;
        size_t n = utf8At(bytes + i, length - i, cp);
        if (n == 0)
        {
            if (!bad) out += "\xEF\xBF\xBD";
            bad = true;
            i++;
            continue;
        }
        bad = false;
        if (cp == '\t' || !isControl(cp)) out.append(reinterpret_cast<const char*>(bytes + i), n);
        i += n;
    }
    return out;
}

bool looksLikePlainText(const uint8_t* bytes, size_t length)
{
    if (length == 0) return false;
    size_t controls = 0;
    bool readable = false;
    size_t i = 0;
    while (i < length)
    {
        uint32_t cp = 0;
        size_t n = utf8At(bytes + i, length - i, cp);
        if (n == 0) return false;
        if (isControl(cp))
        {
            if (cp != '\t' && cp != '\r' && cp != '\n') controls += n;
        }
        else if (cp != ' ')
        {
            readable = true;
        }
        i += n;
    }
    return readable && controls * 10 <= length;
}

void PlainLines::feed(const uint8_t* bytes, size_t length, uint64_t nowMs)
{
    if (binary_ || length == 0) return;
    lastMs_ = nowMs;
    bytes_ += length;
    for (size_t i = 0; i < length; i++)
    {
        uint8_t b = bytes[i];
        if (!decided_)
        {
            sniff_.push_back(b);
            if (sniff_.size() >= SNIFF_BYTES)
            {
                decide();
                if (binary_) return;
            }
        }
        if (b == '\n')
        {
            if (!lastCr_) endLine();
            lastCr_ = false;
        }
        else if (b == '\r')
        {
            endLine();
            lastCr_ = true;
        }
        else
        {
            lastCr_ = false;
            partial_ += (char)b;
            if (partial_.size() >= MAX_LINE)
            {
                // Cut on a character's edge, never inside one: a
                // character not yet whole waits for the next line.
                size_t cut = partial_.size();
                size_t last = cut - 1;
                while (last > 0 && (partial_[last] & 0xC0) == 0x80) last--;
                uint8_t lead = (uint8_t)partial_[last];
                size_t want = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
                if (last + want > cut && last > 0) cut = last;
                std::string rest = partial_.substr(cut);
                partial_.resize(cut);
                endLine();
                partial_ = std::move(rest);
            }
        }
        if (binary_) return;
    }
}

void PlainLines::tick(uint64_t nowMs)
{
    if (!partial_.empty() && nowMs >= lastMs_ + IDLE_MS) endLine();
}

void PlainLines::flush()
{
    if (!partial_.empty()) endLine();
    lastCr_ = false;
}

std::vector<std::string> PlainLines::take()
{
    if (!decided_ || binary_) return {};
    std::vector<std::string> out;
    out.swap(lines_);
    return out;
}

void PlainLines::reset()
{
    *this = PlainLines();
}

void PlainLines::endLine()
{
    if (!decided_) decide();
    if (binary_) return;
    std::string line = cleanPlain(reinterpret_cast<const uint8_t*>(partial_.data()), partial_.size());
    partial_.clear();
    while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) line.pop_back();
    if (!isBlank(line)) lines_.push_back(std::move(line));
}

void PlainLines::decide()
{
    decided_ = true;
    size_t odd = 0;
    size_t i = 0;
    while (i < sniff_.size())
    {
        uint32_t cp = 0;
        size_t n = utf8At(sniff_.data() + i, sniff_.size() - i, cp);
        if (n == 0)
        {
            // A character cut short at the sniff's end isn't odd.
            if (sniff_.size() - i < 4 && (sniff_[i] & 0xC0) == 0xC0)
            {
                bool rest = true;
                for (size_t k = i + 1; k < sniff_.size(); k++) rest = rest && (sniff_[k] & 0xC0) == 0x80;
                if (rest) break;
            }
            odd++;
            i++;
            continue;
        }
        if (isControl(cp) && cp != '\t' && cp != '\r' && cp != '\n') odd += n;
        i += n;
    }
    binary_ = !sniff_.empty() && odd * 4 > sniff_.size();
    sniff_.clear();
    sniff_.shrink_to_fit();
    if (binary_)
    {
        partial_.clear();
        lines_.clear();
    }
}

} // namespace text
} // namespace ragtime
