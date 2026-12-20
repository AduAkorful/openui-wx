#include "theme/lucide.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <iterator>
#include <regex>

namespace openui::wx::detail {

namespace {

struct LucideName {
    std::string_view name;
    std::uint16_t shape;
};

#include "theme/lucide_icons.inc"

// Model text is untrusted; a name longer than any icon's is not looked up word by word.
constexpr std::size_t longest_name = 256;

std::optional<std::uint16_t> shape_named(const LucideName* first, const LucideName* last, std::string_view key) {
    const auto found = std::lower_bound(
        first, last, key, [](const LucideName& entry, std::string_view wanted) { return entry.name < wanted; });
    if (found == last || found->name != key) return std::nullopt;
    return found->shape;
}

std::vector<std::string_view> split_words(std::string_view name) {
    std::vector<std::string_view> words;
    while (true) {
        const auto dash = name.find('-');
        words.push_back(name.substr(0, dash));
        if (dash == std::string_view::npos) return words;
        name.remove_prefix(dash + 1);
    }
}

// Upstream's map holds every name and every order of every name's words.
std::optional<std::uint16_t> lookup(std::string_view candidate) {
    if (const auto exact = shape_named(std::begin(lucide_names), std::end(lucide_names), candidate)) return exact;
    auto words = split_words(candidate);
    if (std::ranges::any_of(words, &std::string_view::empty)) return std::nullopt;
    std::ranges::sort(words);
    std::string key;
    for (const auto word : words) {
        if (!key.empty()) key += '-';
        key += word;
    }
    return shape_named(std::begin(lucide_words), std::end(lucide_words), key);
}

std::string lower(std::string text) {
    std::ranges::transform(text, text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::string_view trim(std::string_view text) {
    const auto space = [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; };
    while (!text.empty() && space(text.front())) text.remove_prefix(1);
    while (!text.empty() && space(text.back())) text.remove_suffix(1);
    return text;
}

} // namespace

std::string_view lucide_icons_version() { return lucide_version; }

std::size_t lucide_name_count() { return std::size(lucide_names); }

std::vector<std::string> lucide_name_candidates(std::string_view name) {
    // The steps of upstream's toKebabIconCandidates, in its order.
    static const std::regex spaces(R"([\s_]+)");
    static const std::regex acronym("([A-Z]+)([A-Z][a-z])");
    static const std::regex camel("([a-z0-9])([A-Z])");
    static const std::regex digit("([A-Za-z])(\\d)");
    static const std::regex digits("(\\d)(?=\\d)");
    static const std::regex dimension("(\\d)x-(\\d)");
    auto base = std::regex_replace(std::string(trim(name)), spaces, "-");
    base = std::regex_replace(base, acronym, "$1-$2");
    base = std::regex_replace(base, camel, "$1-$2");
    base = lower(std::regex_replace(base, digit, "$1-$2"));
    std::vector<std::string> candidates;
    for (auto candidate : {base, std::regex_replace(base, digits, "$1-"), std::regex_replace(base, dimension, "$1x$2"),
                           std::regex_replace(base, dimension, "$1-x-$2")}) {
        if (std::ranges::find(candidates, candidate) == candidates.end()) candidates.push_back(std::move(candidate));
    }
    return candidates;
}

std::optional<std::string_view> lucide_icon(std::string_view name) {
    if (name.size() > longest_name) return std::nullopt;
    const auto shape = [](std::uint16_t index) { return lucide_shapes[index]; };
    if (const auto found = lookup(name)) return shape(*found);
    const auto candidates = lucide_name_candidates(name);
    for (const auto& candidate : candidates) {
        if (const auto found = lookup(candidate)) return shape(*found);
    }
    // Then its leading words, longest first: "user-minus-2", "user-minus", "user".
    std::string_view words = candidates.front();
    while (true) {
        if (const auto found = lookup(words)) return shape(*found);
        const auto dash = words.rfind('-');
        if (dash == std::string_view::npos) return std::nullopt;
        words = words.substr(0, dash);
    }
}

std::string_view lucide_fallback_name(std::string_view category) {
    // Upstream's categoryFallbacks: a topical icon for each of Lucide's categories.
    static constexpr std::pair<std::string_view, std::string_view> fallbacks[] = {{"accessibility", "accessibility"},
                                                                                  {"account", "user"},
                                                                                  {"animals", "cat"},
                                                                                  {"arrows", "arrow-right"},
                                                                                  {"brands", "box"},
                                                                                  {"buildings", "building"},
                                                                                  {"charts", "chart-line"},
                                                                                  {"communication", "message-square"},
                                                                                  {"connectivity", "wifi"},
                                                                                  {"cursors", "mouse-pointer"},
                                                                                  {"design", "palette"},
                                                                                  {"development", "code"},
                                                                                  {"devices", "smartphone"},
                                                                                  {"emoji", "smile"},
                                                                                  {"files", "file"},
                                                                                  {"finance", "dollar-sign"},
                                                                                  {"food-beverage", "cooking-pot"},
                                                                                  {"gaming", "gamepad"},
                                                                                  {"home", "house"},
                                                                                  {"layout", "layout"},
                                                                                  {"mail", "mail"},
                                                                                  {"math", "calculator"},
                                                                                  {"medical", "heart-pulse"},
                                                                                  {"multimedia", "music"},
                                                                                  {"nature", "tree-pine"},
                                                                                  {"navigation", "map-pin"},
                                                                                  {"notifications", "bell"},
                                                                                  {"people", "users"},
                                                                                  {"photography", "camera"},
                                                                                  {"science", "microscope"},
                                                                                  {"seasons", "sun"},
                                                                                  {"security", "shield"},
                                                                                  {"shapes", "circle"},
                                                                                  {"shopping", "shopping-cart"},
                                                                                  {"social", "share-2"},
                                                                                  {"sports", "trophy"},
                                                                                  {"sustainability", "leaf"},
                                                                                  {"text", "type"},
                                                                                  {"time", "clock"},
                                                                                  {"tools", "wrench"},
                                                                                  {"transportation", "car"},
                                                                                  {"travel", "plane"},
                                                                                  {"weather", "cloud"}};
    const auto key = lower(std::string(trim(category)));
    for (const auto& [name, icon] : fallbacks) {
        if (name == key) return icon;
    }
    return "circle-dot";
}

} // namespace openui::wx::detail
