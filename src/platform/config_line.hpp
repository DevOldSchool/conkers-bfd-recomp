#pragma once

#include <string>
#include <string_view>
#include <utility>

namespace conker {

// The game writes key=value, while launcher INI editors also write key = value.
// Older display files can hold just the mode name.
inline std::pair<std::string, std::string> config_line(std::string_view line, const char* bare_key = "") {
    const auto trim = [](std::string_view text) {
        constexpr auto spaces = " \t\r";
        const auto first = text.find_first_not_of(spaces);
        if (first == std::string_view::npos) return std::string{};
        return std::string(text.substr(first, text.find_last_not_of(spaces) - first + 1));
    };
    const auto equals = line.find('=');
    if (equals == std::string_view::npos) return {bare_key, trim(line)};
    return {trim(line.substr(0, equals)), trim(line.substr(equals + 1))};
}

} // namespace conker
