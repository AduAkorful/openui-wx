#include "controls/editable_table_control.hpp"

#include "controls/plain_text.hpp"

#include <wx/button.h>
#include <wx/dataview.h>
#include <wx/datetime.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace openui::wx::detail {
namespace {

wxString number_text(double number) {
    if (std::floor(number) == number && std::fabs(number) < 1e15) {
        return wxString::Format("%lld", static_cast<long long>(number));
    }
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%.17g", number);
    // Prefer the shortest text that reads back as the same number, as JavaScript prints it.
    for (int precision = 1; precision <= 17; ++precision) {
        char shorter[32];
        std::snprintf(shorter, sizeof shorter, "%.*g", precision, number);
        if (std::strtod(shorter, nullptr) == number) return wxString::FromUTF8(shorter);
    }
    return wxString::FromUTF8(buffer);
}

void json_string(std::string& out, const wxString& text) {
    out += '"';
    for (const unsigned char ch : text.utf8_string()) {
        switch (ch) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (ch < 0x20) {
                char escaped[8];
                std::snprintf(escaped, sizeof escaped, "\\u%04x", ch);
                out += escaped;
            } else {
                out += static_cast<char>(ch);
            }
        }
    }
    out += '"';
}

const NativeCell& empty_cell() {
    static const NativeCell empty;
    return empty;
}

} // namespace

EditableTableControl::EditableTableControl(wxWindow* parent) : DisplayPanel(parent) {
    grid_ = new wxDataViewListCtrl(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                   wxDV_ROW_LINES | wxDV_VERT_RULES | wxDV_SINGLE);
    grid_->SetMinSize({FromDIP(200), FromDIP(150)});
    grid_->Bind(wxEVT_DATAVIEW_ITEM_VALUE_CHANGED, &EditableTableControl::changed, this);
    bar_ = new DisplayPanel(this);
    count_ = new PlainText(bar_, wxID_ANY, wxString{});
    reset_ = new wxButton(bar_, wxID_ANY, "Reset");
    save_ = new wxButton(bar_, wxID_ANY, "Save Changes");
    reset_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { reset(); });
    save_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { save(); });
    auto* bar = new wxBoxSizer(wxHORIZONTAL);
    bar->Add(count_, 1, wxALIGN_CENTER_VERTICAL);
    bar->Add(reset_, 0, wxLEFT, FromDIP(8));
    bar->Add(save_, 0, wxLEFT, FromDIP(8));
    bar_->SetSizer(bar);
    bar_->Hide();
    auto* layout = new wxBoxSizer(wxVERTICAL);
    layout->Add(grid_, 1, wxEXPAND);
    layout->Add(bar_, 0, wxEXPAND | wxTOP, FromDIP(6));
    SetSizer(layout);
}

const NativeCell& EditableTableControl::cell(std::size_t row, std::size_t column) const {
    if (row >= ids_.size()) return empty_cell();
    const auto edit = edits_.find({ids_[row], column});
    if (edit != edits_.end()) return edit->second;
    const auto& values = rows_[row + 3];
    return column + 1 < values.size() ? values[column + 1] : empty_cell();
}

wxString EditableTableControl::display(std::size_t column, const NativeCell& value) const {
    if (column < columns_.size() && columns_[column].type == "select") {
        for (const auto& [option, label] : columns_[column].options) {
            if (option == value.text) return label;
        }
    }
    return value.text;
}

bool EditableTableControl::update(const NativeRows& rows, bool interactive) {
    std::vector<Column> columns;
    if (rows.size() >= 3) {
        for (std::size_t index = 0; index < rows[0].size(); ++index) {
            Column column;
            column.header = rows[0][index].text;
            column.width = rows[0][index].number ? static_cast<int>(*rows[0][index].number) : 0;
            column.type = index < rows[1].size() ? rows[1][index].text : wxString{};
            if (index < rows[2].size()) {
                for (const auto& pair : wxSplit(rows[2][index].text, wxUniChar(0x1e), 0)) {
                    if (pair.empty()) continue;
                    column.options.emplace_back(pair.BeforeFirst(wxUniChar(0x1f)), pair.AfterFirst(wxUniChar(0x1f)));
                }
            }
            columns.push_back(std::move(column));
        }
    }
    const bool changed = rows != rows_ || columns != columns_ || interactive != interactive_;
    if (!changed) return false;
    const bool columns_changed = columns != columns_;
    columns_ = std::move(columns);
    rows_ = rows;
    interactive_ = interactive;
    ids_.clear();
    for (std::size_t row = 3; row < rows_.size(); ++row) {
        ids_.push_back(rows_[row].empty() ? wxString{} : rows_[row][0].text);
    }
    // An edit that the runtime now holds (after a save) or whose row is gone is no longer a change.
    for (auto edit = edits_.begin(); edit != edits_.end();) {
        std::size_t row = 0;
        while (row < ids_.size() && ids_[row] != edit->first.first) ++row;
        const bool gone = row == ids_.size() || edit->first.second >= columns_.size();
        const auto& base = gone ? empty_cell()
            : (edit->first.second + 1 < rows_[row + 3].size() ? rows_[row + 3][edit->first.second + 1] : empty_cell());
        if (gone || base.text == edit->second.text) {
            edit = edits_.erase(edit);
        } else {
            ++edit;
        }
    }
    if (columns_changed) rebuild_columns();
    sync_display();
    sync_bar();
    return true;
}

