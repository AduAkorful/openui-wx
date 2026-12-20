#include "controls/range_slider.hpp"

#include "platform/gtk_accessibility.hpp"
#include "theme/calm_theme.hpp"

#include <wx/dcclient.h>
#include <wx/graphics.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace openui::wx::detail {

namespace {

constexpr int thumb_dip = 18;
constexpr int track_dip = 4;

} // namespace

RangeSlider::RangeSlider(wxWindow* parent)
    : wxControl(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE | wxWANTS_CHARS) {
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetBackgroundColour(parent->GetBackgroundColour());
    Bind(wxEVT_PAINT, [this](wxPaintEvent&) { paint(); });
    Bind(wxEVT_LEFT_DOWN, &RangeSlider::press, this);
    Bind(wxEVT_MOTION, &RangeSlider::drag, this);
    Bind(wxEVT_LEFT_UP, [this](wxMouseEvent&) {
        dragging_ = false;
        if (HasCapture()) ReleaseMouse();
    });
    Bind(wxEVT_MOUSE_CAPTURE_LOST, [this](wxMouseCaptureLostEvent&) { dragging_ = false; });
    Bind(wxEVT_KEY_DOWN, &RangeSlider::key, this);
    Bind(wxEVT_SET_FOCUS, [this](wxFocusEvent& event) {
        // Tabbing in from before starts at the lower thumb, Shift+Tab from after at the upper.
        upper_active_ = wxGetKeyState(WXK_SHIFT) && event.GetWindow() != nullptr;
        Refresh();
    });
    Bind(wxEVT_KILL_FOCUS, [this](wxFocusEvent&) { Refresh(); });
    Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
        Refresh();
        event.Skip();
    });
}

wxSize RangeSlider::DoGetBestClientSize() const { return FromDIP(wxSize(200, thumb_dip + 10)); }

bool RangeSlider::update(int steps, int low, int high, const wxString& name, const wxString& value) {
    steps = std::max(1, steps);
    low = std::clamp(low, 0, steps);
    high = std::clamp(high, low, steps);
    if (steps == steps_ && low == low_ && high == high_ && name == name_ && value == value_) return false;
    steps_ = steps;
    low_ = low;
    high_ = high;
    name_ = name;
    value_ = value;
    SetToolTip(name + ": " + value);
    announce();
    Refresh();
    return true;
}

void RangeSlider::set_accessible_label(const wxString& label) {
    if (label == label_) return;
    label_ = label;
    announce();
}

void RangeSlider::announce() {
    const auto help = (label_.empty() ? name_ : label_) + ": " + value_;
    SetLabel(help);
#if defined(__linux__) && defined(__WXGTK3__)
    set_gtk_accessible_name(GetHandle(), help);
    // Both thumbs share one keyboard stop, so the whole control is the slider.
    const auto& atk = GtkAccessibility::get();
    atk.set_role(GetHandle(), atk.role("slider"));
#endif
}

double RangeSlider::x_of(int tick) const {
    const double radius = FromDIP(thumb_dip) / 2.0;
    const double width = std::max(1.0, GetClientSize().x - 2 * radius);
    return radius + width * tick / steps_;
}

int RangeSlider::tick_at(int x) const {
    const double radius = FromDIP(thumb_dip) / 2.0;
    const double width = std::max(1.0, GetClientSize().x - 2 * radius);
    return std::clamp(static_cast<int>(std::lround((x - radius) / width * steps_)), 0, steps_);
}

void RangeSlider::move(bool upper, int tick) {
    // A thumb stops at the other one rather than passing it.
    const int low = upper ? low_ : std::clamp(tick, 0, high_);
    const int high = upper ? std::clamp(tick, low_, steps_) : high_;
    upper_active_ = upper;
    if (low == low_ && high == high_) {
        Refresh();
        return;
    }
    low_ = low;
    high_ = high;
    Refresh();
    if (on_change_) on_change_(low_, high_);
}

