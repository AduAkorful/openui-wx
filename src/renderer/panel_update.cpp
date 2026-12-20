// Applying a node's latest projection to its existing native widget.

#include "renderer_panel_impl.hpp"

namespace openui::wx {

bool RendererPanel::Impl::update_native(Widget& widget) {
    if (!widget.native || widget.native_failed) return false;
    const auto child_is_attached = [&] {
        return widget.native_child && !widget.native_child->IsBeingDeleted()
            && widget.native_child->GetParent() == widget.window;
    };
    if (!child_is_attached()) {
        widget.native_failed = true;
        widget.window->Disable();
        return true;
    }

    std::vector<NativeValue> values;
    values.reserve(widget.native->properties.size());
    for (std::size_t i = 0; i < widget.native->properties.size(); ++i) {
        const auto value = detail::ouwx_runtime_native_value(runtime_.get(), widget.index, i);
        switch (static_cast<NativePropertyType>(value.kind)) {
        case NativePropertyType::string: values.emplace_back(detail::copy(value.text)); break;
        case NativePropertyType::number: values.emplace_back(value.number); break;
        case NativePropertyType::boolean: values.emplace_back(value.boolean); break;
        default: values.emplace_back(std::monostate{}); break;
        }
    }
    if (widget.native_values == values) return false;
    try {
        widget.native->update(*widget.native_child, values);
        if (child_is_attached()) {
            widget.window->Layout();
            widget.native_values = std::move(values);
            return true;
        }
    } catch (...) {
        // Host callback failed. Keep diagnostics local to this widget.
    }
    widget.native_failed = true;
    widget.window->Disable();
    return true;
}

// Upstream's FormControl shows its field's validation error in place of the hint, in the
// danger colour after an alert icon, and the hint again once the field is fixed.
bool RendererPanel::Impl::show_footer(Widget& widget, const wxString& error, const wxString& hint) {
    bool changed = false;
    const auto palette = detail::calm_palette();
    const auto& shown = error.empty() ? hint : error;
    const auto colour = error.empty() ? palette.sub : palette.tone("danger").ink;
    if (widget.footer->GetLabelText() != shown) {
        widget.footer->SetLabelText(shown);
        changed = true;
    }
    if (widget.footer->GetForegroundColour() != colour) {
        widget.footer->SetForegroundColour(colour);
        widget.footer->Refresh();
    }
    changed |= widget.footer->Show(!shown.empty());
    if (!error.empty() && !widget.footer_icon) {
        auto* parent = widget.footer->GetParent();
        widget.footer_icon = new wxStaticBitmap(parent, wxID_ANY, wxBitmapBundle{});
        widget.footer_icon->Hide();
        widget.footer->GetContainingSizer()->Insert(0, widget.footer_icon, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT,
                                                    parent->FromDIP(6));
#if defined(__linux__) && defined(__WXGTK3__)
        const auto& atk = detail::GtkAccessibility::get();
        atk.set_role(widget.footer_icon->GetHandle(), atk.role("redundant object"));
#endif
    }
    if (widget.footer_icon && widget.footer_icon->IsShown() != !error.empty()) {
        // Drawn as the error appears, at the text's size and in the theme's current colour.
        if (!error.empty()) {
            // Upstream draws a 14px icon beside 14px text; a line is about a fifth taller.
            const int size = widget.footer->GetCharHeight() * 4 / 5;
            widget.footer_icon->SetBitmap(detail::vector_icon("alert-circle", size, colour));
        }
        widget.footer_icon->Show(!error.empty());
        changed = true;
    }
    return changed;
}

bool RendererPanel::Impl::update(Widget& widget, NodeView node, detail::NativeRows data) {
    const auto text = display_text(node.text);
    const auto hint = display_text(node.hint);
    bool changed = false;
    switch (node.kind) {
    case NodeKind::column:
    case NodeKind::row: {
        const auto orientation = node.kind == NodeKind::row ? wxHORIZONTAL : wxVERTICAL;
        auto* children = static_cast<wxBoxSizer*>(widget.children);
        if (children->GetOrientation() != orientation) {
            children->SetOrientation(orientation);
            changed = true;
        }
        // Upstream's FormControl label ends in an asterisk when its input is required.
        const auto heading = node.flags & detail::required && !text.empty() ? text + " *" : text;
        if (widget.heading->GetLabelText() != heading) {
            widget.heading->SetLabelText(heading);
            changed = true;
        }
        changed |= widget.heading->Show(!heading.empty());
        changed |=
            show_footer(widget, data.empty() || data.front().empty() ? wxString{} : data.front().front().text, hint);
        const auto spec = detail::FlexSpec::from(node.extent);
        if (auto* flex = dynamic_cast<detail::FlexBoxSizer*>(children)) changed |= flex->set_justify(spec.justify);
        if (auto* wrap = dynamic_cast<detail::FlexWrapSizer*>(children)) changed |= wrap->set_justify(spec.justify);
        changed |= static_cast<detail::FlexPanel*>(widget.window)->set_variant(spec.variant);
        // Upstream's cards all have a 1 pixel border, transparent but for sunk cards, inside
        // which sunk cards pad all sides by space-l and clear cards only the sides.
        const int padding = spec.variant == 1 ? 1 : spec.variant == 2 || spec.variant == 3 ? panel_.FromDIP(18) + 1 : 0;
        const int sides = spec.variant == 1 || spec.variant == 2 ? wxALL : spec.variant == 3 ? wxLEFT | wxRIGHT : 0;
        if (auto* item = widget.window->GetSizer()->GetItem(widget.children)) {
            if (item->GetBorder() != padding || (item->GetFlag() & wxALL) != sides) {
                item->SetBorder(padding);
                item->SetFlag((item->GetFlag() & ~wxALL) | sides);
                changed = true;
            }
        }
#if defined(__linux__) && defined(__WXGTK3__)
        // Steps hold numbered list items; the container is their list.
        if (widget.component == "Steps") {
            const auto& atk = detail::GtkAccessibility::get();
            atk.set_role(widget.window->GetHandle(), atk.role("list"));
        }
#endif
        break;
    }
    case NodeKind::label: {
        if (auto* block = dynamic_cast<detail::TextBlock*>(widget.window)) {
            changed = block->update(text, hint, node.aux, node.extent);
            break;
        }
        if (auto* lines = dynamic_cast<detail::TextLines*>(widget.window)) {
            // The row holds upstream's size, variant, metric subtext tone and subtext variant.
            const auto cell = [&data](std::size_t index) {
                return !data.empty() && data[0].size() > index ? data[0][index].text : wxString{};
            };
            const auto tone = cell(2);
            // BoldText's highlight variants set the primary line heavy.
            auto style = detail::text_block_style(detail::text_block_size(cell(0)), node.bold);
            style.primary.numeric = cell(1) == "number";
            style.secondary.numeric = cell(3) == "number" || cell(3) == "metric";
            changed = lines->update({.primary = detail::copy(node.text),
                                     .secondary = detail::copy(node.hint),
                                     .style = style,
                                     .secondary_tone = tone == "positive" ? 1
                                         : tone == "negative"             ? -1
                                                                          : 0});
            break;
        }
        if (auto* tags = dynamic_cast<detail::TagStrip*>(widget.window)) {
            std::vector<wxString> labels;
            wxString icon;
            wxString category;
            if (data.empty()) {
                labels.push_back(text);
            } else if (detail::copy(node.component) == "Tag") {
                // A Tag's one row holds its text, then its icon's name and category.
                labels.push_back(text);
                icon = data.front().size() > 1 ? data.front()[1].text : wxString{};
                category = data.front().size() > 2 ? data.front()[2].text : wxString{};
            } else {
                for (const auto& row : data) labels.push_back(row.front().text);
            }
            changed = tags->update(labels, hint, text, node.extent, icon, category);
            break;
        }
        if (node.flags & detail::markdown_label) {
            changed =
                static_cast<detail::MarkdownView*>(widget.window)->update(detail::copy(node.text), {}, hint, node.bold);
            break;
        }
        auto* label = static_cast<wxStaticText*>(widget.window);
        const auto weight = node.bold ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL;
        if (label->GetLabelText() != text) {
            label->SetLabelText(text);
            changed = true;
        }
        auto font = label->GetFont();
        if (font.GetWeight() != weight) {
            font.SetWeight(weight);
            label->SetFont(font);
            changed = true;
        }
        break;
    }
    case NodeKind::button: {
        auto* button = static_cast<wxButton*>(widget.window);
        const bool icon_only = (node.flags & detail::icon_button) != 0;
        const bool restyled = widget.button_style != node.aux;
        if (restyled) {
            detail::style_button(*button, node.aux, icon_only);
            widget.button_style = node.aux;
            changed = true;
        }
        if (icon_only) {
            // Upstream's IconButton shows only its icon; the name is its tooltip and accessible name.
            if (button->GetToolTipText() != text) {
                button->SetToolTip(text);
#if defined(__linux__) && defined(__WXGTK3__)
                detail::set_gtk_accessible_name(button->GetHandle(), text);
#endif
                changed = true;
            }
        } else if (button->GetLabelText() != text) {
            button->SetLabelText(text);
            changed = true;
        }
        if (icon_only) {
            if (widget.data != data || restyled) {
                const auto& icon = data.front();
                const auto& palette = detail::calm_palette();
                const int variant = node.aux & 3;
                const bool destructive = (node.aux & 4) != 0;
                // The icon takes the colour the button's text would have.
                const auto colour = variant == 0 ? palette.on_accent
                    : destructive                ? palette.tone("danger").ink
                    : variant == 2               ? palette.accent_ink
                                                 : palette.ink;
                static constexpr int pixels[] = {18, 16, 14, 22};
                const int size = pixels[(node.aux >> 3) & 3];
                // As upstream, a name no icon answers to shows its category's icon instead.
                auto [bundle, found] = detail::resolve_icon(icon[0].text, icon[1].text, size, colour);
                if (bundle.IsOk()) button->SetBitmap(bundle);
                // Without art the name stays visible, so the button is never blank.
                button->SetLabelText(bundle.IsOk() ? wxString{} : text);
                widget.media_error = found ? nullptr : "icon-unavailable";
                widget.data = std::move(data);
                changed = true;
            }
            const bool enabled = !replay_ && stream_->status() == StreamStatus::finished;
            if (button->IsThisEnabled() != enabled) {
                button->Enable(enabled);
                changed = true;
            }
        }
        break;
    }
    case NodeKind::input: {
        auto* input = static_cast<wxTextCtrl*>(widget.window);
        if (input->GetHint() != hint) {
            input->SetHint(hint);
            changed = true;
        }
        if (node.flags & detail::multiline) {
            const wxSize minimum(wxDefaultCoord, node.aux * input->GetCharHeight() + input->FromDIP(12));
            if (input->GetMinSize() != minimum) {
                input->SetMinSize(minimum);
                changed = true;
            }
        }
        if (input->GetValue() != text) {
            long from = 0;
            long to = 0;
            input->GetSelection(&from, &to);
            const auto caret = input->GetInsertionPoint();
            input->ChangeValue(text);
            changed = true;
            const auto last = input->GetLastPosition();
            if (from == to) {
                input->SetInsertionPoint(std::min(caret, last));
            } else {
                input->SetSelection(std::min(from, last), std::min(to, last));
            }
        }
        break;
    }
    case NodeKind::choice: {
        auto* choice = static_cast<wxChoice*>(widget.window);
        if (widget.data != data || widget.placeholder != hint || choice->GetCount() == 0) {
            choice->Set(choices(data, hint));
            changed = true;
            widget.data = std::move(data);
            widget.placeholder = hint;
        }
        if (choice->GetSelection() != node.aux + 1) {
            choice->SetSelection(node.aux + 1);
            changed = true;
        }
        break;
    }
    case NodeKind::radio: {
        std::vector<detail::RadioOption> options;
        options.reserve(data.size());
        for (const auto& row : data) {
            options.push_back({row.front().text, row.size() > 1 ? row[1].text : wxString{}, !row.front().number});
        }
        changed = static_cast<detail::RadioGroupControl*>(widget.window)->update(options, node.aux);
        break;
    }
    case NodeKind::check:
        changed = static_cast<detail::CheckRow*>(widget.window)
                      ->update(text, hint, node.aux != 0, !replay_ && !(node.flags & detail::disabled));
        break;
    case NodeKind::switch_item:
        changed = static_cast<detail::SwitchRow*>(widget.window)
                      ->update(text, hint, node.aux != 0, !replay_ && !(node.flags & detail::disabled));
        break;
    case NodeKind::chip:
    case NodeKind::option_card: {
        detail::TileSpec spec;
        spec.card = node.kind == NodeKind::option_card;
        spec.title = text;
        spec.subtitle = hint;
        spec.on = node.aux != 0;
        spec.enabled = !replay_ && !(node.flags & detail::disabled);
        // The runtime sends one row for a tile's art: its kind, then a source and a detail.
        if (!data.empty() && data.front().size() >= 3) {
            spec.art = data.front()[0].text;
            spec.art_source = data.front()[1].text;
            spec.art_detail = data.front()[2].text;
        }
        auto* tile = static_cast<detail::ToggleTile*>(widget.window);
        changed = tile->update(spec, images_);
        widget.media_error =
            tile->unavailable() ? (spec.art == "icon" ? "icon-unavailable" : "image-unavailable") : nullptr;
        break;
    }
    case NodeKind::table:
        changed = detail::update_table(*static_cast<wxDataViewListCtrl*>(widget.window), widget.data, data);
        if (changed) widget.data = std::move(data);
        break;
    case NodeKind::chart:
        changed = static_cast<detail::Chart*>(widget.window)
                      ->update(std::move(data), text, hint, node.aux, node.flags, node.extent);
        break;
    case NodeKind::slider: {
        auto* slider = static_cast<detail::MarkedSlider*>(widget.window);
        changed = slider->update(node.extent, node.aux, (node.flags & detail::slider_discrete) != 0);
        const auto help = text + ": " + hint;
        if (slider->GetToolTipText() != help) {
            slider->SetToolTip(help);
            changed = true;
        }
        break;
    }
    case NodeKind::slider_range: {
        auto* slider = static_cast<detail::RangeSlider*>(widget.window);
        changed = slider->set_marked((node.flags & detail::slider_discrete) != 0);
        changed = slider->update(node.extent, node.aux, node.upper, text, hint) || changed;
        break;
    }
    case NodeKind::date: {
        auto* picker = static_cast<wxDatePickerCtrl*>(widget.window);
        wxDateTime desired;
        if (!text.empty() && !desired.ParseISODate(text)) desired = wxInvalidDateTime;
        const auto current = picker->GetValue();
        if (current.IsValid() != desired.IsValid() || (desired.IsValid() && current != desired)) {
            picker->SetValue(desired);
            changed = true;
        }
        break;
    }
    case NodeKind::accordion_page:
        if (widget.window->GetLabel() != text) {
            widget.window->SetLabel(text);
            changed = true;
        }
        break;
    case NodeKind::card_block:
        changed =
            static_cast<detail::CardBlockControl*>(widget.window)
                ->update((node.flags & detail::carousel_paged) != 0
                             ? detail::CardBlockKind::carousel
                             : detail::card_block_kind(detail::copy(node.component)),
                         (node.flags & detail::card_carousel) != 0, (node.flags & detail::card_fixed) == 0, node.aux);
        break;
    case NodeKind::table_grid: {
        changed = static_cast<detail::TableGrid*>(widget.window)->set_columns(node.aux);
        break;
    }
    case NodeKind::date_range: changed = static_cast<detail::DateRangeControl*>(widget.window)->update(text); break;
    case NodeKind::editable_table:
        changed = static_cast<detail::EditableTableControl*>(widget.window)->update(data, !replay_);
        break;
    case NodeKind::modal:
        changed = static_cast<detail::ModalControl*>(widget.window)
                      ->update(text, node.aux, (node.flags & detail::modal_open) != 0);
        break;
    case NodeKind::card_item: {
        detail::CardItemSpec spec;
        spec.look = detail::card_look(detail::copy(node.component));
        spec.title = text;
        spec.action = (node.flags & detail::card_action) != 0;
        // Upstream cards stay inert until the stream that made them has finished.
        spec.enabled = !replay_ && stream_->status() == StreamStatus::finished;
        spec.tinted = (node.flags & detail::card_tint) != 0;
        spec.value = spec.look != detail::CardLook::snippet || node.aux != 0;
        // The card's one data row: a snippet's tooltip text, or a picture's source and alt text.
        if (spec.look == detail::CardLook::snippet && !data.empty()) {
            for (std::size_t i = 0; i < spec.tooltip.size() && i < data.front().size(); ++i) {
                spec.tooltip[i] = data.front()[i].text;
            }
        } else if (!data.empty() && data.front().size() >= 2) {
            spec.image = data.front()[0].text.ToStdString(wxConvUTF8);
            spec.image_alt = data.front()[1].text;
        }
        auto* card = static_cast<detail::CardItemControl*>(widget.window);
        changed = card->update(spec, images_);
        widget.media_error = card->unavailable() ? "card-image-unavailable" : nullptr;
        break;
    }
    case NodeKind::entity_list:
        changed = static_cast<detail::EntityListControl*>(widget.window)->update(data, node.flags & detail::list_small);
        break;
    case NodeKind::list_item: {
        detail::ListItemSpec spec;
        spec.title = text;
        spec.subtitle = hint;
        spec.ordinal = node.aux;
        spec.image = node.flags & detail::list_image;
        spec.small = node.flags & detail::list_small;
        spec.action = node.flags & detail::list_action;
        spec.enabled = !replay_;
        spec.count = node.extent >> 1;
        spec.list_subtitles = (node.extent & 1) != 0;
        const auto& row = data.front();
        spec.source = row[0].text.utf8_string();
        spec.alt = row[1].text;
        spec.action_label = row[2].text;
        auto* item = static_cast<detail::ListItemControl*>(widget.window);
        changed = item->update(spec, images_);
        widget.media_error = item->unavailable() ? "list-image-unavailable" : nullptr;
        break;
    }
    case NodeKind::metric:
        changed = static_cast<detail::MetricControl*>(widget.window)->update(text, hint, data);
        break;
    case NodeKind::media: {
        detail::MediaSpec spec;
        spec.source = detail::copy(node.text);
        spec.alt = hint;
        spec.icon = node.flags & detail::media_icon;
        spec.horizontal = node.flags & detail::media_horizontal;
        spec.width = node.aux;
        spec.height = node.extent;
        const auto component = detail::copy(node.component);
        if (!data.empty()) {
            spec.title = data[0][0].text.utf8_string();
            spec.subtitle = data[0][1].text.utf8_string();
        }
        using detail::TypeSize;
        if (component == "IconText" || component == "ImageText") {
            if (component == "IconText") spec.badge = data.empty() ? wxString("neutral") : data[0][2].text;
            spec.avatar = component == "ImageText";
            // Upstream sets the title beside the picture at 14 pixels, heavy whether bold or
            // not; below it, at the body size, heavy when bold.
            spec.text = spec.horizontal ? detail::TextLinesStyle{{TypeSize::sm, true}, {TypeSize::sm, false}}
                                        : detail::text_block_style(TypeSize::sm, node.bold);
        } else {
            using detail::PictureLook;
            spec.look = component == "ImageTextLarge" ? PictureLook::banner
                : component == "ImageBlock"           ? PictureLook::block
                : component == "Image"                ? PictureLook::image
                                                      : PictureLook::none;
            spec.loading = spec.look != PictureLook::none && still_arriving(spec.source);
            spec.text = detail::text_block_style(TypeSize::sm, true);
        }
        auto* media = static_cast<detail::MediaControl*>(widget.window);
        changed = media->update(spec, images_);
        // A source still being streamed is not yet missing.
        widget.media_error =
            media->unavailable() && !spec.loading ? (spec.icon ? "icon-unavailable" : "image-unavailable") : nullptr;
        break;
    }
    case NodeKind::gallery: {
        auto* gallery = static_cast<detail::GalleryControl*>(widget.window);
        changed = gallery->update(data, images_);
        widget.media_error = gallery->unavailable() ? "gallery-image-unavailable" : nullptr;
        break;
    }
    case NodeKind::markdown:
        changed = static_cast<detail::MarkdownView*>(widget.window)->update(detail::copy(node.text), hint, {}, false);
        break;
    case NodeKind::code: {
        changed = static_cast<detail::CodeView*>(widget.window)->update(text, hint);
        break;
    }
    case NodeKind::native: changed = update_native(widget); break;
    case NodeKind::separator: {
#if defined(__linux__) && defined(__WXGTK3__)
        // A decorative separator is upstream's role none; ATK's nearest is a redundant object.
        const auto& atk = detail::GtkAccessibility::get();
        atk.set_role(widget.window->GetHandle(), atk.role(node.aux ? "redundant object" : "separator"));
#endif
        break;
    }
    case NodeKind::notebook:
    case NodeKind::page: break;
    }
    return changed;
}

} // namespace openui::wx
