#include "charts/chart_tooltip.hpp"

#include "charts/chart_text.hpp"
#include "theme/calm_theme.hpp"

#if defined(__linux__) && defined(__WXGTK3__)
#include "platform/gtk_accessibility.hpp"
#include "platform/gtk_overlay.hpp"
#endif

#include <wx/dcclient.h>
#include <wx/graphics.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace openui::wx::detail {
namespace {

// Upstream's tooltip: space-xs padding and gaps, 10px swatches, a space-s gap between a name
// and its value, space-2xs between a stacked name and value, 128 to 240px wide, radius-l, and
// placed 20px from its anchor and at least 8px inside the page.
constexpr int padding = 6;
constexpr int gap = 6;
constexpr int swatch = 10;
constexpr int value_gap = 8;
constexpr int stack_gap = 4;
constexpr int min_width = 128;
constexpr int max_width = 240;
constexpr int radius = 10;
constexpr int offset = 20;
constexpr int edge = 8;
// Upstream lists five items of a tooltip past ten.
constexpr std::size_t truncated_items = 5;

} // namespace

ChartTooltip::ChartTooltip(wxWindow* host) {
    // Must precede Create, so the rounded corners and shadow compose over the page.
    SetBackgroundStyle(wxBG_STYLE_TRANSPARENT);
    Create(host, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE, "openui-chart-tooltip");
    Hide();
    Bind(wxEVT_PAINT, [this](wxPaintEvent&) { paint(); });
}

wxString ChartTooltip::footer() const {
    if (expanded_ || !truncates(tip_)) return {};
    const auto rest = tip_.items.size() - truncated_items;
    // Upstream's wording, which counts the items not shown.
    return wxString::Format(offer_ == Offer::key ? "Press Enter to view all %zu" : "Click to view all %zu", rest);
}

void ChartTooltip::show(const ChartTip& tip, wxPoint anchor, bool above, bool expanded, Offer offer) {
    expanded = expanded && truncates(tip);
    const bool same_content = tip.label == tip_.label && expanded == expanded_ && offer == offer_
        && std::equal(tip.items.begin(), tip.items.end(), tip_.items.begin(), tip_.items.end(),
                      [](const TooltipItem& left, const TooltipItem& right) {
                          return left.name == right.name && left.value == right.value && left.colour == right.colour;
                      });
    if (same_content && anchor == anchor_ && above == above_ && IsShown()) return;
    tip_ = tip;
    anchor_ = anchor;
    above_ = above;
    expanded_ = expanded;
    offer_ = offer;
    if (!same_content || !IsShown()) layout();
    place();
    if (!IsShown()) {
        Show();
        Raise();
    }
    Refresh();
}

void ChartTooltip::layout() {
    wxClientDC dc(this);
    dc.SetFont(GetFont());
    const int line = dc.GetCharHeight();
    const int pad = FromDIP(padding);
    const int space = FromDIP(gap);
    const int rule = 2 * space + 1;
    const int mark = FromDIP(swatch);
    const std::size_t count = expanded_ || !truncates(tip_) ? tip_.items.size() : truncated_items;
    stacked_ = tip_.items.size() <= 2;
    const int item_height = stacked_ ? 2 * line + FromDIP(stack_gap) : line;
    const auto item_width = [&](const TooltipItem& item) {
        const int name = dc.GetTextExtent(item.name).x;
        const int value = dc.GetTextExtent(item.value).x;
        return mark + space + (stacked_ ? std::max(name, value) : name + FromDIP(value_gap) + value);
    };
    const int top = pad + (tip_.label.empty() ? 0 : line + rule);
    const auto ending = footer();
    const int bottom = (ending.empty() ? 0 : rule + line) + pad;

    // Expanded past what the page can hold, the items flow into columns.
    const int room = GetParent()->GetClientSize().y - 2 * FromDIP(edge) - 2 * raised_margin(*this);
    std::size_t per_column = std::max<std::size_t>(count, 1);
    if (expanded_ && count > 1) {
        const int fits = (room - top - bottom + rule) / (item_height + rule);
        per_column = static_cast<std::size_t>(std::clamp(fits, 1, static_cast<int>(count)));
    }
    const std::size_t columns = count == 0 ? 1 : (count + per_column - 1) / per_column;

    rows_.clear();
    column_widths_.assign(columns, 0);
    int content_bottom = top;
    for (std::size_t index = 0; index < count; ++index) {
        const auto column = index / per_column;
        const auto position = index % per_column;
        const int y = top + static_cast<int>(position) * (item_height + rule);
        rows_.push_back({index, static_cast<int>(column), y});
        column_widths_[column] = std::max(column_widths_[column], item_width(tip_.items[index]));
        content_bottom = std::max(content_bottom, y + item_height);
    }
    if (count == 0 && !tip_.label.empty()) content_bottom = top - rule;
    footer_y_ = ending.empty() ? -1 : content_bottom + rule;

    const int lower = FromDIP(min_width) - 2 * pad;
    const int upper = FromDIP(max_width) - 2 * pad;
    for (auto& width : column_widths_) width = std::clamp(width, columns == 1 ? lower : 0, upper);
    int heading = tip_.label.empty() ? 0 : dc.GetTextExtent(tip_.label).x;
    if (!ending.empty()) heading = std::max(heading, dc.GetTextExtent(ending).x);
    if (columns == 1) column_widths_[0] = std::clamp(std::max(column_widths_[0], heading), lower, upper);
    int inner = 0;
    for (const int width : column_widths_) inner += width;
    inner += static_cast<int>(columns - 1) * rule;
    inner = std::max(inner, lower);
    const int height = (footer_y_ >= 0 ? footer_y_ + line : content_bottom) + pad;
    const int margin = raised_margin(*this);
    SetSize(inner + 2 * pad + 2 * margin, height + 2 * margin);

    auto spoken_tip = tip_;
    spoken_tip.items.resize(count);
    auto name = spoken(spoken_tip);
    if (!ending.empty()) name += ", " + ending;
    SetLabel(name);
#if defined(__linux__) && defined(__WXGTK3__)
    set_gtk_accessible_name(GetHandle(), name);
    const auto& atk = GtkAccessibility::get();
    atk.set_role(GetHandle(), atk.role("tool tip"));
#endif
}

