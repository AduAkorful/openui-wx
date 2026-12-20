#include "controls/text_lines.hpp"

#include "controls/markdown_control.hpp"
#include "markdown/markdown_layout.hpp"
#include "theme/calm_theme.hpp"

#include <wx/sizer.h>

namespace openui::wx::detail {

namespace {

std::string hex(const wxColour& colour) { return colour.GetAsString(wxC2S_HTML_SYNTAX).utf8_string(); }

} // namespace

TypeSize text_block_size(const wxString& size) {
    if (size == "xs") return TypeSize::xs;
    if (size == "md") return TypeSize::body;
    if (size == "lg") return TypeSize::lg;
    return TypeSize::sm; // upstream's default
}

TextLinesStyle text_block_style(TypeSize size, bool highlight) {
    // The block's sizes name its secondary line's type size; the primary line steps a size
    // up at xs, so that sm and md share the body size.
    const auto primary = size == TypeSize::lg ? TypeSize::lg : size == TypeSize::xs ? TypeSize::sm : TypeSize::body;
    const auto secondary = size == TypeSize::xs || size == TypeSize::sm ? TypeSize::sm : TypeSize::body;
    return {{primary, highlight}, {secondary, false}};
}

bool show_styled(MarkdownLabel& label, const wxFont& body, InlineMarkup markup, TypeStyle style,
                 const wxColour& colour) {
    bool changed = false;
    if (label.GetForegroundColour() != colour) {
        label.SetForegroundColour(colour);
        label.Refresh();
        changed = true;
    }
    markup.markup = type_markup(style, body, markup.markup);
    markup.styled = true;
    const bool shown = !markup.plain.empty();
    changed |= label.set(markup);
    if (label.IsShown() != shown) {
        label.Show(shown);
        changed = true;
    }
    return changed;
}

bool show_inline(MarkdownLabel& label, const wxFont& body, const std::string& source, TypeStyle style,
                 const wxColour& colour) {
    InlineMarkupStyle markup;
    markup.native_links = label.native_links();
    markup.code_background = hex(calm_palette().sunk);
    // Strong text steps up from the line's own weight, as the browser's bolder does.
    markup.strong_weight = style.heavy ? "bold" : "560";
    return show_styled(label, body, inline_markup(inline_markdown(source), markup), style, colour);
}

TextLines::TextLines(wxWindow* parent)
    : DisplayPanel(parent),
      body_(parent->GetFont()),
      primary_(new MarkdownLabel(this)),
      secondary_(new MarkdownLabel(this)) {
    auto* lines = new wxBoxSizer(wxVERTICAL);
    lines->Add(primary_, 0, wxEXPAND);
    lines->Add(secondary_, 0, wxEXPAND);
    secondary_->Hide();
    SetSizer(lines);
}

void TextLines::set_on_link(std::function<void(const std::string&)> on_link) {
    primary_->set_on_link(on_link);
    secondary_->set_on_link(std::move(on_link));
}

bool TextLines::has_links() const { return primary_->has_links() || secondary_->has_links(); }

bool TextLines::update(const TextLinesSpec& spec) {
    if (spec_ == spec) return false;
    const auto palette = calm_palette();
    show_inline(*primary_, body_, spec.primary, spec.style.primary, palette.ink);
    const auto tone = spec.secondary_tone > 0 ? palette.tone("success").ink
        : spec.secondary_tone < 0             ? palette.tone("danger").ink
                                              : palette.sub;
    show_inline(*secondary_, body_, spec.secondary, spec.style.secondary, tone);
    label_ = primary_->GetLabelText();
    if (!spec.secondary.empty()) label_ += (label_.empty() ? "" : "\n") + secondary_->GetLabelText();
    spec_ = spec;
    InvalidateBestSize();
    Layout();
    return true;
}

} // namespace openui::wx::detail
