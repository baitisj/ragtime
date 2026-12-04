#include "GlobusView.h"
#include "../Language.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <memory>
#include <string>

#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/image.h>
#include <wx/settings.h>
#include <wx/time.h>

using namespace ragtime::globus;

namespace
{

// Frames while the globe rolls, and how long the path takes to curl out
// from our dot to the station.
constexpr int FRAME_MILLISECONDS = 20;
constexpr double PATH_SECONDS = 1.6;
constexpr int PATH_SEGMENTS = 96;

// Each notch of the mouse wheel comes this much closer or backs this much
// off.
constexpr double WHEEL_STEP = 1.25;

// Where the globe looks before it knows any grid square: the North
// Atlantic, the Americas to one side and Europe and Africa to the other.
const LatLon NOWHERE_YET{30.0, -40.0};

// The theme: light blue oceans, near-white land, dark
// blue coasts and borders, the state and province lines and the lake
// shores the same blue at about half opacity and thinner, and a very faint
// graticule every 30°.
const wxColour OCEAN(0xA8, 0xD4, 0xF2);
const wxColour LAND(0xF7, 0xF5, 0xEE);
const wxColour COAST(0x14, 0x30, 0x68);
const wxColour BORDER(0x14, 0x30, 0x68, 220);
const wxColour ADMIN1(0x14, 0x30, 0x68, 110);
const wxColour GRATICULE(255, 255, 255, 90);
constexpr double COAST_WIDTH = 1.2;
constexpr double BORDER_WIDTH = 0.9;
constexpr double ADMIN1_WIDTH = 0.6;
constexpr double GRATICULE_WIDTH = 0.8;

// The path a red great circle; home a navy dot, the picked station a red
// one, the other stations smaller red dots, all with white rims.
const wxColour PATH(0xc8, 0x28, 0x1e);
const wxColour HOME(0x14, 0x30, 0x68);
const wxColour STATION(0xc8, 0x28, 0x1e);
constexpr double PATH_WIDTH = 2.0;
constexpr double END_RADIUS = 4.5;
constexpr double DOT_RADIUS = 3.0;
constexpr unsigned char STALE_ALPHA = 110;

// A station picked in Recent work: a yellow dot with a dark rim, which
// shows on the near-white land as on the sea, lit and dimmed in turn.
const wxColour BLINK(0xff, 0xd0, 0x1a);
const wxColour BLINK_RIM(0x14, 0x30, 0x68);
constexpr double BLINK_RADIUS = 5.5;
constexpr unsigned char BLINK_DIM_ALPHA = 70;
constexpr int BLINK_MILLISECONDS = 500;

// The locator under the pointer, in the lower right corner on a plate of
// the pane's colour so it reads over the globe zoomed in.
constexpr double HOVER_MARGIN = 4.0;
constexpr double HOVER_PAD = 3.0;

// How to work the globe. It shows off the globe only: over it, the tooltip
// would cover the locator in the corner.
const char* const HELP = RT_N_("Drag the globe to spin it and hold it to stop it; turn the mouse wheel over it to "
                         "zoom; double-click to fit the path again; right-click it for its menu. Over the "
                         "globe, the locator under the pointer shows in the lower right corner.");

// A station's dot is under the pointer this far from its middle.
constexpr double DOT_REACH = DOT_RADIUS + 3.0;

// Plugins' marks: a fill a quarter as opaque as its colour, a point's
// label beside it, and a dashed line's dashes.
constexpr double FILL_SHARE = 0.25;
constexpr double LABEL_GAP = 3.0;

wxColour themeColour(ragtime::plugin::ThemeColour c)
{
    using ragtime::plugin::ThemeColour;
    switch (c)
    {
        case ThemeColour::Window: return wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW);
        case ThemeColour::Text: return wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT);
        case ThemeColour::Face: return wxSystemSettings::GetColour(wxSYS_COLOUR_BTNFACE);
        case ThemeColour::FaceText: return wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT);
        case ThemeColour::Grey: return wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT);
        case ThemeColour::Highlight: return wxSystemSettings::GetColour(wxSYS_COLOUR_HIGHLIGHT);
        case ThemeColour::HighlightText: return wxSystemSettings::GetColour(wxSYS_COLOUR_HIGHLIGHTTEXT);
        case ThemeColour::None: break;
    }
    return *wxBLACK;
}

