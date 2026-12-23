// A plugin's plugin.json (docs/PLUGINS.md, "Installing"): what it is,
// its app number, and how to start it.
#ifndef RAGTIME_PLUGIN_MANIFEST_H
#define RAGTIME_PLUGIN_MANIFEST_H

#include <cstdint>
#include <string>
#include <vector>

namespace ragtime::plugin
{

// The API versions this Ragtime speaks.
constexpr int API_VERSION = 1;

struct Manifest
{
    enum class Start
    {
        WithRagtime,
        WhenNeeded,
    };

    std::string id;                 // the folder's name
    std::string name;
    std::string version;            // its friendly version: "3.0-beta"
    std::string commit;             // the git commit it was built from, lower-case hex, or ""
    int api = API_VERSION;
    uint16_t app = 0;
    std::vector<std::string> run;   // the program and its arguments, as written
    Start start = Start::WhenNeeded;
    std::vector<std::string> uses;  // "broadcast", "session", "menu"
    std::string url;
    bool seals = false;             // it sends some messages sealed ("seals": true)
    bool hands = false;             // it asks for Hands and raises them ("hands": true)
    // It may set the locator reports go with, for this run ("locator": true;
    // docs/PLUGINS.md, "Where reports come from").
    bool locator = false;
    // It may read the station's state with state.get ("desk": "read";
    // docs/PLUGINS.md, "Reading the station"), once the operator ticks it.
    bool deskRead = false;
};

// Reads plugin.json's text. False, with a reason for the operator in
// error, when it isn't one: not JSON, a field missing or of the wrong
// type, an id that isn't lower-case letters, digits and '-' (at most 32),
// app 0 or 0xFFFF, an empty run.
bool parseManifest(const std::string& text, Manifest& out, std::string& error);

// A commit as plugin.json and hello give it: 4 to 40 hex digits.
bool validCommit(const std::string& commit);

// Its first 7 digits, as git shows a commit: "da438c7".
std::string shortCommit(const std::string& commit);

// "Tank Wars 3.0-beta (da438c7)": the name, the version, and the commit
// when there is one.
std::string describe(const std::string& name, const std::string& version, const std::string& commit);

// A manifest's id is one of these: lower-case letters, digits and '-',
// 1 to 32 of them, not starting with '-'.
bool validPluginId(const std::string& id);

// The program to run: run[0] made absolute against the plugin's folder
// when it is a relative path with a separator in it ("bin/game",
// "./game"); a bare name ("python3") is left for the system to find.
std::string resolveProgram(const std::string& program, const std::string& folder);

} // namespace ragtime::plugin

#endif
