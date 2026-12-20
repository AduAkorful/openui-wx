#pragma once

#include "controls/display_panel.hpp"

#include "controls/surface.hpp"
#include "theme/calm_theme.hpp"

#include <wx/panel.h>
#include <wx/string.h>

#include <array>
#include <optional>
#include <string>
#include <string_view>

class wxBoxSizer;
class wxButton;
class wxGridSizer;
class wxScrolledWindow;
class wxSizerItem;

namespace openui::wx::detail {

class ImageRegistry;

class CardBlockControl final : public DisplayPanel {
public:
    explicit CardBlockControl(wxWindow* parent);
    bool update(bool carousel, bool responsive, int gap, bool paged);
    void reflow(bool notify_parent = false);
    void page(int direction);
    wxScrolledWindow* viewport() const { return viewport_; }
    wxGridSizer* items() const { return items_; }
    wxButton* previous_button() const { return previous_; }
    wxButton* next_button() const { return next_; }

private:
    void update_paging();

    wxButton* previous_;
    wxScrolledWindow* viewport_;
    wxButton* next_;
    wxGridSizer* items_;
    bool paged_ = false;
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
class CardItemControl final : public ClickSurface, public TagSurface {
public:
    CardItemControl(wxWindow* parent, CardLook look, bool action, bool tinted, bool slide);
    bool update(const CardItemSpec& spec, ImageRegistry& images);
    wxBoxSizer* contents() const { return contents_; }
    // Places one of the card's parts the way upstream's card lays out that slot. The panel
    // computes the sizer flags it would use, and the card adjusts them.
    void arrange(wxWindow& part, std::string_view slot, int& proportion, int& flags, int& border);
    // Whether the card names a picture that could not be shown.
    bool unavailable() const { return !spec_.image.empty() && !picture_.IsOk(); }
    bool Layout() override;
    std::optional<Tone> tag_tone(const wxString& tone) const override;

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
};

} // namespace openui::wx::detail
