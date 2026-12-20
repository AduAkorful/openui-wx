#include "charts/chart_canvas.hpp"
#include "controls/display_panel.hpp"

#include "charts/axis_scale.hpp"
#include "charts/bar_layout.hpp"
#include "charts/chart_text.hpp"
#include "charts/chart_tooltip.hpp"
#include "charts/point_layout.hpp"
#include "charts/polar_layout.hpp"
#include "controls/page_host.hpp"
#include "runtime_ffi.hpp"
#include "theme/calm_theme.hpp"
#include "theme/vector_icons.hpp"

#if defined(__linux__) && defined(__WXGTK3__)
#include "platform/gtk_accessibility.hpp"
#endif

#include <wx/bmpbuttn.h>
#include <wx/dcbuffer.h>
#include <wx/dcgraph.h>
#include <wx/graphics.h>
#include <wx/scrolwin.h>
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
    return dark ? std::array<wxColour, 6>{wxColour(104, 184, 255), wxColour(255, 176, 99),  wxColour(123, 226, 176),
                                          wxColour(232, 158, 229), wxColour(255, 220, 119), wxColour(131, 214, 224)}
                : std::array<wxColour, 6>{wxColour(18, 99, 176),  wxColour(155, 55, 24), wxColour(23, 114, 72),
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
    for (int step = 0; step <= steps; ++step)
        polygon.push_back(toward(centre, outer, start + (end - start) * step / steps));
    if (inner > 0) {
        for (int step = steps; step >= 0; --step)
            polygon.push_back(toward(centre, inner, start + (end - start) * step / steps));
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
    for (std::size_t index = 1; index < polygon.size(); ++index)
        path.AddLineToPoint(polygon[index].x, polygon[index].y);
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

// A category's sample in a series, if it has one.
std::optional<double> sample_at(const NativeRows& rows, std::size_t series, std::size_t category) {
    const auto categories = rows.empty() ? 0 : rows.front().size();
    return category < categories && category + 1 < rows[series].size() ? rows[series][category + 1].number
                                                                       : std::nullopt;
}

// The largest size of any sample, or nothing when the chart has no samples.
std::optional<double> largest_sample(const NativeRows& rows) {
    std::optional<double> largest;
    const auto categories = rows.empty() ? 0 : rows.front().size();
    for (std::size_t series = 1; series < rows.size(); ++series) {
        for (std::size_t category = 0; category < categories; ++category) {
            if (const auto number = sample_at(rows, series, category))
                largest = std::max(largest.value_or(0), std::abs(*number));
        }
    }
    return largest;
}

// A horizontal bar, its corners rounded at the ends `start` and `end` name.
void fill_bar(wxGraphicsContext& gc, double x, double y, double width, double height, double radius, bool start,
              bool end) {
    radius = std::max(0.0, std::min({radius, width / 2, height / 2}));
    const double left = start ? radius : 0;
    const double right = end ? radius : 0;
    auto path = gc.CreatePath();
    path.MoveToPoint(x + left, y);
    path.AddLineToPoint(x + width - right, y);
    if (end) path.AddArcToPoint(x + width, y, x + width, y + radius, radius);
    path.AddLineToPoint(x + width, y + height - right);
    if (end) path.AddArcToPoint(x + width, y + height, x + width - radius, y + height, radius);
    path.AddLineToPoint(x + left, y + height);
    if (start) path.AddArcToPoint(x, y + height, x, y + height - radius, radius);
    path.AddLineToPoint(x, y + left);
    if (start) path.AddArcToPoint(x, y, x + radius, y, radius);
    path.CloseSubpath();
    gc.FillPath(path);
}

// Every way a page scrolls, each of which moves a plot under its floating tooltip.
const std::array<wxEventTypeTag<wxScrollWinEvent>, 8> scroll_events{
    wxEVT_SCROLLWIN_THUMBTRACK, wxEVT_SCROLLWIN_THUMBRELEASE, wxEVT_SCROLLWIN_LINEUP, wxEVT_SCROLLWIN_LINEDOWN,
    wxEVT_SCROLLWIN_PAGEUP,     wxEVT_SCROLLWIN_PAGEDOWN,     wxEVT_SCROLLWIN_TOP,    wxEVT_SCROLLWIN_BOTTOM};

#if defined(__linux__) && defined(__WXGTK3__)
// Announces the plot as a chart, with a hint on how to read it, to screen readers through ATK.
void expose_chart(GtkWidget* widget) {
    const auto& atk = GtkAccessibility::get();
    atk.set_role(widget, atk.role("chart"));
    set_gtk_accessible_description(widget, "Use the arrow keys to read each value");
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
            sync_tooltip();
        }
        event.Skip();
    });
    // Upstream offers the items a long tooltip leaves out to a click. A second click soon
    // after arrives as a double click, and lists five again.
    const auto clicked = [this](wxMouseEvent& event) {
        if (hovered_ && *hovered_ < targets_.size() && ChartTooltip::truncates(targets_[*hovered_].tip)) {
            toggle_expanded(*hovered_);
        }
        event.Skip();
    };
    Bind(wxEVT_LEFT_DOWN, clicked);
    Bind(wxEVT_LEFT_DCLICK, clicked);
    Bind(wxEVT_MOUSEWHEEL, [this](wxMouseEvent& event) {
        // A horizontal chart taller than its plot scrolls its rows a row a notch, as upstream
        // snaps to rows, until an end lets the page scroll on.
        if (scroll_max_ > 0 && event.GetWheelAxis() == wxMOUSE_WHEEL_VERTICAL) {
            const double notches = -static_cast<double>(event.GetWheelRotation()) / std::max(1, event.GetWheelDelta());
            const auto next = std::clamp(scroll_ + notches * scroll_step_, 0.0, scroll_max_);
            if (next != scroll_) {
                scroll_ = next;
                hovered_.reset();
                Refresh();
                sync_tooltip();
                return;
            }
        }
        // The page scrolls the plot out from under the pointer.
        if (hovered_) {
            hovered_.reset();
            Refresh();
            sync_tooltip();
        }
        event.Skip();
    });
    Bind(wxEVT_KEY_DOWN, &ChartCanvas::key, this);
    // Upstream's extra-small secondary icon buttons beside rows that overflow, Scroll up and
    // Scroll down, each hidden while it cannot scroll further.
    const auto scroll_button = [this](const char* name, int direction) {
        auto* button = new wxBitmapButton(this, wxID_ANY, wxBitmapBundle{}, wxDefaultPosition, FromDIP(wxSize(28, 28)));
        button->SetName(name);
        button->SetToolTip(name);
        button->Hide();
        button->Bind(wxEVT_BUTTON, [this, direction](wxCommandEvent&) { scroll_rows(direction); });
        return button;
    };
    scroll_up_ = scroll_button("Scroll up", -1);
    scroll_down_ = scroll_button("Scroll down", 1);
    Bind(wxEVT_SET_FOCUS, [this](wxFocusEvent& event) {
        Refresh();
        event.Skip();
    });
    Bind(wxEVT_KILL_FOCUS, [this](wxFocusEvent& event) {
        Refresh();
        // Focus may leave for a page that hides the plot, which then paints no more.
        sync_tooltip();
        event.Skip();
    });
    Bind(wxEVT_SHOW, [this](wxShowEvent& event) {
        schedule_sync();
        event.Skip();
    });
