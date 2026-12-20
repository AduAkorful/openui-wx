#include "controls/card_controls.hpp"
#include "controls/calm_controls.hpp"
#include "controls/markdown_control.hpp"
#include "controls/media_controls.hpp"
#include "platform/gtk_accessibility.hpp"
#include "platform/gtk_overlay.hpp"
#include "theme/calm_theme.hpp"
#include "theme/vector_icons.hpp"

#include <wx/bmpbuttn.h>
#include <wx/button.h>
#include <wx/dcclient.h>
#include <wx/colour.h>
#include <wx/scrolwin.h>
#include <wx/brush.h>
#include <wx/graphics.h>
#include <wx/pen.h>
#include <wx/settings.h>
#include <wx/image.h>
#include <wx/stattext.h>
#include <wx/toplevel.h>
#include <wx/weakref.h>
#include <wx/sizer.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <memory>
#include <tuple>
#include <utility>
#include <vector>

namespace openui::wx::detail {

namespace {

// Upstream's carousel masks fade this far into the track: the card blocks' space-3xl, and
// the Carousel's own 40 pixels.
constexpr int block_fade = 48;
constexpr int carousel_fade = 40;
// Upstream's container queries: a responsive grid takes two columns once the block is at
// most the first width, and one column at most the second.
constexpr int two_columns = 768;
constexpr int one_column = 480;
// Upstream's Carousel narrows its slides while the window is at most this wide.
constexpr int narrow_window = 400;
// A scroll settles onto a slide once no further scrolling arrives for this long.
constexpr int snap_delay_ms = 150;
// Pixels a carousel moves for one line of wheel scrolling.
constexpr int wheel_line = 16;
// Upstream's carousel tracks: space-2xs above and below.
constexpr int track_padding = 4;

int max_per_row(CardBlockKind kind) {
    return kind == CardBlockKind::snippet || kind == CardBlockKind::composite ? 2 : 3;
}

// The width of one carousel card, as upstream's carousel-item rules set it.
int track_item_width(CardBlockKind kind, bool narrow_block, bool responsive, bool narrow_top) {
    switch (kind) {
    case CardBlockKind::carousel:
        return narrow_top ? 248 : 280;
    case CardBlockKind::overview:
        // Upstream narrows overview cards whether or not the block is responsive.
        return narrow_block ? 200 : 240;
    case CardBlockKind::composite:
    case CardBlockKind::visual:
        return responsive && narrow_block ? 280 : 320;
    case CardBlockKind::snippet:
    case CardBlockKind::context:
        break;
    }
    return responsive && narrow_block ? 240 : 280;
}

// Whether a window can paint over others and let the pointer through to them.
constexpr bool overlays_pass_input() {
#if defined(__linux__) && defined(__WXGTK3__)
    return true;
#else
    return false;
#endif
}

// Paints the page colour fading into the track over the cards under it, as upstream's mask
// fades them out, and lets the pointer through to them.
class EdgeFade final : public wxWindow {
public:
    EdgeFade(wxWindow* parent, bool left) : left_(left) {
        // Must precede Create, so the window composes over what is under it.
        SetBackgroundStyle(wxBG_STYLE_TRANSPARENT);
        Create(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE);
        Hide();
        Bind(wxEVT_PAINT, [this](wxPaintEvent&) { paint(); });
    }

    bool AcceptsFocus() const override { return false; }
    bool AcceptsFocusFromKeyboard() const override { return false; }

    // Returns whether the pointer now passes through; it cannot before the window is realized.
    bool pass_input() {
#if defined(__linux__) && defined(__WXGTK3__)
        if (!passes_) passes_ = pass_pointer_input(*this);
#endif
        return passes_;
    }

private:
    void paint() {
        wxPaintDC dc(this);
        pass_input();
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        const auto size = GetClientSize();
        const auto solid = GetParent()->GetBackgroundColour();
        const wxColour clear(solid.Red(), solid.Green(), solid.Blue(), 0);
        gc->SetBrush(gc->CreateLinearGradientBrush(0, 0, size.x, 0, left_ ? solid : clear, left_ ? clear : solid));
        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->DrawRectangle(0, 0, size.x, size.y);
    }

