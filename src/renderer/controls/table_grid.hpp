#pragma once

#include "controls/display_panel.hpp"

#include <wx/panel.h>

class wxFlexGridSizer;

namespace openui::wx::detail {

// A table whose cells are native controls, used when a Table column holds components such
// as action buttons or tags. The runtime supplies the header labels and cells in row order;
// this panel lays them out in columns and draws the header band and row rules.
class TableGrid final : public DisplayPanel {
public:
    explicit TableGrid(wxWindow* parent);

    wxFlexGridSizer* cells() const { return cells_; }
    // Returns true when the column count changed.
    bool set_columns(int columns);

private:
    void paint();

    wxFlexGridSizer* cells_;
};

} // namespace openui::wx::detail
