#pragma once

#include "sky.h"

#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <string>

namespace settings {

enum class GlowBackend { Auto, D3D9, Sdl };

inline const char *backend_name(GlowBackend backend) {
    switch (backend) {
    case GlowBackend::D3D9: return "d3d9";
    case GlowBackend::Sdl: return "sdl";
    default: return "auto";
    }
}

struct Values {
    bool enabled = true;
    bool glow = true;
    GlowBackend backend = GlowBackend::Auto;
    int ambient = 25;
    int night = 38; // percent; sky::DEFAULT_MOONLIGHT
    bool moon = true;
    int bounce = 50;
    bool daynight = true;
    bool shadows = true;
    double daylength = sky::DEFAULT_CYCLE_DAYS;
    bool visitors = false;
    bool dwarves = false;
    int burnout = 0;
    bool rain = true;
    bool rain_always = false;
    bool clouds = true;
    bool fog = true;
    bool fog_always = false;
    bool fireflies = true;
    bool water = true;
    bool fungi = true;
    bool glass = true;
    bool glows = true;
};

// These switches use identical command and config names. Keep glowing and
// enabled separate since their commands have extra side effects.
struct Switch {
    const char *name;
    bool Values::*member;
};

inline constexpr Switch switches[] = {
    {"daynight", &Values::daynight}, {"moon", &Values::moon}, {"shadows", &Values::shadows},
    {"glass", &Values::glass},
    {"visitors", &Values::visitors}, {"dwarves", &Values::dwarves}, {"rain", &Values::rain},
    {"clouds", &Values::clouds}, {"fog", &Values::fog},
    {"fireflies", &Values::fireflies}, {"water", &Values::water}, {"fungi", &Values::fungi},
    {"glows", &Values::glows},
};

inline bool *find_switch(Values &values, const std::string &key) {
    for (const auto &entry : switches)
        if (key == entry.name)
            return &(values.*entry.member);
    return nullptr;
}

inline bool valid_daylength(double days) {
    return days >= 1.0 / sky::TICKS_PER_DAY && std::isfinite(days * sky::TICKS_PER_DAY);
}

template <typename T>
bool parse_number(const std::string &text, T &number) {
    std::istringstream input(text);
    input.imbue(std::locale::classic());
    return (input >> number) && input.eof();
}

// A missing file or invalid individual value leaves the corresponding default.
inline bool load(const std::filesystem::path &path, Values &values) {
    std::ifstream input(path);
    input.imbue(std::locale::classic());
    if (!input) {
        std::error_code ec;
        return !std::filesystem::exists(path, ec) && !ec;
    }
    std::string line;
    while (std::getline(input, line)) {
        std::istringstream fields(line);
        fields.imbue(std::locale::classic());
        std::string key, value, extra;
        if (!(fields >> key >> value) || fields >> extra)
            continue;
        if (key == "backend") {
            if (value == "auto") values.backend = GlowBackend::Auto;
            if (value == "d3d9") values.backend = GlowBackend::D3D9;
            if (value == "sdl") values.backend = GlowBackend::Sdl;
            continue;
        }
        if (key == "daylength") {
            double days;
            if (parse_number(value, days) && valid_daylength(days))
                values.daylength = days;
            continue;
        }
        int integer;
        if (!parse_number(value, integer))
            continue;
        if (key == "ambient" && integer >= 0 && integer <= 100) values.ambient = integer;
        if (key == "night" && integer >= 0 && integer <= 100) values.night = integer;
        if (key == "bounce" && integer >= 0 && integer <= 100) values.bounce = integer;
        if (key == "burnout" && integer >= 0) values.burnout = integer;
        if (integer == 0 || integer == 1) {
            if (key == "enabled") values.enabled = integer != 0;
            if (key == "rain_always") values.rain_always = integer != 0;
            if (key == "fog_always") values.fog_always = integer != 0;
            if (key == "glow") values.glow = integer != 0;
            if (auto *setting = find_switch(values, key))
                *setting = integer != 0;
        }
    }
    return !input.bad();
}

inline bool save(const std::filesystem::path &path, const Values &values) {
    auto temp = path;
    temp += ".tmp";
    std::ofstream output(temp, std::ios::trunc);
    output.imbue(std::locale::classic());
    output << "enabled " << values.enabled << "\nglow " << values.glow
           << "\nbackend " << backend_name(values.backend) << "\nambient " << values.ambient
           << "\nbounce " << values.bounce
           << "\ndaylength " << std::setprecision(std::numeric_limits<double>::max_digits10)
           << values.daylength << "\nburnout " << values.burnout << "\nnight " << values.night << '\n';
    for (const auto &entry : switches)
        output << entry.name << ' ' << values.*entry.member << '\n';
    output << "rain_always " << values.rain_always << '\n';
    output << "fog_always " << values.fog_always << '\n';
    output.close();
    std::error_code ec;
    if (output) {
        std::filesystem::rename(temp, path, ec);
        if (!ec)
            return true;
    }
    std::filesystem::remove(temp, ec);
    return false;
}

} // namespace settings
