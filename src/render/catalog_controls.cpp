#include "catalog_controls.hpp"
#include "bar_layout.hpp"
#include "runtime_ffi.hpp"

#include <wx/button.h>
#include <wx/dataview.h>
#include <wx/dcbuffer.h>
#include <wx/settings.h>
#include <wx/sizer.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace openui::wx::detail {
namespace {

wxString table_text(const NativeCell& value) {
    return value.number ? wxString::Format("%.8g", *value.number) : value.text;
}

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

Chart::Chart(wxWindow* parent)
    : wxPanel(parent), canvas_(new wxPanel(this)), values_button_(new wxButton(this, wxID_ANY, "Show chart values")),
      values_(new wxDataViewListCtrl(this, wxID_ANY)) {
    auto* layout = new wxBoxSizer(wxVERTICAL);
    SetSizer(layout);
    layout->Add(canvas_, 1, wxEXPAND);
    layout->Add(values_button_, 0, wxTOP, FromDIP(4));
    layout->Add(values_, 1, wxEXPAND | wxTOP, FromDIP(4));
    values_->Hide();
    values_->SetName("Chart values");
    values_->SetMinSize({FromDIP(180), FromDIP(145)});
    canvas_->SetBackgroundStyle(wxBG_STYLE_PAINT);
    canvas_->Bind(wxEVT_PAINT, &Chart::paint, this);
    canvas_->Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
        canvas_->Refresh();
        event.Skip();
    });
    values_button_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { toggle_values(); });
}

bool Chart::update(NativeRows rows, wxString x_label, wxString y_label, int height, std::uint32_t flags) {
    if (rows_ == rows && x_label_ == x_label && y_label_ == y_label && height_ == height
        && flags_ == flags) return false;
    rows_ = std::move(rows);
    x_label_ = std::move(x_label);
    y_label_ = std::move(y_label);
    height_ = height;
    flags_ = flags;
    if ((flags_ & horizontal_chart) && !rows_.empty()) {
        height = std::clamp(static_cast<int>(rows_.front().size()) * 28 + 100, height, 600);
    }
    canvas_->SetMinSize({FromDIP(260), FromDIP(height)});
    values_->SetMinSize(canvas_->GetMinSize());
    values_button_->Enable(values_->IsShown() || (rows_.size() > 1 && !rows_.front().empty()));
    if (values_->IsShown()) update_values();
    canvas_->Refresh();
    return true;
}

void Chart::toggle_values() {
    const bool show = !values_->IsShown();
    if (show) update_values();
    canvas_->Show(!show);
    values_->Show(show);
    values_button_->SetLabel(show ? "Hide chart values" : "Show chart values");
    values_button_->Enable(show || (rows_.size() > 1 && !rows_.front().empty()));
    InvalidateBestSize();
    GetParent()->Layout();
    Layout();
}

void Chart::update_values() {
    NativeRows values;
    if (!rows_.empty()) {
        const auto& category_label = flags_ & horizontal_chart ? y_label_ : x_label_;
        values.emplace_back().push_back({category_label.empty() ? "Category" : category_label, std::nullopt});
        for (std::size_t series = 1; series < rows_.size(); ++series) {
            values.front().push_back({rows_[series].front().text, std::nullopt});
        }
        for (std::size_t category = 0; category < rows_.front().size(); ++category) {
            auto& row = values.emplace_back();
            row.push_back(rows_.front()[category]);
            for (std::size_t series = 1; series < rows_.size(); ++series) {
                const auto& samples = rows_[series];
                row.push_back(category + 1 < samples.size() ? samples[category + 1] : NativeCell{});
            }
        }
    }
    update_table(*values_, value_rows_, values);
    value_rows_ = std::move(values);
}

