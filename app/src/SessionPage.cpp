#include "Language.h"
#include "SessionPage.h"

#include <algorithm>
#include <cstddef>
#include <ctime>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include <wx/bmpbuttn.h>
#include <wx/button.h>
#include <wx/tglbtn.h>
#include <wx/clipbrd.h>
#include <wx/datetime.h>
#include <wx/dnd.h>
#include <wx/htmllbox.h>
#include <wx/listbox.h>
#include <wx/menu.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include "ChatList.h"
#include "DrawnIcon.h"
#include "FindStrip.h"
#include "Html.h"
#include "PhraseHighlight.h"
#include "Spelling.h"
#include "Pictures.h"
#include "ReactionChips.h"
#include "SealBadge.h"
#include "Theme.h"

using namespace ragtime::session;
using ragtime::files::FileRow;
using ragtime::files::FileTransfer;
using State = Message::State;
using Phase = SessionChat::Phase;
using FState = FileTransfer::State;

namespace
{

const char* const PAUSED_LINE = RT_N_("Sending is paused: messages wait as Queued until you press Pause sending again.");


// Room for a badge (SEAL_BADGE_PX) in every row, as in the Broadcast tab.
constexpr int BADGE_ROOM = SEAL_BADGE_PX + 4;

const int ID_COPY = wxID_HIGHEST + 501;
const int ID_RESEND = wxID_HIGHEST + 502;
const int ID_PLAY_VOICE = wxID_HIGHEST + 503;
const int ID_SAVE_WAV = wxID_HIGHEST + 504;
const int ID_REACT = wxID_HIGHEST + 520;    // and REACTION_MENU_IDS after it

// "14:32" today, "22 Oct 14:32" on another day (an earlier session's).
// A notice's plugin name after its line, " · Telautograph": a link when
// its plugin can open it (docs/PLUGINS.md, "notice.opened").
wxString noteName(const std::string& appName, bool link, bool picked)
{
    if (appName.empty()) return wxString();
    wxString name = htmlEscape(appName);
    return wxString::FromUTF8(" \xc2\xb7 ") + (link ? htmlLink("plugin", name, picked) : name);
}

wxString clock(uint64_t ms)
{
    wxDateTime at((time_t)(ms / 1000));
    return dateText(at, at.IsSameDate(wxDateTime::Today()) ? "%H:%M" : "%d %b %H:%M");
}

wxString utf8(const std::string& text)
{
    return wxString::FromUTF8(text);
}

wxString link(bool picked, const char* action, uint64_t id, const wxString& label)
{
    return htmlLink(wxString::Format("%s:%llu", action, (unsigned long long)id), label, picked);
}

const char* const DOT = " \xc2\xb7 ";

// "42%" of a file.
std::string percentOf(uint64_t done, uint64_t size)
{
    return std::to_string(size == 0 ? 100 : (int)(100 * std::min(done, size) / size)) + "%";
}

// Files dropped anywhere on the tab.
class FileDrop : public wxFileDropTarget
{
public:
    explicit FileDrop(std::function<void(const std::vector<std::string>&)>* fn) : fn_(fn) {}
    bool OnDropFiles(wxCoord, wxCoord, const wxArrayString& names) override
    {
        if (fn_ == nullptr || !*fn_) return false;
        std::vector<std::string> paths;
        for (const wxString& name : names) paths.push_back(std::string(name.utf8_str()));
        (*fn_)(paths);
        return true;
    }

private:
    std::function<void(const std::vector<std::string>&)>* fn_;
};

// What a badge of ours means, for its tooltip.
wxString stateLine(const Message& m, const std::string& peer)
{
    std::string far = peer.empty() ? std::string(tr("the far end")) : peer;
    switch (m.state)
    {
        case State::Queued:
            return _("Queued: not yet written into the session");
        case State::Sent:
            return wxString::FromUTF8(
                subst(tr("Sent: written into the session; {0}'s modem hasn't acknowledged it yet"), {far}));
        case State::Delivered:
            return wxString::FromUTF8(subst(tr("Delivered: {0}'s modem acknowledged it"), {far}));
        case State::NotDelivered:
            return _("Not delivered: the session ended first");
        case State::Heard:
            break;
    }
    return wxString();
}

// A file's badge in a session (Jeff, 2026-11-08). A session has no seals,
// but a file's offer carries the digest of all of it, and the receiver
// keeps the file only once what came matches it: so a file that came
// whole (FileTransfer::checkedWhole) has the seal's badge. Theirs is
// Sealed, as a broadcast file whose seal matches; ours is Delivered, as a
// message of ours the far end's modem acknowledged.
wxString checkedBadge(bool ours, const wxWindow* window)
{
    return ours ? deliveredBadgeHtml(window) : sealBadgeHtml(ragtime::broadcast::Seals::Mark::Sealed, window);
}

wxString checkedLine(bool ours, const std::string& peer)
{
    std::string far = peer.empty() ? std::string(tr("the far end")) : peer;
    if (ours) return wxString::FromUTF8(subst(tr("Delivered: {0} saved all of it, and it matched its digest"), {far}));
    return wxString::FromUTF8(
        subst(tr("Sealed: all of it came, and it matched the digest {0} sent with the offer"), {far}));
}

} // namespace

class SessionMessages : public ChatList
{
public:
    explicit SessionMessages(SessionPage* owner)
        : ChatList(owner)
        , owner_(owner)
    {
    }

    const Message* at(size_t n) const
    {
        if (n >= owner_->items_.size() || owner_->items_[n].file) return nullptr;
        const auto& all = owner_->shownMessages();
        size_t index = owner_->items_[n].message;
        return index < all.size() ? &all[index] : nullptr;
    }

    const FileTransfer* fileAt(size_t n) const
    {
        if (n >= owner_->items_.size() || !owner_->items_[n].file) return nullptr;
        auto it = owner_->transfers_.find(owner_->items_[n].transfer);
        return it == owner_->transfers_.end() ? nullptr : &it->second;
    }

protected:
    std::vector<std::string> callsIn(size_t row) const override
    {
        std::vector<std::string> calls;
        if (const Message* m = at(row); m != nullptr && !m->from.empty()) calls.push_back(m->from);
        if (const FileTransfer* t = fileAt(row); t != nullptr && !t->peer.empty()) calls.push_back(t->peer);
        if (!owner_->shownPeer().empty()) calls.push_back(owner_->shownPeer());
        return calls;
    }

