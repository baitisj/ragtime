// Ragtime's end of one plugin's JSON-RPC (docs/PLUGINS.md): it reads the
// plugin's lines, answers its requests, keeps its outbox and menu, and
// writes it what Ragtime hears and how its messages fare. The app runs
// the process and feeds this its lines; this never touches a process, a
// socket or a clock.
#ifndef RAGTIME_PLUGIN_LINK_H
#define RAGTIME_PLUGIN_LINK_H

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "ragtime/json/Json.h"
#include "ragtime/plugin/Globus.h"
#include "ragtime/plugin/Manifest.h"
#include "ragtime/plugin/Menu.h"
#include "ragtime/plugin/Outbox.h"
#include "ragtime/plugin/Rpc.h"
#include "ragtime/plugin/Tab.h"
#include "ragtime/protocol/Records.h"

namespace ragtime::plugin
{

// Ragtime pings a started plugin this often, and counts it as not
// answering when a ping waits this long.
constexpr uint64_t PING_EVERY_MS = 30 * 1000;
constexpr uint64_t PING_WAIT_MS = 10 * 1000;
// Lines that aren't JSON-RPC: this many in BAD_LINES_MS and the plugin is
// stopped.
constexpr size_t MAX_BAD_LINES = 10;
constexpr uint64_t BAD_LINES_MS = 60 * 1000;
// chat.note: at most one in this long, and so many characters.
constexpr uint64_t NOTE_GAP_MS = 2000;
constexpr size_t MAX_NOTE = 200;
// chat.card (docs/PLUGINS.md, "Cards in chat"): a picture of at most
// this many units a side, this many ops, and buttons; a card shown again
// under its id within CARD_UPDATE_MS waits for the rest of it (only the
// latest kept); the ids of this many cards are remembered for updates.
constexpr int MAX_CARD_WIDTH = 480;
constexpr int MAX_CARD_HEIGHT = 360;
constexpr size_t MAX_CARD_OPS = 20000;
constexpr size_t MAX_CARD_BUTTONS = 4;
constexpr size_t MAX_CARD_LABEL = 24;
constexpr uint64_t CARD_UPDATE_MS = 250;
constexpr size_t CARDS_REMEMBERED = 64;
// Records remembered so one heard twice goes to the plugin once.
constexpr size_t HEARD_REMEMBERED = 512;
// A paint callback not answered in this long is asked again when the tab
// next needs it.
constexpr uint64_t PAINT_WAIT_MS = 5000;

struct Station
{
    Station() = default;
    Station(std::string call_, std::string locator_, std::string reportLocator_ = std::string())
        : call(std::move(call_)), locator(std::move(locator_)), reportLocator(std::move(reportLocator_))
    {
    }