// A plugin's colour as drawn, a theme colour as the theme has it now; its
// alpha scaled by share.
wxColour colourOf(const ragtime::plugin::Colour& c, double share = 1.0)
{
    if (c.none) return wxTransparentColour;
    wxColour base = c.theme != ragtime::plugin::ThemeColour::None ? themeColour(c.theme) : wxColour(c.r, c.g, c.b, c.a);
    return wxColour(base.Red(), base.Green(), base.Blue(), (unsigned char)std::lround(base.Alpha() * share));
}

// Eases the path out quickly and in slowly, like the globe.
double eased(double t)
{
    t = std::clamp(t, 0.0, 1.0);
    return 1.0 - std::pow(1.0 - t, 3.0);
}

wxPoint2DDouble at(const Point& p)
{
    return wxPoint2DDouble(p.x, p.y);
}

void addLines(wxGraphicsPath& path, const std::vector<Outline>& lines)
{
    for (const Outline& line : lines)
    {
        path.MoveToPoint(at(line.front()));
        for (size_t i = 1; i < line.size(); i++) path.AddLineToPoint(at(line[i]));
    }
}

void stroke(wxGraphicsContext* gc, const std::vector<Outline>& lines, const wxColour& colour, double width)
{
    wxGraphicsPath path = gc->CreatePath();
    addLines(path, lines);
    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(colour, width).Join(wxJOIN_ROUND).Cap(wxCAP_ROUND)));
    gc->StrokePath(path);
}

void drawDot(wxGraphicsContext* gc, const wxPoint2DDouble& p, const wxColour& fill, double radius)
{
    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(wxColour(255, 255, 255, fill.Alpha()), 1.2)));
    gc->SetBrush(wxBrush(fill));
    gc->DrawEllipse(p.m_x - radius, p.m_y - radius, 2.0 * radius, 2.0 * radius);
}

void drawBlink(wxGraphicsContext* gc, const wxPoint2DDouble& p, bool lit)
{
    unsigned char alpha = lit ? 255 : BLINK_DIM_ALPHA;
    wxColour fill(BLINK.Red(), BLINK.Green(), BLINK.Blue(), alpha);
    wxColour rim(BLINK_RIM.Red(), BLINK_RIM.Green(), BLINK_RIM.Blue(), alpha);
    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(rim, 1.4)));
    gc->SetBrush(wxBrush(fill));
    gc->DrawEllipse(p.m_x - BLINK_RADIUS, p.m_y - BLINK_RADIUS, 2.0 * BLINK_RADIUS, 2.0 * BLINK_RADIUS);
}

bool sameView(const View& a, const View& b)
{
    return a.radius == b.radius && a.attitude.out.x == b.attitude.out.x && a.attitude.out.y == b.attitude.out.y
           && a.attitude.out.z == b.attitude.out.z && a.attitude.up.x == b.attitude.up.x
           && a.attitude.up.y == b.attitude.up.y && a.attitude.up.z == b.attitude.up.z;
}

} // namespace

GlobusView::GlobusView(wxWindow* parent, wxWindowID id)
    : wxWindow(parent, id, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE)
    , blinkTimer_(this)
    , timer_(this)
{
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    window_.width = 320.0;
    window_.height = 320.0;
    zoom_ = globusZoom(window_);
    roller_.setBackOff(window_.width / 2.0);
    roller_.jump(fitted());
    setTime((std::int64_t)std::time(nullptr));

    SetToolTip(wxGetTranslation(HELP));
    SetCursor(wxCursor(wxCURSOR_HAND));
    Bind(wxEVT_PAINT, &GlobusView::OnPaint, this);
    Bind(wxEVT_SIZE, &GlobusView::OnSize, this);
    Bind(wxEVT_TIMER, &GlobusView::OnTimer, this);
    Bind(wxEVT_MOUSEWHEEL, &GlobusView::OnMouseWheel, this);
    Bind(wxEVT_LEFT_DCLICK, &GlobusView::OnDoubleClick, this);
    Bind(wxEVT_LEFT_DOWN, &GlobusView::OnMouseDown, this);
    Bind(wxEVT_LEFT_UP, &GlobusView::OnMouseUp, this);
    Bind(wxEVT_MOTION, &GlobusView::OnMouseMove, this);
    Bind(wxEVT_MOUSE_CAPTURE_LOST, &GlobusView::OnCaptureLost, this);
    Bind(wxEVT_LEAVE_WINDOW, &GlobusView::OnMouseLeave, this);
    Bind(wxEVT_RIGHT_UP, &GlobusView::OnRightUp, this);
}

