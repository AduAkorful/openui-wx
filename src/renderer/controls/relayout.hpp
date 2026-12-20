#pragma once

#include <wx/event.h>
#include <wx/window.h>

namespace openui::wx::detail {

// Sent up from a control whose minimum size changed outside an update, such as text that
// wrapped to a new width. The renderer lays its document out again once the queue is empty.
wxDECLARE_EVENT(EVT_OPENUI_RELAYOUT, wxCommandEvent);

inline void request_relayout(wxWindow& window) {
    auto* event = new wxCommandEvent(EVT_OPENUI_RELAYOUT);
    event->SetEventObject(&window);
    window.GetEventHandler()->QueueEvent(event);
}

} // namespace openui::wx::detail
