#include "Language.h"
#include "PluginTabs.h"
#include "TabBook.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <utility>

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/dataview.h>
#include <wx/dcbuffer.h>
#include <wx/dcmemory.h>
#include <wx/dialog.h>
#include <wx/graphics.h>
#include <wx/image.h>
#include <wx/log.h>
#include <wx/menu.h>
#include <wx/mstream.h>
#include <wx/panel.h>
#include <wx/listbox.h>
#include <wx/radiobut.h>
#include <wx/scrolwin.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/slider.h>
#include <wx/splitter.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/tglbtn.h>
#include <wx/timer.h>
#include <wx/toplevel.h>
#include <wx/utils.h>
#include <wx/wrapsizer.h>

#include "HostConnection.h"
#include "Theme.h"

using namespace ragtime;
using plugin::Control;
using plugin::PaintOp;

namespace
{

wxString utf8(const std::string& s)
{
    return wxString::FromUTF8(s);
}

std::string utf8(const wxString& s)
{
    return std::string(s.utf8_str());
}

wxColour themeColour(plugin::ThemeColour c)
{
    switch (c)
    {
        case plugin::ThemeColour::Window: return wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW);
        case plugin::ThemeColour::Text: return wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT);
        case plugin::ThemeColour::Face: return wxSystemSettings::GetColour(wxSYS_COLOUR_BTNFACE);
        case plugin::ThemeColour::FaceText: return wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT);
        case plugin::ThemeColour::Grey: return wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT);
        case plugin::ThemeColour::Highlight: return wxSystemSettings::GetColour(wxSYS_COLOUR_HIGHLIGHT);
        case plugin::ThemeColour::HighlightText: return wxSystemSettings::GetColour(wxSYS_COLOUR_HIGHLIGHTTEXT);
        case plugin::ThemeColour::None: break;
    }
    return *wxBLACK;
}

// A theme colour is the theme's as it is drawn.
wxColour colourOf(const plugin::Colour& c)
{
    if (c.none) return wxTransparentColour;
    if (c.theme != plugin::ThemeColour::None) return themeColour(c.theme);
    return wxColour(c.r, c.g, c.b, c.a);
}

uint64_t now()
{
    return HostConnection::nowMs();
}

//-------------------------------------------------------------------------
// A row (or column) of controls, rebuilt only when their shape changes
//-------------------------------------------------------------------------

class ControlRow
{
public:
    using Used = std::function<void(const std::string& id, const json::Value& value, const std::string& what)>;

    ControlRow(wxWindow* parent, wxBoxSizer* sizer, bool vertical, Used used)
        : parent_(parent), sizer_(sizer), vertical_(vertical), used_(std::move(used))
    {
    }

    void set(const std::vector<Control>& controls)
    {
        bool same = controls.size() == shown_.size();
        for (size_t i = 0; same && i < controls.size(); i++) same = controls[i].sameShape(shown_[i]);
        if (!same)
        {
            build(controls);
            return;
        }
        for (size_t i = 0; i < controls.size(); i++)
        {
            if (!(controls[i] == shown_[i])) refresh(i, controls[i]);
        }
        shown_ = controls;
    }

