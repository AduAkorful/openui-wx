#include "surface.hpp"

#include "controls/markdown_control.hpp"
#include "theme/calm_theme.hpp"
#include "theme/elevation.hpp"

#include <wx/dcclient.h>
#include <wx/brush.h>
#include <wx/graphics.h>
#include <wx/pen.h>
#include <wx/statbmp.h>
#include <wx/statline.h>
#include <wx/stattext.h>
#include <wx/toplevel.h>

#include <memory>

#if defined(__linux__) && defined(__WXGTK3__)
#include "platform/gtk_accessibility.hpp"

#include <dlfcn.h>
#endif

namespace openui::wx::detail {

namespace {

#if defined(__linux__) && defined(__WXGTK3__)
// GTK and ATK come with wxGTK; resolve them at run time so the SDK builds with wx headers only.
template <class Function> Function gtk(const char* name) {
    return reinterpret_cast<Function>(dlsym(RTLD_DEFAULT, name));
}

constexpr int tab_forward = 0;
constexpr int tab_backward = 1;
#endif

// Controls inside a surface keep their own clicks: buttons, inputs, links and nested
// clickable surfaces. Text, pictures and drawn panels pass theirs to the surface.
bool interactive(const wxWindow& window) {
    if (const auto* surface = dynamic_cast<const ClickSurface*>(&window)) return surface->clickable();
    if (const auto* label = dynamic_cast<const MarkdownLabel*>(&window)) return label->has_links();
    if (wxDynamicCast(&window, wxStaticText) || wxDynamicCast(&window, wxStaticBitmap)
        || wxDynamicCast(&window, wxStaticLine)) {
        return false;
    }
    return wxDynamicCast(&window, wxControl) != nullptr;
}

} // namespace

ClickSurface::ClickSurface(wxWindow* parent) : wxPanel(parent) {
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    Bind(wxEVT_PAINT, [this](wxPaintEvent&) {
        wxPaintDC dc(this);
        const auto outside = GetParent() ? GetParent()->GetBackgroundColour() : calm_palette().surface;
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.SetBrush(wxBrush(outside));
        dc.DrawRectangle(wxRect(GetClientSize()));
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        // Hairlines are placed on pixel centres already; the context must not shift them again.
        gc->DisableOffset();
        paint(*gc, calm_palette());
    });
    Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
        Refresh(false);
        event.Skip();
    });
    Bind(wxEVT_SET_FOCUS, [this](wxFocusEvent& event) {
        repaint();
        event.Skip();
    });
    Bind(wxEVT_KILL_FOCUS, [this](wxFocusEvent& event) {
        repaint();
        event.Skip();
    });
    Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& event) {
        const auto key = event.GetKeyCode();
        const bool activates = key == WXK_RETURN || key == WXK_NUMPAD_ENTER || key == WXK_SPACE;
        if (activates && focused() && !event.HasAnyModifiers()) {
            activate();
            return;
        }
        event.Skip();
    });
    Bind(wxEVT_LEFT_DOWN, &ClickSurface::on_press, this);
    Bind(wxEVT_LEFT_DCLICK, &ClickSurface::on_press, this);
    Bind(wxEVT_LEFT_UP, &ClickSurface::on_release, this);
    Bind(wxEVT_ENTER_WINDOW, &ClickSurface::on_hover, this);
    Bind(wxEVT_LEAVE_WINDOW, &ClickSurface::on_hover, this);
#if defined(__linux__) && defined(__WXGTK3__)
    using Connect = unsigned long (*)(void*, const char*, void*, void*, void*, int);
    if (const auto connect = gtk<Connect>("g_signal_connect_data")) {
        focus_handler_ = connect(GetHandle(), "focus", reinterpret_cast<void*>(&ClickSurface::on_gtk_focus), this,
                                 nullptr, 0);
    }
#endif
    SetCanFocus(false);
}