    std::string call;
    std::string locator;
    // The locator reports go with for now, set by a plugin for this run
    // (station.report_locator), or "" for the operator's own.
    std::string reportLocator;
};

// The mouse on a tab's canvas, in its pixels from the top left.
struct PointerEvent
{
    std::string what;       // "down", "up", "move", "double", "wheel", "leave"
    int button = 0;         // 1 left, 2 middle, 3 right; 0 for none
    double x = 0, y = 0;
    double wheel = 0;       // "wheel": steps, up positive
    bool shift = false, ctrl = false, alt = false;
};

// A key pressed on a tab's canvas.
struct KeyEvent
{
    std::string key;        // "a", "Left", "Enter", "F5"...
    std::string text;       // what it types, if anything
    bool shift = false, ctrl = false, alt = false;
    bool repeat = false;    // held down
};

// A card in the Broadcast or Session tab, this station's only: a line,
// and under it a picture the plugin paints and up to four buttons.
struct CardButton
{
    std::string id;
    std::string label;
};

struct Card
{
    std::string tab;                // "broadcast" or "session"
    std::string id;                 // the plugin's name for it, "" for none: shown again, it is replaced
    std::string text;               // the line, as a chat.note's
    std::string call;               // the station it is about, if any
    int width = 0, height = 0;      // the picture's, in units; 0 for none
    Colour background;              // the picture's, under the ops
    std::vector<PaintOp> ops;
    std::vector<CardButton> buttons;
    bool update = false;            // it replaces a card shown before under its id
};

// A Hand window an App record heard came with (docs/PLUGINS.md, "Hands"):
// its plugin may answer with hands.raise until raiseWithinS have passed.
struct HeardHands
{
    uint16_t round = 0;
    double delayS = 0.0;
    int channels = 0;
    double raiseWithinS = 0.0;      // from when it was heard
    std::string cannot;             // why no Hand can be raised for it, "" when one can
};

// A Hand heard in a window of ours.
struct HandHeard
{
    uint64_t id = 0;                // the send that asked for the window
    uint16_t round = 0;
    std::string call;               // empty when only the hash came, with hash set
    std::optional<uint32_t> hash;
    uint32_t value = 0;
    std::optional<double> snr;
    int channel = 0;
    int lateMs = 0;
};

// An App record for this plugin, heard.
struct Heard
{
    Path path = Path::Broadcast;
    protocol::Header header;        // the sender's callsign, seq and time
    protocol::App app;
    uint32_t heardS = 0;            // when we heard it, Unix seconds
    std::optional<double> snr;
    std::string locator;            // the sender's, when known
    bool repaired = false;          // rebuilt from a seal's repairs, not heard as sent
    std::optional<HeardHands> hands;
};

// The sections state.get gives, in the order a whole answer has them:
// "station", "link", "rig", "gear", "stations", "ragchew".
const std::vector<std::string>& deskSections();

class Link
{
public:
    struct Callbacks
    {
        // A line for the plugin's stdin, with its newline.
        std::function<void(const std::string& line)> write;
        // Ask the operator to call a station for a ragchew: "" when the
        // prompt is up, else why not ("busy", "host_down", "bad_call").
        std::function<std::string(const std::string& call, const std::string& why)> requestCall;
        // A local line in the Broadcast or Session tab.
        std::function<void(const std::string& tab, const std::string& text, const std::string& call)> chatNote;
        // A card for the Broadcast or Session tab (chat.card).
        std::function<void(const Card& card)> chatCard;
        // The plugin's menu changed.
        std::function<void()> menuChanged;
        // Its layers on Globus, whether it listens there, or its items on
        // the globe's menu changed (docs/PLUGINS.md, "Globus").
        std::function<void()> globusChanged;
        // A painted layer's frame answered (globus.paint): its drawing, in
        // the window's pixels, to replay over the globe.
        std::function<void(const std::string& layer, std::vector<PaintOp> ops)> globusPainted;

        // Tabs (docs/PLUGINS.md, "Tabs"). A tab opened, or what it holds
        // changed: `opened` the first time; `focus` when the plugin asks
        // for it to be shown.
        std::function<void(const std::string& tab, const TabLayout& layout, bool opened, bool focus)> tabChanged;
        // The plugin closed one.
        std::function<void(const std::string& tab)> tabGone;
        // The plugin says these layers changed (all of them when empty):
        // the app calls paint() for each, with the canvas's size.
        std::function<void(const std::string& tab, const std::vector<std::string>& layers)> tabRefresh;
        // A paint callback answered: a layer's drawing, to replay.
        std::function<void(const std::string& tab, const std::string& layer, std::vector<PaintOp> ops)> painted;
        // A picture for its drawing, by id: "" when the app can show it,
        // else why not.
        std::function<std::string(const std::string& id, const std::vector<uint8_t>& png)> image;
        // A form, or a popup menu, to show: answered later with
        // answerAsk() or answerPopup() and the token.
        std::function<void(uint64_t token, const std::string& tab, const Form& form)> ask;
        std::function<void(uint64_t token, const std::string& tab, const std::vector<PopupItem>& items)> popup;
        std::function<void()> bell;
        // hands.raise: a Hand answering from's window round with value.
        // "" when it waits with the host (channel set), else why not.
        std::function<std::string(const std::string& from, uint16_t round, uint32_t value, int& channel)> raiseHand;
        // station.report_locator (docs/PLUGINS.md, "Where reports come
        // from"): the locator reports go with until Ragtime closes, tidied
        // ("JO22ab"), or "" to go back to the operator's own. "" when done,
        // else why not. Asked only of a plugin that may.
        std::function<std::string(const std::string& locator)> reportLocator;
        // state.get (docs/PLUGINS.md, "Reading the station"): the sections
        // asked for, each by its name in deskSections(), as one object.
        // Asked only of a plugin that may read the station.
        std::function<json::Value(const std::vector<std::string>& sections)> deskState;
        // Each text's width and height in pixels in this font, as the
        // paint would draw it.
        std::function<std::vector<std::pair<double, double>>(const FontSpec& font, const std::vector<std::string>& texts)>
            measure;
    };

