#include "charts/chart_control.hpp"

#include "charts/bar_layout.hpp"
#include "charts/chart_canvas.hpp"
#include "runtime_ffi.hpp"

#include <wx/button.h>
#include <wx/dataview.h>
#include <wx/sizer.h>

#include <algorithm>
#include <utility>

namespace openui::wx::detail {

Chart::Chart(wxWindow* parent)
    : DisplayPanel(parent),
      canvas_(new ChartCanvas(this)),
      values_button_(new wxButton(this, wxID_ANY, "Show chart values")),
      values_(new wxDataViewListCtrl(this, wxID_ANY)) {
    auto* layout = new wxBoxSizer(wxVERTICAL);
    SetSizer(layout);
    layout->Add(canvas_, 1, wxEXPAND);
    layout->Add(values_button_, 0, wxTOP, FromDIP(4));
    layout->Add(values_, 1, wxEXPAND | wxTOP, FromDIP(4));
    values_->Hide();
    values_->SetName("Chart values");
    values_->SetMinSize({FromDIP(180), FromDIP(145)});
    values_button_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { toggle_values(); });
}

bool Chart::update(NativeRows rows, wxString x_label, wxString y_label, int height, std::uint32_t flags, int curve) {
    ChartData data{std::move(rows), std::move(x_label), std::move(y_label), flags,
                   curve == chart_curve_linear ? ChartCurve::linear
                                               : (curve == chart_curve_step ? ChartCurve::step : ChartCurve::natural)};
    if (canvas_->data() == data && height_ == height) return false;
    height_ = height;
    const auto& shown = data.rows;
    if ((flags & horizontal_chart) && !shown.empty()) {
        // Tall enough for upstream's fixed rows, up to a cap past which they scroll: the rows,
        // their inset, a legend line for every three series, the margin and the value axis.
        const auto line = ToDIP(GetCharHeight());
        const auto rows = horizontal_rows(shown.front().size(), layout_bars(shown, 1).slots, std::max(line + 8, 24), 1);
        const auto legend_lines = (static_cast<int>(shown.size()) + 1) / 3;
        const auto wanted = static_cast<int>(std::ceil(rows.content)) + 20 + legend_lines * (line + 4) + 12 + 35;
        height = std::clamp(wanted, height, 600);
    }
    if ((flags & radial_chart) && !shown.empty()) {
        height = std::clamp(static_cast<int>(shown.front().size()) * 10 + 100, height, 600);
    }
    canvas_->SetMinSize({FromDIP(260), FromDIP(height)});
    canvas_->show(std::move(data));
    values_->SetMinSize(canvas_->GetMinSize());
    values_button_->Enable(values_->IsShown() || has_values());
    if (values_->IsShown()) update_values();
    return true;
}

bool Chart::has_values() const {
    const auto& rows = canvas_->data().rows;
    return rows.size() > 1 && !rows.front().empty();
}

void Chart::toggle_values() {
    const bool show = !values_->IsShown();
    if (show) update_values();
    canvas_->Show(!show);
    values_->Show(show);
    values_button_->SetLabel(show ? "Hide chart values" : "Show chart values");
    values_button_->Enable(show || has_values());
    InvalidateBestSize();
    GetParent()->Layout();
    Layout();
}

void Chart::update_values() {
    const auto& data = canvas_->data();
    const auto& rows = data.rows;
    NativeRows values;
    if (data.flags & scatter_chart) {
        values = rows;
        for (std::size_t row = 1; row < values.size(); ++row) values[row][0].number.reset();
    } else if (!rows.empty()) {
        const auto& category_label = data.flags & horizontal_chart ? data.y_label : data.x_label;
        values.emplace_back().push_back({category_label.empty() ? "Category" : category_label, std::nullopt});
        for (std::size_t series = 1; series < rows.size(); ++series) {
            values.front().push_back({rows[series].front().text, std::nullopt});
        }
        for (std::size_t category = 0; category < rows.front().size(); ++category) {
            auto& row = values.emplace_back();
            row.push_back(rows.front()[category]);
            for (std::size_t series = 1; series < rows.size(); ++series) {
                const auto& samples = rows[series];
                row.push_back(category + 1 < samples.size() ? samples[category + 1] : NativeCell{});
            }
        }
    }
    update_table(*values_, value_rows_, values);
    value_rows_ = std::move(values);
}

} // namespace openui::wx::detail
