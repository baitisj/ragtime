#include "ragtime/radio/RigFilter.h"
#include "ragtime/Translate.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace ragtime
{
namespace radio
{

namespace
{

bool knob(double value)
{
    return std::fabs(value) <= 1.0;
}

std::string ifHz(int hz)
{
    char text[32];
    std::snprintf(text, sizeof text, "%+d Hz", hz);
    return text;
}

} // namespace

bool pbtCentred(double value)
{
    // A knob's middle is 128 / 255; one step either side is still the middle.
    return knob(value) ? std::fabs(value - 0.5) <= 1.5 / 255.0 : std::fabs(value) < 1.0;
}

std::string pbtText(double value)
{
    char text[32];
    if (knob(value))
        std::snprintf(text, sizeof text, "%.2f", value);
    else
        std::snprintf(text, sizeof text, "%+.0f Hz", value);
    return text;
}

std::string describe(const RigFilter& filter)
{
    const std::string dot = " \xc2\xb7 ";
    std::string out = filter.mode;
    if (filter.widthHz > 0) out += (out.empty() ? "" : dot) + subst(tr("{0} Hz filter"), {std::to_string(filter.widthHz)});
    if (filter.pbtIn || filter.pbtOut)
    {
        const bool centred = (!filter.pbtIn || pbtCentred(*filter.pbtIn)) && (!filter.pbtOut || pbtCentred(*filter.pbtOut));
        std::string pbt = tr("PBT centred");
        if (!centred)
        {
            pbt = "PBT";
            if (filter.pbtIn) pbt += " " + subst(tr("in {0}"), {pbtText(*filter.pbtIn)});
            if (filter.pbtIn && filter.pbtOut) pbt += ",";
            if (filter.pbtOut) pbt += " " + subst(tr("out {0}"), {pbtText(*filter.pbtOut)});
        }
        out += (out.empty() ? "" : dot) + pbt;
    }
    if (filter.ifShiftHz && !filter.pbtIn && !filter.pbtOut)
        out += (out.empty() ? "" : dot) +
               (*filter.ifShiftHz == 0 ? tr("IF shift centred") : subst(tr("IF shift {0}"), {ifHz(*filter.ifShiftHz)}));
    if (filter.notchOn && *filter.notchOn)
    {
        char raw[32];
        std::string text;
        if (filter.notchRaw)
        {
            std::snprintf(raw, sizeof raw, "%.2f", *filter.notchRaw);
            text = subst(tr("notch {0}"), {raw});
        }
        else if (filter.notchHz)
            text = subst(tr("notch {0} Hz"), {std::to_string(*filter.notchHz)});
        else
            text = tr("notch on");
        out += (out.empty() ? "" : dot) + text;
        if (filter.notchWidth && filter.notchWidths > 1)
            out += " " + subst(tr("(width {0} of {1})"),
                               {std::to_string(*filter.notchWidth + 1), std::to_string(filter.notchWidths)});
    }
    return out;
}

std::string ifShiftText(const RigFilter& filter)
{
    return filter.ifShiftHz ? "IF " + ifHz(*filter.ifShiftHz) : std::string();
}

std::string notchText(const RigFilter& filter)
{
    if (!filter.notchOn) return std::string();
    if (!*filter.notchOn) return "NF off";
    const std::string width = filter.notchWidth && filter.notchWidths > 1
                                  ? " W" + std::to_string(*filter.notchWidth) + "/" + std::to_string(filter.notchWidths)
                                  : std::string();
    if (filter.notchRaw) return "NF " + pbtText(*filter.notchRaw) + width;
    if (filter.notchHz) return "NF " + std::to_string(*filter.notchHz) + " Hz" + width;
    return "NF on" + width;
}

bool notchWidthName(const std::string& name)
{
    auto has = [&name](const char* part) { return name.find(part) != std::string::npos; };
    const bool endsW = name.size() >= 2 && name.compare(name.size() - 2, 2, "_W") == 0;
    return has("NOTCH") && (has("WIDTH") || endsW) && !has("APF") && !has("CONTOUR");
}

} // namespace radio
} // namespace ragtime
