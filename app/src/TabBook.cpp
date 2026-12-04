#include "Language.h"
#include "TabBook.h"

#include <algorithm>
#include <utility>

#include <wx/aui/tabart.h>
#include <wx/dc.h>
#include <wx/dcclient.h>
#include <wx/settings.h>

namespace {

wxColour mix(const wxColour& a, const wxColour& b, double share)
{
    auto one = [share](unsigned char x, unsigned char y) {
        return (unsigned char)std::clamp((int)(x * share + y * (1.0 - share) + 0.5), 0, 255);
    };
    return wxColour(one(a.Red(), b.Red()), one(a.Green(), b.Green()), one(a.Blue(), b.Blue()));
}

bool darkTheme()
{
    return wxSystemSettings::GetAppearance().IsUsingDarkBackground();
}

// The page's own colour, so the picked tab runs into it.
wxColour pageColour(const wxWindow* page)
{
    return page != nullptr ? page->GetBackgroundColour() : wxSystemSettings::GetColour(wxSYS_COLOUR_BTNFACE);
}

wxColour stripColour(const wxColour& page)
{
    return page.ChangeLightness(darkTheme() ? 80 : 92);
}

// wxWidgets 3.3 measures tabs on a wxReadOnlyDC, and its generic art draws
// them through DrawPageTab() and GetPageTabSize(): TabArt hands those back
// to wxAuiTabArt's own, which call DrawTab() and GetTabSize() below, as 3.2
// does. Without them the generic art would draw its own tabs instead.
#if wxCHECK_VERSION(3, 3, 0)
using MeasureDC = wxReadOnlyDC;
#else
using MeasureDC = wxDC;
#endif

// Flat tabs in the theme's colours, read as they are drawn so a switch
// between light and dark needs only a repaint. The scroll buttons, sizes
// and drop-down are the generic art's.
class TabArt : public wxAuiGenericTabArt
{
public:
    explicit TabArt(std::shared_ptr<TabBook::Looks> looks) : looks_(std::move(looks)) {}

#if wxCHECK_VERSION(3, 3, 0)
    int DrawPageTab(wxDC& dc, wxWindow* wnd, wxAuiNotebookPage& page, const wxRect& rect) override
    {
        return wxAuiTabArt::DrawPageTab(dc, wnd, page, rect);
    }

    wxSize GetPageTabSize(wxReadOnlyDC& dc, wxWindow* wnd, const wxAuiNotebookPage& page,
                          int* xExtent = nullptr) override
    {
        return wxAuiTabArt::GetPageTabSize(dc, wnd, page, xExtent);
    }
#endif

    wxAuiTabArt* Clone() override { return new TabArt(*this); }

    void DrawBackground(wxDC& dc, wxWindow* wnd, const wxRect& rect) override
    {
        const wxColour page = pageColour(wnd->GetParent());
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.SetBrush(wxBrush(stripColour(page)));
        dc.DrawRectangle(rect.x - 1, rect.y - 1, rect.width + 2, rect.height + 2);
        dc.SetPen(wxPen(page.ChangeLightness(darkTheme() ? 120 : 75)));
        dc.DrawLine(rect.x, rect.GetBottom(), rect.GetRight() + 1, rect.GetBottom());
    }

    wxSize GetTabSize(MeasureDC& dc, wxWindow* wnd, const wxString& caption, const wxBitmapBundle& bitmap,
                      bool active, int closeButtonState, int* xExtent) override
    {
        (void)bitmap;
        (void)active;
        // Measured bold, so a tab keeps its width as it turns bold.
        dc.SetFont(m_normalFont.Bold());
        wxCoord w = 0, h = 0, unused = 0;
        dc.GetTextExtent(caption.empty() ? wxString("Xj") : caption, &w, &unused);
        dc.GetTextExtent("ABCDEFXj", &unused, &h);
        const wxSize pad = wnd->FromDIP(wxSize(18, 12));
        int width = w + pad.x;
        if (closeButtonState != wxAUI_BUTTON_STATE_HIDDEN) width += closeSize(wnd) + wnd->FromDIP(2);
        if (xExtent != nullptr) *xExtent = width;
        return wxSize(width, h + pad.y);
    }

    void DrawTab(wxDC& dc, wxWindow* wnd, const wxAuiNotebookPage& page, const wxRect& inRect,
                 int closeButtonState, wxRect* outTabRect, wxRect* outButtonRect, int* xExtent) override
    {
        TabBook::Look look;
        auto it = looks_->find(page.window);
        if (it != looks_->end()) look = it->second;
        if (!look.closable) closeButtonState = wxAUI_BUTTON_STATE_HIDDEN;

        const wxSize size = GetTabSize(dc, wnd, page.caption, page.bitmap, page.active, closeButtonState, xExtent);
        const int height = std::max(1, inRect.height - 1);
        wxRect tab(inRect.x, inRect.y, std::min(size.x, std::max(1, inRect.width)), height);
        if (outTabRect != nullptr) *outTabRect = tab;

        wxDCClipper clip(dc, wxRect(tab.x, tab.y, tab.width, inRect.height));
        const wxColour back = pageColour(page.window);
        const wxColour strip = stripColour(back);
        const wxColour fill = page.active ? back : strip;
        const wxColour text = wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT);
        const wxColour edge = back.ChangeLightness(darkTheme() ? 120 : 75);

