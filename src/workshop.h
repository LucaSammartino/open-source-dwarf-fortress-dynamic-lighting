#pragma once

#include <filesystem>
#include <fstream>
#include <string>

namespace workshop {

// 0.4 wrote a single UTF-8 path, including a final newline. Only a missing
// marker denotes a manual install. A broken marker should never opt someone in.
inline bool can_autostart(const std::filesystem::path &marker) {
    std::error_code ec;
    if (!std::filesystem::exists(marker, ec))
        return !ec;
    std::ifstream file(marker);
    std::string folder;
    if (!std::getline(file, folder) || folder.empty() || folder.find('\0') != std::string::npos)
        return false;
    try {
#ifdef __cpp_char8_t
        const std::filesystem::path source(std::u8string(folder.begin(), folder.end()));
#else
        const auto source = std::filesystem::u8path(folder);
#endif
        std::ifstream info(source / "info.txt");
        std::string line;
        while (std::getline(info, line))
            if (line.find("[ID:df_lighting_fixtures]") != std::string::npos)
                return true;
    } catch (const std::exception &) {
        return false; // invalid path encoding
    }
    return false;
}

} // namespace workshop
