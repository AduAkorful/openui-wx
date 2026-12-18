#pragma once

#include <wx/richtext/richtextctrl.h>
#include <wx/stattext.h>

#include <optional>

#include <string>
#include <string_view>

namespace openui::wx::detail {

class MarkdownControl final : public wxRichTextCtrl {
public:
    explicit MarkdownControl(wxWindow* parent);
    bool update(std::string source, const wxString& variant);

private:
    std::string source_;
    wxString variant_;
    bool initialized_ = false;
};

class MarkdownLabel final : public wxStaticText {
public:
    explicit MarkdownLabel(wxWindow* parent);
    bool update(std::string source, const wxString& size, bool bold);
    wxString GetLabelText() const override { return plain_; }

private:
    void render(std::string_view source);
    std::optional<std::string> source_;
    wxString plain_;
};

} // namespace openui::wx::detail
