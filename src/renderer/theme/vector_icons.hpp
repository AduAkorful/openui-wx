#pragma once

#include <wx/bmpbndl.h>
#include <wx/colour.h>
#include <wx/string.h>

#include <cstddef>

namespace openui::wx::detail {

// Draws a named icon in the outline style upstream's Lucide icons use: a 24-unit grid with
// 2-unit round strokes in one colour. Covers the common Lucide names and their aliases, so an
// Icon looks the same on every desktop. Returns an invalid bundle for a name it does not draw.
wxBitmapBundle vector_icon(const wxString& name, int size, const wxColour& colour);

// The number of names, aliases included, that vector_icon draws.
std::size_t vector_icon_count();

} // namespace openui::wx::detail
