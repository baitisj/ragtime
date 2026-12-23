#include "Language.h"
#include "PluginsDialog.h"

#include <string>

#include <memory>

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/dir.h>
#include <wx/filedlg.h>
#include <wx/filename.h>
#include <wx/msgdlg.h>
#include <wx/richmsgdlg.h>
#include <wx/wfstream.h>
#include <wx/zipstrm.h>
#include <wx/listctrl.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include "FilesPage.h"
#include "PluginHost.h"
#include "PluginPermissionsDialog.h"
#include "Prefs.h"

namespace
{

wxString utf8(const std::string& s)
{
    return wxString::FromUTF8(s);
}

enum Column
{
    COL_NAME,
    COL_VERSION,
    COL_APP,
    COL_STATE,
    COL_PROBLEM,
};

// Unpacks a zip into `into`, which is made. Names that would land outside
// it ("..", absolute) are refused. "" when done, else why not.
std::string unzip(const wxString& zip, const wxString& into)
{
    wxFFileInputStream file(zip);
    if (!file.IsOk()) return tr("can't open the zip");
    wxZipInputStream in(file);
    if (!in.IsOk()) return tr("it isn't a zip");
    if (!wxFileName::Mkdir(into, wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL)) return tr("can't make a folder to unpack it in");
    std::unique_ptr<wxZipEntry> entry;
    size_t total = 0;
    while (entry.reset(in.GetNextEntry()), entry)
    {
        wxString name = entry->GetName(wxPATH_UNIX);
        if (name.StartsWith("/") || name.Contains("\\") || name.Contains(":") || name == ".."
            || name.StartsWith("../") || name.Contains("/../") || name.EndsWith("/.."))
            return subst(tr("it holds a file named {0}, outside the plugin"), {std::string(name.utf8_str())});
        wxFileName target(into + "/" + name, wxPATH_UNIX);
        if (entry->IsDir())
        {
            wxFileName::Mkdir(into + "/" + name, wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);
            continue;
        }
        wxFileName::Mkdir(target.GetPath(), wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);
        wxFFileOutputStream out(target.GetFullPath());
        if (!out.IsOk()) return subst(tr("can't unpack {0}"), {std::string(name.utf8_str())});
        char buffer[16384];
        while (!in.Eof())
        {
            in.Read(buffer, sizeof buffer);
            size_t got = in.LastRead();
            if (got == 0) break;
            total += got;
            if (total > PluginsDialog::MAX_UNZIPPED) return tr("it unpacks to more than 200 MB");
            out.Write(buffer, got);
        }
        if (in.GetLastError() != wxSTREAM_NO_ERROR && in.GetLastError() != wxSTREAM_EOF)
            return subst(tr("the zip is damaged at {0}"), {std::string(name.utf8_str())});
    }
    return std::string();
}

} // namespace

