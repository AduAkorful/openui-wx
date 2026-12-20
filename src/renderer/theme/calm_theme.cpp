#include "calm_theme.hpp"

#include <wx/brush.h>
#include <wx/button.h>
#include <wx/pen.h>
#include <wx/settings.h>
#include <wx/textctrl.h>

#include <algorithm>
#include <array>
#include <cmath>

#if defined(__linux__) && defined(__WXGTK3__)
#include <dlfcn.h>
#endif

namespace openui::wx::detail {
namespace {

constexpr auto arrival_duration = std::chrono::milliseconds(1300);
constexpr int arrival_frame_ms = 16;

double luminance(const wxColour& colour) {
    return (0.2126 * colour.Red() + 0.7152 * colour.Green() + 0.0722 * colour.Blue()) / 255.0;
}

double relative_luminance(const wxColour& colour) {
    const auto channel = [](unsigned char value) {
        const double c = value / 255.0;
        return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * channel(colour.Red()) + 0.7152 * channel(colour.Green()) + 0.0722 * channel(colour.Blue());
}

double contrast(const wxColour& a, const wxColour& b) {
    const auto x = relative_luminance(a);
    const auto y = relative_luminance(b);
    return (std::max(x, y) + 0.05) / (std::min(x, y) + 0.05);
}

// Moves a colour toward the text colour until it reads on the background (WCAG AA for text).
wxColour readable(const wxColour& colour, const wxColour& background, const wxColour& text) {
    auto result = colour;
    for (int step = 1; step <= 10 && contrast(result, background) < 4.5; ++step) {
        result = mix(colour, text, step / 10.0);
    }
    return result;
}

wxString css_colour(const wxColour& colour) { return colour.GetAsString(wxC2S_HTML_SYNTAX); }

#if defined(__linux__) && defined(__WXGTK3__)
// The SDK builds with wxWidgets headers alone, so GTK entry points are resolved from the
// GTK that wxGTK already loaded, as platform/gtk_accessibility.hpp does.
template <typename Function>
Function gtk_symbol(const char* name) {
    return reinterpret_cast<Function>(dlsym(RTLD_DEFAULT, name));
}

struct GtkStyling {
    using GetContext = void* (*)(GtkWidget*);
    using ChangeClass = void (*)(void*, const char*);
    GetContext get_context = gtk_symbol<GetContext>("gtk_widget_get_style_context");
    ChangeClass add_class = gtk_symbol<ChangeClass>("gtk_style_context_add_class");
    ChangeClass remove_class = gtk_symbol<ChangeClass>("gtk_style_context_remove_class");

    bool ready() const { return get_context && add_class && remove_class; }
};

const GtkStyling& gtk_styling() {
    static const GtkStyling styling;
    return styling;
}

// Rules are scoped to the openui-* classes, so the host application's own widgets keep
// their look. Text colours come from the palette, so they stay readable in dark themes.
wxString calm_css(const CalmPalette& palette) {
    return wxString::Format(R"CSS(
button.openui-button { border-radius: 8px; padding: 4px 14px; min-height: 24px; font-weight: 600; }
button.openui-button.openui-small { padding: 2px 10px; min-height: 20px; }
button.openui-button.openui-xsmall { padding: 0 8px; min-height: 16px; font-size: smaller; }
button.openui-button.openui-large { padding: 7px 20px; min-height: 30px; }
button.openui-button.openui-icon { padding: 6px; min-width: 0; min-height: 0; }
button.openui-button.openui-icon.openui-small { padding: 4px; }
button.openui-button.openui-icon.openui-xsmall { padding: 3px; }
button.openui-button.openui-icon.openui-large { padding: 9px; }
button.openui-button.openui-circle { border-radius: 999px; }
button.openui-button.openui-danger-text { color: %s; }
button.openui-button.openui-accent-text { color: %s; }
entry.openui-input { border-radius: 8px; }
button.openui-tile { background-image: none; background-color: %s; border: 1px solid %s; box-shadow: none; }
button.openui-tile:hover { background-color: %s; }
button.openui-tile:checked { background-color: %s; border-color: %s; }
button.openui-tile:checked label { color: %s; }
button.openui-tile:disabled { opacity: 0.55; }
button.openui-chip { border-radius: 999px; padding: 3px 12px; min-height: 22px; }
button.openui-option-card { border-radius: 12px; padding: 14px 18px; }
button.openui-option-card image { margin-bottom: 6px; }
button.openui-option-card:checked { box-shadow: inset 0 0 0 1px %s; }
)CSS", css_colour(palette.tone("danger").ink), css_colour(palette.accent_ink), css_colour(palette.surface),
                            css_colour(palette.line), css_colour(mix(palette.surface, palette.ink, 0.05)),
                            css_colour(mix(palette.surface, palette.accent, palette.dark ? 0.2 : 0.12)),
                            css_colour(palette.accent), css_colour(palette.accent_ink), css_colour(palette.accent));
}

// Installs the rules once per process, and reloads them when the theme's colours change.
void install_css() {
    using NewProvider = void* (*)();
    using LoadData = int (*)(void*, const char*, long, void**);
    using DefaultScreen = void* (*)();
    using AddProvider = void (*)(void*, void*, unsigned);
    static const auto load = gtk_symbol<LoadData>("gtk_css_provider_load_from_data");
    static void* const provider = [] () -> void* {
        const auto create = gtk_symbol<NewProvider>("gtk_css_provider_new");
        const auto screen = gtk_symbol<DefaultScreen>("gdk_screen_get_default");
        const auto add = gtk_symbol<AddProvider>("gtk_style_context_add_provider_for_screen");
        if (!create || !load || !screen || !add || !screen()) return nullptr;
        auto* created = create();
        constexpr unsigned application_priority = 600; // GTK_STYLE_PROVIDER_PRIORITY_APPLICATION
        if (created) add(screen(), created, application_priority);
        return created;
    }();
    static wxString loaded;
    if (!provider) return;
    const auto css = calm_css(calm_palette());
    if (css == loaded) return;
    const auto utf8 = css.utf8_str();
    if (load(provider, utf8.data(), -1, nullptr)) loaded = css;
}

void set_classes(GtkWidget* widget, std::initializer_list<const char*> remove,
                 std::initializer_list<const char*> add) {
    const auto& gtk = gtk_styling();
    if (!widget || !gtk.ready()) return;
    install_css();
    auto* context = gtk.get_context(widget);
    if (!context) return;
    for (const auto* name : remove) gtk.remove_class(context, name);
    for (const auto* name : add) {
        if (name) gtk.add_class(context, name);
    }
}
#endif

void rounded_path(wxGraphicsPath& path, const wxRect2DDouble& rect, double radius) {
    path.AddRoundedRectangle(rect.m_x, rect.m_y, rect.m_width, rect.m_height,
                             std::min(radius, std::min(rect.m_width, rect.m_height) / 2));
}

wxRect2DDouble inflate(const wxRect2DDouble& rect, double by, double down = 0) {
    return {rect.m_x - by, rect.m_y - by + down, rect.m_width + 2 * by, rect.m_height + 2 * by};
}

} // namespace

wxColour mix(const wxColour& from, const wxColour& to, double amount) {
    const auto blend = [amount](unsigned char a, unsigned char b) {
        return static_cast<unsigned char>(std::lround(a + (b - a) * amount));
    };
    return {blend(from.Red(), to.Red()), blend(from.Green(), to.Green()), blend(from.Blue(), to.Blue())};
}

wxColour with_alpha(const wxColour& colour, double alpha) {
    return {colour.Red(), colour.Green(), colour.Blue(),
            static_cast<unsigned char>(std::lround(std::clamp(alpha, 0.0, 1.0) * 255))};
}

CalmPalette calm_palette() {
    CalmPalette palette;
    const auto window = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW);
    const auto text = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT);
    const wxColour black(0, 0, 0);
    palette.dark = luminance(window) < luminance(text);
    palette.surface = window;
    palette.page = palette.dark ? mix(window, black, 0.24) : mix(window, text, 0.045);
    palette.sunk = palette.dark ? mix(window, black, 0.14) : mix(window, text, 0.035);
    palette.line = mix(window, text, palette.dark ? 0.16 : 0.12);
    palette.ink = text;
    palette.sub = mix(text, window, palette.dark ? 0.34 : 0.4);
    palette.accent = wxSystemSettings::GetColour(wxSYS_COLOUR_HIGHLIGHT);
    palette.on_accent = wxSystemSettings::GetColour(wxSYS_COLOUR_HIGHLIGHTTEXT);
    palette.accent_ink = readable(palette.accent, window, text);
    return palette;
}

