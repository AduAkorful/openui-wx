#pragma once

#include "controls/display_panel.hpp"
#include "theme/typography.hpp"

#include <wx/colour.h>

#include <functional>
#include <optional>
#include <string>

namespace openui::wx::detail {

class MarkdownLabel;

// The fonts upstream's TextBlockView gives its primary and secondary lines.
struct TextLinesStyle {
    TypeStyle primary;
    TypeStyle secondary{TypeSize::sm};
    bool operator==(const TextLinesStyle&) const = default;
};

// Upstream's TextBlockView sizes: xs, sm, md or lg.
TypeSize text_block_size(const wxString& size);
// The fonts upstream's stylesheet gives TextBlockView's lines at a size: its highlight
// variants set the primary line heavy. Its number variants share the text sizes.
TextLinesStyle text_block_style(TypeSize size, bool highlight);

struct InlineMarkup;

// Shows `markup` in `label` in upstream's `style` and colour, with the body font `body`.
// Returns whether the label changed.
bool show_styled(MarkdownLabel& label, const wxFont& body, InlineMarkup markup, TypeStyle style,
                 const wxColour& colour);
// Shows `source`, inline Markdown, as show_styled does.
bool show_inline(MarkdownLabel& label, const wxFont& body, const std::string& source, TypeStyle style,
                 const wxColour& colour);

struct TextLinesSpec {
    std::string primary;   // inline Markdown
    std::string secondary; // inline Markdown, below the primary line
    TextLinesStyle style;
    // Upstream's success or danger tone for a metric subtext: 1, -1, or 0 for secondary text.
    int secondary_tone = 0;
    bool operator==(const TextLinesSpec&) const = default;
};

// Upstream's TextBlockView: a primary line and an optional secondary line in the secondary
// colour, each a run of inline Markdown that wraps to the width it is given.
class TextLines final : public DisplayPanel {
public:
    explicit TextLines(wxWindow* parent);
    // Returns whether anything changed.
    bool update(const TextLinesSpec& spec);
    void set_on_link(std::function<void(const std::string&)> on_link);
    // Whether either line holds native links, which take clicks themselves.
    bool has_links() const;
    // The plain text of both lines, one per line, as a host or a reader takes it in.
    wxString GetLabel() const override { return label_; }

private:
    wxFont body_;
    MarkdownLabel* primary_;
    MarkdownLabel* secondary_;
    std::optional<TextLinesSpec> spec_;
    wxString label_;
};

} // namespace openui::wx::detail