ClickSurface::~ClickSurface() {
    // Adopted content reports its destruction to this surface, so it goes while the surface's
    // members still exist rather than in wxWindow's destructor after them.
    DestroyChildren();
#if defined(__linux__) && defined(__WXGTK3__)
    using Disconnect = void (*)(void*, unsigned long);
    if (focus_handler_) {
        if (const auto disconnect = gtk<Disconnect>("g_signal_handler_disconnect")) {
            disconnect(GetHandle(), focus_handler_);
        }
    }
#endif
}

bool ClickSurface::set_action(bool clickable, bool enabled, const wxString& name) {
    if (clickable_ == clickable && enabled_ == enabled && name_ == name) return false;
    const bool was_focused = focused();
    clickable_ = clickable;
    enabled_ = enabled;
    name_ = name;
    hovered_ = hovered_ && GetScreenRect().Contains(wxGetMousePosition());
    SetCanFocus(can_activate());
    apply_cursor();
    if (was_focused && !can_activate()) release_focus();
#if defined(__linux__) && defined(__WXGTK3__)
    const auto& atk = GtkAccessibility::get();
    if (default_role_ < 0) default_role_ = atk.current_role(GetHandle());
    atk.set_role(GetHandle(), clickable && atk.button_role() ? atk.button_role() : default_role_);
    set_gtk_accessible_name(GetHandle(), clickable ? name : wxString());
#endif
    repaint();
    return true;
}

void ClickSurface::adopt(wxWindow& content) {
    if (&content == this || !adopted_.insert(&content).second) return;
    content.Bind(wxEVT_DESTROY, [this, window = &content](wxWindowDestroyEvent& event) {
        if (event.GetEventObject() == window) adopted_.erase(window);
        event.Skip();
    });
    content.Bind(wxEVT_LEFT_DOWN, &ClickSurface::on_press, this);
    content.Bind(wxEVT_LEFT_DCLICK, &ClickSurface::on_press, this);
    content.Bind(wxEVT_LEFT_UP, &ClickSurface::on_release, this);
    content.Bind(wxEVT_ENTER_WINDOW, &ClickSurface::on_hover, this);
    content.Bind(wxEVT_LEAVE_WINDOW, &ClickSurface::on_hover, this);
    if (clickable_ && !interactive(content)) content.SetCursor(wxCursor(wxCURSOR_HAND));
    keep_text(content);
    for (auto* child : content.GetChildren()) adopt(*child);
}

bool ClickSurface::focused() const { return wxWindow::FindFocus() == this; }

void ClickSurface::release_focus() {
    // A surface that loses its action hands keyboard focus on rather than trapping it, and
    // when nothing follows it lets focus go, as a browser blurs an element that stops being
    // focusable.
    Navigate();
#if defined(__linux__) && defined(__WXGTK3__)
    using SetFocus = void (*)(void*, void*);
    static const auto set_focus = gtk<SetFocus>("gtk_window_set_focus");
    auto* top = wxGetTopLevelParent(this);
    if (focused() && set_focus && top && top->GetHandle()) set_focus(top->GetHandle(), nullptr);
#endif
}

void ClickSurface::SetCanFocus(bool) {
    // wxWidgets clears this whenever a focusable control is added inside the panel, but the
    // surface keeps its own place in the focus chain ahead of those controls.
    wxPanel::SetCanFocus(can_activate());
}

void ClickSurface::SetFocus() {
    if (can_activate()) SetFocusIgnoringChildren();
    else wxPanel::SetFocus();
}

bool ClickSurface::owns(const wxWindow& source) const {
    // The click belongs to this surface unless a control between it and the surface keeps it.
    for (const auto* window = &source; window && window != this; window = window->GetParent()) {
        if (interactive(*window)) return false;
    }
    return true;
}

void ClickSurface::on_press(wxMouseEvent& event) {
    event.Skip();
    const auto* source = dynamic_cast<wxWindow*>(event.GetEventObject());
    pressed_ = can_activate() && source && owns(*source);
}