Tone CalmPalette::tone(const wxString& name, const wxColour& behind) const {
    struct Hue {
        const char* name;
        wxColour base;
        wxColour light_ink;
        wxColour dark_ink;
    };
    static const std::array<Hue, 4> hues{{
        {"info", {53, 132, 228}, {26, 95, 180}, {153, 193, 241}},
        {"success", {46, 194, 126}, {29, 122, 67}, {143, 240, 164}},
        {"warning", {229, 165, 10}, {143, 84, 0}, {245, 197, 107}},
        {"danger", {224, 27, 36}, {192, 28, 40}, {255, 123, 123}},
    }};
    for (const auto& hue : hues) {
        if (name == hue.name) {
            return {mix(behind, hue.base, dark ? 0.17 : 0.11), dark ? hue.dark_ink : hue.light_ink};
        }
    }
    // A light page is close to white, so a neutral pill needs a firmer tint to stand out on it.
    return {mix(behind, ink, 0.08), sub};
}

std::optional<Tone> surface_tag_tone(const wxWindow& window, const wxString& tone) {
    for (const auto* ancestor = window.GetParent(); ancestor; ancestor = ancestor->GetParent()) {
        if (const auto* surface = dynamic_cast<const TagSurface*>(ancestor)) return surface->tag_tone(tone);
        if (ancestor->IsTopLevel()) break;
    }
    return std::nullopt;
}