    Link(Manifest manifest, Callbacks callbacks, Limits limits = Limits());

    const Manifest& manifest() const { return manifest_; }
    Outbox& outbox() { return outbox_; }
    const PluginMenu& menu() const { return menu_; }

    // What the plugin said of itself in hello.
    const std::string& name() const { return name_; }
    const std::string& version() const { return version_; }
    // The commit its hello named, else its plugin.json's; "" for none.
    const std::string& commit() const { return commit_.empty() ? manifest_.commit : commit_; }
    // Its hello named a commit its plugin.json doesn't: a copy changed
    // since it was installed, or a build of its own.
    bool commitDiffers() const;
    // hello answered: the plugin may send, and hears what comes.
    bool started() const { return started_; }
    // It answers pings (true until a ping goes unanswered).
    bool answering() const { return answering_; }
    // Too many lines that weren't JSON-RPC: stop it.
    bool misbehaving() const { return misbehaving_; }
    // The last thing that went wrong, in words for Settings > Plugins.
    const std::string& problem() const { return problem_; }
    bool shutdownAnswered() const { return shutdownAnswered_; }
    // The negotiated max_data.
    size_t maxBroadcast() const { return maxBroadcast_; }
    size_t maxSession() const { return maxSession_; }

    // Ragtime's side of things. Each tells the plugin, once started, when
    // what it knows changes.
    void setStation(const Station& station);
    // Light or dark, and the theme's colours. A change is told to a running
    // plugin (theme.changed), and every layer it has painted is asked again.
    void setTheme(const Theme& theme, uint64_t nowMs);
    const Theme& theme() const { return theme_; }
    void setConditions(const Conditions& conditions, const std::string& mode, uint64_t nowMs);
    // Whether it may send sealed: its manifest asks ("seals": true) and
    // the operator lets it (Settings > Plugins). The plugin hears it in
    // hello's answer and in limits.
    void setSeals(bool may);
    bool seals() const { return outbox_.seals(); }
    // Whether it may use Hands: its manifest asks ("hands": true) and the
    // operator lets it (Settings > Plugins). Told as seals is.
    void setHands(bool may);
    bool hands() const { return outbox_.hands(); }
    // Whether it may set the locator reports go with: its manifest asks
    // ("locator": true) and the operator lets it (Settings > Plugins).
    // Told as seals is (locator_override).
    void setLocatorOverride(bool may);
    bool locatorOverride() const { return locatorOverride_; }
    // Whether it may read the station's state with state.get: its manifest
    // asks ("desk": "read") and the operator lets it (its Permissions
    // window, off by default). Told as seals is (desk_read).
    void setDeskRead(bool may);
    bool deskRead() const { return deskRead_; }
    // Unrestricted airtime (Outbox::setUnrestricted), the operator's
    // choice: the plugin hears it in transport's budget.
    void setUnrestricted(bool unrestricted) { outbox_.setUnrestricted(unrestricted); }

    // A line from the plugin's stdout, without its newline.
    void onLine(const std::string& line, uint64_t nowMs);

    void heard(const Heard& heard, uint64_t nowMs);
    // Hands (docs/PLUGINS.md, "Hands"): one heard in a window of ours; the
    // window over ("done", "no_window", "lost", "not_sent") with how many
    // were heard and how much of its head our own burst cut off; and how a
    // Hand of ours went ("sent", "dropped", "refused").
    void handHeard(const HandHeard& hand);
    void handsEnded(uint64_t id, uint16_t round, const std::string& outcome, size_t heard, int shortMs);
    void handRaised(const std::string& from, uint16_t round, const std::string& state, int channel);
    void sessionStarted(const std::string& partner, std::optional<bool> hasApp);
    void sessionEnded(const std::string& partner, const std::string& reason);
    void menuInvoked(const std::string& item, const std::string& call, const std::string& from, uint64_t nowMs);
    void raiseWindow(uint64_t nowMs);
    // The operator clicked the plugin's name on one of its notices in a
    // tab (notice.opened): the record's sender, `to`, words, header time
    // and data, ours when we sent it.
    void noticeOpened(Path path, const std::string& from, const std::string& to, const std::string& text,
                      uint32_t time, const std::vector<uint8_t>& data, bool ours, uint64_t nowMs);

