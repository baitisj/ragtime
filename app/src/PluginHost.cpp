#include "Language.h"
#include "PluginHost.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include <wx/dir.h>
#include <wx/filename.h>
#include <wx/process.h>
#include <wx/stream.h>
#include <wx/utils.h>

#include "HostConnection.h"
#include "PluginTabs.h"
#include "Prefs.h"
#include "ragtime/plugin/Install.h"

using namespace ragtime;

// A plugin's process. wx tells it when the process ends; it tells its
// host, then goes.
class PluginProcess : public wxProcess
{
public:
    explicit PluginProcess(PluginHost* host) : wxProcess(wxPROCESS_REDIRECT), host_(host) {}

    void OnTerminate(int pid, int status) override
    {
        (void)pid;
        if (host_ != nullptr) host_->processEnded(this, status);
        delete this;
    }

    // The host is going: the process ends on its own.
    void orphan() { host_ = nullptr; }

private:
    PluginHost* host_;
};

namespace
{

std::string utf8(const wxString& s)
{
    return std::string(s.utf8_str());
}

bool readFile(const wxString& path, std::string& out)
{
    wxFile f;
    if (!wxFileName::FileExists(path) || !f.Open(path)) return false;
    wxFileOffset length = f.Length();
    if (length < 0 || length > 64 * 1024) return false;
    out.resize((size_t)length);
    return length == 0 || f.Read(&out[0], (size_t)length) == length;
}

// Reads what a stream has ready, a byte at a time, into partial lines;
// each whole line goes to line().
template <typename Fn>
void drain(wxInputStream* in, bool (wxProcess::*available)() const, wxProcess* process, std::string& partial,
           Fn line)
{
    if (in == nullptr) return;
    // A read takes what the pipe holds, up to the buffer, and never waits
    // once something is there: a byte at a time, a painted layer's frames
    // cost a system call or two a byte. A plugin that writes without end
    // doesn't keep the window.
    char buffer[16384];
    for (size_t n = 0; n < 4 * 1024 * 1024 && (process->*available)();)
    {
        in->Read(buffer, sizeof buffer);
        size_t got = in->LastRead();
        if (got == 0) break;
        n += got;
        for (size_t i = 0; i < got; i++)
        {
            char c = buffer[i];
            if (c == '\n')
            {
                if (!partial.empty() && partial.back() == '\r') partial.pop_back();
                line(partial);
                partial.clear();
            }
            else if (partial.size() < 8 * 1024 * 1024)
            {
                partial.push_back(c);
            }
        }
    }
}

} // namespace

PluginHost::PluginHost(Hooks hooks)
    : hooks_(std::move(hooks)), board_([this]() {
          plugin::Switchboard::Air air = hooks_.air;
          air.startWanted = [this](uint16_t app) { return startWanted(app); };
          return air;
      }()),
      timer_(this)
{
    pump_.SetOwner(this);
    Bind(wxEVT_TIMER, [this](wxTimerEvent& e) {
        if (&e.GetTimer() != &pump_)
        {
            tick();
            return;
        }
        if ((tabs_ == nullptr || !tabs_->any()) && !paintsGlobus())
        {
            pump_.Stop();
            return;
        }
        uint64_t now = HostConnection::nowMs();
        for (auto& p : plugins_)
            if (p->process != nullptr && p->link) readOutput(*p, now);
    });
    timer_.Start(TICK_MS);
}

PluginHost::~PluginHost()
{
    stopAll();
}

const char* PluginHost::stateName(State state)
{
    switch (state)
    {
        case State::Off:
            return RT_N_("Off");
        case State::Waiting:
            return RT_N_("Starts when needed");
        case State::Starting:
            return RT_N_("Starting");
        case State::Running:
            return RT_N_("Running");
        case State::NotAnswering:
            return RT_N_("Not answering");
        case State::Stopping:
            return RT_N_("Stopping");
        case State::Stopped:
            return RT_N_("Stopped");
        case State::Broken:
            return RT_N_("Can't start");
    }
    return "";
}

PluginHost::Plugin* PluginHost::find(const std::string& id)
{
    for (auto& p : plugins_)
    {
        if (p->manifest.id == id) return p.get();
    }
    return nullptr;
}