    void OnLinkClicked(size_t n, const wxHtmlLinkInfo& info) override
    {
        wxString href = info.GetHref();
        if (uint8_t code = reactionHref(href))
        {
            // A chip: ours added to it.
            const Message* m = at(n);
            if (m == nullptr || !owner_->onReact_) return;
            uint64_t message = m->id;
            SessionPage* owner = owner_;
            owner_->CallAfter([owner, message, code]() { owner->onReact_(message, code); });
            return;
        }
        if (href.StartsWith("voice:"))
        {
            // A voice card: a transfer's, or an earlier session's from its file.
            std::string key;
            if (const FileTransfer* t = fileAt(n))
                key = "s" + std::to_string(t->id);
            else if (const Message* m = at(n); m != nullptr && !m->path.empty())
                key = "p" + m->path;
            if (key.empty() || !owner_->onVoice_) return;
            std::string what(href.utf8_str());
            SessionPage* owner = owner_;
            owner_->CallAfter([owner, key, what]() { owner->onVoice_(key, what); });
            return;
        }
        if (href == "card" || href.StartsWith("card:"))
        {
            // A plugin's card: its picture or a button, back to the plugin.
            const Message* m = at(n);
            if (m == nullptr || m->kind != Message::Kind::Note || !owner_->onCard_ || !owner_->reviewCall_.empty())
                return;
            uint64_t id = m->id;
            std::string button = href == "card" ? std::string() : std::string(href.Mid(5).utf8_str());
            SessionPage* owner = owner_;
            owner_->CallAfter([owner, id, button]() { owner->onCard_(id, button); });
            return;
        }
        if (href == "plugin")
        {
            // A notice's plugin name: the plugin opens it, in its tab.
            const Message* m = at(n);
            if (m == nullptr || m->kind != Message::Kind::Note || m->app == 0 || !owner_->onNoticeOpened_) return;
            ragtime::plugin::Notice notice;
            notice.path = ragtime::plugin::Path::Session;
            notice.from = m->from;
            notice.text = m->text;
            notice.name = m->appName;
            notice.ours = m->ours;
            notice.app = m->app;
            notice.time = m->appTime;
            notice.data = m->appData;
            SessionPage* owner = owner_;
            owner_->CallAfter([owner, notice]() { owner->onNoticeOpened_(notice); });
            return;
        }
        if (href == "pastpicture")
        {
            const Message* m = at(n);
            if (m == nullptr || m->path.empty() || !owner_->onViewPast_) return;
            std::string path = m->path;
            SessionPage* owner = owner_;
            owner_->CallAfter([owner, path]() { owner->onViewPast_(path); });
            return;
        }
        wxString action = href.BeforeFirst(':');
        unsigned long long id = 0;
        if (!href.AfterFirst(':').ToULongLong(&id) || !owner_->onFileAction_) return;
        // After this returns: the action may open a dialog or change the list.
        std::string what(action.utf8_str());
        SessionPage* owner = owner_;
        owner_->CallAfter([owner, what, id]() { owner->onFileAction_(what, (uint64_t)id); });
    }

    wxString rowMarkup(size_t n) const override
    {
        return listText(OnGetItem(n), IsSelected(n));
    }

    wxString OnGetItem(size_t n) const override
    {
        if (const FileTransfer* t = fileAt(n)) return owner_->cardHtml(*t, IsSelected(n), this);
        const Message* m = at(n);
        if (m == nullptr) return wxString();
        bool picked = IsSelected(n);
        // A session that has ended reads in grey, and so do the earlier
        // ones above it.
        bool live = owner_->session_.active() && owner_->reviewCall_.empty() && !m->past;
        auto colour = [picked](const wxColour& c) {
            return picked ? wxString() : " color=\"" + htmlColour(c) + "\"";
        };
        wxString body = live ? wxString() : colour(secondaryText());

        if (m->kind == Message::Kind::Rule)
        {
            // Where an earlier session ended: the log carries on below.
            std::string caption = subst(tr("Session with {0} ended {1}"),
                                        {owner_->shownPeer(), std::string(clock(m->atMs).utf8_str())});
            if (m->beganMs != 0 && m->atMs > m->beganMs) caption += DOT + sessionLength(m->atMs - m->beganMs);
            wxString html;
            html << "<table width=\"100%\" cellspacing=\"0\" cellpadding=\"2\"><tr>"
                 << "<td width=\"50%\" valign=\"middle\"><hr></td>"
                 << "<td nowrap valign=\"middle\"><font size=\"-1\"" << colour(secondaryText()) << ">"
                 << htmlEscape(caption) << "</font></td>"
                 << "<td width=\"50%\" valign=\"middle\"><hr></td>"
                 << "</tr></table>";
            return html;
        }
        if (m->kind == Message::Kind::Note)
        {
            // A plugin's line, in italics under the plugin's name.
            std::string line = m->from.empty() ? m->text : m->from + " " + m->text;
            wxString name = noteName(m->appName, m->app != 0 && owner_->noticeOpens_ && owner_->noticeOpens_(m->app),
                                     picked);
            wxString html;
            html << "<table width=\"100%\" cellspacing=\"0\" cellpadding=\"2\"><tr>"
                 << "<td width=\"" << BADGE_ROOM << "\" valign=\"top\"></td>"
                 << "<td valign=\"top\" nowrap><font" << colour(secondaryText()) << ">" << clock(m->atMs)
                 << "</font></td>"
                 << "<td valign=\"top\" width=\"100%\"><font" << colour(secondaryText()) << "><i>"
                 << htmlEscape(line) << name << "</i></font>"
                 << (owner_->cardHtml_ && owner_->reviewCall_.empty() ? owner_->cardHtml_(m->id, picked, this) : wxString())
                 << "</td>"
                 << "</tr></table>";
            return html;
        }
        wxString what = htmlEscape(m->text);
        if (m->kind == Message::Kind::File) what = (m->voice ? "<i>Voice</i>&nbsp; " : "<i>File</i>&nbsp; ") + what;
        // To or from a far end that isn't speaking Ragtime (issue #274).
        if (m->plain) what << " <font size=\"-1\"" << colour(secondaryText()) << ">" << _("(plain text)") << "</font>";

        // Each state of ours is a badge on the left, its words on hover
        // (Jeff, 2026-10-24: in place of the words on the right).
        wxString badge;
        if (m->ours && m->state == State::Delivered)
            badge = deliveredBadgeHtml(this);
        else if (m->ours && m->state == State::NotDelivered)
            badge = notDeliveredBadgeHtml(this);
        else if (m->ours && m->state == State::Queued)
            badge = statusBadgeHtml(StatusBadge::Queued, this);
        else if (m->ours && m->state == State::Sent)
            badge = statusBadgeHtml(StatusBadge::Sent, this);
        if (m->kind == Message::Kind::File && m->checked) badge = checkedBadge(m->ours, this);

        wxString html;
        html << "<table width=\"100%\" cellspacing=\"0\" cellpadding=\"2\"><tr>"
             << "<td width=\"" << BADGE_ROOM << "\" valign=\"top\">" << badge << "</td>"
             << "<td valign=\"top\" nowrap><font" << colour(secondaryText()) << ">" << clock(m->atMs)
             << "</font></td>"
             << "<td valign=\"top\" width=\"100%\"><font" << body << "><b>" << htmlEscape(m->from) << "</b>&nbsp; "
             << what << "</font>";
        // A picture sent or taken in an earlier session, from its file:
        // the chat keeps it when the link drops and a new session starts.
        if (m->kind == Message::Kind::File && m->picture && !m->path.empty() && owner_->pastPictureHtml_)
        {
            wxString img = owner_->pastPictureHtml_(m->path, this, "pastpicture");
            if (!img.empty()) html << "<br>" << img;
        }
        // A voice message likewise, its card from its file.
        if (m->kind == Message::Kind::File && m->voice && !m->path.empty() && owner_->voiceHtml_)
        {
            wxString card = owner_->voiceHtml_("p" + m->path, this, picked);
            if (!card.empty()) html << card;
        }
        // Its reactions, as chips under it.
        bool canReact = owner_->reviewCall_.empty() && owner_->session_.canReact(*m);
        wxString chips = reactionChipsHtml(m->reactions, m->myReaction, m->myWaiting,
                                           owner_->session_.settings().callsign, canReact, false, picked);
        if (!chips.empty()) html << "<br>" << chips;
        html << "</td>"
             << "</tr></table>";
        return html;
    }

private:
    SessionPage* owner_;
};

