#include "openui/wx/renderer_panel.hpp"

#include <wx/app.h>
#include <wx/choice.h>
#include <wx/dataview.h>
#include <wx/file.h>
#include <wx/filedlg.h>
#include <wx/filename.h>
#include <wx/frame.h>
#include <wx/gauge.h>
#include <wx/menu.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/timer.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <iostream>
#include <locale>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace openui::wx;

constexpr std::size_t max_csv_size = 64 * 1024;
constexpr std::size_t max_readings = 1024;
constexpr std::string_view sample = R"(station,temperature,humidity
North,20,44
North,24,56
South,26,60
South,30,76
)";
constexpr std::string_view declarations = R"oui($station = "All"
heading = InlineHeader("Sensor readings", "Choose a station to inspect its measurements.")
station = Select("station", [SelectItem("All", "All stations"), SelectItem("North", "North"), SelectItem("South", "South")], "Choose station", null, $station)
reading = Query("summarize", {station: $station == null ? "All" : $station}, {station: "Loading", count: 0, temperature: 0, humidity: null, north: null, south: null})
summary = WxSensorSummary(reading.station, reading.count, reading.temperature)
humidity = WxHumidityGauge("Mean relative humidity", reading.humidity)
)oui";
constexpr std::string_view comparison_declarations =
    R"oui(comparison = Table([Col("Station", ["North", "South"], "string"), Col("Mean humidity (%)", [reading.north, reading.south], "number")])
chart = BarChart(["North", "South"], [Series("Mean humidity (%)", [reading.north, reading.south])], "grouped")
)oui";

struct Reading {
    bool north;
    double temperature;
    double humidity;
};

using Readings = std::vector<Reading>;

std::optional<double> number(std::string_view text) {
    double value;
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end || !std::isfinite(value)) return std::nullopt;
    return value;
}

std::optional<Readings> parse_csv(std::string_view text) {
    if (text.size() > max_csv_size) return std::nullopt;
    std::istringstream input{std::string(text)};
    std::string line;
    const auto trim_cr = [](std::string& row) {
        if (row.ends_with('\r')) row.pop_back();
    };
    if (!std::getline(input, line)) return std::nullopt;
    trim_cr(line);
    if (line != "station,temperature,humidity") return std::nullopt;

    Readings readings;
    while (std::getline(input, line)) {
        trim_cr(line);
        const std::string_view row(line);
        const auto first = row.find(',');
        if (first == std::string_view::npos || readings.size() == max_readings) return std::nullopt;
        const auto second = row.find(',', first + 1);
        if (second == std::string_view::npos) return std::nullopt;
        const auto station = row.substr(0, first);
        const auto temperature = number(row.substr(first + 1, second - first - 1));
        const auto humidity = number(row.substr(second + 1));
        if ((station != "North" && station != "South") || !temperature || !humidity || *temperature < -100
            || *temperature > 100 || *humidity < 0 || *humidity > 100)
            return std::nullopt;
        readings.push_back({station == "North", *temperature, *humidity});
    }
    if (readings.empty()) return std::nullopt;
    return readings;
}

struct Summary {
    std::size_t count = 0;
    double temperature = 0;
    double humidity = 0;

    void add(const Reading& reading) {
        ++count;
        temperature += reading.temperature;
        humidity += reading.humidity;
    }

    double mean(double sum) const { return count ? sum / static_cast<double>(count) : 0; }
};

std::optional<std::string> query(const Readings& readings, const ToolRequest& request) {
    if (request.kind != ToolKind::query || request.name != "summarize") return std::nullopt;
    std::string_view station;
    if (request.arguments_json == R"({"station":"North"})")
        station = "North";
    else if (request.arguments_json == R"({"station":"South"})")
        station = "South";
    else if (request.arguments_json == R"({"station":"All"})")
        station = "All";
    else
        return std::nullopt;

    Summary selected, north, south;
    for (const auto& reading : readings) {
        (reading.north ? north : south).add(reading);
        if (station == "All" || reading.north == (station == "North")) selected.add(reading);
    }
    std::ostringstream json;
    json.imbue(std::locale::classic());
    json << "{\"station\":\"" << station << "\",\"count\":" << selected.count
         << ",\"temperature\":" << selected.mean(selected.temperature);
    const auto humidity = [&json](std::string_view name, const Summary& summary) {
        json << ",\"" << name << "\":";
        if (summary.count)
            json << summary.mean(summary.humidity);
        else
            json << "null";
    };
    humidity("humidity", selected);
    humidity("north", north);
    humidity("south", south);
    json << '}';
    return json.str();
}

