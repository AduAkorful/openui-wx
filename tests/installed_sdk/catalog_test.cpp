#include <openui/wx/renderer_panel.hpp>

#include <wx/app.h>
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/clipbrd.h>
#include <wx/collpane.h>
#include <wx/dataview.h>
#include <wx/datectrl.h>
#include <wx/dateevt.h>
#include <wx/dcscreen.h>
#include <wx/dialog.h>
#include <wx/evtloop.h>
#include <wx/frame.h>
#include <wx/image.h>
#include <wx/notebook.h>
#include <wx/radiobut.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/slider.h>
#include <wx/statbmp.h>
#include <wx/statline.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/tglbtn.h>
#include <wx/timer.h>
#include <wx/uiaction.h>
#include <wx/utils.h>
#include <wx/weakref.h>
#include <wx/wrapsizer.h>

#include <chrono>
#if defined(__WXGTK3__)
#include <dlfcn.h>
#endif
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

using openui::wx::ActionEvent;
using openui::wx::ActionKind;
using openui::wx::Diagnostic;
using openui::wx::RendererOptions;
using openui::wx::RendererPanel;
using openui::wx::SessionId;
using openui::wx::UpdateResult;

template <typename Predicate>
wxWindow* find_child(wxWindow& root, Predicate predicate) {
    for (auto* child : root.GetChildren()) {
        if (predicate(*child)) return child;
        if (auto* found = find_child(*child, predicate)) return found;
    }
    return nullptr;
}

// The cards a block shows on each row, read from where it placed them.
std::vector<int> card_rows(const wxSizer& layout) {
    std::vector<int> rows;
    int top = 0;
    for (const auto* item : layout.GetChildren()) {
        const auto* card = item->GetWindow();
        if (!card || !card->IsShown()) continue;
        if (rows.empty() || card->GetPosition().y != top) {
            rows.push_back(0);
            top = card->GetPosition().y;
        }
        ++rows.back();
    }
    return rows;
}

// The space a block leaves between its first two cards. Shadows and focus outlines are painted
// past the cards, so this is the gap a person sees.
int card_spacing(wxSizer& layout) {
    if (layout.GetItemCount() < 2) return -1;
    const auto first = layout.GetItem(std::size_t{0})->GetWindow()->GetRect();
    const auto second = layout.GetItem(std::size_t{1})->GetWindow()->GetRect();
    return second.x - first.GetRight() - 1;
}

template <typename Control>
Control* named(RendererPanel& panel, const wxString& statement) {
    const auto name = "openui:" + statement;
    return wxDynamicCast(
        find_child(panel, [&name](const wxWindow& window) { return window.GetName() == name && window.IsShown(); }),
        Control);
}

#if defined(__WXGTK3__)
template <typename Function>
Function gtk(const char* name) {
    return reinterpret_cast<Function>(dlsym(RTLD_DEFAULT, name));
}

// The red, green and blue sums of a row of screen pixels, read afresh through GDK: GTK 3's
// wxScreenDC can keep showing what the screen held when it was first read.
std::vector<int> screen_row(wxPoint at, int width) {
    static const auto root = gtk<void* (*)()>("gdk_get_default_root_window");
    static const auto grab = gtk<void* (*)(void*, int, int, int, int)>("gdk_pixbuf_get_from_window");
    static const auto pixels = gtk<unsigned char* (*)(void*)>("gdk_pixbuf_get_pixels");
    static const auto channels = gtk<int (*)(void*)>("gdk_pixbuf_get_n_channels");
    static const auto unref = gtk<void (*)(void*)>("g_object_unref");
    std::vector<int> sums;
    void* row = root && grab && pixels && channels && unref && width > 0 ? grab(root(), at.x, at.y, width, 1) : nullptr;
    if (!row) return sums;
    const auto* data = pixels(row);
    for (int x = 0; x < width; ++x) {
        const auto* pixel = data + x * channels(row);
        sums.push_back(pixel[0] + pixel[1] + pixel[2]);
    }
    unref(row);
    return sums;
}

// The GtkSwitch inside a SwitchItem's row, if there is one.
wxWindow* native_switch(wxWindow& row) {
    static const auto type = gtk<unsigned long (*)()>("gtk_switch_get_type");
    static const auto is_a = gtk<int (*)(void*, unsigned long)>("g_type_check_instance_is_a");
    if (!type || !is_a) return nullptr;
    for (auto* child : row.GetChildren()) {
        if (child->GetHandle() && is_a(child->GetHandle(), type())) return child;
    }
    return nullptr;
}
#endif

// The shown labels under a window, in the order they were created.
std::vector<wxStaticText*> texts(wxWindow& root) {
    std::vector<wxStaticText*> found;
    const std::function<void(wxWindow&)> walk = [&](wxWindow& window) {
        for (auto* child : window.GetChildren()) {
            if (auto* label = wxDynamicCast(child, wxStaticText); label && label->IsShown()) found.push_back(label);
            walk(*child);
        }
    };
    walk(root);
    return found;
}

// The shown radio buttons of a RadioGroup, in item order.
std::vector<wxRadioButton*> radios(wxWindow& group) {
    std::vector<wxRadioButton*> found;
    for (auto* child : group.GetChildren()) {
        if (auto* radio = wxDynamicCast(child, wxRadioButton); radio && radio->IsShown()) found.push_back(radio);
    }
    return found;
}

// The native box of a CheckBoxItem's row.
wxCheckBox* check_box(wxWindow* row) {
    return row
        ? wxDynamicCast(
              find_child(*row, [](const wxWindow& window) { return wxDynamicCast(&window, wxCheckBox) != nullptr; }),
              wxCheckBox)
        : nullptr;
}

// The label of a RadioGroup's chosen item, or empty for none.
wxString chosen(wxWindow& group) {
    for (auto* radio : radios(group)) {
        if (radio->GetValue()) return radio->GetLabel();
    }
    return {};
}

wxStaticText* text_with(wxWindow& root, const wxString& text) {
    for (auto* label : texts(root)) {
        if (label->GetLabelText() == text) return label;
    }
    return nullptr;
}

// The Pango markup GTK shows for a label, or its plain text elsewhere.
wxString markup_of(wxStaticText& label) {
#if defined(__WXGTK3__)
    static const auto get = gtk<const char* (*)(void*)>("gtk_label_get_label");
    if (get) return wxString::FromUTF8(get(label.GetHandle()));
#endif
    return label.GetLabelText();
}

// Activates a GTK label link as a click or Enter does; returns whether the label handled it.
bool activate_link(wxStaticText* label, const char* url) {
#if defined(__WXGTK3__)
    using Emit = void (*)(void*, const char*, ...);
    const auto emit = reinterpret_cast<Emit>(dlsym(RTLD_DEFAULT, "g_signal_emit_by_name"));
    int handled = 0;
    if (label && emit) emit(label->GetHandle(), "activate-link", url, &handled);
    return handled != 0;
#else
    (void)label;
    (void)url;
    return false;
#endif
}

// 1 or 0 for a SwitchItem's native switch, or -1 when the row has none.
int switch_on(wxWindow& row) {
#if defined(__WXGTK3__)
    static const auto get_active = gtk<int (*)(void*)>("gtk_switch_get_active");
    auto* control = native_switch(row);
    return control && get_active ? get_active(control->GetHandle()) != 0 : -1;
#else
    (void)row;
    return -1;
#endif
}

// What assistive technology is told a window is, such as a "push button" called "Read: First".
struct Accessible {
    std::string role;
    std::string name;
};

Accessible accessible(wxWindow& window) {
#if defined(__WXGTK3__)
    static const auto object = gtk<void* (*)(void*)>("gtk_widget_get_accessible");
    static const auto role = gtk<int (*)(void*)>("atk_object_get_role");
    static const auto role_name = gtk<const char* (*)(int)>("atk_role_get_name");
    static const auto name = gtk<const char* (*)(void*)>("atk_object_get_name");
    auto* accessible = object && window.GetHandle() ? object(window.GetHandle()) : nullptr;
    if (!accessible || !role || !role_name || !name) return {};
    const auto* kind = role_name(role(accessible));
    const auto* label = name(accessible);
    return {kind ? kind : "", label ? label : ""};
#else
    (void)window;
    return {};
#endif
}

#if defined(__WXGTK3__)
// The GTK widget a window's keyboard input and accessibility live on, such as a text view
// inside its scrolled window.
void* field_of(wxWindow& window) { return window.GetConnectWidget(); }

void* atk_of(void* widget) {
    static const auto object = gtk<void* (*)(void*)>("gtk_widget_get_accessible");
    return object && widget ? object(widget) : nullptr;
}

std::string description_of(void* widget) {
    static const auto description = gtk<const char* (*)(void*)>("atk_object_get_description");
    auto* accessible = atk_of(widget);
    const auto* text = accessible && description ? description(accessible) : nullptr;
    return text ? text : "";
}

std::string name_of(void* widget) {
    static const auto name = gtk<const char* (*)(void*)>("atk_object_get_name");
    auto* accessible = atk_of(widget);
    const auto* text = accessible && name ? name(accessible) : nullptr;
    return text ? text : "";
}

// Whether ATK reports `state`, such as "focusable", for a widget.
bool has_state(void* widget, const char* state) {
    static const auto ref_states = gtk<void* (*)(void*)>("atk_object_ref_state_set");
    static const auto for_name = gtk<int (*)(const char*)>("atk_state_type_for_name");
    static const auto contains = gtk<int (*)(void*, int)>("atk_state_set_contains_state");
    static const auto unref = gtk<void (*)(void*)>("g_object_unref");
    auto* accessible = atk_of(widget);
    if (!accessible || !ref_states || !for_name || !contains || !unref) return false;
    auto* states = ref_states(accessible);
    const bool found = states && contains(states, for_name(state));
    if (states) unref(states);
    return found;
}

// Whether ATK links `from` to `to` by `relation`, such as "label-for".
bool related(void* from, const char* relation, void* to) {
    struct Targets {
        void** pdata;
        unsigned len;
    };
    static const auto ref_relations = gtk<void* (*)(void*)>("atk_object_ref_relation_set");
    static const auto for_name = gtk<int (*)(const char*)>("atk_relation_type_for_name");
    static const auto by_type = gtk<void* (*)(void*, int)>("atk_relation_set_get_relation_by_type");
    static const auto targets = gtk<Targets* (*)(void*)>("atk_relation_get_target");
    static const auto unref = gtk<void (*)(void*)>("g_object_unref");
    auto* source = atk_of(from);
    auto* target = atk_of(to);
    if (!source || !target || !ref_relations || !for_name || !by_type || !targets || !unref) return false;
    auto* relations = ref_relations(source);
    bool found = false;
    if (auto* link = relations ? by_type(relations, for_name(relation)) : nullptr) {
        if (const auto* list = targets(link))
            found = std::find(list->pdata, list->pdata + list->len, target) != list->pdata + list->len;
    }
    if (relations) unref(relations);
    return found;
}
#endif

// ATK 2.50 renamed the role "push button" to "button".
bool button_role(std::string_view role) { return role == "button" || role == "push button"; }

// A clickable row or card reads as one named button where the platform reports roles.
bool push_button(wxWindow& window, std::string_view name) {
#if defined(__WXGTK3__)
    const auto exposed = accessible(window);
    return window.AcceptsFocus() && button_role(exposed.role) && exposed.name == name;
#else
    (void)name;
    return window.AcceptsFocus();
#endif
}

bool plain(wxWindow& window) { return !window.AcceptsFocus() && !button_role(accessible(window).role); }

// Enter on a clickable row or card, as the keyboard sends it once the surface has focus.
void press_enter(wxWindow& surface) {
    surface.SetFocus();
    wxKeyEvent event(wxEVT_KEY_DOWN);
    event.m_keyCode = WXK_RETURN;
    event.SetEventObject(&surface);
    surface.GetEventHandler()->ProcessEvent(event);
}

template <class Ready>
bool wait_for(Ready ready) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!ready()) {
        if (std::chrono::steady_clock::now() > until) return false;
        wxTheApp->Yield(true);
        wxMilliSleep(10);
    }
    return true;
}

void command(wxWindow& window, wxEventType type, int value = 0) {
    wxCommandEvent event(type, window.GetId());
    event.SetEventObject(&window);
    event.SetInt(value);
    window.GetEventHandler()->ProcessEvent(event);
}

constexpr std::string_view program = R"($pick = "b"
root = Stack([late, report, navigation])
report = Form("report", Buttons([send]), [FormControl("Comment", description, "Two lines are allowed"), FormControl("Pick", choice), FormControl("Radio", radio), FormControl("Checks", checks), FormControl("Tags", tags), FormControl("Level", level), FormControl("Day", day)])
description = TextArea("comment", "Write here", 3, {required: true})
choice = Select("selection", [SelectItem("a", "Alpha"), SelectItem("b", "Beta")], "Choose one", null, $pick)
radio = RadioGroup("frequency", [RadioItem("Daily", "", "d"), RadioItem("Weekly", "", "w")], "w")
checks = CheckBoxGroup("checks", [notice, CheckBoxItem("Advanced", "", "advanced")], {required: true})
notice = CheckBoxItem("Updates", "Receive changes", "notice")
tags = Chips("tags", "multiple", [enabledTag, disabledTag], null, ["all"])
enabledTag = ChipItem("all", "All reports")
disabledTag = ChipItem("private", "Private", null, true)
level = Slider("level", "discrete", 0, 6, 1, [3], "Level", {min: 2})
day = DatePicker("day", "single", {required: true})
send = Button("Send", @ToAssistant("Submit report", {selection: $pick}))
navigation = Tabs([summary, details])
summary = TabItem("summary", "Summary", [table])
details = TabItem("details", "Details", [plot, trend, sections])
table = Table([Col("Label", ["One", "Two"], "string"), Col("Score", [3, 5], "number")])
plot = BarChart(["Q1", "Q2", "Q3"], [Series("Score", [2, -3, null])], "grouped", "Quarter", "Score", 170)
trend = LineChart(["Q1", "Q2"], [Series("Trend", [2, 3])], "linear", "Quarter", "Value", 160)
sections = Accordion([more])
more = AccordionItem("details", "More details", [code])
code = CodeBlock("text", "A literal line")
)";

class CatalogFrame final : public wxFrame {
public:
    explicit CatalogFrame(bool preview)
        : wxFrame(nullptr, wxID_ANY, "OpenUI WX Native Catalog", wxDefaultPosition, {780, 700}),
          timer_(this),
          preview_(preview) {
        panel_ = new RendererPanel(this);
        wxImage wide(240, 120);
        wide.SetRGB(wxRect(0, 0, 240, 120), 32, 116, 198);
        wxImage tall(40, 80);
        tall.SetRGB(wxRect(0, 0, 40, 80), 30, 156, 102);
        assets_registered_ = panel_->register_image("asset:wide", wxBitmap(wide))
            && panel_->register_image("asset:tall", wxBitmap(tall))
            && !panel_->register_image("asset:wide", wxBitmap(wide))
            && !panel_->register_image("asset:invalid", wxBitmap{})
            && !panel_->register_image("asset:large", wxBitmap(2049, 1));
        auto* layout = new wxBoxSizer(wxVERTICAL);
        layout->Add(panel_, 1, wxEXPAND);
        SetSizer(layout);
        if (preview_) CreateStatusBar();
        panel_->set_action_handler([this](const ActionEvent& action) {
            action_ = action;
            ++actions_;
            if (preview_) {
                SetStatusText(wxString::FromUTF8(action.message + " " + action.form_json));
            }
        });
        Bind(wxEVT_TIMER, &CatalogFrame::tick, this, timer_.GetId());
    }

    void start() {
        if (!require(assets_registered_, "host image registry did not enforce approved resources and limits")) return;
        session_ = panel_->begin_stream();
        if (preview_) {
            const auto source = std::string(program)
                + R"(late = Stack([InlineHeader("Native catalog", "Offline component sample"), ImageText("asset:wide", "Approved local asset", "Host-registered bitmap", "Resources are resolved by exact source", true), IconText(Icon("check"), null, null, "Native icon")])
)";
            const auto result = panel_->replace_document(session_, source);
            SetStatusText(result == UpdateResult::applied ? "Offline sample" : "Catalog failed to load");
            return;
        }
        if (!require(session_ && panel_->append_chunk(session_, program) == UpdateResult::applied,
                     "could not start catalog fixture"))
            return;

        area_ = named<wxTextCtrl>(*panel_, "description");
        choice_ = named<wxChoice>(*panel_, "choice");
        radio_ = named<wxWindow>(*panel_, "radio");
        notice_ = check_box(named<wxWindow>(*panel_, "notice"));
        tabs_ = named<wxNotebook>(*panel_, "navigation");
        if (!require(area_ && area_->IsMultiLine() && area_->GetHint() == "Write here" && choice_
                         && choice_->GetStringSelection() == "Beta" && radio_ && radios(*radio_).size() == 2
                         && chosen(*radio_) == "Weekly" && notice_ && !notice_->IsChecked() && tabs_
                         && tabs_->GetPageCount() == 2,
                     "form defaults or native widget types are incorrect"))
            return;
        auto* disabled_tag = named<wxToggleButton>(*panel_, "disabledTag");
        auto* default_tag = named<wxToggleButton>(*panel_, "enabledTag");
        if (!require(disabled_tag && !disabled_tag->IsEnabled() && default_tag && default_tag->GetValue(),
                     "chip default or disabled state is incorrect"))
            return;

        auto* slider = named<wxSlider>(*panel_, "level");
        auto* date = named<wxDatePickerCtrl>(*panel_, "day");
        if (!require(slider && slider->GetValue() == 3 && date && !date->GetValue().IsValid(),
                     "slider default or empty native date is incorrect"))
            return;
        slider->SetValue(4);
        command(*slider, wxEVT_SLIDER, 4);
        const wxDateTime picked(29, wxDateTime::Feb, 2024);
        date->SetValue(picked);
        wxDateEvent date_changed(date, picked, wxEVT_DATE_CHANGED);
        date->GetEventHandler()->ProcessEvent(date_changed);

        area_->SetValue("first\nsecond");
        choice_->SetSelection(1);
        command(*choice_, wxEVT_CHOICE, 1);
        auto* daily = radios(*radio_).front();
        daily->SetValue(true);
        command(*daily, wxEVT_RADIOBUTTON, 1);
        notice_->SetFocus();
        deadline_ = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        timer_.Start(20);
    }