SessionPage::SessionPage(wxWindow* parent, const SessionChat& session, const ragtime::files::FileTraffic& files)
    : wxPanel(parent)
    , session_(session)
    , files_(files)
{
    // The status strip.
    strip_ = new wxPanel(this);
    stripText_ = new wxStaticText(strip_, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
    stripText_->SetFont(stripText_->GetFont().Bold());
    cancel_ = new wxButton(strip_, wxID_ANY, _("Cancel"));
    cancel_->SetToolTip(_("Stops the call (ABORT)"));
    leave_ = new wxButton(strip_, wxID_ANY, _("Leave"));
    leave_->SetToolTip(_("Leaves the session once what you sent is acknowledged (DISCONNECT)"));
    leaveNow_ = new wxButton(strip_, wxID_ANY, _("Leave now"));
    leaveNow_->SetToolTip(_("Leaves at once, without waiting for acknowledgements (ABORT)"));
    callAgain_ = new wxButton(strip_, wxID_ANY, _("Call again"));
    // The plugins' menu for the station, just left of Call or Leave.
    plugins_ = new wxBitmapButton(strip_, wxID_ANY, plugIcon(wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT)));
    plugins_->SetToolTip(_("Plugins: what they offer for this station, as on its callsign's right-click menu"));
    plugins_->SetMinSize(wxSize(-1, std::max(plugins_->GetBestSize().y, leave_->GetBestSize().y)));
    plugins_->Hide();
    auto* stripSizer = new wxBoxSizer(wxHORIZONTAL);
    stripSizer->Add(stripText_, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(8));
    for (wxButton* b : {plugins_, cancel_, leave_, leaveNow_, callAgain_})
        stripSizer->Add(b, 0, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM | wxRIGHT, FromDIP(4));
    strip_->SetSizer(stripSizer);

    list_ = new SessionMessages(this);
    // Scrolled near the top: the page of the station's history before it.
    list_->onNearTop([this]() {
        const size_t before = items_.size();
        if (!reviewCall_.empty())
        {
            if (reviewOlder() == 0) return;
        }
        else
        {
            if (!onLoadOlder_) return;
            if (onHoldHistory_) onHoldHistory_(true);
            if (onLoadOlder_() == 0) return;
        }
        shownVersion_ = session_.version();
        shownFiles_ = files_.changes();
        rebuild(nowMs_);
        // The new rows are all older than any there: they came in front.
        list_->showRowsAbove(items_.size(), items_.size() - std::min(before, items_.size()));
    });
    followThemeBackground(list_, wxSYS_COLOUR_LISTBOX);
    scrollbarBeside(list_);
    paused_ = new wxStaticText(this, wxID_ANY,
                               wxGetTranslation(PAUSED_LINE));
    followThemeText(paused_, secondaryText);
    paused_->Hide();
    compose_ = new wxTextCtrl(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxTE_PROCESS_ENTER | PHRASE_ENTRY_STYLE);
    followThemeEntry(compose_);
    compose_->SetMaxLength((unsigned long)SessionChat::MAX_TYPED);
    composeFont_ = compose_->GetFont();
    send_ = new wxButton(this, wxID_ANY, _("Send"));
    // A floppy disk rather than "Send file...", as on the Broadcast tab.
    sendFile_ = new wxBitmapButton(this, wxID_ANY, floppyIcon(wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT)));
    sendFile_->SetToolTip(_("Send a file: offers files to the station you're in a session with; you can also drop "
                          "files on this tab. They go one at a time, in the order queued."));
    sendFile_->SetMinSize(wxSize(-1, std::max(sendFile_->GetBestSize().y, send_->GetBestSize().y)));
    // The picture button, just left of the floppy (Jeff, 2026-10-27).
    sendPicture_ = new wxBitmapButton(this, wxID_ANY, pictureIcon(wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT)));
    sendPicture_->SetToolTip(_("Send a picture: shrunk and coded as JPEG 2000 or Cool-chic to fit the time you allow; the far end "
                             "sees it as it comes, and can stop it once they have enough"));
    sendPicture_->SetMinSize(wxSize(-1, std::max(sendPicture_->GetBestSize().y, send_->GetBestSize().y)));
    // The microphone deck's button, left of the picture's.
    mic_ = new wxBitmapToggleButton(this, wxID_ANY, microphoneIcon(wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT)));
    mic_->SetToolTip(_("The microphone deck: hold Push to talk to record a voice message for the station you're in a "
                     "session with"));
    mic_->SetMinSize(wxSize(-1, std::max(mic_->GetBestSize().y, send_->GetBestSize().y)));
    Bind(wxEVT_SYS_COLOUR_CHANGED, [this](wxSysColourChangedEvent& e) {
        mic_->SetBitmap(microphoneIcon(wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT)));
        sendFile_->SetBitmap(floppyIcon(wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT)));
        sendPicture_->SetBitmap(pictureIcon(wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT)));
        plugins_->SetBitmap(plugIcon(wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT)));
        shownPhase_ = -1;   // the strip takes its colours again at the next refresh
        e.Skip();
    });
    auto* row = new wxBoxSizer(wxHORIZONTAL);
    row->Add(compose_, 1, wxALIGN_CENTER_VERTICAL);
    row->Add(send_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 6);
    row->Add(mic_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 6);
    row->Add(sendPicture_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 6);
    row->Add(sendFile_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 6);

    // The send queue: files waiting their turn, to reorder or remove.
    queue_ = new wxPanel(this);
    queueTitle_ = new wxStaticText(queue_, wxID_ANY, _("Waiting their turn"));
    followThemeText(queueTitle_, secondaryText);
    queueList_ = new wxListBox(queue_, wxID_ANY, wxDefaultPosition, wxSize(-1, FromDIP(64)));
    auto* up = new wxButton(queue_, wxID_UP, _("Up"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    auto* down = new wxButton(queue_, wxID_DOWN, _("Down"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    auto* remove = new wxButton(queue_, wxID_REMOVE, _("Remove"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    auto* queueButtons = new wxBoxSizer(wxVERTICAL);
    for (wxButton* b : {up, down, remove}) queueButtons->Add(b, 0, wxEXPAND | wxBOTTOM, 2);
    auto* queueRow = new wxBoxSizer(wxHORIZONTAL);
    queueRow->Add(queueList_, 1, wxEXPAND);
    queueRow->Add(queueButtons, 0, wxLEFT, 6);
    auto* queueSizer = new wxBoxSizer(wxVERTICAL);
    queueSizer->Add(queueTitle_, 0, wxBOTTOM, 2);
    queueSizer->Add(queueRow, 1, wxEXPAND);
    queue_->SetSizer(queueSizer);
    queue_->Hide();
    auto queueAction = [this](const char* action) {
        int n = queueList_->GetSelection();
        if (n == wxNOT_FOUND || (size_t)n >= queued_.size() || !onFileAction_) return;
        onFileAction_(action, queued_[(size_t)n]);
    };
    up->Bind(wxEVT_BUTTON, [queueAction](wxCommandEvent&) { queueAction("up"); });
    down->Bind(wxEVT_BUTTON, [queueAction](wxCommandEvent&) { queueAction("down"); });
    remove->Bind(wxEVT_BUTTON, [queueAction](wxCommandEvent&) { queueAction("cancel"); });

    // After a jump from the Search tab: which hit shows, and the others.
    find_ = new FindStrip(this);
    Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& e) {
        if (e.GetKeyCode() == WXK_ESCAPE && find_->IsShown())
        {
            find_->close();
            return;
        }
        e.Skip();
    });

    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(strip_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);
    sizer->Add(find_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);
    sizer->Add(list_, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);
    sizer->Add(queue_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);
    sizer->Add(paused_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);
    sizer->Add(row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);
    sizer->AddSpacer(6);
    SetSizer(sizer);

    compose_->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) { send(); });
    compose_->Bind(wxEVT_TEXT, [this](wxCommandEvent& e) {
        showPhrases();
        e.Skip();
    });
    Spelling::get().attach(compose_, [this]() { showPhrases(); });
    send_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { send(); });
    sendFile_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (onSendFile_) onSendFile_();
    });
    sendPicture_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (onSendPicture_) onSendPicture_();
    });
    mic_->Bind(wxEVT_TOGGLEBUTTON, [this](wxCommandEvent&) {
        // The deck says whether it is open (setVoiceDeckLit).
        mic_->SetValue(!mic_->GetValue());
        if (onVoiceDeck_) onVoiceDeck_();
    });
    // Drop targets are each window's own.
    SetDropTarget(new FileDrop(&onDropFiles_));
    list_->SetDropTarget(new FileDrop(&onDropFiles_));
    compose_->SetDropTarget(new FileDrop(&onDropFiles_));
    cancel_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (onCancel_) onCancel_();
    });
    leave_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (onLeave_) onLeave_();
    });
    leaveNow_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (onLeaveNow_) onLeaveNow_();
    });
    callAgain_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (onCallAgain_) onCallAgain_(shownPeer());
    });
    plugins_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        const std::string call = shownPeer();
        if (call.empty() || !onPluginMenu_) return;
        wxMenu menu;
        onPluginMenu_(menu, call);
        if (menu.GetMenuItemCount() > 0)
            strip_->PopupMenu(&menu, plugins_->GetPosition() + wxPoint(0, plugins_->GetSize().y));
    });
    list_->Bind(wxEVT_CONTEXT_MENU, [this](wxContextMenuEvent& e) {
        wxPoint at = list_->ScreenToClient(e.GetPosition());
        int row = e.GetPosition() == wxDefaultPosition ? list_->GetSelection() : list_->VirtualHitTest(at.y);
        if (row != wxNOT_FOUND) list_->SetSelection(row);
        showMenu(row);
    });
    list_->Bind(wxEVT_MOTION, [this](wxMouseEvent& e) {
        int row = list_->VirtualHitTest(e.GetPosition().y);
        const Message* m = row == wxNOT_FOUND ? nullptr : list_->at((size_t)row);
        const FileTransfer* t = row == wxNOT_FOUND ? nullptr : list_->fileAt((size_t)row);
        wxString tip;
        bool overBadge = e.GetPosition().x < list_->GetMargins().x + list_->FromDIP(BADGE_ROOM + 4);
        if (m != nullptr && m->kind == Message::Kind::Text && m->ours && overBadge)
            tip = stateLine(*m, shownPeer());
        else if (m != nullptr && m->kind == Message::Kind::Text)
            tip = wxDateTime((time_t)m->time).FormatISOCombined(' ') + wxString::Format(", item %u", m->seq);
        else if (m != nullptr && m->kind == Message::Kind::File && m->checked && overBadge)
            tip = checkedLine(m->ours, m->ours ? shownPeer() : m->from);
        if (t != nullptr && !t->path.empty()) tip = utf8(t->path);
        if (t != nullptr && t->checkedWhole() && overBadge) tip = checkedLine(t->outgoing, t->peer);
        list_->SetToolTip(tip);
        e.Skip();
    });
    refresh(0, 0);
}