void ClickSurface::on_release(wxMouseEvent& event) {
    event.Skip();
    const auto* source = dynamic_cast<wxWindow*>(event.GetEventObject());
    const bool pressed = pressed_;
    pressed_ = false;
    // Like a native button, a press that is dragged off the surface does nothing.
    if (pressed && source && owns(*source) && GetScreenRect().Contains(wxGetMousePosition())) activate();
}

void ClickSurface::on_hover(wxMouseEvent& event) {
    event.Skip();
    // Moving between the surface and its content leaves one window for another inside it.
    set_hovered(event.GetEventType() == wxEVT_ENTER_WINDOW || GetScreenRect().Contains(wxGetMousePosition()));
}

void ClickSurface::set_hovered(bool hovered) {
    if (hovered_ == hovered) return;
    hovered_ = hovered;
    if (can_activate()) repaint();
}

void ClickSurface::repaint() {
    Refresh(false);
    // A shadow or focus outline past the surface is painted by the containers behind it.
    if (dynamic_cast<Elevated*>(this)) refresh_outside(*this);
}

void ClickSurface::activate() {
    if (can_activate() && on_click_) on_click_();
}

void ClickSurface::apply_cursor() {
    const wxCursor cursor = can_activate() ? wxCursor(wxCURSOR_HAND) : wxNullCursor;
    SetCursor(cursor);
    for (auto* window : adopted_) {
        if (!interactive(*window)) window->SetCursor(cursor);
        keep_text(*window);
    }
}

void ClickSurface::keep_text(wxWindow& window) const {
    // A clickable surface is one control, as a link or button is in a browser: its text takes
    // no selection, so a press on it runs the action. Text inside links keeps its own.
    if (auto* label = dynamic_cast<WrapLabel*>(&window)) {
        const auto* text = dynamic_cast<MarkdownLabel*>(label);
        label->set_selectable(!can_activate() || (text && text->has_links()));
    }
}

#if defined(__linux__) && defined(__WXGTK3__)
int ClickSurface::on_gtk_focus(void* widget, int direction, void* data) {
    auto* self = static_cast<ClickSurface*>(data);
    if (self->guard_ || !self->can_activate() || (direction != tab_forward && direction != tab_backward)) return 0;
    using Query = int (*)(void*);
    using Child = void* (*)(void*);
    using Grab = void (*)(void*);
    using SetCanFocus = void (*)(void*, int);
    using ChildFocus = int (*)(void*, int);
    using Stop = void (*)(void*, const char*);
    static const auto has_focus = gtk<Query>("gtk_widget_has_focus");
    static const auto focus_child = gtk<Child>("gtk_container_get_focus_child");
    static const auto grab = gtk<Grab>("gtk_widget_grab_focus");
    static const auto set_can_focus = gtk<SetCanFocus>("gtk_widget_set_can_focus");
    static const auto child_focus = gtk<ChildFocus>("gtk_widget_child_focus");
    static const auto stop = gtk<Stop>("g_signal_stop_emission_by_name");
    if (!has_focus || !focus_child || !grab || !set_can_focus || !child_focus || !stop) return 0;
    // GTK never moves focus into a focusable container's children, so the surface stops
    // being focusable while GTK walks them, then takes its own turn first in Tab order.
    const auto children = [&] {
        self->guard_ = true;
        set_can_focus(widget, 0);
        const int moved = child_focus(widget, direction);
        set_can_focus(widget, 1);
        self->guard_ = false;
        return moved != 0;
    };
    const bool own = has_focus(widget) != 0;
    const bool inside = focus_child(widget) != nullptr;
    if (direction == tab_forward) {
        if (!own && !inside) {
            grab(widget);
            return 1;
        }
        if (children()) return 1;
    } else {
        if (own) return 0;
        if (children()) return 1;
        grab(widget);
        return 1;
    }
    // Leaving the surface: GTK's own handler would take focus back to it.
    stop(widget, "focus");
    return 0;
}
#endif

} // namespace openui::wx::detail