void PluginHost::scan()
{
    std::vector<std::pair<std::string, bool>> folders;   // folder, dev
    for (const std::string& f : devPlugins())
    {
        wxFileName dir = wxFileName::DirName(wxString::FromUTF8(f));
        dir.MakeAbsolute();
        folders.push_back({utf8(dir.GetPath()), true});
    }
    wxString root = wxString::FromUTF8(pluginsDir());
    if (wxDir::Exists(root))
    {
        wxDir dir(root);
        wxString name;
        for (bool more = dir.GetFirst(&name, wxEmptyString, wxDIR_DIRS); more; more = dir.GetNext(&name))
            folders.push_back({utf8(wxFileName::DirName(root + wxFileName::GetPathSeparator() + name).GetPath()), false});
    }

    for (const auto& [folder, dev] : folders)
    {
        bool known = false;
        for (const auto& p : plugins_) known = known || p->folder == folder;
        if (known) continue;
        auto p = std::make_unique<Plugin>();
        p->folder = folder;
        p->dev = dev;
        std::string text;
        wxFileName json(wxString::FromUTF8(folder), "plugin.json");
        if (!readFile(json.GetFullPath(), text))
        {
            p->manifestError = tr("no plugin.json there");
        }
        else if (!plugin::parseManifest(text, p->manifest, p->manifestError))
        {
            p->manifest = plugin::Manifest();
        }
        else if (!dev && p->manifest.id != utf8(wxFileName::DirName(wxString::FromUTF8(folder)).GetDirs().Last()))
        {
            p->manifestError = subst(tr("its id, {0}, isn't its folder's name"), {p->manifest.id});
        }
        else if (find(p->manifest.id) != nullptr)
        {
            // --plugin wins over one installed with the same id.
            continue;
        }
        // One run from a checkout with --plugin is the commit checked out there.
        if (dev && p->manifestError.empty() && p->manifest.commit.empty())
            p->manifest.commit = plugin::gitCommit(folder);
        if (p->manifest.id.empty())
        {
            wxFileName dir = wxFileName::DirName(wxString::FromUTF8(folder));
            p->manifest.id = utf8(dir.GetDirs().empty() ? wxString(folder) : dir.GetDirs().Last());
            p->manifest.name = p->manifest.id;
        }
        if (!p->manifestError.empty())
        {
            p->state = State::Broken;
            p->problem = p->manifestError;
        }
        else
        {
            p->on = dev || pluginOn(p->manifest.id);
            p->sends = dev || pluginSends(p->manifest.id);
            p->seals = dev || pluginSeals(p->manifest.id);
            p->hands = dev || pluginHands(p->manifest.id);
            // Unrestricted only when the operator ticks it, for --plugin too
            // (for that run).
            p->unrestricted = !dev && pluginUnrestricted(p->manifest.id);
            p->locator = dev || pluginLocator(p->manifest.id);
            p->deskRead = dev || pluginDeskRead(p->manifest.id);
            p->state = p->on ? State::Waiting : State::Off;
        }
        plugins_.push_back(std::move(p));
        Plugin& added = *plugins_.back();
        if (added.state == State::Waiting && added.manifest.start == plugin::Manifest::Start::WithRagtime)
            start(added, "with Ragtime");
    }
    if (hooks_.changed) hooks_.changed();
}

std::vector<uint16_t> PluginHost::runningApps() const
{
    std::vector<uint16_t> apps;
    for (const auto& p : plugins_)
    {
        if (p->link && p->link->started()
            && std::find(apps.begin(), apps.end(), p->manifest.app) == apps.end())
            apps.push_back(p->manifest.app);
    }
    std::sort(apps.begin(), apps.end());
    if (apps.size() > protocol::MAX_HELLO_APPS) apps.resize(protocol::MAX_HELLO_APPS);
    return apps;
}

void PluginHost::setState(Plugin& p, State state)
{
    if (p.state == state) return;
    p.state = state;
    if (hooks_.changed) hooks_.changed();
    // Started, its layers may show; stopped, they go.
    if (hooks_.globusChanged) hooks_.globusChanged();
}

void PluginHost::setOn(const std::string& id, bool on)
{
    Plugin* p = find(id);
    if (p == nullptr || p->state == State::Broken) return;
    p->on = on;
    if (!p->dev) setPluginOn(id, on);
    if (!on)
    {
        if (p->process != nullptr)
            stop(*p, false);
        else
            setState(*p, State::Off);
        return;
    }
    p->crashes = 0;
    p->problem.clear();
    if (p->process == nullptr)
    {
        setState(*p, State::Waiting);
        if (p->manifest.start == plugin::Manifest::Start::WithRagtime) start(*p, "switched on");
    }
}

void PluginHost::setSends(const std::string& id, bool sends)
{
    Plugin* p = find(id);
    if (p == nullptr) return;
    p->sends = sends;
    if (!p->dev) setPluginSends(id, sends);
    if (hooks_.changed) hooks_.changed();
}