#if defined(__linux__) && defined(__WXGTK3__)
    expose_chart(GetHandle());
#endif
}

ChartCanvas::~ChartCanvas() {
    for (auto& scroller : scrollers_) {
        if (!scroller) continue;
        for (const auto type : scroll_events) scroller->Unbind(type, &ChartCanvas::scrolled, this);
    }
    if (tooltip_) tooltip_->Destroy();
}

void ChartCanvas::scrolled(wxScrollWinEvent& event) {
    // The page moved the plot, and with it the tooltip's anchor.
    schedule_sync();
    event.Skip();
}

void ChartCanvas::scroll_rows(int direction) {
    if (scroll_max_ <= 0 || scroll_step_ <= 0) return;
    // The next row boundary past the current one, so a part-scrolled row snaps into place.
    const double rows = scroll_ / scroll_step_;
    const double next = direction < 0 ? std::ceil(rows - 1e-6) - 1 : std::floor(rows + 1e-6) + 1;
    scroll_ = std::clamp(next * scroll_step_, 0.0, scroll_max_);
    hovered_.reset();
    Refresh();
    sync_tooltip();
}

void ChartCanvas::place_scroll_buttons(wxRect column) {
    if (column == scroll_column_
        && (column.IsEmpty()
            || (scroll_up_->IsShown() == (scroll_ > 0) && scroll_down_->IsShown() == (scroll_ < scroll_max_)))) {
        return;
    }
    scroll_column_ = column;
    // Moving windows from inside a paint would paint again, so they move just after it.
    CallAfter([this] {
        const auto column = scroll_column_;
        const auto ink = calm_palette().ink;
        for (auto* button : {scroll_up_, scroll_down_}) {
            const bool up = button == scroll_up_;
            const bool can = !column.IsEmpty() && (up ? scroll_ > 0 : scroll_ < scroll_max_);
            if (can && !button->GetBitmap().IsOk())
                button->SetBitmap(vector_icon(up ? "chevron-up" : "chevron-down", 14, ink));
            if (can) {
                const auto size = button->GetSize();
                button->Move(column.x + (column.width - size.x) / 2, up ? column.y : column.GetBottom() - size.y + 1);
            }
            button->Show(can);
        }
    });
}

