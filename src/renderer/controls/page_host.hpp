#pragma once

#include <openui/wx/renderer_panel.hpp>

#include <wx/window.h>

namespace openui::wx::detail {

// The renderer panel a widget lives in: the page that popovers and tooltips float over, as
// upstream portals them to the document. The widget's parent when it is in no panel.
inline wxWindow* page_host(wxWindow& widget) {
    for (auto* window = widget.GetParent(); window && !window->IsTopLevel(); window = window->GetParent()) {
        // RendererPanel declares no wxWidgets class info, so wxDynamicCast would match any panel.
        if (dynamic_cast<RendererPanel*>(window)) return window;
    }
    return widget.GetParent();
}

} // namespace openui::wx::detail
