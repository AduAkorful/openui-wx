#include "controls/list_controls.hpp"
#include "controls/markdown_control.hpp"
#include "controls/plain_text.hpp"
#include "controls/text_lines.hpp"
#include "markdown/markdown_layout.hpp"
#include "platform/gtk_accessibility.hpp"
#include "theme/calm_theme.hpp"
#include "theme/vector_icons.hpp"

#include <wx/brush.h>
#include <wx/dcclient.h>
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

void font(wxStaticText& control, int delta) {
    auto style = control.GetParent()->GetFont();
    style.SetPointSize(std::max(1, style.GetPointSize() + delta));
    if (control.GetFont() != style) control.SetFont(style);
}

} // namespace

EntityListControl::EntityListControl(wxWindow* parent)
    : DisplayPanel(parent), body_(parent->GetFont()), layout_(new wxBoxSizer(wxVERTICAL)) {
    SetSizer(layout_);
    Bind(wxEVT_PAINT, [this](wxPaintEvent&) { paint(); });
}

void EntityListControl::paint() {
    wxPaintDC dc(this);
    dc.SetPen(wxPen(calm_palette().line, FromDIP(1)));
    // Each row's divider is the spacer after it; the last row's is hidden.
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        auto* divider = layout_->GetItem(2 * i + 1);
        if (!divider || !divider->IsShown()) continue;
        const auto rect = divider->GetRect();
        dc.DrawLine(0, rect.y, GetClientSize().x, rect.y);
    }
}

bool EntityListControl::update(const NativeRows& rows, bool small) {
    if (rows_ == rows && small_ == small) return false;
    while (cells_.size() > rows.size()) {
        auto cell = cells_.back();
        cells_.pop_back();
        cell.left->Destroy();
        cell.right->Destroy();
        layout_->Remove(static_cast<int>(2 * cells_.size() + 1));
        layout_->Remove(static_cast<int>(2 * cells_.size()));
    }
    const auto palette = calm_palette();
    // Upstream pads each row by 12 pixels above and below, and keeps 12 between its cells.
    const int pad = FromDIP(12);
    // Cells take half the row each and wrap within it, so their own widths stay small.
    constexpr int cell_width = 120;
    const auto link = [this](const std::string& url) {
        if (on_link_) on_link_(url);
    };
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (i == cells_.size()) {
            Row cell{new wxBoxSizer(wxHORIZONTAL), new MarkdownLabel(this, cell_width),
                     new MarkdownLabel(this, cell_width, wxALIGN_RIGHT)};
            cell.left->set_on_link(link);
            cell.right->set_on_link(link);
            cell.cells->Add(cell.left, 1, wxALIGN_TOP);
            cell.cells->AddSpacer(pad);
            cell.cells->Add(cell.right, 1, wxALIGN_TOP);
            cells_.push_back(cell);
            layout_->Add(cell.cells, 0, wxEXPAND | wxTOP | wxBOTTOM, pad);
            layout_->Add(0, FromDIP(1));
        }
        auto& cell = cells_[i];
        const auto& row = rows[i];
        const auto header = row[2].text == "header";
        const auto footer = row[2].text == "footer";
        // Upstream sets small lists at 14 pixels, and a default list's footer total at 18.
        const auto size = small ? TypeSize::sm : TypeSize::body;
        const auto colour = header ? palette.sub : palette.ink;
        show_inline(*cell.left, body_, row[0].text.utf8_string(), {size, false}, colour);
        const TypeStyle value{footer && !small ? TypeSize::lg : size, true, row.size() > 3 && row[3].text == "number"};
        show_inline(*cell.right, body_, row[1].text.utf8_string(), value, colour);
        // Both cells keep their place when one is empty, so the other stays on its side.
        cell.left->Show();
        cell.right->Show();
        layout_->GetItem(2 * i + 1)->Show(i + 1 < rows.size());
    }
    rows_ = rows;
    small_ = small;
    InvalidateBestSize();
    Layout();
    Refresh();
    return true;
}

