#include "source_trace.hpp"

#include "openui/wx/utf8_stream.hpp"

#include <wx/file.h>
#include <wx/filename.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <locale>
#include <sstream>
#include <utility>

namespace openui::workbench {

namespace {

constexpr std::size_t event_limit = 4096;
constexpr std::size_t byte_limit = 1024 * 1024;
constexpr std::size_t detail_byte_limit = 1024 * 1024;
constexpr std::size_t boundary_detail_limit = 4096;
constexpr std::size_t metrics_byte_limit = 512 * 1024;
constexpr std::size_t boundary_metrics_limit = 4096;

bool profiles_stream(TraceKind kind) {
    return kind == TraceKind::append || kind == TraceKind::batch || kind == TraceKind::finish;
}

// Replay traces use little-endian unsigned 64-bit words.
constexpr std::string_view source_magic = "OUWXTR1\n";
constexpr std::string_view input_magic = "OUWXTR2\n";
constexpr std::string_view details_magic = "OUWXTR3\n";
constexpr std::string_view metrics_magic = "OUWXTR4\n";
constexpr std::uint64_t text_input_flag = 1;
constexpr std::uint64_t prefix_flag = 2;
constexpr std::size_t source_fields = 9;
constexpr std::size_t input_fields = 3;
constexpr std::size_t detail_fields = 3;
constexpr std::size_t metrics_fields = 4;
constexpr std::uint64_t profile_present = 1;
constexpr std::uint64_t runtime_present = 2;
constexpr std::uint64_t reconciliation_present = 4;
constexpr std::uint64_t changes_omitted = 8;
constexpr std::size_t max_file_bytes = metrics_magic.size() + 24
    + event_limit * (source_fields + input_fields + detail_fields + metrics_fields) * 8 + byte_limit + detail_byte_limit
    + metrics_byte_limit;
constexpr std::size_t input_key_limit = 4096;
constexpr std::size_t text_byte_limit = 64 * 1024;
constexpr std::size_t caret_limit = 16 * 1024;
constexpr std::array kinds{TraceKind::begin,  TraceKind::append,    TraceKind::batch,        TraceKind::finish,
                           TraceKind::cancel, TraceKind::text_edit, TraceKind::text_position};
using wx::UpdateResult;
constexpr std::array results{UpdateResult::applied,         UpdateResult::stale_session, UpdateResult::closed,
                             UpdateResult::byte_limit,      UpdateResult::invalid_utf8,  UpdateResult::truncated_utf8,
                             UpdateResult::runtime_failure, UpdateResult::wrong_thread,  UpdateResult::busy,
                             UpdateResult::tool_rejected};

constexpr std::array<std::string_view, 4> widget_operations{"Created", "Updated", "Moved", "Removed"};
constexpr std::size_t widget_identifier_limit = 128;

bool valid_widget_identifier(std::string_view value) {
    constexpr std::string_view letters = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_";
    return value == "-"
        || (!value.empty() && value.size() <= widget_identifier_limit
            && letters.find(value.front()) != std::string_view::npos
            && value.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789")
                == std::string_view::npos);
}

bool valid_positive_word(std::string_view value) {
    std::uint64_t number = 0;
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), number);
    return error == std::errc{} && end == value.data() + value.size() && number > 0;
}

bool valid_widget_changes(std::string_view changes) {
    while (!changes.empty()) {
        const auto line_end = changes.find('\n');
        if (line_end == std::string_view::npos) return false;
        auto line = changes.substr(0, line_end);
        changes.remove_prefix(line_end + 1);
        std::array<std::string_view, 3> fields;
        for (auto& field : fields) {
            const auto separator = line.find(' ');
            if (separator == std::string_view::npos) return false;
            field = line.substr(0, separator);
            line.remove_prefix(separator + 1);
        }
        const auto [operation, id, component] = fields;
        if (operation == "Omitted") {
            return valid_positive_word(id) && component == "-" && line == "-" && changes.empty();
        }
        if (std::ranges::find(widget_operations, operation) == widget_operations.end() || !valid_positive_word(id)
            || !valid_widget_identifier(component) || !valid_widget_identifier(line)) {
            return false;
        }
    }
    return true;
}

