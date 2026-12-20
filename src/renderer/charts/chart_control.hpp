#pragma once

#include "controls/display_panel.hpp"

#include "controls/data_table.hpp"

#include <cstdint>

class wxButton;
class wxDataViewListCtrl;

namespace openui::wx::detail {

class ChartCanvas;

// A chart: its drawn plot, and a button that swaps the plot for a native table of its values.
class Chart final : public DisplayPanel {
public:
    explicit Chart(wxWindow* parent);
    // The curve is the runtime's chart curve code: natural, linear or step.
    bool update(NativeRows rows, wxString x_label, wxString y_label, int height, std::uint32_t flags, int curve);

private:
    void toggle_values();
    void update_values();
    bool has_values() const;

    ChartCanvas* canvas_;
    wxButton* values_button_;
    wxDataViewListCtrl* values_;
    NativeRows value_rows_;
    int height_ = 0;
};

} // namespace openui::wx::detail
