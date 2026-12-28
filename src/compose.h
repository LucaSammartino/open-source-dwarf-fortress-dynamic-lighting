// df-lighting: from copied map data to a finished snapshot. Plain C++, no DFHack
// or SDL includes: this part runs on the worker thread, so it must never look at
// the game.
#pragma once

#include "bounce.h"
#include "clouds.h"
#include "fungi.h"
#include "gameplay_logic.h"
#include "glow.h"
#include "glows.h"
#include "light.h"
#include "precip.h"
#include "sky.h"
#include "sun_shadow.h"
#include "vertical.h"
#include "water.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace compose {

struct Chandelier {
    int x, y;
    bool iron;
    int colour = 0;
    bool operator==(const Chandelier &o) const {
        return x == o.x && y == o.y && iron == o.iron && colour == o.colour;
    }
};

// Light for a rectangle of world tiles on one z-level. Immutable once published.
struct Snapshot {
    int x0, y0, z, w, h;
    std::vector<light::Rgb> light;
    std::vector<std::pair<int, light::Projection>> patches;
    std::vector<char> rock; // walls and undiscovered tiles not open to the sky
    std::vector<char> contact; // for contact shading: 1 wall, 2 floor under a roof
    std::vector<Chandelier> chandeliers; // world x, y
    glow::Scene glow; // empty while the glow pass is off
    std::shared_ptr<const sun_shadow::Image> shadows;
    std::shared_ptr<const clouds::Scene> atmosphere;
    precip::Field particles;
    water::Scene water;
    // For tiles the snapshot does not reach yet, after a long pan or a zoom out:
    // the light of the open sky, or the ambient level where none is in view.
    light::Rgb outside;

    bool operator==(const Snapshot &o) const {
        return x0 == o.x0 && y0 == o.y0 && z == o.z && w == o.w && h == o.h && light == o.light &&
               patches == o.patches && rock == o.rock && contact == o.contact && chandeliers == o.chandeliers && glow == o.glow &&
               shadows == o.shadows && atmosphere == o.atmosphere && particles == o.particles &&
               water == o.water && outside == o.outside;
    }
};

// Everything a snapshot is made from, all of it copied out of the game.
struct Job {
    std::uint64_t epoch = 0; // changes when earlier work must be forgotten
    std::uint64_t input_revision = 0;

    int x0 = 0, y0 = 0, z = 0, w = 0, h = 0; // the snapshot
    int pad = 0; // the level arrays below reach this far beyond it on every side

    std::vector<light::Cell> cells; // the viewed level

    // Snapshot-local coordinates into the padded level, before or after
    // vertical transfer. Hidden and opaque never change during transfer.
    const light::Cell &inner_cell(int x, int y) const {
        return cells[static_cast<size_t>(y + pad) * (w + 2 * pad) + x + pad];
    }
    size_t inner_size() const { return static_cast<size_t>(w) * h; }

    vertical::Openings openings;    // empty if cells already has other levels' light
    std::map<int, std::vector<light::Cell>> levels; // those the openings lead to
    std::vector<Chandelier> chandeliers;

    light::Rgb ambient;
    float bounce_strength = 0; // 0 to 1
    bool glowing = false;
    bool motes = false; // spores can be drawn
    bool daynight = true;
    sky::State sun;
    sky::Weather weather;

    sun_shadow::Step sun_step; // no shadows if its opacity is 0
    sun_shadow::Geometry geometry{};

    // The rest is snapshot sized.
    bool atmosphere = false; // regional weather
    std::vector<std::uint8_t> mist; // viewed-level steam and spray, empty when absent
    std::vector<std::uint8_t> outdoor; // precip::TILE_* bits, or empty
    std::vector<std::size_t> trunks;   // tree tiles, open to the weather
    bool any_habitat = false;
    precip::Conditions conditions;
    std::vector<water::Cell> water_cells; // or empty
    std::vector<glows::Tile> faint;
    std::vector<fungi::Tile> fungus;      // or empty
    std::vector<gameplay::UnitLight> dwarves; // viewed-level fort citizens, or empty
};

// Kept between jobs by whoever runs them, to avoid solving the same thing again.
struct Cache {
    std::uint64_t epoch = 0;
    // The last bounce solution and the tiles it was made from.
    struct Bounce {
        int w = 0, h = 0;
        float reach = 0;
        std::vector<light::Cell> cells;
        std::vector<light::Rgb> direct, field;
        std::vector<light::Projection> patches;
    } bounce;
    // The shadow raster survives lighting updates and glow flicker.
    struct Shadow {
        int z = -1;
        sun_shadow::Step sun;
        sun_shadow::TreeLayer trees;
        sun_shadow::Geometry geometry{};
        std::shared_ptr<const sun_shadow::Image> image;
    } shadow;
    std::shared_ptr<const clouds::Scene> atmosphere;
};