bool valid_text(std::string_view value) {
    if (value.find('\0') != std::string_view::npos) return false;
    wx::Utf8Stream input(value.size());
    return input.append(value) == wx::StreamStatus::open && input.finish() == wx::StreamStatus::finished;
}

bool valid_input_fields(bool includes_text, TraceKind kind, UpdateResult result, std::uint64_t key_size,
                        std::uint64_t size, std::uint64_t caret) {
    if (kind != TraceKind::text_edit && kind != TraceKind::text_position) return !key_size && !caret;
    if (!includes_text || result != UpdateResult::applied || key_size > input_key_limit) return false;
    if (kind == TraceKind::text_edit) return key_size && size <= text_byte_limit && !caret;
    return !size && caret <= caret_limit && (key_size || !caret);
}

bool terminal(TraceKind kind, UpdateResult result) {
    return result != UpdateResult::applied || kind == TraceKind::batch || kind == TraceKind::finish
        || kind == TraceKind::cancel;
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

bool read_payload(wxFile& file, std::string& value, std::size_t size) {
    value.resize(size);
    return !size || file.Read(value.data(), size) == static_cast<wxFileOffset>(size);
}

bool write_payload(wxTempFile& file, std::string_view value) {
    return value.empty() || file.Write(value.data(), value.size());
}

constexpr std::uint64_t fingerprint_seed = 14695981039346656037ull;

void add_fingerprint(std::uint64_t& hash, std::string_view value) {
    for (const unsigned char byte : value) {
        hash ^= byte;
        hash *= 1099511628211ull;
    }
    hash ^= 0xff;
    hash *= 1099511628211ull;
}

bool safe_detail_name(std::string_view name) {
    return !name.empty() && name.size() <= 128 && std::ranges::all_of(name, [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
    });
}

std::optional<StructureDetails> collect_details(const wx::RendererPanel& renderer, std::size_t budget) {
    StructureDetails details;
    if (const auto* snapshot = renderer.inspection()) {
        for (const auto& component : snapshot->components) {
            const auto parent = component.parent ? std::to_string(*component.parent) : "root";
            if (!safe_detail_name(component.type) || component.type.size() + parent.size() + 2 > budget) return {};
            details.components += component.type + "\t" + parent + "\n";
            budget -= component.type.size() + parent.size() + 2;
        }
    }
    for (const auto& diagnostic : renderer.diagnostics()) {
        if (!safe_detail_name(diagnostic.code) || diagnostic.code.size() + 1 > budget) return {};
        details.diagnostics += diagnostic.code + "\n";
        budget -= diagnostic.code.size() + 1;
    }
    return details;
}

bool matches_details(const StructureDetails& details, const Structure& structure) {
    const auto take_line = [](std::string_view& entries) {
        const auto end = entries.find('\n');
        if (end == std::string_view::npos) return std::string_view{};
        const auto line = entries.substr(0, end);
        entries.remove_prefix(end + 1);
        return line;
    };

    auto hash = fingerprint_seed;
    std::size_t index = 0;
    std::string_view components = details.components;
    while (!components.empty()) {
        const auto line = take_line(components);
        const auto tab = line.find('\t');
        if (tab == std::string_view::npos || !safe_detail_name(line.substr(0, tab))) return false;
        const auto parent = line.substr(tab + 1);
        if (parent != "root") {
            std::size_t parent_index = 0;
            const auto end = parent.data() + parent.size();
            const auto parsed = std::from_chars(parent.data(), end, parent_index);
            if (parsed.ec != std::errc{} || parsed.ptr != end || parent_index >= index
                || (parent.size() > 1 && parent.front() == '0'))
                return false;
        }
        add_fingerprint(hash, line.substr(0, tab));
        add_fingerprint(hash, parent);
        ++index;
    }
    if (index != structure.components) return false;

    add_fingerprint(hash, "diagnostics");
    std::size_t count = 0;
    std::string_view diagnostics = details.diagnostics;
    while (!diagnostics.empty()) {
        const auto code = take_line(diagnostics);
        if (!safe_detail_name(code)) return false;
        add_fingerprint(hash, code);
        ++count;
    }
    return count == structure.diagnostics && hash == structure.fingerprint;
}

} // namespace