private:
    void complete(bool passed, const char* message) {
        timer_.Stop();
        (passed ? std::cout : std::cerr) << message << '\n';
        for (const auto& diagnostic : panel_->diagnostics()) {
            if (!passed) std::cerr << diagnostic.code << ' ' << diagnostic.statement << '\n';
        }
        wxTheApp->GetMainLoop()->Exit(passed ? 0 : 1);
        Close();
    }

    bool require(bool condition, const char* message) {
        if (!condition) complete(false, message);
        return condition;
    }

    void tick(wxTimerEvent&) {
        if (!require(std::chrono::steady_clock::now() <= deadline_, "native checkbox did not receive the Space key"))
            return;
        if (!pressed_) {
            if (wxWindow::FindFocus() != notice_) return;
            pressed_ = true;
            if (!require(simulator_.Char(WXK_SPACE), "could not send native Space")) return;
        }
        if (notice_->IsChecked()) verify_changes();
    }

    void verify_changes() {
        auto* selected_page = tabs_->GetPage(1);
        tabs_->ChangeSelection(1);
        notice_->SetFocus();
        if (!require(panel_->append_chunk(session_, "late = TextContent(\"Arrived after the form\")\n")
                             == UpdateResult::applied
                         && panel_->finish_stream(session_) == UpdateResult::applied
                         && named<wxTextCtrl>(*panel_, "description") == area_
                         && named<wxChoice>(*panel_, "choice") == choice_
                         && check_box(named<wxWindow>(*panel_, "notice")) == notice_ && wxWindow::FindFocus() == notice_
                         && area_->GetValue() == "first\nsecond" && choice_->GetStringSelection() == "Alpha"
                         && notice_->IsChecked() && tabs_->GetCurrentPage() == selected_page,
                     "streaming changed native widget identity, focus or state"))
            return;

        auto* table = named<wxDataViewListCtrl>(*panel_, "table");
        // The first page can be hidden while its child DataView stays realized.
        if (!require(table && table->GetColumnCount() == 2 && table->GetItemCount() == 2
                         && table->GetTextValue(1, 1) == "5",
                     "read-only table did not preserve typed column data"))
            return;
        auto* chart = named<wxPanel>(*panel_, "plot");
        auto* line = named<wxPanel>(*panel_, "trend");
        if (!require(chart && line, "chart panels were missing")) return;
        auto* values_button = find_child(*chart, [](wxWindow& window) {
            const auto* button = wxDynamicCast(&window, wxButton);
            return button && button->GetLabelText() == "Show chart values";
        });
        if (!require(values_button, "chart did not offer native data access")) return;
        command(*values_button, wxEVT_BUTTON);
        auto* chart_values = wxDynamicCast(
            find_child(*chart, [](wxWindow& window) { return window.GetName() == "Chart values" && window.IsShown(); }),
            wxDataViewListCtrl);
        if (!require(chart_values && chart_values->GetItemCount() == 3 && chart_values->GetTextValue(1, 1) == "-3"
                         && chart_values->GetTextValue(2, 1).empty(),
                     "chart data did not preserve negative and missing values"))
            return;
        auto* accordion = named<wxCollapsiblePane>(*panel_, "more");
        if (!require(accordion && accordion->IsCollapsed(), "accordion was not initially collapsed")) return;
        accordion->Expand();
        auto* code_view = named<wxPanel>(*panel_, "code");
        auto* code = code_view
            ? wxDynamicCast(find_child(*code_view,
                                       [](wxWindow& window) { return wxDynamicCast(&window, wxTextCtrl) != nullptr; }),
                            wxTextCtrl)
            : nullptr;
        if (!require(code && !code->IsEditable() && code->GetValue() == "A literal line",
                     "accordion content did not offer a literal read-only code block"))
            return;

        auto* send = named<wxButton>(*panel_, "send");
        if (!require(send, "form button did not render")) return;
        command(*send, wxEVT_BUTTON);
        if (!require(actions_ == 1 && action_ && action_->form_name == "report"
                         && action_->context_json == R"({"selection":"a"})"
                         && action_->form_json.find(R"("frequency":{"componentType":"radio-group","value":"d"})")
                             != std::string::npos
                         && action_->form_json.find(R"("advanced":false,"notice":true)") != std::string::npos
                         && action_->form_json.find(R"("tags":{"componentType":"chips","value":["all"]})")
                             != std::string::npos
                         && action_->form_json.find(R"("day":{"componentType":"date-picker","value":"2024-02-29"})")
                             != std::string::npos
                         && action_->form_json.find(R"("level":{"componentType":"slider","value":[4]})")
                             != std::string::npos,
                     "native form submission did not preserve typed values"))
            return;

        constexpr std::string_view edit = R"(navigation = Tabs([details, summary])
details = TabItem("details", "Edited", [plot, trend, sections])
choice = Select("selection", [SelectItem("b", "Beta"), SelectItem("a", "Alpha")], "Choose one", null, $pick)
more = AccordionItem("details", "Renamed section", [code])
)";
        if (!require(panel_->apply_edit(session_, edit) == UpdateResult::applied
                         && named<wxChoice>(*panel_, "choice") == choice_ && choice_->GetStringSelection() == "Alpha"
                         && tabs_->GetCurrentPage() == selected_page && tabs_->GetSelection() == 0
                         && named<wxCollapsiblePane>(*panel_, "more") == accordion && !accordion->IsCollapsed()
                         && tabs_->GetPageText(0) == "Edited",
                     "option or tab reordering lost stable selection"))
            return;

        const wxWeakRef<wxCheckBox> previous(notice_);
        for (int cycle = 0; cycle < 24; ++cycle) {
            session_ = panel_->begin_stream();
            if (!require(session_
                             && panel_->replace_document(session_, "root = Stack([TextContent(\"Fresh\")])")
                                 == UpdateResult::applied,
                         "repeated session replacement failed"))
                return;
        }
        if (previous) command(*previous, wxEVT_CHECKBOX, 0);
        if (!require(actions_ == 1, "an old control reached the new session")) return;
        if (!verify_basic_widgets() || !verify_text_lines() || !verify_area_chart() || !verify_bar_charts()
            || !verify_polar_charts() || !verify_point_charts() || !verify_chart_keyboard() || !verify_chart_tooltip()
            || !verify_horizontal_rows() || !verify_markdown() || !verify_text_content_blocks() || !verify_code_block()
            || !verify_text_selection() || !verify_markdown_links() || !verify_toggle_controls() || !verify_media()
            || !verify_vector_icons() || !verify_gallery_preview() || !verify_lists_and_metrics() || !verify_cards()
            || !verify_rich_cards() || !verify_carousel() || !verify_modal() || !verify_editable_table()
            || !verify_password() || !verify_invalid_focus() || !verify_date_range() || !verify_range_slider()
            || !verify_accessibility() || !verify_field_errors() || !verify_table_grid() || !verify_flex_layout())
            return;
        complete(true,
                 "Passed native form controls and keyboard input, typed submission, tab and choice identity, table and "
                 "chart data, and repeated teardown.");
    }

    bool verify_basic_widgets() {
        const auto session = panel_->begin_stream();
        constexpr std::string_view source = R"($visible = true
root = Stack([card, label, header, detail, bold, callout, quiet, marks, tag, divider, progress, switches, cards])
card = Card([heading, body])
heading = CardHeader("Card", "Subtitle")
body = TextContent("Body")
label = Label("Name")
header = InlineHeader("Heading", "Description")
detail = Text("text", "Main", "Subtext")
bold = BoldText("text", "Bold")
callout = Callout("info", "Notice", "Details", $visible)
quiet = TextCallout("neutral", "Plain", "Message")
marks = TagBlock(["First", "Second"])
tag = Tag("Local")
divider = Separator("horizontal")
progress = Steps([step])
step = StepsItem("First step", "Description")
switches = SwitchGroup("notifications", [notify])
notify = SwitchItem("Enabled", "Receive notifications", "notify", true)
cards = OptionCards("plan", "single", [OptionCard("a", "Standard"), OptionCard("b", "Premium", "Unavailable", null, true)], null, "a")
)";
        if (!require(session && panel_->replace_document(session, source) == UpdateResult::applied,
                     "basic native showcase did not parse"))
            return false;
        // Headers, callouts, tags and steps are drawn controls whose window label holds
        // their text; plain labels are native static text.
        const auto label = [this](const wxString& name) {
            const auto* widget = named<wxWindow>(*panel_, name);
            if (const auto* text = wxDynamicCast(widget, wxStaticText)) return text->GetLabelText();
            return widget ? widget->GetLabel() : wxString{};
        };
        auto* toggle = named<wxWindow>(*panel_, "notify");
        const auto card = [this](const wxString& label) {
            return wxDynamicCast(find_child(*panel_,
                                            [&label](wxWindow& window) {
                                                const auto* tile = wxDynamicCast(&window, wxToggleButton);
                                                return tile && tile->GetLabelText() == label;
                                            }),
                                 wxToggleButton);
        };
        const auto* standard = card("Standard");
        const auto* premium = card("Premium\nUnavailable");
        if (!require(named<wxPanel>(*panel_, "card") && label("heading") == "Card\nSubtitle" && label("body") == "Body"
                         && label("label") == "Name" && label("header") == "Heading\nDescription"
                         && label("detail") == "Main\nSubtext" && label("bold") == "Bold"
                         && label("callout") == "Notice\nDetails" && label("quiet") == "Plain\nMessage"
                         && label("marks") == wxString::FromUTF8("First · Second") && label("tag") == "Local"
                         && label("step") == "First step\nDescription" && named<wxStaticLine>(*panel_, "divider")
                         && toggle && switch_on(*toggle) == 1 && standard && standard->GetValue() && premium
                         && !premium->GetValue() && !premium->IsEnabled(),
                     "a basic layout component, switch, or option card did not project"))
            return false;
        return require(panel_->apply_edit(session, "$visible = false") == UpdateResult::applied
                           && !named<wxWindow>(*panel_, "callout"),
                       "callout did not respond to its visibility binding");
    }

    // Text and BoldText set upstream's type scale, weight, number figures and metric colours in
    // the label's markup, and render inline Markdown.
    bool verify_text_lines() {
        const auto session = panel_->begin_stream();
        constexpr std::string_view source = R"OPENUI(root = Stack([small, large, gain, loss, quiet, rich])
small = Text("text", "Small", null, null, "xs")
large = BoldText("number", "$1,240", "+8%", "metric", "lg")
gain = Text("text", "Revenue", "+3%", "metric")
loss = Text("text", "Costs", "-2%", "metric")
quiet = Text("text", "Plain", "+3%")
rich = Text("text", "Read **this** [guide](https://example.com/guide)")
)OPENUI";
        if (!require(session && panel_->replace_document(session, source) == UpdateResult::applied,
                     "text line fixture failed"))
            return false;
        const auto line = [this](const wxString& statement, const wxString& text) {
            auto* parent = named<wxPanel>(*panel_, statement);
            return parent ? wxDynamicCast(find_child(*parent,
                                                     [&text](wxWindow& child) {
                                                         auto* item = wxDynamicCast(&child, wxStaticText);
                                                         return item && item->IsShown() && item->GetLabelText() == text;
                                                     }),
                                          wxStaticText)
                          : nullptr;
        };
        const auto size_of = [](wxStaticText* text) {
            long size = 0;
            if (text) markup_of(*text).AfterFirst('"').BeforeFirst('"').ToLong(&size);
            return size;
        };
        auto* small = line("small", "Small");
        auto* large = line("large", "$1,240");
        auto* large_subtext = line("large", "+8%");
        auto* gain = line("gain", "+3%");
        auto* loss = line("loss", "-2%");
        auto* quiet = line("quiet", "+3%");
        auto* plain = line("gain", "Revenue");
        auto* rich = line("rich", "Read this guide");
        // Upstream's primary lines are 14 pixels at xs, 16 by default and 18 at lg, to a 16
        // pixel body; a metric subtext is green when it starts with + and red with -.
        return require(
            small && large && large_subtext && gain && loss && quiet && plain && rich
                && size_of(small) * 16 == size_of(plain) * 14 && size_of(large) * 16 == size_of(plain) * 18
                && markup_of(*large).Contains("weight=\"560\"") && !markup_of(*plain).Contains("weight")
                && markup_of(*large).Contains("tnum") && markup_of(*large_subtext).Contains("tnum")
                && !markup_of(*plain).Contains("tnum") && gain->GetForegroundColour() != loss->GetForegroundColour()
                && gain->GetForegroundColour() != quiet->GetForegroundColour()
                && loss->GetForegroundColour() != quiet->GetForegroundColour() && markup_of(*rich).Contains("this")
                && markup_of(*rich).Contains("https://example.com/guide")
                && panel_->apply_edit(session, R"(small = Text("text", "Small", null, null, "lg"))")
                    == UpdateResult::applied
                && line("small", "Small") == small && size_of(small) == size_of(large),
            "Text or BoldText lost upstream's size, weight, figures, metric colour or inline Markdown");
    }

    bool verify_area_chart() {
        const auto session = panel_->begin_stream();
        constexpr std::string_view source = R"(root = Stack([plot, late])
plot = AreaChart(["A", "B", "C", "D"], [Series("Revenue", [5,-3,null,2])], "linear", "Quarter", "Value", 200)
)";
        if (!require(session && panel_->append_chunk(session, source) == UpdateResult::applied,
                     "area chart streaming fixture failed"))
            return false;
        auto* chart = named<wxPanel>(*panel_, "plot");
        if (!require(chart, "area chart was not projected as a native panel")) return false;
        auto* button = find_child(*chart, [](wxWindow& window) {
            const auto* candidate = wxDynamicCast(&window, wxButton);
            return candidate && candidate->GetLabelText() == "Show chart values";
        });
        if (!require(button, "area chart did not offer data access")) return false;
        // Exercise the visible paint path before opening the native values grid.
        chart->Refresh();
        chart->Update();
        command(*button, wxEVT_BUTTON);
        auto* values = wxDynamicCast(
            find_child(*chart, [](wxWindow& window) { return window.GetName() == "Chart values" && window.IsShown(); }),
            wxDataViewListCtrl);
        if (!require(values && values->GetItemCount() == 4 && values->GetTextValue(1, 1) == "-3"
                         && values->GetTextValue(2, 1).empty(),
                     "area chart lost signed or missing samples"))
            return false;
        button->SetFocus();
        if (!require(panel_->append_chunk(session,
                                          "late = LineChart([\"A\", \"B\"], [Series(\"Trend\", [1, 2])], \"step\")\n")
                             == UpdateResult::applied
                         && panel_->finish_stream(session) == UpdateResult::applied
                         && named<wxPanel>(*panel_, "plot") == chart && values->IsShown()
                         && named<wxPanel>(*panel_, "late") && wxWindow::FindFocus() == button,
                     "area chart or open data view lost identity or focus during streaming"))
            return false;
        if (!require(
                panel_->apply_edit(
                    session,
                    R"(plot = AreaChart(["A", "B", "C", "D"], [Series("Revenue", [8,-4,null,2])], "step", "Quarter", "Value", 200))")
                        == UpdateResult::applied
                    && named<wxPanel>(*panel_, "plot") == chart && values->IsShown()
                    && values->GetTextValue(0, 1) == "8" && values->GetTextValue(1, 1) == "-4",
                "step area edit failed to update the existing values grid"))
            return false;
        command(*button, wxEVT_BUTTON);
        chart->Refresh();
        chart->Update();
        return require(!values->IsShown(), "step area did not return to the drawing");
    }

    bool verify_bar_charts() {
        const auto session = panel_->begin_stream();
        constexpr std::string_view source = R"(root = Stack([horizontal, vertical])
horizontal = HorizontalBarChart(["First category", "Second category"], [Series("Revenue", [5,-3]), Series("Cost", [4,null])], "stacked", "Amount", "Region")
)";
        if (!require(session && panel_->append_chunk(session, source) == UpdateResult::applied,
                     "horizontal bar streaming fixture failed"))
            return false;
        auto* chart = named<wxPanel>(*panel_, "horizontal");
        if (!require(chart, "horizontal chart was not projected")) return false;
        chart->Refresh();
        chart->Update();
        auto* button = find_child(*chart, [](wxWindow& window) {
            const auto* candidate = wxDynamicCast(&window, wxButton);
            return candidate && candidate->GetLabelText() == "Show chart values";
        });
        if (!require(button, "horizontal chart missing values button")) return false;
        command(*button, wxEVT_BUTTON);
        auto* values = wxDynamicCast(
            find_child(*chart, [](wxWindow& window) { return window.GetName() == "Chart values" && window.IsShown(); }),
            wxDataViewListCtrl);
        if (!require(values && values->GetItemCount() == 2 && values->GetColumnCount() == 3
                         && values->GetColumn(0)->GetTitle() == "Region"
                         && values->GetColumn(1)->GetTitle() == "Revenue" && values->GetTextValue(1, 1) == "-3"
                         && values->GetTextValue(1, 2).empty(),
                     "horizontal chart did not expose category and original signed samples"))
            return false;
        button->SetFocus();
        constexpr std::string_view tail =
            R"(vertical = BarChart(["A", "B"], [Series("Revenue", [4,-5]), Series("Cost", [3,-2]), Series("Other", [2,1])], "grouped", "Region", "Amount", 200, {Revenue: "Total", Cost: "Total"})
)";
        if (!require(panel_->append_chunk(session, tail) == UpdateResult::applied
                         && panel_->finish_stream(session) == UpdateResult::applied
                         && named<wxPanel>(*panel_, "horizontal") == chart && values->IsShown()
                         && wxWindow::FindFocus() == button && named<wxPanel>(*panel_, "vertical"),
                     "bar chart streaming lost the open values grid, focus or widget identity"))
            return false;
        constexpr std::string_view changed =
            R"(horizontal = HorizontalBarChart(["First category", "Second category"], [Series("Revenue", [8,-7]), Series("Cost", [4,2])], "grouped", "Amount", "Region")
vertical = BarChart(["A", "B"], [Series("Revenue", [4,-5]), Series("Cost", [3,-2]), Series("Other", [2,1])], "stacked", "Region", "Amount", 200)
)";
        auto* vertical = named<wxPanel>(*panel_, "vertical");
        if (!require(panel_->apply_edit(session, changed) == UpdateResult::applied
                         && named<wxPanel>(*panel_, "horizontal") == chart && values->IsShown()
                         && values->GetTextValue(1, 1) == "-7" && values->GetTextValue(1, 2) == "2"
                         && named<wxPanel>(*panel_, "vertical") == vertical,
                     "bar variant edit failed to preserve controls and update values"))
            return false;
        command(*button, wxEVT_BUTTON);
        chart->Refresh();
        chart->Update();
        vertical->Refresh();
        vertical->Update();
        return require(!values->IsShown(), "grouped horizontal chart did not return to the drawing");
    }

    bool verify_polar_charts() {
        const auto session = panel_->begin_stream();
        constexpr std::string_view source = R"(root = Stack([pie, radial])
pie = PieChart(["North", "South", "Unknown", "Negative"], [4, 6, null, -1], "pie", "circular")
)";
        if (!require(session && panel_->append_chunk(session, source) == UpdateResult::applied,
                     "pie streaming fixture failed"))
            return false;
        auto* pie = named<wxPanel>(*panel_, "pie");
        if (!require(pie, "pie chart was not projected")) return false;
        pie->Refresh();
        pie->Update();
        auto* button = find_child(*pie, [](wxWindow& window) {
            const auto* candidate = wxDynamicCast(&window, wxButton);
            return candidate && candidate->GetLabelText() == "Show chart values";
        });
        if (!require(button, "pie chart missing values button")) return false;
        command(*button, wxEVT_BUTTON);
        auto* values = wxDynamicCast(
            find_child(*pie, [](wxWindow& window) { return window.GetName() == "Chart values" && window.IsShown(); }),
            wxDataViewListCtrl);
        if (!require(values && values->GetItemCount() == 4 && values->GetColumnCount() == 2
                         && values->GetColumn(0)->GetTitle() == "Category"
                         && values->GetColumn(1)->GetTitle() == "Value" && values->GetTextValue(1, 0) == "South"
                         && values->GetTextValue(1, 1) == "6" && values->GetTextValue(2, 1).empty()
                         && values->GetTextValue(3, 1) == "-1",
                     "pie values grid did not retain original missing and negative values"))
            return false;
        button->SetFocus();
        constexpr std::string_view tail = R"(radial = RadialChart(["First", "Second"], [4, 9])
)";
        if (!require(panel_->append_chunk(session, tail) == UpdateResult::applied
                         && panel_->finish_stream(session) == UpdateResult::applied
                         && named<wxPanel>(*panel_, "pie") == pie && values->IsShown()
                         && wxWindow::FindFocus() == button && named<wxPanel>(*panel_, "radial"),
                     "polar streaming lost chart or values grid identity and focus"))
            return false;
        auto* radial = named<wxPanel>(*panel_, "radial");
        constexpr std::string_view changed =
            R"(pie = PieChart(["North", "South", "Unknown", "Negative"], [8, 2, 0, 1], "donut", "semiCircular")
radial = RadialChart(["First", "Second"], [1, 7])
)";
        if (!require(panel_->apply_edit(session, changed) == UpdateResult::applied
                         && named<wxPanel>(*panel_, "pie") == pie && values->IsShown()
                         && values->GetTextValue(0, 1) == "8" && values->GetTextValue(2, 1) == "0"
                         && named<wxPanel>(*panel_, "radial") == radial,
                     "donut variant edit failed to preserve charts and update values"))
            return false;
        command(*button, wxEVT_BUTTON);
        pie->Refresh();
        pie->Update();
        auto* radial_button = find_child(*radial, [](wxWindow& window) {
            const auto* candidate = wxDynamicCast(&window, wxButton);
            return candidate && candidate->GetLabelText() == "Show chart values";
        });
        if (!require(!values->IsShown() && radial_button, "polar charts did not restore the drawing")) return false;
        radial->Refresh();
        radial->Update();
        command(*radial_button, wxEVT_BUTTON);
        auto* radial_values = wxDynamicCast(
            find_child(*radial,
                       [](wxWindow& window) { return window.GetName() == "Chart values" && window.IsShown(); }),
            wxDataViewListCtrl);
        return require(radial_values && radial_values->GetItemCount() == 2 && radial_values->GetTextValue(1, 1) == "7",
                       "radial chart values did not reflect the edit");
    }

    bool verify_point_charts() {
        const auto session = panel_->begin_stream();
        constexpr std::string_view source = R"(root = Stack([scatter, radar, stack])
scatter = ScatterChart([ScatterSeries("A", [Point(-3, 4, 5), Point(2, 0), Point(null, 1)]), ScatterSeries("B", [Point(0, -6, -4)])], "Time", "Score")
)";
        if (!require(session && panel_->append_chunk(session, source) == UpdateResult::applied,
                     "scatter streaming fixture failed"))
            return false;
        auto* chart = named<wxPanel>(*panel_, "scatter");
        if (!require(chart, "scatter chart was not projected")) return false;
        chart->Refresh();
        chart->Update();
        const auto open_values = [](wxPanel& chart) {
            auto* button = find_child(chart, [](wxWindow& window) {
                const auto* candidate = wxDynamicCast(&window, wxButton);
                return candidate && candidate->GetLabelText() == "Show chart values";
            });
            if (button) command(*button, wxEVT_BUTTON);
            return button;
        };
        const auto grid = [](wxPanel& chart) {
            return wxDynamicCast(
                find_child(chart,
                           [](wxWindow& window) { return window.GetName() == "Chart values" && window.IsShown(); }),
                wxDataViewListCtrl);
        };
        auto* button = open_values(*chart);
        auto* values = grid(*chart);
        if (!require(button && values && values->GetColumnCount() == 4 && values->GetItemCount() == 3
                         && values->GetColumn(0)->GetTitle() == "Dataset" && values->GetTextValue(0, 0) == "A"
                         && values->GetTextValue(0, 1) == "-3" && values->GetTextValue(1, 3).empty()
                         && values->GetTextValue(2, 0) == "B" && values->GetTextValue(2, 3) == "-4",
                     "scatter grid lost signed coordinates, dataset names or optional sizes"))
            return false;
        button->SetFocus();
        constexpr std::string_view tail =
            R"(radar = RadarChart(["Quality", "Speed", "Price"], [Series("One", [-2, null, 5]), Series("Two", [2, 3, 4])])
stack = SingleStackedBarChart(["North", "South", "West"], [5, 3, 2])
)";
        if (!require(panel_->append_chunk(session, tail) == UpdateResult::applied
                         && panel_->finish_stream(session) == UpdateResult::applied
                         && named<wxPanel>(*panel_, "scatter") == chart && values->IsShown()
                         && wxWindow::FindFocus() == button && named<wxPanel>(*panel_, "radar")
                         && named<wxPanel>(*panel_, "stack"),
                     "scatter streaming lost values-grid identity or focus"))
            return false;
        auto* radar = named<wxPanel>(*panel_, "radar");
        auto* stack = named<wxPanel>(*panel_, "stack");
        constexpr std::string_view changed =
            R"(scatter = ScatterChart([ScatterSeries("A", [Point(-9, 4, 8), Point(2, 0)]), ScatterSeries("B", [Point(0, -6)])], "Time", "Score")
