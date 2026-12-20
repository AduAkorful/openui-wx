#include "layout/flex_layout.hpp"

#include <wx/dcclient.h>
#include <wx/settings.h>

#include <memory>
#include <vector>

namespace openui::wx::detail {

int flex_child_flags(const FlexSpec& spec, bool horizontal) {
    switch (spec.align) {
    case 1: return 0;
    case 2: return horizontal ? wxALIGN_CENTER_VERTICAL : wxALIGN_CENTER_HORIZONTAL;
    case 3: return horizontal ? wxALIGN_BOTTOM : wxALIGN_RIGHT;
    // Native controls have no shared text baseline; centring single-line controls is closest.
    case 4: return horizontal ? wxALIGN_CENTER_VERTICAL : 0;
    default: return wxEXPAND;
    }
}

bool FlexBoxSizer::set_justify(int justify) {
    if (justify_ == justify) return false;
    justify_ = justify;
    return true;
}

void FlexBoxSizer::RepositionChildren(const wxSize& minimum) {
    wxBoxSizer::RepositionChildren(minimum);
    if (justify_ == 0) return;
    const bool horizontal = GetOrientation() == wxHORIZONTAL;
    const auto main = [horizontal](const wxSize& size) { return horizontal ? size.x : size.y; };
    std::vector<wxSizerItem*> items;
    int used = 0;
    for (auto* item : GetChildren()) {
        if (!item->IsShown()) continue;
        // A stretching child already takes the leftover space, as flex-grow does upstream.
        if (item->GetProportion() > 0) return;
        items.push_back(item);
        used += main(item->GetRect().GetSize());
        const int flag = item->GetFlag();
        const int border = item->GetBorder();
        used += horizontal ? ((flag & wxLEFT ? border : 0) + (flag & wxRIGHT ? border : 0))
                           : ((flag & wxTOP ? border : 0) + (flag & wxBOTTOM ? border : 0));
    }
    const int leftover = main(m_size) - used;
    if (items.empty() || leftover <= 0) return;
    const int count = static_cast<int>(items.size());
    for (int index = 0; index < count; ++index) {
        int offset = 0;
        switch (justify_) {
        case 1: offset = leftover / 2; break;
        case 2: offset = leftover; break;
        case 3: offset = count > 1 ? leftover * index / (count - 1) : 0; break;
        case 4: offset = leftover * (2 * index + 1) / (2 * count); break;
        case 5: offset = leftover * (index + 1) / (count + 1); break;
        default: break;
        }
        if (offset == 0) continue;
        auto* item = items[static_cast<std::size_t>(index)];
        const int flag = item->GetFlag();
        const int border = item->GetBorder();
        auto rect = item->GetRect();
        // SetDimension takes the area including borders; the item fills it exactly, so only
        // its position changes.
        rect.x -= flag & wxLEFT ? border : 0;
        rect.y -= flag & wxTOP ? border : 0;
        rect.width += (flag & wxLEFT ? border : 0) + (flag & wxRIGHT ? border : 0);
        rect.height += (flag & wxTOP ? border : 0) + (flag & wxBOTTOM ? border : 0);
        if (horizontal) rect.x += offset; else rect.y += offset;
        item->SetDimension(rect.GetPosition(), rect.GetSize());
    }
}

FlexPanel::FlexPanel(wxWindow* parent) : DisplayPanel(parent), arrival_(*this) {
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    apply_background();
    Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
        if (variant_ != 0) Refresh(false);
        event.Skip();
    });
    Bind(wxEVT_PAINT, [this](wxPaintEvent&) { paint(); });
    Bind(wxEVT_SYS_COLOUR_CHANGED, [this](wxSysColourChangedEvent& event) {
        apply_background();
        Refresh();
        event.Skip();
    });
}

void FlexPanel::apply_background() {
    // Children read their surroundings from this colour, so it names the surface they sit on.
    const auto palette = calm_palette();
    const auto inherited = GetParent() ? GetParent()->GetBackgroundColour() : palette.surface;
    SetBackgroundColour(variant_ == 1 ? palette.surface : variant_ == 2 ? palette.sunk : inherited);
}

void FlexPanel::paint() {
    wxPaintDC dc(this);
    const auto size = GetClientSize();
    const auto outside = variant_ == 0 ? GetBackgroundColour()
        : GetParent() ? GetParent()->GetBackgroundColour() : calm_palette().surface;
    dc.SetPen(*wxTRANSPARENT_PEN);
    dc.SetBrush(wxBrush(outside));
    dc.DrawRectangle(wxRect(size));
    if (variant_ != 1 && variant_ != 2) return;
    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
    if (!gc) return;
    const auto palette = calm_palette();
    const double radius = FromDIP(12);
    if (variant_ == 2) {
        paint_rounded(*gc, wxRect2DDouble(0, 0, size.x, size.y), radius, palette.sunk);
        return;
    }
    const double margin = raised_margin(*this);
    const wxRect2DDouble surface(margin, margin, size.x - 2 * margin, size.y - 2 * margin);
    const double scale = GetDPIScaleFactor();
    paint_raised(*gc, surface, radius, palette.surface, palette, scale);
    paint_glow(*gc, surface, radius, palette, arrival_.level(), scale);
}

bool FlexPanel::set_variant(int variant) {
    if (variant_ == variant) return false;
    variant_ = variant;
    apply_background();
    Refresh();
    return true;
}

void FlexPanel::arrive() {
    if (variant_ == 1 || variant_ == 2) arrival_.start();
}

} // namespace openui::wx::detail