    bool empty() const { return shown_.empty(); }

private:
    void build(const std::vector<Control>& controls)
    {
        sizer_->Clear(true);
        timers_.clear();
        labels_.assign(controls.size(), nullptr);
        shownRows_.assign(controls.size(), {});
        shownTables_.assign(controls.size(), {});
        widgets_.assign(controls.size(), nullptr);
        toggles_.assign(controls.size(), {});
        shown_ = controls;
        int gap = parent_->FromDIP(4);
        for (size_t i = 0; i < controls.size(); i++)
        {
            const Control& c = controls[i];
            int flags = vertical_ ? (wxEXPAND | wxBOTTOM) : (wxALIGN_CENTER_VERTICAL | wxRIGHT);
            switch (c.kind)
            {
            case Control::Kind::Space: sizer_->AddSpacer(parent_->FromDIP(10)); continue;
            case Control::Kind::Stretch: sizer_->AddStretchSpacer(); continue;
            case Control::Kind::Label:
            {
                auto* t = new wxStaticText(parent_, wxID_ANY, utf8(c.label));
                widgets_[i] = t;
                sizer_->Add(t, 0, flags, gap);
                break;
            }
            case Control::Kind::Button:
            {
                auto* b = new wxButton(parent_, wxID_ANY, utf8(c.label), wxDefaultPosition, wxDefaultSize,
                                       wxBU_EXACTFIT);
                std::string id = c.id;
                b->Bind(wxEVT_BUTTON, [this, id](wxCommandEvent&) { used_(id, json::Value::null(), std::string()); });
                widgets_[i] = b;
                sizer_->Add(b, 0, flags, gap);
                break;
            }
            case Control::Kind::Menu:
            {
                auto* b = new wxButton(parent_, wxID_ANY, utf8(c.label) + wxString::FromUTF8(" \xe2\x96\xbe"),
                                       wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
                b->Bind(wxEVT_BUTTON, [this, i, b](wxCommandEvent&) { openMenu(i, b); });
                widgets_[i] = b;
                sizer_->Add(b, 0, flags, gap);
                break;
            }
            case Control::Kind::Check:
            {
                auto* cb = new wxCheckBox(parent_, wxID_ANY, utf8(c.label));
                std::string id = c.id;
                cb->Bind(wxEVT_CHECKBOX,
                         [this, id](wxCommandEvent& e) { used_(id, json::Value::of(e.IsChecked()), std::string()); });
                widgets_[i] = cb;
                sizer_->Add(cb, 0, flags, gap);
                break;
            }
            case Control::Kind::Entry:
            {
                auto* t = new wxTextCtrl(parent_, wxID_ANY, utf8(c.value), wxDefaultPosition, wxDefaultSize,
                                         wxTE_PROCESS_ENTER);
                t->SetHint(utf8(c.placeholder));
                t->SetMaxLength((unsigned long)c.max);
                std::string id = c.id;
                t->Bind(wxEVT_TEXT_ENTER, [this, id, t](wxCommandEvent&) {
                    std::string text = utf8(t->GetValue());
                    t->ChangeValue(wxString());
                    used_(id, json::Value::of(text), "done");
                });
                if (c.live)
                    t->Bind(wxEVT_TEXT, [this, id, t](wxCommandEvent&) {
                        used_(id, json::Value::of(utf8(t->GetValue())), "change");
                    });
                widgets_[i] = t;
                sizer_->Add(t, 1, vertical_ ? (wxEXPAND | wxBOTTOM) : (wxALIGN_CENTER_VERTICAL | wxRIGHT), gap);
                break;
            }
            case Control::Kind::Slider:
            {
                auto* box = new wxBoxSizer(wxHORIZONTAL);
                int steps = (int)std::lround((c.hi - c.lo) / c.step);
                auto* sl = new wxSlider(parent_, wxID_ANY, (int)std::lround((c.number - c.lo) / c.step), 0, steps,
                                        wxDefaultPosition, wxSize(parent_->FromDIP(140), -1));
                auto* shown = new wxStaticText(parent_, wxID_ANY, number(c.number));
                if (!c.label.empty()) box->Add(new wxStaticText(parent_, wxID_ANY, utf8(c.label)), 0,
                                               wxALIGN_CENTER_VERTICAL | wxRIGHT, gap);
                box->Add(sl, 1, wxALIGN_CENTER_VERTICAL);
                box->Add(shown, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, gap);
                auto* settle = new wxTimer();
                timers_.emplace_back(settle);
                std::string id = c.id;
                bool live = c.live;
                double lo = c.lo, step = c.step;
                sl->Bind(wxEVT_SLIDER, [this, id, live, lo, step, sl, shown, settle](wxCommandEvent&) {
                    double v = lo + step * sl->GetValue();
                    shown->SetLabel(number(v));
                    if (live) used_(id, json::Value::of(v), "change");
                    settle->StartOnce(250);
                });
                settle->Bind(wxEVT_TIMER, [this, id, lo, step, sl](wxTimerEvent&) {
                    used_(id, json::Value::of(lo + step * sl->GetValue()), "done");
                });
                widgets_[i] = sl;
                labels_[i] = shown;
                sizer_->Add(box, vertical_ ? 0 : 1, flags, gap);
                break;
            }
            case Control::Kind::List:
            {
                auto* lb = new wxListBox(parent_, wxID_ANY, wxDefaultPosition,
                                         wxSize(-1, parent_->FromDIP(vertical_ ? 160 : 90)));
                std::string id = c.id;
                lb->Bind(wxEVT_LISTBOX, [this, i, lb](wxCommandEvent&) { listUsed(i, lb, "pick"); });
                lb->Bind(wxEVT_LISTBOX_DCLICK, [this, i, lb](wxCommandEvent&) { listUsed(i, lb, "open"); });
                widgets_[i] = lb;
                sizer_->Add(lb, 1, vertical_ ? (wxEXPAND | wxBOTTOM) : (wxEXPAND | wxRIGHT), gap);
                break;
            }
            case Control::Kind::Table:
            {
                // The toolkit's own table (GTK's tree view, the Mac's), as the
                // Files tab's are: its rows and headings follow the light and
                // dark switch as the system draws them.
                auto* dv = new wxDataViewListCtrl(parent_, wxID_ANY, wxDefaultPosition,
                                                  wxSize(-1, parent_->FromDIP(vertical_ ? 160 : 90)),
                                                  wxDV_SINGLE | wxDV_ROW_LINES | wxDV_HORIZ_RULES);
                for (const plugin::Column& k : c.columns)
                    dv->AppendTextColumn(utf8(k.label), wxDATAVIEW_CELL_INERT, wxCOL_WIDTH_AUTOSIZE,
                                         k.right ? wxALIGN_RIGHT : wxALIGN_LEFT, wxDATAVIEW_COL_RESIZABLE);
                dv->Bind(wxEVT_DATAVIEW_SELECTION_CHANGED,
                         [this, i, dv](wxDataViewEvent&) { tableUsed(i, dv->GetSelectedRow(), "pick"); });
                dv->Bind(wxEVT_DATAVIEW_ITEM_ACTIVATED, [this, i, dv](wxDataViewEvent& e) {
                    tableUsed(i, e.GetItem().IsOk() ? dv->ItemToRow(e.GetItem()) : -1, "open");
                });
                // A right click picks the row first, then asks for its menu.
                dv->Bind(wxEVT_DATAVIEW_ITEM_CONTEXT_MENU, [this, i, dv](wxDataViewEvent& e) {
                    if (!e.GetItem().IsOk()) return;
                    int at = dv->ItemToRow(e.GetItem());
                    if (at < 0) return;
                    if (!dv->IsRowSelected(at))
                    {
                        filling_ = true;
                        dv->SelectRow(at);
                        filling_ = false;
                    }
                    tableUsed(i, at, "menu");
                });
                dv->Bind(wxEVT_KEY_DOWN, [this, i, dv](wxKeyEvent& e) {
                    int key = e.GetKeyCode();
                    if (key != WXK_DELETE && key != WXK_NUMPAD_DELETE)
                    {
                        e.Skip();
                        return;
                    }
                    int at = dv->GetSelectedRow();
                    if (at >= 0) tableUsed(i, at, "delete");
                });
                widgets_[i] = dv;
                sizer_->Add(dv, 1, vertical_ ? (wxEXPAND | wxBOTTOM) : (wxEXPAND | wxRIGHT), gap);
                break;
            }
            case Control::Kind::Choice:
            {
                auto* box = new wxBoxSizer(vertical_ ? wxVERTICAL : wxHORIZONTAL);
                for (size_t k = 0; k < c.options.size(); k++)
                {
                    const plugin::Option& o = c.options[k];
                    wxToggleButton* t = nullptr;
                    if (!o.colour.none)
                    {
                        int side = parent_->FromDIP(14);
                        wxBitmap swatch(side, side);
                        {
                            wxMemoryDC dc(swatch);
                            dc.SetBackground(wxBrush(colourOf(o.colour)));
                            dc.Clear();
                            dc.SetPen(wxPen(wxColour(128, 128, 128)));
                            dc.SetBrush(*wxTRANSPARENT_BRUSH);
                            dc.DrawRectangle(0, 0, side, side);
                        }
                        t = new wxToggleButton(parent_, wxID_ANY, utf8(o.label), wxDefaultPosition, wxDefaultSize,
                                               wxBU_EXACTFIT);
                        t->SetBitmap(swatch);
                    }
                    else
                    {
                        t = new wxToggleButton(parent_, wxID_ANY, utf8(o.label.empty() ? o.value : o.label),
                                               wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
                    }
                    if (!o.tip.empty()) t->SetToolTip(utf8(o.tip));
                    t->SetValue(o.value == c.value);
                    t->Bind(wxEVT_TOGGLEBUTTON, [this, i, k](wxCommandEvent&) { picked(i, k); });
                    toggles_[i].push_back(t);
                    box->Add(t, 0, vertical_ ? (int)wxEXPAND : (int)wxRIGHT, vertical_ ? 0 : parent_->FromDIP(1));
                }
                sizer_->Add(box, 0, flags, gap);
                break;
            }
            }
        }
        for (size_t i = 0; i < controls.size(); i++) refresh(i, controls[i]);
        parent_->Layout();
    }

    void refresh(size_t i, const Control& c)
    {
        wxWindow* w = widgets_[i];
        if (w != nullptr)
        {
            if (!c.tip.empty() || w->GetToolTip() != nullptr) w->SetToolTip(utf8(c.tip));
            w->Enable(c.enabled);
        }
        switch (c.kind)
        {
        case Control::Kind::Label:
            if (auto* t = dynamic_cast<wxStaticText*>(w); t && t->GetLabel() != utf8(c.label)) t->SetLabel(utf8(c.label));
            break;
        case Control::Kind::Button:
            if (w && w->GetLabel() != utf8(c.label)) w->SetLabel(utf8(c.label));
            break;
        case Control::Kind::Menu:
        {
            wxString label = utf8(c.label) + wxString::FromUTF8(" \xe2\x96\xbe");
            if (w && w->GetLabel() != label) w->SetLabel(label);
            break;
        }
        case Control::Kind::Check:
            if (auto* cb = dynamic_cast<wxCheckBox*>(w))
            {
                if (cb->GetValue() != c.checked) cb->SetValue(c.checked);
                if (cb->GetLabel() != utf8(c.label)) cb->SetLabel(utf8(c.label));
            }
            break;
        case Control::Kind::Entry:
        {
            auto* t = dynamic_cast<wxTextCtrl*>(w);
            // What the operator is typing wins over the plugin's words.
            if (t && !t->HasFocus() && t->GetValue() != utf8(c.value)) t->ChangeValue(utf8(c.value));
            if (t) t->SetHint(utf8(c.placeholder));
            break;
        }
        case Control::Kind::Slider:
            if (auto* sl = dynamic_cast<wxSlider*>(w))
            {
                int at = (int)std::lround((c.number - c.lo) / c.step);
                if (sl->GetValue() != at && !sl->HasCapture()) sl->SetValue(at);
                if (labels_[i]) labels_[i]->SetLabel(number(c.lo + c.step * sl->GetValue()));
            }
            break;
        case Control::Kind::List:
            if (auto* lb = dynamic_cast<wxListBox*>(w))
            {
                std::vector<std::pair<std::string, std::string>> rows;
                for (const plugin::PopupItem& r : c.items) rows.push_back({r.id, r.label});
                if (rows != shownRows_[i])
                {
                    bool atEnd = lb->GetCount() == 0 || lb->IsSelected((int)lb->GetCount() - 1) || c.follow;
                    wxArrayString labels;
                    for (const auto& r : rows) labels.Add(utf8(r.second));
                    lb->Set(labels);
                    shownRows_[i] = rows;
                    if (atEnd && !rows.empty()) lb->EnsureVisible((int)rows.size() - 1);
                }
                for (size_t k = 0; k < c.items.size(); k++)
                {
                    bool picked = !c.value.empty() && c.items[k].id == c.value;
                    if (picked != lb->IsSelected((int)k))
                    {
                        if (picked) lb->SetSelection((int)k);
                        else lb->Deselect((int)k);
                    }
                }
            }
            break;
        case Control::Kind::Table:
            if (auto* dv = dynamic_cast<wxDataViewListCtrl*>(w)) fillTable(i, dv, c);
            break;
        case Control::Kind::Choice:
            for (size_t k = 0; k < toggles_[i].size() && k < c.options.size(); k++)
            {
                wxToggleButton* t = toggles_[i][k];
                t->SetValue(c.options[k].value == c.value);
                t->Enable(c.enabled);
                wxString label = utf8(c.options[k].label.empty() && c.options[k].colour.none ? c.options[k].value
                                                                                            : c.options[k].label);
                if (t->GetLabel() != label) t->SetLabel(label);
            }
            break;
        default: break;
        }
    }

    void picked(size_t i, size_t k)
    {
        if (i >= shown_.size() || k >= shown_[i].options.size()) return;
        shown_[i].value = shown_[i].options[k].value;
        for (size_t j = 0; j < toggles_[i].size(); j++) toggles_[i][j]->SetValue(j == k);
        used_(shown_[i].id, json::Value::of(shown_[i].value), std::string());
    }

    void listUsed(size_t i, wxListBox* lb, const char* what)
    {
        int at = lb->GetSelection();
        if (i >= shown_.size() || at == wxNOT_FOUND || (size_t)at >= shown_[i].items.size()) return;
        shown_[i].value = shown_[i].items[(size_t)at].id;
        used_(shown_[i].id, json::Value::of(shown_[i].value), what);
    }

    // A table's rows, changed in place so its scroll stays, and the
    // plugin's pick. Picking a row here sends nothing back.
    void fillTable(size_t i, wxDataViewListCtrl* dv, const Control& c)
    {
        filling_ = true;
        if (c.rows != shownTables_[i])
        {
            dv->Freeze();
            unsigned columns = dv->GetColumnCount();
            int have = dv->GetItemCount();
            while (have > (int)c.rows.size()) dv->DeleteItem((unsigned)--have);
            for (size_t k = 0; k < c.rows.size(); k++)
            {
                const plugin::TableRow& r = c.rows[k];
                auto cell = [&r](unsigned col) {
                    return col < r.cells.size() ? utf8(r.cells[col]) : wxString();
                };
                if ((int)k >= have)
                {
                    wxVector<wxVariant> values;
                    for (unsigned col = 0; col < columns; col++) values.push_back(wxVariant(cell(col)));
                    dv->AppendItem(values);
                    continue;
                }
                for (unsigned col = 0; col < columns; col++)
                {
                    if (dv->GetTextValue((unsigned)k, col) != cell(col))
                        dv->SetTextValue(cell(col), (unsigned)k, col);
                }
            }
            dv->Thaw();
            shownTables_[i] = c.rows;
        }
        for (size_t k = 0; k < c.rows.size(); k++)
        {
            bool picked = !c.value.empty() && c.rows[k].id == c.value;
            bool is = dv->IsRowSelected((int)k);
            if (picked && !is)
            {
                dv->SelectRow((unsigned)k);
                dv->EnsureVisible(dv->RowToItem((int)k));
            }
            else if (!picked && is)
                dv->UnselectRow((unsigned)k);
        }
        filling_ = false;
    }

    void tableUsed(size_t i, long at, const char* what)
    {
        if (filling_ || i >= shown_.size() || at < 0 || (size_t)at >= shown_[i].rows.size()) return;
        shown_[i].value = shown_[i].rows[(size_t)at].id;
        used_(shown_[i].id, json::Value::of(shown_[i].value), what);
    }

    static wxString number(double v)
    {
        return std::fabs(v - std::round(v)) < 1e-9 ? wxString::Format("%.0f", v) : wxString::Format("%.2f", v);
    }

    void openMenu(size_t i, wxButton* b)
    {
        if (i >= shown_.size()) return;
        const Control& c = shown_[i];
        wxMenu menu;
        std::vector<std::string> ids;
        for (const plugin::PopupItem& item : c.items)
        {
            if (item.separator)
            {
                menu.AppendSeparator();
                continue;
            }
            int wid = wxID_HIGHEST + 1 + (int)ids.size();
            ids.push_back(item.id);
            wxMenuItem* mi = item.checked ? menu.AppendCheckItem(wid, utf8(item.label)) : menu.Append(wid, utf8(item.label));
            if (item.checked) mi->Check(*item.checked);
            mi->Enable(item.enabled);
        }
        std::string id = c.id;
        int got = b->GetPopupMenuSelectionFromUser(menu, wxDefaultPosition);
        int at = got - wxID_HIGHEST - 1;
        if (got != wxID_NONE && at >= 0 && (size_t)at < ids.size())
            used_(id, json::Value::of(ids[(size_t)at]), std::string());
    }

    wxWindow* parent_;
    wxBoxSizer* sizer_;
    bool vertical_;
    Used used_;
    std::vector<Control> shown_;
    std::vector<wxWindow*> widgets_;
    std::vector<std::vector<wxToggleButton*>> toggles_;
    std::vector<wxStaticText*> labels_;                                 // a slider's number
    std::vector<std::vector<std::pair<std::string, std::string>>> shownRows_;   // a list's rows
    std::vector<std::vector<plugin::TableRow>> shownTables_;            // a table's rows
    bool filling_ = false;                                              // a table being filled: no events out
    std::vector<std::unique_ptr<wxTimer>> timers_;                      // a slider's settle
};

//-------------------------------------------------------------------------
// Replaying a paint callback's drawing
//-------------------------------------------------------------------------

struct DrawState
{
    PaintOp pen;
    bool penSet = false;
    PaintOp brush;
    bool brushSet = false;
    double fontSize = 14;
    bool bold = false, italic = false;
    std::string family;
    wxColour text = *wxBLACK;
};

wxString faceFor(const std::string& family)
{
    wxFontFamily f = family == "mono" ? wxFONTFAMILY_TELETYPE
                     : family == "serif" ? wxFONTFAMILY_ROMAN
                                         : wxFONTFAMILY_SWISS;
    static std::map<int, wxString> faces;
    auto it = faces.find((int)f);
    if (it != faces.end()) return it->second;
    wxString face = wxFont(wxFontInfo(10).Family(f)).GetFaceName();
    faces[(int)f] = face;
    return face;
}

void applyPen(wxGraphicsContext& gc, const DrawState& s)
{
    if (!s.penSet || s.pen.colour.none)
    {
        gc.SetPen(*wxTRANSPARENT_PEN);
        return;
    }
    const PaintOp& p = s.pen;
    double w = std::max(0.0, p.width);
    wxGraphicsPenInfo info(colourOf(p.colour), w);
    info.Cap(p.cap == PaintOp::Cap::Butt ? wxCAP_BUTT : p.cap == PaintOp::Cap::Square ? wxCAP_PROJECTING : wxCAP_ROUND);
    info.Join(p.join == PaintOp::Join::Miter ? wxJOIN_MITER : p.join == PaintOp::Join::Bevel ? wxJOIN_BEVEL : wxJOIN_ROUND);
    static wxDash dashes[2];
    if (p.dashOn > 0 && p.dashOff > 0)
    {
        // wx counts dashes in pen widths.
        double unit = std::max(1.0, w);
        dashes[0] = (wxDash)std::clamp(std::lround(p.dashOn / unit), 1L, 100L);
        dashes[1] = (wxDash)std::clamp(std::lround(p.dashOff / unit), 1L, 100L);
        info.Style(wxPENSTYLE_USER_DASH).Dashes(2, dashes);
    }
    gc.SetPen(gc.CreatePen(info));
}

void applyBrush(wxGraphicsContext& gc, const DrawState& s)
{
    if (!s.brushSet || (s.brush.colour.none && !s.brush.gradient))
    {
        gc.SetBrush(*wxTRANSPARENT_BRUSH);
        return;
    }
    if (s.brush.gradient)
    {
        const plugin::Gradient& g = *s.brush.gradient;
        wxGraphicsGradientStops stops(colourOf(g.stops.front().second), colourOf(g.stops.back().second));
        for (size_t i = 1; i + 1 < g.stops.size(); i++)
            stops.Add(colourOf(g.stops[i].second), (float)g.stops[i].first);
        if (g.radial)
            gc.SetBrush(gc.CreateRadialGradientBrush(g.x0, g.y0, g.x0, g.y0, g.x1, stops));
        else
            gc.SetBrush(gc.CreateLinearGradientBrush(g.x0, g.y0, g.x1, g.y1, stops));
        return;
    }
    gc.SetBrush(gc.CreateBrush(wxBrush(colourOf(s.brush.colour))));
}

void applyFont(wxGraphicsContext& gc, const DrawState& s)
{
    int flags = wxFONTFLAG_ANTIALIASED | (s.bold ? wxFONTFLAG_BOLD : 0) | (s.italic ? wxFONTFLAG_ITALIC : 0);
    gc.SetFont(gc.CreateFont(s.fontSize, faceFor(s.family), flags, s.text));
}

void replay(wxGraphicsContext& gc, const std::vector<PaintOp>& ops, const std::function<const wxBitmap*(const std::string&)>& bitmap)
{
    std::vector<DrawState> stack;
    DrawState s;
    applyPen(gc, s);
    applyBrush(gc, s);
    gc.PushState();
    size_t pushed = 0;
    auto pts = [](const std::vector<double>& n) {
        std::vector<wxPoint2DDouble> p;
        p.reserve(n.size() / 2);
        for (size_t i = 0; i + 1 < n.size(); i += 2) p.emplace_back(n[i], n[i + 1]);
        return p;
    };
    for (const PaintOp& op : ops)
    {
        switch (op.kind)
        {
        case PaintOp::Kind::Pen:
            s.pen = op;
            s.penSet = true;
            applyPen(gc, s);
            break;
        case PaintOp::Kind::Brush:
            s.brush = op;
            s.brushSet = true;
            applyBrush(gc, s);
            break;
        case PaintOp::Kind::Font:
            s.fontSize = op.nums[0];
            s.bold = op.bold;
            s.italic = op.italic;
            s.family = op.text;
            break;
        case PaintOp::Kind::TextColour: s.text = colourOf(op.colour); break;
        case PaintOp::Kind::Lines:
        {
            std::vector<wxPoint2DDouble> p = pts(op.nums);
            if (p.size() == 1)
            {
                // One point: a dot as wide as the pen.
                if (!s.penSet || s.pen.colour.none) break;
                double r = std::max(0.5, s.pen.width / 2);
                gc.SetPen(*wxTRANSPARENT_PEN);
                gc.SetBrush(gc.CreateBrush(wxBrush(colourOf(s.pen.colour))));
                gc.DrawEllipse(p[0].m_x - r, p[0].m_y - r, 2 * r, 2 * r);
                applyPen(gc, s);
                applyBrush(gc, s);
            }
            else
            {
                gc.StrokeLines(p.size(), p.data());
            }
            break;
        }
        case PaintOp::Kind::Polygon:
        {
            wxGraphicsPath path = gc.CreatePath();
            std::vector<wxPoint2DDouble> p = pts(op.nums);
            path.MoveToPoint(p[0]);
            for (size_t i = 1; i < p.size(); i++) path.AddLineToPoint(p[i]);
            path.CloseSubpath();
            gc.DrawPath(path);
            break;
        }
        case PaintOp::Kind::Rect:
            if (op.nums.size() > 4 && op.nums[4] > 0)
                gc.DrawRoundedRectangle(op.nums[0], op.nums[1], op.nums[2], op.nums[3], op.nums[4]);
            else
                gc.DrawRectangle(op.nums[0], op.nums[1], op.nums[2], op.nums[3]);
            break;
        case PaintOp::Kind::Ellipse: gc.DrawEllipse(op.nums[0], op.nums[1], op.nums[2], op.nums[3]); break;
        case PaintOp::Kind::Text:
        {
            applyFont(gc, s);
            wxString text = utf8(op.text);
            double w = 0, h = 0, descent = 0, leading = 0;
            gc.GetTextExtent(text, &w, &h, &descent, &leading);
            double x = op.nums[0], y = op.nums[1];
            const std::string& a = op.anchor;
            if (a == "n" || a == "c" || a == "s") x -= w / 2;
            else if (a == "ne" || a == "e" || a == "se") x -= w;
            if (a == "w" || a == "c" || a == "e") y -= h / 2;
            else if (a == "sw" || a == "s" || a == "se") y -= h;
            gc.DrawText(text, x, y);
            break;
        }
        case PaintOp::Kind::Image:
            if (const wxBitmap* b = bitmap(op.text))
                gc.DrawBitmap(*b, op.nums[0], op.nums[1], op.nums[2], op.nums[3]);
            break;
        case PaintOp::Kind::Push:
            stack.push_back(s);
            gc.PushState();
            pushed++;
            break;
        case PaintOp::Kind::Pop:
            if (pushed == 0) break;
            gc.PopState();
            pushed--;
            s = stack.back();
            stack.pop_back();
            applyPen(gc, s);
            applyBrush(gc, s);
            break;
        case PaintOp::Kind::Translate: gc.Translate(op.nums[0], op.nums[1]); break;
        case PaintOp::Kind::Scale: gc.Scale(op.nums[0], op.nums[1]); break;
        case PaintOp::Kind::Rotate: gc.Rotate(op.nums[0]); break;
        case PaintOp::Kind::Clip: gc.Clip(op.nums[0], op.nums[1], op.nums[2], op.nums[3]); break;
        }
    }
    while (pushed-- > 0) gc.PopState();
    gc.PopState();
}

std::string keyName(int code)
{
    switch (code)
    {
    case WXK_LEFT: return "Left";
    case WXK_RIGHT: return "Right";
    case WXK_UP: return "Up";
    case WXK_DOWN: return "Down";
    case WXK_RETURN:
    case WXK_NUMPAD_ENTER: return "Enter";
    case WXK_ESCAPE: return "Escape";
    case WXK_BACK: return "Backspace";
    case WXK_DELETE: return "Delete";
    case WXK_TAB: return "Tab";
    case WXK_HOME: return "Home";
    case WXK_END: return "End";
    case WXK_PAGEUP: return "PageUp";
    case WXK_PAGEDOWN: return "PageDown";
    case WXK_INSERT: return "Insert";
    case WXK_SPACE: return "Space";
    default: break;
    }
    if (code >= WXK_F1 && code <= WXK_F12) return "F" + std::to_string(code - WXK_F1 + 1);
    return std::string();
}

} // namespace

//-------------------------------------------------------------------------
// The canvas
//-------------------------------------------------------------------------

class PluginCanvas : public wxWindow
{
public:
    PluginCanvas(wxWindow* parent, PluginTabs& tabs, std::string plugin, std::string tab)
        : wxWindow(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxWANTS_CHARS | wxFULL_REPAINT_ON_RESIZE),
          tabs_(tabs), plugin_(std::move(plugin)), tab_(std::move(tab)), moveTimer_(this)
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetMinSize(FromDIP(wxSize(200, 150)));
        Bind(wxEVT_PAINT, [this](wxPaintEvent&) { onPaint(); });
        Bind(wxEVT_SIZE, [this](wxSizeEvent& e) {
            e.Skip();
            askAll();
        });
        auto mouse = [this](wxMouseEvent& e) { onMouse(e); };
        for (auto type : {wxEVT_LEFT_DOWN, wxEVT_LEFT_UP, wxEVT_LEFT_DCLICK, wxEVT_RIGHT_DOWN, wxEVT_RIGHT_UP,
                          wxEVT_MIDDLE_DOWN, wxEVT_MIDDLE_UP, wxEVT_MOTION, wxEVT_MOUSEWHEEL, wxEVT_LEAVE_WINDOW})
            Bind(type, mouse);
        Bind(wxEVT_MOUSE_CAPTURE_LOST, [this](wxMouseCaptureLostEvent&) { buttons_ = 0; });
        Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& e) { onKey(e, true); });
        Bind(wxEVT_KEY_UP, [this](wxKeyEvent& e) { onKey(e, false); });
        Bind(wxEVT_CHAR, [this](wxKeyEvent& e) { onChar(e); });
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) { flushMove(); });
    }

    void setSpec(const plugin::CanvasSpec& spec)
    {
        bool layersChanged = spec.layers != spec_.layers;
        spec_ = spec;
        if (layersChanged)
        {
            for (auto it = layers_.begin(); it != layers_.end();)
            {
                bool kept = std::find(spec_.layers.begin(), spec_.layers.end(), it->first) != spec_.layers.end();
                it = kept ? std::next(it) : layers_.erase(it);
            }
            askAll();
        }
        Refresh();
    }

    void ask(const std::vector<std::string>& layers)
    {
        plugin::Link* link = tabs_.link(plugin_);
        if (link == nullptr) return;
        wxSize size = GetClientSize();
        if (size.x <= 0 || size.y <= 0) return;
        const std::vector<std::string>& which = layers.empty() ? spec_.layers : layers;
        for (const std::string& layer : which)
            link->paint(tab_, layer, size.x, size.y, GetContentScaleFactor(), now());
    }

    void askAll() { ask({}); }

    void painted(const std::string& layer, std::vector<PaintOp> ops)
    {
        layers_[layer] = std::move(ops);
        Refresh(false);
    }

