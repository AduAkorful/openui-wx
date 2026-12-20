#include "controls/card_controls.hpp"
#include "controls/calm_controls.hpp"
#include "controls/markdown_control.hpp"
#include "controls/media_controls.hpp"
#include "platform/gtk_accessibility.hpp"
#include "theme/calm_theme.hpp"
#include "theme/vector_icons.hpp"

#include <wx/button.h>
#include <wx/colour.h>
#include <wx/scrolwin.h>
#include <wx/brush.h>
#include <wx/graphics.h>
#include <wx/pen.h>
#include <wx/settings.h>
#include <wx/image.h>
#include <wx/stattext.h>
#include <wx/sizer.h>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace openui::wx::detail {

CardBlockControl::CardBlockControl(wxWindow* parent)
    : DisplayPanel(parent),
      previous_(new wxButton(this, wxID_ANY, wxString::FromUTF8("\u2039"), wxDefaultPosition, wxDefaultSize,
                             wxBU_EXACTFIT)),
      viewport_(new Display<wxScrolledWindow>(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                                 wxHSCROLL | wxTAB_TRAVERSAL)),
      next_(new wxButton(this, wxID_ANY, wxString::FromUTF8("\u203a"), wxDefaultPosition, wxDefaultSize,
                         wxBU_EXACTFIT)),
      items_(new wxGridSizer(2, FromDIP(8), FromDIP(8))) {
    // Cards paint their rounded corners and shadows over the page, so the block takes its colour.
    SetBackgroundColour(parent->GetBackgroundColour());
    viewport_->SetBackgroundColour(parent->GetBackgroundColour());
    auto* layout = new wxBoxSizer(wxHORIZONTAL);
    layout->Add(previous_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
    layout->Add(viewport_, 1, wxEXPAND);
    layout->Add(next_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(4));
    SetSizer(layout);
    viewport_->SetSizer(items_);
    viewport_->SetScrollRate(FromDIP(16), 0);
    viewport_->SetMinSize({FromDIP(220), FromDIP(32)});
    for (auto [button, name] : {std::pair{previous_, "Previous slide"}, std::pair{next_, "Next slide"}}) {
        // Match the upstream small square icon button so the target stays easy to hit.
        button->SetMinSize({FromDIP(28), FromDIP(28)});
        button->SetToolTip(name);
#if defined(__linux__) && defined(__WXGTK3__)
        set_gtk_accessible_name(button->GetHandle(), name);
#endif
        button->Hide();
    }
    previous_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { page(-1); });
    next_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { page(1); });
    // Scrollbar drags, wheel and keyboard scrolling all arrive as window scroll events.
    for (const auto type : {wxEVT_SCROLLWIN_TOP, wxEVT_SCROLLWIN_BOTTOM, wxEVT_SCROLLWIN_LINEUP,
                            wxEVT_SCROLLWIN_LINEDOWN, wxEVT_SCROLLWIN_PAGEUP, wxEVT_SCROLLWIN_PAGEDOWN,
                            wxEVT_SCROLLWIN_THUMBTRACK, wxEVT_SCROLLWIN_THUMBRELEASE}) {
        viewport_->Bind(type, [this](wxScrollWinEvent& event) {
            event.Skip();
            CallAfter([this] { update_paging(); });
        });
    }
    Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
        reflow(true);
        event.Skip();
    });
}

bool CardBlockControl::update(bool carousel, bool responsive, int gap, bool paged) {
    if (carousel_ == carousel && responsive_ == responsive && gap_ == gap && paged_ == paged) return false;
    if (carousel_ != carousel) viewport_->Scroll(0, 0);
    if (paged_ != paged) {
        previous_->Show(paged);
        next_->Show(paged);
    }
    paged_ = paged;
    carousel_ = carousel;
    responsive_ = responsive;
    gap_ = gap;
    items_->SetHGap(FromDIP(gap_));
    items_->SetVGap(FromDIP(gap_));
    return true;
}

