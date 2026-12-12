#include "BroadcastPage.h"

#include <algorithm>
#include <ctime>
#include <initializer_list>
#include <utility>

#include <wx/bmpbuttn.h>
#include <wx/button.h>
#include <wx/tglbtn.h>
#include <wx/clipbrd.h>
#include <wx/datetime.h>
#include <wx/htmllbox.h>
#include <wx/menu.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#if defined(__WXGTK3__)
#include <gtk/gtk.h>
#endif

#include "ChatList.h"
#include "DrawnIcon.h"
#include "GearshiftIcon.h"
#include "FindStrip.h"
#include "Html.h"
#include "Language.h"
#include "PhraseHighlight.h"
#include "Spelling.h"
#include "ReactionChips.h"
#include "SealBadge.h"
#include "Theme.h"
#include "ragtime/gearbox/Gearbox.h"

using namespace ragtime::broadcast;
using State = Message::State;

namespace
{

const char* const PAUSED_LINE = RT_N_("Sending is paused: messages wait as Queued until you press Pause sending again.");


// Room for the seal badge (SEAL_BADGE_PX) in every row.
constexpr int BADGE_ROOM = SEAL_BADGE_PX + 4;

// "14:32" today, "22 Oct 14:32" on another day (from the log).
wxString clock(uint64_t ms);

// A broadcast file's line, the sender in bold: "<b>W1AW</b> broadcasts a
// picture: shack.jp2". past: one from the log, gone by.
wxString fileLineHtml(bool ours, bool past, const std::string& from, bool voice, bool picture, const wxString& what)
{
    wxString format;
    if (ours)
        format = voice ? _("<b>You</b> broadcast a voice message: %s")
                 : picture ? _("<b>You</b> broadcast a picture: %s")
                           : _("<b>You</b> broadcast a file: %s");
    else if (past)
        format = voice ? _("<b>%s</b> broadcast a voice message: %s")
                 : picture ? _("<b>%s</b> broadcast a picture: %s")
                           : _("<b>%s</b> broadcast a file: %s");
    else
        format = voice ? _("<b>%s</b> broadcasts a voice message: %s")
                 : picture ? _("<b>%s</b> broadcasts a picture: %s")
                           : _("<b>%s</b> broadcasts a file: %s");
    return ours ? wxString::Format(format, what) : wxString::Format(format, htmlEscape(from), what);
}

std::string joinCalls(const std::vector<std::string>& calls)
{
    return listOf(calls);
}

// An @message of ours whose station sent its Ack.
bool acknowledged(const Message& m)
{
    return m.ours && !m.past && m.state == State::Acknowledged;
}

// An @message of ours that went, its Ack not back yet.
bool awaitingAck(const Message& m)
{
    return m.ours && !m.past && m.state == State::Sent && m.ackWanted;
}

// The badge on a message's left (Jeff, 2026-10-24): ours shows its state
// (StatusBadge) until a seal says more. Once its seal has gone the seal's
// badge shows (Held's for an acknowledged @message), Repairing while it
// goes again, and Awaiting while a sealed line's seal hasn't gone (an
// @message keeps its tick, as the Ack matters more). Theirs shows only the
// seal's. What came before Ragtime last closed shows its state alone.
wxString badgeFor(const Message& m, ragtime::broadcast::Seals::Mark mark, const wxWindow* window)
{
    using Mark = ragtime::broadcast::Seals::Mark;
    if (!m.ours) return m.past ? wxString() : sealBadgeHtml(mark, window);
    switch (m.state)
    {
        case State::Queued:
            return statusBadgeHtml(StatusBadge::Queued, window);
        case State::Sending:
            return statusBadgeHtml(StatusBadge::Sending, window);
        case State::Held:
            return statusBadgeHtml(StatusBadge::Held, window);
        case State::NotSent:
            return statusBadgeHtml(StatusBadge::NotSent, window);
        case State::Cancelled:
            return statusBadgeHtml(StatusBadge::Cancelled, window);
        case State::Sent:
        case State::Acknowledged:
        case State::Heard:
            break;
    }
    bool acked = m.state == State::Acknowledged;
    if (m.past || mark == Mark::None || (mark == Mark::Awaiting && (m.ackWanted || acked)))
        return statusBadgeHtml(acked ? StatusBadge::Acknowledged : StatusBadge::Sent, window);
    if (acked && mark == Mark::Sealed) return sealBadgeHtml(Mark::Held, window);
    return sealBadgeHtml(mark, window);
}

// What a message's seal badge means, for the greyed line atop its menu;
// empty when there is nothing to say.
std::string sealLine(const Message& m, const ragtime::broadcast::Seals::ItemMark& mark)
{
    using Mark = ragtime::broadcast::Seals::Mark;
    // The seal's time, " 16:04", or nothing.
    std::string at = mark.sealedMs == 0 ? std::string() : " " + std::string(clock(mark.sealedMs).utf8_str());
    std::string acked = acknowledged(m) ? subst(tr("Acknowledged by {0}"), {m.to}) : std::string();
    std::string ack = awaitingAck(m) ? subst(tr("Sent; no ack from {0} yet"), {m.to}) : acked;
    switch (mark.mark)
    {
        case Mark::Awaiting:
            // Jeff, 2026-10-24: "Not yet verified by seal" while seals are
            // on; with them off (Mark::None) the words just leave it out.
            return subst(tr("{0}. Not yet verified by seal (it goes after a minute's quiet)"),
                         {ack.empty() ? tr("Sent") : ack});
        case Mark::Sealed:
            if (!m.ours) return subst(tr("Sealed: {0}'s seal lists it, and it matches"), {m.from});
            if (!acked.empty()) return subst(tr("{0}, and sealed{1}"), {acked, at});
            if (!mark.sentAgainFor.empty())
                return subst(trn("Sealed{0}, and sent again for {1}, who hasn't asked for a repair since, though "
                                 "silence doesn't prove they have it",
                                 "Sealed{0}, and sent again for {1}, who haven't asked for a repair since, though "
                                 "silence doesn't prove they have it",
                                 mark.sentAgainFor.size()),
                             {at, joinCalls(mark.sentAgainFor)});
            return subst(tr("Sealed{0}. No one has asked for a repair yet, though silence doesn't prove they all have it"),
                         {at});
        case Mark::Repairing:
            return mark.wanting.empty() ? tr("Repairing: asked for, and it goes again")
                                        : subst(tr("Repairing: {0} asked for it, and it goes again"),
                                                {joinCalls(mark.wanting)});
        case Mark::Held:
            if (!acked.empty() && mark.holders.empty()) return subst(tr("{0}, and sealed{1}"), {acked, at});
            return (acked.empty() ? std::string() : acked + "; ")
                   + subst(tr("Held by {0}: a repair request under its seal{1} didn't ask for it"),
                           {joinCalls(mark.holders), at});
        case Mark::Mismatch:
            return subst(tr("Doesn't match {0}'s seal: a good copy is asked for"), {m.from});
        case Mark::None:
            break;
    }
    if (!ack.empty()) return ack;
    if (m.ours && !m.past && m.state == Message::State::Sent) return tr("Sent");
    return std::string();
}

// What a message's badge means: the words that were on the right of ours,
// and what its seal says. For the badge's tooltip and the greyed line atop
// its menu; empty when there is nothing to say.
std::string statusLine(const Message& m, const ragtime::broadcast::Seals::ItemMark* mark)
{
    if (m.ours)
    {
        std::string closed = m.past ? tr(" (before Ragtime last closed)") : std::string();
        switch (m.state)
        {
            case State::Queued:
                return tr("Queued: waiting its turn, not yet given to the modem");
            case State::Sending:
                return tr("Sending: added to the modem's send queue; waiting for a clear channel");
            case State::Held:
                return tr("Held: in the modem's send queue; held until our session goes idle");
            case State::NotSent:
                return subst(tr("Not sent: the modem dropped it, the link to it closed, or two minutes passed{0}. "
                                "Right click to re-send"),
                             {closed});
            case State::Cancelled:
                return tr("Cancelled: taken back before it went") + closed;
            case State::Sent:
            case State::Acknowledged:
            case State::Heard:
                break;
        }
        if (m.past)
            return (m.state == State::Acknowledged ? subst(tr("Acknowledged by {0}"), {m.to}) : tr("Sent")) + closed;
    }
    return mark == nullptr ? std::string() : sealLine(m, *mark);
}

// A ping row's tooltip: what the figures are.
wxString pingTip(const Message& m)
{
    if (!m.ours)
        return _("Its Ragtime asked how well we hear it; ours answered by itself, with our data2g-host's S/N "
               "for its ping, in the gear it pinged in.");
    if (m.state == State::Acknowledged)
        return _("It hears us at: the S/N its data2g-host gave for our ping. We hear it at: ours for its pong. "
               "Both in dB in 2500 Hz, the gearshift's scale; the pong came back in the ping's gear.");
    if (m.unanswered)
        return _("No pong yet: it may not have heard the ping, we may not have heard the pong, or its Ragtime is "
               "older than 0.2.0. A late pong still counts. Right click to ping again.");
    return _("It answers by itself, in the same gear, with the S/N its host heard us at.");
}

// The Gear button's speedometer, as wide as fits over the gear's name
// with the button no taller than Send.
constexpr int GEAR_ICON_DIP = 30;

// Trims a button's padding off top and foot, so a tall picture fits it at the
// height of the buttons beside it. GTK pads an image button generously;
// elsewhere the padding is slim already.
void snugButton(wxWindow* button)
{
#if defined(__WXGTK3__)
    GtkWidget* widget = reinterpret_cast<GtkWidget*>(button->GetHandle());
    if (widget == nullptr || !GTK_IS_BUTTON(widget)) return;
    GtkCssProvider* css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, "button { padding: 0 4px; min-height: 0; }", -1, nullptr);
    gtk_style_context_add_provider(gtk_widget_get_style_context(widget), GTK_STYLE_PROVIDER(css),
                                   GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);
    button->InvalidateBestSize();
#else
    (void)button;
#endif
}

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