void ChartCanvas::schedule_sync() {
    if (std::exchange(sync_pending_, true)) return;
    CallAfter([this] { sync_tooltip(); });
}

void ChartCanvas::toggle_expanded(std::size_t index) {
    expanded_ = expanded_ == index ? std::nullopt : std::optional<std::size_t>(index);
    sync_tooltip();
}

ChartTooltip* ChartCanvas::tooltip() {
    if (tooltip_) return tooltip_.get();
    // The tooltip floats over the renderer's page, the panel the plot's widgets live in.
    auto* host = page_host(*this);
    tooltip_ = new ChartTooltip(host);
    tooltip_->SetFont(GetFont());
    for (auto* window = GetParent(); window && window != host->GetParent(); window = window->GetParent()) {
        if (!wxDynamicCast(window, wxScrolledWindow)) continue;
        for (const auto type : scroll_events) window->Bind(type, &ChartCanvas::scrolled, this);
        scrollers_.emplace_back(window);
    }
    return tooltip_.get();
}

void ChartCanvas::sync_tooltip() {
    sync_pending_ = false;
    const auto index = active();
    if (!index || !IsShownOnScreen()) {
        expanded_.reset();
        if (tooltip_ && tooltip_->IsShown()) tooltip_->Hide();
        return;
    }
    if (expanded_ != index) expanded_.reset();
    auto* floating = tooltip();
    const auto& target = targets_[*index];
    const bool pointed = hovered_ == index;
    const auto at = pointed ? pointer_ : target.anchor;
    const auto anchor = floating->GetParent()->ScreenToClient(ClientToScreen(wxPoint(pixel(at.x), pixel(at.y))));
    floating->show(target.tip, anchor, target.above, expanded_ == index,
                   pointed ? ChartTooltip::Offer::click : ChartTooltip::Offer::key);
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
    case WXK_RETURN:
    case WXK_NUMPAD_ENTER:
    case WXK_SPACE:
        if (focused_ && *focused_ < targets_.size() && ChartTooltip::truncates(targets_[*focused_].tip)) {
            toggle_expanded(*focused_);
            return;
        }
        break;
    case WXK_ESCAPE:
        // An expanded tooltip collapses first.
        if (expanded_) {
            toggle_expanded(*expanded_);
            return;
        }
        // With no tooltip up, Escape goes on to close a dialog or menu around the chart.
        if (focused_) {
            move_to(std::nullopt);
            return;
        }
        break;
    default: break;
    }
    // A key the plot leaves to the page, such as Page Down, may scroll it.
    schedule_sync();
    event.Skip();
}

void ChartCanvas::move_to(std::optional<std::size_t> index) {
    focused_ = index;
    reveal_focus_ = true;
    // The keyboard takes over from the pointer until the pointer moves again.
    hovered_.reset();
    announce();
    Refresh();
}