void PluginHost::setSeals(const std::string& id, bool seals)
{
    Plugin* p = find(id);
    if (p == nullptr) return;
    p->seals = seals;
    if (!p->dev) setPluginSeals(id, seals);
    if (p->link) p->link->setSeals(seals);
    if (hooks_.changed) hooks_.changed();
}

void PluginHost::setHands(const std::string& id, bool hands)
{
    Plugin* p = find(id);
    if (p == nullptr) return;
    p->hands = hands;
    if (!p->dev) setPluginHands(id, hands);
    if (p->link) p->link->setHands(hands);
    if (hooks_.changed) hooks_.changed();
}

void PluginHost::setUnrestricted(const std::string& id, bool unrestricted)
{
    Plugin* p = find(id);
    if (p == nullptr) return;
    p->unrestricted = unrestricted;
    if (!p->dev) setPluginUnrestricted(id, unrestricted);
    if (p->link) p->link->setUnrestricted(unrestricted);
    if (hooks_.changed) hooks_.changed();
}

void PluginHost::setLocator(const std::string& id, bool locator)
{
    Plugin* p = find(id);
    if (p == nullptr) return;
    p->locator = locator;
    if (!p->dev) setPluginLocator(id, locator);
    if (p->link) p->link->setLocatorOverride(locator);
    if (!locator) setReportLocator(*p, std::string());
    if (hooks_.changed) hooks_.changed();
}

void PluginHost::setDeskRead(const std::string& id, bool deskRead)
{
    Plugin* p = find(id);
    if (p == nullptr) return;
    p->deskRead = deskRead;
    if (!p->dev) setPluginDeskRead(id, deskRead);
    if (p->link) p->link->setDeskRead(deskRead);
    if (hooks_.changed) hooks_.changed();
}

void PluginHost::setReportLocator(const Plugin& p, const std::string& locator)
{
    if (locator.empty() && reportBy_ != p.manifest.id) return;
    std::string by = locator.empty() ? std::string() : p.manifest.id;
    if (locator == reportLocator_ && by == reportBy_) return;
    reportLocator_ = locator;
    reportBy_ = by;
    if (hooks_.reportLocatorChanged)
        hooks_.reportLocatorChanged(reportLocator_, p.manifest.name.empty() ? p.manifest.id : p.manifest.name);
    if (hooks_.changed) hooks_.changed();
}

void PluginHost::restart(const std::string& id)
{
    Plugin* p = find(id);
    if (p == nullptr || p->state == State::Broken || !p->on) return;
    p->crashes = 0;
    p->problem.clear();
    if (p->process != nullptr)
        stop(*p, true);
    else
        start(*p, "restarted");
}