const int ID_REPLY = wxID_HIGHEST + 401;
const int ID_CANCEL = wxID_HIGHEST + 402;
const int ID_RESEND = wxID_HIGHEST + 403;
const int ID_COPY = wxID_HIGHEST + 404;
const int ID_SEAL_LINE = wxID_HIGHEST + 405;
const int ID_SAVE_WAV = wxID_HIGHEST + 406;
const int ID_EDIT = wxID_HIGHEST + 407;
const int ID_FILE_ACTION = wxID_HIGHEST + 410;     // and FILE_MENU_IDS after it
const int ID_REACT = wxID_HIGHEST + 474;           // and REACTION_MENU_IDS after it

} // namespace

class MessageList : public ChatList
{
public:
    explicit MessageList(BroadcastPage* owner)
        : ChatList(owner)
        , owner_(owner)
    {
    }

    const Message* at(size_t n) const
    {
        const auto& all = owner_->chat_.messages();
        return n < all.size() ? &all[n] : nullptr;
    }

protected:
    std::vector<std::string> callsIn(size_t row) const override
    {
        std::vector<std::string> calls;
        const Message* m = at(row);
        if (m == nullptr) return calls;
        for (const std::string* call : {&m->from, &m->to})
            if (!call->empty()) calls.push_back(*call);
        for (const Message::Hand& hand : m->hands)
            if (!hand.call.empty()) calls.push_back(hand.call);
        return calls;
    }

    void OnLinkClicked(size_t n, const wxHtmlLinkInfo& link) override
    {
        const Message* m = at(n);
        if (m == nullptr) return;
        if (uint8_t code = reactionHref(link.GetHref()))
        {
            // A chip: ours added to it, or, ours still waiting, taken back.
            bool takeBack = code == m->myWaiting && owner_->chat_.reactionWaiting(m->id);
            uint64_t id = m->id;
            BroadcastPage* owner = owner_;
            if (owner_->onReact_) owner_->CallAfter([owner, id, code, takeBack]() { owner->onReact_(id, takeBack ? 0 : code); });
            return;
        }
        const wxString href = link.GetHref();
        if (href.StartsWith("voice:"))
        {
            // A voice card: a live file's, or a file line's from its file.
            std::string key = m->file != 0 ? "b" + std::to_string(m->file) : m->path.empty() ? "" : "p" + m->path;
            if (key.empty() || !owner_->onVoice_) return;
            std::string what(href.utf8_str());
            BroadcastPage* owner = owner_;
            owner_->CallAfter([owner, key, what]() { owner->onVoice_(key, what); });
            return;
        }
        if (href == "card" || href.StartsWith("card:"))
        {
            // A plugin's card: its picture or a button, back to the plugin.
            if (m->kind != Message::Kind::Note || !owner_->onCard_) return;
            uint64_t id = m->id;
            std::string button = href == "card" ? std::string() : std::string(href.Mid(5).utf8_str());
            BroadcastPage* owner = owner_;
            owner_->CallAfter([owner, id, button]() { owner->onCard_(id, button); });
            return;
        }
        if (href == "plugin")
        {
            // A notice's plugin name: the plugin opens it, in its tab.
            if (m->kind != Message::Kind::Note || m->app == 0 || !owner_->onNoticeOpened_) return;
            ragtime::plugin::Notice notice;
            notice.path = ragtime::plugin::Path::Broadcast;
            notice.from = m->from;
            notice.to = m->to;
            notice.text = m->text;
            notice.name = m->appName;
            notice.ours = m->ours;
            notice.app = m->app;
            notice.time = m->appTime;
            notice.data = m->appData;
            BroadcastPage* owner = owner_;
            owner_->CallAfter([owner, notice]() { owner->onNoticeOpened_(notice); });
            return;
        }
        if (href == "follow")
        {
            // A heard QSY's Follow: MainFrame asks first, then tunes.
            if (m->kind != Message::Kind::Note || m->qsyHz == 0 || !owner_->onFollow_) return;
            std::string call = m->from;
            uint64_t hz = m->qsyHz;
            ragtime::protocol::Status::Width width = m->qsyWidth;
            BroadcastPage* owner = owner_;
            owner_->CallAfter([owner, call, hz, width]() { owner->onFollow_(call, hz, width); });
            return;
        }
        if (href == "gear")
        {
            // A station's gear: ours from now on.
            if (m->mode.empty() || m->ours || !owner_->onAdoptGear_) return;
            std::string mode = m->mode;
            BroadcastPage* owner = owner_;
            owner_->CallAfter([owner, mode]() { owner->onAdoptGear_(mode); });
            return;
        }
        if (href == "pastpicture")
        {
            if (m->path.empty() || !owner_->onViewPast_) return;
            std::string path = m->path;
            BroadcastPage* owner = owner_;
            owner_->CallAfter([owner, path]() { owner->onViewPast_(path); });
            return;
        }
        if (m->file != 0 && owner_->onFileAction_)
            owner_->onFileAction_(m->file, std::string(href.utf8_str()));
    }

