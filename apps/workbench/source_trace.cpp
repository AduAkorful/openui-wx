#include "source_trace.hpp"

#include <locale>
#include <sstream>

namespace openui::workbench {

std::string_view trace_name(TraceKind kind) {
    switch (kind) {
    case TraceKind::begin: return "stream.begin";
    case TraceKind::append: return "stream.chunk";
    case TraceKind::batch: return "stream.batch";
    case TraceKind::finish: return "stream.end";
    case TraceKind::cancel: return "stream.cancel";
    }
    return "unknown";
}

std::string_view trace_result(wx::UpdateResult result) {
    using wx::UpdateResult;
    switch (result) {
    case UpdateResult::applied: return "applied";
    case UpdateResult::stale_session: return "stale_session";
    case UpdateResult::closed: return "closed";
    case UpdateResult::byte_limit: return "byte_limit";
    case UpdateResult::invalid_utf8: return "invalid_utf8";
    case UpdateResult::truncated_utf8: return "truncated_utf8";
    case UpdateResult::runtime_failure: return "runtime_failure";
    case UpdateResult::wrong_thread: return "wrong_thread";
    case UpdateResult::busy: return "busy";
    case UpdateResult::tool_rejected: return "tool_rejected";
    }
    return "unknown";
}

Structure structure_of(const wx::RendererPanel& renderer) {
    // Fingerprint only component types, parent positions and diagnostic codes.
    // It is used for local equality checks, never for identifying user data.
    Structure result{14695981039346656037ull, 0, renderer.diagnostics().size()};
    const auto add = [&result](std::string_view value) {
        for (const unsigned char byte : value) {
            result.fingerprint ^= byte;
            result.fingerprint *= 1099511628211ull;
        }
        result.fingerprint ^= 0xff;
        result.fingerprint *= 1099511628211ull;
    };
    if (const auto* snapshot = renderer.inspection()) {
        result.components = snapshot->components.size();
        for (const auto& component : snapshot->components) {
            add(component.type);
            add(component.parent ? std::to_string(*component.parent) : "root");
        }
    }
    add("diagnostics");
    for (const auto& diagnostic : renderer.diagnostics()) add(diagnostic.code);
    return result;
}

void SourceTrace::start(const wx::RendererPanel& renderer) {
    events_.clear();
    session_ = renderer.inspection() ? renderer.inspection()->session : 0;
    bytes_ = 0;
    dropped_ = 0;
    start_ = std::chrono::steady_clock::now();
    record(TraceKind::begin, {}, session_ ? wx::UpdateResult::applied : wx::UpdateResult::runtime_failure,
           renderer);
}

void SourceTrace::record(TraceKind kind, std::string_view bytes, wx::UpdateResult result,
                         const wx::RendererPanel& renderer) {
    constexpr std::size_t event_limit = 4096;
    constexpr std::size_t byte_limit = 1024 * 1024;
    if (dropped_ || events_.size() == event_limit || bytes.size() > byte_limit - bytes_) {
        ++dropped_;
        return;
    }
    const auto elapsed = std::chrono::steady_clock::now() - start_;
    const auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
    const auto* snapshot = renderer.inspection();
    events_.push_back({kind, std::string(bytes), result, static_cast<std::uint64_t>(millis),
                       snapshot ? snapshot->revision : 0, structure_of(renderer)});
    bytes_ += bytes.size();
}

std::string SourceTrace::summary_jsonl() const {
    std::ostringstream json;
    json.imbue(std::locale::classic());
    json << R"({"format":"openui-wx-trace","version":1,"completeness":"summary","replayable":false,)"
         << R"("clock":"relative_monotonic_ms","scope":"source_transport","source_included":false,"dropped":)"
         << dropped_ << "}\n";
    for (std::size_t i = 0; i < events_.size(); ++i) {
        const auto& event = events_[i];
        json << "{\"seq\":" << i + 1 << ",\"session\":" << session_ << ",\"revision\":" << event.revision
             << ",\"elapsed_ms\":" << event.elapsed_ms << ",\"kind\":\"" << trace_name(event.kind)
             << "\",\"result\":\"" << trace_result(event.result) << "\",\"source_bytes\":" << event.bytes.size()
             << ",\"component_count\":" << event.structure.components
             << ",\"diagnostic_count\":" << event.structure.diagnostics << "}\n";
    }
    return json.str();
}

} // namespace openui::workbench