wxSize GlobusView::DoGetBestClientSize() const
{
    // The side panes are 280 to 340 pixels wide.
    return wxSize(300, 300);
}

View GlobusView::fitted() const
{
    if (showsPath()) return framePath(homeAt_, stationAt_, window_, zoom_);
    View view;
    view.radius = zoom_.standard;
    view.attitude = lookingAt(toVector(haveStation_ ? stationAt_ : haveHome_ ? homeAt_ : NOWHERE_YET));
    return view;
}

Vec3 GlobusView::magnet() const
{
    if (showsPath()) return magnetFor(homeAt_, stationAt_);
    return fitted().attitude.up;
}

void GlobusView::rollTo(const View& view)
{
    roller_.rollTo(view, magnet());
    wake();
}

void GlobusView::wake()
{
    if (timer_.IsRunning()) return;
    lastTickMs_ = wxGetLocalTimeMillis().GetValue();
    timer_.Start(FRAME_MILLISECONDS);
}

void GlobusView::pointer(const wxMouseEvent& event, double& x, double& y) const
{
    x = event.GetX() - window_.width / 2.0;
    y = window_.height / 2.0 - event.GetY();
}

void GlobusView::setLocators(const std::string& home, const std::string& station, bool stationCurrent, bool blink)
{
    if (blink != blink_)
    {
        blink_ = blink;
        blinkLit_ = true;
        if (blink_) blinkTimer_.Start(BLINK_MILLISECONDS);
        else blinkTimer_.Stop();
        Refresh();
    }
    if (home == home_ && station == station_ && stationCurrent == stationCurrent_) return;
    bool moved = home != home_ || station != station_;
    bool stationChanged = station != station_;
    home_ = home;
    station_ = station;
    stationCurrent_ = stationCurrent;
    haveHome_ = locatorCentre(home, homeAt_);
    haveStation_ = locatorCentre(station, stationAt_);
    if (!moved)
    {
        // Only the square's standing changed: it dims or brightens.
        Refresh();
        return;
    }

    if (!placed_ && (haveHome_ || haveStation_))
    {
        // The first square it is given, it starts at: no rolling to get
        // there.
        roller_.jump(fitted());
        placed_ = true;
        pathDrawn_ = 1.0;
    }
    else if (stationChanged && station.empty())
    {
        // The station is gone, picked off in the station list: the path
        // with it, and the globe is let go where it is.
        roller_.coast();
        wake();
    }
    else
    {
        if (stationChanged) pathDrawn_ = 0.0;
        rollTo(fitted());
    }
    Refresh();
}

void GlobusView::setStations(const std::vector<Dot>& stations)
{
    if (stations == stations_) return;
    stations_ = stations;
    dots_.clear();
    for (const Dot& station : stations)
    {
        LatLon where;
        if (locatorCentre(station.locator, where)) dots_.push_back({station.call, where, station.current});
    }
    Refresh();
}

void GlobusView::setPluginLayers(std::vector<PluginLayer> layers)
{
    layers_ = std::move(layers);
    drawnFresh_ = false;
    Refresh();
    // What is under the pointer may have come or gone.
    if (pointerIn_ && !roller_.held()) hoverChanged();
}

void GlobusView::centreOn(const LatLon& at)
{
    View view = roller_.target();
    view.attitude = lookingAt(toVector(at));
    roller_.rollTo(view);
    wake();
}

void GlobusView::setTime(std::int64_t unixSeconds)
{
    sun_ = subsolarPoint(unixSeconds);
    Refresh();
}

