#pragma once

#include "controls/display_panel.hpp"

#include <wx/panel.h>

#include <cstddef>
#include <functional>
#include <vector>

class wxBoxSizer;
class wxFlexGridSizer;
class wxSizer;
class wxSizerItem;

namespace openui::wx::detail {

// A table whose cells are native controls, used when a Table column holds components such
// as action buttons or tags, and for Markdown tables. Cells arrive in row order after a header
// row; this panel lays them out in columns and draws the header band and row rules.
//
// GTK makes each new child dearer as its parent fills, so rows sit in bands of sixteen, each a
// panel of its own, and the bands share their column widths so the table reads as one grid.
// Native cells are costly, so a long table also holds controls only for the rows that have come
// near the view. The rows still to come keep their place below as an estimated band, and when
// that band is painted or focus reaches the last rows, the grid asks for more.
class TableGrid final : public DisplayPanel {
public:
    explicit TableGrid(wxWindow* parent);

    struct Place {
        wxWindow* parent;
        wxSizer* cells;
    };
    // Where the cells of `row` (0 is the header) are made and laid out, created on first use.
    // Every band ends with a row of column spacers, so cells go before the last `columns()` items.
    Place place(std::size_t row);
    // Lays out a cell after those already in its row's band.
    void add_cell(std::size_t row, wxWindow* cell, int flags, int border);
    // Destroys every band and the cells in them.
    void clear();

    int columns() const { return columns_; }
    // Returns true when the column count changed.
    bool set_columns(int columns);
    // How many rows are not yet created; returns true when that changed.
    bool set_pending(std::size_t rows);
    void set_on_reveal(std::function<void()> reveal) { on_reveal_ = std::move(reveal); }

    bool SetBackgroundColour(const wxColour& colour) override;
    bool Layout() override;

protected:
    wxSize DoGetBestSize() const override;

private:
    struct Band {
        DisplayPanel* window;
        wxFlexGridSizer* cells;
    };

    void paint();
    void paint_band(std::size_t index);
    void align_columns() const;
    void set_spacers(wxFlexGridSizer& cells);
    void trim();
    std::size_t rows() const;
    int row_height() const;
    int shown_height() const;
    void size_placeholder();
    void reveal();

    wxBoxSizer* outer_;
    std::vector<Band> bands_;
    wxSizerItem* placeholder_;
    int columns_ = 1;
    std::size_t pending_ = 0;
    bool reveal_asked_ = false;
    std::function<void()> on_reveal_;
};

} // namespace openui::wx::detail