ListItemControl::ListItemControl(wxWindow* parent)
    : ClickSurface(parent),
      row_(new wxBoxSizer(wxHORIZONTAL)),
      title_(new PlainText(this, wxID_ANY, {})),
      subtitle_(new PlainText(this, wxID_ANY, {})) {
    // The padding leaves room for the focus ring around the row.
    const int pad = FromDIP(4);
    indicator_ = row_->Add(0, 0, 0, wxALIGN_TOP);
    auto* text = new wxBoxSizer(wxVERTICAL);
    text->Add(title_, 0, wxEXPAND);
    text->Add(subtitle_, 0, wxEXPAND);
    text_ = row_->Add(text, 1, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(12));
    action_ = row_->Add(0, 0, 0, wxALIGN_TOP | wxLEFT, FromDIP(8));
    auto* outer = new wxBoxSizer(wxVERTICAL);
    outer->Add(row_, 1, wxEXPAND | wxALL, pad);
    // Below the row: the padding over a divided row's hairline, then the gap to the next row.
    divider_ = outer->Add(0, 0);
    gap_ = outer->Add(0, 0);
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
    // Beside a subtitle the indicator sits 4 pixels down and the text at the top; a row with
    // only a title centres both.
    const bool top = !spec.subtitle.empty();
    indicator_->SetBorder(spec.list_subtitles ? FromDIP(4) : 0);
    indicator_->SetFlag(top ? wxALIGN_TOP | wxTOP : wxALIGN_CENTER_VERTICAL);
    text_->SetFlag((top ? wxALIGN_TOP : wxALIGN_CENTER_VERTICAL) | wxLEFT);
    text_->SetBorder(FromDIP(spec.small ? 10 : 12));
    action_->SetFlag((top ? wxALIGN_TOP : wxALIGN_CENTER_VERTICAL) | wxLEFT);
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
    // Upstream pads a divided row by 12 over its hairline, and spaces rows by 18, or 12 in a
    // small list; the row's own 4-pixel inset counts toward both.
    const int pad = FromDIP(4);
    const int gap = FromDIP(spec.small ? 12 : 18);
    divider_->SetMinSize(0, separated() ? FromDIP(12) - pad + FromDIP(1) : 0);
    gap_->SetMinSize(0, spec.ordinal < spec.count ? gap - (separated() ? pad : 2 * pad) : 0);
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
    // The ring and hairline end where the row's padding does, above the gap to the next row.
    const int bottom = divider_->GetRect().GetBottom() + 1;
    if (focused()) {
        const double height = (separated() ? divider_->GetRect().y : bottom) - 2 * scale;
        auto ring = gc.CreatePath();
        ring.AddRoundedRectangle(scale, scale, size.x - 2 * scale, height, 8 * scale);
        gc.SetBrush(*wxTRANSPARENT_BRUSH);
        gc.SetPen(wxPen(palette.accent, std::max(1, static_cast<int>(std::lround(2 * scale)))));
        gc.StrokePath(ring);
    }
    if (separated()) {
        gc.SetPen(wxPen(palette.line, 1));
        gc.StrokeLine(0, bottom - 0.5, size.x, bottom - 0.5);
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
        corners.AddRoundedRectangle(box.m_x, box.m_y, box.m_width, box.m_height, radius);
        gc.SetPen(*wxTRANSPARENT_PEN);
        gc.SetBrush(wxBrush(shown_background(*this)));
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
    : DisplayPanel(parent),
      body_(parent->GetFont()),
      value_(new MarkdownLabel(this)),
      previous_(new MarkdownLabel(this)),
      trend_(new MarkdownLabel(this)),
      subtext_(new MarkdownLabel(this)) {
    auto* outer = new wxBoxSizer(wxVERTICAL);
    auto* row = new wxBoxSizer(wxHORIZONTAL);
    // Upstream keeps 6 pixels between the row's parts, 4 on one line, and lines the parts up
    // at their foot. The smaller parts sit a pixel up, which puts every baseline level.
    const int gap = FromDIP(inline_metric ? 4 : 6);
    row->Add(value_, 0, wxALIGN_BOTTOM);
    std::vector<MarkdownLabel*> parts{previous_, trend_};
    if (inline_metric) parts.push_back(subtext_);
    for (auto* part : parts) {
        gaps_.push_back(row->AddSpacer(gap));
        row->Add(part, 0, wxALIGN_BOTTOM | wxBOTTOM, FromDIP(1));
    }
    outer->Add(row, 0, wxEXPAND);
    // Below the row, the subtext keeps 2 pixels from it.
    if (!inline_metric) outer->Add(subtext_, 0, wxEXPAND | wxTOP, FromDIP(2));
    SetSizer(outer);
}

bool MetricControl::update(const wxString& value, const wxString& subtext, const NativeRows& data) {
    if (initialized_ && value_text_ == value && subtext_text_ == subtext && data_ == data) return false;
    initialized_ = true;
    value_text_ = value;
    subtext_text_ = subtext;
    data_ = data;
    const auto palette = calm_palette();
    const auto plain = [](const wxString& text, bool strike = false) {
        const auto source = text.utf8_string();
        auto markup = escape_markup(source);
        if (strike && !markup.empty()) markup = "<s>" + markup + "</s>";
        return InlineMarkup{markup, source};
    };
    const auto& row = data.front();
    const auto& trend = row[1];
    wxString direction;
    if (trend.number) {
        const bool up = trend.text == "up";
        const auto number = *trend.number == 0 ? 0.0 : *trend.number;
        if (number >= 0) direction = up ? "+" : "-";
        direction += wxString::Format("%.12g%%", number);
    }
    const auto trend_ink = palette.tone(trend.text == "up" ? "success" : "danger").ink;
    show_styled(*value_, body_, plain(value), {TypeSize::body, true}, palette.ink);
    show_styled(*previous_, body_, plain(row[0].text, true), {TypeSize::sm, false}, palette.sub);
    show_styled(*trend_, body_, plain(direction), {TypeSize::sm, false}, trend_ink);
    show_styled(*subtext_, body_, plain(subtext), {TypeSize::sm, false}, palette.sub);
    const std::vector<MarkdownLabel*> parts{previous_, trend_, subtext_};
    for (std::size_t i = 0; i < gaps_.size(); ++i) gaps_[i]->Show(parts[i]->IsShown());
#if defined(__linux__) && defined(__WXGTK3__)
    // The strikethrough and the trend's colour only show; screen readers hear them as words,
    // and the metric as one phrase.
    const auto spoken_trend = direction.empty() ? wxString{} : (trend.text == "up" ? "Up " : "Down ") + direction;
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
