#ifndef RAGTIME_PHONES_DIALOG_H
#define RAGTIME_PHONES_DIALOG_H

#include <string>
#include <vector>

#include <wx/dialog.h>
#include <wx/timer.h>

class SeatServer;
class wxButton;
class wxListBox;
class wxStaticText;

// Phones... (Settings > Station, or View > Phones...): pairing a phone
// running Raggety with the desktop seat. While it is open the seat takes a
// new phone with the six-digit code it shows (a fresh one after each
// phone pairs); it lists the phones paired, which are seated now, and
// forgets one. seat is null while the seat is off.
class PhonesDialog : public wxDialog
{
public:
    PhonesDialog(wxWindow* parent, SeatServer* seat);
    ~PhonesDialog() override;

private:
    void refresh();

    SeatServer* seat_;
    wxStaticText* where_ = nullptr;
    wxStaticText* code_ = nullptr;
    wxStaticText* seated_ = nullptr;
    wxListBox* phones_ = nullptr;
    wxButton* forget_ = nullptr;
    std::vector<std::string> ids_;   // phones_'s rows
    std::string shown_;              // what refresh last drew, to skip redraws
    wxTimer timer_;
};

#endif
