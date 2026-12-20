#pragma once

#include "controls/display_panel.hpp"

#include "controls/data_table.hpp"

#include <wx/panel.h>

#include <cstdint>

class wxButton;
class wxDC;
class wxDataViewListCtrl;
class wxPaintEvent;

namespace openui::wx::detail {

class Chart final : public DisplayPanel {
public:
    explicit Chart(wxWindow* parent);
    bool update(NativeRows rows, wxString x_label, wxString y_label, int height, std::uint32_t flags);

private:
    void paint(wxPaintEvent& event);
    void paint_polar(wxDC& dc, const wxColour& background, const wxColour& foreground);
    void paint_scatter(wxDC& dc, const wxColour& background, const wxColour& foreground);
    void paint_radar(wxDC& dc, const wxColour& background, const wxColour& foreground);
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
    std::uint32_t flags_ = 0;
};

} // namespace openui::wx::detail
