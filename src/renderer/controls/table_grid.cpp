#include "controls/table_grid.hpp"

#include "theme/calm_theme.hpp"

#include <wx/dcclient.h>
#include <wx/graphics.h>
#include <wx/sizer.h>

#include <algorithm>
#include <memory>

namespace openui::wx::detail {

TableGrid::TableGrid(wxWindow* parent) : DisplayPanel(parent), cells_(new wxFlexGridSizer(1, 0, 0)) {
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    // Cells such as tags read their surroundings from this colour.
    SetBackgroundColour(parent->GetBackgroundColour());
    SetSizer(cells_);
    Bind(wxEVT_PAINT, [this](wxPaintEvent&) { paint(); });
    Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
        Refresh();
        event.Skip();
    });
}

bool TableGrid::set_columns(int columns) {
    columns = std::max(1, columns);
    if (cells_->GetCols() == columns) return false;
    for (int column = cells_->GetCols() - 1; column >= 0; --column) {
        if (cells_->IsColGrowable(column)) cells_->RemoveGrowableCol(column);
    }
    cells_->SetCols(columns);
    for (int column = 0; column < columns; ++column) cells_->AddGrowableCol(column, 1);
    return true;
}

void TableGrid::paint() {
    wxPaintDC dc(this);
    const auto palette = calm_palette();
    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
    if (!gc) return;
    const auto size = GetClientSize();
    gc->SetBrush(wxBrush(GetBackgroundColour()));
    gc->SetPen(*wxTRANSPARENT_PEN);
    gc->DrawRectangle(0, 0, size.x, size.y);

    const auto heights = cells_->GetRowHeights();
    if (heights.empty()) return;
    const double scale = GetDPIScaleFactor();
    paint_rounded(*gc, {0, 0, double(size.x), double(heights[0])}, 6 * scale, palette.sunk);
    gc->SetPen(wxPen(palette.line, std::max(1, FromDIP(1))));
    double y = 0;
    for (std::size_t row = 0; row + 1 < heights.size(); ++row) {
        y += heights[row];
        if (row > 0) gc->StrokeLine(0, y - 0.5, size.x, y - 0.5);
    }
}

} // namespace openui::wx::detail