    bool left_;
    bool passes_ = false;
};

// Holds a paging button over the track on upstream's rounded foreground plate, letting the
// cards show past its corners.
class FloatingPlate final : public wxPanel {
public:
    explicit FloatingPlate(wxWindow* parent) {
        SetBackgroundStyle(wxBG_STYLE_TRANSPARENT);
        Create(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxBORDER_NONE);
        Hide();
        Bind(wxEVT_PAINT, [this](wxPaintEvent&) {
            wxPaintDC dc(this);
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
            if (!gc) return;
            const auto size = GetClientSize();
            gc->SetBrush(wxBrush(calm_palette().surface));
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->DrawRoundedRectangle(0, 0, size.x, size.y, FromDIP(6));
        });
    }
};

// The scrolled window this one sits in, which takes the wheel the track does not use.
wxWindow* scrolling_ancestor(wxWindow& window) {
    for (auto* parent = window.GetParent(); parent; parent = parent->GetParent()) {
        if (dynamic_cast<wxScrollHelperBase*>(parent)) return parent;
        if (parent->IsTopLevel()) break;
    }
    return nullptr;
}

} // namespace

std::vector<int> card_rows(int count, int per_row) {
    if (count <= 0) return {};
    if (count == 1 || per_row <= 1) return std::vector<int>(static_cast<std::size_t>(count), 1);
    if (per_row == 2) {
        std::vector<int> rows(static_cast<std::size_t>(count / 2), 2);
        if (count % 2) rows.push_back(1);
        return rows;
    }
    if (count % 3 == 0) return std::vector<int>(static_cast<std::size_t>(count / 3), 3);
    if (count % 3 == 2) {
        // The pair goes in the middle, so the block opens and closes on full rows.
        std::vector<int> rows(static_cast<std::size_t>(count / 3), 3);
        rows.insert(rows.begin() + static_cast<std::ptrdiff_t>((rows.size() + 1) / 2), 2);
        return rows;
    }
    std::vector<int> rows(static_cast<std::size_t>((count - 4) / 3), 3);
    rows.insert(rows.end(), {2, 2});
    return rows;
}

bool CardLayout::set_grid(int per_row) {
    if (item_width_ == 0 && per_row_ == per_row) return false;
    per_row_ = per_row;
    item_width_ = 0;
    padding_ = 0;
    return true;
}

bool CardLayout::set_track(int item_width, int padding) {
    if (item_width_ == item_width && padding_ == padding) return false;
    item_width_ = item_width;
    padding_ = padding;
    return true;
}

bool CardLayout::set_gap(int gap) {
    if (gap_ == gap) return false;
    gap_ = gap;
    return true;
}

std::vector<wxSizerItem*> CardLayout::shown() const {
    std::vector<wxSizerItem*> items;
    for (auto* item : GetChildren()) {
        if (item->IsShown()) items.push_back(item);
    }
    return items;
}

std::vector<int> CardLayout::rows() const {
    return item_width_ > 0 ? std::vector<int>{} : card_rows(static_cast<int>(shown().size()), per_row_);
}

wxSize CardLayout::CalcMin() {
    const auto items = shown();
    if (items.empty()) return {0, 0};
    if (item_width_ > 0) {
        int height = 0;
        for (auto* item : items) height = std::max(height, item->CalcMin().y);
        const int count = static_cast<int>(items.size());
        return {count * item_width_ + (count - 1) * gap_, height + 2 * padding_};
    }
    // Rows share the width, so cards set only the height; each row is as tall as its tallest.
    int height = 0;
    std::size_t next = 0;
    for (const int count : card_rows(static_cast<int>(items.size()), per_row_)) {
        int row = 0;
        for (int column = 0; column < count; ++column) row = std::max(row, items[next++]->CalcMin().y);
        height += row + (next > static_cast<std::size_t>(count) ? gap_ : 0);
    }
    return {0, height};
}

void CardLayout::RepositionChildren(const wxSize&) {
    const auto items = shown();
    const auto origin = GetPosition();
    const auto size = GetSize();
    if (item_width_ > 0) {
        // Like upstream's flex track, every card stretches to the tallest.
        const int height = std::max(0, size.y - 2 * padding_);
        int x = origin.x;
        for (auto* item : items) {
            item->SetDimension({x, origin.y + padding_}, {item_width_, height});
            x += item_width_ + gap_;
        }
        return;
    }
    int y = origin.y;
    std::size_t next = 0;
    for (const int count : card_rows(static_cast<int>(items.size()), per_row_)) {
        int row = 0;
        for (int column = 0; column < count; ++column) row = std::max(row, items[next + column]->CalcMin().y);
        // Spread the leftover pixels so the cards' edges line up with the block's.
        const int free = std::max(0, size.x - gap_ * (count - 1));
        int x = origin.x;
        for (int column = 0; column < count; ++column) {
            const int width = free * (column + 1) / count - free * column / count;
            items[next + column]->SetDimension({x, y}, {width, row});
            x += width + gap_;
        }
        next += static_cast<std::size_t>(count);
        y += row + gap_;
    }
}

CardBlockControl::CardBlockControl(wxWindow* parent)
    : DisplayPanel(parent),
      viewport_(new Display<wxScrolledWindow>(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                                 wxHSCROLL | wxTAB_TRAVERSAL)),
      left_fade_(new EdgeFade(this, true)),
      right_fade_(new EdgeFade(this, false)),
      previous_holder_(new FloatingPlate(this)),
      next_holder_(new FloatingPlate(this)),
      previous_(new wxBitmapButton(previous_holder_, wxID_ANY, wxBitmapBundle{})),
      next_(new wxBitmapButton(next_holder_, wxID_ANY, wxBitmapBundle{})),
      items_(new CardLayout),
      wheel_handler_(new wxEvtHandler),
      snap_timer_(this) {
    // Cards paint their rounded corners and shadows over the page, so the block takes its colour.
    SetBackgroundColour(parent->GetBackgroundColour());
    viewport_->SetBackgroundColour(parent->GetBackgroundColour());
    // The cards' shadows and focus outlines show over the track and past the block.
    open_outside(*this);
    paint_outside_beneath(*viewport_);
    auto* layout = new wxBoxSizer(wxVERTICAL);
    layout->Add(viewport_, 1, wxEXPAND);
    SetSizer(layout);
    viewport_->SetSizer(items_);
    // Pixel steps, so paging and snapping land exactly on a card's edge.
    viewport_->SetScrollRate(1, 0);
    // Upstream's tracks scroll without a scrollbar; the fades show there is more.
    viewport_->ShowScrollbars(wxSHOW_SB_NEVER, wxSHOW_SB_NEVER);
    viewport_->SetMinSize({FromDIP(220), FromDIP(32)});
    // Keyboard order follows reading order: back, the slides, then forward.
    previous_holder_->MoveBeforeInTabOrder(viewport_);
    for (auto [holder, button, name] : {std::tuple{previous_holder_, previous_, "Previous slide"},
                                        std::tuple{next_holder_, next_, "Next slide"}}) {
        // Upstream's square, small, secondary IconButton.
        style_button(*button, 1 | (1 << 3), true);
        button->SetToolTip(name);
#if defined(__linux__) && defined(__WXGTK3__)
        set_gtk_accessible_name(button->GetHandle(), name);
#endif
        auto* sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(button, 1, wxEXPAND);
        holder->SetSizer(sizer);
    }
    style_paging();
    previous_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { page(-1); });
    next_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { page(1); });
    wheel_handler_->Bind(wxEVT_MOUSEWHEEL, [this](wxMouseEvent& event) { wheel(event); });
    wheel_handler_->Bind(wxEVT_CHILD_FOCUS, [this](wxChildFocusEvent& event) {
        // Keyboard focus brings its card into view, as a browser scrolls a focused element.
        event.Skip();
        const wxWeakRef<wxWindow> focused(event.GetWindow());
        CallAfter([this, focused] {
            if (focused) reveal(*focused);
        });
    });
    viewport_->PushEventHandler(wheel_handler_);
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) { snap(); }, snap_timer_.GetId());
    Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
        reflow(true);
        event.Skip();
    });
    Bind(wxEVT_SYS_COLOUR_CHANGED, [this](wxSysColourChangedEvent& event) {
        style_paging();
        left_fade_->Refresh();
        right_fade_->Refresh();
        event.Skip();
    });
}

