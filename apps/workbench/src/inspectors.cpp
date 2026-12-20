// Source, component tree and renderer profile inspectors.
#include "workbench_frame.hpp"

namespace openui::workbench {

void Workbench::make_inspectors(wxNotebook& tabs) {
    auto* source_page = new wxPanel(&tabs);
    auto* source_layout = new wxBoxSizer(wxVERTICAL);
    source_ = readonly_text(source_page, "received-source", wxTE_DONTWRAP);
    auto font = source_->GetFont();
    font.SetFamily(wxFONTFAMILY_TELETYPE);
    source_->SetFont(font);
    source_layout->Add(source_, 1, wxEXPAND | wxALL, FromDIP(6));
    source_layout->Add(new wxStaticText(source_page, wxID_ANY, "Diagnostics"), 0, wxLEFT, FromDIP(6));
    diagnostics_ = readonly_text(source_page, "source-diagnostics");
    diagnostics_->SetMinSize(wxSize(-1, FromDIP(75)));
    source_layout->Add(diagnostics_, 0, wxEXPAND | wxALL, FromDIP(6));
    source_page->SetSizer(source_layout);
    tabs.AddPage(source_page, "Source");

    auto* tree_page = new wxPanel(&tabs);
    auto* tree_layout = new wxBoxSizer(wxVERTICAL);
    tree_ = new wxTreeCtrl(tree_page, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                           wxTR_DEFAULT_STYLE | wxTR_HIDE_ROOT | wxTR_SINGLE);
    tree_->SetName("component-tree");
    tree_layout->Add(tree_, 1, wxEXPAND | wxALL, FromDIP(6));
    details_ = readonly_text(tree_page, "component-details");
    details_->SetMinSize(wxSize(-1, FromDIP(112)));
    tree_layout->Add(details_, 0, wxEXPAND | wxALL, FromDIP(6));
    tree_page->SetSizer(tree_layout);
    tree_->Bind(wxEVT_TREE_SEL_CHANGED, [this](wxTreeEvent&) { show_component(); });
    tabs.AddPage(tree_page, "Components");

    auto* state_page = new wxPanel(&tabs);
    auto* state_layout = new wxBoxSizer(wxVERTICAL);
    state_layout->Add(new wxStaticText(state_page, wxID_ANY, "Runtime store and form edits"), 0, wxALL, FromDIP(6));
    state_ = readonly_text(state_page, "runtime-state", wxTE_DONTWRAP);
    state_->SetFont(font);
    state_layout->Add(state_, 1, wxEXPAND | wxALL, FromDIP(6));
    state_page->SetSizer(state_layout);
    tabs.AddPage(state_page, "State");
}

void Workbench::make_renderer_profile_page(wxNotebook& tabs) {
    auto* page = new wxPanel(&tabs);
    auto* layout = new wxBoxSizer(wxVERTICAL);
    profile_event_ = new wxStaticText(page, wxID_ANY, {});
    layout->Add(profile_event_, 0, wxEXPAND | wxALL, FromDIP(6));

    const auto add_section = [&](const char* label, const char* name) {
        layout->Add(new wxStaticText(page, wxID_ANY, label), 0, wxLEFT | wxBOTTOM, FromDIP(6));
        auto* text = readonly_text(page, name, wxTE_DONTWRAP);
        layout->Add(text, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(6));
        return text;
    };
    captured_profile_ = add_section("Captured", "trace-captured-profile");
    replayed_profile_ = add_section("Replayed", "trace-replayed-profile");
    page->SetSizer(layout);
    tabs.AddPage(page, "Renderer");
}

void Workbench::refresh_renderer_profile() {
    const auto& events = trace_.events();
    const auto selected = trace_rows_->GetSelection();
    const bool replaying = current_mode_ == Mode::trace;
    const auto position = replaying ? trace_position_
        : selected == wxNOT_FOUND   ? events.size()
                                    : static_cast<std::size_t>(selected) + 1;
    if (position == 0 || position > events.size()) {
        profile_event_->SetLabel("Capture a session or open a replay file.");
        show_text(*captured_profile_, {});
        show_text(*replayed_profile_, {});
        return;
    }
    const auto& event = events[position - 1];
    profile_event_->SetLabel(wxString::Format("Event %zu", position) + display(" · ")
                             + display(trace_name(event.kind)));
    show_text(*captured_profile_, format_stream_metrics(event.metrics, "No captured measurement for this event."));
    show_text(*replayed_profile_,
              format_stream_metrics(replaying ? replayed_metrics_ : std::nullopt,
                                    replaying ? "No replay measurement for this event."
                                              : "Replay this event to measure it again."));
}

void Workbench::refresh_inspectors() {
    wxString diagnostic_text;
    for (const auto& diagnostic : renderer_->diagnostics()) {
        diagnostic_text += display(diagnostic.code);
        if (!diagnostic.statement.empty()) diagnostic_text += display(" · ") + display(diagnostic.statement);
        diagnostic_text += "\n";
    }
    show_text(*diagnostics_, diagnostic_text.empty() ? "No diagnostics" : diagnostic_text);

    const auto* snapshot = renderer_->inspection();
    if (!snapshot) {
        update_tree({});
        show_text(*details_, {});
        show_text(*state_, {});
        return;
    }
    if (inspected_session_ == snapshot->session && inspected_revision_ == snapshot->revision) return;
    inspected_session_ = snapshot->session;
    inspected_revision_ = snapshot->revision;
    show_text(*state_, display(snapshot->state_json));
    update_tree(snapshot->components);
    show_component();
}

const ComponentRow* Workbench::selected_row() const {
    const auto item = tree_->GetSelection();
    return item.IsOk() ? static_cast<const ComponentRow*>(tree_->GetItemData(item)) : nullptr;
}

void Workbench::update_tree(const std::vector<ComponentInspection>& components) {
    if (std::equal(tree_components_.begin(), tree_components_.end(), components.begin(), components.end(),
                   [](const auto& left, const auto& right) {
                       return left.key == right.key && left.parent == right.parent && left.type == right.type
                           && left.statement == right.statement;
                   }))
        return;

    const auto* selected = selected_row();
    const auto selected_key = selected ? tree_components_[selected->index].key : std::string{};
    std::unordered_set<std::string> collapsed;
    for (std::size_t index = 0; index < tree_items_.size(); ++index) {
        if (tree_->ItemHasChildren(tree_items_[index]) && !tree_->IsExpanded(tree_items_[index])) {
            collapsed.insert(tree_components_[index].key);
        }
    }
    tree_->Freeze();
    tree_->DeleteAllItems();
    tree_items_.clear();
    tree_components_ = components;
    const auto root = tree_->AddRoot("Rendered components");
    wxTreeItemId selection;
    for (std::size_t index = 0; index < components.size(); ++index) {
        const auto& component = components[index];
        const auto parent = component.parent ? tree_items_[*component.parent] : root;
        auto label = display(component.type);
        if (!component.statement.empty()) label += "  " + display(component.statement);
        const auto item = tree_->AppendItem(parent, label, -1, -1, new ComponentRow(index));
        tree_items_.push_back(item);
        if (component.key == selected_key) selection = item;
    }
    for (std::size_t index = 0; index < components.size(); ++index) {
        if (!collapsed.contains(components[index].key) && tree_->ItemHasChildren(tree_items_[index])) {
            tree_->Expand(tree_items_[index]);
        }
    }
    if (selection.IsOk()) tree_->SelectItem(selection);
    tree_->Thaw();
}

void Workbench::show_component() {
    const auto* snapshot = renderer_->inspection();
    const auto* row = selected_row();
    if (!snapshot || !row || row->index >= snapshot->components.size()) {
        show_text(*details_, {});
        return;
    }
    const auto& component = snapshot->components[row->index];
    show_text(*details_,
              "Type: " + display(component.type) + "\nStatement: " + display(component.statement)
                  + "\nInstance: " + display(component.key) + "\nDisplay text: " + display(component.display_text));
}

} // namespace openui::workbench
