#include "controls/month_calendar.hpp"

#include "platform/gtk_accessibility.hpp"
#include "theme/calm_theme.hpp"

#include <wx/choice.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/sizer.h>

#include <algorithm>
#include <array>
#include <memory>

namespace openui::wx::detail {
namespace {

// Upstream's day cell is space-2xl plus space-2xs square, with radius-m corners, and the
// keyboard ring is 2px drawn 2px outside the cell.
constexpr int day_size = 40;
constexpr int day_radius = 8;
constexpr int ring_width = 2;
constexpr int ring_offset = 2;
constexpr int caption_gap = 8;
constexpr int first_year = 1900;
constexpr int last_year = 2100;
constexpr int week = 7;

constexpr std::array<const char*, 12> month_names{"January",   "February", "March",    "April",
                                                  "May",       "June",     "July",     "August",
                                                  "September", "October",  "November", "December"};
constexpr std::array<const char*, week> weekday_short{"Su", "Mo", "Tu", "We", "Th", "Fr", "Sa"};
constexpr std::array<const char*, week> weekday_long{"Sunday",   "Monday", "Tuesday", "Wednesday",
                                                     "Thursday", "Friday", "Saturday"};

wxDateTime clamp_day(const wxDateTime& day) {
    const wxDateTime first(1, wxDateTime::Jan, first_year);
    const wxDateTime last(31, wxDateTime::Dec, last_year);
    if (day.IsEarlierThan(first)) return first;
    if (day.IsLaterThan(last)) return last;
    return day;
}

// The same day of the month `months` away, or that month's last day when it is shorter.
wxDateTime add_months(const wxDateTime& day, int months) {
    const int index = day.GetYear() * 12 + static_cast<int>(day.GetMonth()) + months;
    const int year = index / 12;
    const auto month = static_cast<wxDateTime::Month>(index % 12);
    return {
        static_cast<wxDateTime::wxDateTime_t>(std::min<int>(day.GetDay(), wxDateTime::GetNumberOfDays(month, year))),
        month, year};
}

bool same_day(const wxDateTime& left, const wxDateTime& right) {
    return left.IsValid() && right.IsValid() && left.IsSameDate(right);
}

} // namespace

// The shown month's weekday names and days, drawn as upstream's grid and focusable as one stop.
class DayGrid final : public wxWindow {
public:
    explicit DayGrid(MonthCalendar& owner) : owner_(owner) {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        Create(&owner, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxWANTS_CHARS | wxBORDER_NONE,
               "openui-calendar-days");
        Bind(wxEVT_PAINT, [this](wxPaintEvent&) { paint(); });
        Bind(wxEVT_MOTION, [this](wxMouseEvent& event) {
            keyboard_ = false;
            hover(day_at(event.GetPosition()));
        });
        Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) { hover({}); });
        Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& event) {
            keyboard_ = false;
            SetFocus();
            if (const auto day = day_at(event.GetPosition()); day.IsValid()) owner_.picked(day);
        });
        Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& event) { key(event); });
        Bind(wxEVT_SET_FOCUS, [this](wxFocusEvent& event) {
            event.Skip();
            Refresh();
        });
        Bind(wxEVT_KILL_FOCUS, [this](wxFocusEvent& event) {
            event.Skip();
            Refresh();
        });
    }

    // The first of the shown month.
    wxDateTime month() const { return wxDateTime(1, owner_.focused_.GetMonth(), owner_.focused_.GetYear()); }

    int lead() const { return static_cast<int>(month().GetWeekDay()); }
    int days() const { return wxDateTime::GetNumberOfDays(owner_.focused_.GetMonth(), owner_.focused_.GetYear()); }
    int rows() const { return (lead() + days() + week - 1) / week; }

    wxSize DoGetBestClientSize() const override {
        const int cell = FromDIP(day_size);
        return {cell * week, cell * (rows() + 1)};
    }

    // The rectangle of a day of the shown month.
    wxRect cell_of(int day) const {
        const int cell = FromDIP(day_size);
        const int index = lead() + day - 1;
        return {(index % week) * cell, (index / week + 1) * cell, cell, cell};
    }

    wxDateTime day_at(const wxPoint& point) const {
        const int cell = FromDIP(day_size);
        if (point.x < 0 || point.y < cell || point.x >= cell * week) return {};
        const int index = (point.y / cell - 1) * week + point.x / cell;
        const int day = index - lead() + 1;
        if (day < 1 || day > days()) return {};
        return {static_cast<wxDateTime::wxDateTime_t>(day), owner_.focused_.GetMonth(), owner_.focused_.GetYear()};
    }

    void announce() {
        const auto& day = owner_.focused_;
        auto name =
            wxString::Format("%s, %s %d, %d", weekday_long[static_cast<std::size_t>(day.GetWeekDay())],
                             month_names[static_cast<std::size_t>(day.GetMonth())], day.GetDay(), day.GetYear());
        if (same_day(day, wxDateTime::Today())) name += ", today";
        if (same_day(day, owner_.selected_)) name += ", selected";
        SetLabel(name);
#if defined(__linux__) && defined(__WXGTK3__)
        set_gtk_accessible_name(GetHandle(), name);
        const auto& atk = GtkAccessibility::get();
        atk.set_role(GetHandle(), atk.role("calendar"));
        set_gtk_accessible_description(GetHandle(), "Choose a date");
#endif
    }

