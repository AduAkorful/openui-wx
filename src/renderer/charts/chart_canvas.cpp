#include "charts/chart_canvas.hpp"

#include "charts/axis_scale.hpp"
#include "charts/bar_layout.hpp"
#include "charts/point_layout.hpp"
#include "charts/polar_layout.hpp"
#include "runtime_ffi.hpp"
#include "theme/calm_theme.hpp"

#if defined(__linux__) && defined(__WXGTK3__)
#include "platform/gtk_accessibility.hpp"
#endif

#include <wx/dcbuffer.h>
#include <wx/dcgraph.h>
#include <wx/graphics.h>
#include <wx/settings.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

namespace openui::wx::detail {

struct ChartCanvas::Ink {
    wxColour background;
    wxColour foreground;
    std::array<wxColour, 6> series;
    CalmPalette palette;

    const wxColour& colour(std::size_t index) const { return series[index % series.size()]; }
};

namespace {

std::array<wxColour, 6> chart_colours(const wxColour& background) {
    const bool dark = background.Red() + background.Green() + background.Blue() < 384;
    return dark
        ? std::array<wxColour, 6>{wxColour(104, 184, 255), wxColour(255, 176, 99), wxColour(123, 226, 176),
                                   wxColour(232, 158, 229), wxColour(255, 220, 119), wxColour(131, 214, 224)}
        : std::array<wxColour, 6>{wxColour(18, 99, 176), wxColour(155, 55, 24), wxColour(23, 114, 72),
                                   wxColour(121, 61, 131), wxColour(115, 87, 18), wxColour(20, 111, 124)};
}

int pixel(double value) { return static_cast<int>(std::lround(value)); }

CurvePoint toward(CurvePoint centre, double radius, double angle) {
    return {centre.x + radius * std::cos(angle), centre.y + radius * std::sin(angle)};
}

// A ring or pie sector, sampled at most two degrees apart and including its exact ends.
std::vector<CurvePoint> sector(CurvePoint centre, double inner, double outer, double start, double end) {
    std::vector<CurvePoint> polygon;
    if (end <= start || outer <= inner) return polygon;
    const int steps = std::max(1, static_cast<int>(std::ceil((end - start) * 90 / std::numbers::pi)));
    for (int step = 0; step <= steps; ++step) polygon.push_back(toward(centre, outer, start + (end - start) * step / steps));
    if (inner > 0) {
        for (int step = steps; step >= 0; --step) polygon.push_back(toward(centre, inner, start + (end - start) * step / steps));
    } else {
        polygon.push_back(centre);
    }
    return polygon;
}

std::vector<CurvePoint> rectangle(double x, double y, double width, double height) {
    return {{x, y}, {x + width, y}, {x + width, y + height}, {x, y + height}};
}

void fill_polygon(wxGraphicsContext& gc, const std::vector<CurvePoint>& polygon, const wxColour& colour) {
    if (polygon.size() < 3) return;
    auto path = gc.CreatePath();
    path.MoveToPoint(polygon.front().x, polygon.front().y);
    for (std::size_t index = 1; index < polygon.size(); ++index) path.AddLineToPoint(polygon[index].x, polygon[index].y);
    path.CloseSubpath();
    gc.SetPen(*wxTRANSPARENT_PEN);
    gc.SetBrush(wxBrush(colour));
    gc.FillPath(path);
}

void add_curve(wxGraphicsPath& path, const std::vector<CurveCommand>& commands) {
    for (const auto& command : commands) {
        switch (command.kind) {
        case CurveCommand::Kind::move: path.MoveToPoint(command.to.x, command.to.y); break;
        case CurveCommand::Kind::line: path.AddLineToPoint(command.to.x, command.to.y); break;
        case CurveCommand::Kind::cubic:
            path.AddCurveToPoint(command.first.x, command.first.y, command.second.x, command.second.y, command.to.x,
                                 command.to.y);
            break;
        }
    }
}

wxString tick_caption(double value, double magnitude) {
    const auto unscaled = value * magnitude;
    return std::isfinite(unscaled) ? tick_number(unscaled) : wxString::Format("%.2g x %.2g", value, magnitude);
}

// Shortens text with an ellipsis to fit a width, after first cutting it to a number of characters.
wxString elide(const wxDC& dc, wxString text, int width, std::size_t characters = 64) {
    if (width <= 0) return {};
    if (text.length() <= characters && dc.GetTextExtent(text).x <= width) return text;
    text = text.Left(characters);
    while (!text.empty() && dc.GetTextExtent(text + "…").x > width) text.RemoveLast();
    return text.empty() ? wxString() : text + "…";
}

// CSS brightness(): each channel scaled by the factor.
wxColour brighten(const wxColour& colour, double factor) {
    const auto channel = [factor](unsigned char value) {
        return static_cast<unsigned char>(std::clamp(std::lround(value * factor), 0L, 255L));
    };
    return {channel(colour.Red()), channel(colour.Green()), channel(colour.Blue()), colour.Alpha()};
}

TooltipItem value_item(const wxString& name, std::optional<double> value, const wxColour& colour) {
    return {name, value ? tooltip_number(*value) : wxString("No data"), colour};
}

// A pen dashed so many on, so many off; the dashes scale with its width. Upstream dashes its
// crosshair 4 and 4 and its gridlines 3 and 3.
template <int Dash>
wxPen dashed_pen(const wxColour& colour, int width) {
    static wxDash dashes[] = {Dash, Dash};
    wxPen pen(colour, width, wxPENSTYLE_USER_DASH);
    pen.SetDashes(2, dashes);
    return pen;
}

// The axis and zero lines: firmer than the dashed grid, so bars and areas have ground to stand on.
wxColour baseline_colour(const wxColour& background, const wxColour& foreground) {
    return mix(background, foreground, 0.45);
}

bool has_values(const ChartData& data) {
    const auto& rows = data.rows;
    if (data.flags & polar_chart) return !layout_polar(rows, data.flags & radial_chart).empty();
    if (data.flags & scatter_chart) return !layout_scatter(rows).points.empty();
    const auto categories = rows.empty() ? 0 : rows.front().size();
    if (data.flags & radar_chart) return categories >= 3 && layout_radar(rows).has_sample;
    for (std::size_t series = 1; series < rows.size(); ++series) {
        const auto end = std::min(categories + 1, rows[series].size());
        for (std::size_t point = 1; point < end; ++point) {
            if (rows[series][point].number) return true;
        }
    }
    return false;
}

#if defined(__linux__) && defined(__WXGTK3__)
template <class Function> Function gtk(const char* name) {
    return reinterpret_cast<Function>(dlsym(RTLD_DEFAULT, name));
}

// Announces the plot as a chart, with a hint on how to read it, to screen readers through ATK.
void expose_chart(GtkWidget* widget) {
    using GetAccessible = void* (*)(GtkWidget*);
    using SetRole = void (*)(void*, int);
    using RoleForName = int (*)(const char*);
    using SetDescription = void (*)(void*, const char*);
    static const auto get_accessible = gtk<GetAccessible>("gtk_widget_get_accessible");
    static const auto set_role = gtk<SetRole>("atk_object_set_role");
    static const auto role_for_name = gtk<RoleForName>("atk_role_for_name");
    static const auto set_description = gtk<SetDescription>("atk_object_set_description");
    auto* accessible = widget && get_accessible ? get_accessible(widget) : nullptr;
    if (!accessible) return;
    if (set_role && role_for_name) {
        if (const int chart = role_for_name("chart"); chart > 0) set_role(accessible, chart);
    }
    if (set_description) set_description(accessible, "Use the arrow keys to read each value");
}
#endif

} // namespace

ChartCanvas::ChartCanvas(wxWindow* parent)
    : wxControl(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE | wxWANTS_CHARS) {
    SetName("Chart plot");
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetCanFocus(false);
    Bind(wxEVT_PAINT, [this](wxPaintEvent&) { paint(); });
    Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
        Refresh();
        event.Skip();
    });
    Bind(wxEVT_MOTION, &ChartCanvas::point, this);
    Bind(wxEVT_ENTER_WINDOW, &ChartCanvas::point, this);
    Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent& event) {
        if (hovered_) {
            hovered_.reset();
            Refresh();
        }
        event.Skip();
    });
    Bind(wxEVT_KEY_DOWN, &ChartCanvas::key, this);
    Bind(wxEVT_SET_FOCUS, [this](wxFocusEvent& event) {
        Refresh();
        event.Skip();
    });
    Bind(wxEVT_KILL_FOCUS, [this](wxFocusEvent& event) {
        Refresh();
        event.Skip();
    });
