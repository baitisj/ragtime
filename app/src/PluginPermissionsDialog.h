// A plugin's Permissions window, from Settings > Plugins: everything it
// may do beyond chat, in one place (Jeff, 2026-12-22). Sending: may send
// on the air, unrestricted airtime. On D2G: may seal, may raise Hands. The
// station: may read the station (state.get), may set the reporting
// locator. A tick its plugin.json doesn't ask for is greyed, with why.
// Nothing changes until OK, and unrestricting airtime asks first, as it
// always has. Fits a 1366x768 screen in every language.
#ifndef RAGTIME_APP_PLUGIN_PERMISSIONS_DIALOG_H
#define RAGTIME_APP_PLUGIN_PERMISSIONS_DIALOG_H

#include <string>

#include <wx/dialog.h>

class PluginHost;
class wxCheckBox;
class wxSizer;

class PluginPermissionsDialog : public wxDialog
{
public:
    PluginPermissionsDialog(wxWindow* parent, PluginHost& host, const std::string& id);

    // What a plugin may do, in a few words for the Plugins dialog: the
    // ticks that are on, joined, or that it only listens.
    static wxString summary(PluginHost& host, const std::string& id);

private:
    // A tick with what it allows under it, lined up under its label; greyed
    // with why when not asked is set.
    wxCheckBox* add(wxSizer* sizer, const wxString& label, const wxString& what, bool value, bool enabled,
                    const wxString& why);
    void heading(wxSizer* sizer, const wxString& text);
    bool apply();

    PluginHost& host_;
    std::string id_;
    wxCheckBox* sends_ = nullptr;
    wxCheckBox* unrestricted_ = nullptr;
    wxCheckBox* seals_ = nullptr;
    wxCheckBox* hands_ = nullptr;
    wxCheckBox* deskRead_ = nullptr;
    wxCheckBox* locator_ = nullptr;
};

#endif
