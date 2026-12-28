// df-lighting: warns about mods that cannot run together with this one. Core
// thread only, except is_torchlight, which is plain C++.
#pragma once

#include <algorithm>
#include <string>

namespace DFHack {
class color_ostream;
}

namespace conflicts {

// Torchlight (Workshop 3864669189) is a second full lighting mod. info is the text
// of the mod's info.txt.
inline bool is_torchlight(std::string id, std::string name, const std::string &info) {
    const auto lower = [](std::string &s) {
        std::transform(s.begin(), s.end(), s.begin(),
                       [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    };
    lower(id);
    lower(name);
    return id.find("torchlight") != std::string::npos || name == "torchlight" ||
           info.find("[STEAM_FILE_ID:3864669189]") != std::string::npos;
}

// Call while the lighting is on. Looks once per loaded fort and warns in the game
// and in the console.
void update(DFHack::color_ostream &out);

// Call when the map unloads.
void reset();

} // namespace conflicts
