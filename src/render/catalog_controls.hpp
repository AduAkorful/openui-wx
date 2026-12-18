#pragma once

#include <wx/panel.h>

#include <optional>
#include <vector>

class wxButton;
class wxDataViewListCtrl;
class wxPaintEvent;

namespace openui::wx::detail {

struct NativeCell {
    wxString text;
    std::optional<double> number;
    bool operator==(const NativeCell&) const = default;
};

using NativeRows = std::vector<std::vector<NativeCell>>;

bool update_table(wxDataViewListCtrl& table, const NativeRows& previous, const NativeRows& current);

class Chart final : public wxPanel {
public:
    explicit Chart(wxWindow* parent);
    bool update(NativeRows rows, wxString x_label, wxString y_label, int height, bool line, bool area, bool step);

private:
    void paint(wxPaintEvent& event);
    void toggle_values();
    void update_values();

    wxPanel* canvas_;
    wxButton* values_button_;
    wxDataViewListCtrl* values_;
    NativeRows rows_;
    NativeRows value_rows_;
    wxString x_label_;
    wxString y_label_;
    int height_ = 0;
    bool line_ = false;
    bool area_ = false;
    bool step_ = false;
};

} // namespace openui::wx::detail
