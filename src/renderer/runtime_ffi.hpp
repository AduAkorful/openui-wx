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

enum class NodeKind : std::uint32_t {
    column = 1,
    row,
    label,
    input,
    button,
    choice,
    radio,
    check,
    separator,
    table,
    notebook,
    page,
    chart,
    slider,
    date,
    accordion_page,
    code,
    native,
    markdown,
    media,
    gallery,
    entity_list,
    list_item,
    metric,
    card_block,
    card_item,
    modal,
    editable_table,
    date_range,
    table_grid,
    slider_range,
    switch_item,
    chip,
    option_card
};

constexpr std::uint64_t multiline = 1;
constexpr std::uint64_t vertical_line = 2;
constexpr std::uint64_t line_chart = 4;
constexpr std::uint64_t disabled = 8;
constexpr std::uint64_t area_chart = 16;
constexpr std::uint64_t required = 32;
constexpr std::uint64_t horizontal_chart = 64;
constexpr std::uint64_t polar_chart = 128;
constexpr std::uint64_t donut_chart = 256;
constexpr std::uint64_t semicircular_chart = 512;
constexpr std::uint64_t radial_chart = 1024;
constexpr std::uint64_t single_stack_chart = 2048;
constexpr std::uint64_t radar_chart = 4096;
constexpr std::uint64_t scatter_chart = 8192;
constexpr std::uint64_t markdown_label = 16384;
constexpr std::uint64_t media_icon = 32768;
constexpr std::uint64_t media_horizontal = 65536;
constexpr std::uint64_t icon_button = 131072;
constexpr std::uint64_t list_block = 262144;
constexpr std::uint64_t list_image = 524288;
constexpr std::uint64_t list_small = 1048576;
constexpr std::uint64_t list_action = 2097152;
constexpr std::uint64_t metric_inline = 4194304;
constexpr std::uint64_t card_snippet = 8388608;
constexpr std::uint64_t card_carousel = 16777216;
constexpr std::uint64_t card_fixed = 33554432;
constexpr std::uint64_t card_action = 67108864;
constexpr std::uint64_t card_tint = 134217728;
constexpr std::uint64_t carousel_paged = 268435456;
constexpr std::uint64_t carousel_slide = 536870912;
constexpr std::uint64_t modal_open = 1073741824;
constexpr std::uint64_t password = 2147483648u;
constexpr std::uint64_t slider_discrete = std::uint64_t{1} << 32;
// A line or area chart carries its curve in `extent`.
constexpr int chart_curve_natural = 0;
constexpr int chart_curve_linear = 1;
constexpr int chart_curve_step = 2;
enum class IngestMode : std::uint32_t { append, finish, batch };

struct NodeView {
    std::size_t parent;
    NodeKind kind;
    Text key;
    Text statement;
    Text component;
    Text text;
    Text hint;
    std::uint32_t bold;
    std::uint64_t flags;
    std::int32_t aux;
    std::int32_t extent;
    std::int32_t upper;
    std::size_t rows;
};

struct NativePropertySpec {
    Text name;
    std::uint32_t kind;
    bool required;
};

struct NativeComponentSpec {
    Text name;
    const NativePropertySpec* properties;
    std::size_t count;
};

struct NativeValueView {
    Text text;
    double number;
    std::uint32_t kind;
    bool boolean;
};

struct CellView {
    Text text;
    double number;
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
    Text component;
    Text statement;
    Text action;
    Text params_json;
    Text message;
    Text context_json;
    Text form_json;
    Text form_name;
    Text url;
};

struct ToolView {
    std::uint64_t id;
    Text statement;
    Text name;
    Text arguments;
    bool mutation;
    bool confirmed;
};

// Views are borrowed until the next mutation, and the caller owns the session.
extern "C" {
Session* ouwx_runtime_new(const NativeComponentSpec* components, std::size_t count);
void ouwx_runtime_drop(Session* session);
bool ouwx_runtime_ingest(Session* session, Text source, IngestMode mode);
std::uint32_t ouwx_runtime_edit(Session* session, Text patch, std::size_t byte_limit);
bool ouwx_runtime_input(Session* session, std::size_t index, Text value);
std::uint32_t ouwx_runtime_blur(Session* session, std::size_t index);
bool ouwx_runtime_select(Session* session, std::size_t index, std::size_t selection);
bool ouwx_runtime_select_range(Session* session, std::size_t index, std::size_t low, std::size_t high);
bool ouwx_runtime_click(Session* session, std::size_t index);
bool ouwx_runtime_follow_link(Session* session, std::size_t index, Text url);
Counts ouwx_runtime_counts(const Session* session);
NodeView ouwx_runtime_node(const Session* session, std::size_t index);
Text ouwx_runtime_state(Session* session);
NativeValueView ouwx_runtime_native_value(const Session* session, std::size_t node, std::size_t property);
std::size_t ouwx_runtime_columns(const Session* session, std::size_t index, std::size_t row);
CellView ouwx_runtime_cell(const Session* session, std::size_t index, std::size_t row, std::size_t column);
DiagnosticView ouwx_runtime_diagnostic(const Session* session, std::size_t index);
EventView ouwx_runtime_event(const Session* session, std::size_t index);
bool ouwx_runtime_allow_tool(Session* session, Text name, bool mutation);
bool ouwx_runtime_allow_action(Session* session, Text name);
std::uint32_t ouwx_runtime_tool_tick(Session* session, std::uint64_t millis);
void ouwx_runtime_set_clock(Session* session, std::uint64_t millis);
std::size_t ouwx_runtime_tool_count(const Session* session);
ToolView ouwx_runtime_tool(const Session* session, std::size_t index);
std::uint32_t ouwx_runtime_confirm_tool(Session* session, std::uint64_t id, bool approved);
std::uint32_t ouwx_runtime_complete_tool(Session* session, std::uint64_t id, bool success, Text result);
}

} // namespace openui::wx::detail
