#pragma once

#include <string>

namespace DFHack {
class color_ostream;
}

namespace weather_mods {

struct Names {
    std::string rain, fog;
};

inline bool parse_mode(const std::string &arg, bool &enabled, bool &always) {
    if (arg != "on" && arg != "off" && arg != "auto")
        return false;
    enabled = arg != "off";
    always = arg == "on";
    return true;
}

inline bool draw(bool enabled, bool always, bool other_active, bool override_set) {
    return enabled && (always || !other_active || override_set);
}

// Core thread only. update returns true when the active mod changes.
bool update();
const Names &names();
void notify_once(DFHack::color_ostream &out, bool rain, bool fog);
void reset();

} // namespace weather_mods
