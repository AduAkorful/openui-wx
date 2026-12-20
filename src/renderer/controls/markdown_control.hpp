#pragma once

#include "controls/display_panel.hpp"
#include "markdown/markdown.hpp"

#include <wx/stattext.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class wxBoxSizer;

namespace openui::wx::detail {

struct InlineMarkup;

// A native label whose text wraps to the width its layout gives it. It asks for one line up
// to a readable width, so short text keeps its own width and long text wraps instead of
// widening its container; once laid out it takes the height its lines need at that width.
class WrapLabel : public wxStaticText {
public:
    // `style` takes wxStaticText's alignment flags.
    explicit WrapLabel(wxWindow* parent, int readable_width = 280, long style = 0);
    ~WrapLabel() override;
    WrapLabel(const WrapLabel&) = delete;
    WrapLabel& operator=(const WrapLabel&) = delete;
    // Lets the reader select the text with the pointer and copy it, as a browser does. On
    // GTK a click focuses the label so Ctrl+C and its menu copy, but Tab passes over it, as
    // a browser's Tab passes over text, unless it holds links.
    void set_selectable(bool selectable);
    // wxWidgets' own navigation agrees with GTK's: links take focus, text does not.
    bool AcceptsFocus() const override { return tab_stop(); }
    bool AcceptsFocusFromKeyboard() const override { return tab_stop(); }
    // Keeps the text on one line, cut short with an ellipsis where it does not fit, as
    // upstream's snippet cards clip their text.
    void set_single_line(bool single_line);
    // Sets the text against the label's end, as upstream's snippet values are.
    void set_end_aligned();

protected:
    // Whether Tab stops at the label: only for links of its own.
    virtual bool tab_stop() const { return false; }
    wxSize DoGetBestSize() const override;
    // Takes the height the text needs at the current width, after the text changed.
    void fit_height();

private:
    int height_for(int width) const;
#if defined(__linux__) && defined(__WXGTK3__)
    static int on_gtk_focus(GtkWidget* widget, int direction, void* self);
    static int on_gtk_pointer_or_blur(GtkWidget* widget, void* event, void* self);
    void apply_selectable() const;
    unsigned long focus_handler_ = 0;
    unsigned long press_handler_ = 0;
    unsigned long blur_handler_ = 0;
    // Whether keyboard focus is walking the label's links, with selection set aside.
    bool walking_links_ = false;
#endif
    int readable_width_;
    bool single_line_ = false;
    bool selectable_ = false;
};

class GtkLabelLinks;

// A run of Markdown inline text as a wrapping label. On GTK, web links are the label's own,
// so they take focus, are announced as links and open with Enter or a click; elsewhere the
// address follows the link text.
class MarkdownLabel final : public WrapLabel {
public:
    explicit MarkdownLabel(wxWindow* parent, int readable_width = 280, long style = 0);
    ~MarkdownLabel() override;
    // Whether this platform shows links as the label's own links.
    bool native_links() const;
    // Shows the markup; returns whether anything changed.
    bool set(const InlineMarkup& markup);
    wxString GetLabelText() const override { return plain_; }
    void set_on_link(std::function<void(const std::string&)> on_link) { on_link_ = std::move(on_link); }
    // Whether the label holds native links, which take clicks themselves.
    bool has_links() const { return linked_; }

protected:
    bool tab_stop() const override { return linked_; }

private:
    std::string markup_;
    wxString plain_;
    bool linked_ = false;
    std::function<void(const std::string&)> on_link_;
    std::unique_ptr<GtkLabelLinks> links_;
};

// Markdown as native blocks, laid out as upstream's MarkDownRenderer styles them: wrapping
// paragraphs and headings, lists with their markers and task boxes, quotes behind a bar,
// highlighted code with a copy button, tables and rules. TextContent reads GitHub Flavored
// Markdown with line breaks; MarkDownRenderer reads CommonMark.
class MarkdownView final : public DisplayPanel {
public:
    MarkdownView(wxWindow* parent, MarkdownOptions options);
    ~MarkdownView() override;

    // `variant` is upstream's clear, card or sunk; `size` and `heavy` are TextContent's body
    // size. Returns whether anything changed. Blocks that keep their shape keep their native
    // controls, so streamed text never replaces the widgets a reader is looking at.
    bool update(std::string source, const wxString& variant, const wxString& size, bool heavy);
    void set_on_link(std::function<void(const std::string&)> on_link) { on_link_ = std::move(on_link); }
    // Whether any block holds native links, which take clicks themselves.
    bool has_links() const;
    // The text as a reader takes it in: each block's text on its own line. It is also the
    // panel's label, so hosts and assistive technology read the block as a whole.
    const wxString& text() const { return text_; }
    wxString GetLabel() const override { return text_; }

private:
    struct Slot;
    void render();
    void fill(Slot& slot, const MarkdownBlock& block, const std::string& before, const std::string& after);
    Slot make_slot(const MarkdownBlock& block, std::size_t index);
    void drop_slots(std::size_t from);
    MarkdownLabel* make_label(wxWindow* parent, int readable_width = 280);
    wxColour fill_colour() const;
    void paint();

    MarkdownOptions options_;
    wxBoxSizer* blocks_;
    std::vector<Slot> slots_;
    std::vector<MarkdownBlock> parsed_;
    std::optional<std::string> source_;
    wxString variant_;
    wxString size_;
    bool heavy_ = false;
    wxString text_;
    std::function<void(const std::string&)> on_link_;
};

} // namespace openui::wx::detail