private:
    void hover(const wxDateTime& day) {
        if (same_day(day, hovered_) || (!day.IsValid() && !hovered_.IsValid())) return;
        hovered_ = day;
        SetCursor(day.IsValid() ? wxCursor(wxCURSOR_HAND) : wxNullCursor);
        Refresh();
    }

    void key(wxKeyEvent& event) {
        auto day = owner_.focused_;
        switch (event.GetKeyCode()) {
        case WXK_LEFT:
        case WXK_NUMPAD_LEFT: day -= wxDateSpan::Day(); break;
        case WXK_RIGHT:
        case WXK_NUMPAD_RIGHT: day += wxDateSpan::Day(); break;
        case WXK_UP:
        case WXK_NUMPAD_UP: day -= wxDateSpan::Week(); break;
        case WXK_DOWN:
        case WXK_NUMPAD_DOWN: day += wxDateSpan::Week(); break;
        case WXK_PAGEUP:
        case WXK_NUMPAD_PAGEUP: day = add_months(day, event.ShiftDown() ? -12 : -1); break;
        case WXK_PAGEDOWN:
        case WXK_NUMPAD_PAGEDOWN: day = add_months(day, event.ShiftDown() ? 12 : 1); break;
        case WXK_HOME:
        case WXK_NUMPAD_HOME: day -= wxDateSpan::Days(static_cast<int>(day.GetWeekDay())); break;
        case WXK_END:
        case WXK_NUMPAD_END: day += wxDateSpan::Days(week - 1 - static_cast<int>(day.GetWeekDay())); break;
        case WXK_RETURN:
        case WXK_NUMPAD_ENTER:
        case WXK_SPACE: owner_.pick_focused(); return;
        default: event.Skip(); return;
        }
        keyboard_ = true;
        owner_.focus_day(day);
    }

    void paint() {
        wxAutoBufferedPaintDC dc(this);
        const auto& palette = calm_palette();
        dc.SetBackground(wxBrush(palette.surface));
        dc.Clear();
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        const int cell = FromDIP(day_size);
        const double radius = FromDIP(day_radius);

        auto small = GetFont();
        small.SetFractionalPointSize(small.GetFractionalPointSize() * 0.9);
        gc->SetFont(small, palette.sub);
        for (int column = 0; column < week; ++column) {
            double width = 0;
            double height = 0;
            gc->GetTextExtent(weekday_short[static_cast<std::size_t>(column)], &width, &height);
            gc->DrawText(weekday_short[static_cast<std::size_t>(column)], column * cell + (cell - width) / 2,
                         (cell - height) / 2);
        }

        const auto today = wxDateTime::Today();
        const auto hover_fill = mix(palette.surface, palette.ink, palette.dark ? 0.1 : 0.06);
        const auto month = this->month();
        for (int day = 1; day <= days(); ++day) {
            const wxDateTime date(static_cast<wxDateTime::wxDateTime_t>(day), month.GetMonth(), month.GetYear());
            const auto rect = cell_of(day);
            const bool selected = same_day(date, owner_.selected_);
            wxColour fill;
            if (selected) {
                fill = palette.accent;
            } else if (same_day(date, hovered_)) {
                fill = hover_fill;
            } else if (same_day(date, today)) {
                fill = palette.sunk;
            }
            if (fill.IsOk()) {
                gc->SetBrush(wxBrush(fill));
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->DrawRoundedRectangle(rect.x, rect.y, rect.width, rect.height, radius);
            }
            if (keyboard_ && HasFocus() && same_day(date, owner_.focused_)) {
                const double inset = FromDIP(ring_offset) + FromDIP(ring_width) / 2.0;
                gc->SetBrush(*wxTRANSPARENT_BRUSH);
                gc->SetPen(wxPen(palette.accent_ink, FromDIP(ring_width)));
                // Kept inside the grid, so the edge rows and columns show the whole ring.
                const double left = std::max(rect.x - inset, FromDIP(ring_width) / 2.0);
                const double top = std::max(rect.y - inset, FromDIP(ring_width) / 2.0);
                const double right =
                    std::min(rect.GetRight() + 1 + inset, GetClientSize().x - FromDIP(ring_width) / 2.0);
                const double bottom =
                    std::min(rect.GetBottom() + 1 + inset, GetClientSize().y - FromDIP(ring_width) / 2.0);
                gc->DrawRoundedRectangle(left, top, right - left, bottom - top, radius + inset);
            }
            gc->SetFont(GetFont(), selected ? palette.on_accent : palette.ink);
            const auto label = wxString::Format("%d", day);
            double width = 0;
            double height = 0;
            gc->GetTextExtent(label, &width, &height);
            gc->DrawText(label, rect.x + (rect.width - width) / 2, rect.y + (rect.height - height) / 2);
        }
    }

    MonthCalendar& owner_;
    wxDateTime hovered_;
    bool keyboard_ = true;
};