void GlobusView::OnSize(wxSizeEvent& event)
{
    wxSize size = GetClientSize();
    if (size.x > 0 && size.y > 0)
    {
        Zoom before = zoom_;
        window_.width = size.x;
        window_.height = size.y;
        zoom_ = globusZoom(window_);
        roller_.setBackOff(window_.width / 2.0);
        roller_.scaleBy(zoom_.standard / before.standard);
    }
    Refresh();
    event.Skip();
}

void GlobusView::OnTimer(wxTimerEvent& event)
{
    if (&event.GetTimer() == &blinkTimer_)
    {
        blinkLit_ = !blinkLit_;
        // Only the square that blinks, not the whole globe twice a second.
        if (!haveStation_ || !IsShownOnScreen()) return;
        const View view = roller_.view();
        const Vec3 station = toVector(stationAt_);
        if (toView(view.attitude, station).z <= 0.0) return;
        const Point p = onScreen(view, window_, station);
        const int reach = (int)std::ceil(BLINK_RADIUS + 2.0);
        RefreshRect(wxRect((int)std::floor(p.x) - reach, (int)std::floor(p.y) - reach, 2 * reach + 1, 2 * reach + 1));
        return;
    }
    long long now = wxGetLocalTimeMillis().GetValue();
    double seconds = std::clamp((now - lastTickMs_) / 1000.0, 0.0, 0.1);
    lastTickMs_ = now;

    roller_.step(seconds);
    pathDrawn_ = std::min(1.0, pathDrawn_ + seconds / PATH_SECONDS);
    if (!roller_.moving() && pathDrawn_ >= 1.0) timer_.Stop();
    Refresh();
    // The globe turning under a still pointer: what is under it changes.
    if (pointerIn_ && !roller_.held()) hoverChanged();
}

void GlobusView::OnMouseWheel(wxMouseEvent& event)
{
    if (event.GetWheelAxis() != wxMOUSE_WHEEL_VERTICAL || event.GetWheelDelta() == 0) return;

    // From where it is going, so quick turns of the wheel add up.
    double notches = (double)event.GetWheelRotation() / event.GetWheelDelta();
    roller_.zoomTo(std::clamp(roller_.target().radius * std::pow(WHEEL_STEP, notches), zoom_.farthest, zoom_.closest));
    wake();
}

void GlobusView::OnDoubleClick(wxMouseEvent&)
{
    // The second press of a double-click is no click of its own.
    pressed_ = false;
    rollTo(fitted());
}

void GlobusView::OnMouseDown(wxMouseEvent& event)
{
    double x = 0.0, y = 0.0;
    pointer(event, x, y);
    pressed_ = false;
    if (!roller_.grab(x, y)) return;
    pressed_ = true;
    pressMoved_ = false;
    pressAt_ = event.GetPosition();

    // With nothing but our own square to show, nothing draws the globe
    // back: let go, it is free to spin.
    if (!showsPath()) roller_.coast();
    if (!HasCapture()) CaptureMouse();
    wake();
}

void GlobusView::OnMouseUp(wxMouseEvent& event)
{
    if (HasCapture()) ReleaseMouse();
    roller_.letGo();
    bool click = pressed_ && !pressMoved_;
    pressed_ = false;
    if (click && onClick_)
    {
        Pointer here;
        if (pointerAt(pressAt_, &event, here)) onClick_(here);
    }
    // The drag over: what is under the pointer now.
    if (pointerIn_) hoverChanged();
}

void GlobusView::OnRightUp(wxMouseEvent& event)
{
    if (roller_.held() || !onMenu_) return;
    Pointer here;
    if (pointerAt(event.GetPosition(), &event, here)) onMenu_(here);
}

void GlobusView::OnMouseMove(wxMouseEvent& event)
{
    pointerIn_ = true;
    pointerAt_ = event.GetPosition();
    // Painted anyway while the globe moves; still, only when it changes.
    std::string locator = hovered();
    if (!timer_.IsRunning() && locator != hoveredShown_) Refresh();
    bool overGlobe = !locator.empty();
    if (overGlobe != helpHidden_)
    {
        helpHidden_ = overGlobe;
        if (overGlobe) UnsetToolTip();
        else SetToolTip(wxGetTranslation(HELP));
    }
    if (!roller_.held())
    {
        hoverChanged();
        return;
    }
    if (pressed_ && std::hypot(event.GetX() - pressAt_.x, event.GetY() - pressAt_.y) > ragtime::plugin::CLICK_SLOP_PX)
        pressMoved_ = true;
    double x = 0.0, y = 0.0;
    pointer(event, x, y);
    roller_.dragTo(x, y);
}

