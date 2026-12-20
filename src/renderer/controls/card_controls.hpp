#pragma once

#include "controls/display_panel.hpp"

#include "controls/surface.hpp"
#include "theme/calm_theme.hpp"
#include "theme/elevation.hpp"

#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/string.h>
#include <wx/timer.h>

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class wxBoxSizer;
class wxButton;
class wxScrolledWindow;
class wxSizerItem;
class wxMouseEvent;

namespace openui::wx::detail {

class ImageRegistry;

// The upstream card blocks, which set how many cards share a grid row and how wide a
// carousel card is, and the Carousel component, which pages its slides.
enum class CardBlockKind { snippet, overview, context, composite, visual, carousel };

inline CardBlockKind card_block_kind(const wxString& component) {
    if (component == "SnippetCardBlock") return CardBlockKind::snippet;
    if (component == "ContextCardBlock") return CardBlockKind::context;
    if (component == "CompositeCardBlock") return CardBlockKind::composite;
    if (component == "VisualCardBlock") return CardBlockKind::visual;
    if (component == "Carousel") return CardBlockKind::carousel;
    return CardBlockKind::overview;
}

// Upstream's getRowConfiguration: rows of at most `per_row` (2 or 3) cards that avoid ending
// on a lone card when they can.
std::vector<int> card_rows(int count, int per_row);

// Places card items as upstream's CardBlockLayout does: rows whose cards share the width
// equally, each row as tall as its tallest card, or one track of fixed-width cards that are
// all as tall as the tallest.
class CardLayout final : public wxSizer {
public:
    // Rows of at most `per_row` cards, planned from the cards shown at each layout so a new
    // card never waits for a reflow. Each setter returns whether anything changed.
    bool set_grid(int per_row);
    // One track of cards `item_width` wide, with `padding` above and below.
    bool set_track(int item_width, int padding);
    bool set_gap(int gap);
    std::vector<int> rows() const;
    // The width of each card on a track, or 0 for rows.
    int item_width() const { return item_width_; }
    int gap() const { return gap_; }

    wxSize CalcMin() override;
    void RepositionChildren(const wxSize& minimum) override;

private:
    std::vector<wxSizerItem*> shown() const;

    int per_row_ = 2;
    int item_width_ = 0;
    int padding_ = 0;
    int gap_ = 0;
};

// A card block or Carousel. A carousel scrolls one track without a scrollbar; like upstream's
// masks, fades float over whichever edge has more cards beyond it, and a Carousel's paging
// buttons float over the edges that can scroll.
class CardBlockControl final : public DisplayPanel {
public:
    explicit CardBlockControl(wxWindow* parent);
    ~CardBlockControl() override;
    CardBlockControl(const CardBlockControl&) = delete;
    CardBlockControl& operator=(const CardBlockControl&) = delete;
    bool update(CardBlockKind kind, bool carousel, bool responsive, int gap);
    void reflow(bool notify_parent = false);
    void page(int direction);
    wxScrolledWindow* viewport() const { return viewport_; }
    CardLayout* items() const { return items_; }
    wxButton* previous_button() const { return previous_; }
    wxButton* next_button() const { return next_; }
    // The horizontal scroll offset, in pixels.
    int offset() const;

private:
    void scroll_to(int offset);
    // Scrolls just far enough to show the card holding a focused window, or the card's start
    // if it is wider than the view.
    void reveal(const wxWindow& focused);
    int scroll_range() const;
    void wheel(wxMouseEvent& event);
    void update_edges();
    void place_overlays();
    void snap();
    void style_paging();
    std::vector<int> item_lefts() const;

    wxScrolledWindow* viewport_;
    wxWindow* left_fade_;
    wxWindow* right_fade_;
    wxWindow* previous_holder_;
    wxWindow* next_holder_;
    wxButton* previous_;
    wxButton* next_;
    CardLayout* items_;
    // Takes the track's wheel events ahead of the scrolled window's own handling.
    wxEvtHandler* wheel_handler_;
    wxTimer snap_timer_;
    CardBlockKind kind_ = CardBlockKind::overview;
    bool carousel_ = false;
    bool responsive_ = true;
    int gap_ = -1;
    bool reflowing_ = false;
};

// The upstream card kinds, and the slides of a Carousel, which share their frame.
enum class CardLook { snippet, overview, context, composite, visual, slide };

// The look of an upstream card item, by its component name.
inline CardLook card_look(const wxString& component) {
    if (component == "SnippetCardItem") return CardLook::snippet;
    if (component == "ContextCardItem") return CardLook::context;
    if (component == "CompositeCardItem") return CardLook::composite;
    if (component == "VisualCardItem") return CardLook::visual;
    if (component == "CarouselItem") return CardLook::slide;
    return CardLook::overview;
}

struct CardItemSpec {
    CardLook look = CardLook::overview;
    // The card's accessible name while it is a button.
    wxString title;
    bool action = false;
    bool enabled = false;
    // A context card with bgColor "gray", or a slide of a "sunk" Carousel.
    bool tinted = false;
    // Whether a snippet has a value on its right; a clickable one without shows a chevron.
    bool value = true;
    // A snippet's label title and subtitle, then its value and subtext, for its tooltips.
    std::array<wxString, 4> tooltip;
    // A context or visual card's background picture, covering the whole card.
    std::string image;
    wxString image_alt;
    bool operator==(const CardItemSpec&) const = default;
};

// One card of a card block, drawn as upstream's card of its kind: a rounded panel that is
// raised and outlined when the block's action makes the whole card one button. Context and
// visual cards can carry a picture behind their content, darkened so text reads over it.
class CardItemControl final : public ClickSurface, public TagSurface, public Elevated {
public:
    CardItemControl(wxWindow* parent, CardLook look, bool action, bool tinted);
    ~CardItemControl() override;
    bool update(const CardItemSpec& spec, ImageRegistry& images);
    wxBoxSizer* contents() const { return contents_; }
    // Places one of the card's parts the way upstream's card lays out that slot. The panel
    // computes the sizer flags it would use, and the card adjusts them.
    void arrange(wxWindow& part, std::string_view slot, int& proportion, int& flags, int& border);
    // Whether the card names a picture that could not be shown.
    bool unavailable() const { return !spec_.image.empty() && !picture_.IsOk(); }
    bool Layout() override;
    std::optional<Tone> tag_tone(const wxString& tone) const override;
    // Upstream's shadow under a clickable card, and its focus outline.
    void paint_outside(wxGraphicsContext& gc, const wxRect2DDouble& bounds) override;

protected:
    void paint(wxGraphicsContext& gc, const CalmPalette& palette) override;

private:
    bool pictured() const { return picture_.IsOk(); }
    wxColour fill(const CalmPalette& palette) const;
    wxColour behind() const;
    void apply_colours();
    void update_tooltips();
    void paint_picture(wxGraphicsContext& gc, const wxRect2DDouble& rect, double radius, const CalmPalette& palette);
    void paint_accessory(wxGraphicsContext& gc, const wxRect2DDouble& rect, const CalmPalette& palette);

    wxBoxSizer* contents_;
    wxSizerItem* accessory_;
    // The part upstream pushes to the card's foot: a context card's body, a visual card's panel.
    wxWindow* foot_ = nullptr;
    wxWindow* title_ = nullptr;
    CardItemSpec spec_;
    wxBitmap picture_;
    wxBitmap covered_;
    bool initialized_ = false;
    bool tooltips_pending_ = false;
    ShadowPainter shadow_;
};

} // namespace openui::wx::detail