plugin::Link::Callbacks PluginHost::callbacksFor(Plugin& p)
{
    plugin::Link::Callbacks cb;
    Plugin* pp = &p;
    cb.write = [pp](const std::string& line) {
        if (pp->process == nullptr) return;
        wxOutputStream* out = pp->process->GetOutputStream();
        if (out != nullptr) out->Write(line.data(), line.size());
    };
    cb.requestCall = [this, pp](const std::string& call, const std::string& why) {
        // The prompt says which plugin asks: "Tic-tac-toe asks: for a game".
        std::string line = (pp->manifest.name.empty() ? pp->manifest.id : pp->manifest.name) + " asks"
                           + (why.empty() ? std::string() : ": " + why);
        return hooks_.requestCall ? hooks_.requestCall(call, line) : std::string("busy");
    };
    cb.raiseHand = [this, pp](const std::string& from, uint16_t round, uint32_t value, int& channel) {
        if (!pp->link) return std::string("hands_unavailable");
        if (!pp->sends) return std::string("held");
        return board_.raise(pp->link.get(), from, round, value, HostConnection::nowMs(), channel);
    };
    cb.reportLocator = [this, pp](const std::string& locator) {
        if (!pp->locator) return std::string("not_allowed");
        setReportLocator(*pp, locator);
        return std::string();
    };
    cb.deskState = [this, pp](const std::vector<std::string>& sections) {
        if (!pp->deskRead || !hooks_.deskState) return json::Value::object();
        return hooks_.deskState(sections);
    };
    cb.chatNote = [this, pp](const std::string& tab, const std::string& text, const std::string& call) {
        if (hooks_.chatNote) hooks_.chatNote(tab, text, call, pp->manifest.name);
    };
    cb.chatCard = [this, pp](const plugin::Card& card) {
        if (hooks_.chatCard) hooks_.chatCard(card, pp->manifest.id, pp->manifest.name);
    };
    cb.menuChanged = [this]() {
        if (hooks_.changed) hooks_.changed();
    };
    cb.globusChanged = [this]() {
        if (hooks_.globusChanged) hooks_.globusChanged();
        // A painted layer's frames come back quickly, as a tab's paints do.
        if (paintsGlobus() && !pump_.IsRunning()) pump_.Start(PUMP_MS);
    };
    // Tabs: to the notebook, with the plugin's id.
    std::string id = p.manifest.id;
    cb.globusPainted = [this, id](const std::string& layer, std::vector<plugin::PaintOp> ops) {
        if (hooks_.globusPainted) hooks_.globusPainted(id, layer, std::move(ops));
    };
    cb.tabChanged = [this, id](const std::string& tab, const plugin::TabLayout& layout, bool opened, bool focus) {
        if (tabs_ != nullptr) tabs_->changed(id, tab, layout, opened, focus);
        if (tabs_ != nullptr && !pump_.IsRunning()) pump_.Start(PUMP_MS);
    };
    cb.tabGone = [this, id](const std::string& tab) {
        if (tabs_ != nullptr) tabs_->gone(id, tab);
    };
    cb.tabRefresh = [this, id](const std::string& tab, const std::vector<std::string>& layers) {
        if (tabs_ != nullptr) tabs_->refresh(id, tab, layers);
    };
    cb.painted = [this, id](const std::string& tab, const std::string& layer, std::vector<plugin::PaintOp> ops) {
        if (tabs_ != nullptr) tabs_->painted(id, tab, layer, std::move(ops));
    };
    cb.image = [this, id](const std::string& image, const std::vector<uint8_t>& png) {
        return tabs_ != nullptr ? tabs_->image(id, image, png) : std::string("no tabs here");
    };
    cb.ask = [this, id](uint64_t token, const std::string& tab, const plugin::Form& form) {
        if (tabs_ != nullptr) tabs_->ask(id, token, tab, form);
    };
    cb.popup = [this, id](uint64_t token, const std::string& tab, const std::vector<plugin::PopupItem>& items) {
        if (tabs_ != nullptr) tabs_->popup(id, token, tab, items);
    };
    cb.bell = [this]() {
        if (tabs_ != nullptr) tabs_->bell();
    };
    cb.measure = [this](const plugin::FontSpec& font, const std::vector<std::string>& texts) {
        return tabs_ != nullptr ? tabs_->measure(font, texts) : std::vector<std::pair<double, double>>();
    };
    return cb;
}

void PluginHost::start(Plugin& p, const std::string& why)
{
    if (p.process != nullptr || p.state == State::Broken || !p.on || closing_) return;
    std::vector<std::wstring> args;
    args.push_back(wxString::FromUTF8(plugin::resolveProgram(p.manifest.run[0], p.folder)).ToStdWstring());
    for (size_t i = 1; i < p.manifest.run.size(); i++) args.push_back(wxString::FromUTF8(p.manifest.run[i]).ToStdWstring());
    std::vector<const wchar_t*> argv;
    for (const std::wstring& a : args) argv.push_back(a.c_str());
    argv.push_back(nullptr);

    wxFileName data = wxFileName::DirName(wxString::FromUTF8(pluginDataDir()));
    data.AppendDir(wxString::FromUTF8(p.manifest.id));
    data.Mkdir(wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);

    wxExecuteEnv env;
    wxGetEnvMap(&env.env);
    env.env["RAGTIME_PLUGIN_API"] = std::to_string(plugin::API_VERSION);
    env.env["RAGTIME_PLUGIN_DIR"] = wxString::FromUTF8(p.folder);
    env.env["RAGTIME_DATA_DIR"] = data.GetPath();
    env.cwd = wxString::FromUTF8(p.folder);

    p.outLine.clear();
    p.errLine.clear();
    p.link = std::make_unique<plugin::Link>(p.manifest, callbacksFor(p));
    if (hooks_.airtime) p.link->outbox().setAirtime(hooks_.airtime);
    // Its hello is answered with the station as it is now.
    if (hooks_.station) station_ = hooks_.station();
    station_.reportLocator = reportLocator_;
    p.link->setStation(station_);
    p.link->setTheme(PluginTabs::theme(), 0);
    p.link->setSeals(p.seals);
    p.link->setHands(p.hands);
    p.link->setUnrestricted(p.unrestricted);
    p.link->setLocatorOverride(p.locator);
    p.link->setDeskRead(p.deskRead);
    p.process = new PluginProcess(this);
    p.pid = wxExecute(argv.data(), wxEXEC_ASYNC | wxEXEC_HIDE_CONSOLE, p.process, &env);
    if (p.pid <= 0)
    {
        delete p.process;
        p.process = nullptr;
        p.link.reset();
        p.problem = subst(tr("couldn't start {0}"), {p.manifest.run[0]});
        setState(p, State::Broken);
        return;
    }
    board_.add(p.link.get());
    logLine(p, "-- started " + plugin::describe(p.manifest.name, p.manifest.version, p.manifest.commit) + ", " + why);
    setState(p, State::Starting);
}

