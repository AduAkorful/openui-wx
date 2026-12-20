#include "controls/list_controls.hpp"
#include "controls/plain_text.hpp"
#include "platform/gtk_accessibility.hpp"
#include "theme/calm_theme.hpp"
#include "theme/vector_icons.hpp"

#include <wx/dcclient.h>
#include <wx/brush.h>
#include <wx/graphics.h>
#include <wx/pen.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

#include <algorithm>
#include <cmath>

namespace openui::wx::detail {
namespace {

void label(wxStaticText& control, const wxString& value) {
    if (control.GetLabelText() != value) control.SetLabelText(value);
    control.Show(!value.empty());
}

void font(wxStaticText& control, int delta, bool bold = false, bool number = false, bool strike = false) {
    auto style = control.GetParent()->GetFont();
    style.SetPointSize(std::max(1, style.GetPointSize() + delta));
    style.SetWeight(bold ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL);
    if (number) {
        style = wxFont(wxFontInfo(style.GetPointSize()).Family(wxFONTFAMILY_TELETYPE).Weight(style.GetWeight()));
    }
    style.SetStrikethrough(strike);
    if (control.GetFont() != style) control.SetFont(style);
}

} // namespace

EntityListControl::EntityListControl(wxWindow* parent)
    : DisplayPanel(parent), layout_(new wxFlexGridSizer(0, 2, FromDIP(5), FromDIP(16))) {
    layout_->AddGrowableCol(0, 1);
    layout_->AddGrowableCol(1, 1);
    SetSizer(layout_);
}

bool EntityListControl::update(const NativeRows& rows, bool small) {
    if (rows_ == rows && small_ == small) return false;
    while (cells_.size() > rows.size()) {
        auto cell = cells_.back();
        cells_.pop_back();
        for (auto* control : {cell.left, cell.right}) {
            layout_->Detach(control);
            control->Hide();
            control->Destroy();
        }
    }
    layout_->SetVGap(FromDIP(small ? 2 : 6));
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (i == cells_.size()) {
            Row cell{new PlainText(this, wxID_ANY, {}),
                     new PlainText(this, wxID_ANY, {}, wxDefaultPosition, wxDefaultSize, wxALIGN_RIGHT)};
            cells_.push_back(cell);
            layout_->Add(cell.left, 0, wxEXPAND);
            layout_->Add(cell.right, 0, wxEXPAND);
        }
        auto& cell = cells_[i];
        const auto& row = rows[i];
        const auto header = row[2].text == "header";
        const auto footer = row[2].text == "footer";
        const auto delta = small ? -1 : 0;
        // Keep both grid cells present even if one value is empty, so the
        // following rows cannot shift to the other column.
        if (cell.left->GetLabelText() != row[0].text) cell.left->SetLabelText(row[0].text);
        if (cell.right->GetLabelText() != row[1].text) cell.right->SetLabelText(row[1].text);
        font(*cell.left, delta, header);
        font(*cell.right, footer ? 2 : delta, true, row[3].text == "number");
    }
    rows_ = rows;
    small_ = small;
    InvalidateBestSize();
    Layout();
    return true;
}

ListItemControl::ListItemControl(wxWindow* parent)
    : ClickSurface(parent), row_(new wxBoxSizer(wxHORIZONTAL)), title_(new PlainText(this, wxID_ANY, {})),
      subtitle_(new PlainText(this, wxID_ANY, {})) {
    // The padding leaves room for the focus ring around the row.
    const int pad = FromDIP(4);
    indicator_ = row_->Add(0, 0, 0, wxALIGN_TOP);
    auto* text = new wxBoxSizer(wxVERTICAL);
    text->Add(title_, 0, wxEXPAND);
    text->Add(subtitle_, 0, wxEXPAND);
    row_->Add(text, 1, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(12));
    action_ = row_->Add(0, 0, 0, wxALIGN_TOP | wxLEFT, FromDIP(8));
    auto* outer = new wxBoxSizer(wxVERTICAL);
    outer->Add(row_, 1, wxEXPAND | wxALL, pad);
    divider_ = outer->Add(0, 0);
    SetSizer(outer);
}

bool ListItemControl::separated() const {
    // Upstream divides rows that have an action, except after the last one.
    return spec_ && spec_->action && spec_->ordinal < spec_->count;
}

