#include "controls/editable_table_control.hpp"
#include "controls/month_calendar.hpp"
#include "controls/page_host.hpp"

#include "controls/plain_text.hpp"
#include "theme/calm_theme.hpp"
#include "theme/vector_icons.hpp"

#include <wx/button.h>
#include <wx/choice.h>
#include <wx/dataview.h>
#include <wx/datetime.h>
#include <wx/dcclient.h>
#include <wx/eventfilter.h>
#include <wx/graphics.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <optional>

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

// Upstream pads the calendar with space-l inside its popover, which sits 4px from its cell.
constexpr int popover_padding = 18;
// The gap between a date cell's text and its chevron.
constexpr int cell_gap = 8;
constexpr int popover_offset = 4;
// Upstream rounds the picker menu with radius-2xl.
constexpr int popover_radius = 14;
constexpr int chevron = 16;

// A stored date, which must be a whole YYYY-MM-DD day.
std::optional<wxDateTime> parse_date(const wxString& text) {
    wxDateTime date;
    if (text.length() != 10 || !date.ParseISODate(text)) return std::nullopt;
    return date;
}

// Upstream shows a picked date as date-fns' "MMM d, yyyy", which is English on every locale.
wxString date_label(const wxString& stored) {
    static constexpr std::array<const char*, 12> months{"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                                        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    const auto date = parse_date(stored);
    if (!date) return {};
    return wxString::Format("%s %d, %d", months[static_cast<std::size_t>(date->GetMonth())], date->GetDay(),
                            date->GetYear());
}

// A date cell as upstream's picker trigger: the date, or "Select a date" in the secondary
// colour, with a chevron at the end. Activating it opens the calendar rather than a text
// editor, as upstream offers no typed dates.
class DateRenderer final : public wxDataViewCustomRenderer {
public:
    explicit DateRenderer(std::function<void(const wxDataViewItem&, unsigned int, bool)> open)
        : wxDataViewCustomRenderer("string", wxDATAVIEW_CELL_ACTIVATABLE), open_(std::move(open)) {}

    bool SetValue(const wxVariant& value) override {
        value_ = value.GetString();
        return true;
    }
    bool GetValue(wxVariant& value) const override {
        value = value_;
        return true;
    }
    wxSize GetSize() const override {
        const auto text = GetTextExtent(shown());
        const auto* view = GetView();
        const int icon = view ? view->FromDIP(chevron) : chevron;
        const int natural = text.x + icon + (view ? view->FromDIP(cell_gap) : cell_gap);
        // Asking for the whole column keeps the view from narrowing the cell to its content, so
        // the chevron sits at the column's end as upstream's trigger does. Columns have fixed widths.
        const auto* column = GetOwner();
        return {std::max(natural, column ? column->GetWidth() : 0), std::max(text.y, icon)};
    }
    bool Render(wxRect cell, wxDC* dc, int state) override {
        const auto* view = GetView();
        if (!view) return false;
        const bool selected = (state & wxDATAVIEW_CELL_SELECTED) != 0;
        const int gap = view->FromDIP(cell_gap);
        wxRect text = cell;
        text.width = std::max(0, cell.width - view->FromDIP(chevron) - gap);
        if (date_label(value_).empty() && !selected) {
            wxDCClipper clip(*dc, text);
            dc->SetTextForeground(calm_palette().sub);
            dc->DrawText(shown(), text.x, text.y + (text.height - dc->GetCharHeight()) / 2);
        } else {
            RenderText(shown(), 0, text, dc, state);
        }
        const auto ink = selected ? wxSystemSettings::GetColour(wxSYS_COLOUR_HIGHLIGHTTEXT) : calm_palette().sub;
        const auto bitmap = vector_icon("chevron-down", chevron, ink).GetBitmapFor(view);
        if (bitmap.IsOk()) {
            const auto size = bitmap.GetLogicalSize();
            dc->DrawBitmap(bitmap, cell.GetRight() + 1 - size.x, cell.y + (cell.height - size.y) / 2, true);
        }
        return true;
    }
    bool ActivateCell(const wxRect&, wxDataViewModel*, const wxDataViewItem& item, unsigned int column,
                      const wxMouseEvent* mouse) override {
        open_(item, column, mouse != nullptr);
        return true;
    }

private:
    wxString shown() const {
        const auto label = date_label(value_);
        return label.empty() ? wxString("Select a date") : label;
    }

    std::function<void(const wxDataViewItem&, unsigned int, bool)> open_;
    wxString value_;
};

// The upstream column header icon for a cell type.
const char* header_icon(const wxString& type) {
    if (type == "url") return "link";
    if (type == "date-single") return "calendar";
    if (type == "select") return "list";
    return "type";
}

} // namespace

