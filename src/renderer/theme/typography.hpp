#pragma once

#include <wx/font.h>

#include <string>
#include <string_view>

namespace openui::wx::detail {

// Upstream's type scale: 12, 14, 16 and 18 pixel text, relative to its 16 pixel body text,
// which the desktop's own font stands in for.
enum class TypeSize : unsigned char { xs, sm, body, lg };

// One of upstream's text styles: a size, regular (400) or heavy (560), and for its number
// styles, which share the body face and sizes, tabular figures so digits line up.
struct TypeStyle {
    TypeSize size = TypeSize::body;
    bool heavy = false;
    bool numeric = false;
    bool operator==(const TypeStyle&) const = default;
};

// Pango markup that sets `markup` in `style`, scaled from the body font `body`, with
// upstream's line height of 1.5. The size and weight go in the markup because GTK's widget
// styles round them: to whole points, and to whole hundreds of weight.
std::string type_markup(TypeStyle style, const wxFont& body, std::string_view markup);

} // namespace openui::wx::detail
