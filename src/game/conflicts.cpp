#include "conflicts.h"

#include <filesystem>
#include <fstream>
#include <iterator>

#include "ColorText.h"
#include "Core.h"
#include "modules/Filesystem.h"
#include "modules/Gui.h"
#include "modules/Maps.h"
#include "modules/World.h"

#include "df/global_objects.h"
#include "df/world.h"

namespace conflicts {
namespace {

bool done = false;

std::string read_info(const std::filesystem::path &mod_dir) {
    std::ifstream file(mod_dir / "info.txt", std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

// Among the mods the loaded world was made with. Torchlight runs in no other.
bool world_has_torchlight() {
    const auto &mods = df::global::world->object_loader;
    const auto &ids = mods.object_load_order_id;
    const auto &names = mods.object_load_order_name;
    const auto &dirs = mods.object_load_order_src_dir;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const std::string id = ids[i] ? *ids[i] : "";
        const std::string name = i < names.size() && names[i] ? *names[i] : "";
        // DF stores the folders relative to its own.
        const std::string info = i < dirs.size()
            ? read_info(DFHack::Filesystem::getBaseDir() / std::filesystem::path(dirs[i])) : "";
        if (is_torchlight(id, name, info))
            return true;
    }
    return false;
}

} // namespace

void update(DFHack::color_ostream &out) {
    if (done || !df::global::world || !DFHack::Maps::IsValid() || !DFHack::World::isFortressMode())
        return;
    done = true;
    if (!world_has_torchlight())
        return;
    const std::string message =
        "Dynamic Lighting and Torchlight both light this map, so it may look too dark. "
        "In the DFHack console, type \"disable dflight\" or \"torchlight off\" to keep one.";
    out.printerr("dflight: {}\n", message);
    DFHack::Gui::showAnnouncement(message, DFHack::COLOR_YELLOW, true);
}

void reset() { done = false; }

} // namespace conflicts
