#include "theme/elevation.hpp"

#include "theme/calm_theme.hpp"

#include <wx/dcclient.h>
#include <wx/graphics.h>
#include <wx/image.h>
#include <wx/scrolwin.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <unordered_set>

namespace openui::wx::detail {
namespace {

// One CSS box-shadow: offset down, blur radius and spread in pixels, and black's opacity.
struct Layer {
    double y;
    double blur;
    double spread;
    double alpha;
};

// Upstream's tokens, light then dark:
//   shadow-s: 0 1px 3px -2px, 0 2px 5px -2px at 2% and 4%, or 6% and 10% in the dark
//   shadow-m: 0 4px 6px -2px, 0 2px 2px -2px at 2.5% and 5%, or 8% and 12% in the dark
std::array<Layer, 2> layers(Shadow shadow, bool dark) {
    if (shadow == Shadow::s) return {{{1, 3, -2, dark ? 0.06 : 0.02}, {2, 5, -2, dark ? 0.10 : 0.04}}};
    return {{{4, 6, -2, dark ? 0.08 : 0.025}, {2, 2, -2, dark ? 0.12 : 0.05}}};
}

// The signed distance from a point to a rounded rectangle centred on the origin with the
// given half extents: negative inside.
double rounded_distance(double x, double y, double half_x, double half_y, double radius) {
    const double qx = std::abs(x) - (half_x - radius);
    const double qy = std::abs(y) - (half_y - radius);
    const double outside = std::hypot(std::max(qx, 0.0), std::max(qy, 0.0));
    return outside + std::min(std::max(qx, qy), 0.0) - radius;
}

wxImage blurred_shadow(wxSize surface, double radius, Shadow shadow, bool dark, double scale, int margin) {
    const int width = surface.x + 2 * margin;
    const int height = surface.y + 2 * margin;
    wxImage image(width, height);
    image.InitAlpha();
    unsigned char* rgb = image.GetData();
    std::fill(rgb, rgb + static_cast<std::ptrdiff_t>(width) * height * 3, 0);
    unsigned char* alpha = image.GetAlpha();
    std::fill(alpha, alpha + static_cast<std::ptrdiff_t>(width) * height, 0);
    const auto stack = layers(shadow, dark);
    // The surface covers the shadow beneath it, so only a band around its edge is worked out.
    const int inset = static_cast<int>(std::ceil(radius)) + 2;
    for (int row = 0; row < height; ++row) {
        const bool beneath = row >= margin + inset && row < margin + surface.y - inset;
        for (int column = 0; column < width; ++column) {
            if (beneath && column == margin + inset) column = std::max(column, margin + surface.x - inset);
            if (column >= width) break;
            // Pixel centres, relative to the surface's centre.
            const double x = column + 0.5 - margin - surface.x / 2.0;
            const double y = row + 0.5 - margin - surface.y / 2.0;
            double clear = 1;
            for (const auto& layer : stack) {
                const double spread = layer.spread * scale;
                const double half_x = std::max(0.0, surface.x / 2.0 + spread);
                const double half_y = std::max(0.0, surface.y / 2.0 + spread);
                const double corner = std::clamp(radius + spread, 0.0, std::min(half_x, half_y));
                const double distance = rounded_distance(x, y - layer.y * scale, half_x, half_y, corner);
                // A CSS blur is a Gaussian with a deviation of half the blur radius.
                const double deviation = layer.blur * scale / 2;
                const double cover = deviation > 0 ? 0.5 * std::erfc(distance / (deviation * std::sqrt(2.0)))
                                                   : (distance < 0 ? 1.0 : 0.0);
                clear *= 1 - layer.alpha * cover;
            }
            alpha[static_cast<std::ptrdiff_t>(row) * width + column] =
                static_cast<unsigned char>(std::lround((1 - clear) * 255));
        }
    }
    return image;
}

// A window's bounds in its parent's client coordinates.
wxRect bounds_in_parent(const wxWindow& window) { return window.GetRect(); }

// Windows, other than elevated ones, that let what lies inside them show past their bounds.
std::unordered_set<const wxWindow*>& open_windows() {
    static std::unordered_set<const wxWindow*> windows;
    return windows;
}

bool open(const wxWindow& window) { return dynamic_cast<const Elevated*>(&window) || open_windows().count(&window); }

// Whether a window cuts off what lies inside it: one that scrolls, as upstream's scrolling
// tracks do once they overflow.
bool clips(const wxWindow& window) {
    if (!dynamic_cast<const wxScrollHelperBase*>(&window)) return false;
    const auto inside = window.GetVirtualSize();
    const auto client = window.GetClientSize();
    return inside.x > client.x || inside.y > client.y;
}

void paint_within(wxWindow& container, const wxWindow& window, wxPoint offset, wxRect clip,
                  wxGraphicsContext& gc, int reach) {
    const auto origin = offset + window.GetClientAreaOrigin();
    for (auto* child : window.GetChildren()) {
        if (!child->IsShown() || child->IsTopLevel()) continue;
        const wxRect bounds(origin + child->GetPosition(), child->GetSize());
        if (!clip.Intersects(wxRect(bounds).Inflate(reach))) continue;
        if (auto* elevated = dynamic_cast<Elevated*>(child)) {
            gc.PushState();
            gc.Clip(clip.x, clip.y, clip.width, clip.height);
            elevated->paint_outside(gc, wxRect2DDouble(bounds.x, bounds.y, bounds.width, bounds.height));
            gc.PopState();
        }
        // What lies inside an open window may show past it too, as a card inside a stack.
        if (!open(*child)) continue;
        auto inner = clip;
        if (clips(*child)) inner.Intersect(bounds);
        if (!inner.IsEmpty()) paint_within(container, *child, bounds.GetPosition(), inner, gc, reach);
    }
}

} // namespace

int outside_reach(const wxWindow& window) { return window.FromDIP(8); }

void ShadowPainter::paint(wxGraphicsContext& gc, const wxRect2DDouble& surface, double radius, Shadow shadow,
                          const CalmPalette& palette, const wxWindow& window) {
    if (shadow == Shadow::none || surface.m_width <= 0 || surface.m_height <= 0) return;
    const wxSize size(static_cast<int>(std::lround(surface.m_width)), static_cast<int>(std::lround(surface.m_height)));
    if (!bitmap_.IsOk() || size != size_ || radius != radius_ || shadow != shadow_ || palette.dark != dark_) {
        size_ = size;
        radius_ = radius;
        shadow_ = shadow;
        dark_ = palette.dark;
        margin_ = outside_reach(window);
        bitmap_ = wxBitmap(blurred_shadow(size, radius, shadow, palette.dark, window.FromDIP(100) / 100.0, margin_));
    }
    gc.DrawBitmap(bitmap_, surface.m_x - margin_, surface.m_y - margin_, bitmap_.GetWidth(), bitmap_.GetHeight());
}

void refresh_outside(wxWindow& window, const wxRect& bounds) {
    auto area = wxRect(bounds).Inflate(outside_reach(window));
    for (auto* container = window.GetParent(); container && !container->IsTopLevel();
         container = container->GetParent()) {
        if (container->IsBeingDeleted()) return;
        const wxRect client(container->GetClientSize());
        container->RefreshRect(wxRect(area).Intersect(client), false);
        // Past a container that holds all of it, or that keeps its content inside, none shows.
        if (client.Contains(area) || !open(*container) || clips(*container)) return;
        area.Offset(container->GetPosition() + container->GetClientAreaOrigin());
    }
}

void refresh_outside(wxWindow& window) { refresh_outside(window, bounds_in_parent(window)); }

void follow_outside(wxWindow& window) {
    auto last = std::make_shared<wxRect>();
    const auto moved = [&window, last](auto& event) {
        if (!last->IsEmpty()) refresh_outside(window, *last);
        *last = window.IsShown() ? bounds_in_parent(window) : wxRect();
        if (!last->IsEmpty()) refresh_outside(window, *last);
        event.Skip();
    };
    window.Bind(wxEVT_MOVE, [moved](wxMoveEvent& event) { moved(event); });
    window.Bind(wxEVT_SIZE, [moved](wxSizeEvent& event) { moved(event); });
    window.Bind(wxEVT_SHOW, [moved](wxShowEvent& event) { moved(event); });
}

void open_outside(wxWindow& window) {
    open_windows().insert(&window);
    window.Bind(wxEVT_DESTROY, [&window](wxWindowDestroyEvent& event) {
        if (event.GetEventObject() == &window) open_windows().erase(&window);
        event.Skip();
    });
}

void paint_outside_beneath(wxWindow& container) {
    open_outside(container);
    container.SetBackgroundStyle(wxBG_STYLE_PAINT);
    container.Bind(wxEVT_PAINT, [&container](wxPaintEvent&) {
        wxPaintDC dc(&container);
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.SetBrush(wxBrush(container.GetBackgroundColour()));
        dc.DrawRectangle(wxRect(container.GetClientSize()));
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (gc) paint_elevated_within(container, *gc);
    });
}

void paint_elevated_within(wxWindow& container, wxGraphicsContext& gc) {
    paint_within(container, container, -container.GetClientAreaOrigin(), wxRect(container.GetClientSize()), gc,
                 outside_reach(container));
}

} // namespace openui::wx::detail
