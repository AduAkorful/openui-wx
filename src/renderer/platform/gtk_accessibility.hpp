#pragma once

#include <wx/window.h>

#if defined(__linux__) && defined(__WXGTK3__)
#include <dlfcn.h>

#include <cstring>
#include <vector>

struct _AtkObject;

namespace openui::wx::detail {

// The ATK entry points the renderer uses to describe its controls to screen readers. wxGTK
// already loads GTK and ATK, so they are resolved from that dependency tree and the SDK
// builds with wxWidgets headers alone. Every setter leaves an unchanged value alone, because
// ATK announces each change of a name or description.
class GtkAccessibility {
public:
    static const GtkAccessibility& get() {
        static const GtkAccessibility api;
        return api;
    }

    _AtkObject* object(GtkWidget* widget) const {
        return widget && accessible_ ? accessible_(widget) : nullptr;
    }

    bool set_name(GtkWidget* widget, const wxString& name) const {
        auto* object = this->object(widget);
        if (!object || !set_name_ || !get_name_) return false;
        const auto utf8 = name.utf8_str();
        const char* current = get_name_(object);
        if (!current || std::strcmp(current, utf8.data()) != 0) set_name_(object, utf8.data());
        return true;
    }

    bool set_description(GtkWidget* widget, const wxString& description) const {
        auto* object = this->object(widget);
        if (!object || !set_description_ || !get_description_) return false;
        const auto utf8 = description.utf8_str();
        const char* current = get_description_(object);
        if (!current || std::strcmp(current, utf8.data()) != 0) set_description_(object, utf8.data());
        return true;
    }

    // A role by its ATK name, such as "heading" or "alert"; 0 if this ATK has no such role.
    int role(const char* name) const {
        if (!role_for_name_) return 0;
        const int role = role_for_name_(name);
        return role > 0 ? role : 0;
    }

    // ATK 2.50 renamed the role "push button" to "button".
    int button_role() const {
        static const int button = [this] {
            const int renamed = role("button");
            return renamed ? renamed : role("push button");
        }();
        return button;
    }

    int current_role(GtkWidget* widget) const {
        auto* object = this->object(widget);
        return object && get_role_ ? get_role_(object) : 0;
    }

    bool set_role(GtkWidget* widget, int role) const {
        auto* object = this->object(widget);
        if (!object || !set_role_ || !get_role_ || role <= 0) return false;
        if (get_role_(object) != role) set_role_(object, role);
        return true;
    }

    // Makes `label` the label of `target` ("label-for" and "labelled-by"), or of nothing when
    // `target` is null, replacing whatever the label named before.
    void set_label_for(GtkWidget* label, GtkWidget* target) const { link(label, target, "label-for", "labelled-by"); }

    // Makes `text` the description of `target` ("description-for" and "described-by").
    void set_description_for(GtkWidget* text, GtkWidget* target) const {
        link(text, target, "description-for", "described-by");
    }

private:
    template <class Function> static Function resolve(const char* name) {
        return reinterpret_cast<Function>(dlsym(RTLD_DEFAULT, name));
    }

    struct Targets {
        _AtkObject** data;
        unsigned length;
    };

    GtkAccessibility()
        : accessible_(resolve<decltype(accessible_)>("gtk_widget_get_accessible")),
          get_name_(resolve<decltype(get_name_)>("atk_object_get_name")),
          set_name_(resolve<decltype(set_name_)>("atk_object_set_name")),
          get_description_(resolve<decltype(get_description_)>("atk_object_get_description")),
          set_description_(resolve<decltype(set_description_)>("atk_object_set_description")),
          get_role_(resolve<decltype(get_role_)>("atk_object_get_role")),
          set_role_(resolve<decltype(set_role_)>("atk_object_set_role")),
          role_for_name_(resolve<decltype(role_for_name_)>("atk_role_for_name")),
          relation_for_name_(resolve<decltype(relation_for_name_)>("atk_relation_type_for_name")),
          add_relationship_(resolve<decltype(add_relationship_)>("atk_object_add_relationship")),
          remove_relationship_(resolve<decltype(remove_relationship_)>("atk_object_remove_relationship")),
          ref_relation_set_(resolve<decltype(ref_relation_set_)>("atk_object_ref_relation_set")),
          relation_by_type_(resolve<decltype(relation_by_type_)>("atk_relation_set_get_relation_by_type")),
          targets_(resolve<decltype(targets_)>("atk_relation_get_target")),
          unref_(resolve<decltype(unref_)>("g_object_unref")) {}

    void link(GtkWidget* source, GtkWidget* target, const char* forward_name, const char* backward_name) const {
        auto* from = object(source);
        if (!from || !relation_for_name_ || !add_relationship_ || !remove_relationship_ || !ref_relation_set_
            || !relation_by_type_ || !targets_ || !unref_) {
            return;
        }
        const int forward = relation_for_name_(forward_name);
        const int backward = relation_for_name_(backward_name);
        if (forward <= 0 || backward <= 0) return;
        auto* to = object(target);
        // ATK drops a target when it is destroyed, so only live controls are listed here.
        std::vector<_AtkObject*> previous;
        if (void* set = ref_relation_set_(from)) {
            if (void* relation = relation_by_type_(set, forward)) {
                if (const auto* targets = targets_(relation)) {
                    previous.assign(targets->data, targets->data + targets->length);
                }
            }
            unref_(set);
        }
        for (auto* old : previous) {
            if (old == to) continue;
            remove_relationship_(from, forward, old);
            remove_relationship_(old, backward, from);
        }
        if (to) {
            add_relationship_(from, forward, to);
            add_relationship_(to, backward, from);
        }
    }

    _AtkObject* (*accessible_)(GtkWidget*);
    const char* (*get_name_)(_AtkObject*);
    void (*set_name_)(_AtkObject*, const char*);
    const char* (*get_description_)(_AtkObject*);
    void (*set_description_)(_AtkObject*, const char*);
    int (*get_role_)(_AtkObject*);
    void (*set_role_)(_AtkObject*, int);
    int (*role_for_name_)(const char*);
    int (*relation_for_name_)(const char*);
    int (*add_relationship_)(_AtkObject*, int, _AtkObject*);
    int (*remove_relationship_)(_AtkObject*, int, _AtkObject*);
    void* (*ref_relation_set_)(_AtkObject*);
    void* (*relation_by_type_)(void*, int);
    const Targets* (*targets_)(void*);
    void (*unref_)(void*);
};

inline bool set_gtk_accessible_name(GtkWidget* widget, const wxString& name) {
    return GtkAccessibility::get().set_name(widget, name);
}

inline bool set_gtk_accessible_description(GtkWidget* widget, const wxString& description) {
    return GtkAccessibility::get().set_description(widget, description);
}

} // namespace openui::wx::detail
#endif