#if defined(__linux__) && defined(__WXGTK3__)
    expose_chart(GetHandle());
#endif
}

void ChartCanvas::show(ChartData data) {
    data_ = std::move(data);
    interactive_ = has_values(data_);
    SetCanFocus(interactive_);
    if (!interactive_) {
        targets_.clear();
        hovered_.reset();
        focused_.reset();
    }
    announce();
    Refresh();
}

std::optional<std::size_t> ChartCanvas::active() const {
    if (hovered_ && *hovered_ < targets_.size()) return hovered_;
    if (focused_ && *focused_ < targets_.size() && HasFocus()) return focused_;
    return std::nullopt;
}

wxString ChartCanvas::kind_name() const {
    // The names upstream gives each chart's image role.
    const auto flags = data_.flags;
    if (flags & radar_chart) return "Radar chart";
    if (flags & scatter_chart) return "Scatter chart";
    if (flags & single_stack_chart) return "Segmented bar";
    if (flags & radial_chart) return "Radial chart";
    if (flags & polar_chart) return "Pie chart";
    if (flags & area_chart) return "Area chart";
    if (flags & line_chart) return "Line chart";
    if (flags & horizontal_chart) return "Horizontal bar chart";
    return "Bar chart";
}

void ChartCanvas::announce() {
    auto name = kind_name();
    if (focused_ && *focused_ < targets_.size()) name += ", " + spoken(targets_[*focused_].tip);
    if (name == announced_) return;
    announced_ = name;
    SetLabel(name);
#if defined(__linux__) && defined(__WXGTK3__)
    set_gtk_accessible_name(GetHandle(), name);
#endif
}

void ChartCanvas::point(wxMouseEvent& event) {
    pointer_ = {static_cast<double>(event.GetX()), static_cast<double>(event.GetY())};
    const auto hit = hit_target(targets_, pointer_);
    // The tooltip follows the pointer, so a move within the same part repaints it too.
    if (hit || hit != hovered_) {
        hovered_ = hit;
        Refresh();
    }
    event.Skip();
}

void ChartCanvas::key(wxKeyEvent& event) {
    const auto count = targets_.size();
    const auto last = count == 0 ? 0 : count - 1;
    switch (event.GetKeyCode()) {
    case WXK_TAB:
        Navigate(event.ShiftDown() ? wxNavigationKeyEvent::IsBackward : wxNavigationKeyEvent::IsForward);
        return;
    case WXK_RIGHT:
    case WXK_DOWN:
    case WXK_NUMPAD_RIGHT:
    case WXK_NUMPAD_DOWN:
        if (count) move_to(focused_ ? std::min(*focused_ + 1, last) : 0);
        return;
    case WXK_LEFT:
    case WXK_UP:
    case WXK_NUMPAD_LEFT:
    case WXK_NUMPAD_UP:
        if (count) move_to(focused_ && *focused_ > 0 ? std::min(*focused_ - 1, last) : (focused_ ? 0 : last));
        return;
    case WXK_HOME:
    case WXK_NUMPAD_HOME:
        if (count) move_to(0);
        return;
    case WXK_END:
    case WXK_NUMPAD_END:
        if (count) move_to(last);
        return;
    case WXK_ESCAPE:
        // With no tooltip up, Escape goes on to close a dialog or menu around the chart.
        if (focused_) {
            move_to(std::nullopt);
            return;
        }
        break;
    default: break;
    }
    event.Skip();
}

void ChartCanvas::move_to(std::optional<std::size_t> index) {
    focused_ = index;
    // The keyboard takes over from the pointer until the pointer moves again.
    hovered_.reset();
    announce();
    Refresh();
}

