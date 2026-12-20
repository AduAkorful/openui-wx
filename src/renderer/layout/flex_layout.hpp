#pragma once

#include "controls/display_panel.hpp"

#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/wrapsizer.h>

#include "../theme/calm_theme.hpp"
#include "../theme/elevation.hpp"

namespace openui::wx::detail {

// Layout parameters packed by the runtime for Stack and Card (see flex_layout in catalog.rs).
struct FlexSpec {
    bool flex = false;
    int align = 0;   // stretch, start, center, end, baseline
    int justify = 0; // start, center, end, between, around, evenly
    int variant = 0; // none (Stack), card, sunk, clear
    bool wrap = false;

    static FlexSpec from(int extent) {
        return {(extent & 1) != 0, (extent >> 1) & 7, (extent >> 4) & 7, (extent >> 7) & 3, ((extent >> 9) & 1) != 0};
    }
};

// Sizer flags for a child of a flex container: cross-axis alignment only, as wx box sizers
// reject alignment along their main axis.
int flex_child_flags(const FlexSpec& spec, bool horizontal);

// A box sizer that packs children at the start, then distributes leftover main-axis space
// according to CSS justify-content when no child has a stretch proportion.
class FlexBoxSizer final : public wxBoxSizer {
public:
    explicit FlexBoxSizer(int orientation) : wxBoxSizer(orientation) {}
    bool set_justify(int justify);
    int justify() const { return justify_; }

protected:
    void RepositionChildren(const wxSize& minimum) override;

private:
    int justify_ = 0;
};

// A wrap sizer that justifies each wrapped line as `FlexBoxSizer` justifies its one line.
class FlexWrapSizer final : public wxWrapSizer {
public:
    explicit FlexWrapSizer(int orientation) : wxWrapSizer(orientation, wxREMOVE_LEADING_SPACES) {}
    bool set_justify(int justify);
    int justify() const { return justify_; }

protected:
    void RepositionChildren(const wxSize& minimum) override;

private:
    int justify_ = 0;
};

// The container window for Stack and Card. As upstream, a card is a plain container, a sunk
// card a recessed, outlined panel casting upstream's shadow-m, and stacks and clear cards
// take their parent's background. Each paints the shadows and focus outlines of the
// elevated windows inside it.
class FlexPanel final : public DisplayPanel, public Arrives, public Elevated {
public:
    explicit FlexPanel(wxWindow* parent);
    ~FlexPanel() override;
    bool set_variant(int variant);
    int variant() const { return variant_; }
    void arrive() override;
    void paint_outside(wxGraphicsContext& gc, const wxRect2DDouble& bounds) override;

private:
    void apply_background();
    void paint();

    int variant_ = 0;
    Arrival arrival_;
    ShadowPainter shadow_;
};

} // namespace openui::wx::detail
