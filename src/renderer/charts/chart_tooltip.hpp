#pragma once

#include "charts/chart_hover.hpp"

#include <wx/window.h>

#include <vector>

namespace openui::wx::detail {

// Upstream's chart tooltip, floating over the page as its portal does rather than clipped to
// the plot: a heading, then a swatch, name and value for each item, with rules between them.
// One or two items stack each name over its value. Past ten items it lists five and a line
// offering the rest; expanded, it lists them all, in columns when the page is too short.
// The pointer passes through it to the plot and the page.
class ChartTooltip final : public wxWindow {
public:
    // A child of `host`, the page it floats over.
    explicit ChartTooltip(wxWindow* host);

    // How the tooltip offers the items it leaves out: by a click, or by Enter for the keyboard.
    enum class Offer { click, key };

    // Shows `tip` beside `anchor`, in the host's coordinates, or above it when `above` is set,
    // flipped and shifted to stay inside the host as Floating UI places it.
    void show(const ChartTip& tip, wxPoint anchor, bool above, bool expanded, Offer offer);

    // Whether a tooltip for `tip` leaves items out until it is expanded.
    static bool truncates(const ChartTip& tip) { return tip.items.size() > 10; }

    bool AcceptsFocus() const override { return false; }
    bool AcceptsFocusFromKeyboard() const override { return false; }

private:
    struct Row {
        std::size_t item = 0;
        int column = 0;
        int y = 0;
    };

    void layout();
    void place();
    void paint();
    wxString footer() const;

    ChartTip tip_;
    wxPoint anchor_;
    bool above_ = false;
    bool expanded_ = false;
    Offer offer_ = Offer::click;
    bool passes_ = false;
    bool stacked_ = false;
    std::vector<Row> rows_;
    std::vector<int> column_widths_;
    int footer_y_ = -1;
};

} // namespace openui::wx::detail