    // The operator clicked a card's picture (button "") or one of its
    // buttons (card.clicked).
    void cardClicked(const std::string& tab, const std::string& id, const std::string& button, uint64_t nowMs);

    // Globus (docs/PLUGINS.md, "Globus"). Its layers; whether it hears
    // clicks and hover there; its items on the globe's menu.
    const GlobusLayers& globusLayers() const { return globus_; }
    bool hearsGlobusClicks() const { return started_ && (globusClicks_ || globus_.wantsClicks()); }
    bool hearsGlobusHover() const { return started_ && globusHover_; }
    const std::vector<MenuItem>& globusMenu() const { return globusMenu_; }
    // A click on the globe (globus.clicked), sent when it listens; it
    // counts as the operator using the plugin.
    void globusClicked(const GlobusSpot& spot, uint64_t nowMs);
    // The pointer over the globe, or off it (globus.hover), sent when it
    // listens and what is under the pointer changed, at most one in
    // HOVER_GAP_MS (the latest goes at tick()).
    void globusHovered(const GlobusSpot& spot, uint64_t nowMs);
    // An item of its picked on the globe's menu: menu.invoked from
    // "globus", with the place and the station there.
    void globusMenuInvoked(const std::string& item, const GlobusSpot& spot, uint64_t nowMs);
    // Asks the plugin to paint a frame of one of its painted layers
    // (globus.paint). One frame of a layer is asked at a time: false, and
    // nothing asked, while one is out, unless it has waited PAINT_WAIT_MS.
    bool paintGlobus(const std::string& layer, const GlobusFrame& frame, uint64_t nowMs);

    // Tabs. What each open tab holds, as the plugin last said, with the
    // operator's choices since.
    const std::map<std::string, TabLayout>& tabs() const { return tabs_; }
    // Asks the plugin to paint a layer of a tab at this size (pixels, and
    // the screen's scale). One paint per layer is asked at a time; asked
    // again meanwhile, the latest size is asked once the first answers.
    void paint(const std::string& tab, const std::string& layer, double width, double height, double scale,
               uint64_t nowMs);
    void pointer(const std::string& tab, const PointerEvent& event, uint64_t nowMs);
    void key(const std::string& tab, const KeyEvent& event, uint64_t nowMs);
    // A control used: a button (null value), a choice or menu item
    // (string), a check (bool), an entry's Enter (string).
    // `what` says more where a control can be used two ways: a list's
    // "pick" or "open" (a double click), a live entry's or slider's
    // "change" (as it moves) or "done".
    void control(const std::string& tab, const std::string& id, const json::Value& value, uint64_t nowMs,
                 const std::string& what = std::string());
    // The operator closed a tab.
    void closeTab(const std::string& tab, uint64_t nowMs);
    // A form's answer: the fields' values, or null for Cancel.
    void answerAsk(uint64_t token, const std::optional<json::Value>& values, uint64_t nowMs);
    // A popup's answer: the item picked, or "" for none.
    void answerPopup(uint64_t token, const std::string& item, uint64_t nowMs);

    // The messages that may go now: the app makes App records of them and
    // hands them to its chat, then reports back below.
    // handsFree: a Hand window could be had now (Outbox::release).
    std::vector<Release> release(uint64_t nowMs, bool riding = false, bool handsFree = false);
    // madeS is the record's header time (what the far end's `message`
    // says as `time`), or 0 if unknown.
    void transmitted(uint64_t id, uint32_t timeS, uint32_t madeS = 0);
    void delivered(uint64_t id);
    void sealed(uint64_t id);
    void failed(uint64_t id, Reason reason, uint64_t nowMs);

    // Pings, holds that time out, and the send.state lines they make.
    void tick(uint64_t nowMs);
    // Asks the plugin to stop; everything not yet on the air is rejected.
    void shutdown();

private:
    void handleRequest(const Message& m, uint64_t nowMs);
    void handleNotification(const Message& m, uint64_t nowMs);
    void handleAnswer(const Message& m);
    void badLine(const std::string& why, uint64_t nowMs);

