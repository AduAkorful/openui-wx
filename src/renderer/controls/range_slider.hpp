#pragma once

#include "controls/slider_marks.hpp"

#include <wx/control.h>
#include <wx/slider.h>

#include <functional>

namespace openui::wx::detail {

// The native single-thumb slider. A discrete one marks its steps with the toolkit's own scale
// marks, as upstream's discrete variant dots its track, and thins them to round strides when
// the slider is too narrow to show every step apart.
class MarkedSlider final : public wxSlider {
public:
    MarkedSlider(wxWindow* parent, int value, int steps);

    // `steps` is the last value. Returns true if anything changed.
    bool update(int steps, int value, bool marked);

private:
    void place_marks();

    bool marked_ = false;
    int stride_ = 0;
};

// A Slider with two thumbs, for upstream's range mode. wxWidgets has no native two-thumb
// slider, so this draws one in the Calm style: a track, the selected span in the accent, and
// a round thumb at each end. Drag either thumb, or click the track to move the nearer one.
// From the keyboard, Left, Right, Page Up, Page Down, Home and End move the active thumb, and
// Tab moves from the lower thumb to the upper one before leaving the control.
class RangeSlider final : public wxControl {
public:
    explicit RangeSlider(wxWindow* parent);

    // `steps` is the last tick; `low` and `high` are thumb ticks. Returns true if anything changed.
    bool update(int steps, int low, int high, const wxString& name, const wxString& value);
    // Dots the steps inside a wider track, as upstream's discrete variant. Returns true if it changed.
    bool set_marked(bool marked);
    // The label screen readers name the slider by, such as its FormControl's; the field's own
    // name when empty. The current range follows it in the accessible name.
    void set_accessible_label(const wxString& label);
    int low() const { return low_; }
    int high() const { return high_; }
    // Called with the new ticks, lower first, whenever the user moves a thumb.
    void set_on_change(std::function<void(int, int)> on_change) { on_change_ = std::move(on_change); }

protected:
    wxSize DoGetBestClientSize() const override;
    bool AcceptsFocus() const override { return IsEnabled(); }

private:
    void announce();
    void paint();
    void press(wxMouseEvent& event);
    void drag(wxMouseEvent& event);
    void key(wxKeyEvent& event);
    void move(bool upper, int tick);
    int tick_at(int x) const;
    double x_of(int tick) const;

    int steps_ = 1;
    int low_ = 0;
    int high_ = 1;
    bool marked_ = false;
    bool upper_active_ = false;
    bool dragging_ = false;
    wxString name_;
    wxString value_;
    wxString label_;
    std::function<void(int, int)> on_change_;
};

} // namespace openui::wx::detail