void PluginHost::forget(const std::string& id)
{
    for (auto it = plugins_.begin(); it != plugins_.end(); ++it)
    {
        Plugin& p = **it;
        if (p.manifest.id != id) continue;
        if (p.process != nullptr)
        {
            if (p.link) p.link->shutdown();
            p.process->CloseOutput();
            for (int i = 0; i < 10 && wxProcess::Exists((int)p.pid); i++) wxMilliSleep(50);
            if (wxProcess::Exists((int)p.pid)) wxProcess::Kill((int)p.pid, wxSIGTERM, wxKILL_CHILDREN);
            p.process->orphan();
            p.process = nullptr;
        }
        if (p.link) board_.remove(p.link.get());
        p.link.reset();
        if (tabs_ != nullptr) tabs_->pluginGone(id);
        setReportLocator(p, std::string());
        plugins_.erase(it);
        appsMayHaveChanged();
        if (hooks_.changed) hooks_.changed();
        return;
    }
}

plugin::Link* PluginHost::link(const std::string& id)
{
    Plugin* p = find(id);
    return p != nullptr && p->process != nullptr && p->link && p->link->started() ? p->link.get() : nullptr;
}

std::string PluginHost::install(const std::string& source, std::string& installed)
{
    installed.clear();
    std::string folder = plugin::findPluginFolder(source);
    if (folder.empty()) return tr("there is no plugin.json there, or more than one");
    // Which plugin it is, so the one running is stopped before its files go.
    std::string text;
    plugin::Manifest m;
    std::string why;
    wxFileName json(wxString::FromUTF8(folder), "plugin.json");
    if (!readFile(json.GetFullPath(), text) || !plugin::parseManifest(text, m, why))
        return why.empty() ? tr("its plugin.json can't be read") : why;
    Plugin* there = find(m.id);
    if (there != nullptr && there->dev) return tr("it is running from its own folder with --plugin");
    wxFileName::Mkdir(wxString::FromUTF8(pluginsDir()), wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);
    if (there != nullptr) forget(m.id);
    plugin::Installed done;
    std::string error;
    bool ok = plugin::installFolder(folder, pluginsDir(), done, error);
    scan();
    if (!ok) return error;
    installed = done.manifest.id;
    return std::string();
}

std::string PluginHost::uninstall(const std::string& id, bool alsoData)
{
    Plugin* p = find(id);
    if (p == nullptr) return tr("no such plugin");
    if (p->dev) return tr("it is running from its own folder with --plugin");
    forget(id);
    std::string error;
    bool ok = plugin::uninstallFolder(pluginsDir(), id, error);
    if (ok)
    {
        setPluginOn(id, false);
        if (alsoData) ok = plugin::removeData(pluginDataDir(), id, error);
    }
    scan();
    return ok ? std::string() : error;
}

void PluginHost::stop(Plugin& p, bool restartAfter)
{
    if (p.process == nullptr) return;
    p.restartAfterStop = restartAfter;
    if (p.link) p.link->shutdown();
    p.stopByMs = HostConnection::nowMs() + STOP_WAIT_MS;
    setState(p, State::Stopping);
}

void PluginHost::logLine(Plugin& p, const std::string& line)
{
    p.log.push_back(line);
    while (p.log.size() > LOG_LINES) p.log.pop_front();
}

void PluginHost::readOutput(Plugin& p, uint64_t nowMs)
{
    if (p.process == nullptr) return;
    drain(p.process->GetInputStream(), &wxProcess::IsInputAvailable, p.process, p.outLine,
          [&](const std::string& line) {
              if (p.link) p.link->onLine(line, nowMs);
          });
    if (p.process == nullptr) return;
    drain(p.process->GetErrorStream(), &wxProcess::IsErrorAvailable, p.process, p.errLine,
          [&](const std::string& line) { logLine(p, line); });
}

