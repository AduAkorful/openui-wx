#pragma once

#include "controls/display_panel.hpp"

#include <wx/panel.h>

#include <functional>
#include <string>
#include <utility>

class wxDatePickerCtrl;

namespace openui::wx::detail {

// DatePicker's range mode: start and end dates as two native pickers. The runtime
// value is "FROM/TO" with ISO dates, where either side may be empty.
class DateRangeControl final : public DisplayPanel {
public:
    explicit DateRangeControl(wxWindow* parent);

    bool update(const wxString& value);
    void set_on_change(std::function<void(const std::string&)> on_change) { on_change_ = std::move(on_change); }
    wxDatePickerCtrl* from() const { return from_; }
    wxDatePickerCtrl* to() const { return to_; }

private:
    void changed();

    wxDatePickerCtrl* from_ = nullptr;
    wxDatePickerCtrl* to_ = nullptr;
    std::function<void(const std::string&)> on_change_;
};

} // namespace openui::wx::detail
