#pragma once

#include <wx/panel.h>

#include <functional>
#include <unordered_set>

class wxGraphicsContext;

namespace openui::wx::detail {

struct CalmPalette;

// A drawn panel that acts as one large button, as upstream's clickable list rows and cards do.
// A click on its content activates it unless it lands on a control of its own, such as a
// card's footer button, and Enter or Space activate it while it has focus. Tab reaches the
// surface first and then the controls inside it. On GTK it is announced as a push button.
class ClickSurface : public wxPanel {
public:
    explicit ClickSurface(wxWindow* parent);
    ~ClickSurface() override;
    ClickSurface(const ClickSurface&) = delete;
    ClickSurface& operator=(const ClickSurface&) = delete;

    // Whether the surface has an action, whether it may run now, and the name it is announced
    // by. Returns whether anything changed.
    bool set_action(bool clickable, bool enabled, const wxString& name);
    void set_on_click(std::function<void()> on_click) { on_click_ = std::move(on_click); }
    // Routes clicks and hover from a window inside the surface, and from its children.
    void adopt(wxWindow& content);

    bool clickable() const { return clickable_; }
    bool can_activate() const { return clickable_ && enabled_ && IsEnabled(); }
    bool hovered() const { return hovered_ && can_activate(); }
    bool focused() const;
    const wxString& action_name() const { return name_; }

    bool AcceptsFocus() const override { return can_activate(); }
    bool AcceptsFocusFromKeyboard() const override { return can_activate() || wxPanel::AcceptsFocusFromKeyboard(); }
    bool AcceptsFocusRecursively() const override { return can_activate() || wxPanel::AcceptsFocusRecursively(); }
    void SetCanFocus(bool can_focus) override;
    // A clickable surface takes focus itself, where a panel would pass it to a child.
    void SetFocus() override;

protected:
    // Paints the surface over its parent's background.
    virtual void paint(wxGraphicsContext& gc, const CalmPalette& palette) = 0;

private:
    bool owns(const wxWindow& source) const;
    void on_press(wxMouseEvent& event);
    void on_release(wxMouseEvent& event);
    void on_hover(wxMouseEvent& event);
    void set_hovered(bool hovered);
    void repaint();
    void activate();
    void apply_cursor();
    void keep_text(wxWindow& window) const;
    void release_focus();
#if defined(__linux__) && defined(__WXGTK3__)
    static int on_gtk_focus(void* widget, int direction, void* data);
    unsigned long focus_handler_ = 0;
    bool guard_ = false;
    int default_role_ = -1;
#endif

    std::function<void()> on_click_;
    std::unordered_set<wxWindow*> adopted_;
    wxString name_;
    bool clickable_ = false;
    bool enabled_ = false;
    bool hovered_ = false;
    bool pressed_ = false;
};

} // namespace openui::wx::detail