radar = RadarChart(["Quality", "Speed", "Price"], [Series("One", [-4, null, 8]), Series("Two", [2, 3, 4])])
stack = SingleStackedBarChart(["North", "South", "West"], [6, 0, null])
)";
        if (!require(panel_->apply_edit(session, changed) == UpdateResult::applied
                         && named<wxPanel>(*panel_, "scatter") == chart && values->IsShown()
                         && values->GetTextValue(0, 1) == "-9" && values->GetTextValue(0, 3) == "8"
                         && named<wxPanel>(*panel_, "radar") == radar && named<wxPanel>(*panel_, "stack") == stack,
                     "point-chart edit failed to preserve controls and update scatter samples"))
            return false;
        command(*button, wxEVT_BUTTON);
        chart->Refresh();
        chart->Update();
        radar->Refresh();
        radar->Update();
        if (!require(open_values(*radar), "radar chart missing values control")) return false;
        const auto* radar_values = grid(*radar);
        if (!require(radar_values && radar_values->GetItemCount() == 3 && radar_values->GetTextValue(0, 1) == "-4"
                         && radar_values->GetTextValue(1, 1).empty(),
                     "radar chart lost signed and missing samples"))
            return false;
        stack->Refresh();
        stack->Update();
        if (!require(open_values(*stack), "single stacked bar missing values control")) return false;
        const auto* stack_values = grid(*stack);
        return require(stack_values && stack_values->GetItemCount() == 3 && stack_values->GetTextValue(0, 1) == "6"
                           && stack_values->GetTextValue(1, 1) == "0" && stack_values->GetTextValue(2, 1).empty(),
                       "single stacked bar lost original data");
    }

    // A chart plot is one focusable part. The arrow keys walk its categories, slices or points,
    // and assistive technology hears each one as the tooltip would show it.
    bool verify_chart_keyboard() {
        const auto session = panel_->begin_stream();
        constexpr std::string_view source = R"(root = Stack([bars, pie, scatter, blank])
bars = BarChart(["Q1", "Q2", "Q3"], [Series("Score", [2, -3, null]), Series("Goal", [12500, 4, 5])], "grouped", "Quarter", "Score", 170)
pie = PieChart(["North", "South"], [4, 6])
scatter = ScatterChart([ScatterSeries("A", [Point(1, 2)])], "Time", "Score")
blank = BarChart(["A"], [Series("Nothing", [null])])
)";
        if (!require(session && panel_->append_chunk(session, source) == UpdateResult::applied
                         && panel_->finish_stream(session) == UpdateResult::applied,
                     "chart keyboard fixture failed"))
            return false;
        wxTheApp->Yield(true);
        const auto plot_of = [this](const char* name) -> wxWindow* {
            auto* chart = named<wxPanel>(*panel_, name);
            return chart ? find_child(*chart, [](wxWindow& window) { return window.GetName() == "Chart plot"; })
                         : nullptr;
        };
        auto* bars = plot_of("bars");
        auto* pie = plot_of("pie");
        auto* scatter = plot_of("scatter");
        auto* blank = plot_of("blank");
        if (!require(bars && pie && scatter && blank, "chart plots are missing")) return false;
        for (auto* plot : {bars, pie, scatter}) {
            plot->Refresh();
            plot->Update();
        }
        const auto reads = [](wxWindow& plot, std::string_view name) {
            return wait_for([&] {
#if defined(__WXGTK3__)
                const auto exposed = accessible(plot);
                return exposed.role == "chart" && exposed.name == name;
#else
                return plot.GetLabel() == wxString::FromUTF8(name.data(), name.size());
#endif
            });
        };
        if (!require(bars->AcceptsFocusFromKeyboard() && !blank->AcceptsFocusFromKeyboard()
                         && reads(*bars, "Bar chart"),
                     "a chart plot with values was not a focusable chart"))
            return false;
        if (!require(focus_for_keys(*bars) && simulator_.Char(WXK_RIGHT)
                         && reads(*bars, "Bar chart, Q1, Score: 2, Goal: 12,500"),
                     "Right did not read the first category with grouped thousands"))
            return false;
        if (!require(simulator_.Char(WXK_RIGHT) && reads(*bars, "Bar chart, Q2, Score: -3, Goal: 4"),
                     "Right did not move to the next category"))
            return false;
        if (!require(simulator_.Char(WXK_END) && reads(*bars, "Bar chart, Q3, Score: No data, Goal: 5"),
                     "End did not read the last category and its missing value"))
            return false;
        if (!require(simulator_.Char(WXK_HOME) && reads(*bars, "Bar chart, Q1, Score: 2, Goal: 12,500"),
                     "Home did not return to the first category"))
            return false;
        constexpr std::string_view edit =
            R"(bars = BarChart(["Q1", "Q2", "Q3"], [Series("Score", [7, -3, null]), Series("Goal", [12500, 4, 5])], "grouped", "Quarter", "Score", 170))";
        if (!require(panel_->apply_edit(session, edit) == UpdateResult::applied && plot_of("bars") == bars
                         && wxWindow::FindFocus() == bars && reads(*bars, "Bar chart, Q1, Score: 7, Goal: 12,500"),
                     "a value streamed under the keyboard was not read again"))
            return false;
        if (!require(simulator_.Char(WXK_ESCAPE) && reads(*bars, "Bar chart") && wxWindow::FindFocus() == bars,
                     "Escape did not clear the chosen category"))
            return false;
        auto* values = find_child(*named<wxPanel>(*panel_, "bars"), [](wxWindow& window) {
            const auto* button = wxDynamicCast(&window, wxButton);
            return button && button->GetLabelText() == "Show chart values";
        });
        if (!require(values && simulator_.Char(WXK_TAB)
                         && wait_for([values] { return wxWindow::FindFocus() == values; }),
                     "Tab did not leave the chart plot for its values button"))
            return false;
        if (!require(focus_for_keys(*pie) && simulator_.Char(WXK_LEFT) && reads(*pie, "Pie chart, South: 6"),
                     "Left did not start a pie chart from its last slice"))
            return false;
        return require(focus_for_keys(*scatter) && simulator_.Char(WXK_DOWN)
                           && reads(*scatter, "Scatter chart, A, Time: 1, Score: 2"),
                       "Down did not read a scatter point with its axis names");
    }

    // A chart tooltip floats over the page as upstream portals it, so it can reach past the
    // plot, and lets the pointer through to the plot beneath it. Past ten items it lists five
    // and offers the rest, which a click, or Enter from the keyboard, lists in full.
    bool verify_chart_tooltip() {
        const auto session = panel_->begin_stream();
        std::string series;
        constexpr std::array names{"Alpha", "Beta",  "Gamma", "Delta", "Epsilon", "Zeta",
                                   "Eta",   "Theta", "Iota",  "Kappa", "Lambda",  "Mu"};
        for (std::size_t index = 0; index < names.size(); ++index) {
            const auto value = std::to_string(index + 1);
            series +=
                (index ? ", " : "") + std::string("Series(\"") + names[index] + "\", [" + value + ", " + value + "])";
        }
        const auto source = "root = Stack([many, below])\nmany = LineChart([\"Jan\", \"Feb\"], [" + series
            + "], \"linear\", \"Month\", \"Score\", 220)\nbelow = BarChart([\"A\"], [Series(\"One\", [1])])\n";
        if (!require(session && panel_->append_chunk(session, source) == UpdateResult::applied
                         && panel_->finish_stream(session) == UpdateResult::applied,
                     "chart tooltip fixture failed"))
            return false;
        wxTheApp->Yield(true);
        auto* chart = named<wxPanel>(*panel_, "many");
        auto* plot =
            chart ? find_child(*chart, [](wxWindow& window) { return window.GetName() == "Chart plot"; }) : nullptr;
        if (!require(plot, "the chart plot is missing")) return false;
        const auto tooltip = [this]() {
            return find_child(*panel_, [](wxWindow& window) { return window.GetName() == "openui-chart-tooltip"; });
        };
        const auto shown = [&] {
            auto* tip = tooltip();
            return tip && tip->IsShown() ? tip : nullptr;
        };
        const auto reads = [&](std::string_view text) {
            return wait_for([&] {
                auto* tip = shown();
                return tip && tip->GetLabel() == wxString::FromUTF8(text.data(), text.size());
            });
        };
        const auto pointer_at = [&](wxPoint screen) {
            simulator_.MouseMove(screen);
            for (int step = 0; step < 10; ++step) wxTheApp->Yield(true);
        };
        // The plot lays out its parts as it paints.
        plot->Refresh();
        plot->Update();
        const auto plot_rect = plot->GetScreenRect();
        pointer_at(plot->ClientToScreen({plot->GetClientSize().x / 4, plot->GetClientSize().y * 3 / 5}));
        constexpr std::string_view five = "Jan, Alpha: 1, Beta: 2, Gamma: 3, Delta: 4, Epsilon: 5";
        if (!require(reads(std::string(five) + ", Click to view all 7"),
                     "pointing at a category did not list five items and offer the other seven"))
            return false;
        auto* tip = shown();
        if (!require(tip->GetParent() == panel_ && !tip->AcceptsFocusFromKeyboard()
                         && !plot_rect.Contains(tip->GetScreenRect()),
                     "the tooltip does not float over the page, or takes focus"))
            return false;
        // Over the part of the tooltip that covers the plot, the plot still has the pointer.
        const auto covered = tip->GetScreenRect().Intersect(plot_rect);
        if (!require(!covered.IsEmpty(), "the tooltip does not cover any of the plot")) return false;
        pointer_at(covered.GetTopLeft() + wxPoint(covered.width / 2, std::min(covered.height / 2, 4)));
        if (!require(wait_for([&] {
                         auto* now = shown();
                         return now && (now->GetLabel().StartsWith("Jan, ") || now->GetLabel().StartsWith("Feb, "));
                     }),
                     "the tooltip kept the pointer from the plot beneath it"))
            return false;
        pointer_at(plot->ClientToScreen({plot->GetClientSize().x / 4, plot->GetClientSize().y * 3 / 5}));
        if (!require(reads(std::string(five) + ", Click to view all 7") && simulator_.MouseClick()
                         && reads("Jan, Alpha: 1, Beta: 2, Gamma: 3, Delta: 4, Epsilon: 5, Zeta: 6, Eta: 7, Theta: 8, "
                                  "Iota: 9, Kappa: 10, Lambda: 11, Mu: 12"),
                     "a click did not list every item"))
            return false;
        if (!require(simulator_.MouseClick() && reads(std::string(five) + ", Click to view all 7"),
                     "a second click did not list five items again"))
            return false;
        pointer_at(plot_rect.GetBottomRight() + wxPoint(40, 40));
        if (!require(wait_for([&] { return shown() == nullptr; }), "the tooltip stayed after the pointer left"))
            return false;

        // The click left the plot focused, and the keyboard is offered the rest by Enter.
        // Escape lists five again before it puts the tooltip away.
        if (!require(wxWindow::FindFocus() == plot && simulator_.Char(WXK_RIGHT)
                         && reads(std::string(five) + ", Press Enter to view all 7"),
                     "the keyboard was not offered the other seven items"))
            return false;
        if (!require(simulator_.Char(WXK_RETURN)
                         && reads("Jan, Alpha: 1, Beta: 2, Gamma: 3, Delta: 4, Epsilon: 5, "
                                  "Zeta: 6, Eta: 7, Theta: 8, Iota: 9, Kappa: 10, Lambda: 11, Mu: 12"),
                     "Enter did not list every item"))
            return false;
        if (!require(simulator_.Char(WXK_RIGHT)
                         && reads("Feb, Alpha: 1, Beta: 2, Gamma: 3, Delta: 4, Epsilon: 5, "
                                  "Press Enter to view all 7"),
                     "moving on did not list five items of the next category"))
            return false;
        if (!require(simulator_.Char(WXK_RETURN) && simulator_.Char(WXK_ESCAPE)
                         && reads("Feb, Alpha: 1, Beta: 2, Gamma: 3, Delta: 4, Epsilon: 5, Press Enter to view all 7")
                         && simulator_.Char(WXK_ESCAPE) && wait_for([&] { return shown() == nullptr; })
                         && wxWindow::FindFocus() == plot,
                     "Escape did not list five items, then put the tooltip away"))
            return false;
        if (!require(simulator_.Char(WXK_LEFT) && wait_for([&] { return shown() != nullptr; })
                         && simulator_.Char(WXK_TAB) && wait_for([&] { return shown() == nullptr; }),
                     "the tooltip stayed after focus left the plot"))
            return false;

        const auto cleared = panel_->begin_stream();
        return require(cleared && panel_->append_chunk(cleared, "root = Stack([])\n") == UpdateResult::applied
                           && panel_->finish_stream(cleared) == UpdateResult::applied
                           && wait_for([&] { return tooltip() == nullptr; }),
                       "the tooltip outlived its chart");
    }

    // A horizontal bar chart keeps upstream's fixed rows, and past its height scrolls them under
    // a fixed value axis: by the wheel a row a notch, and to the row the keyboard is on.
    bool verify_horizontal_rows() {
        const auto session = panel_->begin_stream();
        std::string names;
        std::string values;
        for (int index = 0; index < 40; ++index) {
            names += (index ? ", " : "") + std::string("\"Region ") + std::to_string(index) + "\"";
            values += (index ? ", " : "") + std::to_string(index + 1);
        }
        const auto source = "root = Stack([rows])\nrows = HorizontalBarChart([" + names + "], [Series(\"Visits\", ["
            + values + "])])\n";
        if (!require(session && panel_->append_chunk(session, source) == UpdateResult::applied
                         && panel_->finish_stream(session) == UpdateResult::applied,
                     "horizontal rows fixture failed"))
            return false;
        wxTheApp->Yield(true);
        auto* chart = named<wxPanel>(*panel_, "rows");
        auto* plot =
            chart ? find_child(*chart, [](wxWindow& window) { return window.GetName() == "Chart plot"; }) : nullptr;
        if (!require(plot && plot->GetSize().y <= plot->FromDIP(600), "a long horizontal chart grew past its cap"))
            return false;
        const auto row_under_pointer = [&](wxPoint at) -> wxString {
            plot->Refresh();
            plot->Update();
            simulator_.MouseMove(plot->ClientToScreen(at));
            for (int step = 0; step < 10; ++step) wxTheApp->Yield(true);
            wxString row;
            wait_for([&] {
                auto* tip =
                    find_child(*panel_, [](wxWindow& window) { return window.GetName() == "openui-chart-tooltip"; });
                if (!tip || !tip->IsShown()) return false;
                row = tip->GetLabel().BeforeFirst(',');
                return true;
            });
            return row;
        };
        // A tooltip already up names the row it showed until the pointer's motion arrives, so a
        // known row is waited for rather than read at once.
        const auto points_at = [&](wxPoint at, const wxString& row) {
            plot->Refresh();
            plot->Update();
            simulator_.MouseMove(plot->ClientToScreen(at));
            return wait_for([&] {
                auto* tip =
                    find_child(*panel_, [](wxWindow& window) { return window.GetName() == "openui-chart-tooltip"; });
                return tip && tip->IsShown() && tip->GetLabel().BeforeFirst(',') == row;
            });
        };
        // Near the foot of the plot, above the value axis.
        const wxPoint low{plot->GetClientSize().x / 3, plot->GetClientSize().y - plot->FromDIP(60)};
        const auto before = row_under_pointer(low);
        long first = -1;
        if (!require(before.StartsWith("Region ") && before.Mid(7).ToLong(&first) && first > 0 && first < 20,
                     "the chart did not keep its rows at their own height"))
            return false;
        const auto scroll_button = [&](const char* name) {
            return wxDynamicCast(find_child(*plot, [name](wxWindow& window) { return window.GetName() == name; }),
                                 wxButton);
        };
        auto* scroll_up = scroll_button("Scroll up");
        auto* scroll_down = scroll_button("Scroll down");
        if (!require(scroll_up && scroll_down
                         && wait_for([&] { return scroll_down->IsShown() && !scroll_up->IsShown(); }),
                     "the rows did not offer only Scroll down at the top"))
            return false;
        for (int notch = 0; notch < 60; ++notch) {
            wxMouseEvent wheel(wxEVT_MOUSEWHEEL);
            wheel.m_wheelAxis = wxMOUSE_WHEEL_VERTICAL;
            wheel.m_wheelRotation = -120;
            wheel.m_wheelDelta = 120;
            wheel.m_linesPerAction = 3;
            wheel.SetEventObject(plot);
            plot->GetEventHandler()->ProcessEvent(wheel);
        }
        if (!require(points_at(low + wxPoint(1, 0), "Region 39"), "the wheel did not scroll to the last row")) {
            return false;
        }
        if (!require(wait_for([&] { return scroll_up->IsShown() && !scroll_down->IsShown(); }),
                     "the rows did not offer only Scroll up at the end"))
            return false;
        // Scroll up snaps to the row boundary above, as upstream's button does: first the one
        // the part-scrolled end passed, then a whole row.
        command(*scroll_up, wxEVT_BUTTON);
        command(*scroll_up, wxEVT_BUTTON);
        // A point of its own, so the pointer moves there and on to the next check's point.
        if (!require(points_at(low + wxPoint(2, 0), "Region 38") && wait_for([&] { return scroll_down->IsShown(); }),
                     "Scroll up did not move the rows back a row"))
            return false;
        // The keyboard's row is read once its key arrives.
        if (!require(focus_for_keys(*plot), "the horizontal chart did not take focus")) return false;
        if (!require(simulator_.Char(WXK_HOME)
                         && wait_for([&] { return plot->GetLabel().StartsWith("Horizontal bar chart, Region 0, "); }),
                     "Home did not move the chart's keyboard row to the first"))
            return false;
        if (!require(points_at(low, before), "Home did not scroll back to the first row")) return false;
        const auto cleared = panel_->begin_stream();
        return require(cleared && panel_->append_chunk(cleared, "root = Stack([])\n") == UpdateResult::applied
                           && panel_->finish_stream(cleared) == UpdateResult::applied,
                       "horizontal rows teardown failed");
    }

    // Markdown renders as native blocks: wrapping labels with Pango styles, list markers,
    // quotes, highlighted code and inert markup. Streamed text keeps the blocks it had.
    bool verify_markdown() {
        const auto session = panel_->begin_stream();
        constexpr std::string_view source = R"OPENUI(root = Stack([field, summary, md])
field = Input("name", "Name")
summary = TextContent("**Summary** & <safe>", "large-heavy")
md = MarkDownRenderer("# Overview\n**Bold** *italic* `code`\n\n- List\n\n> Quote\n\n[Docs](https://example.invalid) <script>literal</script> ![Alt](file:///secret)\n\n```js\nlet a = 1\n```\n\n*unfinished)OPENUI";
        if (!require(session && panel_->append_chunk(session, source) == UpdateResult::applied,
                     "Markdown streaming fixture failed"))
            return false;
        auto* field = named<wxTextCtrl>(*panel_, "field");
        auto* md = named<wxPanel>(*panel_, "md");
        auto* summary = named<wxPanel>(*panel_, "summary");
        auto* summary_text = summary ? text_with(*summary, "Summary & <safe>") : nullptr;
        if (!require(field && md && summary_text && summary->GetLabel() == "Summary & <safe>"
                         && summary_text->GetFont().GetWeight() == wxFONTWEIGHT_BOLD,
                     "Markdown and formatted native text were not materialized"))
            return false;
        auto* heading = text_with(*md, "Overview");
        auto* styled = text_with(*md, "Bold italic code");
        auto* quote = text_with(*md, L"\u201cQuote\u201d");
        auto* linked = text_with(*md, "Docs <script>literal</script> ![Alt](file:///secret)");
        auto* code = wxDynamicCast(
            find_child(*md, [](wxWindow& window) { return wxDynamicCast(&window, wxTextCtrl) != nullptr; }),
            wxTextCtrl);
        const auto blocks = texts(*md);
        if (!require(heading && styled && quote && linked && text_with(*md, L"\u2022") && text_with(*md, "List") && code
                         && code->GetValue() == "let a = 1" && !code->IsEditable() && !blocks.empty()
                         && blocks.back()->GetLabelText() == "*unfinished",
                     "Markdown blocks, inert markup or partial text are incorrect"))
            return false;
#if defined(__WXGTK3__)
        if (!require(markup_of(*heading).Contains("weight=\"600\"")
                         && markup_of(*styled).Contains("<span weight=\"560\">Bold</span>")
                         && markup_of(*styled).Contains("<i>italic</i>") && markup_of(*styled).Contains("background=")
                         && markup_of(*quote).StartsWith("<i>")
                         && markup_of(*linked).Contains("<a href=\"https://example.invalid\">Docs</a>")
                         && markup_of(*linked).Contains("&lt;script&gt;"),
                     "native Markdown styles or links are incorrect"))
            return false;
#endif
        field->SetValue("Edited name");
        field->SetFocus();
        field->SetInsertionPoint(6);
        if (!require(panel_->append_chunk(session, R"OPENUI(*\nMore", "sunk")
)OPENUI") == UpdateResult::applied
                         && panel_->finish_stream(session) == UpdateResult::applied
                         && named<wxPanel>(*panel_, "md") == md && named<wxTextCtrl>(*panel_, "field") == field
                         && wxWindow::FindFocus() == field && field->GetValue() == "Edited name"
                         && field->GetInsertionPoint() == 6 && text_with(*md, "Overview") == heading
                         && text_with(*md, "unfinished More"),
                     "Markdown streaming lost focus, form edits, or block identity"))
            return false;
        if (!require(
                panel_->apply_edit(session, R"OPENUI(md = MarkDownRenderer("# Overview\n**Changed** and `code`", "card")
)OPENUI") == UpdateResult::applied
                    && named<wxPanel>(*panel_, "md") == md && text_with(*md, "Overview") == heading
                    && texts(*md).size() == 2 && md->GetLabel() == "Overview\nChanged and code"
                    && field->GetValue() == "Edited name",
                "completed Markdown edit replaced a block or modified the form"))
            return false;
        return true;
    }

    // TextContent reads GitHub Flavored Markdown: tables, tasks and nested lists, with each
    // newline a line break, and long paragraphs wrap to the width they are given.
    bool verify_text_content_blocks() {
        const auto session = panel_->begin_stream();
        constexpr std::string_view source = R"OPENUI(root = Stack([body])
body = TextContent("A line\nthen the next, in a paragraph long enough to wrap when the panel is narrower than its natural width.\n- [x] Done\n  - Nested\n1. First\n\n| Name | Qty |\n| :--- | --: |\n| Apples | 3 |\n\n---\nVisit https://example.invalid/docs today.")
)OPENUI";
        if (!require(session && panel_->replace_document(session, source) == UpdateResult::applied,
                     "TextContent block fixture failed"))
            return false;
        wxTheApp->Yield(true);
        auto* body = named<wxPanel>(*panel_, "body");
        auto* paragraph = body ? text_with(*body,
                                           "A line\nthen the next, in a paragraph long enough to wrap when the panel "
                                           "is narrower than its natural width.")
                               : nullptr;
        auto* task = body
            ? wxDynamicCast(
                  find_child(*body, [](wxWindow& window) { return wxDynamicCast(&window, wxCheckBox) != nullptr; }),
                  wxCheckBox)
            : nullptr;
        auto* done = body ? text_with(*body, "Done") : nullptr;
        auto* nested = body ? text_with(*body, "Nested") : nullptr;
        std::vector<wxStaticText*> bullets;
        if (body) {
            for (auto* label : texts(*body)) {
                if (label->GetLabelText() == L"\u2022") bullets.push_back(label);
            }
        }
        auto* apples = body ? text_with(*body, "Apples") : nullptr;
        auto* quantity = body ? text_with(*body, "3") : nullptr;
        auto* rule = body
            ? find_child(*body, [](wxWindow& window) { return wxDynamicCast(&window, wxStaticLine) != nullptr; })
            : nullptr;
        if (!require(paragraph && task && task->GetValue() && !task->IsEnabled() && done && nested
                         && bullets.size() == 2 && bullets[1]->GetScreenPosition().x > bullets[0]->GetScreenPosition().x
                         && done->GetScreenPosition().x > task->GetScreenPosition().x && text_with(*body, "1.")
                         && apples && quantity && quantity->GetScreenPosition().x > apples->GetScreenPosition().x
                         && rule && text_with(*body, "Visit https://example.invalid/docs today."),
                     "TextContent lists, tasks, tables or rules did not render natively"))
            return false;
#if defined(__WXGTK3__)
        if (!require(markup_of(*text_with(*body, "Visit https://example.invalid/docs today."))
                         .Contains("<a href=\"https://example.invalid/docs\">"),
                     "a bare web address was not a link"))
            return false;
        // The paragraph asks for a readable width, wraps to the width it is given and never
        // runs past the panel's edge.
        const auto best = paragraph->GetBestSize();
        if (!require(best.x <= paragraph->FromDIP(280) && best.y >= 3 * paragraph->GetCharHeight()
                         && paragraph->GetSize().x <= body->GetClientSize().x
                         && paragraph->GetSize().y >= 2 * paragraph->GetCharHeight(),
                     "a long TextContent paragraph did not wrap"))
            return false;
#endif
        return true;
    }

    // A CodeBlock is highlighted as Prism highlights it in vscDarkPlus, and its copy button
    // puts the code on the clipboard and says so for a second, as upstream's does.
    bool verify_code_block() {
        const auto session = panel_->begin_stream();
        constexpr std::string_view source = R"OPENUI(root = Stack([code])
code = CodeBlock("typescript", "const a = 1; // note")
)OPENUI";
        if (!require(session && panel_->replace_document(session, source) == UpdateResult::applied,
                     "CodeBlock fixture failed"))
            return false;
        auto* view = named<wxPanel>(*panel_, "code");
        auto* text = view
            ? wxDynamicCast(
                  find_child(*view, [](wxWindow& window) { return wxDynamicCast(&window, wxTextCtrl) != nullptr; }),
                  wxTextCtrl)
            : nullptr;
        auto* copy = view
            ? wxDynamicCast(
                  find_child(*view, [](wxWindow& window) { return wxDynamicCast(&window, wxButton) != nullptr; }),
                  wxButton)
            : nullptr;
        wxTextAttr keyword, comment;
        if (!require(text && copy && text->GetValue() == "const a = 1; // note" && !text->IsEditable()
                         && text->GetToolTipText() == "typescript" && copy->GetToolTipText() == "Copy code"
                         && text->GetStyle(1, keyword) && keyword.GetTextColour() == wxColour(0x56, 0x9c, 0xd6)
                         && text->GetStyle(15, comment) && comment.GetTextColour() == wxColour(0x6a, 0x99, 0x55),
                     "CodeBlock was not highlighted with vscDarkPlus colours"))
            return false;
        command(*copy, wxEVT_BUTTON);
        wxString copied;
        if (wxTheClipboard->Open()) {
            wxTextDataObject data;
            if (wxTheClipboard->GetData(data)) copied = data.GetText();
            wxTheClipboard->Close();
        }
        if (!require(copied == "const a = 1; // note" && copy->GetToolTipText() == "Copied to clipboard",
                     "the copy button did not copy the code or say so"))
            return false;
        return require(wait_for([copy] { return copy->GetToolTipText() == "Copy code"; }),
                       "the copy button did not return to Copy code");
    }

    // A link asks the host to open the address, only on a panel that allows open_url, and the
    // default panel reports it as unsupported instead. Links are the GTK labels' own, which a
    // click or Enter activates.
    // Upstream's text is the browser's: a reader selects it and copies it, Tab passes over it
    // to the next control or link, and a clickable card's text belongs to the card.
    bool verify_text_selection() {
#if defined(__WXGTK3__)
        const auto session = panel_->begin_stream();
        if (!require(session
                         && panel_->replace_document(session, R"OPENUI(root = Stack([first, notes, linked, last, cards])
first = Input("first", "First")
notes = TextContent("Read the plan.")
linked = TextContent("See [the guide](https://example.com/guide).")
last = Input("last", "Last")
cards = OverviewCardBlock([OverviewCardItem("a", Text("text", "Card text"))], "grid", true, @ToAssistant("Open"))
)OPENUI") == UpdateResult::applied,
                     "text selection fixture failed"))
            return false;
        const auto text = [this](const wxString& statement, const wxString& value) {
            auto* parent = named<wxPanel>(*panel_, statement);
            return parent ? wxDynamicCast(find_child(*parent,
                                                     [&value](wxWindow& child) {
                                                         auto* item = wxDynamicCast(&child, wxStaticText);
                                                         return item && item->GetLabelText() == value;
                                                     }),
                                          wxStaticText)
                          : nullptr;
        };
        static const auto selectable = gtk<int (*)(void*)>("gtk_label_get_selectable");
        static const auto select = gtk<void (*)(void*, int, int)>("gtk_label_select_region");
        static const auto child_focus = gtk<int (*)(void*, int)>("gtk_widget_child_focus");
        static const auto is_focus = gtk<int (*)(void*)>("gtk_widget_is_focus");
        using Emit = void (*)(void*, const char*, ...);
        static const auto emit = reinterpret_cast<Emit>(dlsym(RTLD_DEFAULT, "g_signal_emit_by_name"));
        auto* notes = text("notes", "Read the plan.");
        auto* linked = text("linked", "See the guide.");
        auto* card = text("cards", "Card text");
        auto* first = named<wxTextCtrl>(*panel_, "first");
        auto* last = named<wxTextCtrl>(*panel_, "last");
        auto* top = wxGetTopLevelParent(panel_);
        if (!require(notes && linked && card && first && last && top && selectable && select && child_focus && is_focus
                         && emit && selectable(notes->GetHandle()) && selectable(linked->GetHandle())
                         && !selectable(card->GetHandle()),
                     "Markdown text is not selectable, or a clickable card's text is"))
            return false;
        // Tab from the first field skips the plain paragraph, stops at the link, then the field.
        constexpr int tab_forward = 0; // GTK_DIR_TAB_FORWARD
        first->SetFocus();
        wxTheApp->Yield(true);
        const bool reaches_link = child_focus(top->GetHandle(), tab_forward) && is_focus(linked->GetHandle());
        // Tab lands on the link itself, ready for Enter, rather than selecting all the text.
        static const auto current_uri = gtk<const char* (*)(void*)>("gtk_label_get_current_uri");
        static const auto bounds = gtk<int (*)(void*, int*, int*)>("gtk_label_get_selection_bounds");
        int start = 0, end = 0;
        const auto* uri = current_uri ? current_uri(linked->GetHandle()) : nullptr;
        const bool on_link = uri && std::string_view(uri) == "https://example.com/guide"
            && !(bounds && bounds(linked->GetHandle(), &start, &end));
        const bool reaches_field = child_focus(top->GetHandle(), tab_forward) && is_focus(last->GetHandle());
        if (!require(
                reaches_link && on_link && reaches_field && !is_focus(notes->GetHandle())
                    && selectable(linked->GetHandle()),
                "Tab stopped at plain text, passed over a link or the next field, or kept a link's text unselectable"))
            return false;
        select(notes->GetHandle(), 0, 4);
        emit(notes->GetHandle(), "copy-clipboard");
        wxString copied;
        if (wxTheClipboard->Open()) {
            wxTextDataObject data;
            if (wxTheClipboard->GetData(data)) copied = data.GetText();
            wxTheClipboard->Close();
        }
        return require(copied == "Read", "selected Markdown text did not copy");
#else
        return true;
#endif
    }

    bool verify_markdown_links() {
        constexpr auto source = R"OPENUI(root = Stack([notes, body])
notes = MarkDownRenderer("See [the guide](https://example.invalid/guide).")
body = TextContent("Read [the plan](https://example.invalid/plan) first.")
)OPENUI";
        const auto blocked_session = panel_->begin_stream();
        if (!require(blocked_session && panel_->replace_document(blocked_session, source) == UpdateResult::applied,
                     "Markdown link fixture failed"))
            return false;
        auto* blocked = named<wxPanel>(*panel_, "notes");
        if (!require(blocked != nullptr, "Markdown link control is missing")) return false;