void ChartCanvas::paint() {
    wxAutoBufferedPaintDC buffer(this);
    wxGCDC dc(buffer);
    auto* gc = dc.GetGraphicsContext();
    // Upstream's charts are see-through, showing the card or page behind them.
    const auto background = shown_background(*this);
    Ink ink{background, wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT), {}, calm_palette()};
    ink.series = chart_colours(ink.background);
    dc.SetFont(GetFont());
    dc.SetBackground(wxBrush(ink.background));
    dc.Clear();
    dc.SetTextForeground(ink.foreground);
    if (!gc) return;

    // Painting lays the parts out again in the same order, so the active index carries over.
    highlight_ = active();
    targets_.clear();
    scroll_max_ = 0;
    if (data_.flags & polar_chart) {
        paint_polar(dc, *gc, ink);
    } else if (data_.flags & scatter_chart) {
        paint_scatter(dc, *gc, ink);
    } else if (data_.flags & radar_chart) {
        paint_radar(dc, *gc, ink);
    } else if (data_.flags & horizontal_chart) {
        paint_horizontal(dc, *gc, ink);
    } else {
        paint_cartesian(dc, *gc, ink);
    }
    if (hovered_ && *hovered_ >= targets_.size()) hovered_.reset();
    if (focused_ && *focused_ >= targets_.size()) {
        focused_ = targets_.empty() ? std::nullopt : std::optional<std::size_t>(targets_.size() - 1);
    }
    // The tooltip floats over the page in a window of its own, placed once the parts are laid out.
    schedule_sync();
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
    // Upstream's active dot: a ring in the background colour around a dot in the series colour.
    const double outer = FromDIP(4);
    const double inner = FromDIP(2);
    gc.SetPen(wxPen(ink.palette.line, FromDIP(1)));
    gc.SetBrush(wxBrush(ink.background));
    gc.DrawEllipse(centre.x - outer, centre.y - outer, 2 * outer, 2 * outer);
    gc.SetPen(*wxTRANSPARENT_PEN);
    gc.SetBrush(wxBrush(colour));
    gc.DrawEllipse(centre.x - inner, centre.y - inner, 2 * inner, 2 * inner);
}

int ChartCanvas::paint_legend(wxDC& dc, const Ink& ink, int left, int right) const {
    // One swatch and name a series, in as many columns as fit over the plot.
    const auto& rows = data_.rows;
    const auto margin = FromDIP(12);
    const auto width = FromDIP(112);
    const auto columns = std::max(1, (right - left) / width);
    const auto height = dc.GetCharHeight() + FromDIP(4);
    const auto legends = static_cast<int>(rows.size()) - 1;
    for (int legend = 0; legend < legends; ++legend) {
        const auto x = left + (legend % columns) * width;
        const auto y = margin + (legend / columns) * height;
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.SetBrush(wxBrush(ink.colour(static_cast<std::size_t>(legend))));
        dc.DrawRectangle(x, y + 3, FromDIP(9), FromDIP(9));
        auto caption = rows[static_cast<std::size_t>(legend) + 1].front().text;
        if (caption.length() > 12) caption = caption.Left(11) + "…";
        dc.DrawText(caption, x + FromDIP(15), y);
    }
    return margin + ((legends + columns - 1) / columns) * height;
}

