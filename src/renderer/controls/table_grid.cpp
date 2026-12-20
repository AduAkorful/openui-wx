#include "controls/table_grid.hpp"

#include "controls/relayout.hpp"
#include "theme/calm_theme.hpp"

#include <wx/dcclient.h>
#include <wx/graphics.h>
#include <wx/sizer.h>

#include <algorithm>
#include <memory>
#include <numeric>

namespace openui::wx::detail {
namespace {

constexpr std::size_t band_rows = 16;
// A row of buttons with the 6 DIP cell border, used until real rows give a measure.
constexpr int estimated_row = 44;

std::size_t cell_count(const wxSizer& cells) {
    std::size_t count = 0;
    for (const auto* item : cells.GetChildren()) count += item->IsSpacer() ? 0 : 1;
    return count;
}

} // namespace

TableGrid::TableGrid(wxWindow* parent) : DisplayPanel(parent), outer_(new wxBoxSizer(wxVERTICAL)) {
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    // Cells such as tags read their surroundings from this colour.
    SetBackgroundColour(parent->GetBackgroundColour());
    placeholder_ = outer_->AddSpacer(0);
    SetSizer(outer_);
    Bind(wxEVT_PAINT, [this](wxPaintEvent&) { paint(); });
    Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
        Refresh();
        event.Skip();
        // Real rows replace the estimate, so the band below keeps the measure of the rows above.
        if (pending_ > 0 && placeholder_->GetMinSize().y != int(pending_) * row_height()) {
            size_placeholder();
            request_relayout(*this);
        }
    });
    // Keyboard users reach the last rows without scrolling first, so focus there asks for more.
    Bind(wxEVT_CHILD_FOCUS, [this](wxChildFocusEvent& event) {
        event.Skip();
        const auto* focused = wxWindow::FindFocus();
        if (pending_ == 0 || !focused || !IsDescendant(const_cast<wxWindow*>(focused))) return;
        const auto bottom = ScreenToClient(focused->GetScreenRect().GetBottomLeft()).y;
        if (bottom >= shown_height() - 2 * row_height()) reveal();
    });
}

TableGrid::Place TableGrid::place(std::size_t row) {
    const auto index = row / band_rows;
    while (bands_.size() <= index) {
        auto* window = new DisplayPanel(this);
        window->SetBackgroundStyle(wxBG_STYLE_PAINT);
        window->SetBackgroundColour(GetBackgroundColour());
        auto* cells = new wxFlexGridSizer(columns_, 0, 0);
        for (int column = 0; column < columns_; ++column) cells->AddGrowableCol(column, 1);
        set_spacers(*cells);
        window->SetSizer(cells);
        const auto band = bands_.size();
        window->Bind(wxEVT_PAINT, [this, band](wxPaintEvent&) { paint_band(band); });
        window->Bind(wxEVT_SIZE, [window](wxSizeEvent& event) {
            window->Refresh();
            event.Skip();
        });
        outer_->Insert(band, window, 0, wxEXPAND);
        bands_.push_back({window, cells});
    }
    return {bands_[index].window, bands_[index].cells};
}

void TableGrid::add_cell(std::size_t row, wxWindow* cell, int flags, int border) {
    auto* cells = place(row).cells;
    cells->Insert(cell_count(*cells), cell, 0, flags, border);
}

void TableGrid::clear() {
    for (auto& band : bands_) {
        outer_->Detach(band.window);
        band.window->Destroy();
    }
    bands_.clear();
}

bool TableGrid::set_columns(int columns) {
    columns = std::max(1, columns);
    if (columns_ == columns) return false;
    columns_ = columns;
    for (auto& band : bands_) {
        for (int column = band.cells->GetCols() - 1; column >= 0; --column) {
            if (band.cells->IsColGrowable(column)) band.cells->RemoveGrowableCol(column);
        }
        band.cells->SetCols(columns);
        for (int column = 0; column < columns; ++column) band.cells->AddGrowableCol(column, 1);
        set_spacers(*band.cells);
    }
    return true;
}

void TableGrid::set_spacers(wxFlexGridSizer& cells) {
    for (auto count = cells.GetItemCount(); count > 0 && cells.GetItem(count - 1)->IsSpacer(); --count) {
        cells.Remove(int(count - 1));
    }
    for (int column = 0; column < columns_; ++column) cells.AddSpacer(0);
}

bool TableGrid::set_pending(std::size_t rows) {
    reveal_asked_ = false;
    trim();
    if (pending_ == rows) return false;
    pending_ = rows;
    size_placeholder();
    InvalidateBestSize();
    return true;
}

void TableGrid::trim() {
    // Removed cells are only hidden until they are destroyed, so a band counts what it lays out.
    while (!bands_.empty() && cell_count(*bands_.back().cells) == 0) {
        outer_->Detach(bands_.back().window);
        bands_.back().window->Destroy();
        bands_.pop_back();
    }
}