inline std::shared_ptr<const sun_shadow::Image> shadows(Job &job, Cache::Shadow &cache) {
    if (!job.sun_step.opacity) {
        cache = {};
        return nullptr;
    }
    if (cache.z != job.z || !(cache.sun == job.sun_step) || !(cache.geometry == job.geometry)) {
        cache.z = job.z;
        cache.sun = job.sun_step;
        cache.geometry = std::move(job.geometry);
        auto image = sun_shadow::rasterize(cache.geometry, job.sun_step, &cache.trees);
        cache.image = image.pixels.empty() ? nullptr :
            std::make_shared<const sun_shadow::Image>(std::move(image));
    }
    return cache.image;
}

inline void fill_rock(Snapshot &s, const std::vector<light::Cell> &cells) {
    s.rock.resize(cells.size());
    s.contact.resize(cells.size());
    for (std::size_t i = 0; i < cells.size(); ++i) {
        const light::Cell &c = cells[i];
        s.rock[i] = (c.opaque || c.hidden) && !c.sky;
        s.contact[i] = c.hidden ? 0 : c.opaque ? 1 : c.sky ? 0 : 2;
    }
}

// What an open tile under the sky gets; the ambient level where none is in view.
inline light::Rgb outside_light(const std::vector<light::Cell> &inner, const light::Rgb &ambient) {
    for (const light::Cell &c : inner)
        if (c.sky && !c.opaque && !c.hidden)
            return c.sky_color;
    return ambient;
}

// Weather and water. inner: the snapshot's tiles.
inline void effects(Job &job, Cache &cache, Snapshot &s, const std::vector<light::Cell> &inner) {
    s.particles.any_habitat = job.any_habitat;
    if ((job.atmosphere && !job.outdoor.empty()) || !job.mist.empty()) {
        // Tree trunks block lamp light but stand under the same weather as the ground.
        std::vector<light::Cell> open_air = inner;
        for (const std::size_t i : job.trunks)
            open_air[i].opaque = false;
        const auto weather = job.atmosphere ? job.weather : sky::Weather{};
        auto scene = clouds::build(s.w, s.h, open_air, s.x0, s.y0, weather, job.sun,
                                   &job.mist, &job.outdoor);
        if (!cache.atmosphere || !(*cache.atmosphere == scene))
            cache.atmosphere = std::make_shared<const clouds::Scene>(std::move(scene));
        s.atmosphere = cache.atmosphere;
    } else {
        cache.atmosphere.reset();
    }
    if (!job.outdoor.empty() && (job.conditions.precip_intensity > 0 || job.any_habitat)) {
        s.particles.x0 = s.x0;
        s.particles.y0 = s.y0;
        s.particles.z = s.z;
        s.particles.w = s.w;
        s.particles.h = s.h;
        s.particles.tiles = std::move(job.outdoor);
        s.particles.conditions = job.conditions;
        s.particles.any_outdoor = true;
    }
    if (!job.water_cells.empty())
        s.water = water::build(s.x0, s.y0, s.w, s.h, std::move(job.water_cells), inner,
                               water::from_sky(job.sun, job.daynight), job.ambient);
}

// Local glows, added after the tile light and glow scene are made.
inline void add_local_glows(const Job &job, Snapshot &s, const std::vector<light::Cell> &inner) {
    glows::apply(s.w, s.h, inner, job.faint, s.light);
    if (job.fungus.empty())
        return;
    fungi::apply(s.w, s.h, inner, job.fungus, s.x0, s.y0, s.light,
                 job.glowing ? &s.glow : nullptr, job.motes ? &s.particles.motes : nullptr);
    if (s.particles.motes.empty())
        return;
    auto &field = s.particles;
    field.x0 = s.x0;
    field.y0 = s.y0;
    field.z = s.z;
    field.w = s.w;
    field.h = s.h;
    field.tiles.resize(inner.size());
    for (std::size_t i = 0; i < inner.size(); ++i)
        if (!inner[i].hidden && !inner[i].opaque)
            field.tiles[i] |= precip::TILE_SEEN;
}

