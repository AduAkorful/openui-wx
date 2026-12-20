#include "controls/choice_items.hpp"

#include "controls/plain_text.hpp"
#include "theme/calm_theme.hpp"

#include <wx/checkbox.h>
#include <wx/radiobut.h>
#include <wx/sizer.h>

#include <algorithm>

#if defined(__linux__) && defined(__WXGTK3__)
#include "platform/gtk_accessibility.hpp"

#include <dlfcn.h>
#endif

namespace openui::wx::detail {
namespace {

#if defined(__linux__) && defined(__WXGTK3__)
template <class Function>
Function gtk(const char* name) {
    return reinterpret_cast<Function>(dlsym(RTLD_DEFAULT, name));
}

struct Allocation {
    int x;
    int y;
    int width;
    int height;
};

using SignalConnect = unsigned long (*)(void*, const char*, void (*)(), void*, void*, int);
using SignalDisconnect = void (*)(void*, unsigned long);
#endif

// A description in secondary text under a button, shown only when there is one.
wxStaticText* description_text(wxWindow& parent, const wxString& text) {
    auto* description = new PlainText(&parent, wxID_ANY, text);
    description->SetForegroundColour(calm_palette().sub);
    description->Show(!text.empty());
    return description;
}

} // namespace

void LabelAlignment::follow(wxWindow& button, const wxString& label) {
    if (offset_ < 0) offset_ = std::max(0, button.GetBestSize().x - button.GetTextExtent(label).x);
#if defined(__linux__) && defined(__WXGTK3__)
    using Child = void* (*)(void*);
    static const auto connect = gtk<SignalConnect>("g_signal_connect_data");
    static const auto child = gtk<Child>("gtk_bin_get_child");
    if (handler_ || !connect || !child) return;
    label_ = child(button.GetHandle());
    if (label_) {
        handler_ = connect(label_, "size-allocate", reinterpret_cast<void (*)()>(&LabelAlignment::allocated), this,
                           nullptr, 0);
    }
#endif
}

void LabelAlignment::release() {
#if defined(__linux__) && defined(__WXGTK3__)
    static const auto disconnect = gtk<SignalDisconnect>("g_signal_handler_disconnect");
    if (handler_ && disconnect) disconnect(label_, handler_);
#endif
    label_ = nullptr;
    handler_ = 0;
    descriptions_.clear();
}

#if defined(__linux__) && defined(__WXGTK3__)
void LabelAlignment::allocated(void* label, void* allocation, void* data) {
    using Parent = void* (*)(void*);
    using GetAllocation = void (*)(void*, Allocation*);
    static const auto parent = gtk<Parent>("gtk_widget_get_parent");
    static const auto get_allocation = gtk<GetAllocation>("gtk_widget_get_allocation");
    if (!parent || !get_allocation) return;
    Allocation button{};
    get_allocation(parent(label), &button);
    // A check or radio button has no window of its own, so both are in its parent's coordinates.
    const int offset = static_cast<const Allocation*>(allocation)->x - button.x;
    auto* self = static_cast<LabelAlignment*>(data);
    if (offset < 0 || offset == self->offset_) return;
    self->offset_ = offset;
    // Layout is running; the descriptions move once it is done.
    self->owner_.CallAfter([self] { self->align(); });
}
#endif

void LabelAlignment::align() {
    bool moved = false;
    for (auto* description : descriptions_) {
        auto* item = owner_.GetSizer() ? owner_.GetSizer()->GetItem(description, true) : nullptr;
        if (item && item->GetBorder() != offset_) {
            item->SetBorder(offset_);
            moved = true;
        }
    }
    if (moved) owner_.Layout();
}

RadioGroupControl::RadioGroupControl(wxWindow* parent) : DisplayPanel(parent) { SetSizer(new wxBoxSizer(wxVERTICAL)); }

void RadioGroupControl::rebuild(const std::vector<RadioOption>& options) {
    alignment_.release();
    GetSizer()->Clear(false);
    DestroyChildren();
    buttons_.clear();
    descriptions_.clear();
    none_ = new wxRadioButton(this, wxID_ANY, {}, wxDefaultPosition, wxDefaultSize, wxRB_GROUP);
    none_->Hide();
    for (std::size_t index = 0; index < options.size(); ++index) {
        auto* button = new wxRadioButton(this, wxID_ANY, options[index].label);
        button->Bind(wxEVT_RADIOBUTTON, [this, index](wxCommandEvent&) { pick(static_cast<int>(index)); });
        auto* description = description_text(*this, options[index].description);
        // Upstream's whole item is the button's label, so the description picks it too.
        description->Bind(wxEVT_LEFT_UP, [this, button, index](wxMouseEvent& event) {
            if (button->IsEnabled()) {
                updating_ = true;
                button->SetValue(true);
                updating_ = false;
                pick(static_cast<int>(index));
            }
            event.Skip();
        });
        alignment_.follow(*button, options[index].label);
        alignment_.add(*description);
        GetSizer()->Add(button, 0, index == 0 ? 0 : wxTOP, FromDIP(6));
        GetSizer()->Add(description, 0, wxLEFT | wxEXPAND, alignment_.offset());
#if defined(__linux__) && defined(__WXGTK3__)
        set_gtk_accessible_description(button->GetHandle(), options[index].description);
#endif
        buttons_.push_back(button);
        descriptions_.push_back(description);
    }
}

void RadioGroupControl::pick(int index) {
    if (updating_ || index == selection_) return;
    selection_ = index;
    if (on_select_) on_select_(index);
}

void RadioGroupControl::show_selection() {
    updating_ = true;
    if (selection_ >= 0 && static_cast<std::size_t>(selection_) < buttons_.size()) {
        buttons_[selection_]->SetValue(true);
    } else if (none_) {
        none_->SetValue(true);
    }
    updating_ = false;
}

bool RadioGroupControl::update(const std::vector<RadioOption>& options, int selection) {
    if (selection < -1 || selection >= static_cast<int>(options.size())) selection = -1;
    bool changed = false;
    const bool same_items = options.size() == options_.size()
        && std::equal(options.begin(), options.end(), options_.begin(), [](const auto& a, const auto& b) {
                                return a.label == b.label && a.description == b.description;
                            });
    if (!none_ || !same_items) {
        rebuild(options);
        changed = true;
    }
    for (std::size_t index = 0; index < options.size(); ++index) {
        if (buttons_[index]->IsThisEnabled() != options[index].enabled) {
            buttons_[index]->Enable(options[index].enabled);
            descriptions_[index]->Enable(options[index].enabled);
            changed = true;
        }
    }
    options_ = options;
    if (changed || selection != selection_) {
        selection_ = selection;
        show_selection();
        changed = true;
    }
    if (changed) {
        InvalidateBestSize();
        Layout();
    }
    return changed;
}

CheckRow::CheckRow(wxWindow* parent)
    : DisplayPanel(parent), box_(new wxCheckBox(this, wxID_ANY, {})), description_(description_text(*this, {})) {
    box_->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
        if (on_toggle_) on_toggle_(box_->GetValue());
    });
    // Upstream's whole item is the box's label, so the description toggles it too.
    description_->Bind(wxEVT_LEFT_UP, [this](wxMouseEvent& event) {
        if (box_->IsEnabled()) {
            box_->SetValue(!box_->GetValue());
            if (on_toggle_) on_toggle_(box_->GetValue());
        }
        event.Skip();
    });
    alignment_.add(*description_);
    auto* column = new wxBoxSizer(wxVERTICAL);
    column->Add(box_, 0);
    column->Add(description_, 0, wxLEFT | wxEXPAND, 0);
    SetSizer(column);
}

bool CheckRow::update(const wxString& label, const wxString& description, bool checked, bool enabled) {
    bool changed = false;
    if (box_->GetLabelText() != label) {
        box_->SetLabelText(label);
        alignment_.follow(*box_, label);
        if (auto* item = GetSizer()->GetItem(description_); item && item->GetBorder() != alignment_.offset()) {
            item->SetBorder(alignment_.offset());
        }
        changed = true;
    }
    if (description_->GetLabelText() != description) {
        description_->SetLabelText(description);
        description_->Show(!description.empty());
#if defined(__linux__) && defined(__WXGTK3__)
        set_gtk_accessible_description(box_->GetHandle(), description);
#endif
        changed = true;
    }
    if (box_->GetValue() != checked) {
        box_->SetValue(checked);
        changed = true;
    }
    if (box_->IsThisEnabled() != enabled) {
        box_->Enable(enabled);
        description_->Enable(enabled);
        changed = true;
    }
    if (changed) {
        InvalidateBestSize();
        Layout();
    }
    return changed;
}

} // namespace openui::wx::detail
