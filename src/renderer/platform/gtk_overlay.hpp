#pragma once

#include <wx/window.h>

#if defined(__linux__) && defined(__WXGTK3__)
#include <dlfcn.h>

namespace openui::wx::detail {

// Lets pointer input pass through a window to whatever lies under it, so a window can paint
// over others without taking their clicks. GTK resolves from the GTK that wxGTK already
// loaded, as gtk_accessibility.hpp does. Returns false until the window is realized.
inline bool pass_pointer_input(wxWindow& window) {
    using GetWindow = void* (*)(void*);
    using CreateRegion = void* (*)();
    using DestroyRegion = void (*)(void*);
    using CombineInput = void (*)(void*, const void*, int, int);
    static const auto get_window = reinterpret_cast<GetWindow>(dlsym(RTLD_DEFAULT, "gtk_widget_get_window"));
    static const auto create = reinterpret_cast<CreateRegion>(dlsym(RTLD_DEFAULT, "cairo_region_create"));
    static const auto destroy = reinterpret_cast<DestroyRegion>(dlsym(RTLD_DEFAULT, "cairo_region_destroy"));
    static const auto combine = reinterpret_cast<CombineInput>(
        dlsym(RTLD_DEFAULT, "gdk_window_input_shape_combine_region"));
    if (!get_window || !create || !destroy || !combine || !window.GetHandle()) return false;
    void* gdk_window = get_window(window.GetHandle());
    if (!gdk_window) return false;
    // An empty input shape: the window keeps drawing but no longer receives the pointer.
    void* empty = create();
    combine(gdk_window, empty, 0, 0);
    destroy(empty);
    return true;
}

} // namespace openui::wx::detail
#endif
