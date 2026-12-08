// df-lighting: custom 32x32 icons for the DFL_* workshops in the Build menu.
//
// In DF 53.17, custom workshop icons in Build > Workshops come from two places:
//   1. df::building_def_workshopst::list_icon_texpos (df.building_def.xml)
//      which DF copies into menu buttons when building a page.
//   2. df::bb_buttonst::texpos inside game->main_interface.construction.page
//      (codegen.out.xml / df/bb_buttonst.h), which DF draws for each button.
//
// While game->main_interface.bottom_mode_selected == BUILDING (and in graphics
// mode with a loaded map), we load hack/data/dflight/icons/<CODE>.png once via
// DFHack::Textures::loadTileset(..., 32, 32, true) and patch both fields so
// newly created and already-open buttons show the custom icon without render-
// time overdraw. The instant the Build menu closes (or the plugin is disabled),
// both fields are restored to their saved original values; while the menu is
// closed, nothing in DF is modified.

#include "icons.h"

#include "fixtures.h"

#include <cstdint>
#include <filesystem>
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
#include "df/building_def_workshopst.h"
#include "df/building_type.h"
#include "df/construction_interface_page_status_type.h"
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
TexposHandle handles[fixtures::KINDS] = {};
bool load_attempted[fixtures::KINDS] = {};

// Per-world / per-open-menu patch state (no raw DF pointers stored).
bool applied = false;
bool has_orig_def[fixtures::KINDS] = {};
int32_t orig_def_texpos[fixtures::KINDS] = {};
int32_t applied_def_texpos[fixtures::KINDS] = {};

bool has_orig_btn[fixtures::KINDS] = {};
int32_t orig_btn_texpos[fixtures::KINDS] = {};
int32_t applied_btn_texpos[fixtures::KINDS] = {};

std::string path_to_utf8(const std::filesystem::path &path) {
    const auto u8 = path.u8string();
    return std::string(u8.begin(), u8.end());
}

void clear_applied_state() {
    applied = false;
    for (int k = 0; k < fixtures::KINDS; ++k) {
        has_orig_def[k] = false;
        orig_def_texpos[k] = 0;
        applied_def_texpos[k] = 0;
        has_orig_btn[k] = false;
        orig_btn_texpos[k] = 0;
        applied_btn_texpos[k] = 0;
    }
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

void ensure_loaded(DFHack::color_ostream &out) {
    if (!df::global::enabler)
        return;
    if (icon_dir.empty())
        icon_dir = DFHack::Core::getInstance().getHackPath() / "data" / "dflight" / "icons";

    for (int k = 0; k < fixtures::KINDS; ++k) {
        if (load_attempted[k])
            continue;
        load_attempted[k] = true;

        const std::filesystem::path path = icon_dir / (std::string(fixtures::INFO[k].code) + ".png");
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec) || ec) {
            out.printerr("dflight: build menu icon missing: {}\n", path_to_utf8(path));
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

void restore() {
    if (!applied)
        return;

    bool changed = false;
    bool need_button_rebuild = false;

    if (df::global::world) {
        for (df::building_def_workshopst *def : df::global::world->raws.buildings.workshops) {
            if (!def)
                continue;
            const fixtures::Kind kind = fixtures::from_code(def->code);
            if (kind == fixtures::KINDS || !has_orig_def[kind])
                continue;
            if (def->list_icon_texpos == applied_def_texpos[kind]) {
                def->list_icon_texpos = orig_def_texpos[kind];
                changed = true;
            }
        }
    }

    if (df::global::game && df::global::world) {
        auto &construction = df::global::game->main_interface.construction;
        for (df::construction_interface_pagest *page : construction.page) {
            if (!page)
                continue;
            for (df::bb_buttonst *btn : page->bb_button) {
                if (!btn)
                    continue;
                const fixtures::Kind kind = button_fixture_kind(btn);
                if (kind == fixtures::KINDS)
                    continue;
                if (has_orig_btn[kind] && btn->texpos == applied_btn_texpos[kind]) {
                    btn->texpos = orig_btn_texpos[kind];
                    changed = true;
                } else if (!has_orig_btn[kind] && has_orig_def[kind] &&
                           btn->texpos == applied_def_texpos[kind]) {
                    // DF created this button directly from our patched
                    // list_icon_texpos, so we never observed DF's fallback
                    // texpos; let DF rebuild the buttons from the restored
                    // list_icon_texpos.
                    need_button_rebuild = true;
                    changed = true;
                }
            }
        }
        if (need_button_rebuild)
            construction.must_update_buttons = true;
    }

    clear_applied_state();

    if (changed && df::global::gps && df::global::game &&
        df::global::game->main_interface.bottom_mode_selected ==
            df::main_bottom_mode_type::BUILDING)
        ++df::global::gps->force_full_display_count;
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

    ensure_loaded(out);

    int32_t texpos[fixtures::KINDS] = {};
    bool any_ready = false;
    for (int k = 0; k < fixtures::KINDS; ++k) {
        if (!handles[k])
            continue;
        const long t = DFHack::Textures::getTexposByHandle(handles[k]);
        if (t > 0 && static_cast<int64_t>(t) <= INT32_MAX) {
            texpos[k] = static_cast<int32_t>(t);
            any_ready = true;
        }
    }
    if (!any_ready)
        return;

    bool changed = false;

    for (df::building_def_workshopst *def : df::global::world->raws.buildings.workshops) {
        if (!def)
            continue;
        const fixtures::Kind kind = fixtures::from_code(def->code);
        if (kind == fixtures::KINDS || texpos[kind] <= 0)
            continue;
        if (def->list_icon_texpos != texpos[kind]) {
            if (!has_orig_def[kind]) {
                orig_def_texpos[kind] = def->list_icon_texpos;
                has_orig_def[kind] = true;
            }
            def->list_icon_texpos = texpos[kind];
            applied_def_texpos[kind] = texpos[kind];
            applied = true;
            changed = true;
        }
    }

    auto &construction = df::global::game->main_interface.construction;
    for (df::construction_interface_pagest *page : construction.page) {
        if (!page || page->page_status == df::construction_interface_page_status_type::OFF)
            continue;
        for (df::bb_buttonst *btn : page->bb_button) {
            if (!btn)
                continue;
            const fixtures::Kind kind = button_fixture_kind(btn);
            if (kind == fixtures::KINDS || texpos[kind] <= 0)
                continue;
            if (btn->texpos != texpos[kind]) {
                if (!has_orig_btn[kind]) {
                    orig_btn_texpos[kind] = btn->texpos;
                    has_orig_btn[kind] = true;
                }
                btn->texpos = texpos[kind];
                applied_btn_texpos[kind] = texpos[kind];
                applied = true;
                changed = true;
            }
        }
    }

    if (changed)
        ++df::global::gps->force_full_display_count;
}

void disable() {
    restore();
}

void on_unload() {
    clear_applied_state();
}

} // namespace icons
