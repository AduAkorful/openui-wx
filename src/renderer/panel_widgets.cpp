// Creating and removing the native widget for each projected node.

#include "renderer_panel_impl.hpp"
#include "controls/display_panel.hpp"
#include "controls/plain_text.hpp"
#include "theme/elevation.hpp"

namespace openui::wx {

void RendererPanel::Impl::remove(Widget& widget) {
    if (widget.book_owner) {
        const auto page = widget.book_owner->FindPage(widget.window);
        if (page != wxNOT_FOUND) widget.book_owner->RemovePage(page);
    } else {
        widget.owner->Detach(widget.window);
    }
    widget.window->Hide();
    const wxWeakRef<wxWindow> removed(widget.window);
    panel_.CallAfter([removed] {
        if (removed) removed->Destroy();
    });
}

void RendererPanel::Impl::clear_widgets() {
    for (auto it = order_.rbegin(); it != order_.rend(); ++it) {
        remove(widgets_.at(*it));
    }
    order_.clear();
    widgets_.clear();
    grid_rows_.clear();
    started_ = false;
    viewport_->Scroll(0, 0);
    viewport_->FitInside();
    panel_.Layout();
}

Widget RendererPanel::Impl::create(wxWindow* parent, wxSizer* owner, wxNotebook* book_owner,
              NodeView node, const std::string& key) {
    Widget widget;
    widget.kind = node.kind;
    widget.owner = owner;
    widget.book_owner = book_owner;
    const auto text = display_text(node.text);
    const std::weak_ptr<int> lifetime = lifetime_;
    const auto choose = [this, key, lifetime](auto* source) {
        if (lifetime.expired() || !is_current(key, source)) return;
        const auto index = source->GetSelection();
        const auto selection = index <= 0 ? no_parent : static_cast<std::size_t>(index - 1);
        select(key, selection);
    };

    switch (node.kind) {
    case NodeKind::column:
    case NodeKind::row:
    case NodeKind::page: {
        auto* container = new detail::FlexPanel(parent);
        auto* outer = new wxBoxSizer(wxVERTICAL);
        if (node.kind != NodeKind::page) {
            widget.heading = new detail::PlainText(container, wxID_ANY, {});
            // Upstream's FormControl spaces its label, input and hint by space-s.
            outer->Add(widget.heading, 0, wxEXPAND | wxBOTTOM, container->FromDIP(8));
            widget.footer = new detail::PlainText(container, wxID_ANY, {});
            // Upstream's hint is body-sm text in the secondary colour.
            widget.footer->SetFont(widget.footer->GetFont().Scaled(0.875f));
        }
        const auto orientation = node.kind == NodeKind::row ? wxHORIZONTAL : wxVERTICAL;
        // Wrapping is chosen at creation; the runtime gives a wrapping container its own key.
        if (node.kind != NodeKind::page && detail::FlexSpec::from(node.extent).wrap) {
            widget.children = new wxWrapSizer(orientation, wxREMOVE_LEADING_SPACES);
        } else {
            widget.children = new detail::FlexBoxSizer(orientation);
        }
        outer->Add(widget.children, 1, wxEXPAND);
        if (widget.footer) {
            auto* footer = new wxBoxSizer(wxHORIZONTAL);
            footer->Add(widget.footer, 1, wxALIGN_CENTER_VERTICAL);
            outer->Add(footer, 0, wxEXPAND | wxTOP, container->FromDIP(8));
        }
        container->SetSizer(outer);
        widget.window = container;
        break;
    }
    case NodeKind::label: {
        const auto component = detail::copy(node.component);
        if (node.flags & detail::markdown_label) {
            // TextContent reads GitHub Flavored Markdown with line breaks, as upstream's
            // TextContentWrapper adds remark-gfm and remark-breaks.
            auto* text = new detail::MarkdownView(parent, {.gfm = true, .breaks = true});
            text->set_on_link([this, key, text, lifetime](const std::string& url) {
                if (!lifetime.expired() && is_current(key, text)) follow_link(key, url);
            });
            widget.window = text;
        } else if (component == "Text" || component == "BoldText") {
            auto* lines = new detail::TextLines(parent);
            lines->set_on_link([this, key, lines, lifetime](const std::string& url) {
                if (!lifetime.expired() && is_current(key, lines)) follow_link(key, url);
            });
            widget.window = lines;
        } else if (component == "Callout" || component == "TextCallout") {
            widget.window = new detail::TextBlock(parent, detail::BlockKind::callout);
        } else if (component == "StepsItem") {
            widget.window = new detail::TextBlock(parent, detail::BlockKind::step);
        } else if (component == "CardHeader") {
            widget.window = new detail::TextBlock(parent, detail::BlockKind::header);
        } else if (component == "InlineHeader") {
            widget.window = new detail::TextBlock(parent, detail::BlockKind::inline_header);
        } else if (component == "Tag" || component == "TagBlock") {
            widget.window = new detail::TagStrip(parent);
        } else {
            widget.window = new detail::PlainText(parent, wxID_ANY, {});
        }
        break;
    }
    case NodeKind::native: {
        const auto component = detail::copy(node.component);
        const auto definition = std::find_if(registry_.begin(), registry_.end(),
            [&component](const auto& entry) { return component == entry.name; });
        auto* mount = new detail::DisplayPanel(parent);
        auto* layout = new wxBoxSizer(wxVERTICAL);
        mount->SetSizer(layout);
        widget.window = mount;
        if (definition != registry_.end()) {
            widget.native = &*definition;
            try {
                widget.native_child = definition->create(mount);
            } catch (...) {
                // The mount owns any children allocated before the factory failed.
            }
        }
        if (!widget.native_child || widget.native_child->GetParent() != mount
            || mount->GetChildren().GetCount() != 1) {
            mount->DestroyChildren();
            widget.native_failed = true;
            widget.native_child = new detail::PlainText(mount, wxID_ANY, "Custom component unavailable");
        }
        layout->Add(widget.native_child.get(), 1, wxEXPAND);
        break;
    }
    case NodeKind::input: {
        auto style = node.flags & detail::multiline ? wxTE_MULTILINE : 0;
        // Password text is masked natively and excluded from text_input(), so the
        // edit observer, focus lookup and replay never see it.
        if (node.flags & detail::password) style |= wxTE_PASSWORD;
        auto* input = new wxTextCtrl(parent, wxID_ANY, text, wxDefaultPosition, wxDefaultSize, style);
        // GTK implements a native single-line length property. Other
        // controls are also bounded by the event adapter.
        if (!(style & wxTE_MULTILINE)) input->SetMaxLength(max_input_length);
        if (replay_) input->SetEditable(false);
        detail::style_input(*input);
        // Upstream checks a text field's rules as it loses focus. Focus also moves while the
        // panel updates, so the check waits until the update is done.
        if (!replay_) {
            input->Bind(wxEVT_KILL_FOCUS, [this, key, input, lifetime](wxFocusEvent& event) {
                event.Skip();
                panel_.CallAfter([this, key, input, lifetime] {
                    if (!lifetime.expired() && is_current(key, input)) blur(key);
                });
            });
        }
        input->Bind(wxEVT_TEXT, [this, key, input, lifetime](wxCommandEvent&) {
            if (lifetime.expired() || !is_current(key, input)) return;
            const auto original = input->GetValue();
            const auto value = original.Left(max_input_length).utf8_string();
            if (edit(key, value) == UpdateResult::applied && text_edit_handler_ && text_input(key)) {
                const auto handler = text_edit_handler_;
                handler(key, value);
            }
        });
        widget.window = input;
        break;
    }
    case NodeKind::button: {
        // wxGTK gives a button without a label its image only when it is created with one,
        // so an IconButton starts with a clear bitmap until its icon is resolved.
        wxButton* button = nullptr;
        if (node.flags & detail::icon_button) {
            wxImage clear(16, 16);
            clear.InitAlpha();
            std::fill_n(clear.GetAlpha(), 16 * 16, 0);
            button = new wxBitmapButton(parent, wxID_ANY, wxBitmap(clear));
        } else {
            button = new wxButton(parent, wxID_ANY, {});
        }
        button->Bind(wxEVT_BUTTON, [this, key, button, lifetime](wxCommandEvent&) {
            if (!lifetime.expired() && is_current(key, button) && button->IsEnabled()) click(key);
        });
        widget.window = button;
        break;
    }
    case NodeKind::choice: {
        auto* choice = new wxChoice(parent, wxID_ANY);
        choice->Bind(wxEVT_CHOICE, [choose, choice](wxCommandEvent&) { choose(choice); });
        widget.window = choice;
        break;
    }
    case NodeKind::radio: {
        auto* radio = new detail::RadioGroupControl(parent);
        radio->set_on_select([this, key, radio, lifetime](int index) {
            if (!lifetime.expired() && is_current(key, radio)) select(key, static_cast<std::size_t>(index));
        });
        widget.window = radio;
        break;
    }
    case NodeKind::check: {
        auto* row = new detail::CheckRow(parent);
        row->set_on_toggle([this, key, row, lifetime](bool checked) {
            if (!lifetime.expired() && is_current(key, row)) select(key, checked ? 1 : 0);
        });
        widget.window = row;
        break;
    }
    case NodeKind::switch_item: {
        auto* row = new detail::SwitchRow(parent);
        row->set_on_toggle([this, key, row, lifetime](bool on) {
            if (!lifetime.expired() && is_current(key, row)) select(key, on ? 1 : 0);
        });
        widget.window = row;
        break;
    }
    case NodeKind::chip:
    case NodeKind::option_card: {
        auto* tile = new detail::ToggleTile(parent, node.kind == NodeKind::option_card);
        tile->Bind(wxEVT_TOGGLEBUTTON, [this, key, tile, lifetime](wxCommandEvent&) {
            if (!lifetime.expired() && is_current(key, tile)) select(key, tile->GetValue() ? 1 : 0);
        });
        widget.window = tile;
        break;
    }
    case NodeKind::separator:
        widget.window = new wxStaticLine(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                         node.flags & detail::vertical_line ? wxLI_VERTICAL : wxLI_HORIZONTAL);
        break;
    case NodeKind::table: {
        auto* table = new wxDataViewListCtrl(parent, wxID_ANY);
        table->SetMinSize({panel_.FromDIP(200), panel_.FromDIP(150)});
        widget.window = table;
        break;
    }
    case NodeKind::table_grid: {
        // Component cells are real controls, laid out row by row like upstream's table.
        auto* grid = new detail::TableGrid(parent);
        grid->set_on_reveal([this, key, grid, lifetime] {
            if (!lifetime.expired() && is_current(key, grid)) reveal_rows(key);
        });
        widget.window = grid;
        // Cells go to the band that holds their row; see `refresh`.
        widget.children = grid->GetSizer();
        break;
    }
    case NodeKind::notebook:
        widget.notebook = new wxNotebook(parent, wxID_ANY);
        widget.window = widget.notebook;
        break;
    case NodeKind::chart:
        widget.window = new detail::Chart(parent);
        break;
    case NodeKind::slider: {
        auto* slider = new detail::MarkedSlider(parent, node.aux, node.extent);
        slider->Bind(wxEVT_SLIDER, [this, key, slider, lifetime](wxCommandEvent&) {
            if (!lifetime.expired() && is_current(key, slider)) select(key, slider->GetValue());
        });
        widget.window = slider;
        break;
    }
    case NodeKind::slider_range: {
        auto* slider = new detail::RangeSlider(parent);
        slider->set_on_change([this, key, slider, lifetime](int low, int high) {
            if (!lifetime.expired() && is_current(key, slider)) select_range(key, low, high);
        });
        widget.window = slider;
        break;
    }
    case NodeKind::date: {
        auto* date = new wxDatePickerCtrl(parent, wxID_ANY, wxDefaultDateTime,
                                           wxDefaultPosition, wxDefaultSize, wxDP_DROPDOWN | wxDP_ALLOWNONE);
        date->Bind(wxEVT_DATE_CHANGED, [this, key, date, lifetime](wxDateEvent&) {
            if (lifetime.expired() || !is_current(key, date)) return;
            const auto value = date->GetValue();
            edit(key, value.IsValid() ? value.FormatISODate().utf8_string() : std::string{});
        });
        widget.window = date;
        break;
    }
    case NodeKind::accordion_page: {
        auto* page = new wxCollapsiblePane(parent, wxID_ANY, text, wxDefaultPosition, wxDefaultSize,
                                            wxCP_NO_TLW_RESIZE);
        auto* pane = page->GetPane();
        widget.child_parent = pane;
        widget.children = new wxBoxSizer(wxVERTICAL);
        pane->SetSizer(widget.children);
        // The section sits on the page around it, and its cards' shadows show over it, as a
        // tab's page does.
        pane->SetBackgroundColour(parent->GetBackgroundColour());
        detail::paint_outside_beneath(*pane);
        pane->Bind(wxEVT_SYS_COLOUR_CHANGED, [pane, page](wxSysColourChangedEvent& event) {
            pane->SetBackgroundColour(page->GetParent()->GetBackgroundColour());
            pane->Refresh();
            event.Skip();
        });
        page->Bind(wxEVT_COLLAPSIBLEPANE_CHANGED, [this, key, page, lifetime](wxCollapsiblePaneEvent& event) {
            if (!lifetime.expired() && is_current(key, page)) {
                viewport_->FitInside();
                viewport_->Layout();
            }
            event.Skip();
        });
        widget.window = page;
        break;
    }
    case NodeKind::card_block: {
        auto* block = new detail::CardBlockControl(parent);
        widget.window = block;
        widget.child_parent = block->viewport();
        widget.children = block->items();
        break;
    }
    case NodeKind::date_range: {
        auto* range = new detail::DateRangeControl(parent);
        range->set_on_change([this, key, range, lifetime](const std::string& value) {
            if (!lifetime.expired() && is_current(key, range)) edit(key, value);
        });
        widget.window = range;
        break;
    }
    case NodeKind::editable_table: {
        auto* table = new detail::EditableTableControl(parent);
        table->set_on_save([this, key, table, lifetime](const std::string& json) {
            if (!lifetime.expired() && is_current(key, table)) save_table(key, json);
        });
        widget.window = table;
        break;
    }
    case NodeKind::modal: {
        // The dialog covers the whole panel, whose relayout requests its content reaches.
        auto* modal = new detail::ModalControl(parent, panel_);
        widget.window = modal;
        widget.child_parent = modal->content();
        widget.children = modal->children();
        modal->set_on_close([this, key, modal, lifetime] {
            if (lifetime.expired()) return;
            // Replay and inactive sessions close locally without writing state.
            if (is_current(key, modal)) {
                select(key, 0);
            } else {
                update_backdrop();
            }
        });
        break;
    }
    case NodeKind::card_item: {
        auto* card = new detail::CardItemControl(parent, detail::card_look(detail::copy(node.component)),
                                                 node.flags & detail::card_action, node.flags & detail::card_tint);
        widget.window = card;
        widget.children = card->contents();
        card->set_on_click([this, key, card, lifetime] {
            if (!lifetime.expired() && is_current(key, card)) click(key);
        });
        break;
    }
    case NodeKind::entity_list: {
        auto* list = new detail::EntityListControl(parent);
        list->set_on_link([this, key, list, lifetime](const std::string& url) {
            if (!lifetime.expired() && is_current(key, list)) follow_link(key, url);
        });
        widget.window = list;
        break;
    }
    case NodeKind::list_item: {
        auto* item = new detail::ListItemControl(parent);
        item->set_on_click([this, key, item, lifetime] {
            if (!lifetime.expired() && is_current(key, item)) click(key);
        });
        widget.window = item;
        break;
    }
    case NodeKind::metric:
        widget.window = new detail::MetricControl(parent, node.flags & detail::metric_inline);
        break;
    case NodeKind::media: {
        auto* media = new detail::MediaControl(parent);
        media->set_on_link([this, key, media, lifetime](const std::string& url) {
            if (!lifetime.expired() && is_current(key, media)) follow_link(key, url);
        });
        widget.window = media;
        break;
    }
    case NodeKind::gallery:
        widget.window = new detail::GalleryControl(parent);
        break;
    case NodeKind::markdown: {
        auto* markdown = new detail::MarkdownView(parent, {});
        markdown->set_on_link([this, key, markdown, lifetime](const std::string& url) {
            if (!lifetime.expired() && is_current(key, markdown)) follow_link(key, url);
        });
        widget.window = markdown;
        break;
    }
    case NodeKind::code: {
        // Upstream's CodeBlock is always drawn in vscDarkPlus, whatever the page's theme.
        widget.window = new detail::CodeView(parent, true);
        break;
    }
    }
    if (replay_ && (node.kind == NodeKind::button || node.kind == NodeKind::choice ||
                   node.kind == NodeKind::radio || node.kind == NodeKind::check ||
                   node.kind == NodeKind::switch_item || node.kind == NodeKind::chip ||
                   node.kind == NodeKind::option_card ||
                   node.kind == NodeKind::slider || node.kind == NodeKind::slider_range || node.kind == NodeKind::date ||
                   node.kind == NodeKind::date_range)) {
        widget.window->Disable();
    }
    // Content inside a clickable row or card passes its clicks and hover to it.
    for (auto* ancestor = parent; ancestor && ancestor != &panel_; ancestor = ancestor->GetParent()) {
        if (auto* surface = dynamic_cast<detail::ClickSurface*>(ancestor)) surface->adopt(*widget.window);
    }
    const auto statement = display_text(node.statement);
    if (!statement.empty()) {
        auto* named = widget.native_child ? widget.native_child.get() : widget.window;
        named->SetName("openui:" + statement);
    } else if (node.kind == NodeKind::choice || node.kind == NodeKind::radio) {
        widget.window->SetName(text);
    }
    return widget;
}

bool RendererPanel::Impl::is_current(const std::string& key, const wxWindow* window) const {
    const auto found = widgets_.find(key);
    return active_ && !applying_ && !replay_ && found != widgets_.end() && found->second.window == window;
}

wxArrayString RendererPanel::Impl::choices(const detail::NativeRows& data, const wxString& placeholder) {
    wxArrayString options;
    options.Add(placeholder.empty() ? wxString("No selection") : placeholder);
    for (const auto& row : data) options.Add(row.front().text);
    return options;
}

detail::NativeRows RendererPanel::Impl::read_data(std::size_t index, std::size_t rows) const {
    detail::NativeRows data;
    data.reserve(rows);
    for (std::size_t row = 0; row < rows; ++row) {
        auto& values = data.emplace_back();
        const auto count = detail::ouwx_runtime_columns(runtime_.get(), index, row);
        values.reserve(count);
        for (std::size_t column = 0; column < count; ++column) {
            const auto cell = detail::ouwx_runtime_cell(runtime_.get(), index, row, column);
            values.push_back({display_text(cell.text),
                              std::isfinite(cell.number) ? std::optional{cell.number} : std::nullopt});
        }
    }
    return data;
}

} // namespace openui::wx
