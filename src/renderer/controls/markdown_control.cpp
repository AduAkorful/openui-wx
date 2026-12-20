#include "controls/markdown_control.hpp"
#include "markdown/markdown.hpp"
#include "platform/gtk_label_links.hpp"
#include "theme/calm_theme.hpp"

#include <wx/settings.h>
#include <wx/stattext.h>
#include <wx/wupdlock.h>

#include <algorithm>
#include <vector>

namespace openui::wx::detail {
namespace {

wxString utf8(std::string_view value) {
    return value.empty() ? wxString{} : wxString::FromUTF8(value.data(), value.size());
}

wxString escape_markup(wxString text) {
    text.Replace("&", "&amp;");
    text.Replace("<", "&lt;");
    text.Replace(">", "&gt;");
    return text;
}

unsigned line_format(const MarkdownLine& line) {
    return (line.heading ? md_bold : md_plain) | (line.quote ? md_italic : md_plain)
        | (line.code ? md_code : md_plain);
}

struct StyleRange {
    long start;
    long end;
    unsigned format;
    int heading;
    bool quote;
    std::string link;
};

} // namespace

MarkdownControl::MarkdownControl(wxWindow* parent)
    : wxRichTextCtrl(parent, wxID_ANY, {}, wxDefaultPosition, wxDefaultSize,
                     wxRE_MULTILINE | wxRE_READONLY | wxBORDER_SIMPLE) {
    SetMinSize({FromDIP(200), FromDIP(64)});
    Bind(wxEVT_TEXT_URL, [this](wxTextUrlEvent& event) {
        wxRichTextAttr style;
        if (!on_link_ || !GetStyle(event.GetURLStart(), style) || style.GetURL().empty()) return;
        on_link_(style.GetURL().utf8_string());
    });
}

bool MarkdownControl::update(std::string source, const wxString& variant) {
    if (initialized_ && source_ == source && variant_ == variant) return false;
    initialized_ = true;
    source_ = std::move(source);
    variant_ = variant;

    const auto document = parse_markdown(source_);
    wxString value;
    std::vector<StyleRange> styles;
    std::size_t estimated_lines = 0;
    for (std::size_t i = 0; i < document.size(); ++i) {
        if (i) value += '\n';
        const auto& line = document[i];
        const auto line_start = value.length();
        for (const auto& span : line.spans) {
            const auto start = static_cast<long>(value.length());
            value += utf8(span.text);
            const auto format = span.format | line_format(line);
            if (format != md_plain) {
                styles.push_back({start, static_cast<long>(value.length()), format, line.heading, line.quote, span.link});
            }
        }
        estimated_lines += std::max<std::size_t>(1, (value.length() - line_start + 59) / 60);
        if (line.heading) ++estimated_lines;
    }

    long from = 0, to = 0;
    GetSelection(&from, &to);
    const auto caret = GetInsertionPoint();
    const auto view = GetViewStart();
    wxWindowUpdateLocker lock(this);
    const auto colour = variant == "sunk" ? wxSystemSettings::GetColour(wxSYS_COLOUR_BTNFACE)
                                         : wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW);
    SetBackgroundColour(colour);
    const auto foreground = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT);
    wxRichTextAttr base;
    base.SetFont(GetFont());
    base.SetTextColour(foreground);
    SetBasicStyle(base);
    SetDefaultStyle(base);
    ChangeValue(value);
    if (!value.empty()) {
        SetStyleEx(wxRichTextRange(0, GetLastPosition()), base, wxRICHTEXT_SETSTYLE_RESET);
    }
    for (const auto& style : styles) {
        if (style.end <= style.start) continue;
        wxRichTextAttr attr;
        auto font = GetFont();
        if (style.heading) font.SetPointSize(font.GetPointSize() + std::max(1, 5 - style.heading));
        if (style.format & md_bold) font.SetWeight(wxFONTWEIGHT_BOLD);
        if (style.format & md_italic) font.SetStyle(wxFONTSTYLE_ITALIC);
        if (style.format & md_code) {
            font = wxFont(wxFontInfo(font.GetPointSize()).Family(wxFONTFAMILY_TELETYPE)
                          .Weight(font.GetWeight()).Style(font.GetStyle()));
        }
        if (style.format & md_link) {
            font.SetUnderlined(true);
            attr.SetTextColour(calm_palette().accent_ink);
            attr.SetURL(utf8(style.link));
        }
        attr.SetFont(font);
        SetStyleEx(wxRichTextRange(style.start, style.end), attr, wxRICHTEXT_SETSTYLE_CHARACTERS_ONLY);
        if (style.quote) {
            wxRichTextAttr paragraph;
            paragraph.SetLeftIndent(120);
            SetStyleEx(wxRichTextRange(style.start, style.end), paragraph, wxRICHTEXT_SETSTYLE_PARAGRAPHS_ONLY);
        }
    }
    const auto last = GetLastPosition();
    if (from == to) SetInsertionPoint(std::clamp(caret, 0L, last));
    else SetSelection(std::clamp(from, 0L, last), std::clamp(to, 0L, last));
    const auto requested_height = static_cast<int>(std::min<std::size_t>(estimated_lines, 30)) * GetCharHeight() + FromDIP(24);
    SetMinSize({FromDIP(200), std::clamp(requested_height, FromDIP(64), FromDIP(360))});
    // The buffer's margins reset with its value, so the inner padding is set after each change.
    GetBuffer().SetMargins(FromDIP(10), FromDIP(10), FromDIP(8), FromDIP(8));
    LayoutContent();
    Scroll(view.x, view.y);
    return true;
}