std::string_view trace_name(TraceKind kind) {
    switch (kind) {
    case TraceKind::begin: return "stream.begin";
    case TraceKind::append: return "stream.chunk";
    case TraceKind::batch: return "stream.batch";
    case TraceKind::finish: return "stream.end";
    case TraceKind::cancel: return "stream.cancel";
    case TraceKind::text_edit: return "input.edit";
    case TraceKind::text_position: return "input.position";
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
    Structure result{fingerprint_seed, 0, renderer.diagnostics().size()};
    const auto add = [&result](std::string_view value) { add_fingerprint(result.fingerprint, value); };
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

std::optional<StructureDetails> structure_details_of(const wx::RendererPanel& renderer) {
    return collect_details(renderer, boundary_detail_limit);
}

std::uint64_t state_fingerprint(const wx::RendererPanel& renderer) {
    const auto* snapshot = renderer.inspection();
    if (!snapshot) return 0;
    std::uint64_t hash = 14695981039346656037ull;
    for (const unsigned char byte : snapshot->state_json) {
        hash ^= byte;
        hash *= 1099511628211ull;
    }
    return hash;
}

std::optional<StreamMetrics> stream_metrics_of(TraceKind kind, wx::UpdateResult result,
                                               const wx::RendererPanel& renderer) {
    if (!profiles_stream(kind) || result == UpdateResult::busy || result == UpdateResult::wrong_thread) {
        return std::nullopt;
    }
    const auto* profile = renderer.stream_profile();
    const auto* snapshot = renderer.inspection();
    if (!profile || !snapshot || profile->session != snapshot->session) return std::nullopt;

    StreamMetrics metrics{profile->runtime_ns, profile->reconciliation_ns, {}};
    auto omitted = profile->omitted_changes;
    for (const auto& change : profile->changes) {
        const auto safe_identifier = [](std::string_view value) -> std::string_view {
            return valid_widget_identifier(value) ? value : "-";
        };
        std::string line(widget_operations[static_cast<std::size_t>(change.kind)]);
        line += " " + std::to_string(change.instance) + " ";
        line += safe_identifier(change.component);
        line += ' ';
        line += safe_identifier(change.statement);
        line += '\n';
        if (metrics.changes.size() + line.size() > boundary_metrics_limit - 64) {
            ++omitted;
            continue;
        }
        metrics.changes += line;
    }
    if (omitted) metrics.changes += "Omitted " + std::to_string(omitted) + " - -\n";
    return metrics;
}

void SourceTrace::start(const wx::RendererPanel& renderer, bool includes_text_input) {
    includes_text_input_ = includes_text_input;
    is_prefix_ = false;
    events_.clear();
    session_ = renderer.inspection() ? renderer.inspection()->session : 0;
    bytes_ = 0;
    detail_bytes_ = 0;
    metrics_bytes_ = 0;
    dropped_ = 0;
    start_ = std::chrono::steady_clock::now();
    record(TraceKind::begin, {}, session_ ? wx::UpdateResult::applied : wx::UpdateResult::runtime_failure, renderer);
}

void SourceTrace::record(TraceKind kind, std::string_view bytes, wx::UpdateResult result,
                         const wx::RendererPanel& renderer, std::string_view input_key, std::uint64_t caret) {
    if (dropped_ || events_.size() == event_limit || bytes.size() > byte_limit - bytes_
        || input_key.size() > byte_limit - bytes_ - bytes.size()
        || !valid_input_fields(includes_text_input_, kind, result, input_key.size(), bytes.size(), caret)) {
        ++dropped_;
        return;
    }
    const auto elapsed = std::chrono::steady_clock::now() - start_;
    const auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
    const auto* snapshot = renderer.inspection();
    auto details = collect_details(renderer, std::min(boundary_detail_limit, detail_byte_limit - detail_bytes_));
    if (details) detail_bytes_ += details->size();
    auto metrics = stream_metrics_of(kind, result, renderer);
    if (metrics) {
        if (metrics->changes.size() > metrics_byte_limit - metrics_bytes_) {
            metrics->changes.clear();
            metrics->changes.shrink_to_fit();
            metrics->changes_omitted = true;
        } else {
            metrics_bytes_ += metrics->changes.size();
        }
    }
    events_.push_back({kind, std::string(bytes), result, static_cast<std::uint64_t>(millis),
                       snapshot ? snapshot->revision : 0, structure_of(renderer), std::string(input_key), caret,
                       includes_text_input_ ? state_fingerprint(renderer) : 0, std::move(details), std::move(metrics)});
    bytes_ += bytes.size() + input_key.size();
}

std::string SourceTrace::summary_jsonl() const {
    std::ostringstream json;
    json.imbue(std::locale::classic());
    json << R"({"format":"openui-wx-trace","version":1,"completeness":"summary","replayable":false,)"
         << R"("clock":"relative_monotonic_ms","scope":")"
         << (includes_text_input_ ? "source_and_text_input" : "source_transport")
         << R"(","source_included":false,"prefix":)" << (is_prefix_ ? "true" : "false") << R"(,"dropped":)" << dropped_
         << "}\n";
    for (std::size_t i = 0; i < events_.size(); ++i) {
        const auto& event = events_[i];
        json << "{\"seq\":" << i + 1 << ",\"session\":" << session_ << ",\"revision\":" << event.revision
             << ",\"elapsed_ms\":" << event.elapsed_ms << ",\"kind\":\"" << trace_name(event.kind) << "\",\"result\":\""
             << trace_result(event.result)
             << "\",\"source_bytes\":" << (event.kind == TraceKind::text_edit ? 0 : event.bytes.size())
             << ",\"component_count\":" << event.structure.components
             << ",\"diagnostic_count\":" << event.structure.diagnostics << "}\n";
    }
    return json.str();
}

