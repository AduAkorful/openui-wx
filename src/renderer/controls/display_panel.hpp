#pragma once

#include <wx/panel.h>
#include <wx/settings.h>

#include <utility>

namespace openui::wx::detail {

// A panel that shows content. wxWidgets makes a panel with no focusable children a keyboard
// stop of its own, which leaves invisible Tab stops on text, pictures and layout; a Display
// panel never takes focus itself, and the controls inside it stay reachable.
template <class Base> class Display : public Base {
public:
    template <class... Args>
    explicit Display(Args&&... args) : Base(std::forward<Args>(args)...) {
        this->m_container.DisableSelfFocus();
    }
};

using DisplayPanel = Display<wxPanel>;

// The colour that shows behind a see-through control: the nearest ancestor's that was set,
// since an unset one reports the toolkit's default rather than what is drawn.
inline wxColour shown_background(const wxWindow& window) {
    for (const wxWindow* ancestor = window.GetParent(); ancestor; ancestor = ancestor->GetParent()) {
        if (ancestor->UseBackgroundColour()) return ancestor->GetBackgroundColour();
    }
    return wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW);
}

} // namespace openui::wx::detail