void SessionPage::onCallsign(std::function<void(const std::string& call)> fn,
                             std::function<bool(const std::string& call)> isStation)
{
    list_->onCallsign(std::move(fn), std::move(isStation));
}

void SessionPage::setVoiceDeckLit(bool lit)
{
    if (mic_->GetValue() != lit) mic_->SetValue(lit);
}

void SessionPage::refresh(uint64_t nowMs, long utcOffsetS)
{
    // A session starting, or being called, ends a review: the live one wins.
    if (!reviewCall_.empty() && session_.active()) endReview();
    const bool reviewing = !reviewCall_.empty();

    SessionChat::Strip strip = session_.strip(nowMs, utcOffsetS);
    if (reviewing)
    {
        strip.text = subst(tr("Earlier ragchews with {0}"), {reviewCall_}) + DOT + tr("read only");
        strip.live = false;
        strip.amber = false;
    }
    // The words the typing line holds instead of typing: a lost session's,
    // or a review's.
    std::string words = reviewing ? reviewWords(reviewCall_) : strip.hint;
    int phase = (int)session_.phase();
    if (strip.text != shownStrip_ || strip.amber != shownAmber_ || words != shownHint_ || phase != shownPhase_
        || reviewCall_ != shownReview_)
    {
        shownStrip_ = strip.text;
        shownAmber_ = strip.amber;
        shownHint_ = words;
        shownReview_ = reviewCall_;
        stripText_->SetLabel(wxString::FromUTF8(strip.text));
        stripText_->SetToolTip(wxString::FromUTF8(strip.text));
        // Amber when the link is quiet; a session that's up stands out from
        // the greyed one that has ended.
        wxColour surface = wxSystemSettings::GetColour(wxSYS_COLOUR_LISTBOX);
        if (strip.amber)
            strip_->SetBackgroundColour(quietSurface());
        else if (strip.live)
            strip_->SetBackgroundColour(blendColour(surface, ACCENT_BLUE, 0.10));
        else
            strip_->SetBackgroundColour(wxNullColour);
        stripText_->SetForegroundColour(strip.amber ? quietText() : strip.live ? wxNullColour : secondaryText());

        Phase p = session_.phase();
        bool calling = p == Phase::Calling || (p == Phase::Leaving && session_.connectedMs() == 0);
        cancel_->Show(p == Phase::Calling);
        leave_->Show(p == Phase::Connected);
        leaveNow_->Show(p == Phase::Leaving && !calling);
        callAgain_->Show(reviewing || (p == Phase::Ended && !session_.peer().empty()));
        callAgain_->SetLabel(reviewing ? wxString::Format(_("Call %s"), wxString::FromUTF8(reviewCall_))
                                       : wxString::Format(_("Call %s again"), wxString::FromUTF8(session_.peer())));
        bool connected = p == Phase::Connected;
        // A lost link says so in the typing line itself, in bold red, where
        // the grey "No session" hint would be (Jeff, 2026-11-15). It is the
        // line's text, read-only, since a hint can't be coloured and a
        // disabled line greys its text; anything typed and not sent stays.
        // A review says so the same way, in grey (Jeff, 2026-11-25).
        if (!words.empty() && (showingWords_ ? words != shownWords_ : typedText(compose_).empty()))
        {
            compose_->ChangeValue(wxString::FromUTF8(words));
            highlightPhrases(compose_, std::string(), {});
            compose_->SetFont(composeFont_.Bold());
            if (compose_->HasFocus()) list_->SetFocus();   // no caret blinking in words that can't be edited
            showingWords_ = true;
            shownWords_ = words;
        }
        else if (words.empty() && showingWords_)
        {
            compose_->ChangeValue(wxString());
            compose_->SetFont(composeFont_);
            compose_->SetForegroundColour(wxNullColour);
            showingWords_ = false;
            shownWords_.clear();
        }
        if (showingWords_) compose_->SetForegroundColour(reviewing ? secondaryText() : badText());
        compose_->SetEditable(connected);
        compose_->Enable(connected || showingWords_);
        send_->Enable(connected);
        // A far end in plain text takes no files.
        sendFile_->Enable(connected && !session_.plainText());
        sendPicture_->Enable(connected && !session_.plainText());
        // After a session ends any other way than a lost link (Jeff,
        // 2026-11-15), the grey hint points the same two ways.
        setEntryHint(compose_, connected ? wxString::Format(_("Message to %s in the session"),
                                                            wxString::FromUTF8(session_.peer()))
                               : p == Phase::Ended ? _("No session; try Broadcast, or Call the remote station again.")
                                                   : wxString(_("No session: nothing to type into")));
        // Only in a window already in front (FrontWindow.h).
        if (phase != shownPhase_ && connected && IsShownOnScreen())
            CallAfter([this]() {
                if (inFrontWindow(this)) compose_->SetFocus();
            });
        shownPhase_ = phase;
        strip_->Layout();
        strip_->Refresh();
        Layout();
    }

    // The plug: while a plugin has a menu for the station shown.
    const bool plug = !shownPeer().empty() && hasPluginMenu_ && hasPluginMenu_(shownPeer());
    if (plug != plugins_->IsShown())
    {
        plugins_->Show(plug);
        strip_->Layout();
    }

    nowMs_ = nowMs;
    utcOffsetS_ = utcOffsetS;
    // Old rows stay while the operator reads up there, and go once the
    // list follows the newest again.
    if (onHoldHistory_) onHoldHistory_(!list_->following());
    if (shownVersion_ != session_.version() || shownFiles_ != files_.changes() || liveFiles_)
    {
        shownVersion_ = session_.version();
        shownFiles_ = files_.changes();
        rebuild(nowMs);
        list_->showRows(items_.size());
        refreshQueue();
    }
}