int raised_margin(const wxWindow& window) { return window.FromDIP(5); }

void paint_rounded(wxGraphicsContext& gc, const wxRect2DDouble& rect, double radius, const wxColour& fill) {
    auto path = gc.CreatePath();
    rounded_path(path, rect, radius);
    gc.SetPen(*wxTRANSPARENT_PEN);
    gc.SetBrush(wxBrush(fill));
    gc.FillPath(path);
}

void paint_raised(wxGraphicsContext& gc, const wxRect2DDouble& rect, double radius, const wxColour& fill,
                  const CalmPalette& palette, double scale) {
    // Three widening translucent layers stand in for a blurred shadow, which the toolkit lacks.
    const wxColour shadow = palette.dark ? wxColour(0, 0, 0) : mix(palette.ink, wxColour(0, 0, 0), 0.5);
    const std::array<std::pair<double, double>, 3> layers{{{4, 0.025}, {2.5, 0.035}, {1.2, 0.05}}};
    for (const auto& [spread, alpha] : layers) {
        paint_rounded(gc, inflate(rect, spread * scale, spread * scale * 0.5), radius + spread * scale,
                      with_alpha(shadow, palette.dark ? alpha * 5 : alpha));
    }
    // A hairline edge keeps the surface crisp where the shadow is faint.
    paint_rounded(gc, inflate(rect, scale), radius + scale,
                  palette.dark ? with_alpha(wxColour(255, 255, 255), 0.07) : with_alpha(shadow, 0.07));
    paint_rounded(gc, rect, radius, fill);
}

void paint_glow(wxGraphicsContext& gc, const wxRect2DDouble& rect, double radius, const CalmPalette& palette,
                double level, double scale) {
    if (level <= 0) return;
    auto ring = gc.CreatePath();
    rounded_path(ring, inflate(rect, 2 * scale), radius + 2 * scale);
    gc.SetBrush(*wxTRANSPARENT_BRUSH);
    gc.SetPen(wxPen(with_alpha(palette.accent, 0.32 * level), static_cast<int>(std::lround(4 * scale))));
    gc.StrokePath(ring);
    auto edge = gc.CreatePath();
    rounded_path(edge, rect, radius);
    gc.SetPen(wxPen(with_alpha(palette.accent_ink, 0.9 * level), std::max(1, static_cast<int>(std::lround(scale)))));
    gc.StrokePath(edge);
}

