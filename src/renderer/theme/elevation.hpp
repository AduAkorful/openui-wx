#pragma once

#include <wx/bitmap.h>
#include <wx/geometry.h>
#include <wx/window.h>

class wxGraphicsContext;

namespace openui::wx::detail {

struct CalmPalette;

// Upstream's elevation tokens, each a pair of box-shadows falling below a surface.
enum class Shadow { none, s, m };

// How far past its bounds a window's shadow or focus ring can show: upstream's shadow-m
// reaches 8 pixels below a surface, and a focus outline 4 pixels around it.
int outside_reach(const wxWindow& window);

// Paints upstream's box-shadows under a rounded surface. The toolkit has no blur, so the
// shadow is blurred in software into a bitmap, kept while the surface's size stays the same.
class ShadowPainter {
public:
    void paint(wxGraphicsContext& gc, const wxRect2DDouble& surface, double radius, Shadow shadow,
               const CalmPalette& palette, const wxWindow& window);

private:
    wxBitmap bitmap_;
    wxSize size_;
    double radius_ = 0;
    Shadow shadow_ = Shadow::none;
    bool dark_ = false;
    int margin_ = 0;
};

// A window that shows something past its own bounds, such as a shadow or a focus outline,
// as upstream's CSS draws them over neighbouring content. The window paints that part over
// its own corners, and the containers behind it paint the rest, so it is never cut off at
// the window's edge.
class Elevated {
public:
    // Paints what shows past the window, which lies at `bounds` in the context's coordinates.
    virtual void paint_outside(wxGraphicsContext& gc, const wxRect2DDouble& bounds) = 0;

protected:
    ~Elevated() = default;
};

// Repaints the containers behind a window where its outside shows, as it was at `bounds` in
// its parent's coordinates.
void refresh_outside(wxWindow& window, const wxRect& bounds);
// Repaints them where the window's outside shows now, after its look changed.
void refresh_outside(wxWindow& window);
// Keeps the containers behind an elevated window repainted as it moves, resizes, shows and
// hides.
void follow_outside(wxWindow& window);

// Lets what lies inside a window, which is not itself elevated, show past its bounds, as for
// a panel holding a card block's track.
void open_outside(wxWindow& window);
// Has a plain container fill its background and paint, over it, what the elevated windows
// inside it show past their bounds. The container is opened as above.
void paint_outside_beneath(wxWindow& container);

// Paints, under a container's children, what the elevated windows inside it show past their
// bounds, looking inside open windows. A window that scrolls clips what lies inside it, as
// upstream's scrolling tracks do once they overflow.
void paint_elevated_within(wxWindow& container, wxGraphicsContext& gc);

} // namespace openui::wx::detail