private:
    void onPaint()
    {
        wxAutoBufferedPaintDC dc(this);
        dc.SetBackground(wxBrush(colourOf(spec_.background)));
        dc.Clear();
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
        auto bitmap = [this](const std::string& id) { return tabs_.bitmap(plugin_, id); };
        for (const std::string& layer : spec_.layers)
        {
            auto it = layers_.find(layer);
            if (it != layers_.end()) replay(*gc, it->second, bitmap);
        }
    }

    plugin::PointerEvent event(const wxMouseEvent& e, const char* what, int button)
    {
        plugin::PointerEvent p;
        p.what = what;
        p.button = button;
        p.x = e.GetX();
        p.y = e.GetY();
        p.shift = e.ShiftDown();
        p.ctrl = e.ControlDown();
        p.alt = e.AltDown();
        return p;
    }

    void send(const plugin::PointerEvent& p)
    {
        if (plugin::Link* link = tabs_.link(plugin_)) link->pointer(tab_, p, now());
    }

    void onMouse(wxMouseEvent& e)
    {
        wxEventType t = e.GetEventType();
        if (t == wxEVT_MOTION)
        {
            if (buttons_ == 0 && !spec_.hover) return;
            // Moves are sent at most about 60 a second: the latest one.
            pendingMove_ = event(e, "move", buttons_ & 1 ? 1 : buttons_ & 4 ? 3 : buttons_ & 2 ? 2 : 0);
            if (!moveTimer_.IsRunning()) moveTimer_.StartOnce(16);
            return;
        }
        flushMove();
        if (t == wxEVT_MOUSEWHEEL)
        {
            plugin::PointerEvent p = event(e, "wheel", 0);
            p.wheel = (double)e.GetWheelRotation() / std::max(1, e.GetWheelDelta());
            send(p);
            return;
        }
        if (t == wxEVT_LEAVE_WINDOW)
        {
            if (spec_.hover && buttons_ == 0) send(event(e, "leave", 0));
            return;
        }
        int button = (t == wxEVT_LEFT_DOWN || t == wxEVT_LEFT_UP || t == wxEVT_LEFT_DCLICK) ? 1
                     : (t == wxEVT_MIDDLE_DOWN || t == wxEVT_MIDDLE_UP)                    ? 2
                                                                                           : 3;
        int bit = button == 1 ? 1 : button == 2 ? 2 : 4;
        if (t == wxEVT_LEFT_DOWN || t == wxEVT_RIGHT_DOWN || t == wxEVT_MIDDLE_DOWN)
        {
            SetFocus();
            if (buttons_ == 0 && !HasCapture()) CaptureMouse();
            buttons_ |= bit;
            send(event(e, "down", button));
        }
        else if (t == wxEVT_LEFT_DCLICK)
        {
            send(event(e, "double", button));
        }
        else
        {
            buttons_ &= ~bit;
            if (buttons_ == 0 && HasCapture()) ReleaseMouse();
            send(event(e, "up", button));
        }
    }

    void flushMove()
    {
        moveTimer_.Stop();
        if (!pendingMove_) return;
        plugin::PointerEvent p = *pendingMove_;
        pendingMove_.reset();
        send(p);
    }

    void onKey(wxKeyEvent& e, bool down)
    {
        if (!spec_.keys)
        {
            e.Skip();
            return;
        }
        int code = e.GetKeyCode();
        if (!down)
        {
            held_.erase(code);
            e.Skip();
            return;
        }
        std::string name = keyName(code);
        bool repeat = held_.count(code) != 0;
        held_.insert(code);
        // Keys that type something come as characters, below.
        if (name.empty() || (name == "Space" && !e.ControlDown() && !e.AltDown()))
        {
            lastRepeat_ = repeat;
            e.Skip();
            return;
        }
        plugin::KeyEvent k;
        k.key = name;
        k.shift = e.ShiftDown();
        k.ctrl = e.ControlDown();
        k.alt = e.AltDown();
        k.repeat = repeat;
        if (plugin::Link* link = tabs_.link(plugin_)) link->key(tab_, k, now());
    }

    void onChar(wxKeyEvent& e)
    {
        if (!spec_.keys)
        {
            e.Skip();
            return;
        }
        wxChar c = e.GetUnicodeKey();
        if (c == WXK_NONE || c < 32)
        {
            e.Skip();
            return;
        }
        plugin::KeyEvent k;
        k.text = utf8(wxString(c));
        k.key = c == ' ' ? std::string("Space") : k.text;
        k.shift = e.ShiftDown();
        k.ctrl = e.ControlDown();
        k.alt = e.AltDown();
        k.repeat = lastRepeat_;
        if (plugin::Link* link = tabs_.link(plugin_)) link->key(tab_, k, now());
    }

    PluginTabs& tabs_;
    std::string plugin_;
    std::string tab_;
    plugin::CanvasSpec spec_;
    std::map<std::string, std::vector<PaintOp>> layers_;
    int buttons_ = 0;
    std::optional<plugin::PointerEvent> pendingMove_;
    wxTimer moveTimer_;
    std::set<int> held_;
    bool lastRepeat_ = false;
};

