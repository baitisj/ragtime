#include "ragtime/plugin/Manifest.h"

#include <cctype>
#include <cmath>
#include <utility>

#include "ragtime/json/Json.h"

namespace ragtime::plugin
{

bool validPluginId(const std::string& id)
{
    if (id.empty() || id.size() > 32 || id[0] == '-') return false;
    for (char c : id)
    {
        bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
        if (!ok) return false;
    }
    return true;
}

bool validCommit(const std::string& commit)
{
    if (commit.size() < 4 || commit.size() > 40) return false;
    for (char c : commit)
    {
        if (!std::isxdigit((unsigned char)c)) return false;
    }
    return true;
}

std::string shortCommit(const std::string& commit)
{
    return commit.substr(0, 7);
}

std::string describe(const std::string& name, const std::string& version, const std::string& commit)
{
    std::string s = name;
    if (!version.empty()) s += (s.empty() ? "" : " ") + version;
    if (!commit.empty()) s += (s.empty() ? "(" : " (") + shortCommit(commit) + ")";
    return s;
}

bool parseManifest(const std::string& text, Manifest& out, std::string& error)
{
    json::Value v;
    std::string why;
    if (!json::parse(text, v, &why))
    {
        error = "plugin.json isn't JSON: " + why;
        return false;
    }
    if (!v.isObject())
    {
        error = "plugin.json isn't a JSON object";
        return false;
    }
    Manifest m;
    auto needString = [&](const char* key, std::string& field) {
        const std::string* s = v.stringAt(key);
        if (s == nullptr || s->empty())
        {
            error = std::string("plugin.json needs \"") + key + "\", a string";
            return false;
        }
        field = *s;
        return true;
    };
    if (!needString("id", m.id) || !needString("name", m.name) || !needString("version", m.version)) return false;
    if (!validPluginId(m.id))
    {
        error = "plugin.json's id must be lower-case letters, digits and '-', at most 32";
        return false;
    }
    auto api = v.numberAt("api");
    if (!api || *api != std::floor(*api) || *api < 1 || *api > 1000)
    {
        error = "plugin.json needs \"api\", a whole number";
        return false;
    }
    m.api = (int)*api;
    auto app = v.numberAt("app");
    if (!app || *app != std::floor(*app) || *app < 1 || *app > 0xFFFE)
    {
        error = "plugin.json needs \"app\", its app number, 1 to 65534";
        return false;
    }
    m.app = (uint16_t)*app;
    const json::Value* run = v.arrayAt("run");
    if (run == nullptr || run->items.empty())
    {
        error = "plugin.json needs \"run\", the program and its arguments";
        return false;
    }
    for (const json::Value& part : run->items)
    {
        if (!part.isString() || (m.run.empty() && part.string.empty()))
        {
            error = "plugin.json's \"run\" must be strings, the first not empty";
            return false;
        }
        m.run.push_back(part.string);
    }
    if (const std::string* start = v.stringAt("start"))
    {
        if (*start == "with_ragtime") m.start = Manifest::Start::WithRagtime;
        else if (*start == "when_needed") m.start = Manifest::Start::WhenNeeded;
        else
        {
            error = "plugin.json's \"start\" must be \"with_ragtime\" or \"when_needed\"";
            return false;
        }
    }
    if (const json::Value* uses = v.arrayAt("uses"))
    {
        for (const json::Value& use : uses->items)
        {
            if (use.isString()) m.uses.push_back(use.string);
        }
    }
    if (const json::Value* commit = v.member("commit"))
    {
        if (!commit->isString() || !validCommit(commit->string))
        {
            error = "plugin.json's \"commit\" must be a git commit: 4 to 40 hex digits";
            return false;
        }
        for (char c : commit->string) m.commit += (char)std::tolower((unsigned char)c);
    }
    if (const std::string* url = v.stringAt("url")) m.url = *url;
    if (const json::Value* seals = v.member("seals"))
    {
        if (!seals->isBool())
        {
            error = "plugin.json's \"seals\" must be true or false";
            return false;
        }
        m.seals = seals->boolean;
    }
    if (const json::Value* hands = v.member("hands"))
    {
        if (!hands->isBool())
        {
            error = "plugin.json's \"hands\" must be true or false";
            return false;
        }
        m.hands = hands->boolean;
    }
    if (const json::Value* locator = v.member("locator"))
    {
        if (!locator->isBool())
        {
            error = "plugin.json's \"locator\" must be true or false";
            return false;
        }
        m.locator = locator->boolean;
    }
    if (const json::Value* desk = v.member("desk"))
    {
        // Only "read" for now: operating the desk is not a plugin's to ask.
        if (!desk->isString() || desk->string != "read")
        {
            error = "plugin.json's \"desk\" must be \"read\"";
            return false;
        }
        m.deskRead = true;
    }
    out = std::move(m);
    return true;
}

std::string resolveProgram(const std::string& program, const std::string& folder)
{
    bool absolute = !program.empty() && (program[0] == '/' || program[0] == '\\' ||
                                         (program.size() > 2 && program[1] == ':' &&
                                          (program[2] == '\\' || program[2] == '/')));
    if (absolute) return program;
    bool hasSeparator = program.find('/') != std::string::npos || program.find('\\') != std::string::npos;
    if (!hasSeparator || folder.empty()) return program;
    std::string base = folder;
    if (base.back() != '/' && base.back() != '\\') base += '/';
    std::string rest = program;
    if (rest.compare(0, 2, "./") == 0 || rest.compare(0, 2, ".\\") == 0) rest = rest.substr(2);
    return base + rest;
}

} // namespace ragtime::plugin