void CardBlockControl::reflow(bool notify_parent) {
    if (reflowing_) return;
    reflowing_ = true;
    const auto width = GetClientSize().x;
    const auto count = static_cast<int>(items_->GetItemCount());
    const int columns = carousel_ ? std::max(1, count)
        : (count <= 1 || (responsive_ && width > 0 && width < FromDIP(560)) ? 1 : 2);
    if (items_->GetCols() != columns) items_->SetCols(columns);
    const auto content = items_->CalcMin();
    const auto track = paged_ ? width - previous_->GetBestSize().x - next_->GetBestSize().x - FromDIP(8) : width;
    const auto scrollbar = track <= 0 || content.x > track
        ? std::max(FromDIP(16), wxSystemSettings::GetMetric(wxSYS_HSCROLL_Y, this)) : 0;
    const wxSize minimum(FromDIP(220), std::max(FromDIP(32), content.y + scrollbar));
    const bool changed = viewport_->GetMinSize() != minimum;
    if (changed) {
        viewport_->SetMinSize(minimum);
        InvalidateBestSize();
    }
    Layout();
    viewport_->FitInside();
    viewport_->Layout();
    if (changed && notify_parent && GetParent() && !GetParent()->IsBeingDeleted()) {
        GetParent()->InvalidateBestSize();
        GetParent()->Layout();
    }
    update_paging();
    reflowing_ = false;
}

void CardBlockControl::page(int direction) {
    int unit = 0;
    int unused = 0;
    viewport_->GetScrollPixelsPerUnit(&unit, &unused);
    if (!paged_ || unit <= 0) return;
    std::vector<int> lefts;
    for (const auto* item : items_->GetChildren()) {
        if (const auto* window = item->GetWindow()) {
            lefts.push_back(viewport_->CalcUnscrolledPosition(window->GetPosition()).x);
        }
    }
    if (lefts.empty()) return;
    int start = 0;
    viewport_->GetViewStart(&start, &unused);
    // Like upstream, the current slide is the first whose left edge is in view.
    const auto view = start * unit - unit / 2;
    const auto found = std::find_if(lefts.begin(), lefts.end(), [view](int left) { return left >= view; });
    const auto current = found == lefts.end() ? static_cast<int>(lefts.size()) - 1
                                              : static_cast<int>(found - lefts.begin());
    const auto target = std::clamp(current + direction, 0, static_cast<int>(lefts.size()) - 1);
    viewport_->Scroll((lefts[static_cast<std::size_t>(target)] + unit / 2) / unit, -1);
    update_paging();
}

void CardBlockControl::update_paging() {
    if (!paged_) return;
    int unit = 0;
    int start = 0;
    int unused = 0;
    viewport_->GetScrollPixelsPerUnit(&unit, &unused);
    viewport_->GetViewStart(&start, &unused);
    const auto view = start * std::max(unit, 0);
    const bool can_previous = view > 0;
    const bool can_next = view + viewport_->GetClientSize().x < viewport_->GetVirtualSize().x;
    // Keep keyboard focus on a usable button when paging reaches either end.
    const auto* focus = wxWindow::FindFocus();
    if (focus == next_ && !can_next && can_previous) previous_->SetFocus();
    if (focus == previous_ && !can_previous && can_next) next_->SetFocus();
    previous_->Enable(can_previous);
    next_->Enable(can_next);
}