std::string SessionPage::reviewWords(const std::string& call)
{
    return subst(tr("Read only: earlier ragchews with {0}. Call {0} to ragchew again."), {call});
}

bool SessionPage::review(const std::string& call, ragtime::history::Pages<Message> pages)
{
    if (call.empty())
    {
        endReview();
        return false;
    }
    std::string was = reviewCall_;
    reviewCall_ = call;
    reviewPages_ = std::move(pages);
    review_.clear();
    if (reviewOlder() == 0)
    {
        // Never ragchewed with: nothing to show, and no review.
        reviewPages_ = ragtime::history::Pages<Message>();
        if (was.empty())
            reviewCall_.clear();
        else
            endReview();
        return false;
    }
    shownVersion_ = ~0ull;      // rebuilt at once, from the review's rows
    list_->SetSelection(wxNOT_FOUND);
    list_->followNewest();
    refresh(nowMs_, utcOffsetS_);
    return true;
}

size_t SessionPage::reviewOlder()
{
    std::vector<Message> page = reviewPages_.older(SessionChat::HISTORY_PAGE);
    // A rule is never the first row: one heading the page goes back, to
    // end the page before it.
    size_t rules = 0;
    while (rules < page.size() && page[rules].kind == Message::Kind::Rule) rules++;
    if (rules > 0)
    {
        reviewPages_.giveBack(std::vector<Message>(page.begin(), page.begin() + (std::ptrdiff_t)rules));
        page.erase(page.begin(), page.begin() + (std::ptrdiff_t)rules);
    }
    for (auto it = page.rbegin(); it != page.rend(); ++it)
    {
        it->id = ++reviewId_;
        review_.push_front(std::move(*it));
    }
    return page.size();
}