CardBlockControl::~CardBlockControl() {
    snap_timer_.Stop();
    // A window must not be destroyed with handlers still pushed onto it.
    viewport_->PopEventHandler(true);
}

bool CardBlockControl::update(CardBlockKind kind, bool carousel, bool responsive, int gap) {
    if (kind_ == kind && carousel_ == carousel && responsive_ == responsive && gap_ == gap) return false;
    if (carousel_ != carousel) viewport_->Scroll(0, 0);
    kind_ = kind;
    carousel_ = carousel;
    responsive_ = responsive;
    gap_ = gap;
    // Shadows and focus outlines show past the cards, so the gap is upstream's exactly.
    items_->set_gap(FromDIP(gap_));
    reflow();
    return true;
}

void CardBlockControl::reflow(bool notify_parent) {
    if (reflowing_) return;
    reflowing_ = true;
    const auto width = GetClientSize().x;
    const bool narrow_block = width > 0 && width <= FromDIP(one_column);
    if (carousel_) {
        const auto* top = wxGetTopLevelParent(this);
        const bool narrow_top = top && top->GetClientSize().x <= FromDIP(narrow_window);
        // Upstream pads the track by space-2xs above and below, room for the cards' shadows
        // and focus outlines inside the scrolling track that clips them.
        const int width = FromDIP(track_item_width(kind_, narrow_block, responsive_, narrow_top));
        items_->set_track(width, FromDIP(track_padding));
    } else if (responsive_ && narrow_block) {
        items_->set_grid(1);
    } else if (responsive_ && width > 0 && width <= FromDIP(two_columns)) {
        // Upstream's narrow grid is two columns with an odd last card across both, which is
        // rows of two and a final row of one.
        items_->set_grid(2);
    } else {
        items_->set_grid(max_per_row(kind_));
    }
    const auto content = items_->CalcMin();
    const wxSize minimum(FromDIP(220), std::max(FromDIP(32), content.y));
    const bool changed = viewport_->GetMinSize() != minimum;
    if (changed) {
        viewport_->SetMinSize(minimum);
        InvalidateBestSize();
    }
    Layout();
    viewport_->FitInside();
    viewport_->Layout();
    // A narrower or emptier track may end before the current offset.
    if (offset() > scroll_range()) viewport_->Scroll(scroll_range(), -1);
    if (changed && notify_parent && GetParent() && !GetParent()->IsBeingDeleted()) {
        GetParent()->InvalidateBestSize();
        GetParent()->Layout();
    }
    update_edges();
    reflowing_ = false;
}