void PluginHost::processEnded(PluginProcess* process, int status)
{
    for (auto& p : plugins_)
    {
        if (p->process != process) continue;
        // What it wrote last.
        readOutput(*p, HostConnection::nowMs());
        if (!p->outLine.empty() && p->link) p->link->onLine(p->outLine, HostConnection::nowMs());
        if (!p->errLine.empty()) logLine(*p, p->errLine);
        p->outLine.clear();
        p->errLine.clear();
        p->process = nullptr;
        ended(*p, status);
        return;
    }
}

void PluginHost::ended(Plugin& p, int status)
{
    bool stopping = p.state == State::Stopping;
    bool wasStarted = p.link && p.link->started();
    if (p.link)
    {
        // Whatever it had waiting is rejected, though nobody hears it now.
        p.link->shutdown();
        board_.remove(p.link.get());
        p.link.reset();
    }
    p.pid = 0;
    if (tabs_ != nullptr) tabs_->pluginGone(p.manifest.id);
    // What it set lasts only while it runs.
    if (!closing_) setReportLocator(p, std::string());
    logLine(p, "-- ended, status " + std::to_string(status));
    appsMayHaveChanged();
    if (closing_) return;
    if (stopping)
    {
        bool again = p.restartAfterStop;
        p.restartAfterStop = false;
        if (!p.on)
        {
            setState(p, State::Off);
            return;
        }
        if (p.state == State::Stopping && !p.problem.empty() && !again)
        {
            setState(p, State::Stopped);
            return;
        }
        setState(p, State::Waiting);
        if (again || p.manifest.start == plugin::Manifest::Start::WithRagtime) start(p, "again");
        return;
    }
    // It ended on its own: once is a crash to start again from.
    p.crashes++;
    if (p.problem.empty() || !wasStarted)
        p.problem = subst(tr("it ended by itself (status {0})"), {std::to_string(status)});
    if (p.crashes == 1 && p.on)
    {
        setState(p, State::Waiting);
        start(p, "after it ended by itself");
        return;
    }
    p.problem += tr("; Restart starts it again");
    setState(p, State::Stopped);
}

void PluginHost::appsMayHaveChanged()
{
    std::vector<uint16_t> apps = runningApps();
    if (apps == lastApps_) return;
    lastApps_ = apps;
    if (hooks_.appsChanged) hooks_.appsChanged();
}

void PluginHost::cardClicked(const std::string& plugin, const std::string& tab, const std::string& id,
                             const std::string& button)
{
    if (plugin::Link* l = link(plugin)) l->cardClicked(tab, id, button, HostConnection::nowMs());
}

bool PluginHost::opensNotices(uint16_t app) const
{
    for (const auto& p : plugins_)
        if (p->manifest.app == app && p->on && p->state != State::Broken) return true;
    return false;
}

void PluginHost::openNotice(const plugin::Notice& n)
{
    for (auto& pp : plugins_)
    {
        Plugin& p = *pp;
        if (p.manifest.app != n.app || !p.on || p.state == State::Broken) continue;
        uint64_t now = HostConnection::nowMs();
        if (p.link && p.link->started())
        {
            p.link->noticeOpened(n.path, n.from, n.to, n.text, n.time, n.data, n.ours, now);
            if (tabs_ != nullptr) tabs_->show(p.manifest.id);
            return;
        }
        p.openedNotices.push_back(n);
        while (p.openedNotices.size() > 4) p.openedNotices.erase(p.openedNotices.begin());
        if (p.process == nullptr)
        {
            if (p.state == State::Stopped)
            {
                p.crashes = 0;
                p.problem.clear();
            }
            start(p, "for its notice");
        }
        return;
    }
}

bool PluginHost::startWanted(uint16_t app)
{
    for (auto& p : plugins_)
    {
        if (p->manifest.app != app || !p->on || p->process != nullptr) continue;
        if (p->state != State::Waiting) continue;
        start(*p, "for a message that asked for it");
        return p->process != nullptr;
    }
    return false;
}

void PluginHost::setCallsign(const std::string& call)
{
    board_.setCallsign(call);
}