void Chart::paint(wxPaintEvent&) {
    wxAutoBufferedPaintDC dc(canvas_);
    const auto background = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW);
    const auto foreground = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT);
    dc.SetBackground(wxBrush(background));
    dc.Clear();
    dc.SetTextForeground(foreground);

    double magnitude = 0.0;
    bool has_sample = false;
    const auto categories = rows_.empty() ? 0 : rows_.front().size();
    for (std::size_t series = 1; series < rows_.size(); ++series) {
        const auto end = std::min(categories + 1, rows_[series].size());
        for (std::size_t point = 1; point < end; ++point) {
            if (rows_[series][point].number) {
                has_sample = true;
                magnitude = std::max(magnitude, std::abs(*rows_[series][point].number));
            }
        }
    }
    const auto margin = canvas_->FromDIP(12);
    if (!has_sample || categories == 0) {
        dc.DrawText("No chart values to display", margin, margin);
        return;
    }

    if (magnitude == 0) magnitude = 1;
    const bool line = flags_ & line_chart;
    const bool horizontal = flags_ & horizontal_chart;
    const bool step = flags_ & step_chart;
    const auto bars = line ? BarLayout{} : layout_bars(rows_, magnitude);
    double low = bars.low;
    double high = bars.high;
    if (line) {
        for (std::size_t series = 1; series < rows_.size(); ++series) {
            const auto end = std::min(categories + 1, rows_[series].size());
            for (std::size_t point = 1; point < end; ++point) {
                if (const auto number = rows_[series][point].number) {
                    low = std::min(low, *number / magnitude);
                    high = std::max(high, *number / magnitude);
                }
            }
        }
    }
    if (low == high) high = 1;
    const auto size = canvas_->GetClientSize();
    const auto left = horizontal ? std::min(canvas_->FromDIP(155), size.x * 2 / 5)
                                 : canvas_->FromDIP(y_label_.empty() ? 64 : 80);
    const auto right = size.x - (horizontal ? canvas_->FromDIP(36) : margin);
    const auto bottom = size.y - canvas_->FromDIP(x_label_.empty() ? 35 : 55);
    const auto legend_width = canvas_->FromDIP(112);
    const auto legend_columns = std::max(1, (right - left) / legend_width);
    const auto legends = static_cast<int>(rows_.size() - 1);
    const auto legend_height = dc.GetCharHeight() + canvas_->FromDIP(4);
    const auto top = margin + ((legends + legend_columns - 1) / legend_columns) * legend_height;
    if (right <= left || bottom <= top) return;

    const auto y_at = [&](double value) {
        return bottom - static_cast<int>(std::lround((value - low) / (high - low) * (bottom - top)));
    };
    const auto x_at = [&](double value) {
        return left + static_cast<int>(std::lround((value - low) / (high - low) * (right - left)));
    };
    const auto band = static_cast<double>(horizontal ? bottom - top : right - left) / categories;
    const auto zero = y_at(0.0);
    dc.SetPen(wxPen(foreground));
    if (horizontal) {
        dc.DrawLine(left, bottom, right, bottom);
        dc.DrawLine(x_at(0), top, x_at(0), bottom);
    } else {
        dc.DrawLine(left, top, left, bottom);
        dc.DrawLine(left, zero, right, zero);
    }
    const int ticks = horizontal ? std::clamp((right - left) / canvas_->FromDIP(95), 1, 4) : 4;
    for (int tick = 0; tick <= ticks; ++tick) {
        const auto ratio = static_cast<double>(tick) / ticks;
        const auto value = tick == ticks ? high : std::clamp(low + (high - low) * ratio, low, high);
        const auto unscaled = value * magnitude;
        const auto caption = std::isfinite(unscaled) ? wxString::Format("%.3g", unscaled)
                                                     : wxString::Format("%.2g x %.2g", value, magnitude);
        const auto extent = dc.GetTextExtent(caption);
        if (horizontal) {
            const auto x = x_at(value);
            dc.DrawLine(x, bottom, x, bottom + 4);
            dc.DrawText(caption, x - extent.x / 2, bottom + 6);
        } else {
            const auto y = y_at(value);
            dc.DrawLine(left - 4, y, left, y);
            dc.DrawText(caption, left - extent.x - 6, y - extent.y / 2);
        }
    }
    const auto spacing = horizontal ? dc.GetCharHeight() + canvas_->FromDIP(3) : canvas_->FromDIP(54);
    const auto label_step = std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(spacing / band)));
    for (std::size_t category = 0; category < categories; category += label_step) {
        auto caption = rows_.front()[category].text;
        if (horizontal) {
            const auto available = left - canvas_->FromDIP(y_label_.empty() ? 12 : 30);
            if (caption.length() > 40 || dc.GetTextExtent(caption).x > available) {
                caption = caption.Left(40);
                while (!caption.empty() && dc.GetTextExtent(caption + "…").x > available) caption.RemoveLast();
                caption += "…";
            }
            dc.DrawText(caption, left - dc.GetTextExtent(caption).x - 6,
                        top + static_cast<int>((category + 0.5) * band) - dc.GetCharHeight() / 2);
        } else {
            if (caption.length() > 9) caption = caption.Left(8) + "…";
            const auto width = dc.GetTextExtent(caption).x;
            dc.DrawText(caption, left + static_cast<int>((category + 0.5) * band) - width / 2, bottom + 4);
        }
    }
    dc.DrawText(x_label_, left + (right - left - dc.GetTextExtent(x_label_).x) / 2,
                size.y - dc.GetCharHeight() - 3);
    if (!y_label_.empty()) dc.DrawRotatedText(y_label_, 4, bottom, 90);

    const bool dark = background.Red() + background.Green() + background.Blue() < 384;
    const std::array<wxColour, 6> colours = dark
        ? std::array<wxColour, 6>{wxColour(104, 184, 255), wxColour(255, 176, 99), wxColour(123, 226, 176),
                                   wxColour(232, 158, 229), wxColour(255, 220, 119), wxColour(131, 214, 224)}
        : std::array<wxColour, 6>{wxColour(18, 99, 176), wxColour(155, 55, 24), wxColour(23, 114, 72),
                                   wxColour(121, 61, 131), wxColour(115, 87, 18), wxColour(20, 111, 124)};
    // Fill only contiguous pairs. Missing samples break both the area and its outline.
    if (flags_ & area_chart) {
        dc.SetPen(*wxTRANSPARENT_PEN);
        for (std::size_t series = 1; series < rows_.size(); ++series) {
            const auto colour = colours[(series - 1) % colours.size()];
            dc.SetBrush(wxBrush(wxColour(
                (colour.Red() + 2 * background.Red()) / 3,
                (colour.Green() + 2 * background.Green()) / 3,
                (colour.Blue() + 2 * background.Blue()) / 3)));
            for (std::size_t point = 2; point < rows_[series].size() && point <= categories; ++point) {
                const auto before = rows_[series][point - 1].number;
                const auto after = rows_[series][point].number;
                if (!before || !after) continue;
                const int x1 = left + static_cast<int>((point - 1.5) * band);
                const int x2 = left + static_cast<int>((point - 0.5) * band);
                const int y1 = y_at(*before / magnitude);
                const int y2 = y_at(*after / magnitude);
                if (step) {
                    dc.DrawRectangle(x1, std::min(y1, zero), x2 - x1, std::abs(y1 - zero));
                } else if ((*before < 0 && *after > 0) || (*before > 0 && *after < 0)) {
                    // Split at zero so opposite-sign segments form two simple polygons.
                    const auto scale = std::max(std::abs(*before), std::abs(*after));
                    const auto a = std::abs(*before / scale);
                    const auto b = std::abs(*after / scale);
                    const int cross = x1 + static_cast<int>(std::lround((x2 - x1) * a / (a + b)));
                    const wxPoint first[] = {{x1, zero}, {x1, y1}, {cross, zero}};
                    const wxPoint second[] = {{cross, zero}, {x2, y2}, {x2, zero}};
                    dc.DrawPolygon(3, first);
                    dc.DrawPolygon(3, second);
                } else {
                    const wxPoint polygon[] = {{x1, zero}, {x1, y1}, {x2, y2}, {x2, zero}};
                    dc.DrawPolygon(4, polygon);
                }
            }
        }
        dc.SetPen(wxPen(foreground));
        dc.DrawLine(left, zero, right, zero);
    }
    for (std::size_t series = 1; series < rows_.size(); ++series) {
        const auto& colour = colours[(series - 1) % colours.size()];
        dc.SetPen(wxPen(colour, canvas_->FromDIP(2)));
        dc.SetBrush(wxBrush(colour));
        const auto legend = static_cast<int>(series - 1);
        const auto legend_x = left + (legend % legend_columns) * legend_width;
        const auto legend_y = margin + (legend / legend_columns) * legend_height;
        dc.DrawRectangle(legend_x, legend_y + 3, canvas_->FromDIP(9), canvas_->FromDIP(9));
        auto caption = rows_[series].front().text;
        if (caption.length() > 12) caption = caption.Left(11) + "…";
        dc.DrawText(caption, legend_x + canvas_->FromDIP(15), legend_y);
        if (!line) continue;
        std::optional<wxPoint> previous;
        for (std::size_t point = 1; point < rows_[series].size() && point <= categories; ++point) {
            const auto value = rows_[series][point].number;
            if (!value) {
                previous.reset();
                continue;
            }
            const auto y = y_at(*value / magnitude);
            const wxPoint position(left + static_cast<int>((point - 0.5) * band), y);
            if (previous) {
                if (step) {
                    const wxPoint corner(position.x, previous->y);
                    dc.DrawLine(*previous, corner);
                    dc.DrawLine(corner, position);
                } else {
                    dc.DrawLine(*previous, position);
                }
            }
            dc.DrawCircle(position, canvas_->FromDIP(3));
            previous = position;
        }
    }
    if (bars.slots) {
        dc.SetPen(*wxTRANSPARENT_PEN);
        const auto width = 0.8 * band / bars.slots;
        for (const auto& segment : bars.segments) {
            dc.SetBrush(wxBrush(colours[segment.series % colours.size()]));
            const auto offset = (segment.category + 0.1) * band + segment.slot * width;
            if (horizontal) {
                const auto start = x_at(segment.from);
                const auto end = x_at(segment.to);
                dc.DrawRectangle(std::min(start, end), top + static_cast<int>(offset),
                                 std::max(1, std::abs(end - start)), std::max(1, static_cast<int>(width) - 1));
            } else {
                const auto start = y_at(segment.from);
                const auto end = y_at(segment.to);
                dc.DrawRectangle(left + static_cast<int>(offset), std::min(start, end),
                                 std::max(1, static_cast<int>(width) - 1), std::max(1, std::abs(end - start)));
            }
        }
    }
}

} // namespace openui::wx::detail