void ChartCanvas::paint() {
    wxAutoBufferedPaintDC buffer(this);
    wxGCDC dc(buffer);
    auto* gc = dc.GetGraphicsContext();
    Ink ink{wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW), wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT),
            {}, calm_palette()};
    ink.series = chart_colours(ink.background);
    dc.SetFont(GetFont());
    dc.SetBackground(wxBrush(ink.background));
    dc.Clear();
    dc.SetTextForeground(ink.foreground);
    if (!gc) return;

    // Painting lays the parts out again in the same order, so the active index carries over.
    highlight_ = active();
    targets_.clear();
    if (data_.flags & polar_chart) {
        paint_polar(dc, *gc, ink);
    } else if (data_.flags & scatter_chart) {
        paint_scatter(dc, *gc, ink);
    } else if (data_.flags & radar_chart) {
        paint_radar(dc, *gc, ink);
    } else {
        paint_cartesian(dc, *gc, ink);
    }
    if (hovered_ && *hovered_ >= targets_.size()) hovered_.reset();
    if (focused_ && *focused_ >= targets_.size()) {
        focused_ = targets_.empty() ? std::nullopt : std::optional<std::size_t>(targets_.size() - 1);
    }
    if (const auto index = active()) {
        const auto& target = targets_[*index];
        paint_tooltip(dc, *gc, target, hovered_ == index ? pointer_ : target.anchor, ink.palette);
    }
    if (HasFocus()) {
        const auto size = GetClientSize();
        const double inset = FromDIP(1);
        gc->SetPen(wxPen(ink.palette.accent, FromDIP(2)));
        gc->SetBrush(*wxTRANSPARENT_BRUSH);
        gc->DrawRoundedRectangle(inset, inset, size.x - 2 * inset, size.y - 2 * inset, FromDIP(6));
    }
    // Values can stream in under the part the keyboard is on.
    announce();
}

void ChartCanvas::paint_active_dot(wxGraphicsContext& gc, CurvePoint centre, const wxColour& colour,
                                   const Ink& ink) const {
    // Upstream's active dot: a ring in the surface colour around a dot in the series colour.
    const double outer = FromDIP(4);
    const double inner = FromDIP(2);
    gc.SetPen(wxPen(ink.palette.line, FromDIP(1)));
    gc.SetBrush(wxBrush(ink.palette.surface));
    gc.DrawEllipse(centre.x - outer, centre.y - outer, 2 * outer, 2 * outer);
    gc.SetPen(*wxTRANSPARENT_PEN);
    gc.SetBrush(wxBrush(colour));
    gc.DrawEllipse(centre.x - inner, centre.y - inner, 2 * inner, 2 * inner);
}

void ChartCanvas::paint_tooltip(wxDC& dc, wxGraphicsContext& gc, const ChartTarget& target, CurvePoint anchor,
                                const CalmPalette& palette) {
    // Upstream's chart tooltip: a heading, then a swatch, name and value for each item. One or
    // two items stack each name over its value; more than ten show the first five.
    const auto& tip = target.tip;
    const int pad = FromDIP(6);
    const int gap = FromDIP(6);
    const int swatch = FromDIP(10);
    const int spacing = FromDIP(8);
    const int stack = FromDIP(2);
    const int line = dc.GetCharHeight();
    const bool stacked = tip.items.size() <= 2;
    const std::size_t shown = tip.items.size() > 10 ? 5 : tip.items.size();
    const auto more = tip.items.size() - shown;
    const auto more_caption = wxString::Format("+%zu more", more);

    int content = tip.label.empty() ? 0 : dc.GetTextExtent(tip.label).x;
    for (std::size_t index = 0; index < shown; ++index) {
        const int name = dc.GetTextExtent(tip.items[index].name).x;
        const int value = dc.GetTextExtent(tip.items[index].value).x;
        content = std::max(content, swatch + gap + (stacked ? std::max(name, value) : name + spacing + value));
    }
    if (more) content = std::max(content, dc.GetTextExtent(more_caption).x);
    const int width = std::clamp(content + 2 * pad, FromDIP(128), FromDIP(240));
    int height = 2 * pad + (tip.label.empty() ? 0 : line);
    for (std::size_t index = 0; index < shown; ++index) {
        height += (index == 0 && tip.label.empty() ? 0 : gap) + (stacked ? 2 * line + stack : line);
    }
    if (more) height += gap + line;

    // Beside the anchor, flipped to its other side at the edge, as Floating UI places it.
    const auto size = GetClientSize();
    const double offset = FromDIP(20);
    const double edge = FromDIP(8);
    double x = anchor.x + offset;
    double y = anchor.y;
    if (target.above) {
        x = anchor.x - width / 2.0;
        y = anchor.y - offset - height;
        if (y < edge) y = anchor.y + offset;
    } else if (x + width > size.x - edge) {
        x = anchor.x - offset - width;
    }
    x = std::clamp(x, edge, std::max(edge, size.x - edge - width));
    y = std::clamp(y, edge, std::max(edge, size.y - edge - height));
    x = std::round(x);
    y = std::round(y);

    const double radius = FromDIP(10);
    paint_raised(gc, {x, y, static_cast<double>(width), static_cast<double>(height)}, radius, palette.surface, palette,
                 GetDPIScaleFactor());
    gc.SetPen(wxPen(palette.line, 1));
    gc.SetBrush(*wxTRANSPARENT_BRUSH);
    gc.DrawRoundedRectangle(x + 0.5, y + 0.5, width - 1, height - 1, radius);

    const int left = pixel(x) + pad;
    const int room = width - 2 * pad;
    int cursor = pixel(y) + pad;
    if (!tip.label.empty()) {
        dc.SetTextForeground(palette.ink);
        dc.DrawText(elide(dc, tip.label, room), left, cursor);
        cursor += line;
    }
    for (std::size_t index = 0; index < shown; ++index) {
        const auto& item = tip.items[index];
        if (index > 0 || !tip.label.empty()) cursor += gap;
        const double swatch_top = stacked ? cursor + stack : cursor + (line - swatch) / 2.0;
        paint_rounded(gc, {static_cast<double>(left), swatch_top, static_cast<double>(swatch),
                           static_cast<double>(swatch)}, FromDIP(2), item.colour);
        const int text_left = left + swatch + gap;
        const int text_room = room - swatch - gap;
        if (stacked) {
            dc.SetTextForeground(palette.sub);
            dc.DrawText(elide(dc, item.name, text_room), text_left, cursor);
            cursor += line + stack;
            dc.SetTextForeground(palette.ink);
            dc.DrawText(elide(dc, item.value, text_room), text_left, cursor);
        } else {
            const auto value = elide(dc, item.value, text_room / 2);
            const int value_width = dc.GetTextExtent(value).x;
            dc.SetTextForeground(palette.sub);
            dc.DrawText(elide(dc, item.name, text_room - spacing - value_width), text_left, cursor);
            dc.SetTextForeground(palette.ink);
            dc.DrawText(value, left + room - value_width, cursor);
        }
        cursor += line;
    }
    if (more) {
        dc.SetTextForeground(palette.sub);
        dc.DrawText(more_caption, left, cursor + gap);
    }
}

