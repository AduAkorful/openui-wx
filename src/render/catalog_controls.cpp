#include "catalog_controls.hpp"
#include "bar_layout.hpp"
#include "polar_layout.hpp"
#include "point_layout.hpp"
#include "runtime_ffi.hpp"

#include <wx/button.h>
#include <wx/dataview.h>
#include <wx/dcbuffer.h>
#include <wx/settings.h>
#include <wx/sizer.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

namespace openui::wx::detail {
namespace {

wxString table_text(const NativeCell& value) {
    return value.number ? wxString::Format("%.8g", *value.number) : value.text;
}

std::array<wxColour, 6> chart_colours(const wxColour& background) {
    const bool dark = background.Red() + background.Green() + background.Blue() < 384;
    return dark
        ? std::array<wxColour, 6>{wxColour(104, 184, 255), wxColour(255, 176, 99), wxColour(123, 226, 176),
                                   wxColour(232, 158, 229), wxColour(255, 220, 119), wxColour(131, 214, 224)}
        : std::array<wxColour, 6>{wxColour(18, 99, 176), wxColour(155, 55, 24), wxColour(23, 114, 72),
                                   wxColour(121, 61, 131), wxColour(115, 87, 18), wxColour(20, 111, 124)};
}

void draw_sector(wxDC& dc, wxPoint centre, double inner, double outer, double start, double end) {
    if (end <= start || outer <= inner) return;
    // Sample at most two degrees apart, including the exact endpoints.
    const int steps = std::max(1, static_cast<int>(std::ceil((end - start) * 90 / std::numbers::pi)));
    const auto point = [&](double radius, double angle) {
        return wxPoint(centre.x + static_cast<int>(std::lround(radius * std::cos(angle))),
                       centre.y + static_cast<int>(std::lround(radius * std::sin(angle))));
    };
    std::vector<wxPoint> polygon;
    polygon.reserve(2 * (steps + 1));
    for (int i = 0; i <= steps; ++i) {
        polygon.push_back(point(outer, start + (end - start) * i / steps));
    }
    if (inner > 0) {
        for (int i = steps; i >= 0; --i) {
            polygon.push_back(point(inner, start + (end - start) * i / steps));
        }
    } else {
        polygon.push_back(centre);
    }
    dc.DrawPolygon(static_cast<int>(polygon.size()), polygon.data());
}

wxString tick_caption(double value, double magnitude) {
    const auto unscaled = value * magnitude;
    return std::isfinite(unscaled) ? wxString::Format("%.3g", unscaled)
                                   : wxString::Format("%.2g x %.2g", value, magnitude);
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
    if ((flags_ & radial_chart) && !rows_.empty()) {
        height = std::clamp(static_cast<int>(rows_.front().size()) * 10 + 100, height, 600);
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
    if (flags_ & scatter_chart) {
        values = rows_;
        for (std::size_t row = 1; row < values.size(); ++row) values[row][0].number.reset();
    } else if (!rows_.empty()) {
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

    if (flags_ & polar_chart) {
        paint_polar(dc, background, foreground);
        return;
    }

    if (flags_ & scatter_chart) {
        paint_scatter(dc, background, foreground);
        return;
    }
    if (flags_ & radar_chart) {
        paint_radar(dc, background, foreground);
        return;
    }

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
        const auto caption = tick_caption(value, magnitude);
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

    const auto colours = chart_colours(background);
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

void Chart::paint_polar(wxDC& dc, const wxColour& background, const wxColour& foreground) {
    const auto margin = canvas_->FromDIP(12);
    const bool radial = flags_ & radial_chart;
    const bool semi = flags_ & semicircular_chart;
    const bool single = flags_ & single_stack_chart;
    const auto segments = layout_polar(rows_, radial);
    if (segments.empty()) {
        dc.DrawText("No positive chart values to display", margin, margin);
        return;
    }

    auto size = canvas_->GetClientSize();
    const bool negative = std::any_of(rows_[1].begin() + 1, rows_[1].end(), [](const NativeCell& cell) {
        return cell.number && *cell.number < 0;
    });
    if (negative) {
        size.y -= dc.GetCharHeight() + margin;
        dc.DrawText("Negative values shown only in data", margin, size.y);
    }
    const auto categories = rows_.front().size();
    const auto colours = chart_colours(background);
    const auto legend_left = size.x * 3 / 5;
    const auto diameter = std::min(legend_left - 2 * margin, semi ? 2 * (size.y - 2 * margin)
                                                                  : size.y - 2 * margin);
    if (diameter <= 0) return;
    const double radius = diameter / 2.0;
    const wxPoint centre(legend_left / 2, semi ? (size.y + diameter / 2) / 2 : size.y / 2);
    const double start = semi ? -std::numbers::pi : -std::numbers::pi / 2;
    const double sweep = semi ? std::numbers::pi : 2 * std::numbers::pi;
    const double inner = radial ? radius * 0.25 : (flags_ & donut_chart ? radius * 0.52 : 0.0);
    const double band = (radius - inner) / categories;
    const double gap = std::min(band * 0.2, static_cast<double>(canvas_->FromDIP(2)));
    dc.SetPen(*wxTRANSPARENT_PEN);
    if (radial) {
        const wxColour track((3 * background.Red() + foreground.Red()) / 4,
                             (3 * background.Green() + foreground.Green()) / 4,
                             (3 * background.Blue() + foreground.Blue()) / 4);
        dc.SetBrush(wxBrush(track));
        for (std::size_t category = 0; category < categories; ++category) {
            const double outer = inner + (category + 1) * band;
            draw_sector(dc, centre, outer - band + gap, outer, start, start + sweep);
        }
    }
    for (const auto& segment : segments) {
        const double outer = radial ? inner + (segment.category + 1) * band : radius;
        const double inside = radial ? outer - band + gap : inner;
        dc.SetBrush(wxBrush(colours[segment.category % colours.size()]));
        if (single) {
            const auto width = legend_left - 2 * margin;
            const auto left = margin + static_cast<int>(std::lround(segment.start * width));
            const auto right = margin + static_cast<int>(std::lround(segment.end * width));
            if (right > left) dc.DrawRectangle(left, size.y / 2 - canvas_->FromDIP(17),
                                               right - left, canvas_->FromDIP(34));
        } else {
            draw_sector(dc, centre, inside, outer, start + segment.start * sweep, start + segment.end * sweep);
        }
    }

    const auto row_height = dc.GetCharHeight() + canvas_->FromDIP(6);
    const auto available = static_cast<std::size_t>(std::max(0, (size.y - 2 * margin) / row_height));
    const auto shown = categories > available && available > 0 ? available - 1 : std::min(categories, available);
    for (std::size_t category = 0; category < shown; ++category) {
        const int y = margin + static_cast<int>(category) * row_height;
        const auto& value = rows_[1][category + 1];
        dc.SetBrush(wxBrush(colours[category % colours.size()]));
        dc.DrawRectangle(legend_left, y + 3, canvas_->FromDIP(9), canvas_->FromDIP(9));
        const auto caption_left = legend_left + canvas_->FromDIP(15);
        const auto number = value.number ? wxString::Format("%.3g", *value.number) : wxString("—");
        const auto number_left = size.x - margin - dc.GetTextExtent(number).x;
        dc.DrawText(number, number_left, y);
        auto caption = rows_.front()[category].text;
        const auto width = number_left - caption_left - canvas_->FromDIP(6);
        if (width > 0) {
            if (caption.length() > 48 || dc.GetTextExtent(caption).x > width) {
                caption = caption.Left(48);
                while (!caption.empty() && dc.GetTextExtent(caption + "…").x > width) caption.RemoveLast();
                caption += "…";
            }
            dc.DrawText(caption, caption_left, y);
        }
    }
    if (shown < categories && available > 0) {
        dc.DrawText(wxString::Format("+%zu more (chart values)", categories - shown),
                    legend_left, margin + static_cast<int>(shown) * row_height);
    }
}

void Chart::paint_scatter(wxDC& dc, const wxColour& background, const wxColour& foreground) {
    const auto layout = layout_scatter(rows_);
    const auto margin = canvas_->FromDIP(12);
    if (layout.points.empty()) {
        dc.DrawText("No complete scatter points to display", margin, margin);
        return;
    }
    const auto colours = chart_colours(background);
    const auto size = canvas_->GetClientSize();
    const auto left = canvas_->FromDIP(y_label_.empty() ? 78 : 96);
    const auto right = size.x - canvas_->FromDIP(42);
    const auto bottom = size.y - canvas_->FromDIP(x_label_.empty() ? 40 : 58);
    const auto legend_width = canvas_->FromDIP(115);
    const auto columns = std::max(1, (right - left) / legend_width);
    const auto row_height = dc.GetCharHeight() + canvas_->FromDIP(4);
    std::vector<std::pair<std::size_t, wxString>> legends;
    for (std::size_t row = 1; row < rows_.size(); ++row) {
        const auto dataset = static_cast<std::size_t>(*rows_[row][0].number);
        if (legends.empty() || legends.back().first != dataset) legends.emplace_back(dataset, rows_[row][0].text);
    }
    const auto top = margin + (static_cast<int>(legends.size()) + columns - 1) / columns * row_height;
    const auto padding = canvas_->FromDIP(12);
    if (right - left <= 2 * padding || bottom - top <= 2 * padding) return;
    const auto x_at = [&](double fraction) {
        return left + padding + static_cast<int>(std::lround(fraction * (right - left - 2 * padding)));
    };
    const auto y_at = [&](double fraction) {
        return bottom - padding - static_cast<int>(std::lround(fraction * (bottom - top - 2 * padding)));
    };
    dc.SetPen(wxPen(foreground));
    dc.DrawLine(left, top, left, bottom);
    dc.DrawLine(left, bottom, right, bottom);
    const int x_ticks = std::clamp((right - left) / canvas_->FromDIP(100), 1, 4);
    for (int tick = 0; tick <= x_ticks; ++tick) {
        const auto fraction = static_cast<double>(tick) / x_ticks;
        const auto x = x_at(fraction);
        const auto caption = tick_caption(layout.x.tick(fraction), layout.x.magnitude);
        dc.DrawLine(x, bottom, x, bottom + 4);
        dc.DrawText(caption, x - dc.GetTextExtent(caption).x / 2, bottom + 5);
    }
    for (int tick = 0; tick <= 4; ++tick) {
        const auto fraction = tick / 4.0;
        const auto y = y_at(fraction);
        const auto caption = tick_caption(layout.y.tick(fraction), layout.y.magnitude);
        const auto extent = dc.GetTextExtent(caption);
        dc.DrawLine(left - 4, y, left, y);
        dc.DrawText(caption, left - extent.x - 6, y - extent.y / 2);
    }
    dc.DrawText(x_label_, left + (right - left - dc.GetTextExtent(x_label_).x) / 2, size.y - dc.GetCharHeight() - 3);
    if (!y_label_.empty()) dc.DrawRotatedText(y_label_, 4, bottom, 90);
    dc.SetPen(*wxTRANSPARENT_PEN);
    for (std::size_t index = 0; index < legends.size(); ++index) {
        const int x = left + (static_cast<int>(index) % columns) * legend_width;
        const int y = margin + (static_cast<int>(index) / columns) * row_height;
        dc.SetBrush(wxBrush(colours[legends[index].first % colours.size()]));
        dc.DrawRectangle(x, y + 3, canvas_->FromDIP(9), canvas_->FromDIP(9));
        auto caption = legends[index].second;
        if (caption.length() > 12) caption = caption.Left(11) + "…";
        dc.DrawText(caption, x + canvas_->FromDIP(15), y);
    }
    for (const auto& point : layout.points) {
        dc.SetBrush(wxBrush(colours[point.dataset % colours.size()]));
        const auto radius = canvas_->FromDIP(3 + static_cast<int>(std::lround(point.size * 7)));
        dc.DrawCircle(x_at(point.x), y_at(point.y), radius);
    }
}

void Chart::paint_radar(wxDC& dc, const wxColour& background, const wxColour& foreground) {
    const auto margin = canvas_->FromDIP(12);
    const auto layout = layout_radar(rows_);
    const auto categories = rows_.empty() ? 0 : rows_.front().size();
    if (categories < 3 || !layout.has_sample) {
        dc.DrawText(categories < 3 ? "Radar chart needs three or more axes"
                                   : "No radar values to display", margin, margin);
        return;
    }
    const auto colours = chart_colours(background);
    const auto size = canvas_->GetClientSize();
    const auto legend_left = size.x * 3 / 4;
    const auto axis_margin = canvas_->FromDIP(52);
    const double radius = std::min(legend_left / 2 - axis_margin, size.y / 2 - margin - dc.GetCharHeight());
    if (radius <= 0) return;
    const wxPoint centre(legend_left / 2, size.y / 2);
    const auto position = [&](std::size_t axis, double fraction) {
        const auto angle = 2 * std::numbers::pi * axis / categories - std::numbers::pi / 2;
        return wxPoint(centre.x + static_cast<int>(std::lround(radius * fraction * std::cos(angle))),
                       centre.y + static_cast<int>(std::lround(radius * fraction * std::sin(angle))));
    };
    const wxColour grid((2 * background.Red() + foreground.Red()) / 3,
                        (2 * background.Green() + foreground.Green()) / 3,
                        (2 * background.Blue() + foreground.Blue()) / 3);
    dc.SetPen(wxPen(grid));
    dc.SetBrush(*wxTRANSPARENT_BRUSH);
    std::vector<wxPoint> ring(categories);
    for (int level = 1; level <= 4; ++level) {
        const auto fraction = level / 4.0;
        for (std::size_t axis = 0; axis < categories; ++axis) ring[axis] = position(axis, fraction);
        dc.DrawPolygon(static_cast<int>(ring.size()), ring.data());
    }
    const auto label_step = std::max<std::size_t>(1, static_cast<std::size_t>(
        std::ceil(categories * canvas_->FromDIP(52) / (2 * std::numbers::pi * radius))));
    for (std::size_t axis = 0; axis < categories; ++axis) {
        dc.DrawLine(centre, position(axis, 1));
        if (axis % label_step) continue;
        auto caption = rows_[0][axis].text;
        if (caption.length() > 10) caption = caption.Left(9) + "…";
        const auto extent = dc.GetTextExtent(caption);
        const auto label = position(axis, 1 + canvas_->FromDIP(10) / radius);
        const auto x = label.x > centre.x + 5 ? label.x : (label.x < centre.x - 5 ? label.x - extent.x : label.x - extent.x / 2);
        dc.DrawText(caption, x, label.y - extent.y / 2);
    }

    for (std::size_t series = 0; series < layout.radii.size(); ++series) {
        const auto& values = layout.radii[series];
        dc.SetPen(wxPen(colours[series % colours.size()], canvas_->FromDIP(2)));
        dc.SetBrush(wxBrush(colours[series % colours.size()]));
        for (std::size_t axis = 0; axis < categories; ++axis) {
            if (!values[axis]) continue;
            const auto vertex = position(axis, *values[axis]);
            const auto next = (axis + 1) % categories;
            if (values[next]) dc.DrawLine(vertex, position(next, *values[next]));
            dc.DrawCircle(vertex, canvas_->FromDIP(3));
        }
        const int legend_y = margin + static_cast<int>(series) * (dc.GetCharHeight() + canvas_->FromDIP(6));
        if (legend_y + dc.GetCharHeight() <= size.y) {
            dc.DrawRectangle(legend_left, legend_y + 3, canvas_->FromDIP(9), canvas_->FromDIP(9));
            auto caption = rows_[series + 1][0].text;
            if (caption.length() > 12) caption = caption.Left(11) + "…";
            dc.DrawText(caption, legend_left + canvas_->FromDIP(15), legend_y);
        }
    }
    // Show the actual numeric range, especially when the centre represents
    // a negative minimum rather than zero.
    const auto low = tick_caption(layout.scale.low, layout.scale.magnitude);
    const auto high = tick_caption(layout.scale.high, layout.scale.magnitude);
    dc.DrawText("Centre: " + low + "   Outer: " + high, margin, size.y - dc.GetCharHeight() - 3);
}

} // namespace openui::wx::detail