bool SourceTrace::can_export_replay() const {
    return session_ && !dropped_ && !events_.empty()
        && (is_prefix_ || (events_.size() >= 2 && terminal(events_.back().kind, events_.back().result)));
}

bool SourceTrace::write_replay(const wxString& path) const {
    return can_export_replay() && write_events(path, events_.size(), is_prefix_);
}

bool SourceTrace::write_failing_prefix(const wxString& path, std::size_t last_event) const {
    return session_ && last_event > 0 && last_event <= events_.size() && write_events(path, last_event, true);
}

bool SourceTrace::write_events(const wxString& path, std::size_t count, bool prefix) const {
    const auto flags = (includes_text_input_ ? text_input_flag : 0) | (prefix ? prefix_flag : 0);
    wxTempFile file(path);
    if (!file.IsOpened() || !write_payload(file, metrics_magic)
        || !write_words(file, std::array<std::uint64_t, 3>{session_, count, flags}))
        return false;

    for (std::size_t i = 0; i < count; ++i) {
        const auto& event = events_[i];
        const auto kind = std::ranges::find(kinds, event.kind) - kinds.begin();
        const auto result = std::ranges::find(results, event.result) - results.begin();
        const std::array<std::uint64_t, source_fields> fields{i + 1,
                                                              event.elapsed_ms,
                                                              event.revision,
                                                              static_cast<std::uint64_t>(kind),
                                                              static_cast<std::uint64_t>(result),
                                                              event.structure.components,
                                                              event.structure.diagnostics,
                                                              event.structure.fingerprint,
                                                              event.bytes.size()};
        if (!write_words(file, fields)) return false;
        if (includes_text_input_
            && !write_words(
                file,
                std::array<std::uint64_t, input_fields>{event.input_key.size(), event.caret, event.state_fingerprint}))
            return false;
        const auto* details = event.details ? &*event.details : nullptr;
        const auto* metrics = event.metrics ? &*event.metrics : nullptr;
        const auto profile_flags = !metrics ? 0
                                            : profile_present | (metrics->runtime_ns ? runtime_present : 0)
                | (metrics->reconciliation_ns ? reconciliation_present : 0)
                | (metrics->changes_omitted ? changes_omitted : 0);
        if (!write_words(file,
                         std::array<std::uint64_t, detail_fields>{details != nullptr,
                                                                  details ? details->components.size() : 0,
                                                                  details ? details->diagnostics.size() : 0})
            || !write_words(
                file,
                std::array<std::uint64_t, metrics_fields>{profile_flags, metrics ? metrics->runtime_ns.value_or(0) : 0,
                                                          metrics ? metrics->reconciliation_ns.value_or(0) : 0,
                                                          metrics ? metrics->changes.size() : 0})
            || !write_payload(file, event.bytes) || !write_payload(file, event.input_key)
            || (details && (!write_payload(file, details->components) || !write_payload(file, details->diagnostics)))
            || (metrics && !write_payload(file, metrics->changes))) {
            return false;
        }
    }
    return file.Commit();
}