bool ListItemControl::update(const ListItemSpec& spec, ImageRegistry& images) {
    // An image that was not approved yet is looked up again on the next update.
    if (spec_ == spec && !unavailable()) return false;
    const auto delta = spec.small ? -1 : 0;
    label(*title_, spec.title);
    font(*title_, delta);
    label(*subtitle_, spec.subtitle);
    font(*subtitle_, delta);
    const auto palette = calm_palette();
    title_->SetForegroundColour(palette.ink);
    subtitle_->SetForegroundColour(palette.sub);
    // Upstream sizes every indicator in a list alike: smaller when no item has a subtitle.
    const int box = spec.list_subtitles ? (spec.small ? 36 : 40) : (spec.small ? 20 : 24);
    indicator_->SetMinSize(FromDIP(wxSize(box, box)));
    indicator_->SetBorder(spec.list_subtitles ? FromDIP(2) : 0);
    indicator_->SetFlag(spec.list_subtitles ? wxALIGN_TOP | wxTOP : wxALIGN_CENTER_VERTICAL);
    picture_ = spec.image && !spec.source.empty() ? images.cover(spec.source, *this, box, box) : wxBitmap();
    // The action label and chevron are drawn; the spacer keeps their place beside the text.
    int action_width = 0;
    if (spec.action) {
        action_width = FromDIP(16);
        if (!spec.action_label.empty()) {
            wxClientDC dc(this);
            dc.SetFont(title_->GetFont());
            action_width += dc.GetTextExtent(spec.action_label).x + FromDIP(4);
        }
    }
    action_->SetMinSize(wxSize(action_width, title_->GetBestSize().y));
    action_->Show(spec.action);
    const auto name = spec.action_label.empty() ? spec.title : spec.action_label + ": " + spec.title;
    spec_ = spec;
    // A divided row keeps room below for its hairline, as upstream's padding-bottom.
    divider_->SetMinSize(0, separated() ? FromDIP(8) : 0);
    set_action(spec.action, spec.enabled, name);
    InvalidateBestSize();
    Layout();
    Refresh(false);
    return true;
}

void ListItemControl::paint(wxGraphicsContext& gc, const CalmPalette& palette) {
    if (!spec_) return;
    const double scale = GetDPIScaleFactor();
    const auto size = GetClientSize();
    const bool hover = hovered() || focused();
    if (focused()) {
        auto ring = gc.CreatePath();
        ring.AddRoundedRectangle(scale, scale, size.x - 2 * scale, size.y - 2 * scale, 8 * scale);
        gc.SetBrush(*wxTRANSPARENT_BRUSH);
        gc.SetPen(wxPen(palette.accent, std::max(1, static_cast<int>(std::lround(2 * scale)))));
        gc.StrokePath(ring);
    }
    if (separated()) {
        gc.SetPen(wxPen(palette.line, 1));
        gc.StrokeLine(0, size.y - 0.5, size.x, size.y - 0.5);
    }
    // The indicator grows a little under the pointer, as upstream's scale(1.1).
    auto box = wxRect2DDouble(indicator_->GetRect().x, indicator_->GetRect().y, indicator_->GetRect().width,
                              indicator_->GetRect().height);
    if (hovered()) {
        const double grow = box.m_width * 0.05;
        box = wxRect2DDouble(box.m_x - grow, box.m_y - grow, box.m_width + 2 * grow, box.m_height + 2 * grow);
    }
    const double radius = (spec_->list_subtitles ? 8 : 6) * scale;
    const auto fill = hover ? mix(palette.sunk, palette.ink, 0.12) : palette.sunk;
    if (spec_->image && picture_.IsOk()) {
        gc.DrawBitmap(picture_, box.m_x, box.m_y, box.m_width, box.m_height);
        // Round the picture's corners by painting the background back over them.
        auto corners = gc.CreatePath();
        corners.AddRectangle(box.m_x, box.m_y, box.m_width, box.m_height);
        corners.AddRoundedRectangle(box.m_x, box.m_y, box.m_width, box.m_height, 6 * scale);
        gc.SetPen(*wxTRANSPARENT_PEN);
        gc.SetBrush(wxBrush(GetParent() ? GetParent()->GetBackgroundColour() : palette.surface));
        gc.FillPath(corners, wxODDEVEN_RULE);
    } else {
        paint_rounded(gc, box, radius, fill);
        if (spec_->image) {
            const int side = static_cast<int>(box.m_width * 0.5);
            if (const auto icon = vector_icon("image", side, palette.sub); icon.IsOk()) {
                const auto bitmap = icon.GetBitmap(wxSize(side, side));
                gc.DrawBitmap(bitmap, box.m_x + (box.m_width - side) / 2, box.m_y + (box.m_height - side) / 2, side,
                              side);
            }
        } else {
            auto number = title_->GetFont();
            gc.SetFont(number, palette.sub);
            const auto text = wxString::Format("%d", spec_->ordinal);
            double w = 0;
            double h = 0;
            gc.GetTextExtent(text, &w, &h);
            gc.DrawText(text, box.m_x + (box.m_width - w) / 2, box.m_y + (box.m_height - h) / 2);
        }
    }
    if (!spec_->action) return;
    // The action label and chevron turn from secondary to primary text under the pointer.
    const auto ink = hover && can_activate() ? palette.ink : palette.sub;
    const auto area = action_->GetRect();
    double x = area.x;
    if (!spec_->action_label.empty()) {
        gc.SetFont(title_->GetFont(), ink);
        double w = 0;
        double h = 0;
        gc.GetTextExtent(spec_->action_label, &w, &h);
        gc.DrawText(spec_->action_label, x, area.y + (area.height - h) / 2);
        x += w + FromDIP(4);
    }
    const int side = FromDIP(16);
    if (const auto chevron = vector_icon("chevron-right", 16, ink); chevron.IsOk()) {
        gc.DrawBitmap(chevron.GetBitmapFor(this), x, area.y + (area.height - side) / 2.0, side, side);
    }
}