size_t SessionPage::findShown(const std::function<bool(const Message&)>& match) const
{
    const auto& messages = shownMessages();
    for (size_t i = messages.size(); i-- > 0;)
        if (match(messages[i])) return i;
    return NOT_SHOWN;
}

size_t SessionPage::findThrough(const std::function<bool(const Message&)>& match)
{
    size_t index = findShown(match);
    if (index != NOT_SHOWN || reviewCall_.empty()) return index;
    // The review's older pages, each in front of the rows there: only the
    // new ones need looking at.
    for (size_t added = reviewOlder(); added > 0; added = reviewOlder())
    {
        shownVersion_ = ~0ull;
        for (size_t i = added; i-- > 0;)
            if (match(review_[i])) return i;
    }
    return NOT_SHOWN;
}

void SessionPage::showMessage(size_t index)
{
    // Read from up here: the rows above it stay.
    list_->stopFollowing();
    refresh(nowMs_, utcOffsetS_);
    for (size_t row = 0; row < items_.size(); row++)
    {
        if (items_[row].file || items_[row].message != index) continue;
        list_->SetSelection((int)row);
        // A few lines of what led up to it above it.
        list_->ScrollToRow(row > 3 ? row - 3 : 0);
        list_->RefreshAll();
        return;
    }
}

void SessionPage::endReview()
{
    if (reviewCall_.empty()) return;
    reviewCall_.clear();
    review_.clear();
    reviewPages_ = ragtime::history::Pages<Message>();
    shownVersion_ = ~0ull;
    list_->SetSelection(wxNOT_FOUND);
    list_->followNewest();
    refresh(nowMs_, utcOffsetS_);
}

void SessionPage::rebuild(uint64_t nowMs)
{
    items_.clear();
    transfers_.clear();
    liveFiles_ = false;
    const auto& messages = shownMessages();
    for (size_t i = 0; i < messages.size(); i++)
    {
        Item item;
        item.message = i;
        item.atMs = messages[i].atMs;
        items_.push_back(item);
    }

    // The session's files: those offered since it began, and any still
    // going with the partner. One waiting its turn is in the queue instead.
    const std::string& peer = session_.peer();
    uint64_t start = session_.connectedMs() != 0 ? session_.connectedMs() : session_.sinceMs();
    std::vector<Item> cards;
    // A review has its files as lines from the log, and no cards.
    if (!peer.empty() && reviewCall_.empty())
    {
        for (const FileTransfer& t : files_.files().transfers(nowMs))
        {
            if (t.peer != peer || t.state == FState::Waiting) continue;
            if (!t.live() && t.atMs < start) continue;
            Item item;
            item.file = true;
            item.transfer = t.id;
            item.atMs = std::max(t.atMs, start);
            cards.push_back(item);
            transfers_[t.id] = t;
            liveFiles_ = liveFiles_ || t.live();
        }
    }
    std::stable_sort(cards.begin(), cards.end(), [](const Item& a, const Item& b) { return a.atMs < b.atMs; });
    std::vector<Item> merged;
    std::merge(items_.begin(), items_.end(), cards.begin(), cards.end(), std::back_inserter(merged),
               [](const Item& a, const Item& b) { return a.atMs < b.atMs; });
    items_.swap(merged);
}

void SessionPage::refreshQueue()
{
    std::vector<uint64_t> queued;
    wxArrayString names;
    const std::string& peer = session_.peer();
    for (const FileTransfer& t : files_.files().transfers())
    {
        if (!t.outgoing || t.peer != peer || t.state != FState::Waiting) continue;
        queued.push_back(t.id);
        names.Add(utf8(t.name + " (" + ragtime::files::sizeText(t.size) + ")"));
    }
    bool show = !queued.empty() && !peer.empty() && reviewCall_.empty();
    if (queued != queued_)
    {
        uint64_t picked = 0;
        int n = queueList_->GetSelection();
        if (n != wxNOT_FOUND && (size_t)n < queued_.size()) picked = queued_[(size_t)n];
        queued_ = queued;
        queueList_->Set(names);
        for (size_t i = 0; i < queued_.size(); i++)
        {
            if (queued_[i] == picked) queueList_->SetSelection((int)i);
        }
        queueTitle_->SetLabel(session_.phase() == Phase::Connected
                                  ? wxString::Format(_("Waiting their turn for %s (%zu)"), utf8(peer), queued_.size())
                                  : wxString::Format(_("Queued for the next session with %s (%zu)"), utf8(peer),
                                                     queued_.size()));
    }
    if (queue_->IsShown() != show)
    {
        queue_->Show(show);
        Layout();
    }
}

