#include "card_controls.hpp"
#include "gtk_accessibility.hpp"

#include <wx/button.h>
#include <wx/colour.h>
#include <wx/scrolwin.h>
#include <wx/settings.h>
#include <wx/sizer.h>

#include <algorithm>

namespace openui::wx::detail {

CardBlockControl::CardBlockControl(wxWindow* parent)
    : wxPanel(parent), viewport_(new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                                       wxHSCROLL | wxTAB_TRAVERSAL)),
      items_(new wxGridSizer(2, FromDIP(8), FromDIP(8))) {
    auto* layout = new wxBoxSizer(wxVERTICAL);
    layout->Add(viewport_, 1, wxEXPAND);
    SetSizer(layout);
    viewport_->SetSizer(items_);
    viewport_->SetScrollRate(FromDIP(16), 0);
    viewport_->SetMinSize({FromDIP(220), FromDIP(32)});
    Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
        reflow(true);
        event.Skip();
    });
}

bool CardBlockControl::update(bool carousel, bool responsive, int gap) {
    if (carousel_ == carousel && responsive_ == responsive && gap_ == gap) return false;
    if (carousel_ != carousel) viewport_->Scroll(0, 0);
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
    const auto scrollbar = width <= 0 || content.x > width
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
    reflowing_ = false;
}

CardItemControl::CardItemControl(wxWindow* parent, bool snippet)
    : wxPanel(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_SIMPLE),
      contents_(new wxBoxSizer(snippet ? wxHORIZONTAL : wxVERTICAL)),
      action_(new wxButton(this, wxID_ANY, "Select")) {
    auto* layout = new wxBoxSizer(wxVERTICAL);
    layout->Add(contents_, 1, wxEXPAND | wxALL, FromDIP(6));
    layout->Add(action_, 0, wxALIGN_RIGHT | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(6));
    SetSizer(layout);
    SetMinSize({FromDIP(220), wxDefaultCoord});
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