    void hello(const Message& m);
    void send(const Message& m, uint64_t nowMs);
    void menuSet(const Message& m, bool forStation);
    void globusMethod(const Message& m);
    void sendHover(const GlobusSpot& spot);
    void chatNote(const Message& m, uint64_t nowMs);
    void chatCard(const Message& m, uint64_t nowMs);
    void showCard(Card card, uint64_t nowMs);
    void requestCall(const Message& m);
    void raiseHand(const Message& m, uint64_t nowMs);
    void reportLocator(const Message& m);
    void stateGet(const Message& m);
    void notifyLimits();
    // tab.*: answered when a request; a notification that can't be done
    // is noted as the problem.
    void tabMethod(const Message& m, uint64_t nowMs, bool isRequest);
    std::string tabOpen(const json::Value& p, bool& opened);
    std::string tabUpdate(const json::Value& p);
    void sendPaint(const std::string& tab, const std::string& layer, uint64_t nowMs);
    void painted(uint64_t id, const Message& m, uint64_t nowMs);
    void globusPainted(uint64_t id, const Message& m);
    // A painted layer's frames stop being asked for: it went, or holds
    // marks now.
    void forgetGlobusPaint(const std::string& layer);
    void touched(uint64_t nowMs);

    void write(const std::string& line);
    void notify(const std::string& method, const json::Value& params);
    void answer(const json::Value& id, const json::Value& result);
    void refuse(const json::Value& id, int code, const std::string& message);
    uint64_t request(const std::string& method, const json::Value& params);
    void flushChanges();
    void updateRoom();
    // forChange: the clocks left out, what ends them put in, to tell a
    // change by.
    json::Value transportValue(uint64_t nowMs, bool forChange = false) const;
    json::Value maxDataValue() const;

    Manifest manifest_;
    Callbacks callbacks_;
    Outbox outbox_;
    PluginMenu menu_;
    GlobusLayers globus_;
    bool globusClicks_ = false;     // globus.listen on
    bool globusHover_ = false;      // globus.listen hover
    bool locatorOverride_ = false;  // may set the locator reports go with
    bool deskRead_ = false;         // may read the station (state.get)
    std::vector<MenuItem> globusMenu_;
    HoverGate hoverGate_;

    std::string name_;
    std::string version_;
    std::string commit_;            // hello's
    bool started_ = false;
    bool answering_ = true;
    bool misbehaving_ = false;
    bool shutdownAnswered_ = false;
    bool stopping_ = false;
    std::string problem_;
    size_t pluginMax_ = 0;          // the plugin's own max_data, 0 for none
    size_t maxBroadcast_ = 0;
    size_t maxSession_ = 0;

    Station station_;
    Theme theme_;
    Conditions conditions_;
    std::string mode_;
    std::string lastTransport_;     // the last transport's change key, to send it only on a change

    uint64_t nextRequest_ = 1;
    std::map<uint64_t, std::string> pending_;   // our requests waiting: id, method
    uint64_t pingId_ = 0;
    uint64_t pingSentMs_ = 0;
    uint64_t lastPingMs_ = 0;
    bool pingedEver_ = false;
    uint64_t lastNowMs_ = 0;

    std::deque<uint64_t> badLines_;
    bool notedEver_ = false;
    uint64_t lastNoteMs_ = 0;
    std::deque<std::string> cardIds_;               // named cards shown, oldest first
    std::map<std::string, uint64_t> cardShownMs_;   // id: when last shown
    std::map<std::string, Card> cardsHeld_;         // id: an update waiting out CARD_UPDATE_MS

    // Tabs.
    struct LayerPaint
    {
        uint64_t asked = 0;         // the request out, 0 for none
        uint64_t askedMs = 0;
        bool again = false;         // asked for meanwhile
        double width = 0, height = 0, scale = 1;
    };
    std::map<std::string, TabLayout> tabs_;
    std::map<std::pair<std::string, std::string>, LayerPaint> paints_;      // (tab, layer)
    std::map<uint64_t, std::pair<std::string, std::string>> paintAsked_;   // request id: (tab, layer)
    // Globus's painted layers: the frame out for each (request id, when),
    // and the layer each request is for.
    std::map<std::string, std::pair<uint64_t, uint64_t>> globusPaints_;
    std::map<uint64_t, std::string> globusPaintAsked_;
    std::map<std::string, size_t> images_;      // id: bytes
    uint64_t nextToken_ = 1;
    std::map<uint64_t, json::Value> asks_;      // token: the plugin's request id, for forms and popups

    using HeardKey = std::tuple<std::string, uint32_t, uint32_t, uint64_t>;   // from, seq, time, body hash
    std::deque<HeardKey> heardOrder_;
};

} // namespace ragtime::plugin

#endif
