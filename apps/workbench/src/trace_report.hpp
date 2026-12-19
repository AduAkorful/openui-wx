#pragma once

// Formatting of source traces and of replay differences, for the trace pages and the command line.

#include "source_trace.hpp"

#include <wx/string.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace openui::workbench {

struct TraceDifference {
    std::size_t event;
    wx::UpdateResult result;
    Structure structure;
    std::uint64_t state_fingerprint;
    bool clock_set;
    std::optional<StructureDetails> details;
};

inline constexpr std::size_t trace_preview_bytes = 512;

bool has_source_bytes(TraceKind kind);
wxString format_stream_metrics(const std::optional<StreamMetrics>& metrics, const wxString& missing);
#ifdef OPENUIWX_WORKBENCH_VERIFY
bool is_banner_event(const SourceEvent& event);
bool profiles_banner(const std::optional<StreamMetrics>& metrics);
#endif
// Printable bytes as text, everything else as escapes.
wxString escaped_trace_bytes(std::string_view bytes);
wxString trace_source_excerpt(std::string_view bytes);
// The shell command that checks a saved trace file.
wxString trace_check_command(const wxString& path);
wxString trace_comparison_side(wx::UpdateResult result, const Structure& structure,
                               const std::optional<StructureDetails>& details,
                               const std::optional<StructureDetails>& other,
                               std::optional<std::uint64_t> state, bool clock_set);
void print_trace_difference(const SourceEvent& expected, const TraceDifference& replayed, bool includes_state);

} // namespace openui::workbench