void PluginHost::tick()
{
    uint64_t now = HostConnection::nowMs();
    plugin::Conditions base = hooks_.conditions ? hooks_.conditions() : plugin::Conditions();
    std::string mode = hooks_.mode ? hooks_.mode() : std::string();
    plugin::Station station = hooks_.station ? hooks_.station() : plugin::Station();
    station.reportLocator = reportLocator_;
    bool newStation = station.call != station_.call || station.locator != station_.locator
                      || station.reportLocator != station_.reportLocator;
    station_ = station;
    board_.setCallsign(station.call);
    // Light or dark as it is now: a link tells its plugin only of a change.
    const plugin::Theme theme = PluginTabs::theme();

    for (auto& pp : plugins_)
    {
        Plugin& p = *pp;
        if (p.process == nullptr) continue;
        readOutput(p, now);
        if (p.process == nullptr || !p.link) continue;
        plugin::Link& link = *p.link;
        if (newStation) link.setStation(station);
        link.setTheme(theme, now);
        plugin::Conditions c = base;
        if (!p.sends && c.held == plugin::Hold::None) c.held = plugin::Hold::TurnedOff;
        link.setConditions(c, mode, now);
        link.tick(now);

        if (p.state == State::Stopping)
        {
            if (link.shutdownAnswered() || now >= p.stopByMs - STOP_WAIT_MS / 2) p.process->CloseOutput();
            if (now >= p.stopByMs) wxProcess::Kill((int)p.pid, wxSIGKILL, wxKILL_CHILDREN);
            continue;
        }
        if (link.misbehaving())
        {
            p.problem = link.problem().empty() ? tr("it wrote too many lines that weren't JSON-RPC") : link.problem();
            logLine(p, "-- stopped: " + p.problem);
            stop(p, false);
            continue;
        }
        if (!link.started())
        {
            if (!link.problem().empty() && p.problem != link.problem())
            {
                p.problem = link.problem();
                if (hooks_.changed) hooks_.changed();
            }
            continue;
        }
        // Notices clicked while it started.
        for (const plugin::Notice& n : p.openedNotices)
            link.noticeOpened(n.path, n.from, n.to, n.text, n.time, n.data, n.ours, now);
        p.openedNotices.clear();
        if (p.state == State::Starting)
        {
            std::string said = plugin::describe(link.name(), link.version(), link.commit());
            logLine(p, "-- hello from " + said
                           + (link.commitDiffers() ? ", not plugin.json's " + plugin::shortCommit(p.manifest.commit)
                                                   : std::string()));
        }
        setState(p, link.answering() ? State::Running : State::NotAnswering);
    }
    appsMayHaveChanged();
    board_.pump(now);
}

void PluginHost::burstSettled(uint64_t burst, bool sent, uint64_t nowMs)
{
    board_.burstSettled(burst, sent, (uint32_t)(nowMs / 1000), nowMs);
}

void PluginHost::sessionTransmitted(uint64_t id, uint64_t nowMs)
{
    board_.sessionTransmitted(id, (uint32_t)(nowMs / 1000));
}

void PluginHost::sessionDelivered(uint64_t id)
{
    board_.sessionDelivered(id);
}

void PluginHost::heard(plugin::Path path, const protocol::Record& record, std::optional<double> snr,
                       const std::string& locator, uint64_t nowMs, bool repaired, std::optional<link::HandRef> ref)
{
    board_.heard(path, record, (uint32_t)(nowMs / 1000), snr, locator, nowMs, repaired, ref);
}

void PluginHost::sessionStarted(const std::string& partner, bool greeted, const std::vector<uint16_t>& theirApps)
{
    for (auto& p : plugins_)
    {
        if (!p->link) continue;
        std::optional<bool> has;
        if (greeted)
            has = std::find(theirApps.begin(), theirApps.end(), p->manifest.app) != theirApps.end();
        p->link->sessionStarted(partner, has);
    }
}

void PluginHost::sessionEnded(const std::string& partner, const std::string& reason)
{
    board_.sessionEnded();
    for (auto& p : plugins_)
    {
        if (p->link) p->link->sessionEnded(partner, reason);
    }
}

std::vector<PluginHost::Submenu> PluginHost::submenus(const std::string& call) const
{
    std::vector<Submenu> out;
    for (const auto& p : plugins_)
    {
        if (!p->on || p->state == State::Broken) continue;
        Submenu s;
        s.plugin = p->manifest.id;
        s.name = p->manifest.name.empty() ? p->manifest.id : p->manifest.name;
        bool running = p->link && p->link->started();
        s.waiting = !running;
        s.greyed = running && !p->link->answering();
        if (running)
        {
            s.items = p->link->menu().shared();
            const auto& own = p->link->menu().forStation(call);
            s.items.insert(s.items.end(), own.begin(), own.end());
        }
        out.push_back(std::move(s));
    }
    return out;
}

void PluginHost::invoke(const std::string& id, const std::string& item, const std::string& call,
                        const std::string& from)
{
    Plugin* p = find(id);
    if (p == nullptr) return;
    if (item.empty() || !p->link || !p->link->started())
    {
        if (p->state == State::Stopped)
        {
            p->crashes = 0;
            p->problem.clear();
        }
        start(*p, "from its menu");
        return;
    }
    p->link->menuInvoked(item, call, from, HostConnection::nowMs());
}

