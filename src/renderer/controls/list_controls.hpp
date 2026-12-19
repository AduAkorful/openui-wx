#pragma once

#include "controls/media_controls.hpp"

class wxBoxSizer;
class wxButton;
class wxFlexGridSizer;
class wxStaticText;

namespace openui::wx::detail {

class EntityListControl final : public wxPanel {
public:
    explicit EntityListControl(wxWindow* parent);
    bool update(const NativeRows& rows, bool small);

private:
    struct Row {
        wxStaticText* left;
        wxStaticText* right;
    };
    wxFlexGridSizer* layout_;
    std::vector<Row> cells_;
    NativeRows rows_;
    bool small_ = false;
};

struct ListItemSpec {
    wxString title;
    wxString subtitle;
    std::string source;
    wxString alt;
    wxString action_label;
    int ordinal = 0;
    bool image = false;
    bool small = false;
    bool action = false;
    bool enabled = false;
    bool operator==(const ListItemSpec&) const = default;
};

class ListItemControl final : public wxPanel {
public:
    explicit ListItemControl(wxWindow* parent);
    bool update(const ListItemSpec& spec, ImageRegistry& images);
    wxButton* action_button() const { return action_; }
    bool unavailable() const { return spec_ && spec_->image && media_->unavailable(); }

private:
    wxBoxSizer* layout_;
    wxStaticText* ordinal_;
    MediaControl* media_;
    wxStaticText* title_;
    wxStaticText* subtitle_;
    wxButton* action_;
    std::optional<ListItemSpec> spec_;
};

class MetricControl final : public wxPanel {
public:
    MetricControl(wxWindow* parent, bool inline_metric);
    bool update(const wxString& value, const wxString& subtext, const NativeRows& data);

private:
    wxStaticText* value_;
    wxStaticText* previous_;
    wxStaticText* trend_;
    wxStaticText* subtext_;
    wxString value_text_;
    wxString subtext_text_;
    NativeRows data_;
    bool initialized_ = false;
};

} // namespace openui::wx::detail
