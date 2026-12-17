#include "source_trace.hpp"

#include <wx/file.h>
#include <wx/filename.h>

#include <algorithm>
#include <array>
#include <locale>
#include <sstream>
#include <utility>

namespace openui::workbench {

namespace {

constexpr std::size_t event_limit = 4096;
constexpr std::size_t byte_limit = 1024 * 1024;

// Version 1 source-transport traces use little-endian unsigned 64-bit words.
constexpr std::string_view replay_magic = "OUWXTR1\n";
constexpr std::size_t event_fields = 9;
constexpr std::size_t max_file_bytes = replay_magic.size() + 16 + event_limit * event_fields * 8 + byte_limit;
constexpr std::array kinds{TraceKind::begin, TraceKind::append, TraceKind::batch, TraceKind::finish,
                           TraceKind::cancel};
using wx::UpdateResult;
constexpr std::array results{
    UpdateResult::applied, UpdateResult::stale_session, UpdateResult::closed, UpdateResult::byte_limit,
    UpdateResult::invalid_utf8, UpdateResult::truncated_utf8, UpdateResult::runtime_failure,
    UpdateResult::wrong_thread, UpdateResult::busy, UpdateResult::tool_rejected
};

bool terminal(TraceKind kind, UpdateResult result) {
    return result != UpdateResult::applied ||
        (kind != TraceKind::begin && kind != TraceKind::append);
}

template <std::size_t Count>
bool write_words(wxTempFile& file, const std::array<std::uint64_t, Count>& words) {
    std::array<unsigned char, Count * 8> bytes{};
    for (std::size_t i = 0; i < Count; ++i) {
        for (std::size_t byte = 0; byte < 8; ++byte) {
            bytes[i * 8 + byte] = static_cast<unsigned char>(words[i] >> (8 * byte));
        }
    }
    return file.Write(bytes.data(), bytes.size());
}

template <std::size_t Count>
bool read_words(wxFile& file, std::array<std::uint64_t, Count>& words) {
    std::array<unsigned char, Count * 8> bytes;
    if (file.Read(bytes.data(), bytes.size()) != static_cast<wxFileOffset>(bytes.size())) return false;
    for (std::size_t i = 0; i < Count; ++i) {
        words[i] = 0;
        for (std::size_t byte = 0; byte < 8; ++byte) {
            words[i] |= static_cast<std::uint64_t>(bytes[i * 8 + byte]) << (8 * byte);
        }
    }
    return true;
}

} // namespace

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

bool SourceTrace::can_export_replay() const {
    return session_ && !dropped_ && events_.size() >= 2 && terminal(events_.back().kind, events_.back().result);
}

bool SourceTrace::write_replay(const wxString& path) const {
    if (!can_export_replay()) return false;
    wxTempFile file(path);
    if (!file.IsOpened() || !file.Write(replay_magic.data(), replay_magic.size()) ||
        !write_words(file, std::array<std::uint64_t, 2>{session_, events_.size()})) return false;

    for (std::size_t i = 0; i < events_.size(); ++i) {
        const auto& event = events_[i];
        const auto kind = std::ranges::find(kinds, event.kind) - kinds.begin();
        const auto result = std::ranges::find(results, event.result) - results.begin();
        const std::array<std::uint64_t, event_fields> fields{
            i + 1, event.elapsed_ms, event.revision, static_cast<std::uint64_t>(kind),
            static_cast<std::uint64_t>(result), event.structure.components, event.structure.diagnostics,
            event.structure.fingerprint, event.bytes.size()
        };
        if (!write_words(file, fields) ||
            (!event.bytes.empty() && !file.Write(event.bytes.data(), event.bytes.size()))) return false;
    }
    return file.Commit();
}

std::optional<SourceTrace> SourceTrace::read_replay(const wxString& path) {
    if (!wxFileName::FileExists(path)) return std::nullopt;
    wxFile file(path);
    if (!file.IsOpened() || file.GetKind() != wxFILE_KIND_DISK) return std::nullopt;
    const auto length = file.Length();
    if (length < static_cast<wxFileOffset>(replay_magic.size() + 16) ||
        length > static_cast<wxFileOffset>(max_file_bytes)) return std::nullopt;
    std::array<char, replay_magic.size()> magic;
    if (file.Read(magic.data(), magic.size()) != static_cast<wxFileOffset>(magic.size()) ||
        std::string_view(magic.data(), magic.size()) != replay_magic) return std::nullopt;

    std::array<std::uint64_t, 2> header;
    if (!read_words(file, header)) return std::nullopt;
    const auto [session, count] = header;
    if (!session || count < 2 || count > event_limit) return std::nullopt;

    SourceTrace trace;
    trace.session_ = session;
    trace.events_.reserve(static_cast<std::size_t>(count));
    for (std::uint64_t i = 0; i < count; ++i) {
        std::array<std::uint64_t, event_fields> fields;
        if (!read_words(file, fields)) return std::nullopt;
        const auto [seq, elapsed, revision, kind_id, result_id, components, diagnostics, fingerprint, size] = fields;
        if (seq != i + 1 || kind_id >= kinds.size() || result_id >= results.size() ||
            size > byte_limit - trace.bytes_ ||
            !std::in_range<std::size_t>(components) || !std::in_range<std::size_t>(diagnostics)) return std::nullopt;

        const auto kind = kinds[kind_id];
        const auto result = results[result_id];
        if ((kind == TraceKind::begin) != (i == 0) || terminal(kind, result) != (i + 1 == count) ||
            (size && kind != TraceKind::append && kind != TraceKind::batch) ||
            (kind == TraceKind::batch && i != 1)) return std::nullopt;
        if (!trace.events_.empty() && (elapsed < trace.events_.back().elapsed_ms ||
                                      revision < trace.events_.back().revision)) return std::nullopt;

        std::string bytes(static_cast<std::size_t>(size), '\0');
        if (size && file.Read(bytes.data(), bytes.size()) != static_cast<wxFileOffset>(size)) return std::nullopt;
        trace.bytes_ += bytes.size();
        trace.events_.push_back({kind, std::move(bytes), result, elapsed, revision,
                                 {fingerprint, static_cast<std::size_t>(components),
                                  static_cast<std::size_t>(diagnostics)}});
    }

    char extra;
    if (file.Read(&extra, 1) != 0) return std::nullopt;
    return trace;
}

} // namespace openui::workbench