void ChartCanvas::paint_cartesian(wxDC& dc, wxGraphicsContext& gc, const Ink& ink) {
    const auto& rows = data_.rows;
    double magnitude = 0.0;
    bool has_sample = false;
    const auto categories = rows.empty() ? 0 : rows.front().size();
    const auto sample = [&](std::size_t series, std::size_t category) -> std::optional<double> {
        return category + 1 < rows[series].size() && category < categories ? rows[series][category + 1].number
                                                                            : std::nullopt;
    };
    for (std::size_t series = 1; series < rows.size(); ++series) {
        for (std::size_t category = 0; category < categories; ++category) {
            if (const auto number = sample(series, category)) {
                has_sample = true;
                magnitude = std::max(magnitude, std::abs(*number));
            }
        }
    }
    const auto margin = FromDIP(12);
    if (!has_sample || categories == 0) {
        dc.DrawText("No chart values to display", margin, margin);
        return;
    }

    if (magnitude == 0) magnitude = 1;
    const bool line = data_.flags & line_chart;
    const bool area = data_.flags & area_chart;
    const bool horizontal = data_.flags & horizontal_chart;
    const auto bars = line ? BarLayout{} : layout_bars(rows, magnitude);
    double low = bars.low;
    double high = bars.high;
    if (line) {
        for (std::size_t series = 1; series < rows.size(); ++series) {
            for (std::size_t category = 0; category < categories; ++category) {
                if (const auto number = sample(series, category)) {
                    low = std::min(low, *number / magnitude);
                    high = std::max(high, *number / magnitude);
                }
            }
        }
    }
    if (low == high) high = 1;
    // Upstream nices the value scale, so its ends and its ticks fall on round values.
    const auto scale = NumericScale{magnitude, low, high, std::nullopt}.niced();
    low = scale.low;
    high = scale.high;
    const auto size = GetClientSize();
    const auto left = horizontal ? std::min(FromDIP(155), size.x * 2 / 5) : FromDIP(data_.y_label.empty() ? 64 : 80);
    const auto right = size.x - margin;
    const auto bottom = size.y - FromDIP(data_.x_label.empty() ? 35 : 55);
    const auto legend_width = FromDIP(112);
    const auto legend_columns = std::max(1, (right - left) / legend_width);
    const auto legends = static_cast<int>(rows.size() - 1);
    const auto legend_height = dc.GetCharHeight() + FromDIP(4);
    const auto top = margin + ((legends + legend_columns - 1) / legend_columns) * legend_height;
    if (right <= left || bottom <= top) return;

    const auto y_at = [&](double value) { return bottom - (value - low) / (high - low) * (bottom - top); };
    const auto x_at = [&](double value) { return left + (value - low) / (high - low) * (right - left); };
    const auto band = static_cast<double>(horizontal ? bottom - top : right - left) / categories;
    const auto centre = [&](std::size_t category) { return (horizontal ? top : left) + (category + 0.5) * band; };
    const auto zero = y_at(0.0);
    // Upstream draws a dashed gridline at every tick and captions it in the secondary text colour.
    dc.SetPen(dashed_pen<3>(ink.palette.line, FromDIP(1)));
    dc.SetTextForeground(ink.palette.sub);
    if (horizontal) {
        const TickFit fit{static_cast<double>(right - left), static_cast<double>(FromDIP(60)),
                          static_cast<double>(FromDIP(4)), true};
        const auto placed = fit_axis_ticks(
            scale, fit, [&](double fraction) { return fraction * (right - left); },
            [&](const wxString& caption) { return dc.GetTextExtent(caption).x; });
        for (const auto& tick : placed) {
            const auto x = left + pixel(tick.x);
            dc.DrawLine(x, top, x, bottom);
            dc.DrawText(tick.caption, left + pixel(tick.left), bottom + FromDIP(6));
        }
    } else {
        for (const auto& tick : scale.ticks(vertical_tick_count(bottom - top, FromDIP(40)))) {
            const auto y = pixel(bottom - tick.fraction * (bottom - top));
            const auto extent = dc.GetTextExtent(tick.caption);
            dc.DrawLine(left, y, right, y);
            dc.DrawText(tick.caption, left - extent.x - FromDIP(8), y - extent.y / 2);
        }
    }
    dc.SetPen(wxPen(baseline_colour(ink.background, ink.foreground), FromDIP(1)));
    if (horizontal) {
        dc.DrawLine(left, bottom, right, bottom);
        dc.DrawLine(pixel(x_at(0)), top, pixel(x_at(0)), bottom);
    } else {
        dc.DrawLine(left, pixel(zero), right, pixel(zero));
    }
    const auto spacing = horizontal ? dc.GetCharHeight() + FromDIP(3) : FromDIP(54);
    const auto label_step = std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(spacing / band)));
    for (std::size_t category = 0; category < categories; category += label_step) {
        const auto& text = rows.front()[category].text;
        if (horizontal) {
            const auto caption = elide(dc, text, left - FromDIP(data_.y_label.empty() ? 12 : 30), 40);
            dc.DrawText(caption, left - dc.GetTextExtent(caption).x - 6,
                        pixel(centre(category)) - dc.GetCharHeight() / 2);
        } else {
            const auto caption = text.length() > 9 ? text.Left(8) + "…" : text;
            dc.DrawText(caption, pixel(centre(category)) - dc.GetTextExtent(caption).x / 2, bottom + 4);
        }
    }
    dc.DrawText(data_.x_label, left + (right - left - dc.GetTextExtent(data_.x_label).x) / 2,
                size.y - dc.GetCharHeight() - 3);
    if (!data_.y_label.empty()) dc.DrawRotatedText(data_.y_label, 4, bottom, 90);
    dc.SetTextForeground(ink.foreground);

    // One part per category: its band across the plot, and its value for every series.
    std::vector<ChartTarget> targets(categories);
    for (std::size_t category = 0; category < categories; ++category) {
        auto& target = targets[category];
        target.tip.label = rows.front()[category].text;
        for (std::size_t series = 1; series < rows.size(); ++series) {
            target.tip.items.push_back(value_item(rows[series].front().text, sample(series, category),
                                                  ink.colour(series - 1)));
        }
        const double start = (horizontal ? top : left) + category * band;
        target.shape = horizontal ? rectangle(left, start, right - left, band) : rectangle(start, top, band, bottom - top);
        target.anchor = horizontal ? CurvePoint{static_cast<double>(left), centre(category)}
                                   : CurvePoint{centre(category), static_cast<double>(bottom)};
    }
    const auto active = highlight_ && *highlight_ < categories ? highlight_ : std::nullopt;
    if (active && !line) {
        // Upstream marks the hovered category with a faint band across the plot.
        const auto& corner = targets[*active].shape;
        paint_rounded(gc, {corner[0].x, corner[0].y, corner[2].x - corner[0].x, corner[2].y - corner[0].y},
                      FromDIP(4), with_alpha(ink.foreground, 0.04));
    }

    // Runs of consecutive samples; a missing sample breaks the line and its area.
    const auto runs = [&](std::size_t series) {
        std::vector<std::vector<CurvePoint>> result(1);
        for (std::size_t category = 0; category < categories; ++category) {
            if (const auto number = sample(series, category)) {
                result.back().push_back({centre(category), y_at(*number / magnitude)});
                if (targets[category].anchor.y > result.back().back().y) {
                    targets[category].anchor.y = result.back().back().y;
                }
            } else if (!result.back().empty()) {
                result.emplace_back();
            }
        }
        if (result.back().empty()) result.pop_back();
        return result;
    };
    if (area) {
        // Upstream fades each area from 60% of its colour near the top to nothing near the bottom.
        gc.SetPen(*wxTRANSPARENT_PEN);
        for (std::size_t series = 1; series < rows.size(); ++series) {
            const auto& colour = ink.colour(series - 1);
            for (const auto& run : runs(series)) {
                if (run.size() < 2) continue;
                auto path = gc.CreatePath();
                add_curve(path, trace_curve(run, data_.curve));
                path.AddLineToPoint(run.back().x, zero);
                path.AddLineToPoint(run.front().x, zero);
                path.CloseSubpath();
                double upper = zero;
                double lower = zero;
                for (const auto& point : run) {
                    upper = std::min(upper, point.y);
                    lower = std::max(lower, point.y);
                }
                const double depth = lower - upper;
                gc.SetBrush(gc.CreateLinearGradientBrush(0, upper + depth * 0.05, 0, upper + depth * 0.95,
                                                         with_alpha(colour, 0.6), with_alpha(colour, 0)));
                gc.FillPath(path);
            }
        }
        dc.SetPen(wxPen(baseline_colour(ink.background, ink.foreground), FromDIP(1)));
        dc.DrawLine(left, pixel(zero), right, pixel(zero));
    }
    for (std::size_t series = 1; series < rows.size(); ++series) {
        const auto& colour = ink.colour(series - 1);
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.SetBrush(wxBrush(colour));
        const auto legend = static_cast<int>(series - 1);
        const auto legend_x = left + (legend % legend_columns) * legend_width;
        const auto legend_y = margin + (legend / legend_columns) * legend_height;
        dc.DrawRectangle(legend_x, legend_y + 3, FromDIP(9), FromDIP(9));
        auto caption = rows[series].front().text;
        if (caption.length() > 12) caption = caption.Left(11) + "…";
        dc.DrawText(caption, legend_x + FromDIP(15), legend_y);
        if (!line) continue;
        gc.SetPen(gc.CreatePen(wxGraphicsPenInfo(colour).Width(FromDIP(2)).Join(wxJOIN_ROUND).Cap(wxCAP_ROUND)));
        gc.SetBrush(*wxTRANSPARENT_BRUSH);
        for (const auto& run : runs(series)) {
            if (run.size() == 1) {
                // A sample between two gaps has no line, so it keeps a dot to stay visible.
                const double radius = FromDIP(3);
                gc.SetBrush(wxBrush(colour));
                gc.DrawEllipse(run.front().x - radius, run.front().y - radius, 2 * radius, 2 * radius);
                gc.SetBrush(*wxTRANSPARENT_BRUSH);
                continue;
            }
            auto path = gc.CreatePath();
            add_curve(path, trace_curve(run, data_.curve));
            gc.StrokePath(path);
        }
    }
    if (bars.slots) {
        dc.SetPen(*wxTRANSPARENT_PEN);
        const auto width = 0.8 * band / bars.slots;
        for (const auto& segment : bars.segments) {
            auto colour = ink.colour(segment.series);
            // A hovered row of a horizontal chart dims the others, as upstream does.
            if (horizontal && active && segment.category != *active) colour = with_alpha(colour, 0.4);
            dc.SetBrush(wxBrush(colour));
            const auto offset = (segment.category + 0.1) * band + segment.slot * width;
            auto& anchor = targets[segment.category].anchor;
            if (horizontal) {
                const auto start = pixel(x_at(segment.from));
                const auto end = pixel(x_at(segment.to));
                anchor.x = std::max<double>(anchor.x, std::max(start, end));
                dc.DrawRectangle(std::min(start, end), top + static_cast<int>(offset), std::max(1, std::abs(end - start)),
                                 std::max(1, static_cast<int>(width) - 1));
            } else {
                const auto start = pixel(y_at(segment.from));
                const auto end = pixel(y_at(segment.to));
                anchor.y = std::min<double>(anchor.y, std::min(start, end));
                dc.DrawRectangle(left + static_cast<int>(offset), std::min(start, end),
                                 std::max(1, static_cast<int>(width) - 1), std::max(1, std::abs(end - start)));
            }
        }
    }
    if (line && active) {
        // Upstream's crosshair: a dashed line through the category, and a dot on every series.
        const double x = std::floor(centre(*active)) + 0.5;
        gc.SetPen(dashed_pen<4>(ink.palette.line, FromDIP(1)));
        gc.StrokeLine(x, top, x, bottom);
        for (std::size_t series = 1; series < rows.size(); ++series) {
            if (const auto number = sample(series, *active)) {
                paint_active_dot(gc, {centre(*active), y_at(*number / magnitude)}, ink.colour(series - 1), ink);
            }
        }
    }
    targets_.insert(targets_.end(), std::make_move_iterator(targets.begin()), std::make_move_iterator(targets.end()));
}