std::vector<PluginHost::GlobusLayerOf> PluginHost::globusLayers() const
{
    std::vector<GlobusLayerOf> out;
    for (const auto& p : plugins_)
    {
        if (p->process == nullptr || !p->link || !p->link->started() || p->state == State::Stopping) continue;
        std::string name = p->manifest.name.empty() ? p->manifest.id : p->manifest.name;
        for (const plugin::GlobusLayer& layer : p->link->globusLayers().all())
            out.push_back({p->manifest.id, name, &layer});
    }
    return out;
}

namespace
{

plugin::GlobusSpot withMark(plugin::GlobusSpot spot, const std::string& id, const PluginHost::GlobusMarks& marks)
{
    auto it = marks.find(id);
    if (it != marks.end())
    {
        spot.markLayer = it->second.first;
        spot.markId = it->second.second;
    }
    return spot;
}

} // namespace

bool PluginHost::paintsGlobus() const
{
    for (const auto& p : plugins_)
    {
        if (p->process == nullptr || !p->link || !p->link->started()) continue;
        for (const plugin::GlobusLayer& layer : p->link->globusLayers().all())
            if (layer.painted) return true;
    }
    return false;
}

bool PluginHost::paintGlobus(const std::string& id, const std::string& layer, const plugin::GlobusFrame& frame)
{
    Plugin* p = find(id);
    if (p == nullptr || p->process == nullptr || !p->link || p->state == State::Stopping) return false;
    return p->link->paintGlobus(layer, frame, HostConnection::nowMs());
}

void PluginHost::globusClicked(const plugin::GlobusSpot& spot, const GlobusMarks& marks)
{
    uint64_t now = HostConnection::nowMs();
    for (auto& p : plugins_)
    {
        if (p->process == nullptr || !p->link || !p->link->hearsGlobusClicks()) continue;
        p->link->globusClicked(withMark(spot, p->manifest.id, marks), now);
    }
}

void PluginHost::globusHovered(const plugin::GlobusSpot& spot, const GlobusMarks& marks)
{
    uint64_t now = HostConnection::nowMs();
    for (auto& p : plugins_)
    {
        if (p->process == nullptr || !p->link || !p->link->hearsGlobusHover()) continue;
        p->link->globusHovered(withMark(spot, p->manifest.id, marks), now);
    }
}

std::vector<PluginHost::GlobusSubmenu> PluginHost::globusSubmenus() const
{
    std::vector<GlobusSubmenu> out;
    for (const auto& p : plugins_)
    {
        if (p->process == nullptr || !p->link || !p->link->started() || p->link->globusMenu().empty()) continue;
        GlobusSubmenu sub;
        sub.plugin = p->manifest.id;
        sub.name = p->manifest.name.empty() ? p->manifest.id : p->manifest.name;
        sub.greyed = p->state == State::NotAnswering;
        sub.items = p->link->globusMenu();
        out.push_back(std::move(sub));
    }
    return out;
}

void PluginHost::globusInvoke(const std::string& id, const std::string& item, const plugin::GlobusSpot& spot,
                              const GlobusMarks& marks)
{
    Plugin* p = find(id);
    if (p == nullptr || !p->link || !p->link->started()) return;
    p->link->globusMenuInvoked(item, withMark(spot, id, marks), HostConnection::nowMs());
}

void PluginHost::showWindow(const std::string& id)
{
    Plugin* p = find(id);
    if (p != nullptr && p->link && p->link->started()) p->link->raiseWindow(HostConnection::nowMs());
}

void PluginHost::stopAll()
{
    if (closing_) return;
    closing_ = true;
    timer_.Stop();
    for (auto& p : plugins_)
    {
        if (p->process == nullptr) continue;
        if (p->link) p->link->shutdown();
        p->process->CloseOutput();
    }
    // A moment to go on their own, then they are ended.
    for (int i = 0; i < 10; i++)
    {
        bool any = false;
        for (auto& p : plugins_) any = any || (p->process != nullptr && wxProcess::Exists((int)p->pid));
        if (!any) break;
        wxMilliSleep(50);
    }
    for (auto& p : plugins_)
    {
        if (p->process == nullptr) continue;
        if (wxProcess::Exists((int)p->pid)) wxProcess::Kill((int)p->pid, wxSIGTERM, wxKILL_CHILDREN);
        p->process->orphan();
        p->process = nullptr;
        if (p->link) board_.remove(p->link.get());
        p->link.reset();
    }
}