std::optional<SourceTrace> SourceTrace::read_replay(const wxString& path) {
    if (!wxFileName::FileExists(path)) return std::nullopt;
    wxFile file(path);
    if (!file.IsOpened() || file.GetKind() != wxFILE_KIND_DISK) return std::nullopt;
    const auto length = file.Length();
    if (length < static_cast<wxFileOffset>(source_magic.size() + 16)
        || length > static_cast<wxFileOffset>(max_file_bytes))
        return std::nullopt;
    std::array<char, source_magic.size()> magic;
    if (file.Read(magic.data(), magic.size()) != static_cast<wxFileOffset>(magic.size())) return std::nullopt;
    const std::string_view signature(magic.data(), magic.size());
    const bool includes_metrics = signature == metrics_magic;
    const bool includes_details = includes_metrics || signature == details_magic;
    if (!includes_details && signature != input_magic && signature != source_magic) return std::nullopt;

    std::array<std::uint64_t, 2> header;
    if (!read_words(file, header)) return std::nullopt;
    const auto [session, count] = header;
    if (!session || count == 0 || count > event_limit) return std::nullopt;
    std::array<std::uint64_t, 1> flags{signature == input_magic ? text_input_flag : 0};
    if (includes_details && (!read_words(file, flags) || (flags.front() & ~(text_input_flag | prefix_flag)))) {
        return std::nullopt;
    }
    const bool includes_text = (flags.front() & text_input_flag) != 0;
    const bool is_prefix = (flags.front() & prefix_flag) != 0;
    if (!is_prefix && count < 2) return std::nullopt;

    SourceTrace trace;
    trace.session_ = session;
    trace.includes_text_input_ = includes_text;
    trace.is_prefix_ = is_prefix;
    trace.events_.reserve(static_cast<std::size_t>(count));
    for (std::uint64_t i = 0; i < count; ++i) {
        std::array<std::uint64_t, source_fields> fields;
        if (!read_words(file, fields)) return std::nullopt;
        const auto [seq, elapsed, revision, kind_id, result_id, components, diagnostics, fingerprint, size] = fields;
        if (seq != i + 1 || kind_id >= kinds.size() || result_id >= results.size() || size > byte_limit - trace.bytes_
            || !std::in_range<std::size_t>(components) || !std::in_range<std::size_t>(diagnostics))
            return std::nullopt;

        std::array<std::uint64_t, input_fields> extra{};
        if (includes_text && !read_words(file, extra)) return std::nullopt;
        const auto [key_size, caret, state] = extra;
        const auto kind = kinds[kind_id];
        const bool edit = kind == TraceKind::text_edit;
        const auto result = results[result_id];
        if (key_size > byte_limit - trace.bytes_ - size
            || !valid_input_fields(includes_text, kind, result, key_size, size, caret))
            return std::nullopt;
        const bool last = i + 1 == count;
        const bool ends_session = terminal(kind, result);
        if ((kind == TraceKind::begin) != (i == 0) || (i == 0 && result != UpdateResult::applied)
            || (ends_session && !last) || (last && !is_prefix && !ends_session)
            || (size && kind != TraceKind::append && kind != TraceKind::batch && !edit)
            || (kind == TraceKind::batch && i != 1))
            return std::nullopt;
        if (!trace.events_.empty()
            && (elapsed < trace.events_.back().elapsed_ms || revision < trace.events_.back().revision))
            return std::nullopt;

        std::array<std::uint64_t, detail_fields> detail_header{};
        if (includes_details && !read_words(file, detail_header)) return std::nullopt;
        const auto [detail_present, component_size, diagnostic_size] = detail_header;
        const auto limit = std::min(boundary_detail_limit, detail_byte_limit - trace.detail_bytes_);
        if (detail_present > 1 || component_size > limit || diagnostic_size > limit - component_size
            || (!detail_present && (component_size || diagnostic_size)))
            return std::nullopt;

        std::array<std::uint64_t, metrics_fields> metrics_header{};
        if (includes_metrics && !read_words(file, metrics_header)) return std::nullopt;
        const auto [profile_flags, runtime_ns, reconciliation_ns, changes_size] = metrics_header;
        if ((profile_flags & ~(profile_present | runtime_present | reconciliation_present | changes_omitted))
            || (profile_flags && (!(profile_flags & profile_present) || !profiles_stream(kind)))
            || (!(profile_flags & runtime_present) && runtime_ns)
            || (!(profile_flags & reconciliation_present) && (reconciliation_ns || changes_size))
            || ((profile_flags & reconciliation_present) && !(profile_flags & runtime_present))
            || ((profile_flags & changes_omitted) && (!(profile_flags & reconciliation_present) || changes_size))
            || changes_size > std::min(boundary_metrics_limit, metrics_byte_limit - trace.metrics_bytes_)) {
            return std::nullopt;
        }

        std::string bytes;
        std::string key;
        if (!read_payload(file, bytes, static_cast<std::size_t>(size))
            || !read_payload(file, key, static_cast<std::size_t>(key_size)) || (!key.empty() && !valid_text(key))
            || (edit && !valid_text(bytes)))
            return std::nullopt;
        const Structure structure{fingerprint, static_cast<std::size_t>(components),
                                  static_cast<std::size_t>(diagnostics)};
        std::optional<StructureDetails> details;
        if (detail_present) {
            details.emplace();
            if (!read_payload(file, details->components, static_cast<std::size_t>(component_size))
                || !read_payload(file, details->diagnostics, static_cast<std::size_t>(diagnostic_size))
                || !matches_details(*details, structure))
                return std::nullopt;
            trace.detail_bytes_ += details->size();
        }
        std::optional<StreamMetrics> metrics;
        if (profile_flags & profile_present) {
            metrics.emplace();
            if (profile_flags & runtime_present) metrics->runtime_ns = runtime_ns;
            if (profile_flags & reconciliation_present) metrics->reconciliation_ns = reconciliation_ns;
            metrics->changes_omitted = (profile_flags & changes_omitted) != 0;
            if (!read_payload(file, metrics->changes, static_cast<std::size_t>(changes_size))
                || !valid_widget_changes(metrics->changes))
                return std::nullopt;
            trace.metrics_bytes_ += metrics->changes.size();
        }
        trace.bytes_ += bytes.size() + key.size();
        trace.events_.push_back({kind, std::move(bytes), result, elapsed, revision, structure, std::move(key), caret,
                                 state, std::move(details), std::move(metrics)});
    }

    char extra;
    if (file.Read(&extra, 1) != 0) return std::nullopt;
    return trace;
}

} // namespace openui::workbench