#if defined(__WXGTK3__)
        const auto before = actions_;
        activate_link(text_with(*blocked, "See the guide."), "https://example.invalid/guide");
        const auto diagnostics = panel_->diagnostics();
        if (!require(actions_ == before
                         && std::ranges::any_of(diagnostics,
                                                [](const Diagnostic& diagnostic) {
                                                    return diagnostic.code == "unsupported-action"
                                                        && diagnostic.statement == "notes";
                                                }),
                     "a link opened without the host allowing open_url"))
            return false;

        RendererOptions options;
        options.allowed_actions = {"open_url"};
        auto* panel = new RendererPanel(this, options);
        panel->Hide();
        std::optional<ActionEvent> opened;
        panel->set_action_handler([&opened](const ActionEvent& action) { opened = action; });
        const auto session = panel->begin_stream();
        auto* notes = session && panel->replace_document(session, source) == UpdateResult::applied
            ? named<wxPanel>(*panel, "notes")
            : nullptr;
        const bool handled =
            notes && activate_link(text_with(*notes, "See the guide."), "https://example.invalid/guide");
        const bool passed = handled && opened && opened->kind == ActionKind::open_url && opened->statement == "notes"
            && opened->parameters_json == R"({"url":"https://example.invalid/guide"})"
            && opened->url == "https://example.invalid/guide" && opened->message.empty();
        opened.reset();
        auto* body = named<wxPanel>(*panel, "body");
        auto* label = body ? text_with(*body, "Read the plan first.") : nullptr;
        const bool label_passed = label && activate_link(label, "https://example.invalid/plan") && opened
            && opened->statement == "body" && opened->url == "https://example.invalid/plan";
        panel->Destroy();
        return require(passed, "an allowed link did not reach the host as open_url")
            && require(label_passed, "a TextContent link was not a native link that opens through the host");
#else
        // Without GTK links the address follows the link text.
        return require(text_with(*blocked, "See the guide (https://example.invalid/guide)."),
                       "a Markdown link did not show its address");
#endif
    }

    // Chips and OptionCards are native toggle buttons and SwitchItems are the platform's own
    // switch; a single choice moves between items but never clears.
    bool verify_toggle_controls() {
        constexpr auto source =
            R"OPENUI(root = Form("prefs", Buttons([save]), [FormControl("Size", size), FormControl("Plan", plan), FormControl("Alerts", alerts)])
size = Chips("size", "single", [small, medium], null, "m")
small = ChipItem("s", "Small", Icon("minus"))
medium = ChipItem("m", "Medium")
plan = OptionCards("plan", "multiple", [starter, team])
starter = OptionCard("starter", "Starter", "Free", Icon("sparkles"))
team = OptionCard("team", "Team", "Unavailable", Icon("users"), true)
alerts = SwitchGroup("alerts", [email], "card")
email = SwitchItem("Email", "A daily digest", "email")
save = Button("Save")
)OPENUI";
        const auto session = panel_->begin_stream();
        if (!require(session && panel_->replace_document(session, source) == UpdateResult::applied,
                     "toggle control fixture failed"))
            return false;
        auto* small = named<wxToggleButton>(*panel_, "small");
        auto* medium = named<wxToggleButton>(*panel_, "medium");
        auto* starter = named<wxToggleButton>(*panel_, "starter");
        auto* team = named<wxToggleButton>(*panel_, "team");
        auto* email = named<wxWindow>(*panel_, "email");
        if (!require(small && medium && starter && team && email && !small->GetValue() && medium->GetValue()
                         && small->GetBitmap().IsOk() && small->GetLabelText() == "Small"
                         && starter->GetLabelText() == "Starter\nFree" && starter->GetBitmap().IsOk()
                         && !team->IsEnabled() && switch_on(*email) == 0,
                     "chips, option cards or a switch did not project as native toggles"))
            return false;
        const auto press = [](wxToggleButton& tile, bool on) {
            tile.SetValue(on);
            command(tile, wxEVT_TOGGLEBUTTON, on ? 1 : 0);
        };
        press(*small, true);
        if (!require(small->GetValue() && !medium->GetValue(), "a single chip choice did not move")) return false;
        press(*small, false);
        if (!require(small->GetValue(), "a single chip choice was cleared")) return false;
        press(*starter, true);
#if defined(__WXGTK3__)
        static const auto emit = gtk<void (*)(void*, const char*, ...)>("g_signal_emit_by_name");
        static const auto accessible = gtk<void* (*)(void*)>("gtk_widget_get_accessible");
        static const auto accessible_name = gtk<const char* (*)(void*)>("atk_object_get_name");
        auto* control = native_switch(*email);
        const auto* name =
            control && accessible && accessible_name ? accessible_name(accessible(control->GetHandle())) : nullptr;
        if (!require(control && control->AcceptsFocusFromKeyboard() && name && std::string_view(name) == "Email",
                     "the switch is not a named, focusable native control"))
            return false;
        // GTK binds Space and Enter on a switch to its activate signal.
        if (emit) emit(control->GetHandle(), "activate");
        // The switch flips at the end of its slide animation.
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (switch_on(*email) != 1 && std::chrono::steady_clock::now() < until) {
            wxTheApp->Yield(true);
            wxMilliSleep(10);
        }
        if (!require(switch_on(*email) == 1, "activating the switch from the keyboard did not flip it")) return false;
#endif
        const auto before = actions_;
        command(*named<wxButton>(*panel_, "save"), wxEVT_BUTTON);
        return require(actions_ == before + 1 && action_
                           && action_->form_json
                               == R"({"prefs":{"alerts":{"componentType":"switch-group","value":{"email":true}},)"
                                  R"("plan":{"componentType":"option-cards","value":["starter"]},)"
                                  R"("size":{"componentType":"chips","value":"s"}}})",
                       "toggle choices did not reach the form");
    }

    // Every Lucide icon draws the same on every desktop, found by name as upstream finds it,
    // and a name no icon answers to shows its category's icon, or a dotted circle, and is reported.
    bool verify_vector_icons() {
        const auto session = panel_->begin_stream();
        if (!require(
                session
                    && panel_->replace_document(
                           session, R"OPENUI(root = Stack([spark, done, done2, reordered, nothing, dot, money, dollar])
spark = Icon("sparkles")
done = Icon("circle-check")
done2 = Icon("CheckCircle2")
reordered = Icon("check-circle")
nothing = Icon("no-such-icon")
dot = Icon("circle-dot")
money = Icon("no-such-icon", "Finance")
dollar = Icon("dollar-sign")
)OPENUI") == UpdateResult::applied,
                "vector icon fixture failed"))
            return false;
        wxTheApp->Yield(true);
        const auto alpha = [this](const char* id) {
            auto* holder = named<wxWindow>(*panel_, id);
            auto* bitmap = holder
                ? wxDynamicCast(
                      find_child(*holder,
                                 [](wxWindow& child) { return wxDynamicCast(&child, wxStaticBitmap) != nullptr; }),
                      wxStaticBitmap)
                : nullptr;
            std::vector<unsigned char> pixels;
            if (!bitmap || !bitmap->IsShown() || !bitmap->GetBitmap().IsOk()) return pixels;
            const auto image = bitmap->GetBitmap().ConvertToImage();
            if (!image.HasAlpha()) return pixels;
            pixels.assign(image.GetAlpha(), image.GetAlpha() + image.GetWidth() * image.GetHeight());
            return pixels;
        };
        const auto inked = [](const std::vector<unsigned char>& pixels) {
            return std::count_if(pixels.begin(), pixels.end(), [](unsigned char value) { return value > 128; });
        };
        const auto diagnosed = [this](std::string_view statement) {
            return std::ranges::any_of(panel_->diagnostics(), [statement](const auto& item) {
                return item.code == "icon-unavailable" && item.statement == statement;
            });
        };
        const auto captioned = [this](const char* id) {
            auto* holder = named<wxWindow>(*panel_, id);
            return holder && find_child(*holder, [](wxWindow& child) {
                       auto* text = wxDynamicCast(&child, wxStaticText);
                       return text && text->IsShown() && text->GetLabelText().StartsWith("Icon unavailable");
                   });
        };
        const auto spark = alpha("spark"), done = alpha("done"), check_circle = alpha("reordered");
        return require(inked(spark) > 20 && inked(done) > 20 && alpha("done2") == done && check_circle != done
                           && inked(check_circle) > 20 && alpha("nothing") == alpha("dot") && inked(alpha("dot")) > 20
                           && alpha("money") == alpha("dollar") && inked(alpha("dollar")) > 20 && !captioned("nothing")
                           && diagnosed("nothing") && diagnosed("money") && !diagnosed("done2") && !diagnosed("dot"),
                       "Lucide icons did not draw, resolve as upstream or fall back to their category");
    }

    // A gallery shows five tiles in upstream's layout and opens a modal preview of every image.
    bool verify_gallery_preview() {
        const auto session = panel_->begin_stream();
        if (!require(session && panel_->replace_document(session, R"OPENUI(root = Stack([trip])
trip = ImageGallery([{src: "asset:wide", alt: "One", details: "First day"}, {src: "asset:tall", alt: "Two"}, {src: "asset:wide", alt: "Three"}, {src: "asset:tall", alt: "Four"}, {src: "asset:wide", alt: "Five"}, {src: "https://example.invalid/six.png", alt: "Six"}, {src: "asset:wide", alt: "Seven"}])
)OPENUI") == UpdateResult::applied,
                     "gallery preview fixture failed"))
            return false;
        wxTheApp->Yield(true);
        auto* gallery = named<wxPanel>(*panel_, "trip");
        auto* show_all = gallery
            ? wxDynamicCast(find_child(*gallery, [](wxWindow& child) { return child.GetName() == "Show all images"; }),
                            wxButton)
            : nullptr;
        std::size_t tiles = 0;
        if (gallery) {
            for (auto* child : gallery->GetChildren()) tiles += wxDynamicCast(child, wxButton) ? 0 : 1;
        }
        if (!require(show_all && show_all->GetLabel() == "Show All" && show_all->GetToolTipText() == "Show all 7 images"
                         && tiles == 5,
                     "a large gallery does not show five tiles and a show-all button"))
            return false;

        // The preview is modal, so it is inspected from inside its own event loop.
        std::vector<wxString> seen;
        std::function<void(int)> inspect = [&](int attempts) {
            wxDialog* preview = nullptr;
            for (auto* window : wxTopLevelWindows) {
                if (window->GetName() == "openui-gallery-preview") preview = wxDynamicCast(window, wxDialog);
            }
            if (!preview || !preview->IsModal()) {
                if (attempts > 0) CallAfter([&inspect, attempts] { inspect(attempts - 1); });
                return;
            }
            const auto text = [preview](const wxString& name) {
                auto* label = wxDynamicCast(
                    find_child(*preview, [&name](wxWindow& child) { return child.GetName() == name; }), wxStaticText);
                return label ? label->GetLabelText() : wxString{};
            };
            seen.push_back(text("Image position"));
            if (auto* next = wxDynamicCast(preview->FindWindow(wxID_FORWARD), wxButton)) command(*next, wxEVT_BUTTON);
            seen.push_back(text("Image position"));
            if (auto* next = wxDynamicCast(preview->FindWindow(wxID_FORWARD), wxButton)) command(*next, wxEVT_BUTTON);
            if (auto* next = wxDynamicCast(preview->FindWindow(wxID_FORWARD), wxButton)) command(*next, wxEVT_BUTTON);
            if (auto* next = wxDynamicCast(preview->FindWindow(wxID_FORWARD), wxButton)) command(*next, wxEVT_BUTTON);
            if (auto* next = wxDynamicCast(preview->FindWindow(wxID_FORWARD), wxButton)) command(*next, wxEVT_BUTTON);
            seen.push_back(text("Image position") + " "
                           + (find_child(*preview,
                                         [](wxWindow& child) {
                                             auto* label = wxDynamicCast(&child, wxStaticText);
                                             return label && label->IsShown()
                                                 && label->GetLabelText() == "Image unavailable: Six";
                                         })
                                  ? "unavailable"
                                  : "shown"));
            preview->EndModal(wxID_CLOSE);
        };
        CallAfter([&inspect] { inspect(20); });
        command(*show_all, wxEVT_BUTTON);
        if (!require(seen.size() == 3 && seen[0] == "1 of 7" && seen[1] == "2 of 7" && seen[2] == "6 of 7 unavailable",
                     "the gallery preview did not step through every image"))
            return false;
        return true;
    }

    bool verify_media() {
        const auto session = panel_->begin_stream();
        constexpr std::string_view source =
            R"OPENUI(root = Stack([field, picture, blocked, localPath, icon, unknown, button, gallery, thumb, iconText, large, badge])
field = Input("name", "Name")
picture = Image("Approved image", imageSource)
blocked = ImageBlock("https://example.invalid/private.png", "Remote image")
localPath = Image("Private file", "file:///etc/passwd")
icon = Icon("check")
unknown = Icon("unrecognized-name")
button = IconButton("Send", Icon("arrow-right"), @ToAssistant("Send image"), null, "large")
gallery = ImageGallery([{src: "asset:wide", alt: "First", details: "Details"}, {src: "https://example.invalid/gallery.png", alt: "Second"}])
thumb = ImageText("asset:wide", "Thumbnail", "Title", "Subtitle", true, "horizontal", 48)
iconText = IconText(Icon("info"), null, null, "Information")
large = ImageTextLarge("asset:tall", "Large", "Banner", "Subtitle")
badge = Tag("Ready", Icon("check"), "lg", "success")
)OPENUI";
        if (!require(session && panel_->append_chunk(session, source) == UpdateResult::applied,
                     "media streaming fixture failed"))
            return false;
        auto* field = named<wxTextCtrl>(*panel_, "field");
        auto* picture = named<wxPanel>(*panel_, "picture");
        auto* blocked = named<wxPanel>(*panel_, "blocked");
        auto* local = named<wxPanel>(*panel_, "localPath");
        auto* icon = named<wxPanel>(*panel_, "icon");
        auto* unknown = named<wxPanel>(*panel_, "unknown");
        auto* button = named<wxButton>(*panel_, "button");
        auto* gallery = named<wxPanel>(*panel_, "gallery");
        const auto bitmap = [](wxWindow& parent) {
            return wxDynamicCast(
                find_child(parent, [](wxWindow& window) { return wxDynamicCast(&window, wxStaticBitmap) != nullptr; }),
                wxStaticBitmap);
        };
        const auto fallback = [](wxWindow& parent, const wxString& label) {
            return find_child(parent,
                              [&label](wxWindow& window) {
                                  const auto* text = wxDynamicCast(&window, wxStaticText);
                                  return text && text->IsShown() && text->GetLabelText() == label;
                              })
                != nullptr;
        };
        const auto diagnosed = [this](std::string_view code, std::string_view statement) {
            for (const auto& item : panel_->diagnostics()) {
                if (item.code == code && item.statement == statement) return true;
            }
            return false;
        };
        // Image and ImageBlock draw their picture across the width, named by its alt text.
        const auto frame = [](wxWindow& parent, const wxString& name) {
            return find_child(parent,
                              [&](wxWindow& child) { return child.GetName() == name && child.GetParent() == &parent; });
        };
        // Upstream's Image keeps 3:2 at the width it is given.
        const auto three_by_two = [](const wxWindow* window) {
            return window && window->IsShown() && window->GetSize().x > 0
                && window->GetSize().y == static_cast<int>(std::lround(window->GetSize().x * 2.0 / 3.0));
        };
        auto* picture_frame = picture ? frame(*picture, "Approved image") : nullptr;
        auto* blocked_frame = blocked ? frame(*blocked, "Remote image") : nullptr;
        // A source still streaming shows nothing, as upstream's hidden img, and is not reported.
        if (!require(field && picture && blocked && local && icon && unknown && button && gallery
                         && three_by_two(picture_frame) && !fallback(*picture, "Image unavailable: Approved image")
                         && !diagnosed("image-unavailable", "picture")
                         && fallback(*blocked, "Image unavailable: Remote image") && blocked_frame
                         && blocked_frame->GetSize().y == blocked_frame->FromDIP(240)
                         && fallback(*local, "Image unavailable: Private file") && bitmap(*icon)
                         && bitmap(*icon)->IsShown() && bitmap(*unknown) && bitmap(*unknown)->IsShown()
                         && !fallback(*unknown, "Icon unavailable: unrecognized-name")
                         && diagnosed("icon-unavailable", "unknown") && button->GetBitmapLabel().IsOk()
                         && !button->IsEnabled() && button->GetLabelText().empty() && button->GetToolTipText() == "Send"
                         && named<wxPanel>(*panel_, "badge") && bitmap(*named<wxPanel>(*panel_, "badge"))
                         && diagnosed("image-unavailable", "blocked")
                         && diagnosed("gallery-image-unavailable", "gallery"),
                     "media policy, fallback, gallery or streaming icon button was incorrect"))
            return false;
        const auto actions_before = actions_;
        command(*button, wxEVT_BUTTON);
        if (!require(actions_ == actions_before, "streaming icon button dispatched an action")) return false;
        field->SetValue("Edited");
        field->SetFocus();
        field->SetInsertionPoint(3);
        if (!require(panel_->append_chunk(session, "imageSource = \"asset:wide\"\n") == UpdateResult::applied
                         && panel_->finish_stream(session) == UpdateResult::applied
                         && named<wxPanel>(*panel_, "picture") == picture
                         && frame(*picture, "Approved image") == picture_frame && three_by_two(picture_frame)
                         && picture_frame->GetSize().x == picture->GetClientSize().x
                         && !fallback(*picture, "Image unavailable: Approved image") && field->GetValue() == "Edited"
                         && field->GetInsertionPoint() == 3 && wxWindow::FindFocus() == field && button->IsEnabled()
                         && !diagnosed("image-unavailable", "picture"),
                     "approved resource did not resolve in place or focus and form state changed"))
            return false;
        auto* thumb = named<wxPanel>(*panel_, "thumb");
        auto* icon_text = named<wxPanel>(*panel_, "iconText");
        auto* large = named<wxPanel>(*panel_, "large");
        // ImageText crops its picture to fill a square, and IconText draws its icon at 16 pixels
        // on a 36 pixel badge, as upstream's avatar and large IconTag. ImageTextLarge spans its
        // whole width with a 180 pixel banner.
        const auto* badge_tile = icon_text && bitmap(*icon_text) ? bitmap(*icon_text)->GetParent() : nullptr;
        auto* banner = large
            ? find_child(*large,
                         [large](wxWindow& child) { return child.GetName() == "Large" && child.GetParent() == large; })
            : nullptr;
        if (!require(thumb && icon_text && large && banner && bitmap(*thumb)->GetBitmap().GetWidth() == 48
                         && bitmap(*thumb)->GetBitmap().GetHeight() == 48 && bitmap(*icon_text)->GetBitmap().IsOk()
                         && banner->IsShown() && banner->GetSize().y == banner->FromDIP(180)
                         && banner->GetSize().x == large->GetClientSize().x
                         && bitmap(*icon_text)->GetBitmap().GetLogicalWidth() == 16 && badge_tile
                         && badge_tile->GetSize() == badge_tile->FromDIP(wxSize(36, 36))
                         && fallback(*gallery, "Image unavailable: Second"),
                     "thumbnail crop, icon badge or composite media projection failed"))
            return false;
        command(*button, wxEVT_BUTTON);
        if (!require(actions_ == actions_before + 1 && action_ && action_->message == "Send image",
                     "enabled icon button did not dispatch its typed action"))
            return false;
        if (!require(panel_->apply_edit(session, R"(imageSource = "asset:tall"
gallery = ImageGallery([{src: "asset:tall", alt: "Only approved"}])
)") == UpdateResult::applied
                         && named<wxPanel>(*panel_, "picture") == picture
                         && frame(*picture, "Approved image") == picture_frame && three_by_two(picture_frame)
                         && !fallback(*picture, "Image unavailable: Approved image")
                         && named<wxPanel>(*panel_, "gallery") == gallery
                         && !diagnosed("gallery-image-unavailable", "gallery"),
                     "media source edit or gallery shrink failed to update in place"))
            return false;
        if (!require(panel_->apply_edit(session, R"(imageSource = "file:///private.png")") == UpdateResult::applied
                         && three_by_two(picture_frame) && fallback(*picture, "Image unavailable: Approved image")
                         && diagnosed("image-unavailable", "picture")
                         && !panel_->register_image("asset:late", wxBitmap(16, 16)),
                     "unapproved replacement displayed a stale bitmap or allowed late resource registration"))
            return false;
        const auto replay = panel_->begin_replay_stream();
        if (!require(replay && panel_->replace_document(replay, R"(root = Stack([picture, button])
picture = ImageBlock("asset:wide", "Replay image")
button = IconButton("Send", Icon("check"), @ToAssistant("Blocked"))
)") == UpdateResult::applied,
                     "media replay fixture failed"))
            return false;
        auto* replay_picture = named<wxPanel>(*panel_, "picture");
        auto* replay_button = named<wxButton>(*panel_, "button");
        // A block at least 480 wide is upstream's 240-pixel band; narrower, its 2:1 picture spans
        // the width inside a 4-pixel border.
        auto* replay_frame = replay_picture ? frame(*replay_picture, "Replay image") : nullptr;
        const auto band = [](const wxWindow& block) {
            const int width = block.GetSize().x, border = block.FromDIP(4);
            return width >= block.FromDIP(480) ? block.FromDIP(240)
                                               : static_cast<int>(std::lround((width - 2 * border) / 2.0)) + 2 * border;
        };
        return require(replay_frame && replay_frame->IsShown() && replay_frame->GetSize().y == band(*replay_frame)
                           && !fallback(*replay_picture, "Image unavailable: Replay image") && replay_button
                           && !replay_button->IsEnabled(),
                       "offline replay lost approved assets or enabled an action");
    }

    bool verify_lists_and_metrics() {
        const auto session = panel_->begin_stream();
        constexpr std::string_view source = R"OPENUI(root = Stack([field, facts, list, metric, price])
field = Input("name", "Name")
facts = EntityList([{left: "Revenue", right: "$12", rightVariant: "number"}, {left: "Status", right: "Ready"}], "default", {left: "Key", right: "Value"}, {left: "Total", right: "$14"})
list = ListBlock([first, late, second], "number")
first = ListItem("First report", "Summary", {src: "asset:wide", alt: "Preview"}, "Read", @ToAssistant("Open first"))
second = ListItem("Second report", "No action")
metric = MetricIndicatorInline("$12", "Today", {direction: "up", value: 5.5})
price = MetricIndicatorWithStrikethrough("$10", "Offer", "$12", {direction: "down", value: 2})
)OPENUI";
        if (!require(session && panel_->append_chunk(session, source) == UpdateResult::applied,
                     "list and metric streaming fixture failed"))
            return false;
        auto* field = named<wxTextCtrl>(*panel_, "field");
        auto* facts = named<wxPanel>(*panel_, "facts");
        auto* list = named<wxPanel>(*panel_, "list");
        auto* first = named<wxPanel>(*panel_, "first");
        auto* second = named<wxPanel>(*panel_, "second");
        auto* metric = named<wxPanel>(*panel_, "metric");
        auto* price = named<wxPanel>(*panel_, "price");
        const auto label = [](wxWindow& parent, const wxString& value) {
            return wxDynamicCast(find_child(parent,
                                            [&value](wxWindow& child) {
                                                auto* item = wxDynamicCast(&child, wxStaticText);
                                                return item && item->IsShown() && item->GetLabelText() == value;
                                            }),
                                 wxStaticText);
        };
        if (!require(field && facts && list && first && second && metric && price,
                     "native list, row or metric was not projected"))
            return false;
        auto* amount = label(*facts, "$12");
        auto* total = label(*facts, "$14");
        auto* previous_value = label(*price, "$12");
        auto* key = label(*facts, "Key");
        auto* revenue = label(*facts, "Revenue");
        auto* value = label(*price, "$10");
        auto* rise = label(*metric, "+5.5%");
        auto* fall = label(*price, "-2%");
        // A Pango size in the markup, in 1024ths of a point.
        const auto size_of = [](wxStaticText& text) {
            const auto markup = markup_of(text);
            long size = 0;
            markup.AfterFirst('"').BeforeFirst('"').ToLong(&size);
            return size;
        };
        // Upstream sets a default list's values heavy with tabular figures for numbers, its
        // footer total at 18 pixels to the body's 16, its header in the secondary colour, and its
        // metric value heavy, with the
        // previous value struck through and a coloured trend without an arrow.
        if (!require(key && revenue && label(*facts, "Total") && amount && total
                         && (amount->GetWindowStyleFlag() & wxALIGN_RIGHT)
                         && markup_of(*amount).Contains("weight=\"560\"") && !markup_of(*revenue).Contains("weight")
                         && markup_of(*amount).Contains("tnum") && !markup_of(*total).Contains("tnum")
                         && size_of(*amount) == size_of(*revenue) && size_of(*total) * 16 == size_of(*revenue) * 18
                         && key->GetForegroundColour() != revenue->GetForegroundColour()
                         && label(*first, "First report") && label(*first, "Summary")
                         && push_button(*first, "Read: First report") && plain(*second) && label(*metric, "$12") && rise
                         && fall && value && markup_of(*value).Contains("weight=\"560\"") && previous_value
                         && markup_of(*previous_value).Contains("<s>")
                         && rise->GetForegroundColour() != fall->GetForegroundColour()
                         && previous_value->GetForegroundColour() != value->GetForegroundColour(),
                     "entity alignment, row actions or metric styling is incorrect"))
            return false;
        field->SetValue("Edited list");
        field->SetFocus();
        field->SetInsertionPoint(3);
        if (!require(panel_->append_chunk(session, R"(late = ListItem("Late report", "Arrived")
)") == UpdateResult::applied
                         && panel_->finish_stream(session) == UpdateResult::applied
                         && named<wxPanel>(*panel_, "first") == first && named<wxPanel>(*panel_, "second") == second
                         && push_button(*first, "Read: First report") && label(*second, "Second report")
                         && named<wxTextCtrl>(*panel_, "field") == field && wxWindow::FindFocus() == field
                         && field->GetValue() == "Edited list" && field->GetInsertionPoint() == 3,
                     "list streaming lost row identity, its action, focus or the field edit"))
            return false;
        const auto before = actions_;
        press_enter(*first);
        if (!require(actions_ == before + 1 && action_ && action_->message == "Open first"
                         && action_->form_name.empty(),
                     "Enter on a list row did not dispatch its page-scoped typed action"))
            return false;
        // A row without an action takes no clicks.
        press_enter(*second);
        if (!require(actions_ == before + 1, "a list row without an action dispatched one")) return false;
        first->SetFocus();
        constexpr std::string_view changed = R"OPENUI(list = ListBlock([second, first, late], "image", "small")
