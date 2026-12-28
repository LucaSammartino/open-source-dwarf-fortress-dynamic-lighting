// DF 53.17 builds the fortress menu from construction.page, not the
// interface_button_* selectors. Use a second native WORKSHOPS route and split
// the actual permitted buttons by the selected parent. DF retains control of
// positioning, hotkeys, tooltips, placement, material selection and back.
#include "icons.h"

#include "fixtures.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

#include "ColorText.h"
#include "Core.h"
#include "modules/Maps.h"
#include "modules/Screen.h"
#include "modules/Textures.h"

#include "df/bb_buttonst.h"
#include "df/building_def.h"
#include "df/entity_raw.h"
#include "df/historical_entity.h"
#include "df/plotinfost.h"
#include "df/building_type.h"
#include "df/construction_interface_pagest.h"
#include "df/construction_interfacest.h"
#include "df/gamest.h"
#include "df/global_objects.h"
#include "df/graphic.h"
#include "df/main_bottom_mode_type.h"
#include "df/main_interface.h"
#include "df/workshop_type.h"
#include "df/world.h"

namespace icons {
namespace {

constexpr int ICON_PX = 32;

// Persistent across world unload/reload and plugin disable/enable.
// Note: we intentionally never call DFHack::Textures::deleteHandle() because
// DFHack 53.17-r1's Textures.cpp has a use-after-free in deleteHandle() and
// leaves stale entries in g_tileset_to_handles; Textures::cleanup() frees all
// surfaces on exit, and loadTileset() reuses cached handles on plugin reload.
std::filesystem::path icon_dir;
constexpr int CATEGORY = fixtures::KINDS;
TexposHandle handles[CATEGORY + 1] = {};
bool load_attempted[CATEGORY + 1] = {};

using Button = df::bb_buttonst;
using Page = df::construction_interface_pagest;
using Category = df::construction_category_type;

// The page owns displayed buttons. We own the detached half until the page
// closes (destroy them) or the plugin is disabled (return them to DF).
struct Detached {
    size_t index;
    std::unique_ptr<Button> button;
};
std::vector<Detached> hidden;
size_t original_order[fixtures::KINDS] = {};
int original[fixtures::KINDS] = {};
int patched[fixtures::KINDS] = {};
bool applied = false;

std::string path_to_utf8(const std::filesystem::path &path) {
    const auto u8 = path.u8string();
    return std::string(u8.begin(), u8.end());
}

void clear_applied_state() {
    applied = false;
    hidden.clear();
    std::fill_n(patched, fixtures::KINDS, 0);
}

bool is_build_menu_open() {
    if (!df::global::game || !df::global::world || !df::global::gps)
        return false;
    if (!DFHack::Maps::IsValid())
        return false;
    if (!DFHack::Screen::inGraphicsMode())
        return false;
    return df::global::game->main_interface.bottom_mode_selected ==
           df::main_bottom_mode_type::BUILDING;
}

fixtures::Kind button_fixture_kind(const df::bb_buttonst *btn) {
    if (btn->type != static_cast<int32_t>(df::building_type::Workshop) ||
        btn->subtype != static_cast<int32_t>(df::workshop_type::Custom) ||
        btn->custom_building_id < 0)
        return fixtures::KINDS;
    const df::building_def *def = df::building_def::find(btn->custom_building_id);
    return def ? fixtures::from_code(def->code) : fixtures::KINDS;
}

// The installer that runs after a mod update can be the older copy DF cached
// with a world, which does not know the newer icons. source.txt names the mod
// folder the plugin came from, so read a missing icon from there.
std::filesystem::path mod_icon(const std::string &file) {
    std::ifstream marker(icon_dir.parent_path() / "source.txt");
    std::string source;
    if (!std::getline(marker, source) || source.empty())
        return {};
    if (source.back() == '\r')
        source.pop_back();
    return std::filesystem::path(source) / "plugin" / "data" / "icons" / file;
}

bool world_has_fixture(fixtures::Kind kind) {
    if (!df::global::world)
        return false;
    const char *code = fixtures::INFO[kind].code;
    for (const auto *def : df::global::world->raws.buildings.all)
        if (def && def->code == code)
            return true;
    return false;
}

void ensure_loaded(DFHack::color_ostream &out) {
    if (!df::global::enabler)
        return;
    if (icon_dir.empty())
        icon_dir = DFHack::Core::getInstance().getHackPath() / "data" / "dflight" / "icons";

    for (int k = 0; k <= CATEGORY; ++k) {
        if (load_attempted[k])
            continue;
        if (k < CATEGORY && !world_has_fixture(static_cast<fixtures::Kind>(k)))
            continue;
        load_attempted[k] = true;

        const char *code = k == CATEGORY ? "DFL_LIGHTING" : fixtures::INFO[k].code;
        const std::string file = std::string(code) + ".png";
        auto path = icon_dir / file;
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec))
            path = mod_icon(file);
        if (!std::filesystem::is_regular_file(path, ec)) {
            out.printerr("dflight: build menu icon missing: {}\n", file);
            continue;
        }