        if (page.active)
        {
            dc.SetPen(wxPen(edge));
            dc.SetBrush(wxBrush(fill));
            // Open at the bottom, into the page.
            dc.DrawRectangle(tab.x, tab.y + wnd->FromDIP(2), tab.width, inRect.height);
            dc.SetPen(*wxTRANSPARENT_PEN);
            dc.SetBrush(wxBrush(wxSystemSettings::GetColour(wxSYS_COLOUR_HIGHLIGHT)));
            dc.DrawRectangle(tab.x, tab.y + wnd->FromDIP(2), tab.width, wnd->FromDIP(3));
        }
        else
        {
            dc.SetPen(wxPen(edge));
            const int top = tab.y + wnd->FromDIP(8);
            dc.DrawLine(tab.GetRight(), top, tab.GetRight(), tab.GetBottom() - wnd->FromDIP(5));
        }

        wxFont font = m_normalFont;
        if (look.bold) font = font.Bold();
        dc.SetFont(font);
        wxColour ink = page.active ? text : mix(text, fill, 0.8);
        if (look.grey) ink = mix(text, fill, 0.5);
        dc.SetTextForeground(ink);
        wxCoord tw = 0, th = 0;
        dc.GetTextExtent(page.caption, &tw, &th);
        const int x = tab.x + wnd->FromDIP(9);
        const int y = tab.y + wnd->FromDIP(1) + (height - th) / 2;
        dc.DrawText(page.caption, x, y);

        if (outButtonRect != nullptr) *outButtonRect = wxRect();
        if (closeButtonState == wxAUI_BUTTON_STATE_HIDDEN) return;
        const int box = closeSize(wnd);
        wxRect button(tab.GetRight() - wnd->FromDIP(6) - box, tab.y + wnd->FromDIP(1) + (height - box) / 2, box, box);
        if (closeButtonState == wxAUI_BUTTON_STATE_HOVER || closeButtonState == wxAUI_BUTTON_STATE_PRESSED)
        {
            dc.SetPen(*wxTRANSPARENT_PEN);
            dc.SetBrush(wxBrush(mix(text, fill, closeButtonState == wxAUI_BUTTON_STATE_PRESSED ? 0.3 : 0.15)));
            dc.DrawRoundedRectangle(button, wnd->FromDIP(3));
        }
        const int in = box / 4;
        wxPen cross(page.active ? text : ink, std::max(1, wnd->FromDIP(2) * 3 / 4));
        cross.SetCap(wxCAP_ROUND);
        dc.SetPen(cross);
        dc.DrawLine(button.x + in, button.y + in, button.GetRight() - in + 1, button.GetBottom() - in + 1);
        dc.DrawLine(button.GetRight() - in, button.y + in, button.x + in - 1, button.GetBottom() - in + 1);
        if (outButtonRect != nullptr) *outButtonRect = button;
    }

private:
    static int closeSize(wxWindow* wnd) { return wnd->FromDIP(16); }

    std::shared_ptr<TabBook::Looks> looks_;
};

} // namespace

TabBook::TabBook(wxWindow* parent)
    : wxAuiNotebook(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                    wxAUI_NB_TOP | wxAUI_NB_SCROLL_BUTTONS | wxAUI_NB_CLOSE_ON_ALL_TABS | wxAUI_NB_MIDDLE_CLICK_CLOSE),
      looks_(std::make_shared<Looks>())
{
    SetArtProvider(new TabArt(looks_));
    // Ragtime removes a page itself: only a closable one, and only when the
    // callee says so.
    Bind(wxEVT_AUINOTEBOOK_PAGE_CLOSE, [this](wxAuiNotebookEvent& e) {
        e.Veto();
        if (e.GetSelection() < 0 || (size_t)e.GetSelection() >= GetPageCount()) return;
        wxWindow* page = GetPage((size_t)e.GetSelection());
        if (!look(page).closable || !onClose_) return;
        CallAfter([this, page]() {
            if (FindPage(page) != wxNOT_FOUND && onClose_) onClose_(page);
        });
    });
    Bind(wxEVT_SYS_COLOUR_CHANGED, [this](wxSysColourChangedEvent& e) {
        e.Skip();
        redraw();
    });
}

void TabBook::setClosable(wxWindow* page, bool closable)
{
    Look& l = (*looks_)[page];
    if (l.closable == closable) return;
    l.closable = closable;
    // The tab's width changes with its [x].
    int at = FindPage(page);
    if (at != wxNOT_FOUND) SetPageText((size_t)at, GetPageText((size_t)at));
    redraw();
}

void TabBook::setStyle(wxWindow* page, bool bold, bool grey)
{
    Look& l = (*looks_)[page];
    if (l.bold == bold && l.grey == grey) return;
    l.bold = bold;
    l.grey = grey;
    redraw();
}

TabBook::Look TabBook::look(const wxWindow* page) const
{
    auto it = looks_->find(page);
    return it == looks_->end() ? Look() : it->second;
}

bool TabBook::DeletePage(size_t page)
{
    if (page < GetPageCount()) looks_->erase(GetPage(page));
    return wxAuiNotebook::DeletePage(page);
}

void TabBook::redraw()
{
    for (wxWindow* child : GetChildren())
        if (wxDynamicCast(child, wxAuiTabCtrl) != nullptr) child->Refresh();
}
