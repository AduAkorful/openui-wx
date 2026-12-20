#pragma once

#include "charts/chart_hover.hpp"
#include "charts/curve.hpp"
#include "controls/data_table.hpp"

#include <wx/control.h>
#include <wx/weakref.h>

#include <cstdint>
#include <optional>
#include <vector>

class wxBitmapButton;
class wxDC;
class wxGraphicsContext;
class wxKeyEvent;
class wxMouseEvent;
class wxScrollWinEvent;

namespace openui::wx::detail {

struct CalmPalette;
class ChartTooltip;

// What a chart shows: its rows as the runtime projects them, its axis labels, its kind and
// how its lines run.
struct ChartData {
    NativeRows rows;
    wxString x_label;
    wxString y_label;
    std::uint32_t flags = 0;
    ChartCurve curve = ChartCurve::natural;

    bool operator==(const ChartData&) const = default;
};

// The drawn plot of a chart. Pointing at a category, slice or point shows its values in a
// tooltip floating over the page and highlights it, as upstream does. While the plot has
// focus the arrow keys, Home and End move between the same parts, Escape puts the tooltip
// away, and the plot's accessible name carries the values of the part the keyboard is on. A
// tooltip past ten items lists them all after a click, or Enter or Space from the keyboard.
class ChartCanvas final : public wxControl {
public:
    explicit ChartCanvas(wxWindow* parent);
    ~ChartCanvas() override;

    void show(ChartData data);
    const ChartData& data() const { return data_; }

    bool AcceptsFocus() const override { return interactive_ && IsEnabled(); }
    bool AcceptsFocusFromKeyboard() const override { return AcceptsFocus(); }

private:
    struct Ink;

    void paint();
    // Draws the series legend across the top, and returns where the plot below it starts.
    int paint_legend(wxDC& dc, const Ink& ink, int left, int right) const;
    void paint_cartesian(wxDC& dc, wxGraphicsContext& gc, const Ink& ink);
    void paint_horizontal(wxDC& dc, wxGraphicsContext& gc, const Ink& ink);
    void paint_polar(wxDC& dc, wxGraphicsContext& gc, const Ink& ink);
    void paint_scatter(wxDC& dc, wxGraphicsContext& gc, const Ink& ink);
    void paint_radar(wxDC& dc, wxGraphicsContext& gc, const Ink& ink);
    void paint_active_dot(wxGraphicsContext& gc, CurvePoint centre, const wxColour& colour, const Ink& ink) const;

    void point(wxMouseEvent& event);
    void key(wxKeyEvent& event);
    void move_to(std::optional<std::size_t> index);
    // Shows, moves or hides the floating tooltip to match the active part.
    void sync_tooltip();
    void schedule_sync();
    void scrolled(wxScrollWinEvent& event);
    // Scrolls a horizontal chart's rows to the next row boundary up or down, as upstream's
    // scroll buttons snap to rows.
    void scroll_rows(int direction);
    // Places upstream's scroll buttons beside overflowing rows, each shown while it can scroll.
    void place_scroll_buttons(wxRect column);
    void toggle_expanded(std::size_t index);
    ChartTooltip* tooltip();
    // The part the pointer is on, or else the part the keyboard is on while the plot has focus.
    std::optional<std::size_t> active() const;
    wxString kind_name() const;
    void announce();

    ChartData data_;
    std::vector<ChartTarget> targets_;
    std::optional<std::size_t> hovered_;
    std::optional<std::size_t> focused_;
    // The part whose long tooltip lists every item.
    std::optional<std::size_t> expanded_;
    // The active part as the paint in progress draws it.
    std::optional<std::size_t> highlight_;
    CurvePoint pointer_;
    wxString announced_;
    wxWeakRef<ChartTooltip> tooltip_;
    std::vector<wxWeakRef<wxWindow>> scrollers_;
    // How far a horizontal chart's rows are scrolled, how far they can go, and a row's height.
    double scroll_ = 0;
    double scroll_max_ = 0;
    double scroll_step_ = 0;
    wxBitmapButton* scroll_up_ = nullptr;
    wxBitmapButton* scroll_down_ = nullptr;
    // Where the paint last put the scroll buttons' column, empty while the rows fit.
    wxRect scroll_column_;
    // The keyboard moved, so the paint scrolls its row into view.
    bool reveal_focus_ = false;
    bool sync_pending_ = false;
    bool interactive_ = false;
};

} // namespace openui::wx::detail
