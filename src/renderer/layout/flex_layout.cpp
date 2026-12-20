#include "layout/flex_layout.hpp"

#include <wx/dcclient.h>
#include <wx/settings.h>
#include <wx/wrapsizer.h>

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

namespace {

// Moves children packed at the start of a line of `extent` pixels along it, as CSS
// justify-content places them.
void justify_line(const wxSizerItemList& children, int extent, bool horizontal, int justify) {
    if (justify == 0) return;
    const auto main = [horizontal](const wxSize& size) { return horizontal ? size.x : size.y; };
    std::vector<wxSizerItem*> items;
    int used = 0;
    for (auto* item : children) {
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
    const int leftover = extent - used;
    if (items.empty() || leftover <= 0) return;
    const int count = static_cast<int>(items.size());
    for (int index = 0; index < count; ++index) {
        int offset = 0;
        switch (justify) {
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
        if (horizontal)
            rect.x += offset;
        else
            rect.y += offset;
        item->SetDimension(rect.GetPosition(), rect.GetSize());
    }
}

} // namespace

void FlexBoxSizer::RepositionChildren(const wxSize& minimum) {
    wxBoxSizer::RepositionChildren(minimum);
    const bool horizontal = GetOrientation() == wxHORIZONTAL;
    justify_line(GetChildren(), horizontal ? m_size.x : m_size.y, horizontal, justify_);
}

bool FlexWrapSizer::set_justify(int justify) {
    if (justify_ == justify) return false;
    justify_ = justify;
    return true;
}

void FlexWrapSizer::RepositionChildren(const wxSize& minimum) {
    wxWrapSizer::RepositionChildren(minimum);
    // Each wrapped line places its own children, as upstream's flex-wrap lines do.
    const bool horizontal = GetOrientation() == wxHORIZONTAL;
    for (auto* line : m_rows.GetChildren()) {
        if (auto* row = line->GetSizer(); row && line->IsShown()) {
            justify_line(row->GetChildren(), horizontal ? m_size.x : m_size.y, horizontal, justify_);
        }
    }
}

namespace {

// Upstream's sunk card: radius-3xl.
constexpr int sunk_radius = 16;

} // namespace

FlexPanel::FlexPanel(wxWindow* parent) : DisplayPanel(parent), arrival_(*this) {
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    apply_background();
    follow_outside(*this);
    Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
        if (variant_ == 2) Refresh(false);
        event.Skip();
    });
    Bind(wxEVT_PAINT, [this](wxPaintEvent&) { paint(); });
    Bind(wxEVT_SYS_COLOUR_CHANGED, [this](wxSysColourChangedEvent& event) {
        apply_background();
        Refresh();
        event.Skip();
    });
}

FlexPanel::~FlexPanel() { refresh_outside(*this); }

void FlexPanel::apply_background() {
    // Children read their surroundings from this colour, so it names the surface they sit on.
    const auto palette = calm_palette();
    const auto inherited = GetParent() ? GetParent()->GetBackgroundColour() : palette.surface;
    // Upstream's sunk colour is a 4% wash of ink over whatever lies behind the card.
    SetBackgroundColour(variant_ == 2 ? mix(inherited, palette.ink, 0.04) : inherited);
}

void FlexPanel::paint_outside(wxGraphicsContext& gc, const wxRect2DDouble& bounds) {
    if (variant_ != 2) return;
    shadow_.paint(gc, bounds, FromDIP(sunk_radius), Shadow::m, calm_palette(), *this);
}

void FlexPanel::paint() {
    wxPaintDC dc(this);
    const auto size = GetClientSize();
    const auto outside = variant_ == 2 && GetParent() ? GetParent()->GetBackgroundColour() : GetBackgroundColour();
    dc.SetPen(*wxTRANSPARENT_PEN);
    dc.SetBrush(wxBrush(outside));
    dc.DrawRectangle(wxRect(size));
    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
    if (!gc) return;
    // Hairlines are placed on pixel centres already; the context must not shift them again.
    gc->DisableOffset();
    if (variant_ == 2) {
        const auto palette = calm_palette();
        const double radius = FromDIP(sunk_radius);
        const wxRect2DDouble surface(0, 0, size.x, size.y);
        // The shadow shows past the rounded corners, as it does past the edges.
        paint_outside(*gc, surface);
        paint_rounded(*gc, surface, radius, GetBackgroundColour());
        // A card arriving during a stream fades in an accent tint, as callouts do.
        if (const double glow = arrival_.level(); glow > 0) {
            paint_rounded(*gc, surface, radius, with_alpha(palette.accent, 0.12 * glow));
        }
        auto edge = gc->CreatePath();
        edge.AddRoundedRectangle(0.5, 0.5, size.x - 1, size.y - 1, radius);
        gc->SetBrush(*wxTRANSPARENT_BRUSH);
        gc->SetPen(wxPen(mix(palette.line, palette.accent_ink, 0.85 * arrival_.level()), 1));
        gc->StrokePath(edge);
    }
    paint_elevated_within(*this, *gc);
}

bool FlexPanel::set_variant(int variant) {
    if (variant_ == variant) return false;
    variant_ = variant;
    apply_background();
    Refresh();
    refresh_outside(*this);
    return true;
}

void FlexPanel::arrive() {
    if (variant_ == 2) arrival_.start();
}

} // namespace openui::wx::detail