void ChartCanvas::paint_cartesian(wxDC& dc, wxGraphicsContext& gc, const Ink& ink) {
    const auto& rows = data_.rows;
    const auto categories = rows.empty() ? 0 : rows.front().size();
    const auto sample = [&](std::size_t series, std::size_t category) { return sample_at(rows, series, category); };
    const auto largest = largest_sample(rows);
    const auto margin = FromDIP(12);
    if (!largest || categories == 0) {
        dc.DrawText("No chart values to display", margin, margin);
        return;
    }

    const double magnitude = *largest == 0 ? 1 : *largest;
    const bool line = data_.flags & line_chart;
    const bool area = data_.flags & area_chart;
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
    const auto left = FromDIP(data_.y_label.empty() ? 64 : 80);
    const auto right = size.x - margin;
    const auto bottom = size.y - FromDIP(data_.x_label.empty() ? 35 : 55);
    const auto top = paint_legend(dc, ink, left, right);
    if (right <= left || bottom <= top) return;

    const auto y_at = [&](double value) { return bottom - (value - low) / (high - low) * (bottom - top); };
    const auto band = static_cast<double>(right - left) / categories;
    const auto centre = [&](std::size_t category) { return left + (category + 0.5) * band; };
    const auto zero = y_at(0.0);
    // Upstream draws a dashed gridline at every tick and captions it in the secondary text colour.
    dc.SetPen(dashed_pen<3>(ink.palette.line, FromDIP(1)));
    dc.SetTextForeground(ink.palette.sub);
    for (const auto& tick : scale.ticks(vertical_tick_count(bottom - top, FromDIP(40)))) {
        const auto y = pixel(bottom - tick.fraction * (bottom - top));
        const auto extent = dc.GetTextExtent(tick.caption);
        dc.DrawLine(left, y, right, y);
        dc.DrawText(tick.caption, left - extent.x - FromDIP(8), y - extent.y / 2);
    }
    dc.SetPen(wxPen(baseline_colour(ink.background, ink.foreground), FromDIP(1)));
    dc.DrawLine(left, pixel(zero), right, pixel(zero));
    const auto label_step = std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(FromDIP(54) / band)));
    for (std::size_t category = 0; category < categories; category += label_step) {
        const auto& text = rows.front()[category].text;
        const auto caption = text.length() > 9 ? text.Left(8) + "…" : text;
        dc.DrawText(caption, pixel(centre(category)) - dc.GetTextExtent(caption).x / 2, bottom + 4);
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
            target.tip.items.push_back(
                value_item(rows[series].front().text, sample(series, category), ink.colour(series - 1)));
        }
        const double start = left + category * band;
        target.shape = rectangle(start, top, band, bottom - top);
        target.anchor = CurvePoint{centre(category), static_cast<double>(bottom)};
    }
    const auto active = highlight_ && *highlight_ < categories ? highlight_ : std::nullopt;
    if (active && !line) {
        // Upstream marks the hovered category with a faint band across the plot.
        const auto& corner = targets[*active].shape;
        paint_rounded(gc, {corner[0].x, corner[0].y, corner[2].x - corner[0].x, corner[2].y - corner[0].y}, FromDIP(4),
                      with_alpha(ink.foreground, 0.04));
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
            dc.SetBrush(wxBrush(ink.colour(segment.series)));
            const auto offset = (segment.category + 0.1) * band + segment.slot * width;
            auto& anchor = targets[segment.category].anchor;
            const auto start = pixel(y_at(segment.from));
            const auto end = pixel(y_at(segment.to));
            anchor.y = std::min<double>(anchor.y, std::min(start, end));
            dc.DrawRectangle(left + static_cast<int>(offset), std::min(start, end),
                             std::max(1, static_cast<int>(width) - 1), std::max(1, std::abs(end - start)));
        }
    }
    if (line && active) {
        // Upstream's crosshair: a dashed line through the category, and a dot on every series.
        const double x = std::floor(centre(*active)) + 0.5;
        gc.SetPen(dashed_pen<4>(ink.palette.line, FromDIP(1)));
        // A thin line sits on a pixel's centre; the context may already shift it there.
        const double guide = gc.ShouldOffset() ? x - 0.5 : x;
        gc.StrokeLine(guide, top, guide, bottom);
        for (std::size_t series = 1; series < rows.size(); ++series) {
            if (const auto number = sample(series, *active)) {
                paint_active_dot(gc, {centre(*active), y_at(*number / magnitude)}, ink.colour(series - 1), ink);
            }
        }
    }
    targets_.insert(targets_.end(), std::make_move_iterator(targets.begin()), std::make_move_iterator(targets.end()));
}

