#pragma once

#include <wx/string.h>
#include <wx/textctrl.h>

#include <string_view>

namespace openui::workbench {

// UTF-8 to wxString, keeping an empty view empty.
wxString display(std::string_view text);

// A multi-line, read-only text control named for accessibility and tests.
wxTextCtrl* readonly_text(wxWindow* parent, const wxString& name, long style = 0);

// Replaces the text only when it changed, keeping the user's selection.
void show_text(wxTextCtrl& control, const wxString& text);

} // namespace openui::workbench
