#include "gameplay.h"

#include "TileTypes.h"
#include "modules/Items.h"
#include "modules/Maps.h"
#include "modules/Materials.h"
#include "df/item_barst.h"
#include "modules/Units.h"
#include "modules/World.h"

#include "df/body_part_layer_raw.h"
#include "df/body_part_raw.h"
#include "df/building_def.h"
#include "df/building_furnacest.h"
#include "df/building_workshopst.h"
#include "df/builtin_mats.h"
#include "df/creature_raw.h"
#include "df/diplomacy_statest.h"
#include "df/flow_info.h"
#include "df/global_objects.h"
#include "df/historical_entity.h"
#include "df/item_toolst.h"
#include "df/itemdef_toolst.h"
#include "df/job.h"
#include "df/occupation.h"
#include "df/plotinfost.h"
#include "df/reaction.h"
#include "df/reaction_product_itemst.h"
#include "df/unit.h"
#include "df/vermin.h"
#include "df/world.h"

#include <optional>
#include <string>
#include <unordered_set>

namespace gameplay {
namespace {

using namespace DFHack;

constexpr char BURN_KEY[] = "dflight/gameplay/burn";
constexpr char TORCH_ID[] = "ITEM_TOOL_DFL_TORCH";
Options config;

struct Clock {
    int year = 0;
    int year_tick = 0;
    std::int64_t tick() const { return game_tick(year, year_tick); }
};

std::optional<Clock> read_clock() {
    const auto *year = df::global::cur_year;
    const auto *tick = df::global::cur_year_tick;
    if (!year || !tick || *tick < 0 || *tick >= TICKS_PER_YEAR)
        return std::nullopt;
    return Clock{*year, *tick};
}

constexpr char CONTROL_KEY[] = "dflight/lights";

std::string control_key(int id) {
    return std::string(CONTROL_KEY) + "/" + std::to_string(id);
}

struct Site {
    std::unordered_map<int, fixtures::Controls> lights;
    int margin = light::MAX_RADIUS + 1;
    int id = -1;
    std::unordered_map<int, PersistentDataItem> burns;
};
Site site;
std::unordered_map<std::string, bool> burning_reactions; // by code, for this world

bool load_site() {
    const int id = Maps::IsValid() && World::isFortressMode() ? World::GetCurrentSiteId() : -1;
    if (id == site.id)
        return id >= 0;

    site = {};
    if (id < 0)
        return false;
    site.id = id;
    std::vector<PersistentDataItem> records;
    World::GetPersistentSiteData(&records, CONTROL_KEY, true);
    for (auto &record : records) {
        const int building_id = record.get_int(0);
        auto settings = fixtures::parse_controls(record.get_int(1), record.get_int(2),
            record.get_int(3), record.get_int(4), record.get_int(5));
        if (settings && building_id >= 0 && record.key() == control_key(building_id))
            site.lights.emplace(building_id, *settings);
    }
    prune_controls();
    records.clear();
    World::GetPersistentSiteData(&records, BURN_KEY, true);
    for (auto &record : records) {
        const int building_id = record.get_int(0);
        if (building_id >= 0)
            site.burns.emplace(building_id, record);
    }
    return true;
}

bool built(df::building &building) {
    return building.getBuildStage() >= building.getMaxBuildStage();
}

FixtureStatus fixture_base_status(df::building_workshopst &building, fixtures::Kind kind) {
    if (!built(building))
        return FixtureStatus::Unfinished;
    if (!Maps::isTileVisible(building.centerx, building.centery, building.z))
        return FixtureStatus::Hidden;
    const auto offset = wall_offset(kind);
    if (offset.dx != 0 || offset.dy != 0) {
        const auto *tile = Maps::getTileType(building.centerx + offset.dx,
                                             building.centery + offset.dy, building.z);
        if (!tile || !isWallTerrain(*tile))
            return FixtureStatus::Unsupported;
    }
    return FixtureStatus::Lit;
}

std::optional<std::int64_t> read_stamp(PersistentDataItem &record, int slot) {
    if (!record.isValid())
        return std::nullopt;
    const int year_tick = record.get_int(slot + 1);
    if (year_tick < 0 || year_tick >= TICKS_PER_YEAR)
        return std::nullopt;
    return game_tick(record.get_int(slot), year_tick);
}

constexpr int LIT_STAMP = 1;
constexpr int BURNED_STAMP = 3;

void write_stamp(PersistentDataItem &record, int slot, Clock now) {
    record.set_int(slot, now.year);
    record.set_int(slot + 1, now.year_tick);
}

void mark_lit(PersistentDataItem &record, int id, Clock now) {
    record.set_int(0, id);
    write_stamp(record, LIT_STAMP, now);
    record.set_int(BURNED_STAMP, -1);
    record.set_int(BURNED_STAMP + 1, -1);
}

bool free_item(const df::item &item) {
    const auto &flags = item.flags.bits;
    return !flags.in_job && !flags.hostile && !flags.removed && !flags.in_building &&
           !flags.construction && !flags.encased && !flags.trader && !flags.owned &&
           !flags.garbage_collect && !flags.artifact && !flags.forbid && !flags.dump &&
           !flags.on_fire && !flags.melt && !flags.hidden && !item.flags2.bits.location_reserved &&
           !item.flags2.bits.utterly_destroyed && item.specific_refs.empty() && item.world_data_id < 0;
}

bool available(df::item *item) {
    // Stockpiled items in bins count. Following only item containers excludes
    // unit inventories and building contents. The depth bound rejects cycles.
    df::item *outer = item;
    for (int depth = 0; outer && depth < 32 && free_item(*outer); ++depth) {
        if (outer->flags.bits.on_ground && !outer->flags.bits.in_inventory) {
            // Allow finished goods awaiting hauling, never construction materials.
            auto *holder = Items::getHolderBuilding(outer);
            return (!holder || holder->getType() == df::building_type::Workshop ||
                    holder->getType() == df::building_type::Furnace) &&
                   Maps::isTileVisible(outer->pos);
        }
        outer = outer->flags.bits.in_inventory ? Items::getContainer(outer) : nullptr;
    }
    return false;
}

bool spare_torch(df::item_toolst *item) {
    return item && item->subtype && item->subtype->id == TORCH_ID && available(item);
}

df::item_barst *find_bar(fixtures::Colour colour) {
    MaterialInfo metal;
    if (!fixtures::needs_bar(fixtures::Colour::Amber, colour) ||
        !metal.findInorganic(fixtures::METALS[static_cast<int>(colour)]))
        return nullptr;
    for (auto *bar : df::global::world->items.other.BAR) {
        if (bar && bar->getMaterial() == metal.type && bar->getMaterialIndex() == metal.index &&
            fixtures::usable_bar(available(bar), bar->getStackSize(), bar->dimension))
            return bar;
    }
    return nullptr;
}

bool has_spare_torch() {
    const auto &tools = df::global::world->items.other.TOOL;
    return std::any_of(tools.begin(), tools.end(), spare_torch);
}

void service_torches(Clock now) {
    const auto tick = now.tick();
    std::vector<int> waiting;
    for (auto *building : df::global::world->buildings.other.WORKSHOP_CUSTOM) {
        if (!building)
            continue;
        const auto *def = df::building_def::find(building->custom_type);
        const auto kind = def ? fixtures::from_code(def->code) : fixtures::KINDS;
        if (!is_torch(kind) || fixture_base_status(*building, kind) != FixtureStatus::Lit)
            continue;

        const int id = building->id;
        const auto light = site.lights.find(id);
        if (light != site.lights.end() && !light->second.on)
            continue;
        auto found = site.burns.find(id);
        if (found == site.burns.end()) {
            auto record = World::GetPersistentSiteData(std::string(BURN_KEY) + "/" +
                                                        std::to_string(id), true);
            if (!record.isValid())
                continue;
            found = site.burns.emplace(id, record).first;
        }
        auto &record = found->second;
        const auto lit = read_stamp(record, LIT_STAMP);
        const auto burned = read_stamp(record, BURNED_STAMP);
        if (!lit || *lit > tick || (burned && *burned > tick)) {
            mark_lit(record, id, now);
            continue;
        }
        const auto phase = burn_phase(tick, *lit, config.burnout_days, burned);
        if (phase == BurnPhase::NeedsFuel)
            waiting.push_back(id);
        else if (phase == BurnPhase::BurnedOut && !burned)
            write_stamp(record, BURNED_STAMP, now);
    }
    if (waiting.empty())
        return;

    // Removing can change the TOOL vector. First gather candidates, then use
    // each at most once. A failed removal never advances a fixture's clock.
    std::sort(waiting.begin(), waiting.end());
    std::vector<df::item_toolst *> fuel;
    for (auto *tool : df::global::world->items.other.TOOL)
        if (spare_torch(tool) && tool->getStackSize() == 1)
            fuel.push_back(tool);
    std::size_t next = 0;
    for (const int id : waiting) {
        while (next < fuel.size()) {
            auto *tool = fuel[next++];
            if (spare_torch(tool) && Items::remove(tool)) {
                mark_lit(site.burns.at(id), id, now);
                break;
            }
        }
        if (next == fuel.size())
            break;
    }
}

// Whether a modded reaction burns something. Looked up once per reaction.
bool burning_reaction(const std::string &code) {
    const auto found = burning_reactions.find(code);
    if (found != burning_reactions.end())
        return found->second;
    bool burns = false;
    for (const auto *reaction : df::global::world->raws.reactions.reactions) {
        if (!reaction || reaction->code != code)
            continue;
        bool ash = false, charcoal = false;
        for (auto *product : reaction->products) {
            const auto *item = virtual_cast<df::reaction_product_itemst>(product);
            if (!item)
                continue;
            ash |= item->mat_type == static_cast<int>(df::builtin_mats::ASH);
            charcoal |= item->mat_type == static_cast<int>(df::builtin_mats::COAL);
        }
        burns = reaction_burns(reaction->flags.is_set(df::reaction_flags::FUEL), ash, charcoal);
        break;
    }
    burning_reactions.emplace(code, burns);
    return burns;
}

bool active_job(const df::job *job) {
    return job && workshop_job_active(job->flags.bits.working, job->flags.bits.suspend,
        job->job_type == df::job_type::DestroyBuilding ||
            job->job_type == df::job_type::ConstructBuilding, job->completion_timer);
}

// The light of another mod's workshop or furnace: none unless it is burning
// something, or runs on magma.
light::Emitter custom_light(df::building &building, int custom_type) {
    if (building.jobs.empty() || !built(building))
        return {};
    const auto *def = df::building_def::find(custom_type);
    const bool magma = def && def->needs_magma;
    for (const auto *job : building.jobs)
        if (active_job(job) && (magma || (job->job_type == df::job_type::CustomReaction &&
                                          burning_reaction(job->reaction_name))))
            return workshop_light(magma);
    return {};
}

bool working(df::building &building) {
    return !building.jobs.empty() && built(building) &&
           std::any_of(building.jobs.begin(), building.jobs.end(), active_job);
}

Heat intrinsic_heat(const df::creature_raw &creature, const df::caste_raw &caste) {
    const Heat known = creature_heat(creature.creature_id);
    if (known != Heat::None)
        return known;
    for (const auto *part : caste.body_info.body_parts) {
        if (!part)
            continue;
        for (const auto *layer : part->layers) {
            const Heat heat = layer ? body_layer_heat(layer->layer_name) : Heat::None;
            if (heat != Heat::None)
                return heat;
        }
    }
    return Heat::None;
}

light::Emitter raw_light(const df::creature_raw &creature, const df::caste_raw &caste) {
    using Flag = df::caste_raw_flags;
    return creature_light(intrinsic_heat(creature, caste), false, caste.flags.is_set(Flag::LIGHT_GEN),
                          caste.flags.is_set(Flag::HAS_GLOW_TILE) || caste.flags.is_set(Flag::HAS_GLOW_COLOR));
}

bool burning(const df::unit &unit) {
    const auto &parts = unit.body.components.body_part_status;
    return std::any_of(parts.begin(), parts.end(), [](const auto &part) {
        return part.bits.on_fire && !part.bits.missing;
    });
}

bool visitor_role(df::unit *unit, int site_id) {
    if (Units::isVisiting(unit))
        return true;
    return std::any_of(unit->occupations.begin(), unit->occupations.end(),
                       [site_id](const df::occupation *occupation) {
        if (!occupation || occupation->site_id != site_id)
            return false;
        switch (occupation->type) {
        case df::occupation_type::PERFORMER:
        case df::occupation_type::SCHOLAR:
        case df::occupation_type::MERCENARY:
        case df::occupation_type::MONSTER_SLAYER:
            return true;
        default:
            return false;
        }
    });
}

bool at_war(const df::historical_entity *fort, int other_id) {
    if (!fort || other_id < 0 || fort->id == other_id)
        return false;
    const auto &states = fort->relations.diplomacy.state;
    const auto state = std::lower_bound(states.begin(), states.end(), other_id,
                                        [](const auto *entry, int id) { return entry->group_id < id; });
    return state != states.end() && (*state)->group_id == other_id &&
           ((*state)->relation == df::diplomacy_state_type::TotalWar ||
            (*state)->relation == df::diplomacy_state_type::Skirmishing);
}

bool hostile_reaction(df::unit_reaction_type reaction) {
    switch (reaction) {
    case df::unit_reaction_type::MURDERER:
    case df::unit_reaction_type::SOMEBODY_IS_CRAZE:
    case df::unit_reaction_type::LIVING_MUST_BE_KILLED:
    case df::unit_reaction_type::EVIL_DEAD:
    case df::unit_reaction_type::HATED_GROUP:
    case df::unit_reaction_type::ENEMY_FIGHTER:
    case df::unit_reaction_type::MONSTER:
    case df::unit_reaction_type::INTRUDER:
        return true;
    default:
        return false;
    }
}

std::vector<std::size_t> fort_reaction_slots(const df::world &world) {
    const auto &cache = world.enemy_status_cache;
    std::vector<std::size_t> slots;
    for (auto *unit : world.units.active) {
        if (!unit || unit->enemy.enemy_status_slot < 0)
            continue;
        const auto slot = static_cast<std::size_t>(unit->enemy.enemy_status_slot);
        if (slot < cache.slot_used.size() && cache.slot_used[slot] && Units::isCitizen(unit, true))
            slots.push_back(slot);
    }
    return slots;
}

bool hostile(df::unit *unit, const df::world &world, const df::historical_entity *fort_civ,
             const df::historical_entity *fort_group, const std::vector<std::size_t> &fort_slots) {
    const auto &flags = unit->flags1.bits;
    if (flags.marauder || flags.invader_origin || flags.active_invader || flags.hidden_ambusher ||
        unit->flags2.bits.visitor_uninvited || unit->flags2.bits.underworld ||
        Units::isDanger(unit) || !Units::isSane(unit) || at_war(fort_civ, unit->civ_id) ||
        at_war(fort_group, unit->civ_id))
        return true;
    const auto &cache = world.enemy_status_cache;
    const auto slot = static_cast<std::size_t>(unit->enemy.enemy_status_slot);
    if (slot >= cache.slot_used.size() || !cache.slot_used[slot])
        return false;
    return std::any_of(fort_slots.begin(), fort_slots.end(), [&](std::size_t citizen) {
        return hostile_reaction(cache.rel_map[slot][citizen].ur) ||
               hostile_reaction(cache.rel_map[citizen][slot].ur);
    });
}

} // namespace

void set_options(const Options &options) { config = options; }

void reset_site() {
    site = {};
    burning_reactions.clear();
}

// Called on load, edits, before saving and when the building count changes.
// Only expanded fixtures require a larger snapshot border.
void prune_controls() {
    site.margin = light::MAX_RADIUS + 1;
    for (auto it = site.lights.begin(); it != site.lights.end();) {
        auto *b = strict_virtual_cast<df::building_workshopst>(df::building::find(it->first));
        auto *def = b ? df::building_def::find(b->custom_type) : nullptr;
        const auto kind = def ? fixtures::from_code(def->code) : fixtures::KINDS;
        if (kind == fixtures::KINDS ||
            (it->second.colour == fixtures::Colour::WarmWhite &&
             fixtures::defaults(kind).colour != fixtures::Colour::WarmWhite)) {
            World::DeletePersistentData(World::GetPersistentSiteData(control_key(it->first)));
            it = site.lights.erase(it);
        } else {
            site.margin = std::max(site.margin, fixtures::adjusted(kind, it->second).radius + 1);
            ++it;
        }
    }
}

int fixture_margin() {
    return load_site() ? site.margin : light::MAX_RADIUS + 1;
}

light::Emitter fixture_emitter(int id, fixtures::Kind kind) {
    const auto it = site.lights.find(id);
    return fixtures::adjusted(kind, it == site.lights.end() ? fixtures::defaults(kind) : it->second);
}

fixtures::Controls controls(int id, fixtures::Kind kind) {
    load_site();
    const auto it = site.lights.find(id);
    return it == site.lights.end() ? fixtures::defaults(kind) : it->second;
}

bool has_bar(fixtures::Colour colour) {
    return find_bar(colour) != nullptr;
}

bool set_controls(int id, fixtures::Kind kind, const fixtures::Controls &next) {
    if (!load_site())
        return false;
    const auto current = controls(id, kind);
    const bool charge = fixtures::needs_bar(current.colour, next.colour);
    // Never trust the panel's cached stock display. Reserve storage before
    // removing anything, and never hold a BAR iterator through removal.
    auto *bar = charge ? find_bar(next.colour) : nullptr;
    if (charge && !bar)
        return false;
    auto record = World::GetPersistentSiteData(control_key(id), true);
    if (!record.isValid())
        return false;
    auto [it, inserted] = site.lights.emplace(id, current);
    if (bar && !Items::remove(bar)) {
        if (inserted) {
            site.lights.erase(it);
            World::DeletePersistentData(record);
        }
        return false;
    }
    // A reset (including a paid return to the original colour) no
    // longer needs an override. The building owns its name separately.
    if (next.on && next.intensity == 100 && next.size == 100 &&
        next.colour == fixtures::defaults(kind).colour) {
        World::DeletePersistentData(record);
        site.lights.erase(it);
        prune_controls();
        return true;
    }
    it->second = next;
    record.set_int(0, id);
    record.set_int(1, 1); // format version
    record.set_bool(2, next.on);
    record.set_int(3, next.intensity);
    record.set_int(4, next.size);
    record.set_int(5, static_cast<int>(next.colour));
    if (current.on != next.on || current.size != next.size)
        prune_controls();
    return true;
}

FixtureStatus fixture_status(df::building_workshopst &building, fixtures::Kind kind) {
    const auto status = fixture_base_status(building, kind);
    if (status != FixtureStatus::Lit || !is_torch(kind) || config.burnout_days == 0 || !load_site())
        return status;
    const auto now = read_clock();
    const auto found = site.burns.find(building.id);
    if (!now || found == site.burns.end())
        return status;
    auto &record = found->second;
    const auto lit = read_stamp(record, LIT_STAMP);
    const auto burned = read_stamp(record, BURNED_STAMP);
    if (lit && burn_phase(now->tick(), *lit, config.burnout_days, burned) != BurnPhase::Lit)
        return FixtureStatus::BurnedOut;
    return status;
}

float water_transmission(const df::tile_designation &designation) {
    return designation.bits.liquid_type == df::tile_liquid::Water
               ? water_transmission(static_cast<int>(designation.bits.flow_size)) : 1.0f;
}

float flow_transmission(const df::flow_info &flow) {
    if (flow.flags.bits.DEAD)
        return 1.0f;
    switch (flow.type) {
    case df::flow_type::Smoke: return cloud_transmission(Cloud::Smoke, flow.density);
    case df::flow_type::Steam: return cloud_transmission(Cloud::Steam, flow.density);
    case df::flow_type::Mist:
    case df::flow_type::MagmaMist: return cloud_transmission(Cloud::Mist, flow.density);
    case df::flow_type::MaterialDust: return cloud_transmission(Cloud::Dust, flow.density);
    default: return 1.0f;
    }
}

Sources::Sources(int x0, int y0, int w, int h, int min_z, int max_z, bool night,
                 int view_z, int pad) {
    auto *world = df::global::world;
    if (!world || !Maps::IsValid())
        return;
    const bool fortress = (config.visitor_torches || config.dwarf_lights || config.burnout_days > 0) &&
                          World::isFortressMode() && World::IsSiteLoaded();
    const bool visitors = config.visitor_torches && fortress;
    const bool dwarves = config.dwarf_lights && fortress;
    const int site_id = visitors ? World::GetCurrentSiteId() : -1;
    if (config.burnout_days > 0 && fortress && load_site())
        if (const auto now = read_clock())
            service_torches(*now);

    const auto in_bounds = [=](int x, int y, int z) {
        return z >= min_z && z <= max_z && x >= x0 && x - x0 < w && y >= y0 && y - y0 < h;
    };
    const auto index = [=](int x, int y) {
        return static_cast<std::size_t>(y - y0) * w + (x - x0);
    };
    const auto add = [&](int x, int y, int z, const light::Emitter &emitter) {
        if (emitter.radius > 0 && in_bounds(x, y, z))
            levels_[z].emitters.push_back({index(x, y), emitter});
    };
    std::unordered_map<const df::caste_raw *, light::Emitter> intrinsic_lights;
    const auto intrinsic_light = [&](const df::creature_raw &raw, const df::caste_raw &caste) {
        const auto found = intrinsic_lights.find(&caste);
        if (found != intrinsic_lights.end())
            return found->second;
        const auto emitter = raw_light(raw, caste);
        intrinsic_lights.emplace(&caste, emitter);
        return emitter;
    };
    const auto workshop = [&](df::building *b, bool magma) {
        if (b && in_bounds(b->centerx, b->centery, b->z) && working(*b))
            add(b->centerx, b->centery, b->z, workshop_light(magma));
    };
    const auto custom = [&](df::building *b, int type) {
        if (b && in_bounds(b->centerx, b->centery, b->z))
            add(b->centerx, b->centery, b->z, custom_light(*b, type));
    };
    for (auto *forge : world->buildings.other.WORKSHOP_FORGE_ANY)
        if (forge)
            workshop(forge, forge->type == df::workshop_type::MagmaForge);
    for (auto *furnace : world->buildings.other.FURNACE_ANY) {
        if (!furnace)
            continue;
        switch (furnace->type) {
        case df::furnace_type::WoodFurnace:
        case df::furnace_type::Smelter:
        case df::furnace_type::GlassFurnace:
        case df::furnace_type::Kiln:
            workshop(furnace, false);
            break;
        case df::furnace_type::MagmaSmelter:
        case df::furnace_type::MagmaGlassFurnace:
        case df::furnace_type::MagmaKiln:
            workshop(furnace, true);
            break;
        case df::furnace_type::Custom:
            custom(furnace, furnace->custom_type);
            break;
        default:
            break;
        }
    }
    for (auto *shop : world->buildings.other.WORKSHOP_CUSTOM)
        custom(shop, shop ? shop->custom_type : -1);

    const int inner_x0 = x0 + pad, inner_y0 = y0 + pad;
    const int inner_w = w - 2 * pad, inner_h = h - 2 * pad;
    std::unordered_set<std::size_t> seen_dwarves;
    std::optional<bool> spare;
    const auto *plot = df::global::plotinfo;
    const auto *fort_civ = visitors && plot ? df::historical_entity::find(plot->civ_id) : nullptr;
    const auto *fort_group = visitors && plot ? df::historical_entity::find(plot->group_id) : nullptr;
    std::optional<std::vector<std::size_t>> fort_slots;
    for (auto *unit : world->units.active) {
        if (!unit || !Units::isActive(unit) || Units::isDead(unit) || unit->flags1.bits.hidden_in_ambush)
            continue;
        const auto pos = Units::getPosition(unit);
        if (!in_bounds(pos.x, pos.y, pos.z))
            continue;
        const auto *raw = df::creature_raw::find(unit->race);
        const auto *caste = Units::getCasteRaw(unit);
        if (burning(*unit))
            add(pos.x, pos.y, pos.z, light::fire());
        else if (raw && caste)
            add(pos.x, pos.y, pos.z, intrinsic_light(*raw, *caste));

        if ((!visitors && !dwarves) || !raw || !caste || unit->flags1.bits.caged ||
            unit->flags1.bits.chained || unit->flags1.bits.projectile)
            continue;
        const df::tile_designation *des = nullptr;
        const auto tile_designation = [&] {
            if (!des)
                des = Maps::getTileDesignation(pos);
            return des;
        };
        if (dwarves && pos.z == view_z && inner_w > 0 && inner_h > 0 &&
            pos.x >= inner_x0 && pos.x - inner_x0 < inner_w &&
            pos.y >= inner_y0 && pos.y - inner_y0 < inner_h) {
            const std::size_t cell_idx =
                static_cast<std::size_t>(pos.y - inner_y0) * inner_w + (pos.x - inner_x0);
            if (!seen_dwarves.count(cell_idx)) {
                const auto *tile = tile_designation();
                if (tile && !tile->bits.hidden &&
                    visitor_location(tile->bits.outside, tile->bits.subterranean, night) &&
                    dwarf_eligible(Units::isCitizen(unit), Units::isAnimal(unit),
                                   Units::isDanger(unit), false, false, false)) {
                    seen_dwarves.insert(cell_idx);
                    dwarves_.push_back({cell_idx, static_cast<bool>(tile->bits.outside)});
                }
            }
        }
        if (!visitors || (spare && !*spare) || !visitor_role(unit, site_id))
            continue;
        const auto *tile = tile_designation();
        if (!tile || tile->bits.hidden || !visitor_location(tile->bits.outside, tile->bits.subterranean, night))
            continue;
        if (!fort_slots)
            fort_slots = fort_reaction_slots(*world);
        const auto *original = df::creature_raw::find(unit->enemy.normal_race);
        const bool dwarf = raw->creature_id == "DWARF" || (original && original->creature_id == "DWARF");
        const bool sentient = caste->flags.is_set(df::caste_raw_flags::CAN_LEARN) &&
                              caste->flags.is_set(df::caste_raw_flags::CAN_SPEAK);
        if (!visitor_eligible(true, sentient, Units::isOwnGroup(unit),
                              hostile(unit, *world, fort_civ, fort_group, *fort_slots),
                              dwarf, caste->low_light_vision))
            continue;
        if (!spare)
            spare = has_spare_torch();
        if (*spare) {
            auto &level = levels_[pos.z];
            const bool outside = tile->bits.outside;
            level.visitors.push_back({index(pos.x, pos.y), outside});
            level.has_underground_visitors |= !outside;
            has_visitors_ = true;
        }
    }
    for (const auto *vermin : world->event.vermin) {
        if (!vermin || !vermin->visible || vermin->flags.bits.already_deleting ||
            !in_bounds(vermin->pos.x, vermin->pos.y, vermin->pos.z))
            continue;
        const auto *raw = df::creature_raw::find(vermin->race);
        const auto *caste = Units::getCasteRaw(vermin->race, vermin->caste);
        if (raw && caste)
            add(vermin->pos.x, vermin->pos.y, vermin->pos.z, intrinsic_light(*raw, *caste));
    }

    for (auto *item : world->items.other.IN_PLAY) {
        if (!item || !item->flags.bits.on_fire || item->flags.bits.removed ||
            item->flags.bits.garbage_collect || item->flags.bits.hidden)
            continue;
        const auto pos = Items::getPosition(item);
        add(pos.x, pos.y, pos.z, light::fire());
    }
}

void Sources::add_emitters(int z, std::vector<light::Cell> &cells) const {
    const auto found = levels_.find(z);
    if (found == levels_.end())
        return;
    for (const auto &placed : found->second.emitters) {
        auto &cell = cells[placed.index];
        if (!cell.hidden && placed.emitter.radius > cell.emitter.radius)
            cell.emitter = placed.emitter;
    }
}

bool Sources::has_visitors(int z) const {
    const auto found = levels_.find(z);
    return found != levels_.end() && !found->second.visitors.empty();
}

bool Sources::has_underground_visitors(int z) const {
    const auto found = levels_.find(z);
    return found != levels_.end() && found->second.has_underground_visitors;
}

void Sources::add_visitor_torches(int z, std::vector<light::Cell> &cells,
                                 const std::vector<light::Rgb> &direct) const {
    const auto found = levels_.find(z);
    if (found == levels_.end())
        return;
    const auto torch = visitor_light();
    for (const auto &visitor : found->second.visitors) {
        auto &cell = cells[visitor.index];
        if (!cell.hidden && !cell.opaque && cell.emitter.radius < torch.radius &&
            (visitor.outside || visitor_needs_light(false, direct[visitor.index])))
            cell.emitter = torch;
    }
}

} // namespace gameplay
