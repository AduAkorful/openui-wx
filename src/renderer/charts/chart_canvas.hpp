#pragma once

#include "charts/chart_hover.hpp"
#include "charts/curve.hpp"
#include "controls/data_table.hpp"

#include <wx/control.h>

#include <cstdint>
#include <optional>
#include <vector>

class wxDC;
class wxGraphicsContext;
class wxKeyEvent;
class wxMouseEvent;

namespace openui::wx::detail {

struct CalmPalette;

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
// tooltip and highlights it, as upstream does. While the plot has focus the arrow keys, Home
// and End move between the same parts, Escape puts the tooltip away, and the plot's
// accessible name carries the values of the part the keyboard is on.
class ChartCanvas final : public wxControl {
public:
    explicit ChartCanvas(wxWindow* parent);

    void show(ChartData data);
    const ChartData& data() const { return data_; }

    bool AcceptsFocus() const override { return interactive_ && IsEnabled(); }
    bool AcceptsFocusFromKeyboard() const override { return AcceptsFocus(); }

private:
    struct Ink;

    void paint();
    void paint_cartesian(wxDC& dc, wxGraphicsContext& gc, const Ink& ink);
    void paint_polar(wxDC& dc, wxGraphicsContext& gc, const Ink& ink);
    void paint_scatter(wxDC& dc, wxGraphicsContext& gc, const Ink& ink);
    void paint_radar(wxDC& dc, wxGraphicsContext& gc, const Ink& ink);
    void paint_tooltip(wxDC& dc, wxGraphicsContext& gc, const ChartTarget& target, CurvePoint anchor,
                       const CalmPalette& palette);
    void paint_active_dot(wxGraphicsContext& gc, CurvePoint centre, const wxColour& colour, const Ink& ink) const;

    void point(wxMouseEvent& event);
    void key(wxKeyEvent& event);
    void move_to(std::optional<std::size_t> index);
    // The part the pointer is on, or else the part the keyboard is on while the plot has focus.
    std::optional<std::size_t> active() const;
    wxString kind_name() const;
    void announce();

    ChartData data_;
    std::vector<ChartTarget> targets_;
    std::optional<std::size_t> hovered_;
    std::optional<std::size_t> focused_;
    // The active part as the paint in progress draws it.
    std::optional<std::size_t> highlight_;
    CurvePoint pointer_;
    wxString announced_;
    bool interactive_ = false;
};

} // namespace openui::wx::detail