    wxString rowMarkup(size_t n) const override
    {
        return listText(OnGetItem(n), IsSelected(n));
    }

    wxString OnGetItem(size_t n) const override
    {
        const Message* m = at(n);
        if (m == nullptr) return wxString();
        bool picked = IsSelected(n);
        auto colour = [picked](const wxColour& c) {
            return picked ? wxString() : " color=\"" + htmlColour(c) + "\"";
        };
        if (m->kind == Message::Kind::Rule) return ruleItem(*m, picked);
        if (m->file != 0) return fileItem(*m, picked);
        if (m->kind == Message::Kind::File) return pastFileItem(*m, picked);
        if (m->kind == Message::Kind::Ping || m->kind == Message::Kind::RollCall) return pingItem(*m, picked);
        if (m->kind == Message::Kind::Note) return noteItem(*m, picked);
        const std::string& me = owner_->chat_.settings().callsign;
        // What came before Ragtime last closed reads in grey.
        wxString body = m->past ? colour(secondaryText()) : wxString();

        wxString to;
        if (!m->to.empty())
        {
            bool toMe = !me.empty() && m->to == me;
            to << "<font" << colour(m->past ? secondaryText() : accentText()) << ">@" << htmlEscape(m->to) << (toMe ? " (you)" : "")
               << "</font> ";
        }

        // The badge says the state; its tooltip says it in words (Jeff,
        // 2026-10-24: in place of the words on the right).
        using Mark = ragtime::broadcast::Seals::Mark;
        Mark mark = owner_->sealMark_ && !m->past ? owner_->sealMark_(*m).mark : Mark::None;
        wxString badge = badgeFor(*m, mark, this);
        // On the right, the gear it went (or goes) in, by its short name
        // (Jeff, 2026-10-24: in place of the state's words); a station's,
        // the gear it came in, as a link that adopts it.
        wxString gear = gearCell(*m, picked, colour(secondaryText()));

        wxString html;
        html << "<table width=\"100%\" cellspacing=\"0\" cellpadding=\"2\"><tr>"
             << "<td width=\"" << BADGE_ROOM << "\" valign=\"top\">" << badge << "</td>"
             << "<td valign=\"top\" nowrap><font" << colour(secondaryText()) << ">" << clock(m->atMs)
             << "</font></td>"
             << "<td valign=\"top\" width=\"100%\"><font" << body << "><b>"
             << (m->from.empty() ? "<i>" + _("unknown") + "</i>" : htmlEscape(m->from)) << "</b>&nbsp; " << to
             << htmlEscape(m->text) << "</font>";
        // Fixed before its seal: what it first said is in the tooltip.
        if (m->edited) html << " <font size=\"-1\"" << colour(secondaryText()) << ">(edited)</font>";
        // From a client that isn't Ragtime (issue #274).
        if (m->plain) html << " <font size=\"-1\"" << colour(secondaryText()) << ">" << _("(plain text)") << "</font>";
        // Its reactions, as chips under it.
        wxString chips = reactionChipsHtml(m->reactions, m->myReaction, m->myWaiting, me, owner_->chat_.canReact(*m),
                                           owner_->chat_.reactionWaiting(m->id), picked);
        if (!chips.empty()) html << "<br>" << chips;
        html << "</td>"
             << "<td valign=\"top\" nowrap align=\"right\">" << gear << "</td>"
             << "</tr></table>";
        return html;
    }

private:
    // Where Ragtime last closed: what is above came before.
    wxString ruleItem(const Message& m, bool picked) const
    {
        wxString font = picked ? wxString() : " color=\"" + htmlColour(secondaryText()) + "\"";
        wxString html;
        html << "<table width=\"100%\" cellspacing=\"0\" cellpadding=\"2\"><tr>"
             << "<td width=\"50%\" valign=\"middle\"><hr></td>"
             << "<td nowrap valign=\"middle\"><font size=\"-1\"" << font << ">" << wxString::Format(_("Ragtime closed %s"), clock(m.atMs))
             << "</font></td>"
             << "<td width=\"50%\" valign=\"middle\"><hr></td>"
             << "</tr></table>";
        return html;
    }

    // A ping and its pong, or a station's ping to us: one line, greyed,
    // with its state's badge while it goes, Acknowledged's once the pong is
    // back, and the gear on the right.
    // A plugin's line: its notice, ours or a station's, or a note it put
    // here, in italics under the plugin's name (docs/PLUGINS.md).
    wxString noteItem(const Message& m, bool picked) const
    {
        wxString font = picked ? wxString() : " color=\"" + htmlColour(secondaryText()) + "\"";
        std::string line = m.from.empty() ? m.text : m.from + " " + m.text;
        wxString name = noteName(m.appName, m.app != 0 && owner_->noticeOpens_ && owner_->noticeOpens_(m.app),
                                 picked);
        // A heard QSY: follow the station there, when the rig can be tuned.
        if (m.qsyHz != 0 && !m.ours && owner_->canFollow_ && owner_->canFollow_())
            name << wxString::FromUTF8(" \xc2\xb7 ") << htmlLink("follow", _("Follow"), picked);
        wxString html;
        html << "<table width=\"100%\" cellspacing=\"0\" cellpadding=\"2\"><tr>"
             << "<td width=\"" << BADGE_ROOM << "\" valign=\"top\"></td>"
             << "<td valign=\"top\" nowrap><font" << font << ">" << clock(m.atMs) << "</font></td>"
             << "<td valign=\"top\" width=\"100%\"><font" << font << "><i>" << htmlEscape(line) << name
             << "</i></font>" << (owner_->cardHtml_ ? owner_->cardHtml_(m.id, picked, this) : wxString()) << "</td>"
             << "</tr></table>";
        return html;
    }

