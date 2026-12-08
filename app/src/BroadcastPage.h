#ifndef RAGTIME_BROADCAST_PAGE_H
#define RAGTIME_BROADCAST_PAGE_H

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include <wx/panel.h>

#include "FrontWindow.h"
#include "ragtime/broadcast/BroadcastChat.h"
#include "ragtime/broadcast/Seals.h"
#include "ragtime/plugin/Switchboard.h"

class wxBitmapButton;
class wxBoxSizer;
class wxMenu;
class wxBitmapToggleButton;
class wxButton;
class wxStaticText;
class wxTextCtrl;
class MessageList;

// A broadcast file's card among the messages, as the window describes it
// (BroadcastFiles holds the file; the card only shows it).
struct FileCard
{
    std::string what;           // "fred.txt · 7,000 bytes"
    std::string state;          // "Receiving, 12 of 15 pieces", "Saved", "Repairs open until 15:42 (1 h 10 min)"
    bool good = false;          // shown green: Saved, Sent
    bool bad = false;           // shown red: Failed
    bool picture = false;       // an inline picture, shown under its line
    bool voice = false;         // a voice message, its voice card under its line
    // The card's links, in order: (action, label), such as
    // ("receive", "Receive...") and ("ignore", "Ignore").
    std::vector<std::pair<std::string, std::string>> actions;
    // Its right-click menu, the same on the Files tab: a greyed first line
    // when there is one ("Repairs open until 15:42 (1 h 10 min)"), then
    // these, or the links when there are none. An item with no action is
    // greyed: it says why something can't be done.
    std::string title;
    std::vector<std::pair<std::string, std::string>> menu;
    // Submenus after them, each shown when it has items (label, "Repair
    // gear"): radio items (action, label), the one whose action is chosen
    // ticked.
    struct Submenu
    {
        std::string label;
        std::vector<std::pair<std::string, std::string>> items;
        std::string chosen;
    };
    std::vector<Submenu> subs;
};

// A file card's right-click menu, the same in the chat and on the Files
// tab: its greyed title, its menu (or links), and its submenus, with ids
// from firstId on (FILE_MENU_IDS of them at most). act gets the action
// picked.
constexpr int FILE_MENU_IDS = 64;
void fillFileMenu(wxMenu& menu, const FileCard& card, int firstId, std::function<void(const std::string&)> act);

// The Broadcast tab: the messages on D2G; the
// line to type in, where "@W1AW" at the start addresses one station; the
// Gear button, a speedometer over the gear's short name, which opens the
// gearshift; and Send.
//
// A ping is a row of its own, greyed: "Ping W1AW, waiting for its pong",
// then "Pong from W1AW in 12 s: it hears us at −8.0 dB, we hear it at
// −3.5 dB" or "No pong from W1AW in 45 s"; a station's ping to us reads
// "W1AW pinged us; we hear it at −3.5 dB. Pong sent".
//
// A line's reactions show as chips under it (ReactionChips.h); its
// right-click menu has React, and clicking a chip adds ours.
//
// Each message row has a badge on its left (SealBadge.h), and hovering it
// says what it means. Ours show their state (Queued, Sending, Sent,
// Acknowledged, Not sent...) until a seal says more: whether its seal has
// gone, is being repaired, or shows a station holds it. Theirs show only
// whether they match their seal. Seals aren't signed until Stage 2, so a
// badge never claims an identity.
class FindStrip;

class BroadcastPage : public wxPanel
{
public:
    // The notebook gives the page the focus as it shows it: only in a
    // window already in front, or a tab brought up by something heard
    // lifts the main window over the Ear (FrontWindow.h).
    void SetFocus() override
    {
        if (inFrontWindow(this)) wxPanel::SetFocus();
    }

    BroadcastPage(wxWindow* parent, const ragtime::broadcast::BroadcastChat& chat);