// Upstream's date picker popover: a raised surface over the page holding a month calendar.
// A picked day is kept; Escape, a click elsewhere or focus leaving it closes it unchanged.
class DatePopover final : public wxPanel, public wxEventFilter {
public:
    DatePopover(wxWindow* host, const wxDateTime& date, std::function<void(const wxDateTime&)> pick,
                std::function<void()> closed)
        : pick_(std::move(pick)), closed_(std::move(closed)) {
        // Must precede Create, so the rounded corners and shadow compose over the page.
        SetBackgroundStyle(wxBG_STYLE_TRANSPARENT);
        Create(host, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxBORDER_NONE,
               "openui-date-popover");
        calendar_ = new MonthCalendar(this, date);
        auto* sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(calendar_, 0, wxALL, raised_margin(*this) + FromDIP(popover_padding));
        SetSizerAndFit(sizer);
        Bind(wxEVT_PAINT, [this](wxPaintEvent&) { paint(); });
        calendar_->set_on_pick([this](const wxDateTime& day) {
            if (closing_) return;
            if (pick_) pick_(day);
            close();
        });
        calendar_->set_on_resize([this] {
            const auto bottom = GetRect().GetBottom();
            // SetSizerAndFit pinned the minimum size, so the sizer sets both again.
            GetSizer()->SetSizeHints(this);
            if (above_) Move(GetPosition().x, bottom + 1 - GetSize().y);
            Refresh();
        });
        Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& event) {
            if (event.GetKeyCode() == WXK_ESCAPE) {
                close();
                return;
            }
            event.Skip();
        });
        for (auto* part : {calendar_->grid(), static_cast<wxWindow*>(calendar_->month_choice()),
                           static_cast<wxWindow*>(calendar_->year_choice())}) {
            part->Bind(wxEVT_KILL_FOCUS, [this](wxFocusEvent& event) {
                event.Skip();
                CallAfter([this] {
                    auto* focus = wxWindow::FindFocus();
                    if (!focus || (focus != this && !IsDescendant(focus))) close();
                });
            });
        }
        wxEvtHandler::AddFilter(this);
    }
    ~DatePopover() override { wxEvtHandler::RemoveFilter(this); }

    MonthCalendar* calendar() const { return calendar_; }

    // Places the popover below `cell`, a rectangle in the host's coordinates, or above it when
    // only that side has room, and inside the host's width.
    void place(const wxRect& cell) {
        const auto margin = raised_margin(*this);
        const auto size = GetSize();
        const auto area = GetParent()->GetClientSize();
        const int offset = FromDIP(popover_offset);
        const int x = std::clamp(cell.x - margin, 0, std::max(0, area.x - size.x));
        const int below = cell.GetBottom() + 1 + offset - margin;
        const int above = cell.y - offset + margin - size.y;
        above_ = below + size.y > area.y && above >= 0;
        Move(x, above_ ? above : below);
    }

    int FilterEvent(wxEvent& event) override {
        const auto type = event.GetEventType();
        if (type == wxEVT_LEFT_DOWN || type == wxEVT_RIGHT_DOWN || type == wxEVT_MIDDLE_DOWN) {
            auto* target = wxDynamicCast(event.GetEventObject(), wxWindow);
            if (target != this && (!target || !IsDescendant(target))) close();
        }
        return Event_Skip;
    }

    void close() {
        if (closing_) return;
        closing_ = true;
        Hide();
        // Destroyed after the event that closed it has been handled.
        CallAfter([this] {
            auto closed = std::move(closed_);
            Destroy();
            if (closed) closed();
        });
    }

private:
    void paint() {
        wxPaintDC dc(this);
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        const auto& palette = calm_palette();
        const double margin = raised_margin(*this);
        const auto size = GetClientSize();
        paint_raised(*gc, wxRect2DDouble(margin, margin, size.x - 2 * margin, size.y - 2 * margin),
                     FromDIP(popover_radius), palette.surface, palette, GetDPIScaleFactor());
    }

    MonthCalendar* calendar_ = nullptr;
    std::function<void(const wxDateTime&)> pick_;
    std::function<void()> closed_;
    bool closing_ = false;
    bool above_ = false;
};

