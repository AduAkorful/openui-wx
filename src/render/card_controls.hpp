#pragma once

#include <wx/panel.h>

class wxBoxSizer;
class wxButton;
class wxGridSizer;
class wxScrolledWindow;

namespace openui::wx::detail {

class CardBlockControl final : public wxPanel {
public:
    explicit CardBlockControl(wxWindow* parent);
    bool update(bool carousel, bool responsive, int gap);
    void reflow(bool notify_parent = false);
    wxScrolledWindow* viewport() const { return viewport_; }
    wxGridSizer* items() const { return items_; }

private:
    wxScrolledWindow* viewport_;
    wxGridSizer* items_;
    bool carousel_ = false;
    bool responsive_ = true;
    int gap_ = -1;
    bool reflowing_ = false;
};

class CardItemControl final : public wxPanel {
public:
    CardItemControl(wxWindow* parent, bool snippet);
    bool update(const wxString& title, bool action, bool enabled, bool tinted);
    wxBoxSizer* contents() const { return contents_; }
    wxButton* action_button() const { return action_; }

private:
    wxBoxSizer* contents_;
    wxButton* action_;
    wxString title_;
    bool has_action_ = false;
    bool enabled_ = false;
    bool tinted_ = false;
    bool initialized_ = false;
};

} // namespace openui::wx::detail
