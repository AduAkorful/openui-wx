#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openui::wx::detail {

// Upstream's Icon draws any icon of the lucide-react version it pins, found by name as its
// IconWrapper finds one. These answer the same questions without a JavaScript runtime.

// The lucide-react version the icons come from.
std::string_view lucide_icons_version();

// The number of names upstream's dynamic imports take, aliases included.
std::size_t lucide_name_count();

// The kebab-case names upstream tries for a name, in order: the name as given, then its
// words split at case changes, digits and dimensions, as "Grid2x2" gives "grid-2x-2",
// "grid-2x2" and "grid-2-x-2".
std::vector<std::string> lucide_name_candidates(std::string_view name);

// The icon a name resolves to, as upstream resolves it: by its exact name or any order of
// its words, then by ever shorter leading words, so "user-minus-2" falls to "user-minus".
// Returns the icon's encoded elements, or nothing for a name no icon answers to.
std::optional<std::string_view> lucide_icon(std::string_view name);

// The icon upstream shows for a name it cannot find: its category's representative icon,
// or a dotted circle.
std::string_view lucide_fallback_name(std::string_view category);

} // namespace openui::wx::detail
