#pragma once

#include "controls/display_panel.hpp"

#include <functional>
#include <utility>
#include <vector>

class wxCheckBox;
class wxRadioButton;
class wxStaticText;

namespace openui::wx::detail {

// Lines the descriptions under radio and check buttons up with the buttons' labels. Where the
// theme puts a label is known once GTK lays it out, so the offset follows the label's layout.
class LabelAlignment {
public:
    explicit LabelAlignment(wxWindow& owner) : owner_(owner) {}
    ~LabelAlignment() { release(); }
    LabelAlignment(const LabelAlignment&) = delete;
    LabelAlignment& operator=(const LabelAlignment&) = delete;

    // How far a description sits from the left edge of its button.
    int offset() const { return offset_; }
    // Follows where `button` shows its label; the first estimate is the width left of its text.
    void follow(wxWindow& button, const wxString& label);
    void add(wxWindow& description) { descriptions_.push_back(&description); }
    // Forgets the button and its descriptions, as before the owner rebuilds them.
    void release();

private:
    void align();
#if defined(__linux__) && defined(__WXGTK3__)
    static void allocated(void* label, void* allocation, void* alignment);
#endif

    wxWindow& owner_;
    std::vector<wxWindow*> descriptions_;
    void* label_ = nullptr;
    unsigned long handler_ = 0;
    int offset_ = -1;
};

struct RadioOption {
    wxString label;
    wxString description;
    bool enabled = true;
};

// A RadioGroup: a native radio button per item with its description beneath in secondary
// text, as upstream's RadioItem lays them out. Upstream starts with no item chosen, but GTK
// keeps one button of a group checked, so a hidden button holds the group until the user
// picks one. GTK counts only shown buttons when it lets Tab into a group, so the first item
// still takes the focus while the hidden one is checked.
class RadioGroupControl final : public DisplayPanel {
public:
    explicit RadioGroupControl(wxWindow* parent);

    // `selection` is an item index, or -1 for none. Returns true if anything changed. Setting
    // the selection never calls the select handler.
    bool update(const std::vector<RadioOption>& options, int selection);
    // The chosen item, or -1 for none.
    int GetSelection() const { return selection_; }
    // Called with the item index whenever the user picks an item.
    void set_on_select(std::function<void(int)> on_select) { on_select_ = std::move(on_select); }

private:
    void rebuild(const std::vector<RadioOption>& options);
    void pick(int index);
    void show_selection();

    LabelAlignment alignment_{*this};
    wxRadioButton* none_ = nullptr;
    std::vector<wxRadioButton*> buttons_;
    std::vector<wxStaticText*> descriptions_;
    std::vector<RadioOption> options_;
    int selection_ = -1;
    bool updating_ = false;
    std::function<void(int)> on_select_;
};

// A CheckBoxItem: a native check box with its description beneath in secondary text, as
// upstream lays the item out.
class CheckRow final : public DisplayPanel {
public:
    explicit CheckRow(wxWindow* parent);

    // Returns true if anything changed. Setting the state never calls the toggle handler.
    bool update(const wxString& label, const wxString& description, bool checked, bool enabled);
    // The native check box, for focus and accessibility checks.
    wxCheckBox* box() const { return box_; }
    // Called with the new state whenever the user toggles the box.
    void set_on_toggle(std::function<void(bool)> on_toggle) { on_toggle_ = std::move(on_toggle); }

private:
    LabelAlignment alignment_{*this};
    wxCheckBox* box_;
    wxStaticText* description_;
    std::function<void(bool)> on_toggle_;
};

} // namespace openui::wx::detail