void RangeSlider::press(wxMouseEvent& event) {
    if (!IsEnabled()) return;
    SetFocus();
    const int tick = tick_at(event.GetX());
    const double to_low = std::abs(event.GetX() - x_of(low_));
    const double to_high = std::abs(event.GetX() - x_of(high_));
    // When the thumbs meet, the side the pointer is on decides which one moves.
    const bool upper = to_high < to_low || (to_high == to_low && tick > high_) ||
                       (low_ == high_ && event.GetX() > x_of(high_));
    dragging_ = true;
    if (!HasCapture()) CaptureMouse();
    move(upper, tick);
}

void RangeSlider::drag(wxMouseEvent& event) {
    if (dragging_ && event.LeftIsDown()) move(upper_active_, tick_at(event.GetX()));
}

void RangeSlider::key(wxKeyEvent& event) {
    if (!IsEnabled()) {
        event.Skip();
        return;
    }
    const int current = upper_active_ ? high_ : low_;
    const int page = std::max(1, steps_ / 10);
    switch (event.GetKeyCode()) {
    case WXK_TAB:
        if (!event.ShiftDown() && !upper_active_) {
            upper_active_ = true;
            Refresh();
        } else if (event.ShiftDown() && upper_active_) {
            upper_active_ = false;
            Refresh();
        } else {
            Navigate(event.ShiftDown() ? wxNavigationKeyEvent::IsBackward : wxNavigationKeyEvent::IsForward);
        }
        return;
    case WXK_LEFT:
    case WXK_DOWN: move(upper_active_, current - 1); return;
    case WXK_RIGHT:
    case WXK_UP: move(upper_active_, current + 1); return;
    case WXK_PAGEDOWN: move(upper_active_, current - page); return;
    case WXK_PAGEUP: move(upper_active_, current + page); return;
    case WXK_HOME: move(upper_active_, 0); return;
    case WXK_END: move(upper_active_, steps_); return;
    default: event.Skip();
    }
}

void RangeSlider::paint() {
    wxPaintDC dc(this);
    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
    if (!gc) return;
    const auto palette = calm_palette();
    const auto size = GetClientSize();
    gc->SetPen(*wxTRANSPARENT_PEN);
    gc->SetBrush(wxBrush(GetBackgroundColour()));
    gc->DrawRectangle(0, 0, size.x, size.y);

    const double middle = size.y / 2.0;
    const double track = FromDIP(track_dip);
    const double radius = FromDIP(thumb_dip) / 2.0;
    const auto accent = IsEnabled() ? palette.accent : mix(palette.line, palette.sub, 0.4);
    paint_rounded(*gc, {radius, middle - track / 2, size.x - 2 * radius, track}, track / 2, palette.line);
    const double from = x_of(low_), to = x_of(high_);
    paint_rounded(*gc, {from, middle - track / 2, to - from, track}, track / 2, accent);

    const bool focused = HasFocus();
    for (const bool upper : {false, true}) {
        const double x = upper ? to : from;
        if (focused && upper == upper_active_) {
            // The focus ring marks which thumb the keyboard moves.
            gc->SetBrush(wxBrush(with_alpha(palette.accent, 0.28)));
            gc->DrawEllipse(x - radius - FromDIP(4), middle - radius - FromDIP(4), 2 * radius + FromDIP(8),
                            2 * radius + FromDIP(8));
        }
        // Solid white with a soft edge, like the thumb GTK draws for a single-value slider.
        gc->SetBrush(wxBrush(with_alpha(*wxBLACK, 0.18)));
        gc->DrawEllipse(x - radius, middle - radius + FromDIP(1), 2 * radius, 2 * radius);
        gc->SetBrush(wxBrush(IsEnabled() ? *wxWHITE : mix(*wxWHITE, palette.line, 0.5)));
        gc->DrawEllipse(x - radius, middle - radius, 2 * radius, 2 * radius);
    }
}

} // namespace openui::wx::detail
