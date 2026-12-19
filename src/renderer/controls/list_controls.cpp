#include "controls/list_controls.hpp"
#include "platform/gtk_accessibility.hpp"

#include <wx/button.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

#include <algorithm>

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
    : wxPanel(parent), layout_(new wxFlexGridSizer(0, 2, FromDIP(5), FromDIP(16))) {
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
            Row cell{new wxStaticText(this, wxID_ANY, {}),
                     new wxStaticText(this, wxID_ANY, {}, wxDefaultPosition, wxDefaultSize, wxALIGN_RIGHT)};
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
    : wxPanel(parent), layout_(new wxBoxSizer(wxHORIZONTAL)),
      ordinal_(new wxStaticText(this, wxID_ANY, {})), media_(new MediaControl(this)),
      title_(new wxStaticText(this, wxID_ANY, {})), subtitle_(new wxStaticText(this, wxID_ANY, {})),
      action_(new wxButton(this, wxID_ANY, {})) {
    layout_->Add(ordinal_, 0, wxALIGN_CENTER_VERTICAL | wxALL, FromDIP(5));
    layout_->Add(media_, 0, wxALIGN_CENTER_VERTICAL);
    auto* text = new wxBoxSizer(wxVERTICAL);
    text->Add(title_, 0, wxEXPAND);
    text->Add(subtitle_, 0, wxEXPAND | wxTOP, FromDIP(3));
    layout_->Add(text, 1, wxALIGN_CENTER_VERTICAL | wxALL, FromDIP(5));
    layout_->Add(action_, 0, wxALIGN_CENTER_VERTICAL | wxALL, FromDIP(5));
    SetSizer(layout_);
}

bool ListItemControl::update(const ListItemSpec& spec, ImageRegistry& images) {
    if (spec_ == spec) return false;
    const auto delta = spec.small ? -1 : 0;
    label(*ordinal_, spec.image ? wxString{} : wxString::Format("%d.", spec.ordinal));
    font(*ordinal_, delta, true);
    media_->Show(spec.image);
    if (spec.image) {
        MediaSpec picture;
        picture.source = spec.source;
        picture.alt = spec.alt;
        picture.width = picture.height = spec.small ? 32 : 48;
        media_->update(picture, images);
    }
    label(*title_, spec.title);
    font(*title_, delta, true);
    label(*subtitle_, spec.subtitle);
    font(*subtitle_, delta);
    const auto action_label = spec.action_label.empty() ? wxString("Select") : spec.action_label;
    if (action_->GetLabelText() != action_label) action_->SetLabelText(action_label);
    action_->Show(spec.action);
    const bool enabled = spec.action && spec.enabled;
    if (action_->IsThisEnabled() != enabled) action_->Enable(enabled);
    const auto accessible = action_label + ": " + spec.title;
    if (action_->GetToolTipText() != accessible) {
        action_->SetToolTip(accessible);
#if defined(__linux__) && defined(__WXGTK3__)
        if (spec.action) set_gtk_accessible_name(action_->GetHandle(), accessible);
#endif
    }
    spec_ = spec;
    InvalidateBestSize();
    Layout();
    return true;
}

MetricControl::MetricControl(wxWindow* parent, bool inline_metric)
    : wxPanel(parent), value_(new wxStaticText(this, wxID_ANY, {})),
      previous_(new wxStaticText(this, wxID_ANY, {})), trend_(new wxStaticText(this, wxID_ANY, {})),
      subtext_(new wxStaticText(this, wxID_ANY, {})) {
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
    InvalidateBestSize();
    Layout();
    return true;
}

} // namespace openui::wx::detail