    // The right-hand column: the gear a line went or came in, by its short
    // name. Ours, and what came before Ragtime last closed, in grey; a
    // station's heard now, in the gear its host says it came in (Data2G PR
    // #455), as a link that puts us in that gear (Jeff, 2026-12-07).
    wxString gearCell(const Message& m, bool picked, const wxString& font) const
    {
        if (m.mode.empty()) return wxString();
        wxString name = htmlEscape(owner_->nameMode_ ? owner_->nameMode_(m.mode) : m.mode);
        if (!m.ours && !m.past && owner_->onAdoptGear_) return htmlLink("gear", name, picked);
        return "<font" + font + ">" + name + "</font>";
    }

    wxString pingItem(const Message& m, bool picked) const
    {
        wxString font = picked ? wxString() : " color=\"" + htmlColour(secondaryText()) + "\"";
        wxString badge;
        if (m.ours)
        {
            switch (m.state)
            {
                case State::Queued:
                    badge = statusBadgeHtml(StatusBadge::Queued, this);
                    break;
                case State::Sending:
                    badge = statusBadgeHtml(StatusBadge::Sending, this);
                    break;
                case State::Held:
                    badge = statusBadgeHtml(StatusBadge::Held, this);
                    break;
                case State::NotSent:
                    badge = statusBadgeHtml(StatusBadge::NotSent, this);
                    break;
                case State::Cancelled:
                    badge = statusBadgeHtml(StatusBadge::Cancelled, this);
                    break;
                case State::Acknowledged:
                    badge = statusBadgeHtml(StatusBadge::Acknowledged, this);
                    break;
                case State::Sent:
                    if (!m.unanswered) badge = statusBadgeHtml(StatusBadge::Sent, this);
                    break;
                case State::Heard:
                    break;
            }
        }
        wxString gear = gearCell(m, picked, font);
        wxString html;
        html << "<table width=\"100%\" cellspacing=\"0\" cellpadding=\"2\"><tr>"
             << "<td width=\"" << BADGE_ROOM << "\" valign=\"top\">" << badge << "</td>"
             << "<td valign=\"top\" nowrap><font" << font << ">" << clock(m.atMs) << "</font></td>"
             << "<td valign=\"top\" width=\"100%\"><font" << font << "><i>"
             << htmlEscape(m.kind == Message::Kind::RollCall ? rollCallLine(m) : pingLine(m)) << "</i></font></td>"
             << "<td valign=\"top\" nowrap align=\"right\">" << gear << "</td>"
             << "</tr></table>";
        return html;
    }

    // A broadcast file from the log: one line, greyed, and how it ended.
    wxString pastFileItem(const Message& m, bool picked) const
    {
        wxString font = picked ? wxString() : " color=\"" + htmlColour(secondaryText()) + "\"";
        wxString html;
        html << "<table width=\"100%\" cellspacing=\"0\" cellpadding=\"2\"><tr>"
             << "<td width=\"" << BADGE_ROOM << "\"></td>"
             << "<td valign=\"top\" nowrap><font" << font << ">" << clock(m.atMs) << "</font></td>"
             << "<td valign=\"top\" width=\"100%\"><font" << font << ">"
             << fileLineHtml(m.ours, true, m.from, m.voice, m.picture, htmlEscape(m.text)) << "</font>";
        // A picture or a voice message kept, under its line from its file,
        // as Ragtime showed it before it closed.
        if (m.picture && !m.path.empty() && owner_->pastPictureHtml_)
        {
            wxString img = owner_->pastPictureHtml_(m.path, this, "pastpicture");
            if (!img.empty()) html << "<br>" << img;
        }
        if (m.voice && !m.path.empty() && owner_->voiceHtml_)
        {
            wxString card = owner_->voiceHtml_("p" + m.path, this, picked);
            if (!card.empty()) html << card;
        }
        html << "</td>"
             << "<td valign=\"top\" nowrap align=\"right\"><font" << font << ">" << htmlEscape(m.outcome)
             << "</font></td>"
             << "</tr></table>";
        return html;
    }

    // A broadcast file: who, the file, its state, and its links.
    wxString fileItem(const Message& m, bool picked) const
    {
        auto colour = [picked](const wxColour& c) {
            return picked ? wxString() : " color=\"" + htmlColour(c) + "\"";
        };
        FileCard card;
        if (!owner_->fileCard_ || !owner_->fileCard_(m.file, card)) card.what = m.text;
        wxColour c = secondaryText();
        if (card.good) c = goodText();
        if (card.bad) c = badText();
        wxString links;
        for (const auto& action : card.actions)
        {
            if (!links.empty()) links << " &middot; ";
            links << htmlLink(htmlEscape(action.first), htmlEscape(action.second), picked);
        }
        // Its seal's badge, as a chat line's (its announce is the item the
        // seal lists); none until a seal says something, as the card's
        // state says how it goes.
        using Mark = ragtime::broadcast::Seals::Mark;
        Mark mark = owner_->sealMark_ ? owner_->sealMark_(m).mark : Mark::None;
        wxString badge = mark == Mark::None ? wxString() : sealBadgeHtml(mark, this);
        wxString html;
        html << "<table width=\"100%\" cellspacing=\"0\" cellpadding=\"2\"><tr>"
             << "<td width=\"" << BADGE_ROOM << "\" valign=\"top\">" << badge << "</td>"
             << "<td valign=\"top\" nowrap><font" << colour(secondaryText()) << ">" << clock(m.atMs)
             << "</font></td>"
             << "<td valign=\"top\" width=\"100%\">"
             << fileLineHtml(m.ours, false, m.from, card.voice, card.picture, htmlEscape(card.what));
        // A voice message's card, filling as it comes.
        if (card.voice && owner_->voiceHtml_)
        {
            wxString voice = owner_->voiceHtml_("b" + std::to_string(m.file), this, picked);
            if (!voice.empty()) html << voice;
        }
        // A picture shows as it stands, sharper as more of it comes.
        if (card.picture && owner_->pictureHtml_)
        {
            wxString img = owner_->pictureHtml_(m.file, this, "view");
            if (!img.empty()) html << "<br>" << img;
            // Its digest covers only the whole file, so a part of it can't
            // be checked against anything yet.
            if (!img.empty() && !m.ours && !card.good)
                html << "<br><font" << colour(secondaryText()) << "><i>As it has come so far, not yet verified</i></font>";
        }
        // The state under it, where a long one ("Stopped at 3 of 13 pieces.
        // Repairs open until ...") can wrap, then the links.
        html << "<br><font" << colour(c) << ">" << htmlEscape(card.state) << "</font>";
        if (!links.empty()) html << "&nbsp;&nbsp; " << links;
        html << "</td>"
             << "</tr></table>";
        return html;
    }