//-------------------------------------------------------------------------
// The tab
//-------------------------------------------------------------------------

class PluginTab : public wxPanel
{
public:
    PluginTab(wxWindow* parent, PluginTabs& tabs, std::string plugin, std::string tab)
        : wxPanel(parent), tabs_(tabs), plugin_(std::move(plugin)), tab_(std::move(tab))
    {
        auto* sizer = new wxBoxSizer(wxVERTICAL);
        auto* top = new wxBoxSizer(wxHORIZONTAL);
        // Rows wrap when the tab is narrower than their controls.
        toolbarSizer_ = new wxWrapSizer(wxHORIZONTAL, wxREMOVE_LEADING_SPACES);
        top->Add(toolbarSizer_, 1, wxALIGN_CENTER_VERTICAL);
        // Closed by the [x] on its tab (TabBook).
        sizer->Add(top, 0, wxEXPAND | wxALL, FromDIP(4));

        // The canvas and the side column, with a sash between them to
        // drag; the side keeps its width as the tab grows.
        split_ = new wxSplitterWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                      wxSP_LIVE_UPDATE | wxSP_3DSASH | wxSP_NO_XP_THEME);
        split_->SetSashGravity(1.0);
        split_->SetMinimumPaneSize(FromDIP(MIN_PANE_DIP));
        canvas_ = new PluginCanvas(split_, tabs_, plugin_, tab_);
        side_ = new wxScrolledWindow(split_, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL);
        side_->SetScrollRate(0, FromDIP(10));
        sideSizer_ = new wxBoxSizer(wxVERTICAL);
        side_->SetSizer(sideSizer_);
        split_->Initialize(canvas_);
        side_->Hide();
        split_->Bind(wxEVT_SPLITTER_SASH_POS_CHANGED, [this](wxSplitterEvent& e) {
            e.Skip();
            sideWidth_ = split_->GetClientSize().x - e.GetSashPosition();
        });
        // A double click on the sash would hide the side column for good.
        split_->Bind(wxEVT_SPLITTER_DOUBLECLICKED, [](wxSplitterEvent& e) { e.Veto(); });
        sizer->Add(split_, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(4));

