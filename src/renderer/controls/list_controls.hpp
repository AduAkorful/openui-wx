#pragma once

#include "controls/display_panel.hpp"

#include "controls/media_controls.hpp"
#include "controls/surface.hpp"

#include <functional>
#include <string>
#include <vector>

class wxBoxSizer;
class wxButton;
class wxFlexGridSizer;
class wxSizerItem;
class wxStaticText;

namespace openui::wx::detail {

class MarkdownLabel;

// Upstream's EntityList: rows of a left and a right cell, each half the width and wrapping,
// divided by hairlines.
class EntityListControl final : public DisplayPanel {
public:
    explicit EntityListControl(wxWindow* parent);
    // Each row holds its left and right inline Markdown, its kind (header, body or footer)
    // and its right cell's variant.
    bool update(const NativeRows& rows, bool small);
    void set_on_link(std::function<void(const std::string&)> on_link) { on_link_ = std::move(on_link); }

private:
    struct Row {
        wxBoxSizer* cells;
        MarkdownLabel* left;
        MarkdownLabel* right;
    };
    void paint();

    wxFont body_;
    wxBoxSizer* layout_;
    std::vector<Row> cells_;
    NativeRows rows_;
    bool small_ = false;
    std::function<void(const std::string&)> on_link_;
};

struct ListItemSpec {
    wxString title;
    wxString subtitle;
    std::string source;
    wxString alt;
    wxString action_label;
    int ordinal = 0;
    int count = 0;
    bool image = false;
    bool small = false;
    bool action = false;
    bool enabled = false;
    // Whether any item of the list has a subtitle, which sizes every indicator alike.
    bool list_subtitles = false;
    bool operator==(const ListItemSpec&) const = default;
};

// Upstream's ListItem: a number or picture in a rounded indicator beside the title and
// subtitle. With an action the whole row is one button, ending in the action label and a
// chevron, and rows are divided by hairlines.
class ListItemControl final : public ClickSurface {
public:
    explicit ListItemControl(wxWindow* parent);
    bool update(const ListItemSpec& spec, ImageRegistry& images);
    bool unavailable() const { return spec_ && spec_->image && !picture_.IsOk(); }

protected:
    void paint(wxGraphicsContext& gc, const CalmPalette& palette) override;

private:
    bool separated() const;

    wxBoxSizer* row_;
    wxSizerItem* indicator_;
    wxSizerItem* action_;
    wxSizerItem* divider_;
    wxSizerItem* gap_;
    wxSizerItem* text_;
    wxStaticText* title_;
    wxStaticText* subtitle_;
    wxBitmap picture_;
    std::optional<ListItemSpec> spec_;
};

// Upstream's MetricIndicatorWithStrikethrough and MetricIndicatorInline.
class MetricControl final : public DisplayPanel {
public:
    MetricControl(wxWindow* parent, bool inline_metric);
    bool update(const wxString& value, const wxString& subtext, const NativeRows& data);

private:
    wxFont body_;
    MarkdownLabel* value_;
    MarkdownLabel* previous_;
    MarkdownLabel* trend_;
    MarkdownLabel* subtext_;
    // The row's gaps before the previous value, the trend and an inline subtext.
    std::vector<wxSizerItem*> gaps_;
    wxString value_text_;
    wxString subtext_text_;
    NativeRows data_;
    bool initialized_ = false;
};

} // namespace openui::wx::detail