    BroadcastPage* owner_;
};

BroadcastPage::BroadcastPage(wxWindow* parent, const BroadcastChat& chat)
    : wxPanel(parent)
    , chat_(chat)
{
    list_ = new MessageList(this);
    // Scrolled near the top: the page of history before it.
    list_->onNearTop([this]() {
        if (!onLoadOlder_) return;
        if (onHoldHistory_) onHoldHistory_(true);
        size_t added = onLoadOlder_();
        if (added == 0) return;
        list_->showRowsAbove(chat_.messages().size(), added);
        shownVersion_ = chat_.version();
    });
    followThemeBackground(list_, wxSYS_COLOUR_LISTBOX);
    scrollbarBeside(list_);
    paused_ = new wxStaticText(this, wxID_ANY,
                               wxGetTranslation(PAUSED_LINE));
    followThemeText(paused_, secondaryText);
    paused_->Hide();
    editStrip_ = new wxStaticText(this, wxID_ANY, wxEmptyString);
    followThemeText(editStrip_, accentText);
    editStrip_->Hide();

    compose_ = new wxTextCtrl(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxTE_PROCESS_ENTER | PHRASE_ENTRY_STYLE);
    followThemeEntry(compose_);
    setEntryHint(compose_, _("Message to everyone on D2G; start with @CALL for one station"));
    compose_->SetMaxLength((unsigned long)MAX_TYPED);
    // A floppy disk rather than "File...", to save room (Jeff, 2026-10-23).
    file_ = new wxBitmapButton(this, wxID_ANY, floppyIcon(wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT)));
    file_->SetToolTip(_("Broadcast a file to everyone on D2G (300 KB at most), with repairs for stations that "
                      "miss pieces"));
    // The picture button, just left of the floppy (Jeff, 2026-10-27).
    picture_ = new wxBitmapButton(this, wxID_ANY, pictureIcon(wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT)));
    picture_->SetToolTip(_("Broadcast a picture to everyone on D2G: shrunk and coded as JPEG 2000 or Cool-chic to fit "
                         "the time you allow, shown as it comes"));
    // The microphone deck's button, left of the picture's.
    mic_ = new wxBitmapToggleButton(this, wxID_ANY, microphoneIcon(wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT)));
    mic_->SetToolTip(_("The microphone deck: hold Push to talk to record a voice message for the net, or for the "
                     "station you're in a session with"));
    // The gearshift: a speedometer with the gear's short name under it
    // ("A29") in small type, both drawn in the button's picture.
    gear_ = new wxBitmapButton(this, wxID_ANY, wxBitmapBundle(), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    snugButton(gear_);
    drawGearButton();
    send_ = new wxButton(this, wxID_ANY, _("Send"));
    file_->SetMinSize(wxSize(-1, std::max(file_->GetBestSize().y, send_->GetBestSize().y)));
    picture_->SetMinSize(wxSize(-1, std::max(picture_->GetBestSize().y, send_->GetBestSize().y)));
    mic_->SetMinSize(wxSize(-1, std::max(mic_->GetBestSize().y, send_->GetBestSize().y)));
    gear_->SetMinSize(wxSize(FromDIP(48), send_->GetBestSize().y));

    // Send, the file button, then the gearshift, as on the Session tab
    // (Jeff, 2026-10-23); Tab moves through them in the same order.
    mic_->MoveAfterInTabOrder(send_);
    picture_->MoveAfterInTabOrder(mic_);
    file_->MoveAfterInTabOrder(picture_);
    gear_->MoveAfterInTabOrder(file_);
    buttons_ = new wxBoxSizer(wxHORIZONTAL);
    buttons_->Add(send_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 6);
    buttons_->Add(mic_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 6);
    buttons_->Add(picture_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 6);
    buttons_->Add(file_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 6);
    buttons_->Add(gear_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 6);
    row_ = new wxBoxSizer(wxHORIZONTAL);
    row_->Add(compose_, 1, wxALIGN_CENTER_VERTICAL);
    row_->Add(buttons_, 0, wxEXPAND);
    under_ = new wxBoxSizer(wxHORIZONTAL);

    // After a jump from the Search tab: which hit shows, and the others.
    find_ = new FindStrip(this);
    Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& e) {
        if (e.GetKeyCode() == WXK_ESCAPE && find_->IsShown() && editing_ == 0)
        {
            find_->close();
            return;
        }
        e.Skip();
    });

    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(find_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);
    sizer->Add(list_, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);
    sizer->Add(paused_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);
    sizer->Add(editStrip_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);
    sizer->Add(row_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);
    sizer->Add(under_, 0, wxEXPAND | wxLEFT | wxRIGHT, 6);
    sizer->AddSpacer(6);
    SetSizer(sizer);
    // In a narrow tab the Gear and Send buttons go under the line, so the
    // line keeps room to type.
    Bind(wxEVT_SIZE, [this](wxSizeEvent& e) {
        arrange(e.GetSize().x);
        e.Skip();
    });

    compose_->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) { send(); });
    // Up in an empty line (or one with only "@CALL ") fixes our newest
    // line still open; Esc leaves a fix.
    compose_->Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& e) {
        if (e.GetKeyCode() == WXK_ESCAPE && editing_ != 0)
        {
            endEdit();
            compose_->Clear();
            return;
        }
        // Empty, or only the address Send leaves for the next line.
        wxString typed = typedText(compose_);
        typed.Trim(true).Trim(false);
        bool bare = typed.empty() || (typed.StartsWith("@") && typed.Find(' ') == wxNOT_FOUND);
        if (e.GetKeyCode() == WXK_UP && editing_ == 0 && bare && !e.HasAnyModifiers())
        {
            const auto& all = chat_.messages();
            for (auto it = all.rbegin(); it != all.rend(); ++it)
            {
                if (!it->ours || it->kind != Message::Kind::Text || it->past) continue;
                if (chat_.canEdit(*it)) startEdit(it->id);
                break;
            }
            if (editing_ != 0) return;
        }
        e.Skip();
    });
    compose_->Bind(wxEVT_TEXT, [this](wxCommandEvent& e) {
        showPhrases();
        e.Skip();
    });
    Spelling::get().attach(compose_, [this]() { showPhrases(); });
    send_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { send(); });
    gear_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (onGear_) onGear_();
    });
    file_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (onBroadcastFile_) onBroadcastFile_();
    });
    picture_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (onBroadcastPicture_) onBroadcastPicture_();
    });
    mic_->Bind(wxEVT_TOGGLEBUTTON, [this](wxCommandEvent&) {
        // The deck says whether it is open (setVoiceDeckLit).
        mic_->SetValue(!mic_->GetValue());
        if (onVoiceDeck_) onVoiceDeck_();
    });
    // The picture, the floppy and the speedometer follow the theme's text colour, light or dark.
    Bind(wxEVT_SYS_COLOUR_CHANGED, [this](wxSysColourChangedEvent& e) {
        const wxColour ink = wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT);
        file_->SetBitmap(floppyIcon(ink));
        picture_->SetBitmap(pictureIcon(ink));
        mic_->SetBitmap(microphoneIcon(ink));
        drawGearButton();
        e.Skip();
    });
    list_->Bind(wxEVT_CONTEXT_MENU, [this](wxContextMenuEvent& e) {
        wxPoint at = list_->ScreenToClient(e.GetPosition());
        int row = e.GetPosition() == wxDefaultPosition ? list_->GetSelection() : list_->VirtualHitTest(at.y);
        if (row != wxNOT_FOUND) list_->SetSelection(row);
        showMenu(row);
    });
    list_->Bind(wxEVT_MOTION, [this](wxMouseEvent& e) {
        const Message* m = list_->at((size_t)std::max(0, list_->VirtualHitTest(e.GetPosition().y)));
        wxString tip;
        if (m != nullptr && m->kind == Message::Kind::Text && list_->VirtualHitTest(e.GetPosition().y) != wxNOT_FOUND)
        {
            // Over the badge, what it means; elsewhere, when and how it went.
            if (e.GetPosition().x < list_->GetMargins().x + list_->FromDIP(BADGE_ROOM + 4))
            {
                SealMark mark;
                bool marked = sealMark_ && !m->past;
                if (marked) mark = sealMark_(*m);
                tip = wxString::FromUTF8(statusLine(*m, marked ? &mark : nullptr));
            }
            else
            {
                tip = wxDateTime((time_t)m->time).FormatISOCombined(' ') + wxString::Format(_(", item %u"), m->seq);
                if (!m->mode.empty())
                {
                    const wxString name = wxString::FromUTF8(nameMode_ ? nameMode_(m->mode) : m->mode);
                    if (m->ours || m->past || !onAdoptGear_)
                        tip += ", " + name;
                    else
                        tip += "\n" + wxString::Format(_("Heard in %s. Click %s on the right to send in it too."), name, name);
                }
                if (m->edited && !m->firstText.empty())
                    tip += "\n" + wxString::Format(m->ours ? _("Edited before its seal. First sent as: %s")
                                                            : _("Edited before its seal. First heard as: %s"),
                                                    wxString::FromUTF8(m->firstText));
                else if (m->edited)
                    tip += "\n" + _("Edited before its seal, before we heard it");
            }
        }
        if (m != nullptr && m->kind == Message::Kind::File && !m->past && sealMark_
            && list_->VirtualHitTest(e.GetPosition().y) != wxNOT_FOUND
            && e.GetPosition().x < list_->GetMargins().x + list_->FromDIP(BADGE_ROOM + 4))
            tip = wxString::FromUTF8(sealLine(*m, sealMark_(*m)));
        if (m != nullptr && m->kind == Message::Kind::Ping && list_->VirtualHitTest(e.GetPosition().y) != wxNOT_FOUND)
            tip = pingTip(*m);
        list_->SetToolTip(tip);
        e.Skip();
    });
    refresh();
}