        bottomSizer_ = new wxWrapSizer(wxHORIZONTAL, wxREMOVE_LEADING_SPACES);
        sizer->Add(bottomSizer_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(4));
        status_ = new wxStaticText(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        followThemeText(status_, [] { return wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT); });
        sizer->Add(status_, 0, wxEXPAND | wxALL, FromDIP(4));
        SetSizer(sizer);

        auto used = [this](const std::string& id, const json::Value& value, const std::string& what) {
            if (plugin::Link* link = tabs_.link(plugin_)) link->control(tab_, id, value, now(), what);
        };
        // A wrapping row learns its width in one layout and its height in
        // the next.
        Bind(wxEVT_SIZE, [this](wxSizeEvent&) { relayout(); });
        toolbar_ = std::make_unique<ControlRow>(this, toolbarSizer_, false, used);
        sideRow_ = std::make_unique<ControlRow>(side_, sideSizer_, true, used);
        bottom_ = std::make_unique<ControlRow>(this, bottomSizer_, false, used);
    }

    const std::string& plugin() const { return plugin_; }
    const std::string& tab() const { return tab_; }
    PluginCanvas* canvas() const { return canvas_; }

    void set(const plugin::TabLayout& layout)
    {
        toolbar_->set(layout.toolbar);
        sideRow_->set(layout.side);
        bottom_->set(layout.bottom);
        if (status_->GetLabel() != utf8(layout.status)) status_->SetLabel(utf8(layout.status));
        canvas_->setSpec(layout.canvas);
        arrange(layout.canvas.present, !sideRow_->empty());
        side_->FitInside();
        relayout();
    }

