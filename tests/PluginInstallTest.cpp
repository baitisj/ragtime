// plugin::installFolder and friends: Settings > Plugins' Install plugin...
// and Uninstall, on files in a scratch folder.
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>

#include "Check.h"
#include "ragtime/plugin/Install.h"
#include "ragtime/plugin/Manifest.h"

namespace fs = std::filesystem;
using namespace ragtime;

namespace
{

fs::path scratch(const std::string& name)
{
    fs::path dir = fs::temp_directory_path() / ("ragtime-" + name + "-test");
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    return dir;
}

void put(const fs::path& path, const std::string& text)
{
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out << text;
}

std::string read(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::string manifest(const std::string& id, const std::string& version, const std::string& program = "python3")
{
    return "{\"id\":\"" + id + "\",\"name\":\"Board\",\"version\":\"" + version + "\",\"api\":1,\"app\":3,"
           "\"run\":[\"" + program + "\",\"main.py\"]}";
}

void testInstallFromTheSource()
{
    // As in Ragtime's source: plugins/python/<plugin>/ beside plugins/python/ragtime_plugin/.
    fs::path src = scratch("install-src");
    put(src / "python" / "ragtime_plugin" / "__init__.py", "# package\n");
    put(src / "python" / "ragtime_plugin" / "__pycache__" / "x.pyc", "junk");
    put(src / "python" / "board" / "plugin.json", manifest("board", "1.0"));
    put(src / "python" / "board" / "main.py", "print('hi')\n");
    put(src / "python" / "board" / "board" / "app.py", "x = 1\n");
    put(src / "python" / "board" / "board" / "app.pyc", "junk");
    put(src / "python" / "board" / "__pycache__" / "main.cpython-312.pyc", "junk");
    fs::path plugins = scratch("install-plugins");

    plugin::Installed done;
    std::string error;
    CHECK(plugin::installFolder((src / "python" / "board").string(), plugins.string(), done, error));
    CHECK_EQ(error, std::string());
    CHECK_EQ(done.manifest.id, std::string("board"));
    CHECK(!done.replaced);
    CHECK(done.addedPackage);
    fs::path at = plugins / "board";
    CHECK_EQ(fs::path(done.folder), at);
    CHECK_EQ(read(at / "main.py"), std::string("print('hi')\n"));
    CHECK_EQ(read(at / "board" / "app.py"), std::string("x = 1\n"));
    CHECK_EQ(read(at / "ragtime_plugin" / "__init__.py"), std::string("# package\n"));
    CHECK(!fs::exists(at / "board" / "app.pyc"));
    CHECK(!fs::exists(at / "__pycache__"));
    CHECK(!fs::exists(at / "ragtime_plugin" / "__pycache__"));
    CHECK(!fs::exists(plugins / ".board.installing"));

    // Again, a newer one: replaced whole, and a file it no longer has is gone.
    put(src / "python" / "board" / "plugin.json", manifest("board", "1.1"));
    fs::remove(src / "python" / "board" / "board" / "app.py");
    CHECK(plugin::installFolder((src / "python" / "board").string(), plugins.string(), done, error));
    CHECK(done.replaced);
    CHECK_EQ(done.manifest.version, std::string("1.1"));
    CHECK(!fs::exists(at / "board" / "app.py"));
    CHECK(!fs::exists(plugins / ".board.old"));

    // Installing the installed copy onto itself is refused, and it stays.
    CHECK(!plugin::installFolder(at.string(), plugins.string(), done, error));
    CHECK(!error.empty());
    CHECK(fs::exists(at / "plugin.json"));

    // Uninstalled: the folder goes; its data is a separate matter.
    fs::path data = scratch("install-data");
    put(data / "board" / "boards" / "1.json", "{}");
    CHECK(plugin::uninstallFolder(plugins.string(), "board", error));
    CHECK(!fs::exists(at));
    CHECK(fs::exists(data / "board" / "boards" / "1.json"));
    CHECK(!plugin::uninstallFolder(plugins.string(), "board", error));
    CHECK(plugin::removeData(data.string(), "board", error));
    CHECK(!fs::exists(data / "board"));
    CHECK(!plugin::uninstallFolder(plugins.string(), "..", error));
}

void testNotAPythonPlugin()
{
    fs::path src = scratch("install-native");
    put(src / "ragtime_plugin" / "__init__.py", "# package\n");
    put(src / "game" / "plugin.json", manifest("game", "2", "bin/game"));
    put(src / "game" / "bin" / "game", "ELF");
    fs::path plugins = scratch("install-native-plugins");
    plugin::Installed done;
    std::string error;
    CHECK(plugin::installFolder((src / "game").string(), plugins.string(), done, error));
    CHECK(!done.addedPackage);
    CHECK(!fs::exists(plugins / "game" / "ragtime_plugin"));
    CHECK_EQ(read(plugins / "game" / "bin" / "game"), std::string("ELF"));
}

void testRefused()
{
    fs::path src = scratch("install-bad");
    fs::path plugins = scratch("install-bad-plugins");
    plugin::Installed done;
    std::string error;
    CHECK(!plugin::installFolder(src.string(), plugins.string(), done, error));
    CHECK(error.find("plugin.json") != std::string::npos);
    put(src / "plugin.json", "{\"id\":\"Bad Id\"}");
    CHECK(!plugin::installFolder(src.string(), plugins.string(), done, error));
    CHECK(fs::is_empty(plugins));
}

void testFindPluginFolder()
{
    fs::path root = scratch("install-find");
    CHECK_EQ(plugin::findPluginFolder(root.string()), std::string());
    put(root / "board" / "plugin.json", manifest("board", "1"));
    put(root / "README.txt", "hello");
    // The GUI file picker passes this exact path, not its containing folder.
    CHECK_EQ(fs::path(plugin::findPluginFolder((root / "board" / "plugin.json").string())),
             root / "board");
    CHECK_EQ(plugin::findPluginFolder((root / "README.txt").string()), std::string());
    CHECK_EQ(fs::path(plugin::findPluginFolder(root.string())), root / "board");
    put(root / "plugin.json", manifest("top", "1"));
    CHECK_EQ(fs::path(plugin::findPluginFolder((root / "plugin.json").string())), root);
    CHECK_EQ(fs::path(plugin::findPluginFolder(root.string())), root);
    fs::remove(root / "plugin.json");
    put(root / "other" / "plugin.json", manifest("other", "1"));
    CHECK_EQ(plugin::findPluginFolder(root.string()), std::string());    // two: which?
}

void testCommits()
{
    const std::string A = "da438c7e0f1b2a3c4d5e6f708192a3b4c5d6e7f8";
    const std::string B = "0123456789abcdef0123456789abcdef01234567";
    CHECK(plugin::validCommit("da43"));
    CHECK(plugin::validCommit(A));
    CHECK(!plugin::validCommit("da4"));
    CHECK(!plugin::validCommit(A + "0"));
    CHECK(!plugin::validCommit("da438cz"));
    CHECK_EQ(plugin::shortCommit(A), std::string("da438c7"));
    CHECK_EQ(plugin::describe("Tank Wars", "3.0-beta", A), std::string("Tank Wars 3.0-beta (da438c7)"));
    CHECK_EQ(plugin::describe("Tank Wars", "3.0-beta", ""), std::string("Tank Wars 3.0-beta"));
    CHECK_EQ(plugin::describe("", "3.0", A), std::string("3.0 (da438c7)"));

    plugin::Manifest m;
    std::string error;
    std::string text = manifest("tanks", "3.0-beta");
    CHECK(plugin::parseManifest(text.substr(0, 1) + "\"commit\":\"DA438C7\"," + text.substr(1), m, error));
    CHECK_EQ(m.commit, std::string("da438c7"));
    CHECK(!plugin::parseManifest(text.substr(0, 1) + "\"commit\":\"main\"," + text.substr(1), m, error));
    CHECK(!plugin::parseManifest(text.substr(0, 1) + "\"commit\":7," + text.substr(1), m, error));

    // A checkout's HEAD: on a branch, in packed-refs, detached, and a worktree's .git file.
    fs::path repo = scratch("git-repo");
    put(repo / ".git" / "HEAD", "ref: refs/heads/main\n");
    put(repo / ".git" / "refs" / "heads" / "main", A + "\n");
    put(repo / "plugins" / "tanks" / "plugin.json", text);
    CHECK_EQ(plugin::gitCommit((repo / "plugins" / "tanks").string()), A);
    put(repo / ".git" / "HEAD", "ref: refs/heads/packed\n");
    put(repo / ".git" / "packed-refs", "# pack-refs with: peeled fully-peeled sorted\n" + B + " refs/heads/packed\n");
    CHECK_EQ(plugin::gitCommit((repo / "plugins").string()), B);
    put(repo / ".git" / "HEAD", B + "\n");
    CHECK_EQ(plugin::gitCommit(repo.string()), B);
    put(repo / ".git" / "HEAD", "ref: refs/heads/gone\n");
    CHECK_EQ(plugin::gitCommit(repo.string()), std::string());

    fs::path tree = scratch("git-worktree");
    put(repo / ".git" / "HEAD", "ref: refs/heads/main\n");
    put(repo / ".git" / "worktrees" / "wt" / "HEAD", "ref: refs/heads/main\n");
    put(repo / ".git" / "worktrees" / "wt" / "commondir", "../..\n");
    put(tree / ".git", "gitdir: " + (repo / ".git" / "worktrees" / "wt").string() + "\n");
    put(tree / "tanks" / "plugin.json", text);
    CHECK_EQ(plugin::gitCommit((tree / "tanks").string()), A);

    // Installed from the checkout: plugin.json gets the commit, the rest kept.
    fs::path plugins = scratch("git-plugins");
    plugin::Installed done;
    CHECK(plugin::installFolder((repo / "plugins" / "tanks").string(), plugins.string(), done, error));
    CHECK(done.stamped);
    CHECK_EQ(done.manifest.commit, A);
    CHECK(plugin::parseManifest(read(plugins / "tanks" / "plugin.json"), m, error));
    CHECK_EQ(m.commit, A);
    CHECK_EQ(m.version, std::string("3.0-beta"));
    // One that names its own commit keeps it.
    put(repo / "plugins" / "own" / "plugin.json",
        "{\"commit\":\"" + B + "\"," + manifest("own", "1").substr(1));
    CHECK(plugin::installFolder((repo / "plugins" / "own").string(), plugins.string(), done, error));
    CHECK(!done.stamped);
    CHECK_EQ(done.manifest.commit, B);
    // Outside any checkout: none.
    fs::path loose = scratch("git-loose");
    put(loose / "plain" / "plugin.json", manifest("plain", "1"));
    if (plugin::gitCommit(loose.string()).empty())     // the temp folder isn't in a checkout
    {
        CHECK(plugin::installFolder((loose / "plain").string(), plugins.string(), done, error));
        CHECK(!done.stamped);
        CHECK(done.manifest.commit.empty());
    }
}

} // namespace

int main()
{
    testInstallFromTheSource();
    testNotAPythonPlugin();
    testRefused();
    testFindPluginFolder();
    testCommits();
    return ragtime_test::finish();
}
