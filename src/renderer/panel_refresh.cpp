// Reconciling the widget tree with the runtime's projection after each change.

#include "renderer_panel_impl.hpp"

namespace openui::wx {

void RendererPanel::Impl::refresh(StreamProfile* profile) {
    const auto start = profile ? ProfileClock::now() : ProfileClock::time_point{};
    const auto counts = detail::ouwx_runtime_counts(runtime_.get());
    std::vector<std::string> keys;
    keys.reserve(counts.nodes);
    std::vector<NodeView> views;
    views.reserve(counts.nodes);
    std::unordered_set<std::string> desired;
    for (std::size_t index = 0; index < counts.nodes; ++index) {
        const auto node = detail::ouwx_runtime_node(runtime_.get(), index);
        views.push_back(node);
        keys.push_back(detail::copy(node.key));
        desired.insert(keys.back());
    }

    std::unordered_map<wxNotebook*, wxWindow*> selected_pages;
    for (const auto& [key, widget] : widgets_) {
        if (widget.notebook && widget.notebook->GetSelection() != wxNOT_FOUND) {
            selected_pages.emplace(widget.notebook, widget.notebook->GetCurrentPage());
        }
    }
    const wxWeakRef<wxWindow> focus(wxWindow::FindFocus());

    for (auto it = order_.rbegin(); it != order_.rend(); ++it) {
        if (!desired.contains(*it)) {
            auto widget = widgets_.find(*it);
            remove(widget->second);
            record_change(profile, WidgetChangeKind::removed, widget->second);
            widgets_.erase(widget);
        }
    }

    std::unordered_set<std::size_t> created_now;
    // Content that lands while a stream is open marks its arrival; a whole document does not.
    const bool arriving = stream_ && stream_->status() == StreamStatus::open;
    std::unordered_map<wxSizer*, std::size_t> positions;
    std::unordered_map<wxNotebook*, std::size_t> book_positions;
    for (std::size_t index = 0; index < views.size(); ++index) {
        const auto node = views[index];
        const auto& key = keys[index];
        wxWindow* parent = viewport_;
        wxSizer* owner = layout_;
        wxNotebook* book_owner = nullptr;
        if (node.parent != no_parent) {
            const auto& parent_widget = widgets_.at(keys[node.parent]);
            parent = parent_widget.child_parent ? parent_widget.child_parent : parent_widget.window;
            owner = parent_widget.children;
            book_owner = parent_widget.notebook;
        }
        auto data = read_data(index, node.rows);
        auto it = widgets_.find(key);
        const bool created = it == widgets_.end();
        if (created) {
            it = widgets_.emplace(key, create(parent, owner, book_owner, node, key, data)).first;
            auto& widget = it->second;
            widget.instance = ++last_instance_;
            if (node.component.size <= 128) widget.component = detail::copy(node.component);
            if (node.statement.size <= 128) widget.statement = detail::copy(node.statement);
            record_change(profile, WidgetChangeKind::created, widget);
        }
        auto& widget = it->second;
        widget.index = index;
        bool changed = update(widget, node, std::move(data));
        if (created) {
            created_now.insert(index);
            // Only the outermost new block glows, so the mark shows where the stream landed.
            if (arriving && (node.parent == no_parent || !created_now.contains(node.parent))) {
                if (auto* arrives = dynamic_cast<detail::Arrives*>(widget.window)) arrives->arrive();
            }
        }
#if defined(__linux__) && defined(__WXGTK3__)
        if (node.kind == NodeKind::input) {
            auto name = display_text(node.hint);
            if (node.parent != no_parent) {
                const auto form = views[node.parent];
                if (detail::copy(form.component) == "FormControl" && form.text.size) {
                    name = display_text(form.text);
                }
            }
            if (widget.accessible_name != name) {
                auto* input = static_cast<wxTextCtrl*>(widget.window);
                if (detail::set_gtk_accessible_name(input->GetConnectWidget(), name)) {
                    widget.accessible_name = std::move(name);
                }
            }
        }
#endif
        bool moved = false;

        if (book_owner) {
            const auto position = book_positions[book_owner]++;
            const auto current = book_owner->FindPage(widget.window);
            const auto label = display_text(node.text);
            if (current == wxNOT_FOUND || static_cast<std::size_t>(current) != position) {
                if (current != wxNOT_FOUND) book_owner->RemovePage(current);
                book_owner->InsertPage(position, widget.window, label);
                moved = true;
            } else if (book_owner->GetPageText(position) != label) {
                book_owner->SetPageText(position, label);
                changed = true;
            }
        } else {
            const auto position = positions[owner]++;
            auto* item = position < owner->GetItemCount() ? owner->GetItem(position) : nullptr;
            const bool in_card_block = node.parent != no_parent && views[node.parent].kind == NodeKind::card_block;
            const bool snippet_label = node.parent != no_parent && views[node.parent].kind == NodeKind::card_item
                && (views[node.parent].flags & detail::card_snippet) && position == 0;
            int proportion = node.kind == NodeKind::notebook || snippet_label ? 1 : 0;
            // Steps run together so each connector meets the next marker.
            const bool in_steps = node.parent != no_parent && detail::copy(views[node.parent].component) == "Steps";
            int flags = wxEXPAND | (in_card_block || in_steps ? 0 : wxALL);
            int border = in_card_block || in_steps ? 0 : panel_.FromDIP(node.parent == no_parent ? 12 : 4);
            if (node.parent != no_parent && views[node.parent].kind == NodeKind::table_grid) {
                // Cells keep their natural size, so buttons and tags do not stretch to the column.
                flags = wxALIGN_CENTER_VERTICAL | wxALL;
                border = panel_.FromDIP(6);
            }
            if (node.parent != no_parent && (views[node.parent].kind == NodeKind::column
                                             || views[node.parent].kind == NodeKind::row)) {
                const auto spec = detail::FlexSpec::from(views[node.parent].extent);
                if (spec.flex) {
                    const bool horizontal = views[node.parent].kind == NodeKind::row;
                    // Gaps come from the upstream spacing tokens, split across both neighbours.
                    flags = detail::flex_child_flags(spec, horizontal) | wxALL;
                    border = panel_.FromDIP(views[node.parent].aux) / 2;
                    // Upstream cards flex to share a row.
                    if (horizontal && detail::copy(node.component) == "Card") proportion = 1;
                }
            }
            if (node.parent != no_parent && views[node.parent].kind == NodeKind::card_item) {
                // A card lays out its own slots; the slot follows the card's key in the part's.
                const auto& parent_key = keys[node.parent];
                const auto slot = std::string_view(key).substr(parent_key.size() + 1);
                auto& card = static_cast<detail::CardItemControl&>(*widgets_.at(parent_key).window);
                card.arrange(*widget.window, slot.substr(0, slot.find(':')), proportion, flags, border);
            }
            if (!item || item->GetWindow() != widget.window) {
                owner->Detach(widget.window);
                owner->Insert(position, widget.window, proportion, flags, border);
                moved = true;
            } else if (item->GetProportion() != proportion || item->GetFlag() != flags
                       || item->GetBorder() != border) {
                item->SetProportion(proportion);
                item->SetFlag(flags);
                item->SetBorder(border);
                changed = true;
            }
        }
        if (!created && changed) record_change(profile, WidgetChangeKind::updated, widget);
        if (!created && moved) record_change(profile, WidgetChangeKind::moved, widget);
    }

    for (const auto& [book, position] : book_positions) {
        if (const auto saved = selected_pages.find(book); saved != selected_pages.end()) {
            const auto page = book->FindPage(saved->second);
            if (page != wxNOT_FOUND && book->GetSelection() != page) book->ChangeSelection(page);
        }
    }
    // A control the update made unfocusable, such as a row that lost its action, stays let go.
    if (focus && wxWindow::FindFocus() != focus.get() && focus->IsShownOnScreen() && focus->IsEnabled()
        && focus->AcceptsFocus()) {
        focus->SetFocus();
    }

    order_ = std::move(keys);
    for (auto it = order_.rbegin(); it != order_.rend(); ++it) {
        auto& widget = widgets_.at(*it);
        if (widget.kind == NodeKind::card_block) {
            static_cast<detail::CardBlockControl*>(widget.window)->reflow();
        }
        widget.window->InvalidateBestSize();
    }
    panel_.InvalidateBestSize();
    panel_.Layout();
    viewport_->FitInside();
    viewport_->Layout();
    for (const auto& key : order_) {
        auto& widget = widgets_.at(key);
        if (widget.children) {
            if (widget.child_parent) widget.child_parent->Layout();
            widget.window->Layout();
        }
        if (widget.kind == NodeKind::modal) static_cast<detail::ModalControl*>(widget.window)->fit();
    }
    update_backdrop();

    if (profile) profile->reconciliation_ns = elapsed_ns(start);

    diagnostics_.clear();
    for (std::size_t i = 0; i < counts.diagnostics; ++i) {
        const auto diagnostic = detail::ouwx_runtime_diagnostic(runtime_.get(), i);
        diagnostics_.push_back({detail::copy(diagnostic.code), detail::copy(diagnostic.statement)});
    }
    for (const auto& key : order_) {
        const auto& widget = widgets_.at(key);
        if (widget.native_failed) {
            diagnostics_.push_back({"native-component-failed", detail::copy(views[widget.index].statement)});
        }
        if (widget.media_error) {
            diagnostics_.push_back({widget.media_error, detail::copy(views[widget.index].statement)});
        }
    }
    ++revision_;
    if (inspection_) {
        std::vector<ComponentInspection> components;
        components.reserve(views.size());
        for (const auto& node : views) {
            const auto parent = node.parent == no_parent ? std::nullopt : std::optional(node.parent);
            components.push_back({parent, detail::copy(node.component), detail::copy(node.key),
                                  detail::copy(node.statement), detail::copy(node.text)});
        }
        *inspection_ = {generation_, revision_, std::move(components),
                        detail::copy(detail::ouwx_runtime_state(runtime_.get()))};
    }
}

} // namespace openui::wx