MetricControl::MetricControl(wxWindow* parent, bool inline_metric)
    : DisplayPanel(parent), value_(new PlainText(this, wxID_ANY, {})),
      previous_(new PlainText(this, wxID_ANY, {})), trend_(new PlainText(this, wxID_ANY, {})),
      subtext_(new PlainText(this, wxID_ANY, {})) {
    auto* outer = new wxBoxSizer(wxVERTICAL);
    auto* row = new wxBoxSizer(wxHORIZONTAL);
    row->Add(value_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    row->Add(previous_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    row->Add(trend_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    if (inline_metric) row->Add(subtext_, 0, wxALIGN_CENTER_VERTICAL);
    outer->Add(row, 0, wxEXPAND);
    if (!inline_metric) outer->Add(subtext_, 0, wxTOP, FromDIP(3));
    SetSizer(outer);
}

bool MetricControl::update(const wxString& value, const wxString& subtext, const NativeRows& data) {
    if (initialized_ && value_text_ == value && subtext_text_ == subtext && data_ == data) return false;
    initialized_ = true;
    value_text_ = value;
    subtext_text_ = subtext;
    data_ = data;
    label(*value_, value);
    font(*value_, 3, true);
    label(*subtext_, subtext);
    const auto& row = data.front();
    label(*previous_, row[0].text);
    font(*previous_, 0, false, false, true);
    const auto& trend = row[1];
    wxString direction;
    if (trend.number) {
        const bool up = trend.text == "up";
        const auto number = *trend.number == 0 ? 0.0 : *trend.number;
        direction = wxString::FromUTF8(up ? "↑ " : "↓ ");
        if (number >= 0) direction += up ? "+" : "-";
        direction += wxString::Format("%.12g%%", number);
        const auto background = GetBackgroundColour();
        const bool dark = background.Red() + background.Green() + background.Blue() < 384;
        trend_->SetForegroundColour(up ? (dark ? wxColour(126, 226, 171) : wxColour(20, 104, 60))
                                       : (dark ? wxColour(255, 159, 159) : wxColour(161, 38, 50)));
    }
    label(*trend_, direction);
    font(*trend_, 0, true);
#if defined(__linux__) && defined(__WXGTK3__)
    // The arrow and the strikethrough only show; screen readers hear them as words, and the
    // metric as one phrase.
    const auto spoken_trend = direction.empty() ? wxString{}
        : (trend.text == "up" ? "Up " : "Down ") + direction.AfterFirst(' ');
    const auto spoken_previous = row[0].text.empty() ? wxString{} : "previously " + row[0].text;
    set_gtk_accessible_name(trend_->GetHandle(), spoken_trend);
    set_gtk_accessible_name(previous_->GetHandle(), spoken_previous);
    wxString summary;
    for (const auto& part : {value, spoken_previous, spoken_trend.Lower(), subtext}) {
        if (part.empty()) continue;
        if (!summary.empty()) summary += ", ";
        summary += part;
    }
    set_gtk_accessible_name(GetHandle(), summary);
#endif
    InvalidateBestSize();
    Layout();
    return true;
}

} // namespace openui::wx::detail