int CardBlockControl::offset() const {
    int x = 0;
    int y = 0;
    viewport_->GetViewStart(&x, &y);
    return x;
}

int CardBlockControl::scroll_range() const {
    return std::max(0, viewport_->GetVirtualSize().x - viewport_->GetClientSize().x);
}

void CardBlockControl::scroll_to(int offset) {
    viewport_->Scroll(std::clamp(offset, 0, scroll_range()), -1);
    update_edges();
}

void CardBlockControl::reveal(const wxWindow& focused) {
    // The event names the focused window, which may sit deep inside its card.
    const wxWindow* within = &focused;
    while (within && within->GetParent() != viewport_) within = within->GetParent();
    if (!within) return;
    const auto& card = *within;
    const int left = viewport_->CalcUnscrolledPosition(card.GetPosition()).x;
    const int width = viewport_->GetClientSize().x;
    const int view = offset();
    if (left < view || card.GetSize().x > width) scroll_to(left);
    else if (left + card.GetSize().x > view + width) scroll_to(left + card.GetSize().x - width);
    else update_edges();
}

std::vector<int> CardBlockControl::item_lefts() const {
    std::vector<int> lefts;
    for (const auto* item : items_->GetChildren()) {
        if (const auto* window = item->GetWindow(); window && window->IsShown()) {
            lefts.push_back(viewport_->CalcUnscrolledPosition(window->GetPosition()).x);
        }
    }
    return lefts;
}