PluginsDialog::PluginsDialog(wxWindow* parent, PluginHost& host)
    : wxDialog(parent, wxID_ANY, _("Plugins"), wxDefaultPosition, wxDefaultSize,
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
      host_(host), timer_(this)
{
    // A plugin installed since Ragtime started shows up now.
    host_.scan();
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    auto* intro = new wxStaticText(
        this, wxID_ANY,
        _("A plugin is a program of its own that Ragtime starts and talks to. It sends and hears through "
        "Ragtime alone, on D2G or in a ragchew, within an airtime budget. Install plugin... takes its "
        "plugin.json, or a zip holding it; then switch it on here."));
    intro->Wrap(FromDIP(700));
    sizer->Add(intro, 0, wxALL, 10);

    list_ = new wxListCtrl(this, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(720, 180)),
                           wxLC_REPORT | wxLC_SINGLE_SEL);
    list_->AppendColumn(_("Plugin"), wxLIST_FORMAT_LEFT, FromDIP(160));
    list_->AppendColumn(_("Version"), wxLIST_FORMAT_LEFT, FromDIP(120));
    list_->AppendColumn(_("App"), wxLIST_FORMAT_RIGHT, FromDIP(50));
    list_->AppendColumn(_("State"), wxLIST_FORMAT_LEFT, FromDIP(130));
    list_->AppendColumn(_("Problem"), wxLIST_FORMAT_LEFT, FromDIP(300));
    sizer->Add(list_, 0, wxEXPAND | wxLEFT | wxRIGHT, 10);

    about_ = new wxStaticText(this, wxID_ANY, "");
    sizer->Add(about_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 10);

    auto* row = new wxBoxSizer(wxHORIZONTAL);
    on_ = new wxCheckBox(this, wxID_ANY, _("On"));
    on_->SetToolTip(_("Ragtime runs it: with Ragtime, or when it is needed, as the plugin says"));
    // Everything it may do beyond chat is in its Permissions window (Jeff,
    // 2026-12-22); the line beside the button says what is on.
    permissions_ = new wxButton(this, wxID_ANY, _("Permissions..."));
    permissions_->SetToolTip(_("What it may do beyond chat: send on the air, seal, raise hands, read the station"));
    summary_ = new wxStaticText(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
    restart_ = new wxButton(this, wxID_ANY, _("Restart"));
    uninstall_ = new wxButton(this, wxID_ANY, _("Uninstall..."));
    uninstall_->SetToolTip(_("Stops it and takes it out of the plugins folder, after asking"));
    row->Add(on_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 16);
    row->Add(permissions_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10);
    row->Add(summary_, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 16);
    row->Add(restart_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 8);
    row->Add(uninstall_, 0, wxALIGN_CENTER_VERTICAL);
    sizer->Add(row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 10);

    reporting_ = new wxStaticText(this, wxID_ANY, "");
    sizer->Add(reporting_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);

    sizer->Add(new wxStaticText(this, wxID_ANY, _("What it wrote last")), 0, wxLEFT | wxRIGHT | wxTOP, 10);
    log_ = new wxTextCtrl(this, wxID_ANY, "", wxDefaultPosition, FromDIP(wxSize(720, 200)),
                          wxTE_MULTILINE | wxTE_READONLY | wxTE_DONTWRAP);
    log_->SetFont(wxFont(wxFontInfo().Family(wxFONTFAMILY_TELETYPE)));
    sizer->Add(log_, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 10);

    auto* buttons = new wxBoxSizer(wxHORIZONTAL);
    auto* install = new wxButton(this, wxID_ANY, _("Install plugin..."));
    install->SetToolTip(_("Pick a plugin's plugin.json, or a zip holding a plugin"));
    auto* folder = new wxButton(this, wxID_ANY, _("Open the plugins folder"));
    folder->SetToolTip(utf8(pluginsDir()));
    buttons->Add(install, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 8);
    buttons->Add(folder, 0, wxALIGN_CENTER_VERTICAL);
    buttons->AddStretchSpacer();
    buttons->Add(new wxButton(this, wxID_CLOSE, _("Close")), 0, wxALIGN_CENTER_VERTICAL);
    sizer->Add(buttons, 0, wxEXPAND | wxALL, 10);
    SetSizerAndFit(sizer);
    SetEscapeId(wxID_CLOSE);

    list_->Bind(wxEVT_LIST_ITEM_SELECTED, [this](wxListEvent&) { showPicked(); });
    list_->Bind(wxEVT_LIST_ITEM_DESELECTED, [this](wxListEvent&) { showPicked(); });
    on_->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent& e) {
        if (!picked().empty()) host_.setOn(picked(), e.IsChecked());
        refresh();
    });
    permissions_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (picked().empty()) return;
        PluginPermissionsDialog dialog(this, host_, picked());
        dialog.ShowModal();
        refresh();
    });
    restart_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (!picked().empty()) host_.restart(picked());
        refresh();
    });
    install->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { installPicked(); });
    uninstall_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { uninstallPicked(); });
    folder->Bind(wxEVT_BUTTON, [](wxCommandEvent&) {
        wxFileName::Mkdir(utf8(pluginsDir()), wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);
        openWithDesktop(pluginsDir());
    });
    Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CLOSE); }, wxID_CLOSE);
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) { refresh(); });

    refresh();
    if (list_->GetItemCount() > 0) list_->SetItemState(0, wxLIST_STATE_SELECTED, wxLIST_STATE_SELECTED);
    showPicked();
    timer_.Start(500);
    CentreOnParent();
}

