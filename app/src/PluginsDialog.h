// Settings > Plugins: the plugins Ragtime found, each on or off, whether
// it may send on the air, its state and what it wrote last (its stderr),
// with Restart, Install plugin..., Uninstall... and the plugins folder
// (docs/PLUGINS.md, "Installing"). What it shows follows the plugins as
// they start and stop. Fits a 1366x768 screen.
#ifndef RAGTIME_APP_PLUGINS_DIALOG_H
#define RAGTIME_APP_PLUGINS_DIALOG_H

#include <cstddef>
#include <string>

#include <wx/dialog.h>
#include <wx/timer.h>

class PluginHost;
class wxButton;
class wxCheckBox;
class wxListCtrl;
class wxStaticText;
class wxTextCtrl;

class PluginsDialog : public wxDialog
{
public:
    PluginsDialog(wxWindow* parent, PluginHost& host);

    // A zip that unpacks to more than this is refused.
    static constexpr size_t MAX_UNZIPPED = 200u * 1024 * 1024;

private:
    void installPicked();
    void uninstallPicked();
    void select(const std::string& id);
    void refresh();
    void showPicked();
    std::string picked() const;

    PluginHost& host_;
    wxListCtrl* list_ = nullptr;
    wxCheckBox* on_ = nullptr;
    wxCheckBox* sends_ = nullptr;
    wxCheckBox* seals_ = nullptr;
    wxCheckBox* hands_ = nullptr;
    wxCheckBox* unrestricted_ = nullptr;
    wxCheckBox* locator_ = nullptr;
    wxStaticText* reporting_ = nullptr;
    wxButton* restart_ = nullptr;
    wxButton* uninstall_ = nullptr;
    wxStaticText* about_ = nullptr;
    wxTextCtrl* log_ = nullptr;
    wxTimer timer_;
    size_t shownLog_ = ~(size_t)0;
    std::string shownFor_;
};

#endif
