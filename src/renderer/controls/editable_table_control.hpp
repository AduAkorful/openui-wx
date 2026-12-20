#pragma once

#include "controls/display_panel.hpp"

#include "controls/data_table.hpp"

#include <wx/panel.h>
#include <wx/weakref.h>

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class wxButton;
class wxDataViewEvent;
class wxDataViewItem;
class wxDataViewListCtrl;
class wxStaticText;

namespace openui::wx::detail {

// A spreadsheet-like table with native cell editors, and upstream's calendar popover for date
// cells. Edits stay local, as in upstream's grid, until Save Changes writes the whole table as
// one form field.
class EditableTableControl final : public DisplayPanel {
public:
    explicit EditableTableControl(wxWindow* parent);

    // rows: headers (widths as numbers), cell types, select options, then [id, values...] rows.
    bool update(const NativeRows& rows, bool interactive);
    void set_on_save(std::function<void(const std::string&)> on_save) { on_save_ = std::move(on_save); }
    std::size_t changed_cells() const { return edits_.size(); }
    wxDataViewListCtrl* grid() const { return grid_; }
    wxButton* save_button() const { return save_; }
    wxButton* reset_button() const { return reset_; }
    // The open date popover, if any.
    wxWindow* date_popover() const { return popover_.get(); }

private:
    struct Column {
        wxString header;
        int width = 0;
        wxString type;
        std::vector<std::pair<wxString, wxString>> options;
        bool operator==(const Column&) const = default;
    };
    using EditKey = std::pair<wxString, std::size_t>;

    void rebuild_columns();
    void sync_display();
    void sync_bar();
    void changed(wxDataViewEvent& event);
    // Opens the calendar for a date cell over the page, below the cell. As upstream, a click
    // first selects the cell and a click on the selected cell opens it; Enter or Space opens
    // it at once.
    void open_date(const wxDataViewItem& item, unsigned int column, bool clicked);
    void show_date(const wxDataViewItem& item, unsigned int column);
    // Takes a cell's new text as an edit, normalized for its column type.
    void apply(int row, int column, const wxString& text);
    void reset();
    void save();
    const NativeCell& cell(std::size_t row, std::size_t column) const;
    wxString display(std::size_t column, const NativeCell& value) const;

    wxDataViewListCtrl* grid_ = nullptr;
    wxPanel* bar_ = nullptr;
    wxStaticText* count_ = nullptr;
    wxButton* reset_ = nullptr;
    wxButton* save_ = nullptr;
    std::vector<Column> columns_;
    std::vector<wxString> ids_;
    NativeRows rows_;
    std::map<EditKey, NativeCell> edits_;
    std::function<void(const std::string&)> on_save_;
    wxWeakRef<wxWindow> popover_;
    // The date cell a click selected, which the next click on it opens.
    std::optional<std::pair<void*, unsigned int>> armed_;
    bool syncing_ = false;
    bool interactive_ = true;
};

} // namespace openui::wx::detail