// Consumes the job.
inline std::shared_ptr<Snapshot> run(Job &job, Cache &cache) {
    if (cache.epoch != job.epoch) {
        cache = {};
        cache.epoch = job.epoch;
    }
    auto s = std::make_shared<Snapshot>();
    s->x0 = job.x0;
    s->y0 = job.y0;
    s->z = job.z;
    s->w = job.w;
    s->h = job.h;
    s->chandeliers = std::move(job.chandeliers);
    s->shadows = shadows(job, cache.shadow);

    const int pad = job.pad, aw = job.w + 2 * pad, ah = job.h + 2 * pad;
    auto &cells = job.cells;
    vertical::apply_through(aw, ah, cells, job.openings,
        [&](int dz) { return std::move(job.levels.at(dz)); });

    std::vector<light::Cell> inner;
    inner.reserve(job.inner_size());
    for (int y = 0; y < s->h; ++y) {
        const auto row = cells.begin() + (y + pad) * aw + pad;
        inner.insert(inner.end(), row, row + s->w);
    }
    effects(job, cache, *s, inner);

    const auto collect = [&](const std::vector<light::Projection> &patches, int inset) {
        if (patches.empty())
            return;
        for (int y = 0; y < s->h; ++y)
            for (int x = 0; x < s->w; ++x) {
                const int i = y * s->w + x;
                const auto &p = patches[(y + inset) * (s->w + 2 * inset) + x + inset];
                const auto &c = s->light[i];
                if (p.strength > 0.12f && p.strength >= std::max({c.r, c.g, c.b}))
                    s->patches.emplace_back(i, p);
            }
    };
    const auto glow_scene = [&] {
        s->glow = glow::build(s->w, s->h, inner, s->x0, s->y0);
        if (job.daynight)
            s->glow.sky_dimming = 1.0f - 0.7f * job.sun.strength;
    };
    if (!job.glowing || job.bounce_strength <= 0) {
        cache.bounce = {};
        std::vector<light::Projection> patches;
        if (job.dwarves.empty()) {
            s->light = light::solve(s->w, s->h, inner, job.ambient, &patches);
        } else {
            const auto direct = light::solve(s->w, s->h, inner, light::Rgb{}, &patches);
            s->light.resize(inner.size());
            const light::Rgb &ambient = job.ambient;
            for (std::size_t i = 0; i < inner.size(); ++i) {
                const light::Rgb &d = direct[i];
                s->light[i] = inner[i].sky ? d :
                    light::Rgb{std::max(d.r, ambient.r), std::max(d.g, ambient.g),
                               std::max(d.b, ambient.b)};
            }
            gameplay::apply_dwarf_lights(s->w, s->h, inner, s->light, job.dwarves,
                                         [&](std::size_t i) { return direct[i]; });
        }
        collect(patches, 0);
        s->outside = outside_light(inner, job.ambient);
        fill_rock(*s, inner);
        if (job.glowing)
            glow_scene();
        add_local_glows(job, *s, inner);
        return s;
    }

    // Solve again only when the tiles differ from last time.
    auto &bounced = cache.bounce;
    const float reach = bounce::reach(job.bounce_strength);
    if (bounced.w != aw || bounced.h != ah || bounced.reach != reach || bounced.cells != cells) {
        bounced.w = aw;
        bounced.h = ah;
        bounced.reach = reach;
        bounced.direct = light::solve(aw, ah, cells, light::Rgb{}, &bounced.patches);
        bounced.field = bounce::solve(aw, ah, cells, bounced.direct, reach);
        bounced.cells = std::move(cells);
    }

    // Light combines by max, so the ambient level can be applied afterwards.
    s->light.resize(inner.size());
    const light::Rgb &ambient = job.ambient;
    for (int y = 0; y < s->h; ++y)
        for (int x = 0; x < s->w; ++x) {
            const int from = (y + pad) * aw + x + pad;
            const light::Rgb &d = bounced.direct[from];
            s->light[y * s->w + x] = bounced.cells[from].sky ? d :
                light::Rgb{std::max(d.r, ambient.r), std::max(d.g, ambient.g),
                           std::max(d.b, ambient.b)};
        }
    gameplay::apply_dwarf_lights(s->w, s->h, inner, s->light, job.dwarves,
        [&](std::size_t i) {
            return bounced.direct[(static_cast<int>(i) / s->w + pad) * aw +
                                  static_cast<int>(i) % s->w + pad];
        });
    collect(bounced.patches, pad);
    s->outside = outside_light(inner, job.ambient);
    fill_rock(*s, inner);
    glow_scene();
    if (!s->glow.texels.empty())
        s->glow.bounce = bounce::pack(aw, bounced.cells, bounced.field, pad, pad, s->w, s->h);
    add_local_glows(job, *s, inner);
    return s;
}

} // namespace compose
