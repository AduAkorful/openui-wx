#include "toggle_controls.hpp"

#include "controls/media_controls.hpp"
#include "controls/plain_text.hpp"
#include "theme/calm_theme.hpp"
#include "theme/vector_icons.hpp"

#include <wx/checkbox.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

#if defined(__linux__) && defined(__WXGTK3__)
#include "platform/gtk_accessibility.hpp"

#include <wx/nativewin.h>

#include <dlfcn.h>
#endif

namespace openui::wx::detail {
namespace {

#if defined(__linux__) && defined(__WXGTK3__)
// GTK's switch, resolved from the GTK that wxGTK already loads, so the SDK builds with
// wxWidgets headers alone.
struct GtkSwitchApi {
    using New = GtkWidget* (*)();
    using SetActive = void (*)(GtkWidget*, int);
    using GetActive = int (*)(GtkWidget*);
    using Connect = unsigned long (*)(void*, const char*, void (*)(), void*, void*, int);
    using Disconnect = void (*)(void*, unsigned long);
    using SetAlign = void (*)(GtkWidget*, int);

    New create = symbol<New>("gtk_switch_new");
    SetActive set_active = symbol<SetActive>("gtk_switch_set_active");
    GetActive get_active = symbol<GetActive>("gtk_switch_get_active");
    Connect connect = symbol<Connect>("g_signal_connect_data");
    Disconnect disconnect = symbol<Disconnect>("g_signal_handler_disconnect");
    SetAlign set_valign = symbol<SetAlign>("gtk_widget_set_valign");

    bool ready() const { return create && set_active && get_active && connect && disconnect && set_valign; }

