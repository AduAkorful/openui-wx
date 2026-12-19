#pragma once

#include "openui/wx/renderer_panel.hpp"

#include <wx/string.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openui::workbench {

enum class TraceKind { begin, append, batch, finish, cancel, text_edit, text_position };

struct Structure {
    std::uint64_t fingerprint;
    std::size_t components;
    std::size_t diagnostics;
    bool operator==(const Structure&) const = default;
};

struct StructureDetails {
    std::string components;
    std::string diagnostics;
    std::size_t size() const { return components.size() + diagnostics.size(); }
};

struct StreamMetrics {
    std::optional<std::uint64_t> runtime_ns;
    std::optional<std::uint64_t> reconciliation_ns;
    std::string changes;
    bool changes_omitted = false;
};

struct SourceEvent {
    TraceKind kind;
    std::string bytes;
    wx::UpdateResult result;
    std::uint64_t elapsed_ms;
    std::uint64_t revision;
    Structure structure;
    std::string input_key;
    std::uint64_t caret = 0;
    std::uint64_t state_fingerprint = 0;
    std::optional<StructureDetails> details;
    std::optional<StreamMetrics> metrics;
};

std::optional<StreamMetrics> stream_metrics_of(TraceKind kind, wx::UpdateResult result,
                                                const wx::RendererPanel& renderer);
std::string_view trace_name(TraceKind kind);
std::string_view trace_result(wx::UpdateResult result);
Structure structure_of(const wx::RendererPanel& renderer);
std::optional<StructureDetails> structure_details_of(const wx::RendererPanel& renderer);
std::uint64_t state_fingerprint(const wx::RendererPanel& renderer);

class SourceTrace {
public:
    void start(const wx::RendererPanel& renderer, bool includes_text_input = false);
    void record(TraceKind kind, std::string_view bytes, wx::UpdateResult result,
                const wx::RendererPanel& renderer, std::string_view input_key = {}, std::uint64_t caret = 0);

    const std::vector<SourceEvent>& events() const noexcept { return events_; }
    bool includes_text_input() const noexcept { return includes_text_input_; }
    bool is_prefix() const noexcept { return is_prefix_; }
    std::size_t dropped() const noexcept { return dropped_; }
    std::string summary_jsonl() const;
    bool can_export_replay() const;
    bool write_replay(const wxString& path) const;
    bool write_failing_prefix(const wxString& path, std::size_t last_event) const;
    static std::optional<SourceTrace> read_replay(const wxString& path);

private:
    bool write_events(const wxString& path, std::size_t count, bool prefix) const;

    std::vector<SourceEvent> events_;
    std::chrono::steady_clock::time_point start_;
    wx::SessionId session_ = 0;
    std::size_t bytes_ = 0;
    std::size_t detail_bytes_ = 0;
    std::size_t metrics_bytes_ = 0;
    std::size_t dropped_ = 0;
    bool includes_text_input_ = false;
    bool is_prefix_ = false;
};

} // namespace openui::workbench
