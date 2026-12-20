// What screen readers are told about form fields beyond what each native control says itself.

#include "renderer_panel_impl.hpp"

namespace openui::wx {
namespace {

#if defined(__linux__) && defined(__WXGTK3__)
// The GTK widget a screen reader lands on for a field: the text inside a text control or a
// date picker, otherwise the control or group itself.
GtkWidget* field_widget(const Widget& field) {
    if (field.kind == NodeKind::input) return static_cast<wxTextCtrl*>(field.window)->GetConnectWidget();
    if (field.kind == NodeKind::date) {
        std::vector<wxWindow*> pending{field.window};
        while (!pending.empty()) {
            auto* window = pending.back();
            pending.pop_back();
            if (auto* text = dynamic_cast<wxTextCtrl*>(window)) return text->GetConnectWidget();
            for (auto* child : window->GetChildren()) pending.push_back(child);
        }
    }
    return field.window->GetHandle();
}
#endif

} // namespace

// Upstream's FormControl renders <label htmlFor> for its input and a hint below it. Natively
// the label names the field and is linked to it ("label-for" and "labelled-by"), and the hint
// describes it ("description-for" and "described-by"). A required field says so in its
// description, as the label's asterisk does on screen. An input outside a FormControl is named
// by its placeholder, and a slider's own label names it before its FormControl's does, as
// upstream shows that label beside the slider's value.
void RendererPanel::Impl::expose_field(const Widget& field, NodeView node, const detail::NativeRows& data,
                                       const Widget* control, const NodeView* form) {
#if defined(__linux__) && defined(__WXGTK3__)
    const bool labelled = control && form && control->heading && control->component == "FormControl";
    if (!labelled && node.kind != NodeKind::input) return;
    auto* target = field_widget(field);
    const bool slider = node.kind == NodeKind::slider || node.kind == NodeKind::slider_range;
    const wxString own = slider && !data.empty() && !data.front().empty() ? data.front().front().text : wxString{};
    const auto name = !own.empty() ? own : display_text(labelled ? form->text : node.hint);
    if (auto* range = dynamic_cast<detail::RangeSlider*>(field.window)) {
        range->set_accessible_label(name);
    } else {
        detail::set_gtk_accessible_name(target, name);
    }
    if (!labelled) return;
    // The footer shows a validation error in place of the hint, so the field is described by it.
    const bool invalid = control->footer_icon && control->footer_icon->IsShown();
    const auto hint = invalid ? control->footer->GetLabelText() : display_text(form->hint);
    auto description = hint;
    if (form->flags & detail::required) description = hint.empty() ? wxString("Required") : "Required. " + hint;
    detail::set_gtk_accessible_description(target, description);
    const auto& atk = detail::GtkAccessibility::get();
    atk.set_label_for(control->heading->GetHandle(), target);
    atk.set_description_for(control->footer->GetHandle(), hint.empty() ? nullptr : target);
#else
    (void)field;
    (void)node;
    (void)data;
    (void)control;
    (void)form;
#endif
}

} // namespace openui::wx