MarkdownLabel::MarkdownLabel(wxWindow* parent) : wxStaticText(parent, wxID_ANY, {}) {
#if defined(__linux__) && defined(__WXGTK3__)
    links_ = std::make_unique<GtkLabelLinks>(GetHandle(), this, [](void* owner, const char* uri) {
        auto* label = static_cast<MarkdownLabel*>(owner);
        if (label->on_link_) label->on_link_(uri);
    });
#endif
}

#if !(defined(__linux__) && defined(__WXGTK3__))
// Without GTK links the class stays incomplete; nothing is ever allocated.
class GtkLabelLinks {};
#endif

MarkdownLabel::~MarkdownLabel() = default;

bool MarkdownLabel::update(std::string source, const wxString& size, bool bold) {
    auto font = GetParent()->GetFont();
    const int delta = size == "small" || size == "small-heavy" ? -1
                    : (size == "large" || size == "large-heavy" ? 2 : 0);
    font.SetPointSize(std::max(1, font.GetPointSize() + delta));
    font.SetWeight(bold ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL);
    const bool font_changed = GetFont() != font;
    if (!font_changed && source_ == source) return false;
    if (font_changed) SetFont(font);
    render(source);
    source_ = std::move(source);
    return true;
}

void MarkdownLabel::render(std::string_view source) {
    const auto document = parse_markdown(source);
#if defined(__linux__) && defined(__WXGTK3__)
    const bool native_links = links_ && links_->ready();
#else
    const bool native_links = false;
#endif
    wxString plain;
    wxString markup;
    bool styled = false;
    bool linked = false;
    for (std::size_t i = 0; i < document.size(); ++i) {
        if (i) {
            plain += '\n';
            markup += '\n';
        }
        const auto& line = document[i];
        if (line.heading) markup += "<big>";
        for (const auto& span : line.spans) {
            const bool link = (span.format & md_link) != 0;
            // Without native links the address stays visible after the link text.
            const auto text = link && !native_links ? utf8(span.text) + " (" + utf8(span.link) + ")" : utf8(span.text);
            plain += text;
            const auto format = span.format | line_format(line);
            styled |= (format & ~md_link) != md_plain;
            linked |= link && native_links;
            if (link && native_links) {
                auto href = escape_markup(utf8(span.link));
                href.Replace("\"", "&quot;");
                markup += "<a href=\"" + href + "\">";
            }
            if (format & md_bold) markup += "<b>";
            if (format & md_italic) markup += "<i>";
            if (format & md_code) markup += "<tt>";
            markup += escape_markup(text);
            if (format & md_code) markup += "</tt>";
            if (format & md_italic) markup += "</i>";
            if (format & md_bold) markup += "</b>";
            if (link && native_links) markup += "</a>";
        }
        if (line.heading) markup += "</big>";
    }
    // wxGTK's GetLabelText strips a decoded literal ampersand as a mnemonic.
    // Keep the semantic plain value for hosts and native label queries.
    plain_ = plain;
    linked_ = linked;
#if defined(__linux__) && defined(__WXGTK3__)
    if (linked) {
        // wxWidgets' markup has no links, so the label takes this markup from GTK directly.
        wxStaticText::SetLabelText(plain_);
        links_->set_markup(markup);
        InvalidateBestSize();
        return;
    }
#endif
#if wxUSE_MARKUP
    if (styled && SetLabelMarkup(markup)) return;
#endif
    wxStaticText::SetLabelText(plain_);
}

} // namespace openui::wx::detail