void CardBlockControl::page(int direction) {
    const auto lefts = item_lefts();
    if (kind_ != CardBlockKind::carousel || lefts.empty()) return;
    snap_timer_.Stop();
    // Like upstream, the current slide is the first whose left edge is in view.
    const int view = offset();
    const auto found = std::find_if(lefts.begin(), lefts.end(), [view](int left) { return left >= view; });
    const auto current = found == lefts.end() ? static_cast<int>(lefts.size()) - 1
                                              : static_cast<int>(found - lefts.begin());
    const auto target = std::clamp(current + direction, 0, static_cast<int>(lefts.size()) - 1);
    scroll_to(lefts[static_cast<std::size_t>(target)]);
}

void CardBlockControl::snap() {
    if (kind_ != CardBlockKind::carousel || !carousel_) return;
    // Upstream's Carousel snaps each slide's start to the track's, mandatorily; a start past
    // the end of the track rests at the end.
    const int view = offset();
    const int range = scroll_range();
    int best = view;
    int distance = std::numeric_limits<int>::max();
    for (const int left : item_lefts()) {
        const int candidate = std::clamp(left, 0, range);
        if (std::abs(candidate - view) < distance) {
            distance = std::abs(candidate - view);
            best = candidate;
        }
    }
    if (best != view) scroll_to(best);
}

void CardBlockControl::wheel(wxMouseEvent& event) {
    // Upstream's tracks scroll sideways; an upright wheel scrolls the page, as a browser does
    // over a track that only overflows across.
    const bool across = event.GetWheelAxis() == wxMOUSE_WHEEL_HORIZONTAL || event.ShiftDown();
    if (carousel_ && across && scroll_range() > 0 && event.GetWheelDelta() > 0) {
        const int sign = event.GetWheelAxis() == wxMOUSE_WHEEL_HORIZONTAL ? 1 : -1;
        const int pixels = sign * event.GetWheelRotation() * event.GetLinesPerAction() * FromDIP(wheel_line)
            / event.GetWheelDelta();
        scroll_to(offset() + pixels);
        if (kind_ == CardBlockKind::carousel) snap_timer_.StartOnce(snap_delay_ms);
        return;
    }
    if (auto* page = scrolling_ancestor(*this)) page->GetEventHandler()->ProcessEvent(event);
}

void CardBlockControl::update_edges() {
    const int view = offset();
    const bool before = carousel_ && view > 0;
    const bool after = carousel_ && view < scroll_range();
    const bool fades = overlays_pass_input();
    const bool paged = kind_ == CardBlockKind::carousel;
    // A paging button leaves once its side cannot scroll; focus moves to the other one.
    const auto* focus = wxWindow::FindFocus();
    if (focus == next_ && !after && before) previous_->SetFocus();
    if (focus == previous_ && !before && after) next_->SetFocus();
    left_fade_->Show(fades && before);
    right_fade_->Show(fades && after);
    previous_holder_->Show(paged && before);
    next_holder_->Show(paged && after);
    place_overlays();
    // The fades compose over cards that just moved under them.
    if (left_fade_->IsShown()) left_fade_->Refresh();
    if (right_fade_->IsShown()) right_fade_->Refresh();
}

void CardBlockControl::place_overlays() {
    const auto size = GetClientSize();
    const int fade = FromDIP(kind_ == CardBlockKind::carousel ? carousel_fade : block_fade);
    left_fade_->SetSize(0, 0, std::min(fade, size.x / 2), size.y);
    right_fade_->SetSize(size.x - std::min(fade, size.x / 2), 0, std::min(fade, size.x / 2), size.y);
    for (auto* holder : {previous_holder_, next_holder_}) {
        const auto button = holder->GetBestSize();
        const int x = holder == previous_holder_ ? 0 : size.x - button.x;
        holder->SetSize(x, (size.y - button.y) / 2, button.x, button.y);
    }
}

