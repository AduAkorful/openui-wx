#pragma once

#include <wx/panel.h>
#include <wx/timer.h>

#include <string>

class wxBitmapButton;
class wxTextCtrl;

namespace openui::wx::detail {

struct CodeTheme;

// Upstream's CodeBlock: code highlighted as Prism highlights it, on a rounded panel in the
// theme's background, with a copy button in its top-right corner that shows while the
// pointer is over the block or the block has focus. After a copy the button turns to a
// check for a second, as upstream's does.
class CodeView : public wxPanel {
public:
    // A dark view always uses vscDarkPlus, as upstream's CodeBlock does; otherwise the theme
    // follows the desktop's light or dark mode, as upstream's Markdown code does. `padding`
    // is in DIPs: 1em for a CodeBlock, 25px for code inside Markdown.
    CodeView(wxWindow* parent, bool always_dark, int padding = 13);

    // Shows `code` highlighted as `language`; returns whether anything changed.
    bool update(const wxString& code, const wxString& language);

    const wxString& code() const { return code_; }
    wxTextCtrl& text() const { return *text_; }
    wxBitmapButton& copy_button() const { return *copy_; }
    // Copies the code to the clipboard and shows the copied state.
    void copy();

private:
    const CodeTheme& theme() const;
    void restyle();
    void paint();
    void set_copied(bool copied);
    void update_hover();

    wxTextCtrl* text_ = nullptr;
    wxBitmapButton* copy_ = nullptr;
    wxTimer copied_timer_;
    wxString code_;
    wxString language_;
    bool always_dark_ = false;
    int padding_ = 13;
    bool copied_ = false;
};

} // namespace openui::wx::detail
