#include "ui_text.hpp"

#include <algorithm>

namespace openui::workbench {

wxString display(std::string_view text) {
    return text.empty() ? wxString{} : wxString::FromUTF8(text.data(), text.size());
}

wxTextCtrl* readonly_text(wxWindow* parent, const wxString& name, long style) {
    auto* control = new wxTextCtrl(parent, wxID_ANY, {}, wxDefaultPosition, wxDefaultSize,
                                   wxTE_MULTILINE | wxTE_READONLY | style);
    control->SetName(name);
    return control;
}

void show_text(wxTextCtrl& control, const wxString& text) {
    if (control.GetValue() == text) return;
    long from;
    long to;
    control.GetSelection(&from, &to);
    control.ChangeValue(text);
    control.SetSelection(std::min(from, control.GetLastPosition()), std::min(to, control.GetLastPosition()));
}

} // namespace openui::workbench
