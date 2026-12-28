#pragma once

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>

namespace workshop {

inline std::optional<std::filesystem::path> read_source(const std::filesystem::path &marker) {
    std::ifstream file(marker);
    std::string folder;
    if (!std::getline(file, folder) || folder.empty() || folder.find('\0') != std::string::npos)
        return std::nullopt;
    if (folder.back() == '\r')
        folder.pop_back();
    if (folder.empty())
        return std::nullopt;
    try {
#ifdef __cpp_char8_t
        return std::filesystem::path(std::u8string(folder.begin(), folder.end()));
#else
        return std::filesystem::u8path(folder);
#endif
    } catch (const std::exception &) {
        return std::nullopt; // invalid path encoding
    }
}

// 0.4 wrote a single UTF-8 path, including a final newline. Only a missing
// marker denotes a manual install. A broken marker should never opt someone in.
inline bool can_autostart(const std::filesystem::path &marker) {
    std::error_code ec;
    if (!std::filesystem::exists(marker, ec))
        return !ec;
    const auto source = read_source(marker);
    if (!source)
        return false;
    std::ifstream info(*source / "info.txt");
    std::string line;
    while (std::getline(info, line))
        if (line.find("[ID:df_lighting_fixtures]") != std::string::npos)
            return true;
    return false;
}

} // namespace workshop
