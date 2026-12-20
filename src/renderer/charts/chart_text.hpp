#pragma once

#include <wx/dc.h>
#include <wx/string.h>

#include <cstddef>

namespace openui::wx::detail {

// Shortens text with an ellipsis to fit a width, after first cutting it to a number of characters.
inline wxString elide(const wxDC& dc, wxString text, int width, std::size_t characters = 64) {
    if (width <= 0) return {};
    if (text.length() <= characters && dc.GetTextExtent(text).x <= width) return text;
    text = text.Left(characters);
    while (!text.empty() && dc.GetTextExtent(text + "…").x > width) text.RemoveLast();
    return text.empty() ? wxString() : text + "…";
}

} // namespace openui::wx::detail