void BroadcastPage::setVoiceDeckLit(bool lit)
{
    if (mic_->GetValue() != lit) mic_->SetValue(lit);
}

void BroadcastPage::arrange(int width)
{
    bool stack = buttons_->GetMinSize().x + FromDIP(260) > width;
    if (stack == stacked_) return;
    (stacked_ ? under_ : row_)->Detach(buttons_);
    under_->Clear();    // its spacer
    if (stack)
    {
        under_->AddStretchSpacer();
        under_->Add(buttons_, 0, wxEXPAND | wxTOP, 6);
    }
    else
    {
        row_->Add(buttons_, 0, wxEXPAND);
    }
    stacked_ = stack;
    Layout();
}

void BroadcastPage::startEdit(uint64_t id)
{
    const Message* m = chat_.find(id);
    if (m == nullptr || !chat_.canEdit(*m)) return;
    editing_ = id;
    editClosed_ = false;
    compose_->SetFocus();
    compose_->ChangeValue(wxString::FromUTF8(BroadcastChat::typedForm(*m)));
    showPhrases();
    compose_->SetInsertionPointEnd();
    CallAfter([this]() {
        compose_->SelectNone();
        compose_->SetInsertionPointEnd();
    });
    send_->SetLabel(_("Fix"));
    showEditStrip();
}

void BroadcastPage::endEdit()
{
    editing_ = 0;
    editClosed_ = false;
    send_->SetLabel(_("Send"));
    if (editStrip_->IsShown())
    {
        editStrip_->Hide();
        Layout();
    }
}

void BroadcastPage::showEditStrip()
{
    if (editing_ == 0) return;
    const Message* m = chat_.find(editing_);
    wxString line;
    if (m == nullptr || (!chat_.canEdit(*m) && !chat_.editWaits(*m)))
    {
        // Sealed while being fixed: what is typed can still go, as a new line.
        editClosed_ = true;
        send_->SetLabel(_("Send"));
        line = _("That line is sealed now, so it can't be fixed. Enter sends this as a new line; Esc lets it go.");
    }
    else
    {
        std::string info = editInfo_ ? editInfo_(editing_) : std::string();
        line = _("Fixing your line: Enter sends the fix");
        if (!info.empty()) line += " (" + wxString::FromUTF8(info) + ")";
        line += _(". Esc cancels.");
    }
    if (editStrip_->IsShown() && editStrip_->GetLabel() == line) return;
    editStrip_->SetLabel(line);
    editStrip_->SetToolTip(_("A broadcast line can be fixed until its seal goes, or would go: 60 s after your last "
                           "line, 10 minutes at most. Stations that heard it see the fix marked (edited)."));
    editStrip_->Show();
    Layout();
}