namespace {

// Upstream's padding and corner radius for each card kind, in pixels.
int card_padding(CardLook look) {
    return look == CardLook::snippet || look == CardLook::overview ? 10 : 12;
}

double card_radius(CardLook look) {
    switch (look) {
    case CardLook::snippet:
    case CardLook::overview:
    case CardLook::slide:
        return 14;
    case CardLook::context:
        return 12;
    case CardLook::composite:
    case CardLook::visual:
        break;
    }
    return 16;
}

// The chevron a clickable card shows, by kind; visual cards draw theirs in a badge.
int chevron_size(const CardItemSpec& spec) {
    switch (spec.look) {
    case CardLook::snippet:
        return spec.value ? 0 : 14;
    case CardLook::overview:
        return 14;
    case CardLook::context:
        return 16;
    case CardLook::composite:
    case CardLook::visual:
    case CardLook::slide:
        break;
    }
    return 0;
}

// A visual card's floating panel keeps this much room around its content.
constexpr int panel_padding = 10;
// The black wash over a picture, as upstream's overlay token in light and dark themes.
constexpr double overlay_light = 0.4;
constexpr double overlay_dark = 0.6;

// Whether a window, or anything inside it, is narrower than its text needs.
void restyle_tags(wxWindow& window) {
    for (auto* child : window.GetChildren()) {
        if (auto* tags = dynamic_cast<TagStrip*>(child)) tags->restyle();
        else restyle_tags(*child);
    }
}

bool truncated(wxWindow& window) {
    if (!window.IsShown()) return false;
    if (window.GetSize().x + 1 < window.GetBestSize().x) return true;
    for (auto* child : window.GetChildren()) {
        if (truncated(*child)) return true;
    }
    return false;
}

// Upstream's snippet sides keep each line of text on one line, ending in an ellipsis; the
// value side sets its text against the card's end.
void snippet_text(wxWindow& window, bool end) {
    for (auto* child : window.GetChildren()) {
        if (auto* label = dynamic_cast<WrapLabel*>(child)) {
            label->set_single_line(true);
            if (end) label->set_end_aligned();
        } else {
            snippet_text(*child, end);
        }
    }
}

void set_tooltip(wxWindow& window, const wxString& tip) {
    if (tip.empty()) {
        window.UnsetToolTip();
    } else if (window.GetToolTipText() != tip) {
        window.SetToolTip(tip);
    }
    for (auto* child : window.GetChildren()) set_tooltip(*child, tip);
}

// Scales and centre-crops a picture to fill exactly size, as CSS background-size: cover.
wxBitmap cover(const wxBitmap& picture, const wxSize& size) {
    if (!picture.IsOk() || size.x <= 0 || size.y <= 0) return {};
    auto image = picture.ConvertToImage();
    const double ratio = std::max(static_cast<double>(size.x) / image.GetWidth(),
                                  static_cast<double>(size.y) / image.GetHeight());
    const int width = std::max(size.x, static_cast<int>(std::ceil(image.GetWidth() * ratio)));
    const int height = std::max(size.y, static_cast<int>(std::ceil(image.GetHeight() * ratio)));
    image.Rescale(width, height, wxIMAGE_QUALITY_HIGH);
    return wxBitmap(image.GetSubImage(wxRect((width - size.x) / 2, (height - size.y) / 2, size.x, size.y)));
}

} // namespace

CardItemControl::CardItemControl(wxWindow* parent, CardLook look, bool action, bool tinted, bool slide)
    : ClickSurface(parent), contents_(new wxBoxSizer(look == CardLook::snippet ? wxHORIZONTAL : wxVERTICAL)) {
    spec_.look = look;
    spec_.action = action;
    spec_.tinted = tinted;
    // Children read the surface they sit on from this colour, so it is set before they exist.
    apply_colours();
    auto* row = new wxBoxSizer(wxHORIZONTAL);
    row->Add(contents_, 1, wxEXPAND);
    const int align = look == CardLook::snippet ? wxALIGN_CENTER_VERTICAL : wxALIGN_TOP;
    accessory_ = row->Add(0, 0, 0, align | wxLEFT, FromDIP(8));
    accessory_->Show(false);
    auto* layout = new wxBoxSizer(wxVERTICAL);
    layout->Add(row, 1, wxEXPAND | wxALL, raised_margin(*this) + FromDIP(card_padding(look)));
    SetSizer(layout);
    // Upstream carousel slides are 280 pixels wide, and visual cards at least 280 tall.
    SetMinSize({FromDIP(slide ? 280 : 220), look == CardLook::visual ? FromDIP(280) : wxDefaultCoord});
}

wxColour CardItemControl::behind() const {
    return GetParent() ? GetParent()->GetBackgroundColour() : calm_palette().page;
}