std::string PluginsDialog::picked() const
{
    long row = list_->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    const auto& plugins = host_.plugins();
    if (row < 0 || (size_t)row >= plugins.size()) return std::string();
    return plugins[(size_t)row]->manifest.id;
}

void PluginsDialog::refresh()
{
    const auto& plugins = host_.plugins();
    while ((size_t)list_->GetItemCount() > plugins.size()) list_->DeleteItem(list_->GetItemCount() - 1);
    while ((size_t)list_->GetItemCount() < plugins.size()) list_->InsertItem(list_->GetItemCount(), "");
    auto set = [this](long row, int col, const wxString& text) {
        if (list_->GetItemText(row, col) != text) list_->SetItem(row, col, text);
    };
    for (size_t i = 0; i < plugins.size(); i++)
    {
        const PluginHost::Plugin& p = *plugins[i];
        std::string name = p.manifest.name.empty() ? p.manifest.id : p.manifest.name;
        if (p.dev) name += " (--plugin)";
        set((long)i, COL_NAME, utf8(name));
        // "3.0-beta (da438c7)": the commit its hello named, else plugin.json's.
        std::string commit = p.link ? p.link->commit() : p.manifest.commit;
        std::string version = ragtime::plugin::describe(std::string(), p.manifest.version, commit);
        if (p.link && p.link->commitDiffers()) version += " *";
        set((long)i, COL_VERSION, utf8(version));
        set((long)i, COL_APP, p.manifest.app != 0 ? wxString::Format("%u", (unsigned)p.manifest.app) : wxString());
        set((long)i, COL_STATE, wxGetTranslation(PluginHost::stateName(p.state)));
        set((long)i, COL_PROBLEM, utf8(p.problem));
    }
    showPicked();
}

void PluginsDialog::showPicked()
{
    std::string id = picked();
    PluginHost::Plugin* p = id.empty() ? nullptr : host_.find(id);
    bool usable = p != nullptr && p->state != PluginHost::State::Broken;
    on_->Enable(usable && !p->dev);
    on_->SetValue(p != nullptr && p->on);
    permissions_->Enable(p != nullptr && p->state != PluginHost::State::Broken);
    const wxString summary = PluginPermissionsDialog::summary(host_, id);
    if (summary_->GetLabel() != summary)
    {
        summary_->SetLabel(summary);
        summary_->SetToolTip(summary);
    }
    wxString reporting;
    if (p != nullptr && host_.reportLocatorBy() == p->manifest.id)
        reporting = utf8(subst(tr("Reports go from {0} until it stops"), {host_.reportLocator()}));
    if (reporting_->GetLabel() != reporting) reporting_->SetLabel(reporting);
    restart_->Enable(usable && p->on);
    uninstall_->Enable(p != nullptr && !p->dev);
    wxString about;
    if (p != nullptr)
    {
        about = utf8(p->folder);
        if (!p->manifest.url.empty()) about += "   " + utf8(p->manifest.url);
        if (!p->manifest.commit.empty()) about += "   " + wxString::Format(_("commit %s"), utf8(p->manifest.commit));
        if (p->link && p->link->commitDiffers()) about += wxString::Format(_(", but it says it is %s"), utf8(p->link->commit()));
    }
    if (about_->GetLabel() != about) about_->SetLabel(about);

    // The log, put again only when it changed.
    size_t lines = p != nullptr ? p->log.size() : 0;
    std::string last = p != nullptr && !p->log.empty() ? p->log.back() : std::string();
    std::string key = id + "\n" + last;
    if (key == shownFor_ && lines == shownLog_) return;
    shownFor_ = key;
    shownLog_ = lines;
    wxString text;
    if (p != nullptr)
    {
        for (const std::string& line : p->log) text += utf8(line) + "\n";
    }
    log_->ChangeValue(text);
    log_->ShowPosition(log_->GetLastPosition());
}