wxString SessionPage::cardHtml(const FileTransfer& t, bool picked, const wxWindow* list) const
{
    FileRow row = files_.row(t, nowMs_);
    std::string size = ragtime::files::sizeText(t.size);
    std::string progress = ragtime::files::progressText(t.handed > t.done && !t.outgoing ? t.handed : t.done, t.size);
    std::string rate = ragtime::files::rateText(row.bytesPerSecond);
    // A picture or a voice message says so: "the picture shack.j2k", "The
    // voice message hello.sot".
    const wxString bold = "<b>" + htmlEscape(t.name) + "</b>";
    wxString name = bold;
    wxString Name = bold;
    if (t.picture)
    {
        name = wxString::Format(_("the picture %s"), bold);
        Name = wxString::Format(_("The picture %s"), bold);
    }
    else if (t.voice)
    {
        name = wxString::Format(_("the voice message %s"), bold);
        Name = wxString::Format(_("The voice message %s"), bold);
    }
    wxString who = "<b>" + htmlEscape(t.peer) + "</b>";
    auto grey = [picked](const wxString& text) {
        return picked ? text : "<font color=\"" + htmlColour(secondaryText()) + "\">" + text + "</font>";
    };
    auto tinted = [picked](const wxString& text, const wxColour& c) {
        return picked ? text : "<font color=\"" + htmlColour(c) + "\">" + text + "</font>";
    };
    std::string moving = ragtime::files::stateText(row, nowMs_, utcOffsetS_);
    if (!rate.empty()) moving += DOT + rate;

    wxString body;
    if (!t.outgoing)
    {
        switch (t.state)
        {
            case FState::Asking:
                body << wxString::Format(_("%s offers %s, %s"), who, name, htmlEscape(size));
                if (t.expiresInMs != 0)
                    body << grey(utf8(DOT + subst(tr("answer within {0}"),
                                                  {ragtime::session::clockLength(t.expiresInMs)})));
                if (t.kept > 0)
                    body << "<br>"
                         << wxString::Format(_("%s kept from before: Save carries on from there."),
                                             htmlEscape(ragtime::files::progressText(t.kept, t.size)));
                if (!t.error.empty()) body << "<br>" << grey(htmlEscape(t.error));
                body << "<br>" << link(picked, "save", t.id, _("Save")) << "&nbsp;&nbsp; " << link(picked, "saveas", t.id, _("Save as..."))
                     << "&nbsp;&nbsp; " << link(picked, "decline", t.id, _("Decline"));
                break;
            case FState::Receiving:
                body << wxString::Format(_("Receiving %s from %s"), name, who)
                     << grey(utf8(DOT + progress + DOT + moving));
                if (t.autoAccepted) body << grey(" " + _("(taken without asking)"));
                if (t.resumedFrom > 0)
                    body << "<br>"
                         << grey(wxString::Format(_("Carrying on from %s bytes kept from before"),
                                                  htmlEscape(ragtime::files::groupedNumber(t.resumedFrom))));
                body << "&nbsp;&nbsp; " << link(picked, "cancel", t.id, _("Cancel"));
                break;
            case FState::Saved:
                body << wxString::Format(_("%s from %s: %s as %s"), Name, who,
                                         tinted(t.enough ? utf8(subst(tr("saved, stopped at {0}"),
                                                                      {percentOf(t.done, t.size)}))
                                                         : _("saved"),
                                                goodText()),
                                         htmlEscape(t.path))
                     << "&nbsp;&nbsp; " << link(picked, "open", t.id, _("Open")) << "&nbsp;&nbsp; "
                     << link(picked, "folder", t.id, _("Open folder"));
                break;
            default:
            {
                ragtime::files::FinishedFile f;
                f.outgoing = false;
                f.peer = t.peer;
                f.reason = t.error;
                f.result = t.state == FState::Declined         ? ragtime::files::FinishedFile::Result::Declined
                           : t.state == FState::Cancelled      ? ragtime::files::FinishedFile::Result::Cancelled
                           : t.state == FState::CancelledThere ? ragtime::files::FinishedFile::Result::CancelledThere
                           : t.state == FState::Expired        ? ragtime::files::FinishedFile::Result::Expired
                                                               : ragtime::files::FinishedFile::Result::Failed;
                body << wxString::Format(_("%s from %s: %s"), Name, who,
                                         tinted(htmlEscape(ragtime::files::resultLabel(f)), badText()));
                if (t.done > 0 && t.done < t.size && t.state != FState::Declined)
                    body << grey(utf8(DOT + subst(tr("{0} kept, to carry on next time"),
                                                  {ragtime::files::progressText(t.done, t.size)})));
                break;
            }
        }
    }
    else
    {
        switch (t.state)
        {
            case FState::Offered:
                body << wxString::Format(_("You offered %s, %s"), name, htmlEscape(size)) << grey(utf8(DOT + std::string(tr("waiting for an answer"))));
                if (t.expiresInMs != 0) body << grey(utf8(DOT + ragtime::session::clockLength(t.expiresInMs)));
                body << "&nbsp;&nbsp; " << link(picked, "cancel", t.id, _("Cancel"));
                break;
            case FState::Sending:
                body << wxString::Format(_("Sending %s"), name) << grey(utf8(DOT + progress + DOT + moving));
                if (t.resumedFrom > 0)
                    body << "<br>"
                         << grey(wxString::Format(_("%s had %s bytes from before; the rest is going"), who,
                                                  htmlEscape(ragtime::files::groupedNumber(t.resumedFrom))));
                body << "&nbsp;&nbsp; " << link(picked, "cancel", t.id, _("Cancel"));
                break;
            case FState::Delivered:
                body << Name << wxString::FromUTF8(colon())
                     << tinted(htmlEscape(t.enough ? subst(tr("{0} had enough at {1}"),
                                                           {t.peer, percentOf(t.done, t.size)})
                                                   : subst(tr("{0} saved it"), {t.peer})),
                               goodText());
                break;
            default:
            {
                ragtime::files::FinishedFile f;
                f.outgoing = true;
                f.peer = t.peer;
                f.reason = t.error;
                f.result = t.state == FState::Declined         ? ragtime::files::FinishedFile::Result::Declined
                           : t.state == FState::Cancelled      ? ragtime::files::FinishedFile::Result::Cancelled
                           : t.state == FState::CancelledThere ? ragtime::files::FinishedFile::Result::CancelledThere
                           : t.state == FState::Expired        ? ragtime::files::FinishedFile::Result::Expired
                           : t.state == FState::NotTaken       ? ragtime::files::FinishedFile::Result::NotTaken
                                                               : ragtime::files::FinishedFile::Result::Failed;
                body << Name << wxString::FromUTF8(colon()) << tinted(htmlEscape(ragtime::files::resultLabel(f)), badText());
                break;
            }
        }
    }

    // A picture under its line as it stands; one coming to us has a button
    // with the stop sign over its lower right corner, to tell the sender we
    // have enough.
    if (t.picture && pictureHtml_)
    {
        bool stop = !t.outgoing && t.state == FState::Receiving;
        wxString img = pictureHtml_(t.id, list, wxString::Format("view:%llu", (unsigned long long)t.id),
                                    stop ? wxString::Format("enough:%llu", (unsigned long long)t.id) : wxString());
        if (!img.empty()) body << "<br>" << img;
    }
    // A voice message's card under its line, filling as it comes.
    if (t.voice && voiceHtml_)
    {
        wxString voice = voiceHtml_("s" + std::to_string(t.id), list, picked);
        if (!voice.empty()) body << voice;
    }

    wxColour surface = wxSystemSettings::GetColour(wxSYS_COLOUR_LISTBOX);
    wxString card = picked ? wxString() : " bgcolor=\"" + htmlColour(blendColour(surface, ACCENT_BLUE, 0.07)) + "\"";
    wxString html;
    html << "<table width=\"100%\" cellspacing=\"0\" cellpadding=\"2\"><tr>"
         << "<td width=\"" << BADGE_ROOM << "\" valign=\"top\">" << (t.checkedWhole() ? checkedBadge(t.outgoing, list) : wxString())
         << "</td>"
         << "<td valign=\"top\" nowrap>" << grey(clock(t.atMs)) << "</td>"
         << "<td valign=\"top\" width=\"100%\"" << card << ">" << body << "</td>"
         << "</tr></table>";
    return html;
}

