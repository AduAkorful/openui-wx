#include "trace_report.hpp"

#include "ui_text.hpp"

#include <wx/stdpaths.h>

#include <iostream>
#include <locale>
#include <sstream>
#include <string>

namespace openui::workbench {

using wx::UpdateResult;

bool has_source_bytes(TraceKind kind) { return kind == TraceKind::append || kind == TraceKind::batch; }

wxString format_stream_metrics(const std::optional<StreamMetrics>& metrics, const wxString& missing) {
    if (!metrics) return missing;
    const auto duration = [](const std::optional<std::uint64_t>& ns) -> wxString {
        if (!ns) return "Phase skipped";
        if (*ns < 1000) return wxString::Format("%llu ns", static_cast<unsigned long long>(*ns));
        return wxString::Format("%.3f ms", static_cast<double>(*ns) / 1'000'000.0);
    };
    auto value = "Runtime  " + duration(metrics->runtime_ns) + "\nNative reconciliation  "
        + duration(metrics->reconciliation_ns);
    if (metrics->reconciliation_ns) {
        value += "\n\nWidget changes\n";
        if (metrics->changes_omitted)
            value += "Widget changes omitted at capture limit.";
        else if (metrics->changes.empty())
            value += "No widget changes.";
        else {
            value += "Operation / ID / Component / Statement\n";
            const auto marker = metrics->changes.rfind("\nOmitted ");
            const auto omitted = metrics->changes.starts_with("Omitted ") ? 0
                : marker == std::string::npos                             ? marker
                                                                          : marker + 1;
            value += display(metrics->changes.substr(0, omitted));
            if (omitted != std::string::npos) {
                const auto count = metrics->changes.substr(omitted + 8);
                value += display(count.substr(0, count.find(' '))) + " widget changes omitted.";
            }
        }
    }
    return value;
}

#ifdef OPENUIWX_WORKBENCH_VERIFY
bool is_banner_event(const SourceEvent& event) {
    return event.kind == TraceKind::append && event.bytes.find("banner = Callout") != std::string::npos;
}

bool profiles_banner(const std::optional<StreamMetrics>& metrics) {
    if (!metrics || !metrics->runtime_ns || !metrics->reconciliation_ns) return false;
    bool created_banner = false;
    std::istringstream changes(metrics->changes);
    for (std::string line; std::getline(changes, line);) {
        if (line.starts_with("Created") && line.find("banner") != std::string::npos) created_banner = true;
        if (line.find("nameField") != std::string::npos && (line.starts_with("Created") || line.starts_with("Removed")))
            return false;
    }
    return created_banner;
}
#endif

wxString escaped_trace_bytes(std::string_view bytes) {
    constexpr std::string_view hex = "0123456789abcdef";
    std::string excerpt;
    for (const unsigned char byte : bytes) {
        if (byte == '\n' || byte == '\t' || (byte >= 32 && byte <= 126 && byte != '\\')) {
            excerpt.push_back(static_cast<char>(byte));
        } else {
            excerpt += "\\x";
            excerpt.push_back(hex[byte >> 4]);
            excerpt.push_back(hex[byte & 15]);
        }
    }
    return display(excerpt);
}

wxString trace_source_excerpt(std::string_view bytes) {
    auto excerpt = escaped_trace_bytes(bytes.substr(0, trace_preview_bytes));
    if (bytes.size() > trace_preview_bytes) excerpt += display("\n…");
    return excerpt;
}

wxString trace_check_command(const wxString& path) {
    const auto quote = [](wxString argument) {
#ifdef __WXMSW__
        // PowerShell treats U+2018 through U+201B as single quotation marks.
        for (const auto quote : {"'", "‘", "’", "‚", "‛"}) {
            const auto character = display(quote);
            argument.Replace(character, character + character);
        }
#else
        argument.Replace("'", "'\\''");
#endif
        return "'" + argument + "'";
    };
    auto command = quote(wxStandardPaths::Get().GetExecutablePath()) + " --check-trace " + quote(path);
#ifdef __WXMSW__
    command.Prepend("& ");
#endif
    return command;
}

wxString trace_comparison_side(wx::UpdateResult result, const Structure& structure,
                               const std::optional<StructureDetails>& details,
                               const std::optional<StructureDetails>& other, std::optional<std::uint64_t> state,
                               bool clock_set) {
    std::ostringstream side;
    side << "Result  " << trace_result(result) << "\nStructure fingerprint  " << std::hex << structure.fingerprint
         << std::dec;
    if (state) side << "\nState fingerprint  " << std::hex << *state << std::dec;
    if (!clock_set) side << "\nLogical clock rejected the event time.";
    const auto write_entries = [&](const std::string StructureDetails::* entries, bool numbered) {
        if (!details) {
            side << "Details unavailable.\n";
            return;
        }
        if ((details.value().*entries).empty()) {
            side << "None\n";
            return;
        }
        std::istringstream lines(details.value().*entries);
        std::istringstream comparison(other ? other.value().*entries : std::string{});
        std::string line;
        std::string counterpart;
        for (std::size_t index = 0; std::getline(lines, line); ++index) {
            const bool changed = other && (!std::getline(comparison, counterpart) || line != counterpart);
            side << (changed ? "* " : "  ");
            if (numbered) side << index << "  ";
            side << line << '\n';
        }
    };
    side << "\n\nComponents (" << structure.components << ")  [index, type, parent]\n";
    write_entries(&StructureDetails::components, true);
    side << "\nDiagnostic codes (" << structure.diagnostics << ")\n";
    write_entries(&StructureDetails::diagnostics, false);
    return display(side.str());
}

void print_trace_difference(const SourceEvent& expected, const TraceDifference& replayed, bool includes_state) {
    std::ostringstream report;
    report.imbue(std::locale::classic());
    report << R"({"type":"openui-wx-trace-difference","version":1,"event":)" << replayed.event << ",\"kind\":\""
           << trace_name(expected.kind) << "\",\"clock_applied\":" << (replayed.clock_set ? "true" : "false");
    const auto write_side = [&](std::string_view name, UpdateResult result, const Structure& structure,
                                std::uint64_t state) {
        report << ",\"" << name << "\":{\"result\":\"" << trace_result(result)
               << "\",\"components\":" << structure.components << ",\"diagnostics\":" << structure.diagnostics
               << ",\"structure_fingerprint\":\"" << std::hex << structure.fingerprint << std::dec << '"';
        if (includes_state) report << ",\"state_fingerprint\":\"" << std::hex << state << std::dec << '"';
        report << '}';
    };
    write_side("expected", expected.result, expected.structure, expected.state_fingerprint);
    write_side("replayed", replayed.result, replayed.structure, replayed.state_fingerprint);
    report << "}\n";
    std::cerr << report.str();
}

} // namespace openui::workbench
