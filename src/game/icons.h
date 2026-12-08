// df-lighting: custom 32x32 icons for the DFL_* workshops in the Build menu.
// Core thread only.
#pragma once

namespace DFHack {
class color_ostream;
}

namespace icons {

// Resolve the icon directory (hack/data/dflight/icons). Call once from
// plugin_init().
void init();

// Keep the six DFL_* workshop entries in the open Build menu pointing at their
// custom 32x32 PNG icons, and restore the game's original texpos values as soon
// as the Build menu closes. Call from plugin_onupdate() while the plugin is
// enabled.
void update(DFHack::color_ostream &out);

// Restore any patched Build menu entries immediately. Safe to call repeatedly
// and when the Build menu is closed. Call when disabling the plugin and on
// shutdown.
void disable();

// Drop per-world patch state while keeping loaded texture handles so icons
// survive world unload and reload. Call from plugin_onstatechange() on
// SC_MAP_UNLOADED and SC_WORLD_UNLOADED.
void on_unload();

} // namespace icons
