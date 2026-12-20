#pragma once

#include <wx/window.h>

#if defined(__linux__) && defined(__WXGTK3__)
#include <dlfcn.h>

namespace openui::wx::detail {

// GtkLabel draws <a href> markup as real links: focusable, announced as links and opened
// with Enter. wxWidgets has no API for them, so these resolve the GTK entry points from the
// GTK that wxGTK already loaded, as gtk_accessibility.hpp does.
class GtkLabelLinks {
public:
    using OnLink = void (*)(void* owner, const char* uri);

    // Calls `on_link(owner, uri)` instead of letting GTK open the address itself.
    GtkLabelLinks(GtkWidget* label, void* owner, OnLink on_link) : label_(label), owner_(owner), on_link_(on_link) {
        using Connect = unsigned long (*)(void*, const char*, void (*)(), void*, void*, int);
        static const auto connect = reinterpret_cast<Connect>(dlsym(RTLD_DEFAULT, "g_signal_connect_data"));
        if (!label_ || !connect) return;
        handler_ =
            connect(label_, "activate-link", reinterpret_cast<void (*)()>(&GtkLabelLinks::activate), this, nullptr, 0);
    }
    ~GtkLabelLinks() {
        using Disconnect = void (*)(void*, unsigned long);
        static const auto disconnect = reinterpret_cast<Disconnect>(dlsym(RTLD_DEFAULT, "g_signal_handler_disconnect"));
        if (handler_ && disconnect) disconnect(label_, handler_);
    }
    GtkLabelLinks(const GtkLabelLinks&) = delete;
    GtkLabelLinks& operator=(const GtkLabelLinks&) = delete;

    bool ready() const { return handler_ != 0; }

    // Sets Pango markup that may hold <a href> links. Returns false if GTK is unavailable.
    bool set_markup(const wxString& markup) const {
        using SetMarkup = void (*)(GtkWidget*, const char*);
        static const auto set = reinterpret_cast<SetMarkup>(dlsym(RTLD_DEFAULT, "gtk_label_set_markup"));
        if (!ready() || !set) return false;
        const auto utf8 = markup.utf8_str();
        set(label_, utf8.data());
        return true;
    }

private:
    static int activate(GtkWidget*, const char* uri, void* self) {
        const auto* links = static_cast<GtkLabelLinks*>(self);
        if (uri) links->on_link_(links->owner_, uri);
        return 1; // handled: GTK must not open the address
    }

    GtkWidget* label_;
    void* owner_;
    OnLink on_link_;
    unsigned long handler_ = 0;
};

} // namespace openui::wx::detail
#endif