void GlobusView::OnCaptureLost(wxMouseCaptureLostEvent&)
{
    pressed_ = false;
    roller_.letGo();
}

void GlobusView::OnMouseLeave(wxMouseEvent&)
{
    // Still held, the pointer may come back: the drag goes on.
    if (HasCapture()) return;
    pointerIn_ = false;
    hoverChanged();
    if (!hoveredShown_.empty() || !tipShown_.empty()) Refresh();
    if (helpHidden_)
    {
        helpHidden_ = false;
        SetToolTip(wxGetTranslation(HELP));
    }
}

bool GlobusView::pointerAt(const wxPoint& at, const wxMouseEvent* keys, Pointer& out)
{
    const View view = roller_.view();
    const Point p{(double)at.x, (double)at.y};
    Vec3 earth;
    if (!fromScreen(view, window_, p, earth)) return false;
    out = Pointer();
    out.at = at;
    out.spot = ragtime::plugin::spotAt(toLatLon(earth));
    if (keys != nullptr)
    {
        out.spot.shift = keys->ShiftDown();
        out.spot.ctrl = keys->ControlDown();
        out.spot.alt = keys->AltDown();
    }
    // The nearest station's dot within reach.
    double nearest = DOT_REACH;
    for (const Placed& dot : dots_)
    {
        Vec3 v = toVector(dot.at);
        if (dot.call.empty() || toView(view.attitude, v).z <= 0.0) continue;
        Point q = onScreen(view, window_, v);
        double d = std::hypot(q.x - p.x, q.y - p.y);
        if (d <= nearest)
        {
            nearest = d;
            out.spot.station = dot.call;
        }
    }
    // Each plugin's topmost mark with an id, and the topmost tip of all.
    const auto& drawn = marksOnScreen(view);
    for (size_t l = layers_.size(); l-- > 0;)
    {
        const PluginLayer& layer = layers_[l];
        for (size_t m = layer.layer.marks.size(); m-- > 0;)
        {
            const ragtime::plugin::GlobusMark& mark = layer.layer.marks[m];
            bool wanted = (!mark.id.empty() && out.marks.count(layer.plugin) == 0) || (!mark.tip.empty() && out.tip.empty());
            if (!wanted || !ragtime::plugin::markHit(mark, drawn[l][m], p)) continue;
            if (!mark.id.empty() && out.marks.count(layer.plugin) == 0)
                out.marks[layer.plugin] = {layer.layer.id, mark.id};
            if (!mark.tip.empty() && out.tip.empty()) out.tip = mark.tip;
        }
    }
    return true;
}

void GlobusView::hoverChanged()
{
    Pointer here;
    bool on = pointerIn_ && pointerAt(pointerAt_, nullptr, here);
    if (!on) here = Pointer();
    std::string key = on ? ragtime::plugin::hoverKey(here.spot) : "off";
    for (const auto& m : here.marks) key += "\x1e" + m.first + "\x1f" + m.second.first + "\x1f" + m.second.second;
    if (here.tip != tipShown_) Refresh();
    if (key == hoverKey_) return;
    hoverKey_ = key;
    if (onHover_) onHover_(here);
}

const std::vector<std::vector<ragtime::plugin::MarkOnScreen>>& GlobusView::marksOnScreen(const View& view)
{
    if (!drawnFresh_ || !sameView(view, drawnView_) || window_.width != drawnWindow_.width
        || window_.height != drawnWindow_.height)
    {
        drawn_.clear();
        for (const PluginLayer& layer : layers_)
        {
            std::vector<ragtime::plugin::MarkOnScreen> marks;
            marks.reserve(layer.layer.marks.size());
            for (const ragtime::plugin::GlobusMark& mark : layer.layer.marks)
                marks.push_back(ragtime::plugin::markOnScreen(mark, view, window_));
            drawn_.push_back(std::move(marks));
        }
        drawnView_ = view;
        drawnWindow_ = window_;
        drawnFresh_ = true;
    }
    return drawn_;
}

