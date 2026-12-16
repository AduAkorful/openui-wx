#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace openui::wx::detail {

struct Session;

struct Text {
    const unsigned char* data;
    std::size_t size;
};

inline Text view(std::string_view text) noexcept {
    return {reinterpret_cast<const unsigned char*>(text.data()), text.size()};
}

inline std::string copy(Text text) {
    return text.size ? std::string(reinterpret_cast<const char*>(text.data), text.size) : std::string{};
}

enum class NodeKind : std::uint32_t { column = 1, row, label, input, button };
enum class IngestMode : std::uint32_t { append, finish, batch };

struct NodeView {
    std::size_t parent;
    NodeKind kind;
    Text key;
    Text statement;
    Text text;
    Text hint;
    std::uint32_t bold;
};

struct Counts {
    std::size_t nodes;
    std::size_t diagnostics;
    std::size_t events;
};

struct DiagnosticView {
    Text code;
    Text statement;
};

struct EventView {
    Text message;
    Text context_json;
    Text form_json;
    Text form_name;
};

// Views are borrowed until the next mutation, and the caller owns the session.
extern "C" {
Session* ouwx_runtime_new();
void ouwx_runtime_drop(Session* session);
bool ouwx_runtime_ingest(Session* session, Text source, IngestMode mode);
bool ouwx_runtime_input(Session* session, std::size_t index, Text value);
bool ouwx_runtime_click(Session* session, std::size_t index);
Counts ouwx_runtime_counts(const Session* session);
NodeView ouwx_runtime_node(const Session* session, std::size_t index);
DiagnosticView ouwx_runtime_diagnostic(const Session* session, std::size_t index);
EventView ouwx_runtime_event(const Session* session, std::size_t index);
}

} // namespace openui::wx::detail
