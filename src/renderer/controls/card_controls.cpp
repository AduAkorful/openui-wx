#include "controls/card_controls.hpp"
#include "platform/gtk_accessibility.hpp"

#include <wx/button.h>
#include <wx/colour.h>
#include <wx/scrolwin.h>
#include <wx/settings.h>
#include <wx/sizer.h>

#include <algorithm>
#include <utility>
#include <vector>

namespace openui::wx::detail {

CardBlockControl::CardBlockControl(wxWindow* parent)
    : wxPanel(parent),
      previous_(new wxButton(this, wxID_ANY, wxString::FromUTF8("\u2039"), wxDefaultPosition, wxDefaultSize,
                             wxBU_EXACTFIT)),
      viewport_(new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxHSCROLL | wxTAB_TRAVERSAL)),
      next_(new wxButton(this, wxID_ANY, wxString::FromUTF8("\u203a"), wxDefaultPosition, wxDefaultSize,
                         wxBU_EXACTFIT)),
      items_(new wxGridSizer(2, FromDIP(8), FromDIP(8))) {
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

CardItemControl::CardItemControl(wxWindow* parent, bool snippet, bool slide)
    : wxPanel(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_SIMPLE),
      contents_(new wxBoxSizer(snippet ? wxHORIZONTAL : wxVERTICAL)),
      action_(new wxButton(this, wxID_ANY, "Select")) {
    auto* layout = new wxBoxSizer(wxVERTICAL);
    layout->Add(contents_, 1, wxEXPAND | wxALL, FromDIP(6));
    layout->Add(action_, 0, wxALIGN_RIGHT | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(6));
    SetSizer(layout);
    // Upstream carousel slides are 280 pixels wide.
    SetMinSize({FromDIP(slide ? 280 : 220), wxDefaultCoord});
    action_->Hide();
}

bool CardItemControl::update(const wxString& title, bool action, bool enabled, bool tinted) {
    if (initialized_ && title_ == title && has_action_ == action && enabled_ == enabled && tinted_ == tinted) return false;
    if (!initialized_ || tinted_ != tinted) {
        if (tinted) {
            // Mix toward the text colour so the tint stays visible in light and dark themes.
            const auto base = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW);
            const auto text = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT);
            const auto mix = [](unsigned char from, unsigned char to) {
                return static_cast<unsigned char>((from * 92 + to * 8) / 100);
            };
            SetBackgroundColour(wxColour(mix(base.Red(), text.Red()), mix(base.Green(), text.Green()),
                                         mix(base.Blue(), text.Blue())));
        } else {
            SetBackgroundColour(wxNullColour);
        }
        Refresh();
    }
    const auto accessible = title.empty() ? wxString("Select card") : "Select " + title;
    action_->SetToolTip(accessible);
#if defined(__linux__) && defined(__WXGTK3__)
    if (action) set_gtk_accessible_name(action_->GetHandle(), accessible);
#endif
    action_->Show(action);
    action_->Enable(action && enabled);
    title_ = title;
    has_action_ = action;
    enabled_ = enabled;
    tinted_ = tinted;
    initialized_ = true;
    InvalidateBestSize();
    Layout();
    return true;
}

} // namespace openui::wx::detail