    // Send pressed: true when the text went, and the line is cleared.
    void onSend(std::function<bool(const std::string& typed)> fn) { onSend_ = std::move(fn); }
    void onGear(std::function<void()> fn) { onGear_ = std::move(fn); }
    // A station's gear clicked on the right of its line: send in that
    // mode (Data2G's name) from now on.
    void onAdoptGear(std::function<void(const std::string& mode)> fn) { onAdoptGear_ = std::move(fn); }
    void onCancel(std::function<void(uint64_t id)> fn) { onCancel_ = std::move(fn); }
    void onResend(std::function<void(uint64_t id)> fn) { onResend_ = std::move(fn); }
    // Fixing a line of ours before its seal (docs/PROTOCOL.md, "Edits"):
    // Edit... on its menu, or Up in an empty line, puts its text in the
    // line with a strip over it. edit sends the fix; info says what it
    // costs and how long the line stays open ("one more burst, about 16 s
    // in A32; open for 0:42 more").
    using EditResult = ragtime::broadcast::BroadcastChat::EditResult;
    void onEdit(std::function<EditResult(uint64_t id, const std::string& typed)> edit,
                std::function<std::string(uint64_t id)> info)
    {
        onEdit_ = std::move(edit);
        editInfo_ = std::move(info);
    }
    // A reaction picked on a line's menu or chip: its palette code, or 0 to
    // take back ours still waiting to go.
    void onReact(std::function<void(uint64_t id, uint8_t code)> fn) { onReact_ = std::move(fn); }
    // The history: loadOlder puts the page before the first row in front
    // and says how many came; hold keeps old rows while the list isn't
    // following the newest (the operator reading up there).
    void onHistory(std::function<size_t()> loadOlder, std::function<void(bool hold)> hold)
    {
        onLoadOlder_ = std::move(loadOlder);
        onHoldHistory_ = std::move(hold);
    }
    // A ping row's Ping again (and Ping back, on a station's ping to us):
    // ping goes, and whyNot says why it can't ("in a session"), or "".
    void onPing(std::function<void(const std::string& call)> ping,
                std::function<std::string(const std::string& call)> whyNot)
    {
        onPing_ = std::move(ping);
        whyNoPing_ = std::move(whyNot);
    }
    // A roll call row's Request roll call again: checkIn goes, and whyNot says
    // why it wouldn't call the roll, or "".
    void onCheckIn(std::function<void()> checkIn, std::function<std::string()> whyNot)
    {
        onCheckIn_ = std::move(checkIn);
        whyNoRollCall_ = std::move(whyNot);
    }
    // Broadcast files: the File... button, each card's look, and its links.
    void onBroadcastFile(std::function<void()> fn) { onBroadcastFile_ = std::move(fn); }
    void fileCards(std::function<bool(uint64_t file, FileCard& card)> fn) { fileCard_ = std::move(fn); }
    void onFileAction(std::function<void(uint64_t file, const std::string& action)> fn)
    {
        onFileAction_ = std::move(fn);
    }
    // Inline pictures: the picture
    // button, left of the floppy, and a picture card's picture as it
    // stands, an <img> linked to "view" ("" while nothing shows yet).
    void onBroadcastPicture(std::function<void()> fn) { onBroadcastPicture_ = std::move(fn); }
    // The microphone button, left of the picture's: opens and closes the
    // microphone deck, and stays pushed in while it is open.
    void onVoiceDeck(std::function<void()> fn) { onVoiceDeck_ = std::move(fn); }
    void setVoiceDeckLit(bool lit);
    void pictures(std::function<wxString(uint64_t file, const wxWindow* list, const wxString& href)> fn)
    {
        pictureHtml_ = std::move(fn);
    }
    // A picture under a file line from the log (from its path), and that
    // picture clicked.
    // A plugin's notice line: whether its plugin's name is a link (the
    // plugin is on), and the name clicked (docs/PLUGINS.md, "notice.opened").
    void onPluginNotice(std::function<bool(uint16_t app)> opens,
                        std::function<void(const ragtime::plugin::Notice&)> open)
    {
        noticeOpens_ = std::move(opens);
        onNoticeOpened_ = std::move(open);
    }
    // Plugins' cards (docs/PLUGINS.md, "Cards in chat"): what goes under a
    // note row's line, and a click on its picture (button "") or a button.
    void pluginCards(std::function<wxString(uint64_t row, bool picked, const wxWindow* list)> html,
                     std::function<void(uint64_t row, const std::string& button)> clicked)
    {
        cardHtml_ = std::move(html);
        onCard_ = std::move(clicked);
    }
    // A heard QSY's Follow link (Ben K1PDX's idea, Jeff 2026-12-07):
    // whether it shows (the rig can be tuned), and the link clicked, with
    // the station and where it went.
    void onFollowQsy(std::function<bool()> can,
                     std::function<void(const std::string& call, uint64_t hz, ragtime::protocol::Status::Width width)>
                         follow)
    {
        canFollow_ = std::move(can);
        onFollow_ = std::move(follow);
    }
    void pastPictures(std::function<wxString(const std::string& path, const wxWindow* list, const wxString& href)> html,
                      std::function<void(const std::string& path)> view)
    {
        pastPictureHtml_ = std::move(html);
        onViewPast_ = std::move(view);
    }
    // Voice cards: a card's button and
    // strip by its key ("b<id>" a broadcast file, "p<path>" a file line
    // from the log; "" while nothing shows), and a card's link
    // ("voice:play:0", "voice:stop:0", "voice:seek:<frame>") clicked.
    void voices(std::function<wxString(const std::string& key, const wxWindow* list, bool picked)> html,
                std::function<void(const std::string& key, const std::string& href)> act)
    {
        voiceHtml_ = std::move(html);
        onVoice_ = std::move(act);
    }
    // Redraws the cards in view (a playhead moving), without a rebuild.
    void refreshVoices();
    // Each message's seal badge, and a number that moves when any changes.
    using SealMark = ragtime::broadcast::Seals::ItemMark;
    void sealMarks(std::function<SealMark(const ragtime::broadcast::Message&)> fn, std::function<uint64_t()> version)
    {
        sealMark_ = std::move(fn);
        sealsVersion_ = std::move(version);
    }
    // A callsign double-clicked in a line: its sender, who it is to, a
    // Hand in a roll call, or a station isStation knows named in the text.
    void onCallsign(std::function<void(const std::string& call)> fn,
                    std::function<bool(const std::string& call)> isStation);
    // More for a line's right-click menu, from another station's line:
    // the plugins' submenus for its sender.
    void onLineMenu(std::function<void(wxMenu& menu, const std::string& call)> fn) { onLineMenu_ = std::move(fn); }
    // Turns a Data2G mode name into the short name shown to people ("E2C").
    void nameModes(std::function<std::string(const std::string& mode)> fn) { nameMode_ = std::move(fn); }