        // reserved = true places the icon in DFHack's reserved texture range so
        // its texpos survives world unload/reload; if the reserved range is
        // unavailable, Textures falls back to dynamic range and getTexposByHandle
        // transparently re-registers the cached surface after world reload.
        const std::vector<TexposHandle> loaded =
            DFHack::Textures::loadTileset(path, ICON_PX, ICON_PX, true);
        if (loaded.empty() || loaded[0] == 0) {
            out.printerr("dflight: could not load 32x32 build menu icon: {}\n", path_to_utf8(path));
            continue;
        }
        handles[k] = loaded[0];
    }
}

bool permitted() {
    const auto *info = df::global::plotinfo;
    const auto *civ = info ? df::historical_entity::find(info->civ_id) : nullptr;
    if (!civ || !civ->entity_raw)
        return false;
    for (int id : civ->entity_raw->workshops.permitted_building_id) {
        auto *def = df::building_def::find(id);
        if (def && fixtures::from_code(def->code) != fixtures::KINDS)
            return true;
    }
    return false;
}

bool lighting_button(const Button *b) {
    return b && b->category == Category::WORKSHOPS &&
           b->hotkey == df::interface_key::NONE && b->str == "Lighting";
}

void relayout(df::construction_interfacest &menu) {
    menu.must_update_buttons = true;
    if (df::global::gps)
        ++df::global::gps->force_full_display_count;
}

Page *workshop_page(df::construction_interfacest &menu) {
    return menu.page.size() > 1 && menu.page[1] && menu.page[1]->category == Category::WORKSHOPS
        ? menu.page[1] : nullptr;
}

// DF generates a fresh, combined list whenever a different route opens.
// A list already containing just one side has already been processed.
bool split(Page &page, bool lighting, const int *texpos) {
    auto &buttons = page.bb_button;
    const auto fixture = [](Button *b) { return b && button_fixture_kind(b) != fixtures::KINDS; };
    if (std::none_of(buttons.begin(), buttons.end(), fixture) ||
        std::all_of(buttons.begin(), buttons.end(), fixture))
        return false;

    hidden.clear();
    hidden.reserve(buttons.size());
    size_t kept = 0;
    for (size_t i = 0; i < buttons.size(); ++i) {
        Button *b = buttons[i];
        const auto k = b ? button_fixture_kind(b) : fixtures::KINDS;
        if ((k != fixtures::KINDS) != lighting) {
            if (page.selected_button == b)
                page.selected_button = nullptr;
            hidden.push_back({i, std::unique_ptr<Button>(b)});
            continue;
        }
        if (lighting) {
            original_order[k] = i;
            original[k] = b->texpos;
            if (texpos[k] > 0)
                patched[k] = b->texpos = texpos[k];
        }
        buttons[kept++] = b;
    }
    buttons.resize(kept);
    if (lighting) {
        std::sort(buttons.begin(), buttons.end(), [](Button *a, Button *b) {
            return fixtures::INFO[button_fixture_kind(a)].menu_order <
                   fixtures::INFO[button_fixture_kind(b)].menu_order;
        });
    }
    page.scroll_position = 0;
    return true;
}