wxColour CardItemControl::fill(const CalmPalette& palette) const {
    // Upstream's static cards are faint washes of ink over what is behind them; clickable
    // snippet, overview and composite cards are raised onto the surface.
    const auto back = behind();
    const auto subtle = mix(back, palette.ink, 0.03);
    switch (spec_.look) {
    case CardLook::context:
        return spec_.action || spec_.tinted ? mix(back, palette.ink, 0.055) : subtle;
    case CardLook::visual:
        return subtle;
    case CardLook::slide:
        return spec_.tinted ? subtle : palette.surface;
    case CardLook::snippet:
    case CardLook::overview:
    case CardLook::composite:
        break;
    }
    return spec_.action ? palette.surface : subtle;
}

void CardItemControl::apply_colours() {
    const auto palette = calm_palette();
    // A visual card's content sits in its floating panel, so it takes the panel's colour.
    const auto previous = GetBackgroundColour();
    const auto next = spec_.look == CardLook::visual ? palette.surface : fill(palette);
    if (previous != next) {
        SetBackgroundColour(next);
        // Content that took the card's colour as its own background follows it.
        std::vector<wxWindow*> pending(GetChildren().begin(), GetChildren().end());
        while (!pending.empty()) {
            auto* window = pending.back();
            pending.pop_back();
            if (window->GetBackgroundColour() != previous) continue;
            window->SetBackgroundColour(next);
            window->Refresh();
            pending.insert(pending.end(), window->GetChildren().begin(), window->GetChildren().end());
        }
    }
    if (spec_.look != CardLook::context) return;
    // Upstream's context title is secondary text over a bold body; over a picture both turn white.
    if (auto* title = dynamic_cast<wxStaticText*>(title_)) {
        title->SetForegroundColour(pictured() ? with_alpha(*wxWHITE, 0.6) : palette.sub);
    }
    if (auto* body = dynamic_cast<wxStaticText*>(foot_)) body->SetForegroundColour(pictured() ? *wxWHITE : palette.ink);
}

bool CardItemControl::update(const CardItemSpec& spec, ImageRegistry& images) {
    // A picture that was not approved yet is looked up again on the next update.
    if (initialized_ && spec_ == spec && !unavailable()) return false;
    const bool was_pictured = pictured();
    if (!initialized_ || spec.image != spec_.image || !picture_.IsOk()) {
        // One copy at a bounded size; the card crops it to its own size when that changes.
        picture_ = spec.image.empty() ? wxBitmap() : images.render(spec.image, *this, 960, 960);
        covered_ = wxBitmap();
    }
    spec_ = spec;
    initialized_ = true;
    apply_colours();
    // A picture can stream in after the card's tags, which then take its translucent look.
    if (pictured() != was_pictured) restyle_tags(*this);
    const int chevron = can_activate() ? chevron_size(spec) : 0;
    accessory_->SetMinSize(FromDIP(wxSize(chevron, chevron)));
    accessory_->Show(chevron > 0);
    // As upstream's aria-label, a card on a picture is named by the picture's alt text.
    auto name = spec.image.empty() ? wxString() : spec.image_alt;
    if (name.empty()) name = spec.title;
    if (name.empty()) name = "Card";
    set_action(spec.action, spec.enabled, name);
    // set_action decides whether the card can be clicked, which shows or hides its chevron.
    const int shown = can_activate() ? chevron_size(spec) : 0;
    if (shown != chevron) {
        accessory_->SetMinSize(FromDIP(wxSize(shown, shown)));
        accessory_->Show(shown > 0);
    }
    update_tooltips();
    InvalidateBestSize();
    Layout();
    Refresh(false);
    return true;
}

void CardItemControl::arrange(wxWindow& part, std::string_view slot, int& proportion, int& flags, int& border) {
    switch (spec_.look) {
    case CardLook::visual:
        if (slot == "tag") {
            // The tag keeps its own width at the top left, clear of the action badge.
            flags = wxALIGN_LEFT;
            border = 0;
        } else if (slot == "body") {
            foot_ = &part;
            proportion = 0;
            flags = wxEXPAND | wxALL;
            border = FromDIP(panel_padding);
        }
        break;
    case CardLook::context:
        if (slot == "title") {
            title_ = &part;
            flags = wxEXPAND;
            border = 0;
        } else if (slot == "body") {
            foot_ = &part;
            flags = wxEXPAND | wxTOP;
            border = FromDIP(18);
        }
        break;
    case CardLook::snippet:
    case CardLook::overview:
    case CardLook::composite:
    case CardLook::slide:
        break;
    }
    apply_colours();
}

