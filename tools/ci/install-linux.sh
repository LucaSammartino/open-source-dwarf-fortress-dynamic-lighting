#!/usr/bin/env bash
set -euo pipefail

download() {
    curl -fLsS --retry 3 --connect-timeout 20 --max-time 150 -o "$1" "$2"
}
download df.tar.bz2 https://www.bay12games.com/dwarves/df_53_18_linux.tar.bz2
download dfhack.tar.bz2 https://github.com/DFHack/dfhack/releases/download/53.18-r1/dfhack-53.18-r1-Linux-64bit.tar.bz2
echo 'f318698ddd0867b2a5d49e65482569f904d5c2db20513da643fca967feef2065  dfhack.tar.bz2' | sha256sum -c -
download dreamfort.7z 'https://dffd.bay12games.com/download.php?id=15434&f=dreamfort.7z'
mkdir DF
tar xjf df.tar.bz2 -C DF
tar xjf dfhack.tar.bz2 -C DF
7z x -osaves dreamfort.7z
mkdir -p DF/save DF/prefs
mv saves/* DF/save/region1
sed -E 's/\[SOUND:[^]]+\]/[SOUND:NO]/; s/\[WINDOWED:[^]]+\]/[WINDOWED:YES]/;
        s/\[WINDOWEDX:[^]]+\]/[WINDOWEDX:1200]/; s/\[WINDOWEDY:[^]]+\]/[WINDOWEDY:800]/;
        s/\[PORTABLE_MODE:[^]]+\]/[PORTABLE_MODE:YES]/' DF/data/init/init_default.txt > DF/prefs/init.txt

mod=DF/mods/df_lighting
mkdir -p "$mod/plugin/linux64" "$mod/scripts_modinstalled" DF/hack/data/dflight
cp -r mod/{info.txt,graphics,objects} workshop/preview.png LICENSE "$mod/"
cp -r workshop/{dflight-install.lua,gui} "$mod/scripts_modinstalled/"
cp workshop/dflight-uninstall.lua "$mod/plugin/"
echo dfhack=53.18-r1 > "$mod/plugin/manifest.txt"
cp -r data "$mod/plugin/"
cp -r data/{icons,chandelier.png} DF/hack/data/dflight/
binary=dflight.plug.so
cp "artifact/$binary" "$mod/plugin/linux64/"
cp "$mod/plugin/linux64/$binary" DF/hack/plugins/
# Harmless trailing bytes distinguish the initial ELF from the packaged build.
# The installer must unload it and swap in the exact artifact on disk.
echo smoke >> "DF/hack/plugins/$binary"
cp tools/ci/dflight-smoke.lua DF/hack/scripts/