void EditableTableControl::rebuild_columns() {
    const bool syncing = std::exchange(syncing_, true);
    grid_->DeleteAllItems();
    grid_->ClearColumns();
    for (const auto& column : columns_) {
        const int width = column.width > 0 ? FromDIP(column.width) : FromDIP(140);
        wxDataViewRenderer* renderer = nullptr;
        if (column.type == "select") {
            wxArrayString labels;
            for (const auto& option : column.options) labels.Add(option.second);
            renderer = new wxDataViewChoiceRenderer(labels, wxDATAVIEW_CELL_EDITABLE);
        } else {
            renderer = new wxDataViewTextRenderer("string", wxDATAVIEW_CELL_EDITABLE);
        }
        const auto align = column.type == "number" ? wxALIGN_RIGHT : wxALIGN_LEFT;
        grid_->AppendColumn(new wxDataViewColumn(column.header, renderer, grid_->GetColumnCount(), width, align,
                                                 wxDATAVIEW_COL_RESIZABLE));
    }
    syncing_ = syncing;
}

void EditableTableControl::sync_display() {
    const bool syncing = std::exchange(syncing_, true);
    while (static_cast<std::size_t>(grid_->GetItemCount()) > ids_.size()) {
        grid_->DeleteItem(grid_->GetItemCount() - 1);
    }
    for (std::size_t row = 0; row < ids_.size(); ++row) {
        if (row >= static_cast<std::size_t>(grid_->GetItemCount())) {
            wxVector<wxVariant> values;
            for (std::size_t column = 0; column < columns_.size(); ++column) {
                values.push_back(wxVariant(display(column, cell(row, column))));
            }
            grid_->AppendItem(values);
            continue;
        }
        for (std::size_t column = 0; column < columns_.size(); ++column) {
            const auto text = display(column, cell(row, column));
            if (grid_->GetTextValue(row, column) != text) grid_->SetTextValue(text, row, column);
        }
    }
    syncing_ = syncing;
}

void EditableTableControl::sync_bar() {
    const auto count = edits_.size();
    // Upstream shows the changes bar only while there are unsaved edits.
    const bool show = count > 0;
    count_->SetLabel(wxString::Format(count == 1 ? "%zu change made" : "%zu changes made", count));
    save_->Enable(interactive_);
    if (bar_->IsShown() != show) {
        bar_->Show(show);
        InvalidateBestSize();
        if (auto* parent = GetParent()) parent->Layout();
        Layout();
    }
}

void EditableTableControl::changed(wxDataViewEvent& event) {
    if (syncing_) return;
    const int row = grid_->ItemToRow(event.GetItem());
    const int column = event.GetColumn();
    if (row < 0 || column < 0 || static_cast<std::size_t>(row) >= ids_.size()
        || static_cast<std::size_t>(column) >= columns_.size()) {
        return;
    }
    const auto& spec = columns_[column];
    const auto text = grid_->GetTextValue(row, column);
    NativeCell value{text, std::nullopt};
    if (spec.type == "number") {
        // parseFloat semantics: a leading number, or 0 when there is none.
        const auto utf8 = text.Strip(wxString::both).utf8_string();
        char* end = nullptr;
        double number = std::strtod(utf8.c_str(), &end);
        if (end == utf8.c_str() || !std::isfinite(number)) number = 0;
        value = {number_text(number), number};
    } else if (spec.type == "date-single") {
        wxDateTime date;
        const auto trimmed = text.Strip(wxString::both);
        if (!trimmed.empty() && (!date.ParseISODate(trimmed) || trimmed.length() != 10)) {
            // Not a date: keep the previous value, as the picker upstream cannot produce one.
            wxBell();
            CallAfter([this] { sync_display(); });
            return;
        }
        value.text = trimmed;
    } else if (spec.type == "select") {
        for (const auto& [option, label] : spec.options) {
            if (label == text) {
                value.text = option;
                break;
            }
        }
    }
    const auto& base = column + 1 < static_cast<int>(rows_[row + 3].size()) ? rows_[row + 3][column + 1] : empty_cell();
    const EditKey key{ids_[row], static_cast<std::size_t>(column)};
    if (base.text == value.text) {
        edits_.erase(key);
    } else {
        edits_[key] = value;
    }
    // Normalize the shown text (for example "12abc" becomes 12) after the editor closes.
    CallAfter([this] { sync_display(); });
    sync_bar();
}

void EditableTableControl::reset() {
    edits_.clear();
    sync_display();
    sync_bar();
    grid_->SetFocus();
}

void EditableTableControl::save() {
    if (!interactive_ || !on_save_) return;
    std::string json = "[";
    for (std::size_t row = 0; row < ids_.size(); ++row) {
        if (row) json += ',';
        json += "{\"id\":";
        json_string(json, ids_[row]);
        json += ",\"values\":[";
        for (std::size_t column = 0; column < columns_.size(); ++column) {
            if (column) json += ',';
            const auto& value = cell(row, column);
            if (value.number) {
                json += number_text(*value.number).utf8_string();
            } else {
                json_string(json, value.text);
            }
        }
        json += "]}";
    }
    json += ']';
    on_save_(json);
}

} // namespace openui::wx::detail