    template <typename Function>
    static Function symbol(const char* name) {
        return reinterpret_cast<Function>(dlsym(RTLD_DEFAULT, name));
    }
};

const GtkSwitchApi& gtk_switch() {
    static const GtkSwitchApi api;
    return api;
}

// Sets markup on the label inside a GTK button. wxGTK applies markup only to a button whose
// child is its label, but a button with an image keeps the label inside a box beside it.
bool set_button_markup(GtkWidget* button, const wxString& markup) {
    struct List {
        void* data;
        List* next;
        List* prev;
    };
    using Type = unsigned long (*)();
    using IsA = int (*)(void*, unsigned long);
    using Children = List* (*)(GtkWidget*);
    using Free = void (*)(List*);
    using SetMarkup = void (*)(GtkWidget*, const char*);
    using Justify = void (*)(GtkWidget*, int);
    static const auto label_type = GtkSwitchApi::symbol<Type>("gtk_label_get_type");
    static const auto container_type = GtkSwitchApi::symbol<Type>("gtk_container_get_type");
    static const auto is_a = GtkSwitchApi::symbol<IsA>("g_type_check_instance_is_a");
    static const auto children = GtkSwitchApi::symbol<Children>("gtk_container_get_children");
    static const auto free_list = GtkSwitchApi::symbol<Free>("g_list_free");
    static const auto set_markup = GtkSwitchApi::symbol<SetMarkup>("gtk_label_set_markup");
    static const auto justify = GtkSwitchApi::symbol<Justify>("gtk_label_set_justify");
    if (!button || !label_type || !container_type || !is_a || !children || !free_list || !set_markup || !justify) {
        return false;
    }
    const auto find = [&](auto& self, GtkWidget* widget) -> GtkWidget* {
        if (is_a(widget, label_type())) return widget;
        if (!is_a(widget, container_type())) return nullptr;
        auto* list = children(widget);
        GtkWidget* found = nullptr;
        for (auto* item = list; item && !found; item = item->next)
            found = self(self, static_cast<GtkWidget*>(item->data));
        free_list(list);
        return found;
    };
    auto* label = find(find, button);
    if (!label) return false;
    const auto utf8 = markup.utf8_str();
    set_markup(label, utf8.data());
    constexpr int justify_center = 2; // GTK_JUSTIFY_CENTER
    justify(label, justify_center);
    return true;
}
#endif

wxString escape_markup(const wxString& text) {
    wxString escaped;
    escaped.reserve(text.size());
    for (const auto character : text) {
        switch (static_cast<wxUniChar>(character).GetValue()) {
        case '&': escaped += "&amp;"; break;
        case '<': escaped += "&lt;"; break;
        case '>': escaped += "&gt;"; break;
        case '"': escaped += "&quot;"; break;
        default: escaped += character; break;
        }
    }
    return escaped;
}

} // namespace

SwitchRow::SwitchRow(wxWindow* parent)
    : DisplayPanel(parent), title_(new PlainText(this, wxID_ANY, {})), description_(new PlainText(this, wxID_ANY, {})) {
    auto font = title_->GetFont();
    font.SetWeight(wxFONTWEIGHT_MEDIUM);
    title_->SetFont(font);
    description_->SetFont(GetFont().Scaled(0.92f));
    description_->SetForegroundColour(calm_palette().sub);
    description_->Hide();
#if defined(__linux__) && defined(__WXGTK3__)
    const auto& gtk = gtk_switch();
    if (gtk.ready()) {
        auto* handle = gtk.create();
        constexpr int align_center = 3; // GTK_ALIGN_CENTER: keep the switch's own height
        gtk.set_valign(handle, align_center);
        // The switch's GTK parent destroys it with this window.
        auto* native = new wxNativeWindow(this, wxID_ANY, handle);
        handler_ = gtk.connect(handle, "notify::active", reinterpret_cast<void (*)()>(&SwitchRow::notify_active), this,
                               nullptr, 0);
        control_ = native;
    }
#endif
    if (!control_) {
        auto* box = new wxCheckBox(this, wxID_ANY, {});
        box->Bind(wxEVT_CHECKBOX, [this, box](wxCommandEvent&) { toggled(box->GetValue()); });
        control_ = box;
    }
    auto* text = new wxBoxSizer(wxVERTICAL);
    text->Add(title_, 0, wxEXPAND);
    text->Add(description_, 0, wxEXPAND | wxTOP, FromDIP(1));
    auto* row = new wxBoxSizer(wxHORIZONTAL);
    row->Add(text, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(16));
    row->Add(control_, 0, wxALIGN_CENTER_VERTICAL);
    SetSizer(row);
    for (auto* label : {title_, description_}) {
        label->Bind(wxEVT_LEFT_UP, [this](wxMouseEvent& event) {
            if (control_->IsEnabled()) {
                set_native(!on_);
                toggled(!on_);
            }
            event.Skip();
        });
    }
}

SwitchRow::~SwitchRow() {
#if defined(__linux__) && defined(__WXGTK3__)
    if (handler_) gtk_switch().disconnect(control_->GetHandle(), handler_);
#endif
}

#if defined(__linux__) && defined(__WXGTK3__)
void SwitchRow::notify_active(void* gtk_switch_widget, void*, void* data) {
    auto* row = static_cast<SwitchRow*>(data);
    if (row->updating_) return;
    row->toggled(gtk_switch().get_active(static_cast<GtkWidget*>(gtk_switch_widget)) != 0);
}
#endif

void SwitchRow::set_native(bool on) {
    updating_ = true;
#if defined(__linux__) && defined(__WXGTK3__)
    if (handler_) gtk_switch().set_active(control_->GetHandle(), on ? 1 : 0);
#endif
    if (auto* box = wxDynamicCast(control_, wxCheckBox)) box->SetValue(on);
    updating_ = false;
}

void SwitchRow::toggled(bool on) {
    if (on == on_) return;
    on_ = on;
    if (on_toggle_) on_toggle_(on);
}

bool SwitchRow::update(const wxString& label, const wxString& description, bool on, bool enabled) {
    bool changed = false;
    if (title_->GetLabelText() != label) {
        title_->SetLabelText(label);
#if defined(__linux__) && defined(__WXGTK3__)
        set_gtk_accessible_name(control_->GetHandle(), label);
#endif
        changed = true;
    }
    if (description_->GetLabelText() != description) {
        description_->SetLabelText(description);
        description_->Show(!description.empty());
#if defined(__linux__) && defined(__WXGTK3__)
        set_gtk_accessible_description(control_->GetHandle(), description);
#endif
        changed = true;
    }
    if (on != on_) {
        on_ = on;
        set_native(on);
        changed = true;
    }
    if (control_->IsThisEnabled() != enabled) {
        control_->Enable(enabled);
        title_->Enable(enabled);
        description_->Enable(enabled);
        changed = true;
    }
    if (changed) {
        InvalidateBestSize();
        Layout();
    }
    return changed;
}

ToggleTile::ToggleTile(wxWindow* parent, bool card) : wxToggleButton(parent, wxID_ANY, " ") {
    spec_.card = card;
    style_tile(*this, card);
    if (card) SetMinSize({FromDIP(150), -1});
}

bool ToggleTile::update(const TileSpec& spec, ImageRegistry& images) {
    // A single choice ignores a click that would clear it, so the button may need pressing again.
    if (updated_ && spec == spec_ && GetValue() == spec.on) return false;
    const bool redraw_art = !updated_ || spec.art != spec_.art || spec.art_source != spec_.art_source
        || spec.art_detail != spec_.art_detail || spec.on != spec_.on;
    if (redraw_art) {
        wxBitmapBundle art;
        bool missing_icon = false;
        if (spec.art == "icon") {
            const auto& palette = calm_palette();
            const int size = spec.card ? 28 : 16;
            auto resolved =
                resolve_icon(spec.art_source, spec.art_detail, size, spec.on ? palette.accent_ink : palette.ink);
            art = std::move(resolved.art);
            missing_icon = !resolved.found;
        } else if (spec.art == "image") {
            const auto bitmap =
                images.cover(spec.art_source.utf8_string(), *this, spec.card ? 120 : 16, spec.card ? 68 : 16);
            if (bitmap.IsOk()) art = wxBitmapBundle(bitmap);
        }
        unavailable_ = missing_icon || (!spec.art.empty() && !art.IsOk());
        if (art.IsOk()) {
            SetBitmap(art);
            SetBitmapPosition(spec.card ? wxTOP : wxLEFT);
        } else if (GetBitmap().IsOk()) {
            SetBitmap(wxBitmapBundle{});
        }
    }
    // wxGTK rebuilds a button's label when its image changes, so the label goes on last.
    if (redraw_art || spec.title != spec_.title || spec.subtitle != spec_.subtitle) {
        if (spec.card) {
            // The plain text stays the label, for GetLabelText and platforms without markup.
            SetLabelText(spec.subtitle.empty() ? spec.title : spec.title + "\n" + spec.subtitle);
#if defined(__linux__) && defined(__WXGTK3__)
            auto markup = "<b>" + escape_markup(spec.title) + "</b>";
            if (!spec.subtitle.empty())
                markup += "\n<span size=\"smaller\" alpha=\"72%\">" + escape_markup(spec.subtitle) + "</span>";
            set_button_markup(GetHandle(), markup);
#endif
        } else {
            SetLabelText(spec.title);
        }
        SetToolTip(spec.card || spec.subtitle.empty() ? wxString{} : spec.subtitle);
    }
    if (GetValue() != spec.on) SetValue(spec.on);
    if (IsThisEnabled() != spec.enabled) Enable(spec.enabled);
    spec_ = spec;
    updated_ = true;
    InvalidateBestSize();
    return true;
}

} // namespace openui::wx::detail