void ChartCanvas::paint_horizontal(wxDC& dc, wxGraphicsContext& gc, const Ink& ink) {
    const auto& rows = data_.rows;
    const auto categories = rows.empty() ? 0 : rows.front().size();
    const auto largest = largest_sample(rows);
    const auto margin = FromDIP(12);
    if (!largest || categories == 0) {
        dc.DrawText("No chart values to display", margin, margin);
        return;
    }
    const double magnitude = *largest == 0 ? 1 : *largest;
    const auto bars = layout_bars(rows, magnitude);
    // Upstream's value scale is zero-anchored and niced, so its ticks fall on round values.
    const auto scale = NumericScale{magnitude, bars.low, bars.low == bars.high ? 1 : bars.high, std::nullopt}.niced();
    const auto size = GetClientSize();
    const auto left = margin + (data_.y_label.empty() ? 0 : FromDIP(18));
    const auto top = paint_legend(dc, ink, left, size.x - margin);
    const auto bottom = size.y - FromDIP(data_.x_label.empty() ? 35 : 55);
    if (bottom <= top) return;

    // Upstream's rows: each category's label above its bars, at a fixed height, scrolling
    // under a fixed value axis once they outgrow the plot.
    const auto geometry = horizontal_rows(categories, bars.slots,
                                          std::max(dc.GetCharHeight() + FromDIP(8), FromDIP(24)), GetDPIScaleFactor());
    const double body = bottom - top;
    const double inset = FromDIP(10);
    const bool overflow = geometry.content > body;
    scroll_max_ = overflow ? geometry.content + 2 * inset - body : 0;
    scroll_step_ = geometry.group;
    if (reveal_focus_ && focused_ && *focused_ < categories && overflow) {
        // The keyboard's row scrolls into view.
        const double row = inset + *focused_ * geometry.group;
        if (row < scroll_ + inset) scroll_ = row - inset;
        if (row + geometry.group > scroll_ + body - inset) scroll_ = row + geometry.group - body + inset;
    }
    reveal_focus_ = false;
    scroll_ = std::clamp(scroll_, 0.0, scroll_max_);
    const double first = overflow ? top + inset - scroll_ : top + (body - geometry.content) / 2;
    // Rows that overflow keep upstream's 36-pixel column of scroll buttons beside them.
    const auto column = overflow ? FromDIP(36) : 0;
    const auto right = size.x - margin - column;
    place_scroll_buttons(overflow ? wxRect(size.x - column, static_cast<int>(top), column, static_cast<int>(body))
                                  : wxRect{});
    if (right <= left) return;
    const auto x_at = [&](double value) {
        return left + (value - scale.low) / (scale.high - scale.low) * (right - left);
    };

    // Upstream draws a dashed gridline at every tick and captions it in the secondary text colour.
    dc.SetPen(dashed_pen<3>(ink.palette.line, FromDIP(1)));
    dc.SetTextForeground(ink.palette.sub);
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
    dc.SetPen(wxPen(baseline_colour(ink.background, ink.foreground), FromDIP(1)));
    dc.DrawLine(left, bottom, right, bottom);
    dc.DrawLine(pixel(x_at(0)), top, pixel(x_at(0)), bottom);
    dc.DrawText(data_.x_label, left + (right - left - dc.GetTextExtent(data_.x_label).x) / 2,
                size.y - dc.GetCharHeight() - 3);
    if (!data_.y_label.empty()) dc.DrawRotatedText(data_.y_label, 4, bottom, 90);

    // A stack rounds only its outer end: the last segment drawn in each direction.
    std::vector<bool> outer(bars.segments.size());
    {
        std::vector<std::pair<std::size_t, bool>> seen;
        for (auto index = bars.segments.size(); index-- > 0;) {
            const auto& segment = bars.segments[index];
            const std::pair key{segment.category * bars.slots + segment.slot, segment.to < segment.from};
            if (std::find(seen.begin(), seen.end(), key) != seen.end()) continue;
            seen.push_back(key);
            outer[index] = true;
        }
    }

    // One part per category: its row, and its value for every series.
    std::vector<ChartTarget> targets(categories);
    const auto active = highlight_ && *highlight_ < categories ? highlight_ : std::nullopt;
    const auto row_top = [&](std::size_t category) { return first + category * geometry.group; };
    for (std::size_t category = 0; category < categories; ++category) {
        auto& target = targets[category];
        target.tip.label = rows.front()[category].text;
        for (std::size_t series = 1; series < rows.size(); ++series) {
            target.tip.items.push_back(
                value_item(rows[series].front().text, sample_at(rows, series, category), ink.colour(series - 1)));
        }
        // A row scrolled out of the plot takes no pointer.
        const double from = std::max<double>(row_top(category), top);
        const double to = std::min<double>(row_top(category) + geometry.group, bottom);
        target.shape = to > from ? rectangle(left, from, right - left, to - from) : rectangle(0, 0, 0, 0);
        target.anchor = {x_at(0),
                         std::clamp(row_top(category) + geometry.bar_top(0) + geometry.bar / 2,
                                    static_cast<double>(top), static_cast<double>(bottom))};
    }

    dc.SetClippingRegion(0, top, size.x, bottom - top);
    if (active) {
        // Upstream marks the hovered category with a faint band across its row.
        paint_rounded(gc,
                      {static_cast<double>(left), row_top(*active), static_cast<double>(right - left),
                       geometry.group - FromDIP(8)},
                      FromDIP(4), with_alpha(ink.foreground, 0.04));
    }
    const auto label_x = left + FromDIP(10);
    for (std::size_t category = 0; category < categories; ++category) {
        const auto y = row_top(category);
        if (y > bottom || y + geometry.group < top) continue;
        // As upstream, a long name is cut short with an ellipsis at the plot's edge.
        const auto caption = elide(dc, rows.front()[category].text, right - label_x, 1024);
        dc.DrawText(caption, label_x, pixel(y + (geometry.label - dc.GetCharHeight()) / 2));
    }
    gc.SetPen(*wxTRANSPARENT_PEN);
    for (std::size_t index = 0; index < bars.segments.size(); ++index) {
        const auto& segment = bars.segments[index];
        const auto y = row_top(segment.category) + geometry.bar_top(segment.slot);
        if (y > bottom || y + geometry.bar < top) continue;
        auto colour = ink.colour(segment.series);
        // A hovered row dims the others, as upstream does.
        if (active && segment.category != *active) colour = with_alpha(colour, 0.4);
        gc.SetBrush(wxBrush(colour));
        const auto start = x_at(segment.from);
        const auto end = x_at(segment.to);
        const bool negative = segment.to < segment.from;
        fill_bar(gc, std::min(start, end), y, std::max(1.0, std::abs(end - start)), geometry.bar, FromDIP(4),
                 negative && outer[index], !negative && outer[index]);
        auto& anchor = targets[segment.category].anchor;
        anchor.x = std::max(anchor.x, std::max(start, end));
    }
    dc.DestroyClippingRegion();

    dc.SetTextForeground(ink.foreground);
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
    const bool negative = std::any_of(rows[1].begin() + 1, rows[1].end(),
                                      [](const NativeCell& cell) { return cell.number && *cell.number < 0; });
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
        dc.DrawText(elide(dc, rows.front()[category].text, number_left - caption_left - FromDIP(6), 48), caption_left,
                    y);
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
    const auto label_step =
        std::max<std::size_t>(1,
                              static_cast<std::size_t>(std::ceil(categories * FromDIP(52)
                                                                 / (2 * std::numbers::pi * (radius + FromDIP(10))))));
    for (std::size_t axis = 0; axis < categories; ++axis) {
        const auto end = position(axis, 1);
        gc.StrokeLine(centre.x, centre.y, end.x, end.y);
        if (axis % label_step) continue;
        auto caption = rows[0][axis].text;
        if (caption.length() > 10) caption = caption.Left(9) + "…";
        const auto extent = dc.GetTextExtent(caption);
        const auto label = position(axis, 1 + FromDIP(10) / radius);
        const auto x =
            label.x > centre.x + 5 ? label.x : (label.x < centre.x - 5 ? label.x - extent.x : label.x - extent.x / 2.0);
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
            target.tip.items.push_back(value_item(
                cells[0].text, axis + 1 < cells.size() ? cells[axis + 1].number : std::nullopt, ink.colour(series)));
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