class HumidityGauge final : public wxPanel {
public:
    explicit HumidityGauge(wxWindow* parent)
        : wxPanel(parent), label_(new wxStaticText(this, wxID_ANY, {})), gauge_(new wxGauge(this, wxID_ANY, 100)) {
        auto* layout = new wxBoxSizer(wxVERTICAL);
        layout->Add(label_, 0, wxBOTTOM, FromDIP(5));
        layout->Add(gauge_, 0, wxEXPAND);
        SetSizer(layout);
    }

    void update(const wxString& label, const double* percent) {
        label_->SetLabelText(label + (percent ? wxString::Format(" %.1f%%", *percent) : wxString(" - No readings")));
        gauge_->Show(percent != nullptr);
        if (percent) gauge_->SetValue(static_cast<int>(std::lround(std::clamp(*percent, 0.0, 100.0))));
        Layout();
    }

    int percentage() const { return gauge_->GetValue(); }

private:
    wxStaticText* label_;
    wxGauge* gauge_;
};

NativeComponentRegistry sensor_components() {
    return {
        {"WxSensorSummary",
         {{"station", NativePropertyType::string},
          {"count", NativePropertyType::number},
          {"temperature", NativePropertyType::number}},
         [](wxWindow* parent) -> wxWindow* { return new wxStaticText(parent, wxID_ANY, {}); },
         [](wxWindow& window, std::span<const NativeValue> values) {
             const auto station = wxString::FromUTF8(std::get<std::string>(values[0]));
             const auto count = std::get<double>(values[1]);
             const auto average = std::get<double>(values[2]);
             dynamic_cast<wxStaticText&>(window).SetLabelText(
                 station
                 + (count ? wxString::Format(" - %.0f readings - Mean temperature %.1f C", count, average)
                          : wxString(" - No readings")));
         }},
        {"WxHumidityGauge",
         {{"label", NativePropertyType::string}, {"percent", NativePropertyType::number, false}},
         [](wxWindow* parent) -> wxWindow* { return new HumidityGauge(parent); },
         [](wxWindow& window, std::span<const NativeValue> values) {
             dynamic_cast<HumidityGauge&>(window).update(wxString::FromUTF8(std::get<std::string>(values[0])),
                                                         std::get_if<double>(&values[1]));
         }},
    };
}

enum Menu { load_sample = wxID_HIGHEST + 1, summary_view, comparison_view };

class InspectorFrame final : public wxFrame {
public:
    InspectorFrame()
        : wxFrame(nullptr, wxID_ANY, "OpenUI WX Data Inspector", wxDefaultPosition, {720, 620}), timer_(this) {
        CreateStatusBar();
        auto* file = new wxMenu;
        file->Append(wxID_OPEN, "&Open sensor CSV...\tCtrl+O");
        file->Append(load_sample, "Load &sample");
        file->AppendSeparator();
        file->Append(wxID_EXIT, "E&xit");
        auto* view = new wxMenu;
        view->AppendRadioItem(summary_view, "&Station summary");
        view->AppendRadioItem(comparison_view, "&Compare stations");
        auto* menus = new wxMenuBar;
        menus->Append(file, "&File");
        menus->Append(view, "&View");
        SetMenuBar(menus);
        Bind(wxEVT_MENU, [this](wxCommandEvent&) { open_csv(); }, wxID_OPEN);
        Bind(wxEVT_MENU, [this](wxCommandEvent&) { use_sample(); }, load_sample);
        Bind(wxEVT_MENU, [this](wxCommandEvent&) { Close(); }, wxID_EXIT);
        Bind(wxEVT_MENU, [this](wxCommandEvent&) { switch_view(false); }, summary_view);
        Bind(wxEVT_MENU, [this](wxCommandEvent&) { switch_view(true); }, comparison_view);
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) { poll(); }, timer_.GetId());

        RendererOptions options;
        options.allowed_tools = {{"summarize", ToolKind::query}};
        renderer_ = new RendererPanel(this, options, InspectionMode::disabled, sensor_components());
        auto* layout = new wxBoxSizer(wxVERTICAL);
        layout->Add(renderer_, 1, wxEXPAND | wxALL, FromDIP(10));
        SetSizer(layout);
    }

    void start() { use_sample(); }

    bool verify() {
        const bool passed = verify_preview() && verify_registry_boundaries();
        if (passed) {
            std::cout << "Verified registered controls, query-driven identity, computed rows, and factory cleanup.\n";
        } else {
            for (const auto& diagnostic : renderer_->diagnostics()) {
                std::cerr << diagnostic.code << ' ' << diagnostic.statement << '\n';
            }
        }
        return passed;
    }

