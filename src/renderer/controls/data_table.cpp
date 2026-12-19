#include "controls/data_table.hpp"

#include <wx/dataview.h>

#include <algorithm>
#include <iterator>

namespace openui::wx::detail {
namespace {

std::size_t row_count(const NativeRows& rows) {
    return rows.empty() ? 0 : rows.size() - 1;
}

void append_row(wxDataViewListCtrl& table, const std::vector<NativeCell>& row) {
    wxVector<wxVariant> values;
    values.reserve(row.size());
    for (const auto& cell : row) values.push_back(wxVariant(table_text(cell)));
    table.AppendItem(values);
}

} // namespace

wxString table_text(const NativeCell& value) {
    return value.number ? wxString::Format("%.8g", *value.number) : value.text;
}

bool update_table(wxDataViewListCtrl& table, const NativeRows& previous, const NativeRows& current) {
    if (previous == current) return false;
    const bool columns_changed = previous.empty() || current.empty() || previous.front() != current.front();
    const auto old_rows = row_count(previous);
    const auto new_rows = row_count(current);

    if (!columns_changed && old_rows == new_rows) {
        for (std::size_t row = 0; row < new_rows; ++row) {
            for (std::size_t col = 0; col < current[row + 1].size(); ++col) {
                if (current[row + 1][col] != previous[row + 1][col]) {
                    table.SetTextValue(table_text(current[row + 1][col]), row, col);
                }
            }
        }
        return true;
    }

    const auto selected = table.GetSelectedRow();
    table.DeleteAllItems();
    if (columns_changed) {
        table.ClearColumns();
        if (!current.empty()) {
            for (const auto& cell : current.front()) {
                table.AppendTextColumn(cell.text, wxDATAVIEW_CELL_INERT, table.FromDIP(120),
                                       wxALIGN_LEFT, wxDATAVIEW_COL_RESIZABLE);
            }
        }
    }
    for (std::size_t row = 0; row < new_rows; ++row) {
        append_row(table, current[row + 1]);
    }
    if (!columns_changed && selected >= 0 && static_cast<std::size_t>(selected) < old_rows) {
        const auto first = std::next(current.begin());
        const auto& old_selection = previous[static_cast<std::size_t>(selected) + 1];
        const auto replacement = std::find(first, current.end(), old_selection);
        if (replacement != current.end()) table.SelectRow(std::distance(first, replacement));
    }
    return true;
}

} // namespace openui::wx::detail