private:
    static constexpr int MIN_PANE_DIP = 100;
    static constexpr int SIDE_DIP = 150;    // the side column's least width at first

    // What the splitter shows: the canvas and the side column side by side,
    // or whichever of them there is alone (with no canvas, the side column
    // has the room).
    void arrange(bool canvas, bool side)
    {
        int want = canvas && side ? 3 : side ? 2 : canvas ? 1 : 0;
        if (want == arranged_) return;
        arranged_ = want;
        if (split_->IsSplit()) split_->Unsplit(side_);
        wxWindow* alone = want == 2 ? static_cast<wxWindow*>(side_) : static_cast<wxWindow*>(canvas_);
        wxWindow* other = alone == canvas_ ? static_cast<wxWindow*>(side_) : static_cast<wxWindow*>(canvas_);
        wxWindow* shown = split_->GetWindow1();
        if (shown == nullptr) split_->Initialize(alone);
        else if (shown != alone) split_->ReplaceWindow(shown, alone);
        other->Hide();
        alone->Show(want != 0);
        if (want != 3) return;
        if (sideWidth_ <= 0)
        {
            int scrollbar = wxSystemSettings::GetMetric(wxSYS_VSCROLL_X, side_);
            sideWidth_ = std::max(FromDIP(SIDE_DIP), side_->GetBestVirtualSize().x + scrollbar + FromDIP(6));
        }
        side_->Show();
        split_->SplitVertically(canvas_, side_, -sideWidth_);
    }

    void relayout()
    {
        Layout();
        Layout();
    }

    PluginTabs& tabs_;
    std::string plugin_;
    std::string tab_;
    wxBoxSizer* toolbarSizer_ = nullptr;
    wxBoxSizer* sideSizer_ = nullptr;
    wxBoxSizer* bottomSizer_ = nullptr;
    wxSplitterWindow* split_ = nullptr;
    int arranged_ = -1;     // arrange()'s last
    int sideWidth_ = 0;     // the side column's, as last dragged: 0 for none yet
    wxScrolledWindow* side_ = nullptr;
    PluginCanvas* canvas_ = nullptr;
    wxStaticText* status_ = nullptr;
    std::unique_ptr<ControlRow> toolbar_, sideRow_, bottom_;
};

//-------------------------------------------------------------------------
// A form
//-------------------------------------------------------------------------

namespace
{

class PluginForm : public wxDialog
{
public:
    using Done = std::function<void(const std::optional<json::Value>& values)>;

