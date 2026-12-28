// The mod's raws permit the lights to MOUNTAIN, the vanilla dwarves, only. Raws
// cannot name civilisations that other mods add, so the fort's own definition is
// completed in memory. DF reads these lists for the Build menu and the workshop
// tasks. The entity's saved resources are not touched.
#include "permissions.h"

#include "fixtures.h"

#include <cstdint>
#include <vector>

#include "ColorText.h"

#include "df/building_def.h"
#include "df/entity_raw.h"
#include "df/global_objects.h"
#include "df/historical_entity.h"
#include "df/plotinfost.h"
#include "df/reaction.h"
#include "df/world.h"

namespace permissions {
namespace {

constexpr char TORCH_REACTION[] = "DFL_MAKE_TORCHES";
bool done = false;

} // namespace

void update(DFHack::color_ostream &out) {
    if (done || !df::global::world || !df::global::plotinfo)
        return;
    const auto *civ = df::historical_entity::find(df::global::plotinfo->civ_id);
    if (!civ || !civ->entity_raw)
        return;
    done = true;

    // Empty in a world made without the mod, and shorter in an older one.
    const auto &raws = df::global::world->raws;
    std::vector<std::int32_t> buildings, reactions;
    for (const auto *def : raws.buildings.all)
        if (def && fixtures::from_code(def->code) != fixtures::KINDS)
            buildings.push_back(def->id);
    const auto &all = raws.reactions.reactions;
    for (std::size_t i = 0; i < all.size(); ++i)
        if (all[i] && all[i]->code == TORCH_REACTION)
            reactions.push_back(static_cast<std::int32_t>(i));

    auto &permitted = civ->entity_raw->workshops;
    const int added = fixtures::add_missing(permitted.permitted_building_id, buildings) +
                      fixtures::add_missing(permitted.permitted_reaction_id, reactions);
    if (added)
        out.print("dflight: torches and lights are now available to this civilisation ({}).\n",
                  civ->entity_raw->code);
}

void reset() { done = false; }

} // namespace permissions