bool CardItemControl::Layout() {
    const bool laid = ClickSurface::Layout();
    // Upstream pushes the body to the card's foot when the card is taller than its content.
    if (foot_ && foot_->IsShown() && foot_->GetParent() == this) {
        const int inset = spec_.look == CardLook::visual ? FromDIP(panel_padding) : 0;
        const int bottom = GetClientSize().y - raised_margin(*this) - FromDIP(card_padding(spec_.look)) - inset;
        const auto rect = foot_->GetRect();
        if (bottom - rect.height > rect.y) foot_->Move(rect.x, bottom - rect.height);
    }
    // Whether a side is cut short is known once its own content has been laid out too.
    if (spec_.look == CardLook::snippet && !tooltips_pending_) {
        tooltips_pending_ = true;
        CallAfter([this] {
            tooltips_pending_ = false;
            update_tooltips();
        });
    }
    return laid;
}

std::optional<Tone> CardItemControl::tag_tone(const wxString& tone) const {
    const auto palette = calm_palette();
    // Tags over a picture are translucent black with white text, as upstream's.
    if (pictured()) return Tone{with_alpha(*wxBLACK, 0.4), *wxWHITE};
    // A visual card's tag sits on the card's own wash rather than on its panel.
    if (spec_.look == CardLook::visual) return palette.tone(tone, fill(palette));
    return std::nullopt;
}

void CardItemControl::update_tooltips() {
    if (spec_.look != CardLook::snippet) return;
    const auto tip = [](const wxString& heading, const wxString& content) {
        return heading.empty() || content.empty() ? heading + content : heading + "\n" + content;
    };
    // Each side shows its full text only while it is cut short, as upstream's tooltips do.
    for (std::size_t side = 0; side < 2 && side < contents_->GetItemCount(); ++side) {
        auto* window = contents_->GetItem(side)->GetWindow();
        if (!window) continue;
        snippet_text(*window, side == 1);
        set_tooltip(*window, truncated(*window) ? tip(spec_.tooltip[2 * side], spec_.tooltip[2 * side + 1])
                                                : wxString());
    }
}

void CardItemControl::paint_picture(wxGraphicsContext& gc, const wxRect2DDouble& rect, double radius,
                                    const CalmPalette& palette) {
    const wxSize size(static_cast<int>(rect.m_width), static_cast<int>(rect.m_height));
    if (!covered_.IsOk() || covered_.GetSize() != size) covered_ = cover(picture_, size);
    if (!covered_.IsOk()) return;
    gc.PushState();
    gc.Translate(rect.m_x, rect.m_y);
    auto shape = gc.CreatePath();
    shape.AddRoundedRectangle(0, 0, rect.m_width, rect.m_height, radius);
    gc.SetPen(*wxTRANSPARENT_PEN);
    // The picture fills the rounded card as a pattern, so its corners stay smooth.
    gc.SetBrush(wxBrush(covered_));
    gc.FillPath(shape);
    // Upstream darkens visual cards toward their foot and context cards evenly.
    const double wash = palette.dark ? overlay_dark : overlay_light;
    if (spec_.look == CardLook::visual) {
        gc.SetBrush(gc.CreateLinearGradientBrush(0, 0, 0, rect.m_height, with_alpha(*wxBLACK, 0.12),
                                                 with_alpha(*wxBLACK, 0.56)));
    } else {
        gc.SetBrush(wxBrush(with_alpha(*wxBLACK, wash)));
    }
    gc.FillPath(shape);
    gc.PopState();
}