bool TableGrid::SetBackgroundColour(const wxColour& colour) {
    const bool changed = DisplayPanel::SetBackgroundColour(colour);
    for (auto& band : bands_) band.window->SetBackgroundColour(colour);
    return changed;
}

void TableGrid::align_columns() const {
    // Each band is its own grid, so every band is given the widest cell of each column as the
    // minimum, and the bands then share out the same width alike.
    std::vector<int> widths(std::size_t(columns_), 0);
    for (const auto& band : bands_) {
        std::size_t cell = 0;
        for (auto* item : band.cells->GetChildren()) {
            if (item->IsSpacer()) continue;
            item->CalcMin();
            auto& width = widths[cell++ % widths.size()];
            width = std::max(width, item->GetMinSizeWithBorder().x);
        }
    }
    for (const auto& band : bands_) {
        bool changed = false;
        std::size_t column = 0;
        for (auto* item : band.cells->GetChildren()) {
            if (!item->IsSpacer() || column >= widths.size()) continue;
            if (item->GetMinSize().x != widths[column]) {
                item->AssignSpacer(widths[column], 0);
                changed = true;
            }
            ++column;
        }
        if (changed) band.window->InvalidateBestSize();
    }
}

wxSize TableGrid::DoGetBestSize() const {
    align_columns();
    return DisplayPanel::DoGetBestSize();
}

bool TableGrid::Layout() {
    align_columns();
    const bool laid = DisplayPanel::Layout();
    for (auto& band : bands_) band.window->Layout();
    return laid;
}

std::size_t TableGrid::rows() const {
    std::size_t rows = 0;
    for (const auto& band : bands_) rows += (cell_count(*band.cells) + columns_ - 1) / columns_;
    return rows;
}

int TableGrid::row_height() const {
    const auto body = rows();
    if (body < 2 || bands_.empty()) return FromDIP(estimated_row);
    const auto heights = bands_.front().cells->GetRowHeights();
    const auto header = heights.empty() ? 0 : heights.front();
    const auto rows = int(body) - 1;
    return std::max(1, (shown_height() - header + rows / 2) / rows);
}

int TableGrid::shown_height() const {
    return bands_.empty() ? 0 : bands_.back().window->GetRect().GetBottom() + 1;
}

void TableGrid::size_placeholder() {
    placeholder_->AssignSpacer(0, int(pending_) * row_height());
}

void TableGrid::reveal() {
    if (reveal_asked_ || !on_reveal_) return;
    reveal_asked_ = true;
    // Creating controls inside a paint or focus handler is not safe; the queued call is
    // dropped with this window.
    CallAfter([this] {
        if (on_reveal_) on_reveal_();
    });
}

void TableGrid::paint_band(std::size_t index) {
    auto& band = *bands_[index].window;
    wxPaintDC dc(&band);
    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
    if (!gc) return;
    const auto palette = calm_palette();
    const auto size = band.GetClientSize();
    gc->SetBrush(wxBrush(GetBackgroundColour()));
    gc->SetPen(*wxTRANSPARENT_PEN);
    gc->DrawRectangle(0, 0, size.x, size.y);
    const wxPen rule(palette.line, std::max(1, FromDIP(1)));
    double y = 0;
    const auto heights = bands_[index].cells->GetRowHeights();
    for (std::size_t row = 0; row < heights.size(); ++row) {
        const auto table_row = index * band_rows + row;
        if (heights[row] == 0) continue;
        if (table_row == 0) {
            paint_rounded(*gc, {0, 0, double(size.x), double(heights[0])}, 6 * GetDPIScaleFactor(), palette.sunk);
        } else if (table_row >= 2) {
            gc->SetPen(rule);
            // A rule above each body row but the first, which meets the header band.
            gc->StrokeLine(0, y + 0.5, size.x, y + 0.5);
        }
        y += heights[row];
    }
}

void TableGrid::paint() {
    wxPaintDC dc(this);
    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
    if (!gc) return;
    const auto size = GetClientSize();
    gc->SetBrush(wxBrush(GetBackgroundColour()));
    gc->SetPen(*wxTRANSPARENT_PEN);
    gc->DrawRectangle(0, 0, size.x, size.y);
    if (pending_ == 0) return;
    // The rows to come keep their rules, so the table reads as one while they are created.
    gc->SetPen(wxPen(calm_palette().line, std::max(1, FromDIP(1))));
    const auto shown = shown_height();
    const auto step = row_height();
    const bool has_body = rows() > 1;
    for (std::size_t row = 0; row < pending_; ++row) {
        const double rule = shown + double(row) * step;
        if (rule > size.y) break;
        if (row > 0 || has_body) gc->StrokeLine(0, rule + 0.5, size.x, rule + 0.5);
    }
    if (GetUpdateRegion().Contains(wxRect(0, shown, size.x, std::max(0, size.y - shown))) != wxOutRegion) reveal();
}

} // namespace openui::wx::detail
