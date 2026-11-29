// The little JSON a Station's snapshot needs, shared by its three files.
#ifndef RAGTIME_CLIENT_JSON_H
#define RAGTIME_CLIENT_JSON_H

#include <string>

namespace ragtime::client::json
{
// A JSON string that keeps UTF-8 intact, escaping only JSON's ASCII controls.
inline std::string quoted(const std::string& value)
{
    std::string out = "\"";
    constexpr char hex[] = "0123456789abcdef";
    for (unsigned char c : value)
    {
        if (c == '"' || c == '\\') { out += '\\'; out += (char)c; }
        else if (c < 32) { out += "\\u00"; out += hex[c >> 4]; out += hex[c & 15]; }
        else out += (char)c;
    }
    return out + '"';
}
inline const char* boolean(bool value) { return value ? "true" : "false"; }
} // namespace ragtime::client::json
#endif
