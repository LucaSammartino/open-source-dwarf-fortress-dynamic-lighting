#!/usr/bin/env bash
set -euo pipefail
cd DF
export SDL_AUDIODRIVER=dummy SDL_RENDER_DRIVER=software LIBGL_ALWAYS_SOFTWARE=1
export DFHACK_DISABLE_CONSOLE=1
./dfhack --exec >launcher.log 2>&1 &
game=$!
capture() {
    timeout -k 2 10 import -window root screen.png
}
cleanup() {
    [[ -s screen.png ]] || capture || true
    kill -KILL "$game" 2>/dev/null || true
}
trap cleanup EXIT

rpc() {
    kill -0 "$game" || return 1
    timeout -k 2 30 ./dfhack-run "$@"
}
poll() {
    local deadline=$((SECONDS + $1)) expected=$2
    shift 2
    while (( SECONDS < deadline )); do
        kill -0 "$game"
        if rpc "$@" | tee /dev/stderr | grep -F "$expected" >/dev/null; then
            return
        fi
        sleep 1
    done
    echo "Timed out waiting for $expected" >&2
    exit 1
}

poll 90 'Title ready' dflight-smoke title
rpc dflight
mod=mods/df_lighting
rpc lua 'local fs=dfhack.filesystem; local b=fs.getBaseDir() print("base", b, "hack", dfhack.getHackPath(), "os", dfhack.getOSType(), dfhack.getDFHackVersion()) for _,f in ipairs(fs.listdir_recursive(b.."mods/",0) or {}) do print("mod", f.path, f.isdir) end'
rpc lua -f "$mod/scripts_modinstalled/dflight-install.lua"
cmp "$mod/plugin/linux64/dflight.plug.so" hack/plugins/dflight.plug.so
# Verify the loader actually mapped the replacement, even if dlclose
# returned success while keeping the previous inode resident.
inode=$(stat -c %i hack/plugins/dflight.plug.so)
awk -v ino="$inode" '$5 == ino && /\/dflight\.plug\.so$/ {found=1} END {exit !found}' "/proc/$game/maps"
test -s hack/data/dflight/source.txt
cmp "$mod/scripts_modinstalled/gui/dflight.lua" hack/scripts/gui/dflight.lua
rpc enable dflight
poll 180 'Dreamfort ready' dflight-smoke load
rpc dflight | tee report.log
grep -F 'dflight is on' report.log
rpc dflight glow auto
poll 30 'auto, active sdl' dflight
if rpc dflight glow d3d9 >d3d9.log 2>&1; then
    echo 'Unexpected Direct3D success' >&2
    exit 1
fi
cat d3d9.log
grep -F 'Windows only' d3d9.log
rpc dflight glow sdl
poll 30 'sdl, active sdl' dflight
capture
rpc dflight
# A normal quit can close the RPC connection before the reply arrives.
rpc lua 'dfhack.gui.getCurViewscreen().breakdown_level=df.interface_breakdown_types.QUIT' || true
timeout 30 tail --pid="$game" -f /dev/null
wait "$game"
trap - EXIT