void paint_icon(wxGraphicsContext& gc, CalmIcon icon, const wxRect2DDouble& box, const wxColour& colour,
                double scale) {
    const double cx = box.m_x + box.m_width / 2;
    const double cy = box.m_y + box.m_height / 2;
    const double r = std::min(box.m_width, box.m_height) / 2 - scale;
    wxPen pen(colour, std::max(1, static_cast<int>(std::lround(1.8 * scale))));
    pen.SetCap(wxCAP_ROUND);
    pen.SetJoin(wxJOIN_ROUND);
    gc.SetPen(pen);
    gc.SetBrush(*wxTRANSPARENT_BRUSH);
    auto path = gc.CreatePath();
    if (icon == CalmIcon::warning) {
        path.MoveToPoint(cx, cy - r);
        path.AddLineToPoint(cx + r * 1.05, cy + r * 0.85);
        path.AddLineToPoint(cx - r * 1.05, cy + r * 0.85);
        path.CloseSubpath();
        path.MoveToPoint(cx, cy - r * 0.3);
        path.AddLineToPoint(cx, cy + r * 0.2);
        gc.StrokePath(path);
        gc.SetPen(*wxTRANSPARENT_PEN);
        gc.SetBrush(wxBrush(colour));
        gc.DrawEllipse(cx - 1.1 * scale, cy + r * 0.48 - 1.1 * scale, 2.2 * scale, 2.2 * scale);
        return;
    }
    path.AddCircle(cx, cy, r);
    switch (icon) {
    case CalmIcon::success:
        path.MoveToPoint(cx - r * 0.45, cy + r * 0.02);
        path.AddLineToPoint(cx - r * 0.1, cy + r * 0.36);
        path.AddLineToPoint(cx + r * 0.48, cy - r * 0.3);
        break;
    case CalmIcon::danger:
        path.MoveToPoint(cx - r * 0.36, cy - r * 0.36);
        path.AddLineToPoint(cx + r * 0.36, cy + r * 0.36);
        path.MoveToPoint(cx + r * 0.36, cy - r * 0.36);
        path.AddLineToPoint(cx - r * 0.36, cy + r * 0.36);
        break;
    default:
        path.MoveToPoint(cx, cy - r * 0.05);
        path.AddLineToPoint(cx, cy + r * 0.45);
        break;
    }
    gc.StrokePath(path);
    if (icon == CalmIcon::info) {
        gc.SetPen(*wxTRANSPARENT_PEN);
        gc.SetBrush(wxBrush(colour));
        gc.DrawEllipse(cx - 1.1 * scale, cy - r * 0.42 - 1.1 * scale, 2.2 * scale, 2.2 * scale);
    }
}

bool motion_enabled() {
#if defined(__linux__) && defined(__WXGTK3__)
    using DefaultSettings = void* (*)();
    using GetProperty = void (*)(void*, const char*, ...);
    static const auto settings = gtk_symbol<DefaultSettings>("gtk_settings_get_default");
    static const auto get = gtk_symbol<GetProperty>("g_object_get");
    if (!settings || !get || !settings()) return true;
    int enabled = 1;
    get(settings(), "gtk-enable-animations", &enabled, nullptr);
    return enabled != 0;
#else
    return true;
#endif
}

Arrival::Arrival(wxWindow& owner) : owner_(owner) {
    timer_.Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
        if (level() <= 0) {
            timer_.Stop();
            running_ = false;
        }
        owner_.Refresh(false);
    });
}

Arrival::~Arrival() { timer_.Stop(); }

void Arrival::start() {
    if (!motion_enabled()) return;
    started_ = std::chrono::steady_clock::now();
    running_ = true;
    timer_.Start(arrival_frame_ms);
    owner_.Refresh(false);
}

double Arrival::level() const {
    if (!running_) return 0;
    const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - started_).count();
    const auto remaining = 1.0 - elapsed / std::chrono::duration<double>(arrival_duration).count();
    return remaining <= 0 ? 0 : remaining * remaining;
}

void style_button(wxButton& button, int style, bool icon_only) {
#if defined(__linux__) && defined(__WXGTK3__)
    const int variant = style & 3;
    const bool circle = icon_only && (style & 32) != 0;
    const bool destructive = (style & 4) != 0;
    const int size = (style >> 3) & 3;
    const char* fill = variant == 0 ? (destructive ? "destructive-action" : "suggested-action") : nullptr;
    const char* text = variant == 0 ? nullptr : destructive ? "openui-danger-text" : variant == 2 ? "openui-accent-text" : nullptr;
    const char* scale = size == 1 ? "openui-small" : size == 2 ? "openui-xsmall" : size == 3 ? "openui-large" : nullptr;
    set_classes(button.GetHandle(),
                {"suggested-action", "destructive-action", "flat", "openui-danger-text", "openui-accent-text",
                 "openui-small", "openui-xsmall", "openui-large", "openui-icon", "openui-circle"},
                {"openui-button", fill, variant == 2 ? "flat" : nullptr, text, scale,
                 icon_only ? "openui-icon" : nullptr, circle ? "openui-circle" : nullptr});
#else
    (void)button;
    (void)style;
    (void)icon_only;
#endif
}

void style_tile(wxWindow& tile, bool card) {
#if defined(__linux__) && defined(__WXGTK3__)
    set_classes(tile.GetHandle(), {}, {"openui-tile", card ? "openui-option-card" : "openui-chip"});
#else
    (void)tile;
    (void)card;
#endif
}

void style_input(wxTextCtrl& input) {
#if defined(__linux__) && defined(__WXGTK3__)
    if (!input.IsMultiLine()) set_classes(input.GetHandle(), {}, {"openui-input"});
#else
    (void)input;
#endif
}

} // namespace openui::wx::detail