MonthCalendar::MonthCalendar(wxWindow* parent, const wxDateTime& selected)
    : wxPanel(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxBORDER_NONE, "Choose a date"),
      selected_(selected.IsValid() ? clamp_day(selected) : wxDateTime{}),
      focused_(selected_.IsValid() ? selected_ : clamp_day(wxDateTime::Today())) {
    const auto& palette = calm_palette();
    SetBackgroundColour(palette.surface);
    wxArrayString months;
    for (const auto* name : month_names) months.Add(name);
    wxArrayString years;
    for (int year = first_year; year <= last_year; ++year) years.Add(wxString::Format("%d", year));
    month_ = new wxChoice(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, months);
    year_ = new wxChoice(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, years);
    month_->SetName("Month");
    year_->SetName("Year");
#if defined(__linux__) && defined(__WXGTK3__)
    set_gtk_accessible_name(month_->GetHandle(), "Month");
    set_gtk_accessible_name(year_->GetHandle(), "Year");
#endif
    grid_ = new DayGrid(*this);

    auto* caption = new wxBoxSizer(wxHORIZONTAL);
    caption->Add(month_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(caption_gap));
    caption->Add(year_, 0, wxALIGN_CENTER_VERTICAL);
    auto* layout = new wxBoxSizer(wxVERTICAL);
    layout->Add(caption, 0, wxBOTTOM, FromDIP(caption_gap));
    layout->Add(grid_, 0);
    SetSizer(layout);

    const auto choose = [this] {
        const int month = month_->GetSelection();
        const int year = first_year + year_->GetSelection();
        if (month < 0 || year < first_year) return;
        const auto shown = static_cast<wxDateTime::Month>(month);
        focus_day({static_cast<wxDateTime::wxDateTime_t>(
                       std::min<int>(focused_.GetDay(), wxDateTime::GetNumberOfDays(shown, year))),
                   shown, year});
    };
    month_->Bind(wxEVT_CHOICE, [choose](wxCommandEvent&) { choose(); });
    year_->Bind(wxEVT_CHOICE, [choose](wxCommandEvent&) { choose(); });
    sync_choices();
    grid_->announce();
}

wxWindow* MonthCalendar::grid() const { return grid_; }

void MonthCalendar::focus_day(const wxDateTime& day) {
    const auto next = clamp_day(day);
    const int rows = grid_->rows();
    focused_ = next;
    sync_choices();
    grid_->announce();
    grid_->Refresh();
    if (grid_->rows() != rows) {
        grid_->InvalidateBestSize();
        Layout();
        if (on_resize_) on_resize_();
    }
}

void MonthCalendar::pick_focused() { picked(focused_); }

void MonthCalendar::picked(const wxDateTime& day) {
    selected_ = day;
    focused_ = day;
    grid_->announce();
    grid_->Refresh();
    if (on_pick_) on_pick_(day);
}

void MonthCalendar::sync_choices() {
    month_->SetSelection(static_cast<int>(focused_.GetMonth()));
    year_->SetSelection(focused_.GetYear() - first_year);
}

} // namespace openui::wx::detail
