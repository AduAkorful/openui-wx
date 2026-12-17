#pragma once

#include <wx/window.h>

#if defined(__linux__) && defined(__WXGTK3__)
#include <dlfcn.h>

struct _AtkObject;

namespace openui::wx::detail {

inline bool set_gtk_accessible_name(GtkWidget* widget, const wxString& name) {
    // wxGTK already loads GTK and ATK. Resolve their stable entry points from
    // that dependency tree so the SDK can build with wxWidgets headers alone.
    using GetAccessible = _AtkObject* (*)(GtkWidget*);
    using SetName = void (*)(_AtkObject*, const char*);
    static const auto get_accessible =
        reinterpret_cast<GetAccessible>(dlsym(RTLD_DEFAULT, "gtk_widget_get_accessible"));
    static const auto set_name = reinterpret_cast<SetName>(dlsym(RTLD_DEFAULT, "atk_object_set_name"));
    if (!widget || !get_accessible || !set_name) return false;
    auto* accessible = get_accessible(widget);
    if (!accessible) return false;
    const auto utf8 = name.utf8_str();
    set_name(accessible, utf8.data());
    return true;
}

} // namespace openui::wx::detail
#endif