    PluginForm(wxWindow* parent, const plugin::Form& form, const wxString& from, Done done)
        : wxDialog(parent, wxID_ANY, utf8(form.title.empty() ? std::string(tr("Plugin")) : form.title) + from),
          form_(form), done_(std::move(done))
    {
        auto* sizer = new wxBoxSizer(wxVERTICAL);
        if (!form.text.empty())
        {
            auto* t = new wxStaticText(this, wxID_ANY, utf8(form.text));
            t->Wrap(FromDIP(440));
            sizer->Add(t, 0, wxALL, FromDIP(12));
        }
        auto* grid = new wxFlexGridSizer(2, FromDIP(6), FromDIP(8));
        grid->AddGrowableCol(1, 1);
        for (const plugin::Field& f : form.fields)
        {
            Widgets w;
            switch (f.kind)
            {
            case plugin::Field::Kind::Text:
                grid->Add(new wxStaticText(this, wxID_ANY, utf8(f.label)), 0, wxALIGN_CENTER_VERTICAL);
                w.text = new wxTextCtrl(this, wxID_ANY, utf8(f.value), wxDefaultPosition, FromDIP(wxSize(280, -1)),
                                        wxTE_PROCESS_ENTER);
                w.text->SetMaxLength((unsigned long)f.max);
                w.text->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) { finish(true); });
                grid->Add(w.text, 1, wxEXPAND);
                break;
            case plugin::Field::Kind::Check:
                grid->AddSpacer(0);
                w.check = new wxCheckBox(this, wxID_ANY, utf8(f.label));
                w.check->SetValue(f.checked);
                w.check->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) { follow(); });
                grid->Add(w.check, 0);
                break;
            case plugin::Field::Kind::Choice:
            {
                grid->Add(new wxStaticText(this, wxID_ANY, utf8(f.label)), 0, wxALIGN_TOP);
                auto* box = new wxBoxSizer(wxVERTICAL);
                for (size_t k = 0; k < f.options.size(); k++)
                {
                    auto* r = new wxRadioButton(this, wxID_ANY, utf8(f.options[k].label), wxDefaultPosition,
                                                wxDefaultSize, k == 0 ? wxRB_GROUP : 0);
                    r->SetValue(f.options[k].value == f.value);
                    r->Bind(wxEVT_RADIOBUTTON, [this](wxCommandEvent&) { follow(); });
                    w.radios.push_back(r);
                    box->Add(r, 0, wxBOTTOM, FromDIP(2));
                }
                grid->Add(box, 0);
                break;
            }
            case plugin::Field::Kind::Note:
            {
                grid->AddSpacer(0);
                auto* t = new wxStaticText(this, wxID_ANY, utf8(f.label));
                t->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
                t->Wrap(FromDIP(300));
                w.note = t;
                grid->Add(t, 0);
                break;
            }
            }
            widgets_.push_back(w);
        }
        if (!form.fields.empty()) sizer->Add(grid, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12));
        auto* buttons = new wxBoxSizer(wxHORIZONTAL);
        buttons->AddStretchSpacer();
        if (!form.cancel.empty())
        {
            auto* cancel = new wxButton(this, wxID_CANCEL, utf8(form.cancel));
            buttons->Add(cancel, 0, wxRIGHT, FromDIP(6));
        }
        auto* ok = new wxButton(this, wxID_OK, utf8(form.ok));
        ok->SetDefault();
        buttons->Add(ok, 0);
        sizer->Add(buttons, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12));
        SetSizerAndFit(sizer);
        Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { finish(true); }, wxID_OK);
        Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { finish(false); }, wxID_CANCEL);
        Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent&) { finish(form_.cancel.empty()); });
        SetEscapeId(form.cancel.empty() ? wxID_OK : wxID_CANCEL);
        follow();
        CentreOnParent();
        for (const Widgets& w : widgets_)
        {
            if (w.text != nullptr)
            {
                w.text->SetFocus();
                w.text->SelectAll();
                break;
            }
        }
    }

    // The plugin went: closed with no answer.
    void drop()
    {
        done_ = nullptr;
        Destroy();
    }

private:
    struct Widgets
    {
        wxTextCtrl* text = nullptr;
        wxCheckBox* check = nullptr;
        std::vector<wxRadioButton*> radios;
        wxStaticText* note = nullptr;
    };

    std::string valueOf(size_t i) const
    {
        const plugin::Field& f = form_.fields[i];
        const Widgets& w = widgets_[i];
        if (w.text) return utf8(w.text->GetValue());
        if (w.check) return w.check->GetValue() ? "true" : "false";
        for (size_t k = 0; k < w.radios.size(); k++)
            if (w.radios[k]->GetValue()) return f.options[k].value;
        return std::string();
    }

    void follow()
    {
        for (size_t i = 0; i < form_.fields.size(); i++)
        {
            const plugin::Field& f = form_.fields[i];
            bool on = f.enabled;
            if (!f.whenField.empty())
            {
                for (size_t j = 0; j < form_.fields.size(); j++)
                    if (form_.fields[j].id == f.whenField) on = on && valueOf(j) == f.whenValue;
            }
            Widgets& w = widgets_[i];
            if (w.text) w.text->Enable(on);
            if (w.check)
            {
                w.check->Enable(on);
                if (!on) w.check->SetValue(false);
            }
            for (wxRadioButton* r : w.radios) r->Enable(on);
        }
    }

    void finish(bool ok)
    {
        if (!done_)
        {
            Destroy();
            return;
        }
        Done done = std::move(done_);
        done_ = nullptr;
        if (ok)
        {
            json::Value values = json::Value::object();
            for (size_t i = 0; i < form_.fields.size(); i++)
            {
                const plugin::Field& f = form_.fields[i];
                if (f.kind == plugin::Field::Kind::Note) continue;
                if (f.kind == plugin::Field::Kind::Check) values.set(f.id, json::Value::of(valueOf(i) == "true"));
                else values.set(f.id, json::Value::of(valueOf(i)));
            }
            done(values);
        }
        else
        {
            done(std::nullopt);
        }
        Destroy();
    }

    plugin::Form form_;
    Done done_;
    std::vector<Widgets> widgets_;
};

} // namespace

//-------------------------------------------------------------------------
// PluginTabs
//-------------------------------------------------------------------------

PluginTabs::PluginTabs(TabBook* book, std::function<plugin::Link*(const std::string&)> linkOf)
    : book_(book), linkOf_(std::move(linkOf))
{
    wxImage::AddHandler(new wxPNGHandler);
}

PluginTabs::~PluginTabs() = default;

plugin::Theme PluginTabs::theme()
{
    plugin::Theme t;
    t.dark = wxSystemSettings::GetAppearance().IsUsingDarkBackground();
    for (size_t i = 1; i <= plugin::THEME_COLOURS; i++)
    {
        wxColour c = themeColour((plugin::ThemeColour)i);
        plugin::Colour& out = t.of((plugin::ThemeColour)i);
        out.r = c.Red(), out.g = c.Green(), out.b = c.Blue(), out.a = 255;
    }
    return t;
}

PluginTab* PluginTabs::find(const std::string& plugin, const std::string& tab) const
{
    auto it = tabs_.find({plugin, tab});
    return it == tabs_.end() ? nullptr : it->second;
}

void PluginTabs::changed(const std::string& plugin, const std::string& tab, const plugin::TabLayout& layout,
                         bool opened, bool focus)
{
    PluginTab* t = find(plugin, tab);
    if (t == nullptr)
    {
        (void)opened;
        t = new PluginTab(book_, *this, plugin, tab);
        tabs_[{plugin, tab}] = t;
        book_->setClosable(t, true);
        book_->AddPage(t, utf8(layout.title), focus);
    }
    t->set(layout);
    int at = book_->FindPage(t);
    if (at != wxNOT_FOUND)
    {
        if (book_->GetPageText((size_t)at) != utf8(layout.title)) book_->SetPageText((size_t)at, utf8(layout.title));
        if (focus) book_->SetSelection((size_t)at);
    }
}