void ChartCanvas::paint_polar(wxDC& dc, wxGraphicsContext& gc, const Ink& ink) {
    const auto& rows = data_.rows;
    const auto margin = FromDIP(12);
    const bool radial = data_.flags & radial_chart;
    const bool semi = data_.flags & semicircular_chart;
    const bool single = data_.flags & single_stack_chart;
    const auto segments = layout_polar(rows, radial);
    if (segments.empty()) {
        dc.DrawText("No positive chart values to display", margin, margin);
        return;
    }

    auto size = GetClientSize();
    const bool negative = std::any_of(rows[1].begin() + 1, rows[1].end(), [](const NativeCell& cell) {
        return cell.number && *cell.number < 0;
    });
    if (negative) {
        size.y -= dc.GetCharHeight() + margin;
        dc.DrawText("Negative values shown only in data", margin, size.y);
    }
    const auto categories = rows.front().size();
    const auto legend_left = size.x * 3 / 5;
    const auto diameter = std::min(legend_left - 2 * margin, semi ? 2 * (size.y - 2 * margin) : size.y - 2 * margin);
    if (diameter <= 0) return;
    const double radius = diameter / 2.0;
    const CurvePoint centre{legend_left / 2.0, semi ? (size.y + diameter / 2.0) / 2.0 : size.y / 2.0};
    const double start = semi ? -std::numbers::pi : -std::numbers::pi / 2;
    const double sweep = semi ? std::numbers::pi : 2 * std::numbers::pi;
    const double inner = radial ? radius * 0.25 : (data_.flags & donut_chart ? radius * 0.52 : 0.0);
    const double band = (radius - inner) / categories;
    const double gap = std::min(band * 0.2, static_cast<double>(FromDIP(2)));
    if (radial) {
        const auto track = mix(ink.background, ink.foreground, 0.25);
        for (std::size_t category = 0; category < categories; ++category) {
            const double outer = inner + (category + 1) * band;
            fill_polygon(gc, sector(centre, outer - band + gap, outer, start, start + sweep), track);
        }
    }
    const auto active = highlight_ && *highlight_ < segments.size() ? highlight_ : std::nullopt;
    for (std::size_t index = 0; index < segments.size(); ++index) {
        const auto& segment = segments[index];
        const auto& base = ink.colour(segment.category);
        // Upstream dims every other slice and brightens the hovered one.
        const auto colour = !active ? base : (index == *active ? brighten(base, 1.08) : with_alpha(base, 0.4));
        ChartTarget target;
        target.tip.label = rows.front()[segment.category].text;
        const auto value = rows[1][segment.category + 1].number;
        if (single) {
            const double width = legend_left - 2 * margin;
            const double from = margin + std::round(segment.start * width);
            const double to = margin + std::round(segment.end * width);
            const double bar_top = size.y / 2.0 - FromDIP(17);
            if (to <= from) continue;
            target.shape = rectangle(from, bar_top, to - from, FromDIP(34));
            fill_polygon(gc, target.shape, colour);
            target.anchor = {(from + to) / 2, bar_top};
            target.above = true;
            target.tip.items = {value_item("Value", value, base),
                                {"Percentage", tooltip_percentage(segment.end - segment.start, 1), base}};
        } else {
            const double outer = radial ? inner + (segment.category + 1) * band : radius;
            const double inside = radial ? outer - band + gap : inner;
            const double from = start + segment.start * sweep;
            const double to = start + segment.end * sweep;
            const auto slice = sector(centre, inside, outer, from, to);
            fill_polygon(gc, slice, colour);
            // A radial ring answers along its whole track, which is easier to point at than a thin arc.
            target.shape = radial ? sector(centre, inside, outer, start, start + sweep) : slice;
            target.anchor = toward(centre, inside > 0 ? (inside + outer) / 2 : outer * 0.62, (from + to) / 2);
            target.tip.items = {value_item(target.tip.label, value, base)};
        }
        targets_.push_back(std::move(target));
    }

    dc.SetPen(*wxTRANSPARENT_PEN);
    const auto row_height = dc.GetCharHeight() + FromDIP(6);
    const auto available = static_cast<std::size_t>(std::max(0, (size.y - 2 * margin) / row_height));
    const auto shown = categories > available && available > 0 ? available - 1 : std::min(categories, available);
    for (std::size_t category = 0; category < shown; ++category) {
        const int y = margin + static_cast<int>(category) * row_height;
        const auto& value = rows[1][category + 1];
        dc.SetBrush(wxBrush(ink.colour(category)));
        dc.DrawRectangle(legend_left, y + 3, FromDIP(9), FromDIP(9));
        const auto caption_left = legend_left + FromDIP(15);
        const auto number = value.number ? tooltip_number(*value.number) : wxString("—");
        const auto number_left = size.x - margin - dc.GetTextExtent(number).x;
        dc.DrawText(number, number_left, y);
        dc.DrawText(elide(dc, rows.front()[category].text, number_left - caption_left - FromDIP(6), 48), caption_left, y);
    }
    if (shown < categories && available > 0) {
        dc.DrawText(wxString::Format("+%zu more (chart values)", categories - shown), legend_left,
                    margin + static_cast<int>(shown) * row_height);
    }
}

