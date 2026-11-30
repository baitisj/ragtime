// The plugins Ragtime runs (docs/PLUGINS.md): each one's folder and
// manifest, its process with stdin and stdout piped, its stderr kept as
// its log, and its plugin::Link; with one plugin::Switchboard between all
// of them and the chats. MainFrame hands this what the air brings and asks
// it for the callsign menu's submenus; the rest is here.
//
// A plugin is started as its manifest says once it is on in Settings >
// Plugins (or given with --plugin): with Ragtime, or when its submenu is
// used or a record for it asks for a start. One that crashes is started
// again once, then waits for the operator.
#ifndef RAGTIME_APP_PLUGIN_HOST_H
#define RAGTIME_APP_PLUGIN_HOST_H

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <wx/event.h>
#include <wx/timer.h>

#include "ragtime/plugin/Link.h"
#include "ragtime/plugin/Manifest.h"
#include "ragtime/plugin/Menu.h"
#include "ragtime/plugin/Outbox.h"
#include "ragtime/plugin/Switchboard.h"
#include "ragtime/protocol/Records.h"

class PluginProcess;
class PluginTabs;

class PluginHost : public wxEvtHandler
{
public:
    struct Hooks
    {
        // How things stand, asked on every tick.
        std::function<ragtime::plugin::Conditions()> conditions;
        std::function<std::string()> mode;          // the gear bursts go in now
        std::function<ragtime::plugin::Station()> station;
        // Seconds of airtime so many bytes of App record take at the gear.
        std::function<double(size_t bytes)> airtime;
        // The operator is asked to call a station: "" when the prompt is
        // up, else why not.
        std::function<std::string(const std::string& call, const std::string& why)> requestCall;
        // A line in a tab: "broadcast" or "session", with the plugin's name.
        std::function<void(const std::string& tab, const std::string& text, const std::string& call,
                           const std::string& name)>
            chatNote;
        // The Switchboard's way to the air, and the notices.
        ragtime::plugin::Switchboard::Air air;
        // The plugins running changed: the Hellos list them.
        std::function<void()> appsChanged;
        // Something Settings > Plugins shows changed.
        std::function<void()> changed;
    };

    enum class State
    {
        Off,            // switched off in Settings
        Waiting,        // on, waiting to be needed (start: when_needed)
        Starting,       // running, hello not yet answered
        Running,
        NotAnswering,   // running, a ping unanswered
        Stopping,
        Stopped,        // crashed twice, or stopped for misbehaving: waits for the operator
        Broken,         // its plugin.json can't be read, or its program can't be started
    };

    // One plugin, as Settings > Plugins lists it.
    struct Plugin
    {
        std::string folder;
        ragtime::plugin::Manifest manifest;
        std::string manifestError;      // plugin.json unreadable: why
        bool dev = false;               // given with --plugin: on for this run, not in Settings
        bool on = false;
        bool sends = true;
        bool seals = true;              // may seal, when its manifest asks to
        State state = State::Off;
        std::string problem;
        std::deque<std::string> log;    // the last LOG_LINES of stderr
        int crashes = 0;
        // While it runs.
        PluginProcess* process = nullptr;
        long pid = 0;
        std::unique_ptr<ragtime::plugin::Link> link;
        std::string outLine;            // stdout not yet a whole line
        std::string errLine;
        uint64_t stopByMs = 0;          // Stopping: killed if still there by then
        bool restartAfterStop = false;
        // An explicit Settings > Plugins Restart should also show the plugin
        // once its new process finishes the hello handshake.
        bool raiseAfterRestart = false;
    };

    static constexpr size_t LOG_LINES = 200;
    static constexpr uint64_t STOP_WAIT_MS = 3000;
    static constexpr int TICK_MS = 100;
    static constexpr int PUMP_MS = 10;

    explicit PluginHost(Hooks hooks);
    ~PluginHost() override;

    // Reads the plugins folder and the --plugin folders, and starts those
    // that start with Ragtime. Again later: new folders are added, gone
    // ones stopped.
    void scan();
    const std::vector<std::unique_ptr<Plugin>>& plugins() const { return plugins_; }
    Plugin* find(const std::string& id);
    // The app numbers of the plugins running, for the Hellos.
    std::vector<uint16_t> runningApps() const;

    // Settings > Plugins.
    void setOn(const std::string& id, bool on);
    void setSends(const std::string& id, bool sends);
    void setSeals(const std::string& id, bool seals);
    void restart(const std::string& id);
    static const char* stateName(State state);

    // Install plugin... and Uninstall (plugin::installFolder): the plugin
    // with that id is stopped and forgotten first, and the plugins folder
    // read again after. "" when done, else why not. `installed` is the
    // id that went in.
    std::string install(const std::string& source, std::string& installed);
    std::string uninstall(const std::string& id, bool alsoData);

    // What the air brought, for the Switchboard.
    void burstSettled(uint64_t burst, bool sent, uint64_t nowMs);
    void sessionTransmitted(uint64_t id, uint64_t nowMs);
    void sessionDelivered(uint64_t id);
    void heard(ragtime::plugin::Path path, const ragtime::protocol::Record& record, std::optional<double> snr,
               const std::string& locator, uint64_t nowMs, bool repaired = false);
    // A ragchew started; greeted once the partner's Hello has come, with
    // the apps it lists (and again then).
    void sessionStarted(const std::string& partner, bool greeted, const std::vector<uint16_t>& theirApps);
    void sessionEnded(const std::string& partner, const std::string& reason);
    void setCallsign(const std::string& call);

    // The callsign menu: a submenu per plugin that is on.
    struct Submenu
    {
        std::string plugin;     // its id
        std::string name;
        bool greyed = false;    // not answering
        bool waiting = false;   // not running: the submenu offers a start
        std::vector<ragtime::plugin::MenuItem> items;   // shared, then the station's own
    };
    std::vector<Submenu> submenus(const std::string& call) const;
    // A click on one of a plugin's items (or "" for its start).
    void invoke(const std::string& plugin, const std::string& item, const std::string& call,
                const std::string& from);
    void showWindow(const std::string& plugin);

    // Where plugins' tabs go (MainFrame's notebook), set once.
    void setTabs(PluginTabs* tabs) { tabs_ = tabs; }
    // A running plugin's Link, or null.
    ragtime::plugin::Link* link(const std::string& id);

    // Ragtime is closing: each plugin is asked to stop, and its stdin
    // closed; any still there when this returns is ended.
    void stopAll();

    // Called from the process when it ends.
    void processEnded(PluginProcess* process, int status);

private:
    void tick();
    void start(Plugin& p, const std::string& why);
    void stop(Plugin& p, bool restartAfter);
    // Ends its process now (a moment to go on its own first) and takes it
    // off the list.
    void forget(const std::string& id);
    void readOutput(Plugin& p, uint64_t nowMs);
    void logLine(Plugin& p, const std::string& line);
    void ended(Plugin& p, int status);
    void setState(Plugin& p, State state);
    void appsMayHaveChanged();
    bool startWanted(uint16_t app);
    ragtime::plugin::Link::Callbacks callbacksFor(Plugin& p);

    Hooks hooks_;
    ragtime::plugin::Switchboard board_;
    std::vector<std::unique_ptr<Plugin>> plugins_;
    wxTimer timer_;
    // While a plugin tab is open, plugins' output is read this often, so
    // their paint callbacks' answers show at once.
    wxTimer pump_;
    PluginTabs* tabs_ = nullptr;
    std::vector<uint16_t> lastApps_;
    ragtime::plugin::Station station_;
    bool closing_ = false;
};

#endif