void CardBlockControl::style_paging() {
    const auto ink = calm_palette().ink;
    previous_->SetBitmap(vector_icon("chevron-left", 16, ink));
    next_->SetBitmap(vector_icon("chevron-right", 16, ink));
    for (auto* holder : {previous_holder_, next_holder_}) {
        holder->InvalidateBestSize();
        holder->Refresh();
    }
}

namespace {

// Half the gap between a composite card's parts; its padding makes up the rest of 12.
constexpr int composite_half_gap = 6;

// Upstream's padding and corner radius for each card kind, in pixels. A composite card's
// parts carry half of upstream's 12-pixel gap on every side, so its own padding is the rest.
int card_padding(CardLook look) {
    if (look == CardLook::composite) return 12 - composite_half_gap;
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

CardItemControl::CardItemControl(wxWindow* parent, CardLook look, bool action, bool tinted)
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
    layout->Add(row, 1, wxEXPAND | wxALL, FromDIP(card_padding(look)));
    SetSizer(layout);
    follow_outside(*this);
    // The block sets each card's width; upstream's visual cards are at least 280 tall.
    if (look == CardLook::visual) SetMinSize({wxDefaultCoord, FromDIP(280)});
}

CardItemControl::~CardItemControl() { refresh_outside(*this); }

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
    case CardLook::composite:
        // Header, body parts and footer are 12 apart, and the footer sits at the card's foot.
        flags = wxEXPAND | wxALL;
        border = FromDIP(composite_half_gap);
        if (slot == "footer") foot_ = &part;
        break;
    case CardLook::snippet:
    case CardLook::overview:
    case CardLook::slide:
        break;
    }
    apply_colours();
}

bool CardItemControl::Layout() {
    const bool laid = ClickSurface::Layout();
    // Upstream pushes the body to the card's foot when the card is taller than its content.
    if (foot_ && foot_->IsShown() && foot_->GetParent() == this) {
        const int inset = spec_.look == CardLook::visual      ? FromDIP(panel_padding)
                        : spec_.look == CardLook::composite ? FromDIP(composite_half_gap) : 0;
        const int bottom = GetClientSize().y - FromDIP(card_padding(spec_.look)) - inset;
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

void CardItemControl::paint_outside(wxGraphicsContext& gc, const wxRect2DDouble& bounds) {
    const double scale = GetDPIScaleFactor();
    const double radius = card_radius(spec_.look) * scale;
    // Upstream's clickable snippet and visual cards cast shadow-s, overview and composite
    // cards shadow-m, and context cards none. Pointing at one drops its shadow, where
    // upstream also shrinks it slightly.
    if (can_activate() && !hovered()) {
        const auto shadow = spec_.look == CardLook::snippet || spec_.look == CardLook::visual ? Shadow::s
            : spec_.look == CardLook::overview || spec_.look == CardLook::composite             ? Shadow::m
                                                                                                 : Shadow::none;
        shadow_.paint(gc, bounds, radius, shadow, calm_palette(), *this);
    }
    if (focused()) {
        // Upstream's focus-visible outline: 2 pixels of the accent, 2 pixels out.
        auto ring = gc.CreatePath();
        ring.AddRoundedRectangle(bounds.m_x - 3 * scale, bounds.m_y - 3 * scale, bounds.m_width + 6 * scale,
                                 bounds.m_height + 6 * scale, radius + 3 * scale);
        gc.SetBrush(*wxTRANSPARENT_BRUSH);
        gc.SetPen(wxPen(calm_palette().accent, std::max(1, static_cast<int>(std::lround(2 * scale)))));
        gc.StrokePath(ring);
    }
}

void CardItemControl::paint(wxGraphicsContext& gc, const CalmPalette& palette) {
    const double scale = GetDPIScaleFactor();
    const auto size = GetClientSize();
    const wxRect2DDouble rect(0, 0, size.x, size.y);
    const double radius = card_radius(spec_.look) * scale;
    // The shadow and focus outline show past the rounded corners, as past the edges.
    paint_outside(gc, rect);
    paint_rounded(gc, rect, radius, fill(palette));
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
}

} // namespace openui::wx::detail