facts = EntityList([{left: "Revenue", right: "$20", rightVariant: "number"}], "small", {left: "Key", right: "Value"}, {left: "Total", right: "$20"})
metric = MetricIndicatorInline("$20", "Today", {direction: "up", value: 0})
price = MetricIndicatorWithStrikethrough("$8", "Sale", "$10", {direction: "down", value: 20})
)OPENUI";
        if (!require(panel_->apply_edit(session, changed) == UpdateResult::applied
                         && named<wxPanel>(*panel_, "list") == list && named<wxPanel>(*panel_, "first") == first
                         && named<wxPanel>(*panel_, "second") == second && push_button(*first, "Read: First report")
                         && wxWindow::FindFocus() == first && named<wxPanel>(*panel_, "facts") == facts
                         && label(*facts, "$20") && !label(*facts, "Key") && !label(*facts, "Total")
                         && named<wxPanel>(*panel_, "metric") == metric && label(*metric, "+0%")
                         && named<wxPanel>(*panel_, "price") == price && label(*price, "$8") && label(*price, "$10")
                         && markup_of(*label(*price, "$10")).Contains("<s>") && label(*price, "-20%"),
                     "list reorder, image variant, compact entity rows or metric edit lost state"))
            return false;
        if (!require(panel_->apply_edit(
                         session, R"(first = ListItem("First report", "Summary", {src: "asset:wide", alt: "Preview"}))")
                             == UpdateResult::applied
                         && named<wxPanel>(*panel_, "first") == first && plain(*first)
                         && wxWindow::FindFocus() != first,
                     "removing a list action left its row clickable or holding focus"))
            return false;
        press_enter(*first);
        if (!require(actions_ == before + 1, "removed list action was dispatched")) return false;
        const auto replay = panel_->begin_replay_stream();
        if (!require(replay && panel_->replace_document(replay, R"(root = ListBlock([item])
item = ListItem("Replay item", null, null, "Read", @ToAssistant("Blocked"))
)") == UpdateResult::applied,
                     "list replay fixture failed"))
            return false;
        auto* replay_item = named<wxPanel>(*panel_, "item");
        if (!require(replay_item && !replay_item->AcceptsFocus(), "list action was enabled in replay")) return false;
        press_enter(*replay_item);
        return require(actions_ == before + 1, "a replayed list row dispatched its action");
    }

    // A real pointer click in the middle of a window, through the windowing system.
    bool click(wxWindow& window) {
        const auto area = window.GetScreenRect();
        if (!simulator_.MouseMove(area.GetPosition() + wxSize(area.width / 2, area.height / 2))) return false;
        wxTheApp->Yield(true);
        return simulator_.MouseClick();
    }

    // Focuses a window and waits for the toolkit to deliver the focus. FindFocus reports a
    // requested focus at once, but Tab moves on from the focus the toolkit last delivered.
    bool focus_for_keys(wxWindow& window) {
        focus_arrived_ = false;
        window.Bind(wxEVT_SET_FOCUS, &CatalogFrame::on_focus_arrived, this);
        window.SetFocus();
        const bool arrived = wait_for([this] { return focus_arrived_; });
        window.Unbind(wxEVT_SET_FOCUS, &CatalogFrame::on_focus_arrived, this);
        return arrived;
    }

    void on_focus_arrived(wxFocusEvent& event) {
        focus_arrived_ = true;
        event.Skip();
    }

    bool verify_cards() {
        timer_.Stop();
        const auto session = panel_->begin_stream();
        constexpr std::string_view source = R"OPENUI(root = Stack([field, snippets, overview])
field = Input("name", "Name")
snippets = SnippetCardBlock([SnippetCardItem("north", north, northValue), SnippetCardItem("south", south, southValue), late], "grid", false, @ToAssistant("Show report", "Existing"), 12)
north = IconText(Icon("check"), null, null, "North", "Region")
northValue = BoldText("number", "$12")
south = ImageText("asset:wide", "South preview", "South")
southValue = Text("number", "$21")
overview = OverviewCardBlock([OverviewCardItem("revenue", revenue, revenueMetric), OverviewCardItem("cost", cost), OverviewCardItem("orders", orders), OverviewCardItem("margin", margin)], "carousel", true, @ToAssistant("Open metric"), "6px")
revenue = Text("text", "Revenue", "Current")
revenueMetric = MetricIndicatorInline("$33", "Total", {direction: "up", value: 5})
cost = Text("text", "Costs")
orders = Text("text", "Orders")
margin = Text("text", "Margin")
)OPENUI";
        if (!require(session && panel_->append_chunk(session, source) == UpdateResult::applied,
                     "card streaming fixture failed"))
            return false;
        wxTheApp->Yield(true);
        auto* field = named<wxTextCtrl>(*panel_, "field");
        auto* snippets = named<wxPanel>(*panel_, "snippets");
        auto* overview = named<wxPanel>(*panel_, "overview");
        auto* north = named<wxPanel>(*panel_, "north");
        auto* south = named<wxPanel>(*panel_, "south");
        auto* revenue = named<wxPanel>(*panel_, "revenue");
        auto* metric = named<wxPanel>(*panel_, "revenueMetric");
        if (!require(field && snippets && overview && north && south && revenue && metric,
                     "native card blocks or child components did not project"))
            return false;
        auto* north_card = north->GetParent();
        auto* south_card = south->GetParent();
        auto* revenue_card = revenue->GetParent();
        const auto track = [](wxWindow& parent) {
            return wxDynamicCast(
                find_child(parent, [](wxWindow& child) { return wxDynamicCast(&child, wxScrolledWindow) != nullptr; }),
                wxScrolledWindow);
        };
        auto* snippet_track = track(*snippets);
        auto* overview_track = track(*overview);
        auto* snippet_grid = snippet_track ? snippet_track->GetSizer() : nullptr;
        auto* overview_grid = overview_track ? overview_track->GetSizer() : nullptr;
        // Upstream's carousel cards keep one width, 240 pixels for an overview.
        const auto card_width = [overview_grid](std::size_t index) {
            return overview_grid->GetItem(index)->GetWindow()->GetSize().x;
        };
        if (!require(!north_card->AcceptsFocus() && !revenue_card->AcceptsFocus() && snippet_grid
                         && snippet_grid->GetItemCount() == 2 && card_rows(*snippet_grid) == std::vector{2}
                         && card_spacing(*snippet_grid) == snippets->FromDIP(12) && overview_grid
                         && overview_grid->GetItemCount() == 4 && card_rows(*overview_grid) == std::vector{4}
                         && card_width(0) == overview->FromDIP(240)
                         && card_width(3) == card_width(0)
                         // Gaps below 10 pixels hold, and upstream's track pads by space-2xs.
                         && card_spacing(*overview_grid) == overview->FromDIP(6)
                         && overview_grid->GetItem(std::size_t{0})->GetWindow()->GetPosition().y
                             == overview->FromDIP(4),
                     "card grid, carousel, gaps or streaming action state is incorrect"))
            return false;
        overview_track->Scroll(overview->FromDIP(60), 0);
        const auto carousel_offset = overview_track->GetViewStart().x;
        if (!require(overview_track->GetVirtualSize().x > overview_track->GetClientSize().x && carousel_offset > 0,
                     "overview carousel could not scroll horizontally"))
            return false;
        const auto before = actions_;
        press_enter(*north_card);
        if (!require(actions_ == before, "streaming card dispatched an action")) return false;
        field->SetValue("Edited cards");
        field->SetFocus();
        field->SetInsertionPoint(3);
        if (!require(
                panel_->append_chunk(
                    session,
                    R"(late = SnippetCardItem("east", IconText(Icon("info"), null, null, "East"), Text("number", "$7"))
)") == UpdateResult::applied
                    && panel_->finish_stream(session) == UpdateResult::applied
                    && named<wxPanel>(*panel_, "snippets") == snippets && named<wxPanel>(*panel_, "north") == north
                    && north->GetParent() == north_card && south->GetParent() == south_card
                    && snippet_grid->GetItemCount() == 3 && card_rows(*snippet_grid) == std::vector{2, 1}
                    && push_button(*north_card, "North") && push_button(*revenue_card, "Revenue")
                    && overview_track->GetViewStart().x == carousel_offset && field->GetValue() == "Edited cards"
                    && field->GetInsertionPoint() == 3 && wxWindow::FindFocus() == field,
                "late card streaming lost grid, item identity, focus or field edit"))
            return false;
        press_enter(*north_card);
        if (!require(
                actions_ == before + 1 && action_ && action_->message == "Show report"
                    && action_->context_json
                        == R"CTX("Existing\nSelected item: {\"itemIndex\":0,\"itemId\":\"north\",\"itemTitle\":\"North\",\"itemSubtitle\":\"Region\",\"itemValue\":\"$12\"}")CTX",
                "snippet action did not attach the current item context"))
            return false;
        north_card->SetFocus();
        constexpr std::string_view changed =
            R"OPENUI(snippets = SnippetCardBlock([SnippetCardItem("south", south, southValue), SnippetCardItem("north", north, northValue), late], "grid", true, @ToAssistant("Show report"), "4px")