EditableTableControl::EditableTableControl(wxWindow* parent) : DisplayPanel(parent) {
    grid_ = new wxDataViewListCtrl(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                   wxDV_ROW_LINES | wxDV_VERT_RULES | wxDV_SINGLE);
    grid_->SetMinSize({FromDIP(200), FromDIP(150)});
    grid_->Bind(wxEVT_DATAVIEW_ITEM_VALUE_CHANGED, &EditableTableControl::changed, this);
    grid_->Bind(wxEVT_DATAVIEW_SELECTION_CHANGED, [this](wxDataViewEvent& event) {
        // Another row's selection leaves the armed date cell unselected.
        if (armed_ && armed_->first != grid_->GetSelection().GetID()) armed_.reset();
        event.Skip();
    });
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
        const auto& base = gone
            ? empty_cell()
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
        } else if (column.type == "date-single") {
            renderer = new DateRenderer([this](const wxDataViewItem& item, unsigned int index, bool clicked) {
                open_date(item, index, clicked);
            });
        } else {
            renderer = new wxDataViewTextRenderer("string", wxDATAVIEW_CELL_EDITABLE);
        }
        const auto align = column.type == "number" ? wxALIGN_RIGHT : wxALIGN_LEFT;
        auto* added = new wxDataViewColumn(column.header, renderer, grid_->GetColumnCount(), width, align,
                                           wxDATAVIEW_COL_RESIZABLE);
        // Upstream marks each header with its cell type's icon.
        added->SetBitmap(vector_icon(header_icon(column.type), chevron, calm_palette().sub));
        grid_->AppendColumn(added);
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
    if (row < 0 || column < 0) return;
    apply(row, column, grid_->GetTextValue(row, column));
}

void EditableTableControl::open_date(const wxDataViewItem& item, unsigned int column, bool clicked) {
    const auto cell = std::make_pair(item.GetID(), column);
    if (clicked && armed_ != cell) {
        armed_ = cell;
        grid_->Select(item);
        return;
    }
    armed_ = cell;
    // The view activates a cell while it handles the click or key, and then takes the focus
    // itself, so the calendar opens once that is done.
    CallAfter([this, item, column] { show_date(item, column); });
}

void EditableTableControl::show_date(const wxDataViewItem& item, unsigned int column) {
    const int row = grid_->ItemToRow(item);
    if (row < 0 || column >= columns_.size() || popover_) return;
    auto* host = page_host(*this);
    const auto stored = parse_date(grid_->GetTextValue(row, static_cast<unsigned int>(column)));
    const wxWeakRef<EditableTableControl> self(this);
    auto* popover = new DatePopover(
        host, stored.value_or(wxDateTime::Today()),
        [this, item, column](const wxDateTime& day) {
            const int at = grid_->ItemToRow(item);
            if (at >= 0) apply(at, static_cast<int>(column), day.FormatISODate());
            CallAfter([this] { sync_display(); });
        },
        [self] {
            if (self) self->grid_->SetFocus();
        });
    popover_ = popover;
    const auto cell = grid_->GetItemRect(item, grid_->GetColumn(column));
    popover->place(wxRect(host->ScreenToClient(grid_->ClientToScreen(cell.GetTopLeft())), cell.GetSize()));
    popover->Raise();
    popover->Show();
    popover->calendar()->grid()->SetFocus();
}

void EditableTableControl::apply(int row, int column, const wxString& text) {
    if (static_cast<std::size_t>(row) >= ids_.size() || static_cast<std::size_t>(column) >= columns_.size()) return;
    const auto& spec = columns_[column];
    NativeCell value{text, std::nullopt};
    if (spec.type == "number") {
        // parseFloat semantics: a leading number, or 0 when there is none.
        const auto utf8 = text.Strip(wxString::both).utf8_string();
        char* end = nullptr;
        double number = std::strtod(utf8.c_str(), &end);
        if (end == utf8.c_str() || !std::isfinite(number)) number = 0;
        value = {number_text(number), number};
    } else if (spec.type == "date-single") {
        const auto trimmed = text.Strip(wxString::both);
        if (!trimmed.empty() && !parse_date(trimmed)) {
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
