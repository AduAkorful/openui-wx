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
    bool update(bool carousel, bool responsive, int gap, bool paged);
    void reflow(bool notify_parent = false);
    void page(int direction);
    wxScrolledWindow* viewport() const { return viewport_; }
    wxGridSizer* items() const { return items_; }
    wxButton* previous_button() const { return previous_; }
    wxButton* next_button() const { return next_; }

private:
    void update_paging();

    wxButton* previous_;
    wxScrolledWindow* viewport_;
    wxButton* next_;
    wxGridSizer* items_;
    bool paged_ = false;
    bool carousel_ = false;
    bool responsive_ = true;
    int gap_ = -1;
    bool reflowing_ = false;
};

class CardItemControl final : public wxPanel {
public:
    CardItemControl(wxWindow* parent, bool snippet, bool slide);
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
