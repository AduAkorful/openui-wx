#pragma once

#include <wx/stattext.h>

namespace openui::wx::detail {

// Static text that labels nothing by its position. wxGTK makes a label the screen reader
// label of the next focusable control beside it, which would let a hint, an empty heading or
// plain text name an unrelated control. The renderer links the labels it means explicitly,
// through GtkAccessibility::set_label_for.
class PlainText : public wxStaticText {
public:
    using wxStaticText::wxStaticText;

#if defined(__WXGTK__)
protected:
    bool GTKWidgetNeedsMnemonic() const override { return false; }
#endif
};

} // namespace openui::wx::detail
