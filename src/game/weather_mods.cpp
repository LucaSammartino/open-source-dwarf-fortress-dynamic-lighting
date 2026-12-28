#include "weather_mods.h"

#include <chrono>

#include "ColorText.h"
#include "Core.h"
#include "LuaTools.h"

namespace weather_mods {
namespace {

using Clock = std::chrono::steady_clock;
Clock::time_point next_poll;
Names active;
bool notified = false;

const char *const CHECK_WEATHER = R"lua(
local overlay = require('plugins.overlay')
if not overlay.isEnabled() then return end
local state = overlay.get_state()
local function enabled(name)
    return state.db[name] and state.config[name] and state.config[name].enabled
end
local rain = enabled('rain-visuals.rain') and 'Rain Visuals' or nil
local fog
if enabled('detailed_weather.rain') then
    local ok, force, fog_mode = pcall(function()
        local mod = reqscript('detailed_weather')
        return mod.force, mod.fog_mode
    end)
    if not ok then force, fog_mode = nil, nil end
    local loaded, settings = pcall(reqscript, 'internal/detailed_weather/settings')
    local function draws(key)
        if not loaded or not settings then return false end
        local success, value = pcall(settings.get, key)
        return success and value ~= 'off'
    end
    if force == 'rain' or force == 'snow' or (force ~= 'off' and draws('weather')) then
        rain = rain or 'Detailed Weather'
    end
    if fog_mode ~= 'off' and draws('fog') then fog = 'Detailed Weather' end
end
return rain, fog
)lua";

Names detect() {
    auto &core = DFHack::Core::getInstance();
    auto *L = core.getLuaState();
    if (!L || !lua_checkstack(L, 4))
        return {};
    DFHack::Lua::StackUnwinder stack(L);
    if (!DFHack::Lua::SafeCallString(core.getConsole(), L, CHECK_WEATHER, 0, 2, false, "dflight weather"))
        return {};
    return {lua_isstring(L, -2) ? lua_tostring(L, -2) : "",
            lua_isstring(L, -1) ? lua_tostring(L, -1) : ""};
}

} // namespace

bool update() {
    const auto now = Clock::now();
    if (now < next_poll)
        return false;
    next_poll = now + std::chrono::seconds(1);
    const auto found = detect();
    if (found.rain == active.rain && found.fog == active.fog)
        return false;
    active = found;
    return true;
}

const Names &names() { return active; }

void notify_once(DFHack::color_ostream &out, bool rain, bool fog) {
    if (notified || (!rain && !fog))
        return;
    notified = true;
    if (rain && fog) {
        const auto source = active.rain == active.fog ? active.rain + " draws the rain, snow and fog" :
            active.rain + " draws the rain and snow and " + active.fog + " draws the fog";
        out.print("dflight: {}, so ours are paused. \"dflight rain on\" and \"dflight fog on\" draw both.\n", source);
    } else if (rain) {
        out.print("dflight: {} draws the rain and snow, so ours are paused. \"dflight rain on\" draws both.\n",
                  active.rain);
    } else {
        out.print("dflight: {} draws the fog, so ours is paused. \"dflight fog on\" draws both.\n", active.fog);
    }
}

void reset() {
    next_poll = {};
    active = {};
    notified = false;
}

} // namespace weather_mods