void CardItemControl::paint_accessory(wxGraphicsContext& gc, const wxRect2DDouble& rect, const CalmPalette& palette) {
    if (!can_activate()) return;
    if (spec_.look == CardLook::visual) {
        // Upstream's visual action badge: a chevron on translucent black at the top right.
        const double badge = FromDIP(24);
        const double inset = FromDIP(12);
        const wxRect2DDouble box(rect.m_x + rect.m_width - inset - badge, rect.m_y + inset, badge, badge);
        paint_rounded(gc, box, FromDIP(6), with_alpha(*wxBLACK, 0.4));
        const int side = FromDIP(16);
        if (const auto chevron = vector_icon("chevron-right", 16, *wxWHITE); chevron.IsOk()) {
            gc.DrawBitmap(chevron.GetBitmapFor(this), box.m_x + (badge - side) / 2, box.m_y + (badge - side) / 2, side,
                          side);
        }
        return;
    }
    if (!accessory_->IsShown()) return;
    const int size = chevron_size(spec_);
    const auto area = accessory_->GetRect();
    // Context chevrons take the card's text colour, softened as upstream's 0.7 opacity.
    const auto ink = spec_.look == CardLook::context ? mix(fill(palette), pictured() ? *wxWHITE : palette.ink, 0.7)
                                                     : palette.sub;
    if (const auto chevron = vector_icon("chevron-right", size, ink); chevron.IsOk()) {
        const int side = FromDIP(size);
        gc.DrawBitmap(chevron.GetBitmapFor(this), area.x, area.y + (area.height - side) / 2.0, side, side);
    }
}

void CardItemControl::paint(wxGraphicsContext& gc, const CalmPalette& palette) {
    const double scale = GetDPIScaleFactor();
    const double margin = raised_margin(*this);
    const auto size = GetClientSize();
    const wxRect2DDouble rect(margin, margin, size.x - 2 * margin, size.y - 2 * margin);
    const double radius = card_radius(spec_.look) * scale;
    const auto surface = fill(palette);
    // Pointing at a clickable card drops its shadow, where upstream also shrinks it slightly.
    if (can_activate() && !hovered()) {
        paint_raised(gc, rect, radius, surface, palette, scale);
    } else {
        paint_rounded(gc, rect, radius, surface);
    }
    if (pictured()) paint_picture(gc, rect, radius, palette);
    // Upstream's context cards have no outline; the others are outlined, more firmly when
    // they can be clicked.
    if (spec_.look != CardLook::context) {
        auto edge = gc.CreatePath();
        edge.AddRoundedRectangle(rect.m_x + 0.5, rect.m_y + 0.5, rect.m_width - 1, rect.m_height - 1, radius);
        gc.SetBrush(*wxTRANSPARENT_BRUSH);
        gc.SetPen(wxPen(spec_.action ? mix(palette.line, palette.ink, 0.18) : palette.line, 1));
        gc.StrokePath(edge);
    }
    if (spec_.look == CardLook::visual && foot_ && foot_->IsShown()) {
        // The body's floating panel, on the surface colour its content already has.
        const auto body = foot_->GetRect();
        const int pad = FromDIP(panel_padding);
        const wxRect2DDouble panel(body.x - pad, body.y - pad, body.width + 2 * pad, body.height + 2 * pad);
        paint_rounded(gc, panel, 10 * scale, palette.surface);
        auto edge = gc.CreatePath();
        edge.AddRoundedRectangle(panel.m_x + 0.5, panel.m_y + 0.5, panel.m_width - 1, panel.m_height - 1, 10 * scale);
        gc.SetBrush(*wxTRANSPARENT_BRUSH);
        gc.SetPen(wxPen(palette.line, 1));
        gc.StrokePath(edge);
    }
    paint_accessory(gc, rect, palette);
    if (focused()) {
        auto ring = gc.CreatePath();
        ring.AddRoundedRectangle(rect.m_x - 3 * scale, rect.m_y - 3 * scale, rect.m_width + 6 * scale,
                                 rect.m_height + 6 * scale, radius + 3 * scale);
        gc.SetBrush(*wxTRANSPARENT_BRUSH);
        gc.SetPen(wxPen(palette.accent, std::max(1, static_cast<int>(std::lround(2 * scale)))));
        gc.StrokePath(ring);
    }
}

} // namespace openui::wx::detail