void GlobusView::drawPluginLayers(wxGraphicsContext* gc, const View& view)
{
    if (layers_.empty()) return;
    const auto& drawn = marksOnScreen(view);
    wxFont small = GetFont();
    small.SetFractionalPointSize(small.GetFractionalPointSize() * 0.9);
    for (size_t l = 0; l < layers_.size(); l++)
    {
        const PluginLayer& layer = layers_[l];
        for (size_t m = 0; m < layer.layer.marks.size(); m++)
        {
            const ragtime::plugin::GlobusMark& mark = layer.layer.marks[m];
            const ragtime::plugin::MarkOnScreen& on = drawn[l][m];
            if (!mark.fill.none && !on.fills.empty())
            {
                wxGraphicsPath fill = gc->CreatePath();
                for (const Outline& outline : on.fills)
                {
                    fill.MoveToPoint(at(outline.front()));
                    for (size_t i = 1; i < outline.size(); i++) fill.AddLineToPoint(at(outline[i]));
                    fill.CloseSubpath();
                }
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->SetBrush(wxBrush(colourOf(mark.fill, FILL_SHARE)));
                gc->FillPath(fill, wxWINDING_RULE);
            }
            wxColour colour = colourOf(mark.colour);
            if (!on.lines.empty() && !mark.colour.none)
            {
                wxGraphicsPenInfo pen(colour, mark.width);
                pen.Join(wxJOIN_ROUND).Cap(mark.dash ? wxCAP_BUTT : wxCAP_ROUND);
                if (mark.dash) pen.Style(wxPENSTYLE_SHORT_DASH);
                wxGraphicsPath path = gc->CreatePath();
                addLines(path, on.lines);
                gc->SetPen(gc->CreatePen(pen));
                gc->StrokePath(path);
            }
            if (on.dot)
            {
                drawDot(gc, at(*on.dot), colour, mark.size / 2.0);
                if (!mark.label.empty())
                {
                    gc->SetFont(small, wxColour(0x14, 0x30, 0x68));
                    wxString label = wxString::FromUTF8(mark.label.c_str());
                    double w = 0.0, h = 0.0;
                    gc->GetTextExtent(label, &w, &h);
                    double x = on.dot->x + mark.size / 2.0 + LABEL_GAP;
                    // Off the right of the window, it goes on the left.
                    if (x + w > window_.width) x = on.dot->x - mark.size / 2.0 - LABEL_GAP - w;
                    gc->DrawText(label, x, on.dot->y - h / 2.0);
                }
            }
        }
    }
}

void GlobusView::drawTip(wxGraphicsContext* gc)
{
    Pointer here;
    bool on = pointerIn_ && !roller_.held() && pointerAt(pointerAt_, nullptr, here);
    tipShown_ = on ? here.tip : std::string();
    if (tipShown_.empty()) return;
    wxColour text = wxSystemSettings::GetColour(wxSYS_COLOUR_INFOTEXT);
    wxColour back = wxSystemSettings::GetColour(wxSYS_COLOUR_INFOBK);
    gc->SetFont(GetFont(), text);
    wxString label = wxString::FromUTF8(tipShown_.c_str());
    double w = 0.0, h = 0.0;
    gc->GetTextExtent(label, &w, &h);
    // Above the pointer, kept inside the window.
    double x = std::clamp((double)pointerAt_.x - w / 2.0, HOVER_MARGIN + HOVER_PAD,
                          std::max(HOVER_MARGIN + HOVER_PAD, window_.width - HOVER_MARGIN - HOVER_PAD - w));
    double y = pointerAt_.y - 18.0 - h;
    if (y < HOVER_MARGIN + HOVER_PAD) y = pointerAt_.y + 22.0;
    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(wxColour(text.Red(), text.Green(), text.Blue(), 90), 1.0)));
    gc->SetBrush(wxBrush(wxColour(back.Red(), back.Green(), back.Blue(), 235)));
    gc->DrawRoundedRectangle(x - HOVER_PAD, y - HOVER_PAD, w + 2.0 * HOVER_PAD, h + 2.0 * HOVER_PAD, 3.0);
    gc->DrawText(label, x, y);
}