void restore() {
    if (!applied)
        return;
    if (df::global::game && df::global::world) {
        auto &menu = df::global::game->main_interface.construction;
        if (!menu.page.empty() && menu.page[0]) {
            Page &root = *menu.page[0];
            auto &buttons = root.bb_button;
            auto it = std::find_if(buttons.begin(), buttons.end(), lighting_button);
            if (it != buttons.end()) {
                if (Page *page = workshop_page(menu)) {
                    auto &list = page->bb_button;
                    const bool lighting = root.selected_button == *it;
                    // A freshly rebuilt (mixed) page already has both halves.
                    bool filtered = !list.empty();
                    for (Button *b : list) {
                        const auto k = b ? button_fixture_kind(b) : fixtures::KINDS;
                        if ((k != fixtures::KINDS) != lighting)
                            filtered = false;
                        if (k != fixtures::KINDS && patched[k] && b->texpos == patched[k])
                            b->texpos = original[k];
                    }
                    if (filtered) {
                        if (lighting)
                            std::sort(list.begin(), list.end(), [](Button *a, Button *b) {
                                return original_order[button_fixture_kind(a)] <
                                       original_order[button_fixture_kind(b)];
                            });
                        for (auto &entry : hidden)
                            list.insert(list.begin() + std::min(entry.index, list.size()),
                                        entry.button.release());
                    }
                }
                Button *extra = *it;
                buttons.erase(it);
                if (root.selected_button == extra) {
                    root.selected_button = nullptr;
                    for (auto *b : buttons)
                        if (b && b->category == Category::WORKSHOPS)
                            root.selected_button = b;
                }
                delete extra;
                relayout(menu);
            }
        }
    }
    clear_applied_state();
}

} // namespace

void init() {
    icon_dir = DFHack::Core::getInstance().getHackPath() / "data" / "dflight" / "icons";
}

void update(DFHack::color_ostream &out) {
    if (!is_build_menu_open()) {
        restore();
        return;
    }
    auto &menu = df::global::game->main_interface.construction;
    if (menu.page.empty() || !menu.page[0] || menu.page[0]->category != Category::MAIN)
        return;
    auto &root = *menu.page[0];
    Button *workshops = nullptr, *lighting = nullptr;
    for (auto *b : root.bb_button) {
        if (lighting_button(b))
            lighting = b;
        else if (b && b->category == Category::WORKSHOPS)
            workshops = b;
    }
    if (!workshops || (!lighting && !permitted()))
        return;

    ensure_loaded(out);
    int texpos[CATEGORY + 1] = {};
    for (int k = 0; k <= CATEGORY; ++k)
        if (handles[k])
            texpos[k] = DFHack::Textures::getTexposByHandle(handles[k]);

    if (!lighting) {
        auto extra = std::make_unique<Button>(*workshops);
        extra->str = "Lighting";
        extra->hotkey = df::interface_key::NONE;
        if (texpos[CATEGORY] > 0)
            extra->texpos = texpos[CATEGORY];
        root.bb_button.push_back(extra.get());
        lighting = extra.release();
        applied = true;
        relayout(menu);
    }
    if (Page *page = workshop_page(menu)) {
        if (split(*page, root.selected_button == lighting, texpos))
            relayout(menu);
    } else {
        hidden.clear();
    }
}

void disable() {
    restore();
}

void on_unload() {
    clear_applied_state();
    // The next world's installer may bring icons that were missing.
    for (int k = 0; k <= CATEGORY; ++k)
        if (!handles[k])
            load_attempted[k] = false;
}

} // namespace icons
