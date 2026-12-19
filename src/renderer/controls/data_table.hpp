#pragma once

#include <wx/string.h>

#include <optional>
#include <vector>

class wxDataViewListCtrl;

namespace openui::wx::detail {

// A projected table cell: display text, plus the numeric value when the source was a number.
struct NativeCell {
    wxString text;
    std::optional<double> number;
    bool operator==(const NativeCell&) const = default;
};

// Row 0 holds the column headers; the remaining rows hold values.
using NativeRows = std::vector<std::vector<NativeCell>>;

wxString table_text(const NativeCell& value);

// Applies the difference between two projections, keeping the selected row where it survives.
// Returns false when nothing changed.
bool update_table(wxDataViewListCtrl& table, const NativeRows& previous, const NativeRows& current);

} // namespace openui::wx::detail