void ChartCanvas::paint_scatter(wxDC& dc, wxGraphicsContext& gc, const Ink& ink) {
    const auto& rows = data_.rows;
    const auto layout = layout_scatter(rows);
    const auto margin = FromDIP(12);
    if (layout.points.empty()) {
        dc.DrawText("No complete scatter points to display", margin, margin);
        return;
    }
    const auto size = GetClientSize();
    const auto left = FromDIP(data_.y_label.empty() ? 78 : 96);
    const auto right = size.x - FromDIP(42);
    const auto bottom = size.y - FromDIP(data_.x_label.empty() ? 40 : 58);
    const auto legend_width = FromDIP(115);
    const auto columns = std::max(1, (right - left) / legend_width);
    const auto row_height = dc.GetCharHeight() + FromDIP(4);
    std::vector<std::pair<std::size_t, wxString>> legends;
    for (std::size_t row = 1; row < rows.size(); ++row) {
        const auto dataset = static_cast<std::size_t>(*rows[row][0].number);
        if (legends.empty() || legends.back().first != dataset) legends.emplace_back(dataset, rows[row][0].text);
    }
    const auto top = margin + (static_cast<int>(legends.size()) + columns - 1) / columns * row_height;
    const auto padding = FromDIP(12);
    if (right - left <= 2 * padding || bottom - top <= 2 * padding) return;
    const auto x_at = [&](double fraction) { return left + padding + fraction * (right - left - 2 * padding); };
    const auto y_at = [&](double fraction) { return bottom - padding - fraction * (bottom - top - 2 * padding); };
    // Dashed gridlines at the ticks of both niced scales, captioned in the secondary text colour.
    dc.SetPen(dashed_pen<3>(ink.palette.line, FromDIP(1)));
    dc.SetTextForeground(ink.palette.sub);
    const TickFit fit{static_cast<double>(size.x - margin - left), static_cast<double>(FromDIP(60)),
                      static_cast<double>(FromDIP(4))};
    const auto placed = fit_axis_ticks(
        layout.x, fit, [&](double fraction) { return x_at(fraction) - left; },
        [&](const wxString& caption) { return dc.GetTextExtent(caption).x; });
    for (const auto& tick : placed) {
        const auto x = left + pixel(tick.x);
        dc.DrawLine(x, top, x, bottom);
        dc.DrawText(tick.caption, left + pixel(tick.left), bottom + FromDIP(6));
    }
    for (const auto& tick : layout.y.ticks(vertical_tick_count(bottom - top - 2 * padding, FromDIP(40)))) {
        const auto y = pixel(y_at(tick.fraction));
        const auto extent = dc.GetTextExtent(tick.caption);
        dc.DrawLine(left, y, right, y);
        dc.DrawText(tick.caption, left - extent.x - FromDIP(8), y - extent.y / 2);
    }
    dc.SetPen(wxPen(baseline_colour(ink.background, ink.foreground), FromDIP(1)));
    dc.DrawLine(left, bottom, right, bottom);
    // Upstream keeps the zero gridline solid when the domain spans negative values.
    if (layout.y.low < 0 && layout.y.high > 0) {
        const auto y = pixel(y_at(layout.y.unit(0)));
        dc.DrawLine(left, y, right, y);
    }
    dc.DrawText(data_.x_label, left + (right - left - dc.GetTextExtent(data_.x_label).x) / 2,
                size.y - dc.GetCharHeight() - 3);
    if (!data_.y_label.empty()) dc.DrawRotatedText(data_.y_label, 4, bottom, 90);
    dc.SetTextForeground(ink.foreground);
    dc.SetPen(*wxTRANSPARENT_PEN);
    for (std::size_t index = 0; index < legends.size(); ++index) {
        const int x = left + (static_cast<int>(index) % columns) * legend_width;
        const int y = margin + (static_cast<int>(index) / columns) * row_height;
        dc.SetBrush(wxBrush(ink.colour(legends[index].first)));
        dc.DrawRectangle(x, y + 3, FromDIP(9), FromDIP(9));
        auto caption = legends[index].second;
        if (caption.length() > 12) caption = caption.Left(11) + "…";
        dc.DrawText(caption, x + FromDIP(15), y);
    }

    const auto active = highlight_ && *highlight_ < layout.points.size() ? highlight_ : std::nullopt;
    const auto x_name = data_.x_label.empty() ? wxString("X") : data_.x_label;
    const auto y_name = data_.y_label.empty() ? wxString("Y") : data_.y_label;
    const auto dot = [&](std::size_t index) {
        const auto& point = layout.points[index];
        auto colour = ink.colour(point.dataset);
        double radius = FromDIP(3) + point.size * FromDIP(7);
        // Upstream grows the hovered dot and dims the other datasets.
        if (active && index == *active) radius *= 1.5;
        if (active && layout.points[*active].dataset != point.dataset) colour = with_alpha(colour, 0.3);
        const CurvePoint centre{x_at(point.x), y_at(point.y)};
        gc.SetPen(*wxTRANSPARENT_PEN);
        gc.SetBrush(wxBrush(colour));
        gc.DrawEllipse(centre.x - radius, centre.y - radius, 2 * radius, 2 * radius);
        return std::pair{centre, radius};
    };
    for (std::size_t index = 0; index < layout.points.size(); ++index) {
        const auto [centre, radius] = dot(index);
        const auto& row = rows[index + 1];
        const auto& colour = ink.colour(layout.points[index].dataset);
        ChartTarget target;
        target.anchor = centre;
        target.reach = radius + FromDIP(4);
        target.tip.label = row[0].text;
        target.tip.items = {value_item(x_name, row[1].number, colour), value_item(y_name, row[2].number, colour)};
        targets_.push_back(std::move(target));
    }
    // The active dot goes on top of any it overlaps.
    if (active) dot(*active);
}

