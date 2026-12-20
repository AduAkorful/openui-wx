#pragma once

#include <wx/bmpbndl.h>
#include <wx/colour.h>
#include <wx/string.h>

namespace openui::wx::detail {

// Draws a Lucide icon of the version upstream pins, found by name as upstream's Icon finds
// one, as Lucide draws it: a 24-unit grid stroked 2 units wide with round ends and joins, in
// one colour, at normal and doubled resolution. Returns an invalid bundle for a name no icon
// answers to, or a size outside 1 to 512 pixels.
wxBitmapBundle vector_icon(const wxString& name, int size, const wxColour& colour);

// What upstream's Icon shows: the icon its name finds, or else the representative icon of
// its category, or a dotted circle. `found` says whether the name itself found the icon.
struct ResolvedIcon {
    wxBitmapBundle art;
    bool found = false;
};
ResolvedIcon resolve_icon(const wxString& name, const wxString& category, int size, const wxColour& colour);

} // namespace openui::wx::detail
