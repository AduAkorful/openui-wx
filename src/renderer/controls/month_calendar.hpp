#pragma once

#include <wx/datetime.h>
#include <wx/panel.h>

#include <functional>

class wxChoice;

namespace openui::wx::detail {

class DayGrid;

// Upstream's single-date calendar: month and year dropdowns above a grid of the shown month's
// days, Sunday first, with no days of the months around it. The picked day is filled with the
// accent and today is recessed. Days are reached by the keyboard as in react-day-picker: the
// arrows move a day or a week, Page Up and Page Down a month (a year with Shift), Home and End
// the start and end of the week, and Enter or Space picks.
class MonthCalendar final : public wxPanel {
public:
    // `selected` may be invalid, in which case today's month is shown and nothing is picked.
    MonthCalendar(wxWindow* parent, const wxDateTime& selected);

    // Called with the day a person picks.
    void set_on_pick(std::function<void(const wxDateTime&)> on_pick) { on_pick_ = std::move(on_pick); }
    // Called after the grid gains or loses a week row, so a popover can fit it again.
    void set_on_resize(std::function<void()> on_resize) { on_resize_ = std::move(on_resize); }

    wxWindow* grid() const;
    wxChoice* month_choice() const { return month_; }
    wxChoice* year_choice() const { return year_; }
    // The day the keyboard is on, always in the shown month.
    wxDateTime focused_day() const { return focused_; }
    // Shows the month of `day` and moves the keyboard to `day`, within 1900 to 2100.
    void focus_day(const wxDateTime& day);
    // Picks the focused day, as Enter does.
    void pick_focused();

private:
    friend class DayGrid;

    void sync_choices();
    void picked(const wxDateTime& day);

    DayGrid* grid_ = nullptr;
    wxChoice* month_ = nullptr;
    wxChoice* year_ = nullptr;
    wxDateTime selected_;
    wxDateTime focused_;
    std::function<void(const wxDateTime&)> on_pick_;
    std::function<void()> on_resize_;
};

} // namespace openui::wx::detail