void BroadcastPage::send()
{
    std::string typed(typedText(compose_).utf8_str());
    if (editing_ != 0 && !editClosed_ && onEdit_)
    {
        EditResult r = onEdit_(editing_, typed);
        if (r == EditResult::Edited || r == EditResult::Unchanged)
        {
            endEdit();
            compose_->Clear();
            compose_->SetFocus();
            return;
        }
        if (r == EditResult::TooLong)
            editStrip_->SetLabel(_("Too long to fix in place: shorten it, or Esc and send it as a new line."));
        else if (r == EditResult::Busy)
            editStrip_->SetLabel(_("The line is with data2g-host now: wait until it has gone, then Enter again."));
        else
            showEditStrip();
        Layout();
        compose_->SetFocus();
        return;
    }
    if (editing_ != 0) endEdit();
    if (onSend_ && onSend_(typed))
    {
        // Keep the address for the next line, as a reply goes on.
        std::string call, rest;
        if (BroadcastChat::addressee(typed, call, rest))
            address(call);
        else
            compose_->Clear();
    }
    compose_->SetFocus();
}

void BroadcastPage::refresh()
{
    // Old rows stay while the operator reads up there, and go once the
    // list follows the newest again.
    if (onHoldHistory_) onHoldHistory_(!list_->following());
    uint64_t seals = sealsVersion_ ? sealsVersion_() : 0;
    if (shownVersion_ == chat_.version() && shownSeals_ == seals && list_->GetItemCount() == chat_.messages().size())
        return;
    shownVersion_ = chat_.version();
    shownSeals_ = seals;
    list_->showRows(chat_.messages().size());
}

void BroadcastPage::showLine(size_t row)
{
    // Read from up here: the rows above it stay (holdHistory).
    list_->stopFollowing();
    refresh();
    if (row >= list_->GetItemCount()) return;
    list_->SetSelection((int)row);
    // A few lines of what led up to it above it.
    list_->ScrollToRow(row > 3 ? row - 3 : 0);
    list_->RefreshAll();
}

void BroadcastPage::refreshEdit()
{
    showEditStrip();
}

void BroadcastPage::refreshVoices()
{
    list_->refreshChanged();
}

void BroadcastPage::setGearLabel(const wxString& label, const wxString& tooltip, double bitsPerSecond)
{
    gearName_ = label;
    gearSpeed_ = bitsPerSecond;
    drawGearButton();
    gear_->SetToolTip(tooltip);
    arrange(GetSize().x);
    Layout();
}

void BroadcastPage::drawGearButton()
{
    gear_->SetBitmap(gearButtonIcon(wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT), needleOrange(),
                                    ragtime::gearbox::dialPosition(gearSpeed_), GetFont().Smaller(), gearName_,
                                    GEAR_ICON_DIP));
}

void BroadcastPage::setPaused(bool paused, const wxString& why)
{
    wxString line = why.empty() ? wxGetTranslation(PAUSED_LINE) : why;
    if (paused_->IsShown() == paused && paused_->GetLabel() == line) return;
    paused_->SetLabel(line);
    paused_->Show(paused);
    Layout();
}

void BroadcastPage::onCallsign(std::function<void(const std::string& call)> fn,
                               std::function<bool(const std::string& call)> isStation)
{
    list_->onCallsign(std::move(fn), std::move(isStation));
}

void BroadcastPage::address(const std::string& call)
{
    wxString text = "@" + wxString::FromUTF8(call) + " ";
    // GTK selects a line's text when it takes the focus, and typing would
    // replace the address: focus first, then the text, the cursor after it.
    compose_->SetFocus();
    compose_->ChangeValue(text);
    showPhrases();
    compose_->SetInsertionPointEnd();
    CallAfter([this]() {
        compose_->SelectNone();
        compose_->SetInsertionPointEnd();
    });
}

void BroadcastPage::showPhrases()
{
    std::string typed(typedText(compose_).utf8_str());
    highlightPhrases(compose_, typed, ragtime::broadcast::BroadcastChat::phrases(typed),
                     Spelling::get().misspelled(typed, typingAtEnd(compose_)));
}

void BroadcastPage::focusCompose()
{
    compose_->SetFocus();
}

void BroadcastPage::showMenu(int row)
{
    const Message* m = row == wxNOT_FOUND ? nullptr : list_->at((size_t)row);
    if (m == nullptr || m->kind == Message::Kind::Rule) return;
    if (m->file != 0 || m->kind == Message::Kind::File)
    {
        showFileMenu(*m);
        return;
    }
    if (m->kind == Message::Kind::Ping)
    {
        showPingMenu(*m);
        return;
    }
    if (m->kind == Message::Kind::RollCall)
    {
        showRollCallMenu(*m);
        return;
    }
    if (m->kind == Message::Kind::Note) return;
    uint64_t id = m->id;
    std::string from = m->from;
    wxString text = wxString::FromUTF8(m->text);

    wxMenu menu;
    SealMark mark;
    bool marked = sealMark_ && !m->past;
    if (marked) mark = sealMark_(*m);
    std::string seal = statusLine(*m, marked ? &mark : nullptr);
    if (!seal.empty())
    {
        menu.Append(ID_SEAL_LINE, wxString::FromUTF8(seal));
        menu.Enable(ID_SEAL_LINE, false);
        menu.AppendSeparator();
    }
    if (!m->ours && !from.empty()) menu.Append(ID_REPLY, wxString::Format(_("Reply to %s"), wxString::FromUTF8(from)));
    if (chat_.canReact(*m))
    {
        uint8_t current = m->myWaiting != 0 ? m->myWaiting : m->myReaction;
        menu.AppendSubMenu(reactionMenu(ID_REACT, current, chat_.reactionWaiting(id),
                                        [this, id](uint8_t code) {
                                            if (onReact_) onReact_(id, code);
                                        }),
                           _("React"));
    }
    if (chat_.canEdit(*m))
    {
        menu.Append(ID_EDIT, _("Edit..."));
    }
    else if (chat_.editWaits(*m))
    {
        menu.Append(ID_EDIT, _("Edit (once it has gone)"));
        menu.Enable(ID_EDIT, false);
    }
    if (m->ours && m->state == State::Queued) menu.Append(ID_CANCEL, _("Cancel"));
    if (chat_.canResend(*m)) menu.Append(ID_RESEND, _("Re-send"));
    if (menu.GetMenuItemCount() > 0) menu.AppendSeparator();
    menu.Append(ID_COPY, _("Copy text"));
    menu.Bind(wxEVT_MENU, [=](wxCommandEvent& e) {
        if (e.GetId() == ID_REPLY) address(from);
        if (e.GetId() == ID_EDIT) startEdit(id);
        if (e.GetId() == ID_CANCEL && onCancel_) onCancel_(id);
        if (e.GetId() == ID_RESEND && onResend_) onResend_(id);
        if (e.GetId() == ID_COPY && wxTheClipboard->Open())
        {
            wxTheClipboard->SetData(new wxTextDataObject(text));
            wxTheClipboard->Close();
        }
    });
    if (!m->ours && !from.empty() && onLineMenu_) onLineMenu_(menu, from);
    PopupMenu(&menu);
}

