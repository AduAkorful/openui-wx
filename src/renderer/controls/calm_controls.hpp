#pragma once

#include "../theme/calm_theme.hpp"
#include "display_panel.hpp"

#include <wx/panel.h>

#include <vector>

class wxBoxSizer;
class wxStaticText;
class wxWrapSizer;

namespace openui::wx::detail {

enum class BlockKind { header, inline_header, callout, step };

// A title over secondary text, drawn in the Calm style: card and inline headers, callouts
// with a tinted surface and status icon, and numbered steps joined by a connector. The
// text stays in native labels, so screen readers and the window's label read it as before.
class TextBlock final : public DisplayPanel, public Arrives {
public:
    TextBlock(wxWindow* parent, BlockKind kind);
    // text is "title\ndetails"; tone names a status tone; ordinal and count number a step.
    bool update(const wxString& text, const wxString& tone, int ordinal, int count);
    wxString GetLabel() const override { return text_; }
    // Read-only text, like the native labels it replaces: Tab passes it by.
    bool AcceptsFocus() const override { return false; }
    bool AcceptsFocusFromKeyboard() const override { return false; }
    void arrive() override;
    BlockKind kind() const { return kind_; }

private:
    void apply_style();
    void expose(const wxString& title, const wxString& body);
    void paint();
    int lead() const;

    BlockKind kind_;
    wxStaticText* title_;
    wxStaticText* body_;
    wxBoxSizer* frame_;
    wxString text_;
    wxString tone_;
    int ordinal_ = 0;
    int count_ = 0;
    Arrival arrival_;
};

// Tags drawn as tinted pills that wrap onto new lines. Each pill keeps a native label.
class TagStrip final : public DisplayPanel {
public:
    explicit TagStrip(wxWindow* parent);
    // `size` is 0 for sm, 1 for md and 2 for lg. A Tag's `icon` and `category` name its
    // leading icon, drawn in the tone's text colour; TagBlock tags have none.
    bool update(const std::vector<wxString>& tags, const wxString& tone, const wxString& text, int size = 1,
                const wxString& icon = {}, const wxString& category = {});
    wxString GetLabel() const override { return text_; }
    // Draws the pills again for a surface that has changed how its tags look.
    void restyle();
    // Read-only text, like the native labels it replaces: Tab passes it by.
    bool AcceptsFocus() const override { return false; }
    bool AcceptsFocusFromKeyboard() const override { return false; }

protected:
    // Asks for one line of pills up to a readable width, so a row of tags does not wrap early.
    wxSize DoGetBestClientSize() const override;

private:
    void rebuild();

    wxWrapSizer* pills_;
    std::vector<wxString> tags_;
    wxString tone_;
    wxString text_;
    int size_ = 1;
    wxString icon_;
    wxString category_;
};

} // namespace openui::wx::detail