void SessionPage::refreshVoices()
{
    list_->refreshChanged();
}

void SessionPage::setPaused(bool paused, const wxString& why)
{
    wxString line = why.empty() ? wxGetTranslation(PAUSED_LINE) : why;
    if (paused_->IsShown() == paused && paused_->GetLabel() == line) return;
    paused_->SetLabel(line);
    paused_->Show(paused);
    Layout();
}

void SessionPage::focusCompose()
{
    if (compose_->IsEnabled() && !showingWords_) compose_->SetFocus();
}

void SessionPage::showPhrases()
{
    if (showingWords_) return;
    std::string typed(typedText(compose_).utf8_str());
    highlightPhrases(compose_, typed, ragtime::text::HamText::phraseSpans(typed),
                     Spelling::get().misspelled(typed, typingAtEnd(compose_)));
}

void SessionPage::send()
{
    if (showingWords_) return;
    std::string typed(typedText(compose_).utf8_str());
    if (onSend_ && onSend_(typed)) compose_->Clear();
    compose_->SetFocus();
}

void SessionPage::showMenu(int row)
{
    const Message* m = row == wxNOT_FOUND ? nullptr : list_->at((size_t)row);
    // A voice card, a transfer's or an earlier session's: Play, or Stop
    // while it plays (the card's own button says which).
    std::string voiceKey;
    if (const FileTransfer* t = row == wxNOT_FOUND ? nullptr : list_->fileAt((size_t)row); t != nullptr && t->voice)
        voiceKey = "s" + std::to_string(t->id);
    else if (m != nullptr && m->kind == Message::Kind::File && m->voice && !m->path.empty())
        voiceKey = "p" + m->path;
    if (m == nullptr && voiceKey.empty()) return;
    if (m != nullptr && m->kind == Message::Kind::Rule) return;
    wxMenu menu;
    if (!voiceKey.empty() && onVoice_)
    {
        menu.Append(ID_PLAY_VOICE, _("&Play"));
        // Its sound as a WAV file, for keeping or playing anywhere.
        menu.Append(ID_SAVE_WAV, _("Save as &WAV..."));
        menu.Bind(wxEVT_MENU, [this, voiceKey](wxCommandEvent&) {
            std::string key = voiceKey;
            CallAfter([this, key]() { onVoice_(key, "voice:wav:0"); });
        }, ID_SAVE_WAV);
        if (m == nullptr)
        {
            menu.Bind(wxEVT_MENU, [this, voiceKey](wxCommandEvent&) {
                std::string key = voiceKey;
                CallAfter([this, key]() { onVoice_(key, "voice:play:0"); });
            }, ID_PLAY_VOICE);
            PopupMenu(&menu);
            return;
        }
        menu.AppendSeparator();
    }
    uint64_t id = m->id;
    wxString text = wxString::FromUTF8(m->text);
    const bool reviewing = !reviewCall_.empty();
    if (!reviewing && session_.canReact(*m))
    {
        uint8_t current = m->myWaiting != 0 ? m->myWaiting : m->myReaction;
        menu.AppendSubMenu(reactionMenu(ID_REACT, current, false,
                                        [this, id](uint8_t code) {
                                            if (onReact_ && code != 0) onReact_(id, code);
                                        }),
                           _("React"));
        menu.AppendSeparator();
    }
    else if (!reviewing && !m->ours && !m->past && m->kind == Message::Kind::Text
             && session_.phase() == SessionChat::Phase::Connected && session_.greeted())
    {
        // Ragtime before 0.2.0 skips reactions: say so rather than send one.
        menu.Append(ID_REACT, wxString::Format(_("React (%s's Ragtime takes none)"), wxString::FromUTF8(session_.peer())))
            ->Enable(false);
        menu.AppendSeparator();
    }
    if (!reviewing && SessionChat::canResend(*m))
    {
        // Into the session that is up; greyed, saying why, when none is.
        bool connected = session_.phase() == SessionChat::Phase::Connected;
        menu.Append(ID_RESEND, connected ? _("Re-send")
                                         : wxString(_("Re-send (no session up)")))->Enable(connected);
        menu.AppendSeparator();
    }
    menu.Append(ID_COPY, _("Copy text"));
    menu.Bind(wxEVT_MENU, [=](wxCommandEvent& e) {
        if (e.GetId() == ID_PLAY_VOICE)
        {
            std::string key = voiceKey;
            if (onVoice_) CallAfter([this, key]() { onVoice_(key, "voice:play:0"); });
        }
        else if (e.GetId() == ID_RESEND)
        {
            if (onResend_) onResend_(id);
        }
        else if (e.GetId() == ID_COPY)
        {
            if (wxTheClipboard->Open())
            {
                wxTheClipboard->SetData(new wxTextDataObject(text));
                wxTheClipboard->Close();
            }
        }
        else
        {
            // Save as WAV has its own handler, bound before this one.
            e.Skip();
        }
    });
    if (!m->ours && !m->from.empty() && !reviewing && onLineMenu_) onLineMenu_(menu, m->from);
    PopupMenu(&menu);
}
