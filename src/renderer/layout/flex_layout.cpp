#include "layout/flex_layout.hpp"

#include <wx/dcclient.h>
#include <wx/settings.h>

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

FlexPanel::FlexPanel(wxWindow* parent) : wxPanel(parent) {
    Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
        if (variant_ == 2) Refresh();
        event.Skip();
    });
    Bind(wxEVT_PAINT, [this](wxPaintEvent&) {
        wxPaintDC dc(this);
        if (variant_ != 2) return;
        // Upstream sunk cards: a recessed fill with the default border and a 3xl radius.
        const auto base = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW);
        const auto text = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT);
        const auto mix = [&](int percent) {
            const auto blend = [percent](unsigned char from, unsigned char to) {
                return static_cast<unsigned char>((from * (100 - percent) + to * percent) / 100);
            };
            return wxColour(blend(base.Red(), text.Red()), blend(base.Green(), text.Green()),
                            blend(base.Blue(), text.Blue()));
        };
        dc.SetBrush(wxBrush(mix(6)));
        dc.SetPen(wxPen(mix(18), FromDIP(1)));
        dc.DrawRoundedRectangle(wxRect(GetClientSize()), FromDIP(12));
    });
}

bool FlexPanel::set_variant(int variant) {
    if (variant_ == variant) return false;
    variant_ = variant;
    Refresh();
    return true;
}

} // namespace openui::wx::detail
