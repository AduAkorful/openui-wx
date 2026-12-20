#pragma once

#include <wx/richtext/richtextctrl.h>
#include <wx/stattext.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace openui::wx::detail {

class MarkdownControl final : public wxRichTextCtrl {
public:
    explicit MarkdownControl(wxWindow* parent);
    bool update(std::string source, const wxString& variant);
    // Called with a web link's address when the user clicks it.
    void set_on_link(std::function<void(const std::string&)> on_link) { on_link_ = std::move(on_link); }

private:
    std::function<void(const std::string&)> on_link_;
    std::string source_;
    wxString variant_;
    bool initialized_ = false;
};

class GtkLabelLinks;

// TextContent's Markdown as a native label. On GTK, web links are the label's own links, so
// they take focus, are announced as links and open with Enter or a click; elsewhere the
// address follows the link text.
class MarkdownLabel final : public wxStaticText {
public:
    explicit MarkdownLabel(wxWindow* parent);
    ~MarkdownLabel() override;
    bool update(std::string source, const wxString& size, bool bold);
    wxString GetLabelText() const override { return plain_; }
    // Called with a web link's address when the user activates it.
    void set_on_link(std::function<void(const std::string&)> on_link) { on_link_ = std::move(on_link); }
    // Whether the label holds native links, which take clicks themselves.
    bool has_links() const { return linked_; }

private:
    void render(std::string_view source);
    std::optional<std::string> source_;
    wxString plain_;
    bool linked_ = false;
    std::function<void(const std::string&)> on_link_;
    std::unique_ptr<GtkLabelLinks> links_;
};

} // namespace openui::wx::detail
