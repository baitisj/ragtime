// JSON-RPC 2.0 as plugins speak it (docs/PLUGINS.md): one JSON object a
// line, in UTF-8, ended by a newline. No sockets or processes here: lines
// in, lines out.
#ifndef RAGTIME_PLUGIN_RPC_H
#define RAGTIME_PLUGIN_RPC_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "ragtime/json/Json.h"

namespace ragtime::plugin
{

// JSON-RPC's own error codes, and Ragtime's.
enum ErrorCode : int
{
    PARSE_ERROR = -32700,
    INVALID_REQUEST = -32600,
    METHOD_NOT_FOUND = -32601,
    INVALID_PARAMS = -32602,
    INTERNAL_ERROR = -32603,    // something went wrong inside Ragtime answering
    NOT_STARTED = -32002,       // hello hasn't been answered yet
    API_NOT_SPOKEN = -32003,    // an API version Ragtime doesn't speak
    WRONG_APP = -32004,         // an app number the manifest doesn't name
    NOT_ALLOWED = -32005,       // the operator hasn't let it, or its manifest doesn't ask
};

struct Message
{
    enum class Kind
    {
        Request,        // method and id: answer it
        Notification,   // method, no id
        Result,         // an answer to one of ours
        Error,          // an error answer to one of ours, or to a line we couldn't read (null id)
        Invalid,        // not JSON-RPC: errorCode and errorMessage say why
    };
    Kind kind = Kind::Invalid;
    json::Value id;             // number or string; null for a notification
    std::string method;
    json::Value params;         // object or array, or null when absent
    json::Value result;
    int errorCode = 0;
    std::string errorMessage;
};

// Reads one line (without its newline).
Message parseMessage(const std::string& line);

// Lines to write, each ending in '\n'.
std::string requestLine(const json::Value& id, const std::string& method, const json::Value& params);
std::string notificationLine(const std::string& method, const json::Value& params);
std::string resultLine(const json::Value& id, const json::Value& result);
std::string errorLine(const json::Value& id, int code, const std::string& message);

// Splits what a pipe gives into lines. A line longer than maxLine is
// thrown away up to its newline, and counted.
class LineBuffer
{
public:
    explicit LineBuffer(size_t maxLine = 1024 * 1024) : maxLine_(maxLine) {}

    void append(const char* bytes, size_t length);
    void append(const std::string& bytes) { append(bytes.data(), bytes.size()); }
    // The whole lines so far, without their newlines (a '\r' before one is
    // dropped too); what follows the last newline waits for more.
    std::vector<std::string> takeLines();
    size_t overlong() const { return overlong_; }

private:
    size_t maxLine_;
    std::string partial_;
    bool skipping_ = false;     // inside an overlong line, until its newline
    std::vector<std::string> lines_;
    size_t overlong_ = 0;
};

} // namespace ragtime::plugin

#endif