void ChartTooltip::place() {
    const int margin = raised_margin(*this);
    const auto area = GetParent()->GetClientSize();
    const int width = GetSize().x - 2 * margin;
    const int height = GetSize().y - 2 * margin;
    const int away = FromDIP(offset);
    const int inset = FromDIP(edge);
    // Floating UI's right-start, or top for a segmented bar: flipped to the other side when it
    // does not fit, then shifted inside the page.
    int x = anchor_.x + away;
    int y = anchor_.y;
    if (above_) {
        x = anchor_.x - width / 2;
        y = anchor_.y - away - height;
        if (y < inset) y = anchor_.y + away;
    } else if (x + width > area.x - inset) {
        x = anchor_.x - away - width;
    }
    x = std::clamp(x, inset, std::max(inset, area.x - inset - width));
    y = std::clamp(y, inset, std::max(inset, area.y - inset - height));
    Move(x - margin, y - margin);
}

void ChartTooltip::paint() {
    wxPaintDC dc(this);
#if defined(__linux__) && defined(__WXGTK3__)
    if (!passes_) passes_ = pass_pointer_input(*this);
#endif
    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
    if (!gc) return;
    // Hairlines are placed on pixel centres already; the context must not shift them again.
    gc->DisableOffset();
    dc.SetFont(GetFont());
    const auto& palette = calm_palette();
    const int margin = raised_margin(*this);
    const auto size = GetClientSize();
    const double width = size.x - 2.0 * margin;
    const double height = size.y - 2.0 * margin;
    const double corner = FromDIP(radius);
    paint_raised(*gc, {static_cast<double>(margin), static_cast<double>(margin), width, height}, corner, palette.surface,
                 palette, GetDPIScaleFactor());
    gc->SetPen(wxPen(palette.line, 1));
    gc->SetBrush(*wxTRANSPARENT_BRUSH);
    gc->DrawRoundedRectangle(margin + 0.5, margin + 0.5, width - 1, height - 1, corner);

    const int line = dc.GetCharHeight();
    const int pad = FromDIP(padding);
    const int space = FromDIP(gap);
    const int rule = 2 * space + 1;
    const int mark = FromDIP(swatch);
    const int left = margin + pad;
    const int room = static_cast<int>(width) - 2 * pad;
    const auto separator = [&](int x, int y, int length) {
        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->SetBrush(wxBrush(palette.line));
        gc->DrawRectangle(x, y, length, 1);
    };

    if (!tip_.label.empty()) {
        dc.SetTextForeground(palette.ink);
        dc.DrawText(elide(dc, tip_.label, room), left, margin + pad);
        separator(left, margin + pad + line + space, room);
    }
    std::vector<int> column_left(column_widths_.size(), left);
    for (std::size_t column = 1; column < column_widths_.size(); ++column) {
        column_left[column] = column_left[column - 1] + column_widths_[column - 1] + rule;
        // Columns are ruled apart as items are.
        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->SetBrush(wxBrush(palette.line));
        const int top = margin + rows_.front().y;
        const int bottom = margin + (footer_y_ >= 0 ? footer_y_ - rule : static_cast<int>(height) - pad);
        gc->DrawRectangle(column_left[column] - space - 1, top, 1, bottom - top);
    }
    const int item_height = stacked_ ? 2 * line + FromDIP(stack_gap) : line;
    for (std::size_t index = 0; index < rows_.size(); ++index) {
        const auto& row = rows_[index];
        const auto& item = tip_.items[row.item];
        const int x = column_left[static_cast<std::size_t>(row.column)];
        const int across = column_widths_[static_cast<std::size_t>(row.column)];
        const int y = margin + row.y;
        if (index + 1 < rows_.size() && rows_[index + 1].column == row.column) {
            separator(x, y + item_height + space, across);
        }
        const double swatch_top = stacked_ ? y + FromDIP(2) : y + (line - mark) / 2.0;
        paint_rounded(*gc, {static_cast<double>(x), swatch_top, static_cast<double>(mark), static_cast<double>(mark)},
                      FromDIP(2), item.colour);
        const int text_left = x + mark + space;
        const int text_room = across - mark - space;
        if (stacked_) {
            dc.SetTextForeground(palette.sub);
            dc.DrawText(elide(dc, item.name, text_room), text_left, y);
            dc.SetTextForeground(palette.ink);
            dc.DrawText(elide(dc, item.value, text_room), text_left, y + line + FromDIP(stack_gap));
        } else {
            const auto value = elide(dc, item.value, text_room / 2);
            const int value_width = dc.GetTextExtent(value).x;
            dc.SetTextForeground(palette.sub);
            dc.DrawText(elide(dc, item.name, text_room - FromDIP(value_gap) - value_width), text_left, y);
            dc.SetTextForeground(palette.ink);
            dc.DrawText(value, x + across - value_width, y);
        }
    }
    if (footer_y_ >= 0) {
        separator(left, margin + footer_y_ - space - 1, room);
        dc.SetTextForeground(palette.ink);
        dc.DrawText(elide(dc, footer(), room), left, margin + footer_y_);
    }
}

} // namespace openui::wx::detail