private:
    void use_sample() {
        readings_ = *parse_csv(sample);
        dataset_ = "Bundled sensor sample";
        render_dataset();
    }

    void open_csv() {
        wxFileDialog dialog(this, "Open a sensor CSV", {}, {}, "CSV files (*.csv)|*.csv",
                            wxFD_OPEN | wxFD_FILE_MUST_EXIST);
        if (dialog.ShowModal() != wxID_OK) return;
        wxFile file;
        if (wxFileName::Exists(dialog.GetPath(), wxFILE_EXISTS_REGULAR)) {
            file.Open(dialog.GetPath(), wxFile::read);
        }
        const auto size = file.IsOpened() ? file.Length() : wxInvalidOffset;
        if (size <= 0 || size > static_cast<wxFileOffset>(max_csv_size)) {
            wxMessageBox("Choose a readable sensor CSV of up to 64 KiB.", "Could not load CSV", wxOK | wxICON_ERROR,
                         this);
            return;
        }
        std::string bytes(static_cast<std::size_t>(size), '\0');
        auto rows = file.Read(bytes.data(), bytes.size()) == size ? parse_csv(bytes) : std::nullopt;
        if (!rows) {
            wxMessageBox("Expected station,temperature,humidity with North or South stations and numeric measurements.",
                         "Invalid sensor CSV", wxOK | wxICON_ERROR, this);
            return;
        }
        readings_ = std::move(*rows);
        dataset_ = dialog.GetFilename();
        render_dataset();
    }

    static std::string view_source(bool comparison) {
        if (!comparison) return "root = Stack([heading, station, summary, humidity])\n";
        return "root = Stack([heading, station, summary, humidity, comparison, chart])\n"
            + std::string(comparison_declarations);
    }

    void switch_view(bool compare) {
        if (compare == comparison_) return;
        if (renderer_->apply_edit(session_, view_source(compare)) == UpdateResult::applied) {
            comparison_ = compare;
        } else {
            SetStatusText("Could not switch sensor views");
        }
        GetMenuBar()->Check(comparison_ ? comparison_view : summary_view, true);
    }

    void render_dataset() {
        session_ = renderer_->begin_stream();
        if (!session_
            || renderer_->replace_document(session_, view_source(comparison_) + std::string(declarations))
                != UpdateResult::applied) {
            SetStatusText("Could not start the sensor preview");
            timer_.Stop();
            return;
        }
        timer_.Start(100);
        poll();
    }

    void poll() {
        for (const auto& request : renderer_->poll_tools(session_)) {
            const auto result = query(readings_, request);
            const auto update = renderer_->complete_tool(session_, request.id, result.has_value(), result.value_or(""));
            SetStatusText(update == UpdateResult::applied && result
                              ? dataset_ + wxString::Format(" - %zu readings loaded", readings_.size())
                              : wxString("Sensor query rejected"));
        }
    }

    template <typename Control>
    Control* named(const wxString& statement) const {
        return dynamic_cast<Control*>(wxWindow::FindWindowByName("openui:" + statement, renderer_));
    }

    bool verify_registry_boundaries() {
        auto* standard = new RendererPanel(this);
        standard->Hide();
        const auto unregistered = standard->begin_stream();
        if (!unregistered
            || standard->replace_document(unregistered, "root = WxHumidityGauge(\"test\", 50)") != UpdateResult::applied
            || !std::any_of(standard->diagnostics().begin(), standard->diagnostics().end(),
                            [](const auto& problem) { return problem.code == "unknown-component"; }))
            return false;

        NativeComponent failing{
            "WxFailingControl",
            {},
            [](wxWindow* parent) -> wxWindow* {
                auto* partial = new wxStaticText(parent, wxID_ANY, "Partial");
                partial->SetName("unfinished-custom-control");
                return nullptr;
            },
            [](wxWindow&, std::span<const NativeValue>) {},
        };
        auto* isolated = new RendererPanel(this, {}, InspectionMode::disabled, {std::move(failing)});
        isolated->Hide();
        const auto session = isolated->begin_stream();
        const bool passed = session
            && isolated->replace_document(session, "root = WxFailingControl()") == UpdateResult::applied
            && !wxWindow::FindWindowByName("unfinished-custom-control", isolated)
            && std::any_of(isolated->diagnostics().begin(), isolated->diagnostics().end(),
                           [](const auto& problem) { return problem.code == "native-component-failed"; });
        isolated->Destroy();
        standard->Destroy();
        return passed;
    }

    static bool expect(bool condition, const char* message) {
        if (!condition) std::cerr << message << '\n';
        return condition;
    }

    bool verify_preview() {
        auto* summary = named<wxStaticText>("summary");
        auto* gauge = named<HumidityGauge>("humidity");
        auto* choice = named<wxChoice>("station");
        if (!expect(summary && gauge && choice && summary->GetLabelText().Contains("25.0") && gauge->percentage() == 59
                        && choice->SetStringSelection("North"),
                    "The bundled all-station summary or station control is incorrect."))
            return false;
        wxCommandEvent selected(wxEVT_CHOICE, choice->GetId());
        selected.SetEventObject(choice);
        choice->GetEventHandler()->ProcessEvent(selected);
        poll();
        if (!expect(named<wxStaticText>("summary") == summary && named<HumidityGauge>("humidity") == gauge
                        && summary->GetLabelText().Contains("22.0") && gauge->percentage() == 50,
                    "The North query failed to update the existing native controls."))
            return false;
        if (!expect(renderer_->apply_edit(session_, R"(heading = InlineHeader("Updated sensor readings"))")
                            == UpdateResult::applied
                        && named<HumidityGauge>("humidity") == gauge && gauge->percentage() == 50
                        && renderer_->diagnostics().empty(),
                    "An unrelated source edit changed the gauge or produced diagnostics."))
            return false;

        switch_view(true);
        const auto* table = named<wxDataViewListCtrl>("comparison");
        if (!expect(named<wxStaticText>("summary") == summary && named<HumidityGauge>("humidity") == gauge
                        && named<wxChoice>("station") == choice && choice->GetStringSelection() == "North"
                        && gauge->percentage() == 50 && table && table->GetItemCount() == 2
                        && table->GetTextValue(0, 1) == "50" && table->GetTextValue(1, 1) == "68",
                    "The comparison view changed the station or showed incorrect table values."))
            return false;
        if (!expect(choice->SetStringSelection("Choose station"), "The station chooser has no clear entry."))
            return false;
        choice->GetEventHandler()->ProcessEvent(selected);
        poll();
        return expect(gauge->percentage() == 59 && summary->GetLabelText().Contains("25.0")
                          && renderer_->diagnostics().empty(),
                      "Clearing the station did not restore the aggregate.");
    }

    RendererPanel* renderer_ = nullptr;
    wxTimer timer_;
    SessionId session_ = 0;
    Readings readings_;
    wxString dataset_;
    bool comparison_ = false;
};

} // namespace

class InspectorApp final : public wxApp {
public:
    bool OnInit() override {
        const bool verify = argc == 2 && wxString(argv[1]) == "--verify";
        auto* frame = new InspectorFrame;
        frame->Show();
        frame->CallAfter([this, frame, verify] {
            frame->start();
            if (verify) {
                verification_result_ = frame->verify() ? 0 : 1;
                frame->Close();
            }
        });
        return true;
    }

    int OnRun() override {
        const auto result = wxApp::OnRun();
        return verification_result_.value_or(result);
    }

private:
    std::optional<int> verification_result_;
};

wxIMPLEMENT_APP(InspectorApp);
