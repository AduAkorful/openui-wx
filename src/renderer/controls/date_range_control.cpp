#include "controls/date_range_control.hpp"

#include "controls/plain_text.hpp"

#include <wx/datectrl.h>
#include <wx/dateevt.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

namespace openui::wx::detail {
namespace {

wxDatePickerCtrl* picker(wxWindow* parent, const wxString& name) {
    auto* date = new wxDatePickerCtrl(parent, wxID_ANY, wxDefaultDateTime, wxDefaultPosition, wxDefaultSize,
                                      wxDP_DROPDOWN | wxDP_ALLOWNONE, wxDefaultValidator, name);
    date->SetToolTip(name);
    return date;
}

wxDateTime parse(const wxString& text) {
    wxDateTime date;
    if (text.empty() || !date.ParseISODate(text)) return wxInvalidDateTime;
    return date;
}

wxString format(const wxDatePickerCtrl& picker) {
    const auto value = picker.GetValue();
    return value.IsValid() ? value.FormatISODate() : wxString{};
}

bool set(wxDatePickerCtrl& picker, const wxDateTime& desired) {
    const auto current = picker.GetValue();
    if (current.IsValid() == desired.IsValid() && (!desired.IsValid() || current == desired)) return false;
    picker.SetValue(desired);
    return true;
}

} // namespace

DateRangeControl::DateRangeControl(wxWindow* parent) : DisplayPanel(parent, wxID_ANY) {
    from_ = picker(this, "Start date");
    to_ = picker(this, "End date");
    auto* sizer = new wxBoxSizer(wxHORIZONTAL);
    sizer->Add(from_, 0, wxALIGN_CENTER_VERTICAL);
    sizer->Add(new PlainText(this, wxID_ANY, wxString::FromUTF8("\xE2\x80\x93")), 0,
               wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(6));
    sizer->Add(to_, 0, wxALIGN_CENTER_VERTICAL);
    SetSizer(sizer);
    from_->Bind(wxEVT_DATE_CHANGED, [this](wxDateEvent&) { changed(); });
    to_->Bind(wxEVT_DATE_CHANGED, [this](wxDateEvent&) { changed(); });
}

bool DateRangeControl::update(const wxString& value) {
    const auto separator = value.find('/');
    const auto start = separator == wxString::npos ? value : value.substr(0, separator);
    const auto end = separator == wxString::npos ? wxString{} : value.substr(separator + 1);
    const bool from_changed = set(*from_, parse(start));
    const bool to_changed = set(*to_, parse(end));
    return from_changed || to_changed;
}

void DateRangeControl::changed() {
    if (on_change_) on_change_((format(*from_) + "/" + format(*to_)).utf8_string());
}

} // namespace openui::wx::detail