    // Redraws the messages when the chat has changed.
    void refresh();
    // The fix strip's cost and countdown, each tick while a line is fixed.
    void refreshEdit();
    // A line (an index into the chat's messages) picked and in view, for a
    // jump from the Search tab; and the strip over the lines that goes
    // with it.
    void showLine(size_t row);
    FindStrip* findStrip() { return find_; }
    void setGearLabel(const wxString& label, const wxString& tooltip, double bitsPerSecond = 0.0);
    // Pause sending shows a line saying so; with a reason (receive only,
    // outside the US data segments) the line gives it instead.
    void setPaused(bool paused, const wxString& why = wxString());
    // "@W1AW " at the start of the line, and the cursor after it.
    void address(const std::string& call);
    void focusCompose();

private:
    friend class MessageList;

    void send();
    // Edits: the line taken into the entry line, and back out of it.
    void startEdit(uint64_t id);
    void endEdit();
    void showEditStrip();
    // The ham phrases on the line, highlighted as they are typed.
    void showPhrases();
    void showMenu(int row);
    void showFileMenu(const ragtime::broadcast::Message& m);
    void showPingMenu(const ragtime::broadcast::Message& m);
    void showRollCallMenu(const ragtime::broadcast::Message& m);
    void arrange(int width);
    // Redraws the Gear button's speedometer and gear name, in the theme's
    // colours.
    void drawGearButton();

    const ragtime::broadcast::BroadcastChat& chat_;
    MessageList* list_ = nullptr;
    FindStrip* find_ = nullptr;
    wxStaticText* paused_ = nullptr;
    wxStaticText* editStrip_ = nullptr;
    uint64_t editing_ = 0;          // the line of ours being fixed
    bool editClosed_ = false;       // its seal went meanwhile: Enter sends a new line
    wxTextCtrl* compose_ = nullptr;
    wxButton* file_ = nullptr;
    wxButton* picture_ = nullptr;
    wxBitmapToggleButton* mic_ = nullptr;
    wxBitmapButton* gear_ = nullptr;
    wxString gearName_ = "Gear";
    double gearSpeed_ = 0.0;  // bit/s, for the needle; 0 rests it at the left
    wxButton* send_ = nullptr;
    wxBoxSizer* buttons_ = nullptr;
    wxBoxSizer* row_ = nullptr;
    wxBoxSizer* under_ = nullptr;
    bool stacked_ = false;
    uint64_t shownVersion_ = 0;
    uint64_t shownSeals_ = 0;

    std::function<bool(const std::string&)> onSend_;
    std::function<void()> onGear_;
    std::function<void(const std::string&)> onAdoptGear_;
    std::function<void(uint64_t)> onCancel_, onResend_;
    std::function<void(wxMenu&, const std::string&)> onLineMenu_;
    std::function<EditResult(uint64_t, const std::string&)> onEdit_;
    std::function<std::string(uint64_t)> editInfo_;
    std::function<void(uint64_t, uint8_t)> onReact_;
    std::function<size_t()> onLoadOlder_;
    std::function<void(bool)> onHoldHistory_;
    std::function<void(const std::string&)> onPing_;
    std::function<std::string(const std::string&)> whyNoPing_;
    std::function<void()> onCheckIn_;
    std::function<std::string()> whyNoRollCall_;
    std::function<void()> onBroadcastFile_, onBroadcastPicture_, onVoiceDeck_;
    std::function<wxString(uint64_t, const wxWindow*, const wxString&)> pictureHtml_;
    std::function<wxString(const std::string&, const wxWindow*, const wxString&)> pastPictureHtml_;
    std::function<void(const std::string&)> onViewPast_;
    std::function<bool()> canFollow_;
    std::function<void(const std::string&, uint64_t, ragtime::protocol::Status::Width)> onFollow_;
    std::function<bool(uint16_t)> noticeOpens_;
    std::function<void(const ragtime::plugin::Notice&)> onNoticeOpened_;
    std::function<wxString(uint64_t, bool, const wxWindow*)> cardHtml_;
    std::function<void(uint64_t, const std::string&)> onCard_;
    std::function<wxString(const std::string&, const wxWindow*, bool)> voiceHtml_;
    std::function<void(const std::string&, const std::string&)> onVoice_;
    std::function<bool(uint64_t, FileCard&)> fileCard_;
    std::function<void(uint64_t, const std::string&)> onFileAction_;
    std::function<std::string(const std::string&)> nameMode_;
    std::function<SealMark(const ragtime::broadcast::Message&)> sealMark_;
    std::function<uint64_t()> sealsVersion_;
};

#endif
