#pragma once

#include "controls/display_panel.hpp"

#include <wx/panel.h>
#include <wx/tglbtn.h>

#include <functional>

class wxStaticText;

namespace openui::wx::detail {

class ImageRegistry;

// A SwitchItem: its label and description, with the platform's own switch beside them. On
// GTK this is a GtkSwitch, keyboard and screen reader support included; elsewhere it is a
// check box. Clicking the label toggles the switch, as a label for it would.
class SwitchRow final : public DisplayPanel {
public:
    explicit SwitchRow(wxWindow* parent);
    ~SwitchRow() override;

    // Returns true if anything changed. Setting the state never calls the toggle handler.
    bool update(const wxString& label, const wxString& description, bool on, bool enabled);
    bool IsChecked() const { return on_; }
    // The native switch, for focus and accessibility checks.
    wxWindow* control() const { return control_; }
    // Called with the new state whenever the user flips the switch.
    void set_on_toggle(std::function<void(bool)> on_toggle) { on_toggle_ = std::move(on_toggle); }

private:
    void set_native(bool on);
    void toggled(bool on);
#if defined(__linux__) && defined(__WXGTK3__)
    static void notify_active(void* gtk_switch, void* pspec, void* row);
#endif

    wxStaticText* title_;
    wxStaticText* description_;
    wxWindow* control_ = nullptr;
    unsigned long handler_ = 0;
    bool on_ = false;
    bool updating_ = false;
    std::function<void(bool)> on_toggle_;
};

// What a chip or an option card shows.
struct TileSpec {
    bool card = false;
    wxString title;
    wxString subtitle;
    bool on = false;
    bool enabled = true;
    // "icon" with a name and category, or "image" with a source and alt text; empty for none.
    wxString art;
    wxString art_source;
    wxString art_detail;
    bool operator==(const TileSpec&) const = default;
};

// A ChipItem or an OptionCard: a native toggle button, styled as a pill or as a card with
// its art above the title. Its pressed state is the item's checked state.
class ToggleTile final : public wxToggleButton {
public:
    explicit ToggleTile(wxWindow* parent, bool card);
    bool update(const TileSpec& spec, ImageRegistry& images);
    // True when the item names art that could not be shown, or an icon its name did not find.
    bool unavailable() const { return unavailable_; }

private:
    TileSpec spec_;
    bool updated_ = false;
    bool unavailable_ = false;
};

} // namespace openui::wx::detail