std::string GlobusView::hovered() const
{
    if (!pointerIn_) return "";
    Vec3 earth;
    if (!fromScreen(roller_.view(), window_, Point{(double)pointerAt_.x, (double)pointerAt_.y}, earth)) return "";
    return locatorOf(toLatLon(earth));
}

void GlobusView::drawHovered(wxGraphicsContext* gc, const std::string& locator)
{
    hoveredShown_ = locator;
    if (locator.empty()) return;
    wxColour text = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT);
    wxColour back = GetParent()->GetBackgroundColour();
    gc->SetFont(GetFont(), text);
    wxString label = wxString::FromUTF8(locator.c_str());
    double w = 0.0, h = 0.0;
    gc->GetTextExtent(label, &w, &h);
    double x = window_.width - HOVER_MARGIN - HOVER_PAD - w;
    double y = window_.height - HOVER_MARGIN - HOVER_PAD - h;
    gc->SetPen(*wxTRANSPARENT_PEN);
    gc->SetBrush(wxBrush(wxColour(back.Red(), back.Green(), back.Blue(), 210)));
    gc->DrawRoundedRectangle(x - HOVER_PAD, y - HOVER_PAD, w + 2.0 * HOVER_PAD, h + 2.0 * HOVER_PAD, 3.0);
    gc->DrawText(label, x, y);
}

const wxBitmap& GlobusView::lighting(const View& view, double scale)
{
    if (lightingBitmap_.IsOk() && sameView(view, lightingView_) && scale == lightingScale_
        && sun_.lat == lightingSun_.lat && sun_.lon == lightingSun_.lon && window_.width == lightingWindow_.width
        && window_.height == lightingWindow_.height)
    {
        return lightingBitmap_;
    }
    lightOverlay(view, window_, sun_, scale, overlay_);
    lightingView_ = view;
    lightingScale_ = scale;
    lightingSun_ = sun_;
    lightingWindow_ = window_;
    if (overlay_.width <= 0 || overlay_.height <= 0)
    {
        lightingBitmap_ = wxBitmap();
        return lightingBitmap_;
    }
    // wxImage takes the rows of bytes over and frees them itself.
    unsigned char* rgb = (unsigned char*)malloc(overlay_.rgb.size());
    unsigned char* alpha = (unsigned char*)malloc(overlay_.alpha.size());
    std::copy(overlay_.rgb.begin(), overlay_.rgb.end(), rgb);
    std::copy(overlay_.alpha.begin(), overlay_.alpha.end(), alpha);
    wxImage image(overlay_.width, overlay_.height, rgb, alpha, false);
    lightingBitmap_ = wxBitmap(image);
    return lightingBitmap_;
}