void PluginTabs::remove(const Key& key)
{
    auto it = tabs_.find(key);
    if (it == tabs_.end()) return;
    PluginTab* t = it->second;
    tabs_.erase(it);
    int at = book_->FindPage(t);
    if (at != wxNOT_FOUND) book_->DeletePage((size_t)at);
}

void PluginTabs::gone(const std::string& plugin, const std::string& tab)
{
    remove({plugin, tab});
}

void PluginTabs::closedByOperator(PluginTab* tab)
{
    Key key{tab->plugin(), tab->tab()};
    if (plugin::Link* link = linkOf_(key.first)) link->closeTab(key.second, now());
    // Not straight away: the button that asked is the tab's own.
    book_->CallAfter([this, key]() { remove(key); });
}

void PluginTabs::closedByOperator(wxWindow* page)
{
    for (const auto& [key, t] : tabs_)
        if (t == page)
        {
            closedByOperator(t);
            return;
        }
}

void PluginTabs::refresh(const std::string& plugin, const std::string& tab, const std::vector<std::string>& layers)
{
    if (PluginTab* t = find(plugin, tab)) t->canvas()->ask(layers);
}

void PluginTabs::painted(const std::string& plugin, const std::string& tab, const std::string& layer,
                         std::vector<PaintOp> ops)
{
    if (PluginTab* t = find(plugin, tab)) t->canvas()->painted(layer, std::move(ops));
}

std::string PluginTabs::image(const std::string& plugin, const std::string& id, const std::vector<uint8_t>& png)
{
    wxMemoryInputStream in(png.data(), png.size());
    wxImage img;
    {
        wxLogNull quiet;
        if (!img.LoadFile(in, wxBITMAP_TYPE_PNG) || !img.IsOk()) return tr("not a PNG");
    }
    if (img.GetWidth() > 4096 || img.GetHeight() > 4096) return tr("a picture is 4096 pixels a side at most");
    images_[plugin][id] = wxBitmap(img);
    for (auto& [key, t] : tabs_)
        if (key.first == plugin) t->canvas()->Refresh(false);
    return std::string();
}

wxImage PluginTabs::paintCard(const std::string& plugin, const plugin::Card& card, double scale) const
{
    int w = std::max(1, (int)(card.width * scale + 0.5));
    int h = std::max(1, (int)(card.height * scale + 0.5));
    wxBitmap bmp(w, h, 24);
    {
        wxMemoryDC dc(bmp);
        dc.SetBackground(wxBrush(card.background.none ? themeColour(plugin::ThemeColour::Window)
                                                      : colourOf(card.background)));
        dc.Clear();
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (gc)
        {
            gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
            gc->Clip(0, 0, w, h);
            gc->Scale(scale, scale);
            auto image = [this, &plugin](const std::string& id) { return bitmap(plugin, id); };
            replay(*gc, card.ops, image);
        }
        dc.SelectObject(wxNullBitmap);
    }
    return bmp.ConvertToImage();
}

void PluginTabs::replayOn(wxGraphicsContext& gc, const std::string& plugin, const std::vector<PaintOp>& ops) const
{
    auto image = [this, &plugin](const std::string& id) { return bitmap(plugin, id); };
    replay(gc, ops, image);
}

const wxBitmap* PluginTabs::bitmap(const std::string& plugin, const std::string& id) const
{
    auto p = images_.find(plugin);
    if (p == images_.end()) return nullptr;
    auto it = p->second.find(id);
    return it == p->second.end() ? nullptr : &it->second;
}

void PluginTabs::ask(const std::string& plugin, uint64_t token, const std::string& tab, const plugin::Form& form)
{
    wxWindow* parent = find(plugin, tab);
    if (parent == nullptr) parent = wxGetTopLevelParent(book_);
    wxString from;
    if (plugin::Link* link = linkOf_(plugin))
        from = wxString::FromUTF8(" \xc2\xb7 ") + utf8(link->manifest().name.empty() ? plugin : link->manifest().name);
    auto* dialog = new PluginForm(wxGetTopLevelParent(parent), form, from,
                                  [this, plugin, token](const std::optional<json::Value>& values) {
                                      if (plugin::Link* link = linkOf_(plugin)) link->answerAsk(token, values, now());
                                  });
    auto& open = dialogs_[plugin];
    open.push_back(dialog);
    dialog->Bind(wxEVT_DESTROY, [this, plugin, dialog](wxWindowDestroyEvent& e) {
        e.Skip();
        auto& list = dialogs_[plugin];
        list.erase(std::remove(list.begin(), list.end(), (wxWindow*)dialog), list.end());
    });
    dialog->Show();
    dialog->Raise();
}

void PluginTabs::popup(const std::string& plugin, uint64_t token, const std::string& tab,
                       const std::vector<plugin::PopupItem>& items)
{
    PluginTab* t = find(plugin, tab);
    wxWindow* over = t != nullptr ? (wxWindow*)t->canvas() : (wxWindow*)book_;
    // Not inside the plugin's line: wx shows a popup menu from the event loop.
    over->CallAfter([this, plugin, token, items, over]() {
        wxMenu menu;
        std::vector<std::string> ids;
        for (const plugin::PopupItem& item : items)
        {
            if (item.separator)
            {
                menu.AppendSeparator();
                continue;
            }
            int wid = wxID_HIGHEST + 1 + (int)ids.size();
            ids.push_back(item.id);
            wxMenuItem* mi = item.checked ? menu.AppendCheckItem(wid, utf8(item.label)) : menu.Append(wid, utf8(item.label));
            if (item.checked) mi->Check(*item.checked);
            mi->Enable(item.enabled);
        }
        wxPoint at = over->ScreenToClient(wxGetMousePosition());
        int got = over->GetPopupMenuSelectionFromUser(menu, at);
        int k = got - wxID_HIGHEST - 1;
        std::string picked = got != wxID_NONE && k >= 0 && (size_t)k < ids.size() ? ids[(size_t)k] : std::string();
        if (plugin::Link* link = linkOf_(plugin)) link->answerPopup(token, picked, now());
    });
}

std::vector<std::pair<double, double>> PluginTabs::measure(const plugin::FontSpec& font,
                                                          const std::vector<std::string>& texts)
{
    wxBitmap one(1, 1);
    wxMemoryDC dc(one);
    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
    std::vector<std::pair<double, double>> out;
    if (!gc) return out;
    DrawState s;
    s.fontSize = font.size;
    s.bold = font.bold;
    s.italic = font.italic;
    s.family = font.family;
    applyFont(*gc, s);
    for (const std::string& t : texts)
    {
        double w = 0, h = 0, descent = 0, leading = 0;
        gc->GetTextExtent(utf8(t), &w, &h, &descent, &leading);
        out.push_back({w, h});
    }
    return out;
}

void PluginTabs::bell()
{
    wxBell();
}

void PluginTabs::pluginGone(const std::string& plugin)
{
    std::vector<Key> keys;
    for (const auto& [key, t] : tabs_)
        if (key.first == plugin) keys.push_back(key);
    for (const Key& key : keys) remove(key);
    images_.erase(plugin);
    auto it = dialogs_.find(plugin);
    if (it != dialogs_.end())
    {
        std::vector<wxWindow*> open = it->second;
        dialogs_.erase(it);
        for (wxWindow* w : open)
            if (auto* f = dynamic_cast<PluginForm*>(w)) f->drop();
    }
}

bool PluginTabs::show(const std::string& plugin)
{
    for (const auto& [key, t] : tabs_)
    {
        if (key.first != plugin) continue;
        int at = book_->FindPage(t);
        if (at != wxNOT_FOUND) book_->SetSelection((size_t)at);
        return true;
    }
    return false;
}