void PluginsDialog::select(const std::string& id)
{
    const auto& plugins = host_.plugins();
    for (size_t i = 0; i < plugins.size(); i++)
    {
        if (plugins[i]->manifest.id != id) continue;
        list_->SetItemState((long)i, wxLIST_STATE_SELECTED | wxLIST_STATE_FOCUSED,
                            wxLIST_STATE_SELECTED | wxLIST_STATE_FOCUSED);
        list_->EnsureVisible((long)i);
    }
    showPicked();
}

void PluginsDialog::installPicked()
{
    wxFileDialog pick(this, _("Install a plugin"), wxEmptyString, wxEmptyString,
                      _("A plugin (plugin.json, *.zip)|plugin.json;*.zip|All files|*"), wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (pick.ShowModal() != wxID_OK) return;
    wxFileName picked(pick.GetPath());
    std::string source;
    wxString unpacked;
    if (picked.GetExt().Lower() == "zip")
    {
        unpacked = wxFileName::CreateTempFileName("ragtime-plugin");
        wxRemoveFile(unpacked);
        std::string why = unzip(picked.GetFullPath(), unpacked);
        if (!why.empty())
        {
            wxDir::Remove(unpacked, wxPATH_RMDIR_RECURSIVE);
            wxMessageBox(wxString::Format(_("Not installed: %s."), utf8(why)), _("Install plugin"), wxOK | wxICON_WARNING, this);
            return;
        }
        source = std::string(unpacked.utf8_str());
    }
    else
    {
        source = std::string(picked.GetPath().utf8_str());
    }
    std::string id;
    std::string why = host_.install(source, id);
    if (!unpacked.empty()) wxDir::Remove(unpacked, wxPATH_RMDIR_RECURSIVE);
    refresh();
    if (!why.empty())
    {
        wxMessageBox(wxString::Format(_("Not installed: %s."), utf8(why)), _("Install plugin"), wxOK | wxICON_WARNING, this);
        return;
    }
    select(id);
    PluginHost::Plugin* p = host_.find(id);
    if (p == nullptr) return;
    wxString what = utf8(ragtime::plugin::describe(p->manifest.name.empty() ? id : p->manifest.name,
                                                   p->manifest.version, p->manifest.commit));
    if (p->state == PluginHost::State::Broken)
        wxMessageBox(wxString::Format(_("Installed %s, but it can't run: %s."), what, utf8(p->problem)), _("Install plugin"),
                     wxOK | wxICON_WARNING, this);
    else if (!p->on)
        wxMessageBox(wxString::Format(_("Installed %s. Tick On to switch it on."), what), _("Install plugin"), wxOK | wxICON_INFORMATION,
                     this);
}

void PluginsDialog::uninstallPicked()
{
    std::string id = picked();
    PluginHost::Plugin* p = id.empty() ? nullptr : host_.find(id);
    if (p == nullptr || p->dev) return;
    std::string name = p->manifest.name.empty() ? id : p->manifest.name;
    wxRichMessageDialog ask(this,
                            wxString::Format(_("Uninstall %s? Ragtime stops it and removes its folder:\n\n%s"),
                                             utf8(name), utf8(p->folder)),
                            _("Uninstall plugin"), wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION);
    ask.SetYesNoLabels(_("Uninstall"), _("Keep it"));
    ask.ShowCheckBox(_("Also delete what it saved (kept otherwise, for installing it again)"));
    if (ask.ShowModal() != wxID_YES) return;
    std::string why = host_.uninstall(id, ask.IsCheckBoxChecked());
    refresh();
    if (!why.empty())
        wxMessageBox(wxString::Format(_("Not all removed: %s."), utf8(why)), _("Uninstall plugin"), wxOK | wxICON_WARNING, this);
}
