#pragma once

// The Calm look: a palette derived from the desktop theme, drawing helpers for raised
// surfaces, the arrival glow that marks where streamed content lands, and native button
// styling. Every colour follows the current GTK theme and its accent.

#include <wx/colour.h>
#include <wx/graphics.h>
#include <wx/string.h>
#include <wx/timer.h>
#include <wx/window.h>

#include <chrono>
#include <optional>

class wxButton;
class wxTextCtrl;

namespace openui::wx::detail {

struct Tone {
    wxColour fill;
    wxColour ink;
};

struct CalmPalette {
    bool dark = false;
    wxColour page;    // behind cards
    wxColour surface; // cards, matching native field backgrounds
    wxColour sunk;    // recessed panels
    wxColour line;    // hairlines and step connectors
    wxColour ink;
    wxColour sub;     // secondary text
    wxColour accent;  // the desktop accent
    wxColour accent_ink; // the accent, adjusted to read as text or a thin stroke on the surface
    wxColour on_accent;

    // Status tones for callouts and tags: neutral, info, success, warning or danger.
    Tone tone(const wxString& name) const { return tone(name, surface); }
    // The same tone tinted over a background other than the surface, such as the page.
    Tone tone(const wxString& name, const wxColour& behind) const;
};

CalmPalette calm_palette();
wxColour mix(const wxColour& from, const wxColour& to, double amount);
wxColour with_alpha(const wxColour& colour, double alpha);

// The margin a raised surface keeps around itself for its shadow and arrival glow.
int raised_margin(const wxWindow& window);

// Fills a rounded surface with a soft, layered shadow. The rect is the surface itself; the
// shadow spreads into the margin around it.
void paint_raised(wxGraphicsContext& gc, const wxRect2DDouble& rect, double radius, const wxColour& fill,
                  const CalmPalette& palette, double scale);
void paint_rounded(wxGraphicsContext& gc, const wxRect2DDouble& rect, double radius, const wxColour& fill);
// A ring in the accent around a surface, faded by level from 1 to 0.
void paint_glow(wxGraphicsContext& gc, const wxRect2DDouble& rect, double radius, const CalmPalette& palette,
                double level, double scale);

enum class CalmIcon { info, success, warning, danger };
void paint_icon(wxGraphicsContext& gc, CalmIcon icon, const wxRect2DDouble& box, const wxColour& colour,
                double scale);

// Whether the desktop allows animation (GTK's gtk-enable-animations).
bool motion_enabled();

// Drives the arrival glow of one drawn control. The glow fades over 1.3 seconds and stays
// off when the desktop disables animation.
class Arrival {
public:
    explicit Arrival(wxWindow& owner);
    ~Arrival();
    Arrival(const Arrival&) = delete;
    Arrival& operator=(const Arrival&) = delete;

    void start();
    double level() const;

private:
    wxWindow& owner_;
    wxTimer timer_;
    std::chrono::steady_clock::time_point started_;
    bool running_ = false;
};

// Implemented by drawn controls that mark their own arrival during a stream.
class Arrives {
public:
    virtual void arrive() = 0;

protected:
    ~Arrives() = default;
};

// A surface that paints behind the tags on it and restyles their pills, as upstream's image
// cards do with translucent dark tags. Tags use the nearest one among their ancestors.
class TagSurface {
public:
    // The pill fill and text for a tag of this tone, or nothing to keep the tag's own look.
    // When it gives one, the tag paints no background of its own around the pill.
    virtual std::optional<Tone> tag_tone(const wxString& tone) const = 0;

protected:
    ~TagSurface() = default;
};

// The restyled look for a tag inside window, from the nearest TagSurface around it.
std::optional<Tone> surface_tag_tone(const wxWindow& window, const wxString& tone);

// Applies the Calm button style: Button variant bits 0-1 (primary, secondary, tertiary),
// destructive bit 2 and size bits 3-4 (medium, small, extra-small, large). An icon-only
// button is padded evenly around its icon, and round when bit 5 asks for upstream's circle.
void style_button(wxButton& button, int style, bool icon_only = false);
void style_input(wxTextCtrl& input);
// Styles a toggle button as upstream's ChipItem pill or OptionCard card, tinted in the accent
// while it is pressed.
void style_tile(wxWindow& tile, bool card);

} // namespace openui::wx::detail
