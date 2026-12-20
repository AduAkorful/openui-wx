#pragma once

#include <wx/panel.h>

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

} // namespace openui::wx::detail
