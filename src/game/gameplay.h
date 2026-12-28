// DF-facing gameplay lighting. Call on the DFHack core thread.
#pragma once

#include "gameplay_logic.h"
#include "glows.h"

#include <cstddef>
#include <optional>
#include <unordered_map>
#include <vector>

namespace df {
    struct building_workshopst;
    struct flow_info;
    union tile_designation;
}

namespace gameplay {

struct Options {
    bool visitor_torches = false;
    bool dwarf_lights = false;
    int burnout_days = 0; // zero disables burnout
};

void set_options(const Options &options);
bool glowing_material(int type, int index);
void prune_controls();
int fixture_margin();
light::Emitter fixture_emitter(int id, fixtures::Kind kind);
fixtures::Controls controls(int id, fixtures::Kind kind);
bool set_controls(int id, fixtures::Kind kind, const fixtures::Controls &next);
bool has_bar(fixtures::Colour colour);
void reset_site(); // On map unload and plugin shutdown.
std::optional<std::size_t> clear_site_data(); // Deletes CONTROL_KEY and BURN_KEY records for the loaded fort.

enum class FixtureStatus { Unfinished, Hidden, Unsupported, BurnedOut, Lit };
FixtureStatus fixture_status(df::building_workshopst &building, fixtures::Kind kind);

float water_transmission(const df::tile_designation &designation);
float flow_transmission(const df::flow_info &flow);

class Sources {
public:
    // Bounds are in world tiles. min_z and max_z are inclusive. Collect once per
    // snapshot, before reading any levels. This also services site-wide burnout.
    Sources(int x0, int y0, int w, int h, int min_z, int max_z, bool night,
            int viewed_z = 0, int pad = 0, std::vector<glows::Tile> *faint = nullptr);

    bool has_visitors() const { return has_visitors_; }
    const std::vector<UnitLight> &dwarves() const { return dwarves_; }
    void add_emitters(int z, std::vector<light::Cell> &cells) const;
    bool has_visitors(int z) const;
    bool has_underground_visitors(int z) const;
    // direct is row-major non-visitor illumination, without ambient light.
    // It may be empty when has_underground_visitors(z) is false.
    void add_visitor_torches(int z, std::vector<light::Cell> &cells,
                             const std::vector<light::Rgb> &direct) const;

private:
    struct PlacedLight { std::size_t index; light::Emitter emitter; };
    struct Visitor { std::size_t index; bool outside; };
    struct Level {
        std::vector<PlacedLight> emitters;
        std::vector<Visitor> visitors;
        bool has_underground_visitors = false;
    };
    std::unordered_map<int, Level> levels_;
    std::vector<UnitLight> dwarves_;
    bool has_visitors_ = false;
};

} // namespace gameplay