northValue = BoldText("number", "$19")
overview = OverviewCardBlock([OverviewCardItem("revenue", revenue, revenueMetric), OverviewCardItem("cost", cost), OverviewCardItem("orders", orders), OverviewCardItem("margin", margin)], "grid", false, @ToAssistant("Open metric"), 6)
revenueMetric = MetricIndicatorInline("$44", "Total", {direction: "up", value: 8})
)OPENUI";
        if (!require(panel_->apply_edit(session, changed) == UpdateResult::applied
                         && named<wxPanel>(*panel_, "north") == north && north->GetParent() == north_card
                         && named<wxPanel>(*panel_, "south") == south && south->GetParent() == south_card
                         && snippet_grid->GetItem(1)->GetWindow() == north_card && wxWindow::FindFocus() == north_card
                         && card_spacing(*snippet_grid) == snippets->FromDIP(4)
                         && named<wxPanel>(*panel_, "overview") == overview && revenue->GetParent() == revenue_card
                         && named<wxPanel>(*panel_, "revenueMetric") == metric
                         && card_rows(*overview_grid) == std::vector{2, 2} && overview_track->GetViewStart().x == 0,
                     "card ID reorder or carousel-to-grid edit replaced a native card or lost focus"))
            return false;
        press_enter(*north_card);
        if (!require(
                actions_ == before + 2
                    && action_->context_json
                        == R"CTX("Selected item: {\"itemIndex\":1,\"itemId\":\"north\",\"itemTitle\":\"North\",\"itemSubtitle\":\"Region\",\"itemValue\":\"$19\"}")CTX",
                "reordered snippet action used stale item context"))
            return false;
        press_enter(*revenue_card);
        if (!require(
                actions_ == before + 3 && action_->message == "Open metric"
                    && action_->context_json
                        == R"CTX("Selected item: {\"itemIndex\":0,\"itemId\":\"revenue\",\"itemTitle\":\"Revenue\",\"itemSubtitle\":\"Current\",\"itemMetricValue\":\"$44\"}")CTX",
                "overview action did not use the edited metric context"))
            return false;
        SetClientSize({FromDIP(460), FromDIP(700)});
        Layout();
        wxTheApp->Yield(true);
        panel_->Layout();
        wxTheApp->Yield(true);
        if (!require(card_rows(*snippet_grid) == std::vector{1, 1, 1}
                         && snippet_grid->GetItem(1)->GetWindow() == north_card && north->GetToolTipText().empty(),
                     "responsive card grid failed to reflow without replacing cards"))
            return false;
        if (!require(
                panel_->apply_edit(
                    session,
                    R"(overview = OverviewCardBlock([OverviewCardItem("revenue", revenue, revenueMetric), OverviewCardItem("cost", cost), OverviewCardItem("orders", orders), OverviewCardItem("margin", margin)], "grid", false, null, 6))")
                        == UpdateResult::applied
                    && revenue->GetParent() == revenue_card && plain(*revenue_card),
                "removing a shared card action replaced the card or left it clickable"))
            return false;
        press_enter(*revenue_card);
        if (!require(actions_ == before + 3, "removed card action reached the host")) return false;
        const auto replay = panel_->begin_replay_stream();
        if (!require(
                replay
                    && panel_->replace_document(
                           replay,
                           R"(root = OverviewCardBlock([OverviewCardItem("a", a), OverviewCardItem("b", Text("text", "B"))], "grid", true, @ToAssistant("Blocked"))
a = Text("text", "A")
)") == UpdateResult::applied,
                "card replay fixture failed"))
            return false;
        auto* replay_title = named<wxPanel>(*panel_, "a");
        if (!require(replay_title && !replay_title->GetParent()->AcceptsFocus(), "card actions enabled in replay")) {
            return false;
        }
        // A snippet side that is cut short shows its full heading and content as a tooltip.
        const auto narrow = panel_->begin_stream();
        if (!require(
                narrow
                    && panel_->replace_document(
                           narrow,
                           R"(root = SnippetCardBlock([SnippetCardItem("wide", wide, Text("number", "$1")), SnippetCardItem("short", brief)], "grid")
wide = IconText(Icon("check"), null, null, "A regional summary whose title runs far past the edge of its snippet card", "Quarter to date")
brief = IconText(Icon("info"), null, null, "Short")
)") == UpdateResult::applied,
                "snippet tooltip fixture failed"))
            return false;
        wxTheApp->Yield(true);
        auto* wide = named<wxPanel>(*panel_, "wide");
        auto* short_title = named<wxPanel>(*panel_, "brief");
        return require(
            wide && short_title
                && wide->GetToolTipText()
                    == "A regional summary whose title runs far past the edge of its snippet card\nQuarter to date"
                && short_title->GetToolTipText().empty(),
            "a cut-short snippet side has no tooltip, or a whole one has one");
    }

    bool verify_rich_cards() {
        const auto session = panel_->begin_stream();
        // The risk card's picture arrives in a later chunk than its title tag.
        constexpr std::string_view head = R"OPENUI(root = Stack([field, contexts, products, places])
field = Input("name", "Name")
contexts = ContextCardBlock([plan, risk], "carousel", true, @ToAssistant("Pick context"), 8)
plan = ContextCardItem("plan", "Plan", "**Ready** now", "gray")
risk = ContextCardItem("risk", Tag("Risk"), "Low", "gray")OPENUI";
        const auto risk_tag = [this] {
            auto* risk = named<wxPanel>(*panel_, "risk");
            return risk ? wxDynamicCast(find_child(*risk,
                                                   [](wxWindow& child) {
                                                       auto* text = wxDynamicCast(&child, wxStaticText);
                                                       return text && text->GetLabelText() == "Risk";
                                                   }),
                                        wxStaticText)
                        : nullptr;
        };
        if (!require(session && panel_->append_chunk(session, head) == UpdateResult::applied && risk_tag()
                         && risk_tag()->GetForegroundColour() != *wxWHITE,
                     "a context card's title tag did not stream in before its picture"))
            return false;
        constexpr std::string_view source = R"OPENUI(, "asset:wide", "Wide sky")
products = CompositeCardBlock([lamp, chair], "grid", false, @ToAssistant("Pick product", "Shop"))
lamp = CompositeCardItem("lamp", ImageText("asset:tall", "Desk lamp", "Lamp", "Brass"), [Text("text", "Warm light"), TagBlock(["New", "Sale"])], {price: MetricIndicatorWithStrikethrough("$40", null, "$55"), button: buy})
buy = Button("Buy", @ToAssistant("Buy lamp"))
chair = CompositeCardItem("chair", Text("text", "Chair"), [], {price: BoldText("number", "$90")})
places = VisualCardBlock([lisbon, coast], "grid", true, @ToAssistant("Pick place"))
lisbon = VisualCardItem(BoldText("number", "Lisbon", "Portugal"), "pt", "asset:wide", Tag("City"), "Tram")
)OPENUI";
        if (!require(panel_->append_chunk(session, source) == UpdateResult::applied,
                     "rich card streaming fixture failed"))
            return false;
        wxTheApp->Yield(true);
        const auto has_text = [](wxWindow& card, const wxString& text) {
            return find_child(card,
                              [&text](wxWindow& child) {
                                  auto* label = wxDynamicCast(&child, wxStaticText);
                                  return label && label->IsShown() && label->GetLabelText().Contains(text);
                              })
                != nullptr;
        };
        const auto has_image = [](wxWindow& card) {
            return find_child(card, [](wxWindow& child) { return wxDynamicCast(&child, wxStaticBitmap) != nullptr; })
                != nullptr;
        };
        const auto grid = [](wxWindow& block) {
            auto* track = wxDynamicCast(
                find_child(block, [](wxWindow& child) { return wxDynamicCast(&child, wxScrolledWindow) != nullptr; }),
                wxScrolledWindow);
            return track ? track->GetSizer() : nullptr;
        };
        auto* field = named<wxTextCtrl>(*panel_, "field");
        auto* contexts = named<wxPanel>(*panel_, "contexts");
        auto* products = named<wxPanel>(*panel_, "products");
        auto* places = named<wxPanel>(*panel_, "places");
        auto* plan = named<wxPanel>(*panel_, "plan");
        auto* risk = named<wxPanel>(*panel_, "risk");
        auto* lamp = named<wxPanel>(*panel_, "lamp");
        auto* chair = named<wxPanel>(*panel_, "chair");
        auto* lisbon = named<wxPanel>(*panel_, "lisbon");
        auto* buy = named<wxButton>(*panel_, "buy");
        if (!require(field && contexts && products && places && plan && risk && lamp && chair && lisbon && buy
                         && buy->GetParent() != lamp && lamp->IsDescendant(buy),
                     "context, composite or visual cards did not project"))
            return false;
        auto* context_grid = grid(*contexts);
        auto* product_grid = grid(*products);
        auto* place_grid = grid(*places);
        if (!require(!plan->AcceptsFocus() && !lamp->AcceptsFocus() && !lisbon->AcceptsFocus() && context_grid
                         && card_rows(*context_grid) == std::vector{2}
                         && card_spacing(*context_grid) == contexts->FromDIP(8) && product_grid
                         && card_rows(*product_grid) == std::vector{2} && place_grid && place_grid->GetItemCount() == 1,
                     "rich card layout or streaming action state is incorrect"))
            return false;
        if (!require(has_text(*plan, "Plan") && has_text(*plan, "Ready") && !has_text(*plan, "**")
                         && has_text(*risk, "Risk") && has_text(*risk, "Low"),
                     "context card title or Markdown body is incorrect"))
            return false;
        if (!require(risk_tag() && risk_tag()->GetForegroundColour() == *wxWHITE,
                     "a tag kept its plain look after its card's picture arrived"))
            return false;
        if (!require(has_image(*lamp) && has_text(*lamp, "Lamp") && has_text(*lamp, "Warm light")
                         && has_text(*lamp, "New") && has_text(*lamp, "$40") && has_text(*lamp, "$55")
                         && has_text(*chair, "$90") && has_text(*lisbon, "City") && has_text(*lisbon, "Lisbon"),
                     "composite or visual card parts are missing"))
            return false;
        const auto before = actions_;
        press_enter(*plan);
        if (!require(actions_ == before, "streaming rich card dispatched an action")) return false;
        field->SetValue("Edited rich cards");
        field->SetFocus();
        field->SetInsertionPoint(4);
        if (!require(panel_->append_chunk(
                         session, R"(coast = VisualCardItem(BoldText("number", "Seaside"), "coast", null, Tag("Coast"))
)") == UpdateResult::applied
                         && panel_->finish_stream(session) == UpdateResult::applied
                         && named<wxPanel>(*panel_, "plan") == plan && named<wxPanel>(*panel_, "lamp") == lamp
                         && named<wxPanel>(*panel_, "lisbon") == lisbon && named<wxButton>(*panel_, "buy") == buy
                         && place_grid->GetItemCount() == 2 && push_button(*plan, "Plan") && push_button(*lamp, "Lamp")
                         && buy->IsEnabled() && field->GetValue() == "Edited rich cards"
                         && field->GetInsertionPoint() == 4 && wxWindow::FindFocus() == field,
                     "late rich card lost card identity, focus or field edit"))
            return false;
        // A click on the card's text is the card's; a click on its Buy button is the button's.
        auto* warm =
            wxDynamicCast(find_child(*lamp,
                                     [](wxWindow& child) {
                                         auto* text = wxDynamicCast(&child, wxStaticText);
                                         return text && text->IsShown() && text->GetLabelText() == "Warm light";
                                     }),
                          wxStaticText);
        if (!require(warm && click(*warm) && wait_for([&] { return actions_ == before + 1; }),
                     "a click on a card's text did not reach it")) {
            return false;
        }
        if (!require(
                actions_ == before + 1 && action_ && action_->message == "Pick product"
                    && action_->context_json
                        == R"CTX("Shop\nSelected item: {\"itemIndex\":0,\"itemId\":\"lamp\",\"itemHeaderTitle\":\"Lamp\",\"itemHeaderSubtitle\":\"Brass\",\"itemHeaderAlt\":\"Desk lamp\",\"itemBodyCount\":2,\"itemFooterPrice\":\"$40\",\"itemFooterButtonLabel\":\"Buy\"}")CTX",
                "composite card action did not attach the upstream item context"))
            return false;
        if (!require(click(*buy) && wait_for([&] { return actions_ == before + 2; }) && action_->message == "Buy lamp",
                     "composite footer button lost its own action"))
            return false;
        wxTheApp->Yield(true);
        if (!require(actions_ == before + 2, "a click on the footer button also selected its card")) return false;
        // Tab reaches the card first, then the controls inside it.
        if (!require(focus_for_keys(*lamp) && simulator_.Char(WXK_TAB)
                         && wait_for([&] { return wxWindow::FindFocus() == buy; }),
                     "Tab did not move from a card to the button inside it"))
            return false;
        auto* coast = named<wxPanel>(*panel_, "coast");
        if (!require(coast && push_button(*coast, "Seaside") && has_text(*coast, "Seaside")
                         && push_button(*lisbon, "Tram"),
                     "late visual card did not project as a named button"))
            return false;
        press_enter(*coast);
        if (!require(
                actions_ == before + 3 && action_->message == "Pick place"
                    && action_->context_json
                        == R"CTX("Selected item: {\"itemIndex\":1,\"itemId\":\"coast\",\"itemTag\":\"Coast\",\"itemBody\":\"Seaside\"}")CTX",
                "visual card action did not attach the upstream item context"))
            return false;
        plan->SetFocus();
        if (!require(
                panel_->apply_edit(
                    session, R"(contexts = ContextCardBlock([risk, plan], "grid", true, @ToAssistant("Pick context"), 8)
plan = ContextCardItem("plan", "Plan", "Updated", null)
)") == UpdateResult::applied
                    && named<wxPanel>(*panel_, "plan") == plan && push_button(*plan, "Plan")
                    && context_grid->GetItem(1)->GetWindow() == plan && wxWindow::FindFocus() == plan
                    && has_text(*plan, "Updated") && !has_text(*plan, "Ready"),
                "context card reorder or tint removal replaced the card or lost focus"))
            return false;
        press_enter(*plan);
        if (!require(
                actions_ == before + 4 && action_->message == "Pick context"
                    && action_->context_json
                        == R"CTX("Selected item: {\"itemIndex\":1,\"itemId\":\"plan\",\"itemTitle\":\"Plan\",\"itemBody\":\"Updated\"}")CTX",
                "edited context card used stale item context"))
            return false;
        const auto replay = panel_->begin_replay_stream();
        if (!require(
                replay
                    && panel_->replace_document(
                           replay,
                           R"(root = CompositeCardBlock([a, CompositeCardItem("b", Text("text", "B"))], "grid", true, @ToAssistant("Blocked"))
a = CompositeCardItem("a", Text("text", "A"), [], {button: Button("Replay buy", @ToAssistant("Blocked buy"))})
)") == UpdateResult::applied,
                "rich card replay fixture failed"))
            return false;
        auto* replay_card = named<wxPanel>(*panel_, "a");
        auto* replay_buy = replay_card
            ? wxDynamicCast(find_child(*replay_card,
                                       [](wxWindow& child) {
                                           auto* button = wxDynamicCast(&child, wxButton);
                                           return button && button->GetLabelText() == "Replay buy";
                                       }),
                            wxButton)
            : nullptr;
        if (!require(replay_card && !replay_card->AcceptsFocus() && replay_buy && !replay_buy->IsEnabled(),
                     "rich card actions enabled in replay"))
            return false;
        // A card picture that cannot be shown is reported, and the card keeps its text.
        const auto missing = panel_->begin_stream();
        if (!require(missing && panel_->replace_document(missing, R"(root = VisualCardBlock([gone])
gone = VisualCardItem(BoldText("number", "Porto"), "po", "asset:missing", Tag("City"), "River")
)") == UpdateResult::applied,
                     "missing card picture fixture failed"))
            return false;
        auto* gone = named<wxPanel>(*panel_, "gone");
        return require(gone && has_text(*gone, "Porto")
                           && std::ranges::any_of(panel_->diagnostics(),
                                                  [](const Diagnostic& diagnostic) {
                                                      return diagnostic.code == "card-image-unavailable"
                                                          && diagnostic.statement == "gone";
                                                  }),
                       "a missing card picture was not reported");
    }

    bool verify_carousel() {
        const auto session = panel_->begin_stream();
        constexpr std::string_view source = R"OPENUI(root = Stack([field, gallery])
field = Input("name", "Name")
gallery = Carousel([[one, open], [two], [three], [four]], "sunk")
one = TextContent("One")
open = Button("Open", @ToAssistant("Open one"))
two = TextContent("Two")
three = TextContent("Three")
four = TextContent("Four")
)OPENUI";
        if (!require(session && panel_->append_chunk(session, source) == UpdateResult::applied,
                     "carousel streaming fixture failed"))
            return false;
        wxTheApp->Yield(true);
        // Upstream floats each paging button over its edge only while there is more to see.
        const auto paging = [](wxWindow& block, const char* tip) {
            return wxDynamicCast(find_child(block,
                                            [tip](wxWindow& child) {
                                                auto* button = wxDynamicCast(&child, wxButton);
                                                return button && button->GetToolTipText() == tip;
                                            }),
                                 wxButton);
        };
        const auto floating = [](const wxButton* button) { return button->GetParent()->IsShown(); };
        auto* gallery = named<wxPanel>(*panel_, "gallery");
        auto* field = named<wxTextCtrl>(*panel_, "field");
        auto* open = named<wxButton>(*panel_, "open");
        auto* one = named<wxWindow>(*panel_, "one");
        auto* four = named<wxWindow>(*panel_, "four");
        auto* track = gallery ? wxDynamicCast(find_child(*gallery,
                                                         [](wxWindow& child) {
                                                             return wxDynamicCast(&child, wxScrolledWindow) != nullptr;
                                                         }),
                                              wxScrolledWindow)
                              : nullptr;
        auto* slides = track ? track->GetSizer() : nullptr;
        auto* previous = gallery ? paging(*gallery, "Previous slide") : nullptr;
        auto* next = gallery ? paging(*gallery, "Next slide") : nullptr;
        if (!require(gallery && field && open && one && four && track && slides && previous && next
                         && slides->GetItemCount() == 4 && card_rows(*slides) == std::vector{4}
                         && one->GetParent() == open->GetParent() && one->GetParent()->GetParent() == track
                         && four->GetParent()->GetParent() == track,
                     "carousel slides or paging buttons did not project"))
            return false;
        auto* first = one->GetParent();
        auto* last = four->GetParent();
        if (!require(first->UseBgCol() && last->UseBgCol() && first->GetSize().x >= gallery->FromDIP(280)
                         && !find_child(*first,
                                        [](wxWindow& child) {
                                            auto* button = wxDynamicCast(&child, wxButton);
                                            return button && button->IsShown() && button->GetLabelText() == "Select";
                                        })
                         && !floating(previous) && floating(next),
                     "carousel slide styling, width or initial paging state is incorrect"))
            return false;
        const auto sunk = first->GetBackgroundColour();
        const auto left = [track](wxWindow& slide) { return track->CalcUnscrolledPosition(slide.GetPosition()).x; };
        const auto view = [track] {
            int unit = 0;
            int unused = 0;
            track->GetScrollPixelsPerUnit(&unit, &unused);
            return track->GetViewStart().x * unit;
        };
        command(*next, wxEVT_BUTTON);
        auto* second = named<wxWindow>(*panel_, "two")->GetParent();
        if (!require(floating(previous) && std::abs(view() - left(*second)) <= track->FromDIP(8),
                     "next did not page to the second slide"))
            return false;
        next->SetFocus();
        for (int step = 0; step < 4 && floating(next); ++step) command(*next, wxEVT_BUTTON);
        if (!require(!floating(next) && floating(previous) && wxWindow::FindFocus() == previous
                         && view() + track->GetClientSize().x >= track->GetVirtualSize().x,
                     "paging to the end left next enabled or lost keyboard focus"))
            return false;
        const auto end = view();
        command(*previous, wxEVT_BUTTON);
        if (!require(view() < end && floating(next), "previous did not page back")) return false;
        const auto paged = view();
        field->SetValue("Edited carousel");
        field->SetFocus();
        field->SetInsertionPoint(3);
        if (!require(panel_->append_chunk(session,
                                          R"(gallery = Carousel([[one, open], [two], [three], [four], [five]], "card")
five = TextContent("Five")
)") == UpdateResult::applied
                         && panel_->finish_stream(session) == UpdateResult::applied,
                     "late carousel slide failed to stream"))
            return false;
        wxTheApp->Yield(true);
        if (!require(named<wxPanel>(*panel_, "gallery") == gallery && slides->GetItemCount() == 5
                         && named<wxWindow>(*panel_, "one")->GetParent() == first
                         && slides->GetItem(std::size_t{0})->GetWindow() == first
                         && first->GetBackgroundColour() != sunk && view() == paged && open->IsEnabled()
                         && field->GetValue() == "Edited carousel" && field->GetInsertionPoint() == 3
                         && wxWindow::FindFocus() == field,
                     "late slide replaced slides, kept the sunk fill, lost the page, focus or field edit"))
            return false;
        // The wheel scrolls the slides only along their axis, as a trackpad or Shift and the wheel
        // do, and the slides then settle with one at the edge, as upstream's scroll snapping.
        const auto wheel = [track](wxMouseWheelAxis axis, int rotation) {
            wxMouseEvent event(wxEVT_MOUSEWHEEL);
            event.m_wheelAxis = axis;
            event.m_wheelRotation = rotation;
            event.m_wheelDelta = 120;
            event.m_linesPerAction = 3;
            event.SetEventObject(track);
            track->GetEventHandler()->ProcessEvent(event);
        };
        const auto settled = [&] {
            const auto at = view();
            for (const auto* slide : {"one", "two", "three", "four", "five"}) {
                if (std::abs(left(*named<wxWindow>(*panel_, slide)->GetParent()) - at) <= 1) return true;
            }
            return false;
        };
        wheel(wxMOUSE_WHEEL_VERTICAL, -120);
        if (!require(view() == paged, "a vertical wheel scrolled the carousel")) return false;
        wheel(wxMOUSE_WHEEL_HORIZONTAL, -120);
        if (!require(view() != paged && wait_for(settled), "a horizontal wheel did not scroll and settle the slides")) {
            return false;
        }
        open->SetFocus();
        if (!require(wait_for([&] { return view() <= left(*first); }),
                     "focusing a slide's control did not scroll it into view")) {
            return false;
        }
        const auto before = actions_;
        command(*open, wxEVT_BUTTON);
        if (!require(actions_ == before + 1 && action_ && action_->message == "Open one",
                     "carousel slide content lost its own action"))
            return false;
        const auto replay = panel_->begin_replay_stream();
        if (!require(replay
                         && panel_->replace_document(replay,
                                                     R"(root = Carousel([[Button("Replay", @ToAssistant("Blocked"))]])
)") == UpdateResult::applied,
                     "carousel replay fixture failed"))
            return false;
        auto* replay_button = wxDynamicCast(find_child(*panel_,
                                                       [](wxWindow& child) {
                                                           auto* button = wxDynamicCast(&child, wxButton);
                                                           return button && button->GetLabelText() == "Replay";
                                                       }),
                                            wxButton);
        return require(replay_button && !replay_button->IsEnabled(), "carousel slide action enabled in replay");
    }

    // A date cell opens upstream's calendar over the page: a click or a key picks a day, and
    // Escape or a click elsewhere closes it without a change.
    bool verify_date_cells(wxWindow& sheet, wxDataViewListCtrl& grid, wxButton& reset, wxStaticText& count) {
        auto* column = grid.GetColumn(3);
        auto* renderer = column ? dynamic_cast<wxDataViewCustomRenderer*>(column->GetRenderer()) : nullptr;
        if (!require(renderer && renderer->GetMode() == wxDATAVIEW_CELL_ACTIVATABLE && column->GetBitmap().IsOk()
                         && grid.GetColumn(0)->GetBitmap().IsOk() && grid.GetTextValue(1, 3).empty(),
                     "date cells do not open a calendar or headers lack type icons"))
            return false;
        const auto popover = [this] {
            return find_child(
                *panel_, [](wxWindow& child) { return child.GetName() == "openui-date-popover" && child.IsShown(); });
        };
        const auto days_of = [](wxWindow& open) {
            return find_child(open, [](wxWindow& child) { return child.GetName() == "openui-calendar-days"; });
        };
        const auto choice_of = [](wxWindow& open, const wxString& name) {
            return wxDynamicCast(find_child(open,
                                            [&name](wxWindow& child) {
                                                return wxDynamicCast(&child, wxChoice) && child.GetName() == name;
                                            }),
                                 wxChoice);
        };
        const auto open = [&](int row) {
            renderer->ActivateCell(grid.GetItemRect(grid.RowToItem(row), column), grid.GetModel(), grid.RowToItem(row),
                                   3, nullptr);
            wxTheApp->Yield(true);
            return popover();
        };
        const auto press = [](wxWindow& target, int key, wxEventType type = wxEVT_KEY_DOWN, bool shift = false) {
            wxKeyEvent event(type);
            event.m_keyCode = key;
            event.m_shiftDown = shift;
            event.SetEventObject(&target);
            target.ProcessWindowEvent(event);
            wxTheApp->Yield(true);
        };

        // An empty date opens on today's month, below its cell, with the keyboard on the days.
        auto* shown = open(1);
        auto* days = shown ? days_of(*shown) : nullptr;
        const auto today = wxDateTime::Today();
        const auto cell = grid.GetItemRect(grid.RowToItem(1), column);
        const auto cell_bottom = grid.ClientToScreen(cell.GetBottomLeft()).y;
        if (!require(shown && days && wxWindow::FindFocus() == days && choice_of(*shown, "Month")
                         && choice_of(*shown, "Month")->GetSelection() == static_cast<int>(today.GetMonth())
                         && choice_of(*shown, "Year")->GetStringSelection() == wxString::Format("%d", today.GetYear())
                         && shown->GetScreenRect().y < cell_bottom + grid.FromDIP(4)
                         && days->GetScreenRect().y > cell_bottom,
                     "an empty date did not open today's month below its cell"))
            return false;
        press(*days, WXK_ESCAPE, wxEVT_CHAR_HOOK);
        if (!require(!popover() && wxWindow::FindFocus() == &grid && grid.GetTextValue(1, 3).empty()
                         && !reset.IsShownOnScreen(),
                     "Escape did not close the calendar unchanged"))
            return false;

        // Keys move by react-day-picker's steps; Page Down to a four-week month shortens the grid.
        shown = open(0);
        days = shown ? days_of(*shown) : nullptr;
        if (!require(days && choice_of(*shown, "Month")->GetStringSelection() == "January"
                         && days->GetLabel() == "Monday, January 5, 2026, selected",
                     "a stored date did not open on its day"))
            return false;
#if defined(__WXGTK3__)
        const auto day_atk = accessible(*days);
        if (!require(day_atk.role == "calendar" && day_atk.name == "Monday, January 5, 2026, selected"
                         && description_of(days->GetHandle()) == "Choose a date"
                         && accessible(*choice_of(*shown, "Month")).name == "Month"
                         && accessible(*choice_of(*shown, "Year")).name == "Year",
                     "the calendar is not a named, described calendar"))
            return false;
#endif
        const int tall = shown->GetSize().y;
        press(*days, WXK_PAGEDOWN);
        press(*days, WXK_RIGHT);
        press(*days, WXK_END);
        if (!require(days->GetLabel() == "Saturday, February 7, 2026"
                         && choice_of(*shown, "Month")->GetStringSelection() == "February"
                         && shown->GetSize().y == tall - grid.FromDIP(40),
                     "calendar keys or the four-week month are wrong"))
            return false;
        press(*days, WXK_HOME);
        press(*days, WXK_PAGEDOWN, wxEVT_KEY_DOWN, true);
        press(*days, WXK_UP);
        if (!require(days->GetLabel() == "Monday, January 25, 2027"
                         && choice_of(*shown, "Year")->GetStringSelection() == "2027",
                     "Shift+Page Down did not move a year"))
            return false;
        press(*days, WXK_RETURN);
        if (!require(!popover() && grid.GetTextValue(0, 3) == "2027-01-25" && count.GetLabel() == "1 change made",
                     "Enter did not pick the focused day"))
            return false;

        // A click on a day picks it; the dropdowns choose the month shown.
        shown = open(0);
        days = shown ? days_of(*shown) : nullptr;
        auto* month = shown ? choice_of(*shown, "Month") : nullptr;
        if (!require(days && month && days->GetLabel() == "Monday, January 25, 2027, selected",
                     "the picked day was not kept"))
            return false;
        month->SetSelection(1);
        command(*month, wxEVT_CHOICE, 1);
        wxTheApp->Yield(true);
        // February 2027 starts on a Monday, so the 14th is the first column of the third week.
        const int size = days->FromDIP(40);
        const wxPoint fourteenth(size / 2, 3 * size + size / 2);
        wxMouseEvent click(wxEVT_LEFT_DOWN);
        click.SetPosition(fourteenth);
        click.SetEventObject(days);
        days->ProcessWindowEvent(click);
        wxTheApp->Yield(true);
        if (!require(!popover() && grid.GetTextValue(0, 3) == "2027-02-14", "a clicked day was not picked"))
            return false;

        // A click elsewhere closes it.
        if (!require(open(1), "the calendar did not reopen")) return false;
        wxMouseEvent outside(wxEVT_LEFT_DOWN);
        outside.SetEventObject(&count);
        count.ProcessWindowEvent(outside);
        wxTheApp->Yield(true);
        if (!require(!popover() && grid.GetTextValue(1, 3).empty(), "a click elsewhere did not close the calendar"))
            return false;
        // As upstream, a click selects a date cell and a click on the selected cell opens it.
        const auto click_date = [&](int row) {
            wxMouseEvent mouse(wxEVT_LEFT_DOWN);
            renderer->ActivateCell(grid.GetItemRect(grid.RowToItem(row), column), grid.GetModel(), grid.RowToItem(row),
                                   3, &mouse);
            wxTheApp->Yield(true);
            return popover();
        };
        if (!require(!click_date(0) && grid.GetSelectedRow() == 0,
                     "a first click on a date cell did not just select it"))
            return false;
        if (!require(!click_date(1) && grid.GetSelectedRow() == 1 && click_date(1),
                     "a click on the selected date cell did not open its calendar"))
            return false;
        press(*days_of(*popover()), WXK_ESCAPE, wxEVT_CHAR_HOOK);
        command(reset, wxEVT_BUTTON);
        wxTheApp->Yield(true);
        return require(grid.GetTextValue(0, 3) == "2026-01-05" && !sheet.FindWindow("openui-date-popover"),
                       "reset did not restore the date");
    }

    bool verify_editable_table() {
        const auto session = panel_->begin_stream();
        const std::string columns =
            R"(sheet = EditableTable("people", [{type: "text", key: "name", header: "Name", width: 160}, {type: "number", key: "age", header: "Age"}, {type: "select", key: "role", header: "Role", options: [{value: "dev", label: "Developer"}, {value: "pm", label: "Manager"}]}, {type: "date-single", key: "start", header: "Start"}, {type: "url", key: "site", header: "Site"}], [{id: "a", values: ["Ada", 36, "dev", "2026-01-05", "https://example.com"]}, {id: "b", values: ["Lin", 41.5, "pm", "", ""]})";
        if (!require(session
                         && panel_->append_chunk(session, "root = Stack([sheet])\n" + columns + "])\n")
                             == UpdateResult::applied,
                     "editable table failed to stream"))
            return false;
        wxTheApp->Yield(true);
        auto* sheet = named<wxPanel>(*panel_, "sheet");
        auto* grid = sheet ? wxDynamicCast(find_child(*sheet,
                                                      [](wxWindow& child) {
                                                          return wxDynamicCast(&child, wxDataViewListCtrl) != nullptr;
                                                      }),
                                           wxDataViewListCtrl)
                           : nullptr;
        const auto button = [&sheet](const wxString& label) {
            return wxDynamicCast(find_child(*sheet,
                                            [&label](wxWindow& child) {
                                                auto* button = wxDynamicCast(&child, wxButton);
                                                return button && button->GetLabelText() == label;
                                            }),
                                 wxButton);
        };
        auto* save = sheet ? button("Save Changes") : nullptr;
        auto* reset = sheet ? button("Reset") : nullptr;
        if (!require(grid && save && reset && grid->GetColumnCount() == 5 && grid->GetItemCount() == 2
                         && grid->GetColumn(0)->GetTitle() == "Name",
                     "editable table columns or rows are missing"))
            return false;
        // Older wxGTK reads a column's width from its allocation, which a slow display makes
        // only after a few passes of the event loop.
        if (!require(wait_for([&] { return grid->GetColumn(0)->GetWidth() == grid->FromDIP(160); }),
                     "the editable table's Name column is not 160 pixels wide"))
            return false;
        if (!require(wxDynamicCast(grid->GetColumn(2)->GetRenderer(), wxDataViewChoiceRenderer)
                         && grid->GetColumn(1)->GetRenderer()->GetMode() == wxDATAVIEW_CELL_EDITABLE
                         && grid->GetTextValue(0, 2) == "Developer" && grid->GetTextValue(1, 1) == "41.5"
                         && !save->IsShownOnScreen(),
                     "editable table editors or values are wrong"))
            return false;
        const auto edit_cell = [&grid](int row, int column, const wxString& text) {
            // A cell editor stores its text, then the control reports the change.
            grid->SetTextValue(text, row, column);
            wxDataViewEvent event(wxEVT_DATAVIEW_ITEM_VALUE_CHANGED, grid, grid->GetColumn(column),
                                  grid->RowToItem(row));
            grid->ProcessWindowEvent(event);
            wxTheApp->Yield(true);
        };
        edit_cell(0, 0, "Ada L");
        edit_cell(0, 1, "37 years");
        edit_cell(0, 2, "Manager");
        edit_cell(0, 3, "next week");
        auto* count = wxDynamicCast(find_child(*sheet,
                                               [](wxWindow& child) {
                                                   return wxDynamicCast(&child, wxStaticText)
                                                       && child.GetLabel().EndsWith("made");
                                               }),
                                    wxStaticText);
        if (!require(save->IsShownOnScreen() && save->IsEnabled() && count && count->GetLabel() == "3 changes made"
                         && grid->GetTextValue(0, 1) == "37" && grid->GetTextValue(0, 2) == "Manager"
                         && grid->GetTextValue(0, 3) == "2026-01-05",
                     "cell edits were not normalized, counted or shown"))
            return false;
        edit_cell(1, 1, "41.5");
        if (!require(count->GetLabel() == "3 changes made" && panel_->append_chunk(session, R"(
sheet = EditableTable("people", [{type: "text", key: "name", header: "Name", width: 160}, {type: "number", key: "age", header: "Age"}, {type: "select", key: "role", header: "Role", options: [{value: "dev", label: "Developer"}, {value: "pm", label: "Manager"}]}, {type: "date-single", key: "start", header: "Start"}, {type: "url", key: "site", header: "Site"}], [{id: "a", values: ["Ada", 36, "dev", "2026-01-05", "https://example.com"]}, {id: "b", values: ["Lin", 41.5, "pm", "", ""]}, {id: "c", values: ["Kai", 29, "dev", "2026-03-01", ""]}])
)") == UpdateResult::applied
                         && panel_->finish_stream(session) == UpdateResult::applied,
                     "unchanged edit counted or late row failed"))
            return false;
        wxTheApp->Yield(true);
        if (!require(named<wxPanel>(*panel_, "sheet") == sheet && grid->GetItemCount() == 3
                         && grid->GetTextValue(0, 0) == "Ada L" && grid->GetTextValue(2, 0) == "Kai"
                         && count->GetLabel() == "3 changes made",
                     "streamed row dropped local edits"))
            return false;
        const auto before = actions_;
        command(*save, wxEVT_BUTTON);
        wxTheApp->Yield(true);
        if (!require(actions_ == before + 1 && action_ && action_->message == "Save Changes"
                         && action_->form_name == "people"
                         && action_->form_json.find("\"Ada L\",37,\"pm\"") != std::string::npos
                         && action_->form_json.find("\"Kai\",29") != std::string::npos,
                     "save did not send the edited table"))
            return false;
        if (!require(!save->IsShownOnScreen() && grid->GetTextValue(0, 0) == "Ada L"
                         && grid->GetTextValue(0, 2) == "Manager",
                     "saved values were not kept or the bar stayed"))
            return false;
        edit_cell(2, 0, "Kai T");
        command(*reset, wxEVT_BUTTON);
        wxTheApp->Yield(true);
        if (!require(!save->IsShownOnScreen() && grid->GetTextValue(2, 0) == "Kai"
                         && grid->GetTextValue(0, 0) == "Ada L",
                     "reset did not restore the saved values"))
            return false;
        if (!verify_date_cells(*sheet, *grid, *reset, *count)) return false;
        const auto replay = panel_->begin_replay_stream();
        if (!require(replay
                         && panel_->replace_document(replay, "root = Stack([sheet])\n" + columns + "])\n")
                             == UpdateResult::applied,
                     "editable table replay failed"))
            return false;
        wxTheApp->Yield(true);
        sheet = named<wxPanel>(*panel_, "sheet");
        grid = sheet ? wxDynamicCast(find_child(*sheet,
                                                [](wxWindow& child) {
                                                    return wxDynamicCast(&child, wxDataViewListCtrl) != nullptr;
                                                }),
                                     wxDataViewListCtrl)
                     : nullptr;
        if (!require(grid, "replayed editable table missing")) return false;
        edit_cell(0, 0, "Replay");
        save = button("Save Changes");
        const auto replay_actions = actions_;
        if (save) command(*save, wxEVT_BUTTON);
        return require(save && !save->IsEnabled() && actions_ == replay_actions, "editable table saved during replay");
    }

    bool verify_password() {
        const auto session = panel_->begin_stream();
        if (!require(
                session
                    && panel_->append_chunk(
                           session,
                           R"OPENUI(root = Form("login", Buttons([Button("Sign in")]), [FormControl("Password", secret)])
secret = Input("secret", "Password", "password", {required: true})
)OPENUI") == UpdateResult::applied
                    && panel_->finish_stream(session) == UpdateResult::applied,
                "password fixture failed"))
            return false;
        wxTheApp->Yield(true);
        std::size_t observed = 0;
        panel_->set_text_edit_handler([&observed](std::string_view, std::string_view) { ++observed; });
        auto* secret = named<wxTextCtrl>(*panel_, "secret");
        auto* sign_in = wxDynamicCast(find_child(*panel_,
                                                 [](wxWindow& child) {
                                                     auto* button = wxDynamicCast(&child, wxButton);
                                                     return button && button->GetLabelText() == "Sign in";
                                                 }),
                                      wxButton);
        if (!require(secret && sign_in && secret->HasFlag(wxTE_PASSWORD) && secret->GetHint() == "Password",
                     "password input is not a masked native control"))
            return false;
        secret->SetFocus();
        secret->SetValue("hunter22");
        wxTheApp->Yield(true);
        const auto hidden = panel_->focused_text_input_key().empty() && observed == 0;
        const auto before = actions_;
        command(*sign_in, wxEVT_BUTTON);
        if (!require(hidden && actions_ == before + 1 && action_ && action_->form_name == "login"
                         && action_->form_json.find("hunter22") != std::string::npos,
                     "password leaked to the edit observer or was not submitted")) {
            panel_->set_text_edit_handler({});
            return false;
        }
        const auto edited = panel_->apply_edit(session, R"(secret = Input("secret", "Password", "text"))");
        wxTheApp->Yield(true);
        auto* plain = named<wxTextCtrl>(*panel_, "secret");
        if (plain) plain->SetFocus();
        const auto key = panel_->focused_text_input_key();
        panel_->set_text_edit_handler({});
        return require(edited == UpdateResult::applied && plain && plain != secret && !plain->HasFlag(wxTE_PASSWORD)
                           && plain->GetValue() == "hunter22" && !key.empty() && panel_->text_input(key) == plain,
                       "changing the input type did not replace the masked control");
    }

    bool verify_invalid_focus() {
        const auto session = panel_->begin_stream();
        if (!require(
                session
                    && panel_->append_chunk(
                           session,
                           R"OPENUI(root = Form("contact", Buttons([Button("Send")]), [FormControl("Name", name), FormControl("Email", email)])
name = Input("name", "Name", "text", {required: true})
email = Input("email", "Email", "email", {required: true})
)OPENUI") == UpdateResult::applied
                    && panel_->finish_stream(session) == UpdateResult::applied,
                "invalid focus fixture failed"))
            return false;
        wxTheApp->Yield(true);
        auto* name = named<wxTextCtrl>(*panel_, "name");
        auto* email = named<wxTextCtrl>(*panel_, "email");
        auto* send = wxDynamicCast(find_child(*panel_,
                                              [](wxWindow& child) {
                                                  auto* button = wxDynamicCast(&child, wxButton);
                                                  return button && button->GetLabelText() == "Send";
                                              }),
                                   wxButton);
        if (!require(name && email && send, "invalid focus controls are missing")) return false;
        send->SetFocus();
        const auto before = actions_;
        command(*send, wxEVT_BUTTON);
        wxTheApp->Yield(true);
        if (!require(actions_ == before && wxWindow::FindFocus() == name,
                     "a blocked submission did not focus the first invalid field"))
            return false;
        name->SetValue("Ada");
        wxTheApp->Yield(true);
        send->SetFocus();
        command(*send, wxEVT_BUTTON);
        wxTheApp->Yield(true);
        return require(actions_ == before && wxWindow::FindFocus() == email,
                       "a blocked submission did not move focus to the next invalid field");
    }

    bool verify_date_range() {
        const auto session = panel_->begin_stream();
        if (!require(session
                         && panel_->append_chunk(
                                session,
                                R"OPENUI(root = Form("trip", Buttons([Button("Book")]), [FormControl("Dates", when)])
when = DatePicker("when", "range", {required: true})
)OPENUI") == UpdateResult::applied
                         && panel_->finish_stream(session) == UpdateResult::applied,
                     "date range fixture failed"))
            return false;
        wxTheApp->Yield(true);
        auto* range = named<wxWindow>(*panel_, "when");
        auto picker = [range](const wxString& name) {
            return range
                ? wxDynamicCast(find_child(*range, [&name](const wxWindow& child) { return child.GetName() == name; }),
                                wxDatePickerCtrl)
                : nullptr;
        };
        auto* start = picker("Start date");
        auto* end = picker("End date");
        auto* book = wxDynamicCast(find_child(*panel_,
                                              [](wxWindow& child) {
                                                  auto* button = wxDynamicCast(&child, wxButton);
                                                  return button && button->GetLabelText() == "Book";
                                              }),
                                   wxButton);
        if (!require(start && end && book && !start->GetValue().IsValid() && !end->GetValue().IsValid(),
                     "date range is not two empty native pickers"))
            return false;
        const auto before = actions_;
        command(*book, wxEVT_BUTTON);
        wxTheApp->Yield(true);
        if (!require(actions_ == before && start->HasFocus(), "an empty required range did not block submission")) {
            return false;
        }
        auto pick = [](wxDatePickerCtrl& control, const wxDateTime& date) {
            control.SetValue(date);
            wxDateEvent changed(&control, date, wxEVT_DATE_CHANGED);
            control.GetEventHandler()->ProcessEvent(changed);
        };
        pick(*start, wxDateTime(24, wxDateTime::Dec, 2026));
        pick(*end, wxDateTime(20, wxDateTime::Dec, 2026));
        wxTheApp->Yield(true);
        if (!require(start->GetValue() == wxDateTime(20, wxDateTime::Dec, 2026)
                         && end->GetValue() == wxDateTime(24, wxDateTime::Dec, 2026),
                     "the range did not order its dates"))
            return false;
        command(*book, wxEVT_BUTTON);
        return require(actions_ == before + 1 && action_ && action_->form_name == "trip"
                           && action_->form_json.find(R"("value":{"from":"2026-12-20","to":"2026-12-24"})")
                               != std::string::npos,
                       "the range did not submit both dates");
    }

    // A Slider given two values draws two thumbs that the keyboard moves one at a time.
    bool verify_range_slider() {
        const auto session = panel_->begin_stream();
        if (!require(session
                         && panel_->append_chunk(
                                session,
                                R"OPENUI(root = Form("stay", Buttons([Button("Search")]), [FormControl("Price", price)])
price = Slider("price", "continuous", 0, 500, 10, [260, 80], "Nightly price")
)OPENUI") == UpdateResult::applied
                         && panel_->finish_stream(session) == UpdateResult::applied,
                     "range slider fixture failed"))
            return false;
        wxTheApp->Yield(true);
        auto* slider = named<wxControl>(*panel_, "price");
        auto* search = wxDynamicCast(find_child(*panel_,
                                                [](wxWindow& child) {
                                                    auto* button = wxDynamicCast(&child, wxButton);
                                                    return button && button->GetLabelText() == "Search";
                                                }),
                                     wxButton);
        if (!require(slider && search && !wxDynamicCast(slider, wxSlider) && slider->AcceptsFocus()
                         && slider->GetLabel() == wxString::FromUTF8("Nightly price: 80 \u2013 260"),
                     "a two-value slider is not one focusable two-thumb control"))
            return false;
        const auto press = [slider](int code, bool shift = false) {
            wxKeyEvent event(wxEVT_KEY_DOWN);
            event.m_keyCode = code;
            event.m_shiftDown = shift;
            event.SetEventObject(slider);
            slider->GetEventHandler()->ProcessEvent(event);
            wxTheApp->Yield(true);
        };
        press(WXK_RIGHT);
        press(WXK_RIGHT);
        press(WXK_TAB);
        press(WXK_LEFT);
        if (!require(named<wxControl>(*panel_, "price") == slider
                         && slider->GetLabel() == wxString::FromUTF8("Nightly price: 100 \u2013 250"),
                     "the keyboard did not move the lower thumb, then the upper one"))
            return false;
        press(WXK_TAB, true);
        press(WXK_END);
        if (!require(slider->GetLabel() == wxString::FromUTF8("Nightly price: 250 \u2013 250"),
                     "the lower thumb passed the upper one")) {
            return false;
        }
        press(WXK_HOME);
        const auto before = actions_;
        command(*search, wxEVT_BUTTON);
        if (!require(actions_ == before + 1 && action_ && action_->form_name == "stay"
                         && action_->form_json.find(R"("value":[0,250])") != std::string::npos,
                     "the range slider did not submit both values"))
            return false;

        // The discrete variant dots its steps inside the track, as upstream's.
        const auto marked = panel_->begin_stream();
        if (!require(marked
                         && panel_->append_chunk(
                                marked,
                                R"OPENUI(root = Form("stay", Buttons([Button("Search")]), [FormControl("Price", price)])
price = Slider("price", "discrete", 0, 500, 10, [260, 80], "Nightly price")
)OPENUI") == UpdateResult::applied
                         && panel_->finish_stream(marked) == UpdateResult::applied,
                     "discrete range slider fixture failed"))
            return false;
        wxTheApp->Yield(true);
        auto* discrete = named<wxControl>(*panel_, "price");
        if (!require(discrete && discrete->IsShownOnScreen(), "the discrete range slider is missing")) return false;
        discrete->Refresh();
        discrete->Update();
        wxTheApp->Yield(true);
        // Along the track before the lower thumb, the dots break up the track's even colour. The
        // paint can reach the screen a moment after it is asked for, so the row is read until then.
        const auto dotted = [&] {
#if defined(__WXGTK3__)
            const int start = discrete->FromDIP(10);
            const int span = discrete->GetClientSize().x * 14 / 100 - start;
            const auto sums =
                screen_row(discrete->ClientToScreen(wxPoint(start, discrete->GetClientSize().y / 2)), span);
            if (sums.empty()) return false;
            const auto [darkest, lightest] = std::minmax_element(sums.begin(), sums.end());
            return *lightest - *darkest > 60;
#else
            return true;
#endif
        };
        return require(wait_for(dotted), "a discrete range slider does not dot its steps in the track");
    }

    // Upstream's ARIA, as GTK reports it to screen readers: headings, alerts, separators, form
    // labels and hints, radio and check descriptions, step lists and metric readings.
    bool verify_accessibility() {
        const auto session = panel_->begin_stream();
        if (!require(
                session
                    && panel_->append_chunk(
                           session, R"OPENUI(root = Stack([head, line, rule, info, failure, form, tabs, metric, steps])
head = CardHeader("Quarterly report", "Q3 results")
line = Separator()
rule = Separator("horizontal", true)
info = Callout("info", "Heads up", "Data refreshes hourly.")
failure = Callout("error", "Sync failed", "Retry in a minute.")
form = Form("prefs", Buttons([Button("Save")]), [FormControl("Name", Input("name", "Your name", "text", {required: true}), "As on your passport"), FormControl("Notes", TextArea("notes", "Anything else")), FormControl("Toppings", CheckBoxGroup("tops", [CheckBoxItem("Cheese", "Extra cheese", "cheese")])), FormControl("Crust", RadioGroup("crust", [RadioItem("Thin", "Crispy", "thin"), RadioItem("Thick", "Soft", "thick")])), FormControl("Volume", Slider("vol", "continuous", 0, 10, 1, [3]))])
tabs = Tabs([TabItem("a", "Overview", [TextContent("First page")]), TabItem("b", "Details", [TextContent("Second page")])])
metric = MetricIndicatorInline("$4.82M", "on Q2", {direction: "up", value: 12.4})
steps = Steps([StepsItem("Plan", "Write it down"), StepsItem("Ship", "Send it")])
)OPENUI") == UpdateResult::applied
                    && panel_->finish_stream(session) == UpdateResult::applied,
                "accessibility fixture failed"))
            return false;
        wxTheApp->Yield(true);
        const auto text_control = [this](const wxString& hint) {
            return wxDynamicCast(find_child(*panel_,
                                            [&hint](wxWindow& child) {
                                                auto* text = wxDynamicCast(&child, wxTextCtrl);
                                                return text && text->GetHint() == hint;
                                            }),
                                 wxTextCtrl);
        };
        auto* heading = text_with(*panel_, "Quarterly report");
        auto* heads_up = text_with(*panel_, "Heads up");
        auto* sync = text_with(*panel_, "Sync failed");
        auto* name_label = text_with(*panel_, "Name *");
        auto* passport = text_with(*panel_, "As on your passport");
        auto* name = text_control("Your name");
        auto* notes = text_control("Anything else");
        auto* thin =
            wxDynamicCast(find_child(*panel_,
                                     [](wxWindow& child) {
                                         return wxDynamicCast(&child, wxRadioButton) && child.GetLabel() == "Thin";
                                     }),
                          wxRadioButton);
        auto* cheese =
            wxDynamicCast(find_child(*panel_,
                                     [](wxWindow& child) {
                                         return wxDynamicCast(&child, wxCheckBox) && child.GetLabel() == "Cheese";
                                     }),
                          wxCheckBox);
        auto* volume = wxDynamicCast(
            find_child(*panel_, [](wxWindow& child) { return wxDynamicCast(&child, wxSlider) != nullptr; }), wxSlider);
        auto* plan = text_with(*panel_, "Plan");
        auto* reading = text_with(*panel_, "$4.82M");
        if (!require(heading && heads_up && sync && name_label && passport && name && notes && thin && cheese && volume
                         && plan && reading && text_with(*panel_, "Crispy") && text_with(*panel_, "Extra cheese")
                         && !text_with(*panel_, "No selection"),
                     "accessibility fixture widgets are missing, or a description is not shown under its item"))
            return false;
        auto* group = thin->GetParent();
        if (!require(radios(*group).size() == 2 && chosen(*group).empty(),
                     "a radio group without a value shows a placeholder item or a chosen one"))
            return false;
#if defined(__WXGTK3__)
        std::vector<wxStaticLine*> lines;
        const std::function<void(wxWindow&)> walk = [&](wxWindow& window) {
            for (auto* child : window.GetChildren()) {
                if (auto* line = wxDynamicCast(child, wxStaticLine)) lines.push_back(line);
                walk(*child);
            }
        };
        walk(*panel_);
        if (!require(accessible(*heading).role == "heading" && lines.size() == 2
                         && accessible(*lines[0]).role == "separator"
                         && accessible(*lines[1]).role == "redundant object",
                     "headings or separators are not exposed as upstream's roles"))
            return false;
        const auto info_panel = accessible(*heads_up->GetParent());
        const auto failure_panel = accessible(*sync->GetParent());
        if (!require(info_panel.role == "panel" && info_panel.name == "Heads up"
                         && description_of(heads_up->GetParent()->GetHandle()) == "Data refreshes hourly."
                         && failure_panel.role == "alert" && failure_panel.name == "Sync failed"
                         && description_of(sync->GetParent()->GetHandle()) == "Retry in a minute.",
                     "a callout is not one named panel, or an error callout is not an alert"))
            return false;
        auto* name_field = field_of(*name);
        if (!require(name_of(name_field) == "Name" && description_of(name_field) == "Required. As on your passport"
                         && related(name_label->GetHandle(), "label-for", name_field)
                         && related(name_field, "labelled-by", name_label->GetHandle())
                         && related(passport->GetHandle(), "description-for", name_field)
                         && related(name_field, "described-by", passport->GetHandle())
                         && !related(passport->GetHandle(), "label-for", name_field),
                     "a FormControl's label and hint are not linked to its input, or the hint labels it"))
            return false;
        auto* notes_field = field_of(*notes);
        if (!require(name_of(notes_field) == "Notes" && has_state(notes_field, "multi-line")
                         && has_state(notes_field, "editable") && description_of(notes_field).empty(),
                     "a TextArea is not a named multi-line editable text"))
            return false;
        if (!require(description_of(thin->GetHandle()) == "Crispy"
                         && description_of(cheese->GetHandle()) == "Extra cheese"
                         && name_of(thin->GetHandle()) == "Thin" && name_of(group->GetHandle()) == "Crust"
                         && name_of(volume->GetHandle()) == "Volume",
                     "a radio or check item's description, or a field's name, is not exposed"))
            return false;
        // GTK lets Tab into a radio group only at its checked button; the hidden one holds the
        // group until a choice is made, so the group's first item takes the focus instead.
        static const auto child_focus = gtk<int (*)(void*, int)>("gtk_widget_child_focus");
        static const auto is_focus = gtk<int (*)(void*)>("gtk_widget_is_focus");
        constexpr int tab_forward = 0; // GTK_DIR_TAB_FORWARD
        if (!require(child_focus && is_focus && child_focus(group->GetHandle(), tab_forward)
                         && is_focus(thin->GetHandle()),
                     "Tab does not reach a radio group that has no value yet"))
            return false;
        const auto step = accessible(*plan->GetParent());
        if (!require(step.role == "list item" && step.name == "Step 1 of 2: Plan"
                         && description_of(plan->GetParent()->GetHandle()) == "Write it down"
                         && accessible(*plan->GetParent()->GetParent()).role == "list",
                     "Steps are not a list of numbered items"))
            return false;
        const auto metric = accessible(*reading->GetParent());
        auto* tabs = find_child(*panel_, [](wxWindow& child) { return wxDynamicCast(&child, wxNotebook) != nullptr; });
        // Upstream scrolls tabs that overflow with arrow buttons; GTK's notebook does the same.
        static const auto scrollable = gtk<int (*)(void*)>("gtk_notebook_get_scrollable");
        if (!require(metric.name == "$4.82M, up +12.4%, on Q2" && tabs && accessible(*tabs).role == "page tab list"
                         && scrollable && scrollable(tabs->GetHandle()),
                     "a metric is not read as one sentence, or Tabs are not a scrolling page tab list"))
            return false;
#endif
        return true;
    }

    // Upstream's FormControl shows a field's error in place of its hint: set by a blocked
    // submission, cleared as text is typed, and checked again when the field loses focus.
    bool verify_field_errors() {
        const auto session = panel_->begin_stream();
        if (!require(
                session
                    && panel_->append_chunk(
                           session,
                           R"OPENUI(root = Form("signup", Buttons([Button("Join")]), [FormControl("Name", name, "As on your passport"), FormControl("Plan", plan)])
name = Input("name", "Name", "text", {required: true})
plan = Select("plan", [SelectItem("free", "Free"), SelectItem("pro", "Pro")], "Pick one", {required: true})
)OPENUI") == UpdateResult::applied
                    && panel_->finish_stream(session) == UpdateResult::applied,
                "field error fixture failed"))
            return false;
        wxTheApp->Yield(true);
        auto* name = named<wxTextCtrl>(*panel_, "name");
        auto* plan = named<wxChoice>(*panel_, "plan");
        auto* join = wxDynamicCast(find_child(*panel_,
                                              [](wxWindow& child) {
                                                  auto* button = wxDynamicCast(&child, wxButton);
                                                  return button && button->GetLabelText() == "Join";
                                              }),
                                   wxButton);
        auto* hint = text_with(*panel_, "As on your passport");
        if (!require(name && plan && join && hint && hint->IsShown(), "field error controls are missing")) return false;
        const auto shown_errors = [this] {
            std::vector<wxStaticText*> errors;
            const std::function<void(wxWindow&)> walk = [&](wxWindow& window) {
                for (auto* child : window.GetChildren()) {
                    if (auto* text = wxDynamicCast(child, wxStaticText);
                        text && text->IsShown() && text->GetLabelText() == "This field is required") {
                        errors.push_back(text);
                    }
                    walk(*child);
                }
            };
            walk(*panel_);
            return errors;
        };
        const auto icon_beside = [](wxWindow& text) {
            for (auto* sibling : text.GetParent()->GetChildren()) {
                if (auto* icon = wxDynamicCast(sibling, wxStaticBitmap);
                    icon && icon->IsShown() && text.GetContainingSizer()->GetItem(icon)) {
                    return true;
                }
            }
            return false;
        };
        const auto hint_colour = hint->GetForegroundColour();
        const auto before = actions_;
        command(*join, wxEVT_BUTTON);
        wxTheApp->Yield(true);
        auto errors = shown_errors();
        if (!require(actions_ == before && errors.size() == 2 && icon_beside(*errors[0]) && icon_beside(*errors[1])
                         && errors[0] == hint && hint->GetForegroundColour() != hint_colour,
                     "a blocked submission does not show each field's error, with its icon, in place of the hint"))
            return false;
#if defined(__WXGTK3__)
        if (!require(description_of(field_of(*name)) == "Required. This field is required",
                     "a field's error does not describe it"))
            return false;
#endif
        name->SetValue("Ada");
        wxTheApp->Yield(true);
        if (!require(shown_errors().size() == 1 && hint->GetLabelText() == "As on your passport" && !icon_beside(*hint)
                         && hint->GetForegroundColour() == hint_colour,
                     "typing does not clear a text field's error and bring its hint back"))
            return false;
        name->SetValue("");
        wxTheApp->Yield(true);
        if (!require(shown_errors().size() == 1, "typing set a text field's error before it lost focus")) return false;
        wxFocusEvent blur(wxEVT_KILL_FOCUS, name->GetId());
        blur.SetEventObject(name);
        name->GetEventHandler()->ProcessEvent(blur);
        wxTheApp->Yield(true);
        if (!require(shown_errors().size() == 2, "a required text field left empty does not show its error"))
            return false;
        plan->SetSelection(1);
        command(*plan, wxEVT_CHOICE, 1);
        wxTheApp->Yield(true);
        return require(shown_errors().size() == 1, "choosing a value does not clear a field's error");
    }

    // A grid table lays its rows out in bands of row panels that share column widths.
    static std::vector<wxFlexGridSizer*> grid_bands(wxWindow& grid) {
        std::vector<wxFlexGridSizer*> bands;
        for (auto* child : grid.GetChildren()) {
            if (auto* cells = wxDynamicCast(child->GetSizer(), wxFlexGridSizer)) bands.push_back(cells);
        }
        return bands;
    }

    static std::vector<wxWindow*> grid_cells(wxWindow& grid) {
        std::vector<wxWindow*> cells;
        for (auto* band : grid_bands(grid)) {
            for (auto* item : band->GetChildren()) {
                if (item->GetWindow()) cells.push_back(item->GetWindow());
            }
        }
        return cells;
    }

    bool verify_table_grid() {
        const auto session = panel_->begin_stream();
        if (!require(
                session
                    && panel_->append_chunk(
                           session, R"OPENUI($people = [{name: "Ada", state: "Active"}, {name: "Lin", state: "Away"}]
root = Stack([people])
people = Table([Col("Name", $people.name), Col("Status", @Each($people, "p", Tag(p.state))), Col("Actions", @Each($people, "p", Button("Edit", @ToAssistant("Edit " + p.name))), "action")])
)OPENUI") == UpdateResult::applied
                    && panel_->finish_stream(session) == UpdateResult::applied,
                "table grid fixture failed"))
            return false;
        wxTheApp->Yield(true);
        auto* grid = named<wxWindow>(*panel_, "people");
        std::vector<wxButton*> buttons;
        const auto cells = grid ? grid_cells(*grid) : std::vector<wxWindow*>{};
        for (auto* cell : cells) {
            if (auto* button = wxDynamicCast(cell, wxButton); button && button->GetLabelText() == "Edit") {
                buttons.push_back(button);
            }
        }
        const auto bands = grid ? grid_bands(*grid) : std::vector<wxFlexGridSizer*>{};
        if (!require(bands.size() == 1 && bands[0]->GetCols() == 3 && cells.size() == 9 && buttons.size() == 2,
                     "a table with component cells is not a grid of native controls"))
            return false;
        const auto before = actions_;
        command(*buttons[1], wxEVT_BUTTON);
        if (!require(actions_ == before + 1 && action_ && action_->message == "Edit Lin",
                     "an action column button did not dispatch its row's action"))
            return false;
        return verify_long_table_grid(false) && verify_long_table_grid(true);
    }

    // A long grid creates its first rows, keeps room for the rest, and creates them as the
    // view scrolls to them or keyboard focus reaches the last created row.
    bool verify_long_table_grid(bool by_focus) {
        constexpr int rows = 400;
        std::string source = "$rows = [";
        for (int row = 1; row <= rows; ++row) source += (row > 1 ? ", " : "") + std::to_string(row);
        source += "]\nroot = Stack([long])\nlong = Table([Col(\"Item\", $rows), Col(\"Open\", @Each($rows, \"r\", "
                  "Button(\"Open\", @ToAssistant(\"Open \" + r))))])\n";
        const auto session = panel_->begin_stream();
        if (!require(session && panel_->replace_document(session, source) == UpdateResult::applied,
                     "long table grid fixture failed"))
            return false;
        wxTheApp->Yield(true);
        auto* grid = named<wxWindow>(*panel_, "long");
        if (!require(grid && !grid_bands(*grid).empty(), "long table grid missing")) return false;
        const auto created = [grid] { return int(grid_cells(*grid).size()) / 2 - 1; };
        const int first = created();
        const auto row_height = grid_bands(*grid).back()->GetRowHeights().front();
        if (!require(first > 0 && first < rows, "a long grid created every row at once")) return false;
        if (!require(grid->GetSize().y >= (rows + 1) * row_height - row_height,
                     "a long grid does not keep room for the rows still to come"))
            return false;
        for (const auto& item : panel_->diagnostics()) {
            if (!require(item.code != "table-size-limit", "a long grid reported a size limit")) return false;
        }

        const auto buttons = [grid] {
            std::vector<wxButton*> found;
            for (auto* cell : grid_cells(*grid)) {
                if (auto* button = wxDynamicCast(cell, wxButton)) found.push_back(button);
            }
            return found;
        };
        auto* viewport =
            find_child(*panel_, [](wxWindow& window) { return wxDynamicCast(&window, wxScrolledWindow) != nullptr; });
        auto* scrolled = wxDynamicCast(viewport, wxScrolledWindow);
        if (!require(scrolled, "viewport missing")) return false;
        for (int step = 0; step < 400 && created() < rows; ++step) {
            if (by_focus) {
                const auto shown = buttons();
                if (!shown.empty() && wxWindow::FindFocus() != shown.back()) shown.back()->SetFocus();
            } else {
                scrolled->Scroll(0, scrolled->GetVirtualSize().y);
                grid->Refresh();
            }
            wxTheApp->Yield(true);
            wxMilliSleep(5);
        }
        if (!require(created() == rows,
                     by_focus ? "focus on the last rows did not create the rest"
                              : "scrolling to the end did not create the remaining rows"))
            return false;
        const auto last = buttons();
        if (!require(grid_bands(*grid).size() > 1, "a long grid holds its rows in one band")) return false;
        for (auto* button : last) {
            if (!require(button->GetScreenPosition().x == last.front()->GetScreenPosition().x,
                         "the bands of a grid do not share column widths"))
                return false;
        }
        const auto before = actions_;
        command(*last.back(), wxEVT_BUTTON);
        return require(actions_ == before + 1 && action_ && action_->message == "Open 400",
                       "a row created on scroll does not dispatch its action");
    }

    bool verify_flex_layout() {
        const auto session = panel_->begin_stream();
        std::string source = R"OPENUI(root = Stack([ends, spaced, gapped, centred, cards, section, wrapped])
ends = Stack([a, b], "row", "none", "center", "end")
a = Button("Alpha")
b = Button("Beta")
spaced = Stack([c, d], "row", "none", "stretch", "between")
c = Button("Gamma")
d = Button("Delta")
gapped = Stack([e, f], "row", "xl")
e = Button("Epsilon")
f = Button("Zeta")
centred = Stack([narrow], "column", "m", "center")
narrow = Button("Narrow")
cards = Stack([sunk, clear, plain], "row", "none")
sunk = Card([one], "sunk")
one = TextContent("Sunk card")
clear = Card([two], "clear")
two = TextContent("Clear card")
plain = Card([three])
three = TextContent("Plain card")
section = Accordion([folded])
folded = AccordionItem("folded", "Folded", [inner])
inner = Card([TextContent("Card in a section")], "sunk")
wrapped = Stack([)OPENUI";
        for (int index = 0; index < 14; ++index)
            source += (index ? ", " : "") + std::string("Button(\"Wrapping button ") + std::to_string(index) + "\")";
        source += "], \"row\", \"s\", \"start\", \"end\", true)\n";
        if (!require(session && panel_->append_chunk(session, source) == UpdateResult::applied
                         && panel_->finish_stream(session) == UpdateResult::applied,
                     "flex fixture failed"))
            return false;
        wxTheApp->Yield(true);
        const auto window = [this](const char* name) { return named<wxWindow>(*panel_, name); };
        auto* ends = window("ends");
        auto* a = window("a");
        auto* b = window("b");
        auto* spaced = window("spaced");
        auto* c = window("c");
        auto* d = window("d");
        if (!require(ends && a && b && spaced && c && d, "flex fixture controls missing")) return false;
        const auto right = [](wxWindow* item) { return item->GetPosition().x + item->GetSize().x; };
        const int slack = panel_->FromDIP(2);
        if (!require(std::abs(right(b) - ends->GetClientSize().x) <= slack && a->GetPosition().x > slack
                         && std::abs(right(a) - b->GetPosition().x) <= slack,
                     "justify end did not pack the row at its end"))
            return false;
        if (!require(c->GetPosition().x <= slack && std::abs(right(d) - spaced->GetClientSize().x) <= slack,
                     "justify between did not push the row apart"))
            return false;
        auto* e = window("e");
        auto* f = window("f");
        if (!require(e && f && f->GetPosition().x - right(e) == 2 * (panel_->FromDIP(24) / 2),
                     "the xl gap is not 24 pixels"))
            return false;
        auto* centred = window("centred");
        auto* narrow = window("narrow");
        if (!require(centred && narrow && narrow->GetSize().x < centred->GetClientSize().x / 2
                         && std::abs(narrow->GetPosition().x + narrow->GetSize().x / 2 - centred->GetClientSize().x / 2)
                             <= slack,
                     "align center did not centre a narrow child"))
            return false;
        auto* sunk = window("sunk");
        auto* clear = window("clear");
        auto* one = window("one");
        auto* two = window("two");
        auto* plain = window("plain");
        auto* three = window("three");
        auto* cards = window("cards");
        const int padding = panel_->FromDIP(18);
        // Upstream's default card is a plain container; a sunk card is a recessed panel.
        if (!require(sunk && clear && plain && one && two && three && cards
                         && std::abs(sunk->GetSize().x - clear->GetSize().x) <= slack
                         && std::abs(plain->GetSize().x - clear->GetSize().x) <= slack
                         && one->GetPosition().x >= padding && one->GetPosition().y >= padding
                         && two->GetPosition().x >= padding && two->GetPosition().y < padding
                         && three->GetPosition().x < padding && three->GetPosition().y < padding
                         && plain->GetBackgroundColour() == cards->GetBackgroundColour()
                         && sunk->GetBackgroundColour() != cards->GetBackgroundColour(),
                     "cards did not share the row or pad and fill by variant"))
            return false;
        // Upstream's shadow-m falls past the sunk card's bottom edge, over what lies beneath,
        // there as inside an accordion's section.
        auto* folded = named<wxCollapsiblePane>(*panel_, "folded");
        if (!require(folded, "the accordion section is missing")) return false;
        folded->Expand();
        wxCollapsiblePaneEvent unfolded(folded, folded->GetId(), false);
        folded->GetEventHandler()->ProcessEvent(unfolded);
        auto* inner = window("inner");
        if (!require(inner && inner->IsShownOnScreen(), "the card in the opened section is not shown")) return false;
        panel_->Refresh();
        panel_->Update();
        wxTheApp->Yield(true);
        const auto below = [&](wxWindow& card, int offset) {
            const auto point = card.ClientToScreen(wxPoint(card.GetSize().x / 2, card.GetSize().y + offset));
#if defined(__WXGTK3__)
            const auto sums = screen_row(point, 1);
            return sums.empty() ? -1 : sums.front();
#else
            wxScreenDC screen;
            wxColour colour;
            screen.GetPixel(point, &colour);
            return colour.IsOk() ? colour.Red() + colour.Green() + colour.Blue() : -1;
#endif
        };
        const auto shaded = [&](wxWindow& card) {
            const auto shade = below(card, panel_->FromDIP(2));
            return shade >= 0 && shade < below(*sunk, panel_->FromDIP(10));
        };
        if (!require(wait_for([&] { return shaded(*sunk); }), "the sunk card's shadow did not fall past its bounds"))
            return false;
        if (!require(wait_for([&] { return shaded(*inner); }),
                     "a card's shadow stopped at its edge inside an accordion section"))
            return false;
        auto* wrapped = window("wrapped");
        auto* sizer =
            wrapped ? wxDynamicCast(wrapped->GetSizer()->GetItem(std::size_t{1})->GetSizer(), wxWrapSizer) : nullptr;
        bool lines = false;
        if (sizer) {
            const auto first = sizer->GetItem(std::size_t{0})->GetWindow()->GetPosition().y;
            for (auto* item : sizer->GetChildren()) lines |= item->GetWindow()->GetPosition().y > first;
        }
        if (!require(sizer && lines && right(sizer->GetItem(std::size_t{0})->GetWindow()) <= wrapped->GetClientSize().x,
                     "wrapping row did not wrap onto another line"))
            return false;
        // Justify applies within each wrapped line, as upstream's flex-wrap lines: here every line
        // ends at the row's end.
        std::map<int, int> line_ends;
        for (auto* item : sizer->GetChildren()) {
            auto* child = item->GetWindow();
            auto& end = line_ends[child->GetPosition().y];
            end = std::max(end, right(child));
        }
        bool justified = line_ends.size() > 1;
        // A wrapping row spaces its children by half its gap on every side.
        const int edge = wrapped->GetClientSize().x - sizer->GetItem(std::size_t{0})->GetBorder();
        for (const auto& [line, end] : line_ends) justified &= std::abs(end - edge) <= 1;
        if (!require(justified, "a wrapping row did not justify each of its lines")) return false;
        const auto edited = panel_->apply_edit(session, R"(ends = Stack([a, b], "row", "none", "center", "start"))");
        wxTheApp->Yield(true);
        return require(edited == UpdateResult::applied && window("a") == a && a->GetPosition().x <= slack,
                       "changing justify did not move children in place");
    }

    // The dialog's backdrop over the panel, found by the title its card shows.
    wxWindow* modal_titled(const wxString& title) const {
        return find_child(*panel_, [&title](wxWindow& child) {
            return child.GetName() == "openui-modal" && find_child(child, [&title](wxWindow& inner) {
                       auto* label = wxDynamicCast(&inner, wxStaticText);
                       return label && label->GetLabelText() == title;
                   });
        });
    }

    // Upstream's modal covers the page with a backdrop, rises into place, and closes on its X, on
    // Escape and on a click outside its card, writing the binding back each time.
    bool verify_modal() {
        const auto session = panel_->begin_stream();
        if (!require(session && panel_->append_chunk(session, R"OPENUI(root = Stack([field, edit, dialog])
$show = false
field = Input("name", "Name")
edit = Button("Edit", Action([@Set($show, true)]))
dialog = Modal("Edit profile", $show, [note, nick], "sm")
note = TextContent("Inside")
nick = Input("nick", "Nickname")
)OPENUI") == UpdateResult::applied
                         && panel_->finish_stream(session) == UpdateResult::applied,
                     "modal streaming fixture failed"))
            return false;
        wxTheApp->Yield(true);
        auto* field = named<wxTextCtrl>(*panel_, "field");
        auto* edit = named<wxButton>(*panel_, "edit");
        auto* dialog = modal_titled("Edit profile");
        if (!require(field && edit && dialog && !dialog->IsShown() && !named<wxTextCtrl>(*panel_, "nick")
                         && field->IsEnabled(),
                     "closed modal projected content or blocked the page"))
            return false;
        const auto nick_in = [](wxWindow& owner) {
            return wxDynamicCast(find_child(owner,
                                            [](wxWindow& child) {
                                                return child.GetName() == "openui:nick"
                                                    && wxDynamicCast(&child, wxTextCtrl);
                                            }),
                                 wxTextCtrl);
        };
        const auto close_button = [](wxWindow& owner) {
            return wxDynamicCast(find_child(owner,
                                            [](wxWindow& child) {
                                                return child.GetId() == wxID_CLOSE && wxDynamicCast(&child, wxButton);
                                            }),
                                 wxButton);
        };
        // The card is the window that holds the close button, and upstream caps it at 90% of the
        // width it covers.
        const auto card = [&close_button](wxWindow& owner) { return close_button(owner)->GetParent(); };
        const auto width = [this](int wanted) {
            return std::min(panel_->FromDIP(wanted), panel_->GetClientSize().x * 9 / 10);
        };
        edit->SetFocus();
        command(*edit, wxEVT_BUTTON);
        wxTheApp->Yield(true);
        auto* nick = nick_in(*dialog);
        auto* close = close_button(*dialog);
        if (!require(dialog->IsShown() && modal_titled("Edit profile") == dialog && nick && close
                         && close->GetToolTipText() == "Close" && dialog->GetSize() == panel_->GetClientSize()
                         && card(*dialog)->GetSize().x == width(400) && !field->IsEnabled() && !edit->IsEnabled()
                         && nick->IsEnabled(),
                     "binding did not open a sized dialog that blocks the page"))
            return false;
        // The card rises into place from 2% of its height below it, as upstream's arrival, unless
        // the desktop turns animation off, and settles centred.
        const auto arriving = card(*dialog)->GetRect();
        const auto centred = (dialog->GetSize().y - arriving.height) / 2;
        if (!require(arriving.y >= centred && arriving.y - centred <= arriving.height * 2 / 100 + 1
                         && wait_for([&] { return card(*dialog)->GetRect().y == centred; }),
                     "the modal card did not rise into its centred place"))
            return false;
        const auto inside = card(*dialog)->GetRect();
        if (!require(inside.GetLeft() > 0 && inside.GetTop() > 0 && inside.GetBottom() < dialog->GetSize().y
                         && inside.GetHeight() <= dialog->GetSize().y * 85 / 100,
                     "the modal card is not centred inside its backdrop"))
            return false;
        if (!require(wait_for([&] { return wxWindow::FindFocus() && dialog->IsDescendant(wxWindow::FindFocus()); }),
                     "opening the modal did not move focus into it"))
            return false;
        nick->SetValue("Ada");
        if (!require(panel_->apply_edit(session, R"(dialog = Modal("Edit details", $show, [note, nick], "lg"))")
                             == UpdateResult::applied
                         && modal_titled("Edit details") == dialog && dialog->IsShown() && nick_in(*dialog) == nick
                         && card(*dialog)->GetSize().x == width(720) && nick->GetValue() == "Ada",
                     "editing an open modal replaced it or lost its content"))
            return false;
        command(*close, wxEVT_BUTTON);
        wxTheApp->Yield(true);
        if (!require(!dialog->IsShown() && field->IsEnabled() && edit->IsEnabled()
                         && wait_for([edit] { return wxWindow::FindFocus() == edit; }),
                     "closing did not hide the dialog, unblock the page or return focus"))
            return false;
        command(*edit, wxEVT_BUTTON);
        wxTheApp->Yield(true);
        nick = nick_in(*dialog);
        if (!require(dialog->IsShown() && nick && nick->GetValue() == "Ada",
                     "closing did not write the binding back or lost the field value"))
            return false;
        wxKeyEvent escape(wxEVT_CHAR_HOOK);
        escape.m_keyCode = WXK_ESCAPE;
        escape.SetEventObject(nick);
        nick->GetEventHandler()->ProcessEvent(escape);
        wxTheApp->Yield(true);
        if (!require(!dialog->IsShown() && field->IsEnabled(), "Escape did not dismiss the modal")) return false;
        command(*edit, wxEVT_BUTTON);
        wxTheApp->Yield(true);
        const auto click = [dialog](wxPoint at) {
            wxMouseEvent press(wxEVT_LEFT_DOWN);
            press.SetPosition(at);
            press.SetEventObject(dialog);
            dialog->GetEventHandler()->ProcessEvent(press);
            wxTheApp->Yield(true);
        };
        click(card(*dialog)->GetRect().GetPosition() + wxPoint(4, 4));
        if (!require(dialog->IsShown(), "a click inside the card dismissed the modal")) return false;
        click({2, 2});
        if (!require(!dialog->IsShown() && field->IsEnabled(), "a backdrop click did not dismiss the modal")) {
            return false;
        }
        command(*edit, wxEVT_BUTTON);
        const wxWeakRef<wxWindow> removed(dialog);
        if (!require(dialog->IsShown()
                         && panel_->apply_edit(session, "root = Stack([field, edit])") == UpdateResult::applied
                         && !dialog->IsShown() && field->IsEnabled(),
                     "removing an open modal left it shown"))
            return false;
        wxTheApp->Yield(true);
        if (!require(!removed, "removed modal dialog was not destroyed")) return false;
        const auto replay = panel_->begin_replay_stream();
        if (!require(
                replay
                    && panel_->replace_document(
                           replay,
                           R"(root = Stack([Button("Behind"), Modal("Replay notice", true, [TextContent("Shown")])])
)") == UpdateResult::applied,
                "modal replay fixture failed"))
            return false;
        wxTheApp->Yield(true);
        auto* notice = modal_titled("Replay notice");
        if (!require(notice && notice->IsShown(), "replayed open modal did not show")) return false;
        command(*close_button(*notice), wxEVT_BUTTON);
        wxTheApp->Yield(true);
        auto* behind = wxDynamicCast(find_child(*panel_,
                                                [](wxWindow& child) {
                                                    auto* button = wxDynamicCast(&child, wxButton);
                                                    return button && button->GetLabelText() == "Behind";
                                                }),
                                     wxButton);
        return require(!notice->IsShown() && behind && behind->GetParent()->IsEnabled(),
                       "replayed modal could not be dismissed locally");
    }

    RendererPanel* panel_ = nullptr;
    wxTimer timer_;
    wxUIActionSimulator simulator_;
    SessionId session_ = 0;
    wxTextCtrl* area_ = nullptr;
    wxChoice* choice_ = nullptr;
    wxWindow* radio_ = nullptr;
    wxCheckBox* notice_ = nullptr;
    wxNotebook* tabs_ = nullptr;
    std::optional<ActionEvent> action_;
    std::size_t actions_ = 0;
    bool pressed_ = false;
    bool focus_arrived_ = false;
    std::chrono::steady_clock::time_point deadline_;
    bool preview_;
    bool assets_registered_ = false;
};

} // namespace

class CatalogApp final : public wxApp {
public:
    bool OnInit() override {
        const bool preview = argc == 2 && wxString(argv[1]) == "--preview";
#ifdef __WXGTK__
        // The simulated keys go through GTK's own input method rather than a desktop input
        // daemon, such as IBus, which can drop a key on a display it does not serve.
        wxSetEnv("GTK_IM_MODULE", "gtk-im-context-simple");
#endif
        auto* frame = new CatalogFrame(preview);
        frame->Show();
        frame->Raise();
        frame->CallAfter([frame] { frame->start(); });
        return true;
    }
};

wxIMPLEMENT_APP(CatalogApp);