void ChartCanvas::paint_radar(wxDC& dc, wxGraphicsContext& gc, const Ink& ink) {
    const auto& rows = data_.rows;
    const auto margin = FromDIP(12);
    const auto layout = layout_radar(rows);
    const auto categories = rows.empty() ? 0 : rows.front().size();
    if (categories < 3 || !layout.has_sample) {
        dc.DrawText(categories < 3 ? "Radar chart needs three or more axes" : "No radar values to display", margin,
                    margin);
        return;
    }
    const auto size = GetClientSize();
    // The legend takes room for its widest caption, from a quarter to half of the width.
    int widest = 0;
    for (std::size_t series = 1; series < rows.size(); ++series) {
        widest = std::max(widest, dc.GetTextExtent(rows[series][0].text.Left(48)).x);
    }
    const auto legend_left = std::clamp(size.x - margin - FromDIP(15) - widest, size.x / 2, size.x * 3 / 4);
    const auto axis_margin = FromDIP(52);
    const double radius = std::min(legend_left / 2 - axis_margin, size.y / 2 - margin - dc.GetCharHeight());
    if (radius <= 0) return;
    const CurvePoint centre{legend_left / 2.0, size.y / 2.0};
    const auto angle_of = [&](double axis) { return 2 * std::numbers::pi * axis / categories - std::numbers::pi / 2; };
    const auto position = [&](std::size_t axis, double fraction) {
        return toward(centre, radius * fraction, angle_of(static_cast<double>(axis)));
    };
    const auto grid = mix(ink.background, ink.foreground, 1.0 / 3);
    gc.SetPen(wxPen(grid));
    gc.SetBrush(*wxTRANSPARENT_BRUSH);
    for (int level = 1; level <= 4; ++level) {
        auto path = gc.CreatePath();
        for (std::size_t axis = 0; axis < categories; ++axis) {
            const auto vertex = position(axis, level / 4.0);
            axis == 0 ? path.MoveToPoint(vertex.x, vertex.y) : path.AddLineToPoint(vertex.x, vertex.y);
        }
        path.CloseSubpath();
        gc.StrokePath(path);
    }
    const auto label_step = std::max<std::size_t>(
        1, static_cast<std::size_t>(
               std::ceil(categories * FromDIP(52) / (2 * std::numbers::pi * (radius + FromDIP(10))))));
    for (std::size_t axis = 0; axis < categories; ++axis) {
        const auto end = position(axis, 1);
        gc.StrokeLine(centre.x, centre.y, end.x, end.y);
        if (axis % label_step) continue;
        auto caption = rows[0][axis].text;
        if (caption.length() > 10) caption = caption.Left(9) + "…";
        const auto extent = dc.GetTextExtent(caption);
        const auto label = position(axis, 1 + FromDIP(10) / radius);
        const auto x = label.x > centre.x + 5 ? label.x : (label.x < centre.x - 5 ? label.x - extent.x : label.x - extent.x / 2.0);
        dc.DrawText(caption, pixel(x), pixel(label.y - extent.y / 2.0));
    }

    for (std::size_t series = 0; series < layout.radii.size(); ++series) {
        const auto& values = layout.radii[series];
        const auto& colour = ink.colour(series);
        gc.SetPen(gc.CreatePen(wxGraphicsPenInfo(colour).Width(FromDIP(2)).Join(wxJOIN_ROUND).Cap(wxCAP_ROUND)));
        for (std::size_t axis = 0; axis < categories; ++axis) {
            const auto next = (axis + 1) % categories;
            if (!values[axis] || !values[next]) continue;
            const auto from = position(axis, *values[axis]);
            const auto to = position(next, *values[next]);
            gc.StrokeLine(from.x, from.y, to.x, to.y);
        }
        gc.SetPen(*wxTRANSPARENT_PEN);
        gc.SetBrush(wxBrush(colour));
        const double dot = FromDIP(3);
        for (std::size_t axis = 0; axis < categories; ++axis) {
            if (!values[axis]) continue;
            const auto vertex = position(axis, *values[axis]);
            gc.DrawEllipse(vertex.x - dot, vertex.y - dot, 2 * dot, 2 * dot);
        }
        const int legend_y = margin + static_cast<int>(series) * (dc.GetCharHeight() + FromDIP(6));
        if (legend_y + dc.GetCharHeight() <= size.y) {
            dc.SetPen(*wxTRANSPARENT_PEN);
            dc.SetBrush(wxBrush(colour));
            dc.DrawRectangle(legend_left, legend_y + 3, FromDIP(9), FromDIP(9));
            const auto caption_left = legend_left + FromDIP(15);
            dc.DrawText(elide(dc, rows[series + 1][0].text, size.x - margin - caption_left, 48), caption_left,
                        legend_y);
        }
    }

    // One part per axis: the wedge around its spoke, and every series' value on it.
    const double half = std::numbers::pi / categories;
    for (std::size_t axis = 0; axis < categories; ++axis) {
        ChartTarget target;
        target.tip.label = rows[0][axis].text;
        const double angle = angle_of(static_cast<double>(axis));
        target.shape = sector(centre, 0, radius * 1.1, angle - half, angle + half);
        double reach = 0;
        for (std::size_t series = 0; series < layout.radii.size(); ++series) {
            const auto& cells = rows[series + 1];
            target.tip.items.push_back(value_item(cells[0].text, axis + 1 < cells.size() ? cells[axis + 1].number
                                                                                         : std::nullopt,
                                                  ink.colour(series)));
            reach = std::max(reach, layout.radii[series][axis].value_or(0));
        }
        target.anchor = position(axis, reach);
        targets_.push_back(std::move(target));
    }
    if (const auto active = highlight_; active && *active < categories) {
        const auto end = position(*active, 1);
        gc.SetPen(dashed_pen<4>(ink.palette.line, FromDIP(1)));
        gc.StrokeLine(centre.x, centre.y, end.x, end.y);
        for (std::size_t series = 0; series < layout.radii.size(); ++series) {
            if (const auto value = layout.radii[series][*active]) {
                paint_active_dot(gc, position(*active, *value), ink.colour(series), ink);
            }
        }
    }
    // Show the actual numeric range, especially when the centre represents
    // a negative minimum rather than zero.
    const auto low = tick_caption(layout.scale.low, layout.scale.magnitude);
    const auto high = tick_caption(layout.scale.high, layout.scale.magnitude);
    dc.DrawText("Centre: " + low + "   Outer: " + high, margin, size.y - dc.GetCharHeight() - 3);
}

} // namespace openui::wx::detail
