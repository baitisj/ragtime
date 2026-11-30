#include "ragtime/plugin/Install.h"

#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>
#include <initializer_list>

#include "ragtime/files/SessionFiles.h"

namespace ragtime::plugin
{

namespace fs = std::filesystem;

namespace
{

bool readText(const fs::path& path, std::string& out)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

bool leftOut(const fs::path& name)
{
    std::string s = files::utf8FromPath(name);
    if (s == "__pycache__" || s == ".git") return true;
    return s.size() > 4 && s.compare(s.size() - 4, 4, ".pyc") == 0;
}

std::string trimmed(std::string s)
{
    while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
    size_t at = 0;
    while (at < s.size() && std::isspace((unsigned char)s[at])) at++;
    return s.substr(at);
}

bool fullCommit(const std::string& s)
{
    return s.size() == 40 && validCommit(s);
}

// plugin.json's text with "commit" put in first, its layout kept.
std::string withCommit(const std::string& text, const std::string& commit)
{
    size_t brace = text.find('{');
    if (brace == std::string::npos) return text;
    return text.substr(0, brace + 1) + "\n  \"commit\": \"" + commit + "\"," + text.substr(brace + 1);
}

// Copies the folder `from` into `to`, which is made. Links to folders are
// not followed, so a loop can't run on.
bool copyFolder(const fs::path& from, const fs::path& to, std::string& error)
{
    std::error_code ec;
    fs::create_directories(to, ec);
    if (ec)
    {
        error = "can't make " + files::utf8FromPath(to) + ": " + ec.message();
        return false;
    }
    for (fs::directory_iterator it(from, ec), end; !ec && it != end; it.increment(ec))
    {
        const fs::path& p = it->path();
        if (leftOut(p.filename())) continue;
        std::error_code e;
        if (it->is_symlink(e) && it->is_directory(e)) continue;
        if (it->is_directory(e))
        {
            if (!copyFolder(p, to / p.filename(), error)) return false;
        }
        else if (it->is_regular_file(e))
        {
            fs::copy_file(p, to / p.filename(), fs::copy_options::overwrite_existing, e);
            if (e)
            {
                error = "can't copy " + files::utf8FromPath(p) + ": " + e.message();
                return false;
            }
        }
    }
    if (ec)
    {
        error = "can't read " + files::utf8FromPath(from) + ": " + ec.message();
        return false;
    }
    return true;
}

bool isPython(const Manifest& m)
{
    if (m.run.empty()) return false;
    const std::string& program = m.run[0];
    return program == "python3" || program == "python" || program == "py";
}

bool hasPackage(const fs::path& folder)
{
    std::error_code ec;
    return fs::is_regular_file(folder / "ragtime_plugin" / "__init__.py", ec);
}

} // namespace

std::string findPluginFolder(const std::string& root)
{
    fs::path base = files::pathFromUtf8(root);
    std::error_code ec;
    // Settings > Plugins picks a *file* (plugin.json), whereas installing
    // a ZIP passes an unpacked directory. Accept both through this same
    // discovery path; other file types aren't plugin manifests.
    if (fs::is_regular_file(base, ec))
        return base.filename() == "plugin.json" ? files::utf8FromPath(base.parent_path()) : std::string();
    if (fs::is_regular_file(base / "plugin.json", ec)) return root;
    std::string found;
    for (fs::directory_iterator it(base, ec), end; !ec && it != end; it.increment(ec))
    {
        std::error_code e;
        if (!it->is_directory(e) || !fs::is_regular_file(it->path() / "plugin.json", e)) continue;
        if (!found.empty()) return std::string();
        found = files::utf8FromPath(it->path());
    }
    return found;
}

std::string gitCommit(const std::string& folder)
{
    std::error_code ec;
    fs::path dir = fs::weakly_canonical(fs::absolute(files::pathFromUtf8(folder), ec), ec);
    if (ec) return std::string();
    fs::path gitDir;
    for (;;)
    {
        fs::path git = dir / ".git";
        if (fs::is_directory(git, ec))
        {
            gitDir = git;
            break;
        }
        std::string text;
        if (fs::is_regular_file(git, ec) && readText(git, text))
        {
            // A worktree's or a submodule's: "gitdir: <path>".
            text = trimmed(text);
            if (text.compare(0, 8, "gitdir: ") != 0) return std::string();
            fs::path to = files::pathFromUtf8(trimmed(text.substr(8)));
            gitDir = to.is_absolute() ? to : dir / to;
            break;
        }
        if (!dir.has_parent_path() || dir.parent_path() == dir) return std::string();
        dir = dir.parent_path();
    }
    std::string head;
    if (!readText(gitDir / "HEAD", head)) return std::string();
    head = trimmed(head);
    if (head.compare(0, 5, "ref: ") != 0) return fullCommit(head) ? head : std::string();
    const std::string ref = trimmed(head.substr(5));
    // A worktree keeps its branches in the main checkout's .git.
    fs::path common = gitDir;
    std::string commonDir;
    if (readText(gitDir / "commondir", commonDir))
    {
        fs::path to = files::pathFromUtf8(trimmed(commonDir));
        common = to.is_absolute() ? to : gitDir / to;
    }
    for (const fs::path& base : {gitDir, common})
    {
        std::string hash;
        if (readText(base / files::pathFromUtf8(ref), hash) && fullCommit(trimmed(hash))) return trimmed(hash);
    }
    std::string packed;
    if (readText(common / "packed-refs", packed))
    {
        size_t at = 0;
        while (at < packed.size())
        {
            size_t end = packed.find('\n', at);
            std::string line = trimmed(packed.substr(at, end == std::string::npos ? std::string::npos : end - at));
            at = end == std::string::npos ? packed.size() : end + 1;
            if (line.size() > 41 && line[40] == ' ' && line.substr(41) == ref && fullCommit(line.substr(0, 40)))
                return line.substr(0, 40);
        }
    }
    return std::string();
}

bool installFolder(const std::string& source, const std::string& plugins, Installed& out, std::string& error)
{
    out = Installed();
    fs::path from = files::pathFromUtf8(source);
    std::string text;
    if (!readText(from / "plugin.json", text))
    {
        error = "there is no plugin.json in " + source;
        return false;
    }
    if (!parseManifest(text, out.manifest, error)) return false;
    const std::string& id = out.manifest.id;
    if (!validPluginId(id))
    {
        error = "its id isn't one a folder can be named";
        return false;
    }

    std::error_code ec;
    fs::path root = files::pathFromUtf8(plugins);
    fs::path target = root / files::pathFromUtf8(id);
    fs::path fromAbs = fs::weakly_canonical(fs::absolute(from, ec), ec);
    if (!ec && fs::exists(target, ec) && fs::equivalent(fromAbs, target, ec))
    {
        error = "it is installed from there already";
        return false;
    }

    fs::path fresh = root / ("." + id + ".installing");
    fs::path old = root / ("." + id + ".old");
    fs::remove_all(fresh, ec);
    fs::remove_all(old, ec);
    if (!copyFolder(from, fresh, error))
    {
        fs::remove_all(fresh, ec);
        return false;
    }
    if (out.manifest.commit.empty())
    {
        std::string commit = gitCommit(source);
        if (!commit.empty())
        {
            std::ofstream json(fresh / "plugin.json", std::ios::binary | std::ios::trunc);
            json << withCommit(text, commit);
            if (!json.flush())
            {
                error = "can't write its plugin.json";
                fs::remove_all(fresh, ec);
                return false;
            }
            out.manifest.commit = commit;
            out.stamped = true;
        }
    }
    if (isPython(out.manifest) && !hasPackage(fresh))
    {
        fs::path up = fromAbs.parent_path();
        for (const fs::path& near : {up, up.parent_path()})
        {
            if (near.empty() || !hasPackage(near)) continue;
            if (!copyFolder(near / "ragtime_plugin", fresh / "ragtime_plugin", error))
            {
                fs::remove_all(fresh, ec);
                return false;
            }
            out.addedPackage = true;
            break;
        }
    }

    if (fs::exists(target, ec))
    {
        fs::rename(target, old, ec);
        if (ec)
        {
            error = "can't move the plugin that is there: " + ec.message();
            fs::remove_all(fresh, ec);
            return false;
        }
        out.replaced = true;
    }
    fs::rename(fresh, target, ec);
    if (ec)
    {
        error = "can't put it in the plugins folder: " + ec.message();
        std::error_code e;
        if (out.replaced) fs::rename(old, target, e);
        fs::remove_all(fresh, e);
        out.replaced = false;
        return false;
    }
    fs::remove_all(old, ec);
    out.folder = files::utf8FromPath(target);
    return true;
}

bool uninstallFolder(const std::string& plugins, const std::string& id, std::string& error)
{
    if (!validPluginId(id))
    {
        error = "no such plugin";
        return false;
    }
    std::error_code ec;
    fs::path target = files::pathFromUtf8(plugins) / files::pathFromUtf8(id);
    if (!fs::exists(target, ec))
    {
        error = "it isn't in the plugins folder";
        return false;
    }
    fs::remove_all(target, ec);
    if (ec)
    {
        error = "can't remove " + files::utf8FromPath(target) + ": " + ec.message();
        return false;
    }
    return true;
}

bool removeData(const std::string& dataDir, const std::string& id, std::string& error)
{
    if (!validPluginId(id))
    {
        error = "no such plugin";
        return false;
    }
    std::error_code ec;
    fs::remove_all(files::pathFromUtf8(dataDir) / files::pathFromUtf8(id), ec);
    if (ec)
    {
        error = "can't remove what it saved: " + ec.message();
        return false;
    }
    return true;
}

} // namespace ragtime::plugin