void fillFileMenu(wxMenu& menu, const FileCard& card, int firstId, std::function<void(const std::string&)> act)
{
    // Ids in order: the title, the actions, then the submenus' items.
    std::vector<std::string> actionOf;
    auto next = [&](const std::string& action) {
        int id = firstId + (int)actionOf.size();
        actionOf.push_back(action);
        return id;
    };
    if (!card.title.empty())
    {
        int id = next("");
        menu.Append(id, wxString::FromUTF8(card.title));
        menu.Enable(id, false);
    }
    const auto& actions = card.menu.empty() ? card.actions : card.menu;
    for (const auto& action : actions)
    {
        if (actionOf.size() >= (size_t)FILE_MENU_IDS) break;
        int id = next(action.first);
        menu.Append(id, wxString::FromUTF8(action.second));
        if (action.first.empty()) menu.Enable(id, false);
    }
    std::vector<wxMenu*> subs;
    for (const FileCard::Submenu& submenu : card.subs)
    {
        if (submenu.items.empty()) continue;
        wxMenu* sub = new wxMenu;
        for (const auto& item : submenu.items)
        {
            if (actionOf.size() >= (size_t)FILE_MENU_IDS) break;
            int id = next(item.first);
            sub->AppendRadioItem(id, wxString::FromUTF8(item.second));
            if (item.first == submenu.chosen) sub->Check(id, true);
        }
        menu.AppendSubMenu(sub, wxString::FromUTF8(submenu.label));
        subs.push_back(sub);
    }
    auto handler = [actionOf, firstId, act](wxCommandEvent& e) {
        int index = e.GetId() - firstId;
        if (index < 0 || (size_t)index >= actionOf.size() || actionOf[(size_t)index].empty())
        {
            e.Skip();
            return;
        }
        act(actionOf[(size_t)index]);
    };
    int last = firstId + FILE_MENU_IDS - 1;
    menu.Bind(wxEVT_MENU, handler, firstId, last);
    for (wxMenu* sub : subs) sub->Bind(wxEVT_MENU, handler, firstId, last);
}

void BroadcastPage::showPingMenu(const Message& m)
{
    uint64_t id = m.id;
    std::string call = m.ours ? m.to : m.from;
    wxString line = wxString::FromUTF8(pingLine(m));
    std::string why = whyNoPing_ ? whyNoPing_(call) : std::string(tr("not here"));

    wxMenu menu;
    if (m.ours && m.state == State::Queued) menu.Append(ID_CANCEL, _("Cancel"));
    // Never again by itself: the operator's to ask (Jeff's proposal,
    // 2026-10-22).
    wxString again = wxString::Format(m.ours ? _("Ping %s again") : _("Ping back %s"), wxString::FromUTF8(call));
    if (!why.empty()) again += " (" + wxString::FromUTF8(why) + ")";
    menu.Append(ID_RESEND, again);
    menu.Enable(ID_RESEND, why.empty());
    menu.AppendSeparator();
    menu.Append(ID_COPY, _("Copy text"));
    menu.Bind(wxEVT_MENU, [=](wxCommandEvent& e) {
        if (e.GetId() == ID_CANCEL && onCancel_) onCancel_(id);
        if (e.GetId() == ID_RESEND && onPing_) onPing_(call);
        if (e.GetId() == ID_COPY && wxTheClipboard->Open())
        {
            wxTheClipboard->SetData(new wxTextDataObject(line));
            wxTheClipboard->Close();
        }
    });
    PopupMenu(&menu);
}

void BroadcastPage::showRollCallMenu(const Message& m)
{
    uint64_t id = m.id;
    wxString line = wxString::FromUTF8(rollCallLine(m));
    std::string why = whyNoRollCall_ ? whyNoRollCall_() : std::string(tr("not here"));

    wxMenu menu;
    if (m.state == State::Queued) menu.Append(ID_CANCEL, _("Cancel"));
    wxString again = m.ours ? _("Request roll call again") : _("Request roll call");
    if (!why.empty()) again += " (" + wxString::FromUTF8(why) + ")";
    menu.Append(ID_RESEND, again);
    menu.Enable(ID_RESEND, why.empty());
    menu.AppendSeparator();
    menu.Append(ID_COPY, _("Copy text"));
    menu.Bind(wxEVT_MENU, [=](wxCommandEvent& e) {
        if (e.GetId() == ID_CANCEL && onCancel_) onCancel_(id);
        if (e.GetId() == ID_RESEND && onCheckIn_) onCheckIn_();
        if (e.GetId() == ID_COPY && wxTheClipboard->Open())
        {
            wxTheClipboard->SetData(new wxTextDataObject(line));
            wxTheClipboard->Close();
        }
    });
    PopupMenu(&menu);
}

void BroadcastPage::showFileMenu(const Message& m)
{
    uint64_t file = m.file;
    FileCard card;
    if (fileCard_ && file != 0) fileCard_(file, card);
    wxString name = wxString::FromUTF8(m.text);

    wxMenu menu;
    // What its seal says, greyed, first.
    std::string seal = sealMark_ && !m.past ? sealLine(m, sealMark_(m)) : std::string();
    if (!seal.empty())
    {
        menu.Append(ID_SEAL_LINE, wxString::FromUTF8(seal));
        menu.Enable(ID_SEAL_LINE, false);
        menu.AppendSeparator();
    }
    fillFileMenu(menu, card, ID_FILE_ACTION, [this, file](const std::string& action) {
        if (onFileAction_) onFileAction_(file, action);
    });
    // A voice message: its sound as a WAV file, for keeping or playing
    // anywhere (a live file's, or a kept one's from its file).
    std::string voiceKey;
    if (card.voice && file != 0)
        voiceKey = "b" + std::to_string(file);
    else if (m.voice && !m.path.empty())
        voiceKey = "p" + m.path;
    if (!voiceKey.empty() && onVoice_)
    {
        if (menu.GetMenuItemCount() > 0) menu.AppendSeparator();
        menu.Append(ID_SAVE_WAV, _("Save as &WAV..."));
        menu.Bind(wxEVT_MENU, [this, voiceKey](wxCommandEvent&) {
            std::string key = voiceKey;
            CallAfter([this, key]() { onVoice_(key, "voice:wav:0"); });
        }, ID_SAVE_WAV);
    }
    if (menu.GetMenuItemCount() > 0) menu.AppendSeparator();
    menu.Append(ID_COPY, _("Copy file name"));
    menu.Bind(wxEVT_MENU, [=](wxCommandEvent& e) {
        if (e.GetId() == ID_COPY && wxTheClipboard->Open())
        {
            wxTheClipboard->SetData(new wxTextDataObject(name));
            wxTheClipboard->Close();
        }
    }, ID_COPY);
    PopupMenu(&menu);
}