void GlobusView::OnPaint(wxPaintEvent&)
{
    wxAutoBufferedPaintDC dc(this);
    dc.SetBackground(wxBrush(GetParent()->GetBackgroundColour()));
    dc.Clear();
    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
    if (!gc || window_.width <= 0 || window_.height <= 0) return;

    const View view = roller_.view();
    const double cx = window_.width / 2.0;
    const double cy = window_.height / 2.0;
    const double radius = view.radius;

    // The sea, then all the land in one go, so where two countries meet
    // there is no seam, then the lakes.
    gc->SetPen(*wxTRANSPARENT_PEN);
    gc->SetBrush(wxBrush(OCEAN));
    gc->DrawEllipse(cx - radius, cy - radius, 2.0 * radius, 2.0 * radius);
    wxGraphicsPath land = gc->CreatePath();
    for (const Outline& outline : landOutlines(view, window_))
    {
        land.MoveToPoint(at(outline.front()));
        for (size_t i = 1; i < outline.size(); i++) land.AddLineToPoint(at(outline[i]));
        land.CloseSubpath();
    }
    gc->SetBrush(wxBrush(LAND));
    gc->FillPath(land, wxWINDING_RULE);

    // The big lakes, which the land fills in, back in the sea's colour.
    wxGraphicsPath water = gc->CreatePath();
    for (const Outline& outline : lakeOutlines(view, window_))
    {
        water.MoveToPoint(at(outline.front()));
        for (size_t i = 1; i < outline.size(); i++) water.AddLineToPoint(at(outline[i]));
        water.CloseSubpath();
    }
    gc->SetBrush(wxBrush(OCEAN));
    gc->FillPath(water, wxWINDING_RULE);

    // The sunlight over both, then the lines, which stay crisp at night.
    const wxBitmap& light = lighting(view, GetContentScaleFactor());
    if (light.IsOk()) gc->DrawBitmap(light, 0.0, 0.0, window_.width, window_.height);

    stroke(gc.get(), graticule(view, window_, 30), GRATICULE, GRATICULE_WIDTH);
    stroke(gc.get(), admin1Lines(view, window_), ADMIN1, ADMIN1_WIDTH);
    stroke(gc.get(), borderLines(view, window_), BORDER, BORDER_WIDTH);
    stroke(gc.get(), coastLines(view, window_), COAST, COAST_WIDTH);
    // The lake shores last, over the ends of the borders that meet them.
    stroke(gc.get(), lakeShores(view, window_), ADMIN1, ADMIN1_WIDTH);

    // The plugins' layers over the land, under the path and the dots.
    drawPluginLayers(gc.get(), view);

    const Vec3 home = toVector(homeAt_);
    const Vec3 station = toVector(stationAt_);
    if (showsPath() && pathDrawn_ > 0.0)
    {
        // The near side of the path, as far as it has curled out so far.
        std::vector<Vec3> path = greatCircle(home, station, PATH_SEGMENTS);
        double reach = eased(pathDrawn_) * PATH_SEGMENTS;
        std::vector<std::vector<wxPoint2DDouble>> runs(1);
        for (int i = 0; i <= PATH_SEGMENTS; i++)
        {
            Vec3 p = path[(size_t)i];
            if (i > reach)
            {
                // The last piece, part of a segment.
                double f = reach - std::floor(reach);
                const Vec3& a = path[(size_t)i - 1];
                const Vec3& b = path[(size_t)i];
                p = Vec3{a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f, a.z + (b.z - a.z) * f};
            }
            if (toView(view.attitude, p).z > 0.0) runs.back().push_back(at(onScreen(view, window_, p)));
            else if (!runs.back().empty()) runs.emplace_back();
            if (i > reach) break;
        }
        wxColour red = PATH;
        if (!stationCurrent_) red = wxColour(red.Red(), red.Green(), red.Blue(), 150);
        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(red, PATH_WIDTH).Cap(wxCAP_ROUND).Join(wxJOIN_ROUND)));
        for (const auto& run : runs)
        {
            if (run.size() >= 2) gc->StrokeLines(run.size(), run.data());
        }
    }

    // The other stations, then the station picked and home on top.
    for (const Placed& dot : dots_)
    {
        Vec3 v = toVector(dot.at);
        if (toView(view.attitude, v).z <= 0.0) continue;
        wxColour red = STATION;
        if (!dot.current) red = wxColour(red.Red(), red.Green(), red.Blue(), STALE_ALPHA);
        drawDot(gc.get(), at(onScreen(view, window_, v)), red, DOT_RADIUS);
    }
    if (haveStation_ && toView(view.attitude, station).z > 0.0 && !blink_)
    {
        wxColour red = STATION;
        if (!stationCurrent_) red = wxColour(red.Red(), red.Green(), red.Blue(), 170);
        drawDot(gc.get(), at(onScreen(view, window_, station)), red, END_RADIUS);
    }
    if (haveHome_ && toView(view.attitude, home).z > 0.0)
    {
        drawDot(gc.get(), at(onScreen(view, window_, home)), HOME, END_RADIUS);
    }
    // The station picked in Recent work over everything, home included
    // when it is in our own square.
    if (haveStation_ && blink_ && toView(view.attitude, station).z > 0.0)
    {
        drawBlink(gc.get(), at(onScreen(view, window_, station)), blinkLit_);
    }

    drawHovered(gc.get(), hovered());
    drawTip(gc.get());
}
