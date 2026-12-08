# dflight Research Report: Reusable Assets, Prior Art, Libraries, APIs & Player Demand

> **Scope & Verification Note:** `dflight` is zlib-licensed per `README.md` (MIT in task brief; both are permissive and compatible with **CC0, MIT, zlib, BSD, Apache-2.0**; **GPL/CC-BY-SA** code/assets are ideas-only). Because this environment has `search_web` summaries without direct raw HTTP fetching, every URL below was retrieved via web search; licence files or exact source lines not directly inspected are marked **`[verify-raw]`**. No assets or code were downloaded into the repo.

---

## Ranked Recommendations (by Value for Effort)

### 1. Christoph Peters' Free Blue Noise Textures — Dithering & Raymarch Jitter
- **URL:** `https://momentsingraphics.de/BlueNoise.html` | `https://github.com/MomentsInGraphics/BlueNoise`
- **Licence:** CC0 1.0 Public Domain (**MIT/zlib-compatible**).
- **Visual Gain:** High. Replaces white-noise banding dither (`glow_shader.h:248`) and jitters raymarch start offsets (`glow_shader.h:80`) to turn stepping artifacts into invisible high-frequency grain.
- **Cost:** ~0.05 ms GPU (one `64x64` R8/RGBA8 `D3DPOOL_MANAGED` lookup; 4–16 KB VRAM).
- **Effort:** Low (half day).
- **Code Mapping:** Bind a `64x64` tileable blue-noise PNG as `s3` in `glow_d3d9.cpp`; replace `hash(p * 91.7)` in `glow_shader.h:248` and offset `start` in `visibility()` (`glow_shader.h:80`) by `bn * 0.12`. Also usable for CPU dithering in `sun_shadow.h:338`.

### 2. Kenney Particle Pack & Smoke Particles — Soft Sprites & SDL Light Cookies
- **URL:** `https://kenney.nl/assets/particle-pack` | `https://kenney.nl/assets/smoke-particles`
- **Licence:** CC0 1.0 Public Domain (**MIT/zlib-compatible**).
- **Visual Gain:** High. Soft alpha-feathered sparks/embers, smoke puffs, fog wisps, and radial light cookies look far cleaner than raw procedural primitives or blocky pixel blobs.
- **Cost:** Negligible (~0.1–0.3 ms SDL `SDL_RenderCopy` batched quads; <1 MB VRAM atlas).
- **Effort:** Low (1 day).
- **Code Mapping:** Pack 6–10 grayscale sprites into one `256x256` PNG in `hack/data/dflight/`. Drive torch embers/fireflies/snowflakes in `precip_sdl.h`, fog puffs in `clouds_sdl.h`, and optional soft additive light cookies in `glow_sdl.cpp` for users without D3D9.

### 3. DFHack `rendermax` — Material/Flora Emitters & Glass Tinting (Prior Art)
- **URL:** `https://github.com/DFHack/dfhack` (historical pre-v50 `plugins/rendermax/`, `renderer_light.cpp`, `rendermax.lua` `[verify-raw]` exact tag e.g. `0.47.05-r8`)
- **Licence:** zlib (**MIT/zlib-compatible**).
- **Visual Gain:** High. `rendermax` showed that DF fortresses come alive when **subterranean flora (cave moss, plump helmets), glowing gems/adamantine, active workshops, and colored glass windows** emit or tint light—driven by a reloadable config rather than hardcoded lists.
- **Cost:** ~0.2–0.5 ms CPU during map snapshot scan (`dflight.cpp` core thread).
- **Effort:** Low–Medium (1–2 days).
- **Code Mapping:** Extend `dflight.cpp` map scan to emit faint cool/cyan `light::Emitter`s for bioluminescent cavern plants/fungi and adamantine, and upgrade `light::Cell::transmission` (`light.h:44`) from scalar `float` to `Rgb` (optional) so stained/green/crystal glass tints daylight spill.

### 4. Albert Ford's Symmetric Shadowcasting — Faster, Artifact-Free Tile Light
- **URL:** `https://www.albertford.com/shadowcasting/` (companion library: `https://github.com/libtcod/libtcod`, BSD-3)
- **Licence:** CC0 1.0 Public Domain (**MIT/zlib-compatible**); `libtcod` is BSD-2/3 (**MIT/zlib-compatible**).
- **Visual Gain:** Medium–High. Eliminates Bresenham diagonal asymmetry and corner-leak quirks in `light.h:97-145` while guaranteeing symmetric walls/alcoves.
- **Cost:** Net **speedup** over per-tile Bresenham walks in `light::spread()`—visits each lit tile once per emitter instead of re-walking rays, helping keep `vertical.h` 7-level solves well below 5–7 ms.
- **Effort:** Low–Medium (1–2 days, standalone unit-testable in `test_light.cpp`).
- **Code Mapping:** Replace `detail::line_of_sight` + `detail::spread` in `light.h:97-145` with 8-octant symmetric shadowcasting (keeping transmission attenuation along row depth or falling back to ray attenuation only when `media_in_reach` is true).

### 5. Felzenszwalb-Huttenlocher 2D Exact Distance Transform — Full-Range SDF for `glow.h`
- **URL:** `https://cs.brown.edu/people/pfelzens/dt/` (paper/reference `[verify-raw]` license) | `https://github.com/giorgiomarcias/distance_transform` (C++11, Apache-2.0)
- **Licence:** Algorithm is public academic literature; `giorgiomarcias/distance_transform` is Apache-2.0 (**MIT/zlib-compatible**; cleanest to implement the ~35-line 1D parabola envelope directly in `glow.h`).
- **Visual Gain:** Medium–High (smoother long-range soft shadows, fewer raymarch artifacts) + **major GPU perf gain**.
- **Cost:** ~0.4–0.8 ms CPU on `(w*4)x(h*4)` when map changes (cached in `glow::Scene`), saving ~40–55% GPU time in `glow_shader.h`.
- **Effort:** Medium (1–2 days).
- **Code Mapping:** `glow.h:127-146` currently scans only 3x3 neighbours (`d <= 1.0` tile), forcing `glow_shader.h:89` to clamp steps to `1.0` tile over `STEPS = 28`. Replacing `fill_texels` with a separable 2-pass exact EDT encoding e.g. `[-1, +7]` tiles into `R` lets `visibility()` take multi-tile sphere-tracing jumps and drop `STEPS` to ~12–14.

### 6. DFHack Overlay Widget API — Live In-Game Lighting HUD
- **URL:** `https://docs.dfhack.org/en/stable/docs/dev/Overlay.html` | `https://docs.dfhack.org/en/stable/docs/Lua.html`
- **Licence:** zlib (**MIT/zlib-compatible**).
- **Visual Gain:** Medium (UX/usability). Players need a 1-click "fullbright / dig mode" toggle, sun-phase clock, and ambient slider without opening the DFHack console.
- **Cost:** Negligible (<0.05 ms UI draw).
- **Effort:** Low (1 day in Lua).
- **Code Mapping:** Ship a small `overlay.OverlayWidget` Lua script invoking `dflight` commands (`ambient`, `time`, `glow`, `daynight`) so users can reposition it via `gui/overlay` and toggle readability instantly while designating mines.

### 7. Screaming Brain Studios Noise Pack & OpenGameArt Caustics/Flares
- **URLs:**
  - `https://screamingbrainstudios.itch.io/noise-texture-pack` (Perlin, fBm, Worley, clouds)
  - `https://opengameart.org/content/water-caustics-effect-small` (`[verify-raw]` exact page)
  - `https://opengameart.org/content/lens-flares-and-particles` (`[verify-raw]` exact page)
- **Licence:** CC0 1.0 Public Domain (**MIT/zlib-compatible**; `[verify-raw]` individual OGA pages before bundling).
- **Visual Gain:** Medium–High. Replaces ALU-heavy procedural trig `noise()` in `glow_shader.h:72,239` (magma crust & fire turbulence) and gives `water_sdl.h` & `clouds_sdl.h` richer tileable caustics/cloud masks.
- **Cost:** Saves shader ALU instructions in `ps_3_0` (2 texture taps vs 8 hash/sin ops); ~64–256 KB VRAM.
- **Effort:** Low (half day per effect).
- **Code Mapping:** Pack seamless fBm/Worley/caustics into channels of one `256x256` RGBA texture sampled in `glow_shader.h:239` (magma/fire hot spots), `clouds_sdl.h` (drifting cloud/fog density), and `water_sdl.h` (scrolling caustic shimmer).

### 8. TWBT Multilevel Depth Fog & Edge-Shadow Design (Prior Art)
- **URL:** `https://github.com/mifki/df-twbt`
- **Licence:** No explicit standard LICENSE file verified (`[verify-raw]` — treat as **ideas-only**, do not copy code or `shadows.png`).
- **Visual Gain:** Medium. Configurable per-z-depth fog tint + dark edge drop-shadows (`multilevel fogcolor`/`shadowcolor`) dramatically improve visual separation when looking down into open caverns/moats.
- **Cost:** ~0.1–0.2 ms (already scanning open tiles down 3 levels for magma/shafts in `dflight.cpp` and `vertical.h`).
- **Effort:** Low–Medium (1 day).
- **Code Mapping:** Tint `light.h` cells whose floor is open space (`z-1..z-3`) with a subtle depth-attenuated fog color in `dflight.cpp`, complementing `vertical.h` light shafts and DF's own lower-level tiles.

### 9. MIT Color-Grading LUT Shaders & Generators
- **URLs:** `https://github.com/NullTale/LutLight2D` | `https://github.com/thiagoamendola/godot-color-lut-shader` | `https://github.com/JanLohse/spectral_film_lut` | `https://github.com/profmitchell/myLUT`
- **Licence:** All MIT (**MIT/zlib-compatible**). *(Note: RawTherapee software is GPLv3—never copy code; only use self-authored identity LUTs or verified CC0 HaldCLUT presets.)*
- **Visual Gain:** Medium. `NullTale/LutLight2D` demonstrates palette-aware LUT remapping so moonlight, torchlight, and dark caverns stay crisp and readable instead of turning muddy gray under linear multiply.
- **Cost:** ~0.15 ms GPU in `ps_3_0` (needs backbuffer copy or LUT applied to the lightmap itself; **caveat:** SDL2/D3D9 post-pass cannot read the backbuffer without `StretchRect`, so apply a 1D/2D LUT to the **lighting/sky color ramp** rather than the full frame!).
- **Effort:** Medium (1–2 days).
- **Code Mapping:** Use a lightweight 1D/2D luminance-vs-temperature LUT to curve `sky.h` dawn/dusk/night ramps and `light.h` `ambient_color()` / `glow_shader.h:227` tone-mapping—avoiding a full-screen backbuffer copy.

### 10. Armok Vision & Stonesense — Sun Controls & Z-Level Cutaway UX (Prior Art)
- **URLs:** `https://github.com/RosaryMala/armok-vision` (MIT) | `https://github.com/DFHack/stonesense` (zlib)
- **Licence:** MIT & zlib (**MIT/zlib-compatible**).
- **Visual Gain:** Low–Medium (UX polish). Armok Vision's sun-pause/step hotkeys (`P`, `[`/`]`) and toggle for shadows cast from hidden upper z-levels (`O`) solve common player complaints about confusing shadows when inspecting subterranean layers; Stonesense reinforces strict z-slice clarity.
- **Cost:** Zero runtime cost.
- **Effort:** Low (half day).
- **Code Mapping:** Expose a `sun_shadow` toggle for upper-z occlusion (`sun_shadow.h` `MAX_LEVELS` scan) and bindable pause/scrub shortcuts for `dflight time` (`sky.h`).

### 11. DFHack `Textures` & `df::renderer_2d` API Best Practices
- **URLs:** `https://github.com/DFHack/dfhack/blob/master/library/include/modules/Textures.h` | `https://github.com/DFHack/dfhack/blob/master/library/modules/Textures.cpp`
- **Licence:** zlib (**MIT/zlib-compatible**).
- **Visual Gain:** Reliability/maintainability.
- **Cost / Effort:** Zero / Low (audit only).
- **Code Mapping:** `dflight.cpp:1521` already uses the optimal hook (`VTableInterpose` on `df::renderer_2d::update_full_viewport` + `DFSDL` symbol lookup) for fullscreen passes, since DFHack's `Textures` module targets tile-indexed sprites, not custom blend/shader passes. Continue using `DFHack::Textures` (`loadTileset` + `getTexposByHandle`, as in `icons.h`) for any build-menu icons or tile-aligned fixture sprites so textures survive DF world reloads cleanly.

### 12. Open-Source 2D GI & Polygon Lighting Libraries (Future R&D / Reference Only)
- **URLs:**
  - `https://github.com/Hybrid46/RadianceCascade2DGlobalIllumination` (MIT, GLSL 330+)
  - `https://github.com/Youssef-Afella/UnityURP-RadianceCascades2DGI` (MIT, HLSL)
  - `https://github.com/222464/LTBL2` (zlib, C++/SFML) | `https://github.com/MiguelMJ/Candle` (MIT, C++/SFML)
- **Licence:** MIT / zlib (**MIT/zlib-compatible**).
- **Visual Gain:** Very High (true multi-bounce colored GI with Radiance Cascades), **but poor ROI today**.
- **Cost:** High (2–4+ ms + multiple offscreen `D3DPOOL_DEFAULT` render targets that must be rebuilt on `IDirect3DDevice9::Reset`—violating `glow_d3d9.cpp`'s clean managed-only design—plus hard to port to `ps_3_0` & OpenGL/SDL fallback). Polygon-shadow libraries (`LTBL2`, `Candle`) also scale poorly to DF's dense 1000+ wall-corner maps.
- **Effort:** High (2–4+ weeks).
- **Code Mapping:** Not recommended to replace `bounce.h` + `glow_shader.h` now. Revisit **only** the JFA SDF pass from `Hybrid46` if CPU EDT (#5) ever exceeds budget on huge viewports.

---

## What Players & Modders Want from DF Lighting
Synthesized from r/dwarffortress, Bay 12 Forums (including Tarn Adams' roadmap), and Steam Discussions:
1. **Readability first, never frustrating pitch-black micromanagement:** Players love moody darkness in unlit caverns and cozy warm taverns, but hate losing track of designations or tiles. High-value win: sensible default `ambient` (25–35%), readable cool-blue darkness, and a 1-click fullbright/overlay toggle (#6).
2. **Cavern bioluminescence & natural light sources:** Repeatedly requested on Bay 12 & Reddit—glowing fungi/mushrooms, cave moss, crystals/gems, and magma shining through fortifications/grates (#3).
3. **Cozy dwarven fixtures:** Torches, wall sconces, braziers, lanterns, candles, and chandeliers for taverns, halls, and bedrooms (already a strength of `dflight/mod/`).
4. **Optional, non-punishing gameplay tie-ins:** Players are split on strict RimWorld-style work penalties (many joke dwarves navigate by beard whiskers), so keeping burnout and visitor torches opt-in—as `dflight` already does—matches community sentiment.
5. **Performance & zero visual clutter:** DF players guard FPS fiercely; sub-2 ms lighting and clean z-level depth cues (#5, #8) matter more than flashy post-processing.

---

## Quick Licence & Verification Ledger
| Source | Licence | MIT/zlib Safe? | Status |
| --- | --- | --- | --- |
| Christoph Peters Blue Noise, Kenney Packs, Screaming Brain Noise, Albert Ford Shadowcasting | CC0 1.0 | Yes (copy & modify) | Verified via search |
| OpenGameArt (Water Caustics Small, Lens Flares & Particles) | CC0 1.0 | Yes | `[verify-raw]` OGA pages |
| DFHack (`rendermax`, `stonesense`, `Textures`, `Overlay`), `LTBL2` | zlib | Yes | Verified via search (`rendermax` tag `[verify-raw]`) |
| `Armok Vision`, `LutLight2D`, `godot-color-lut-shader`, `spectral_film_lut`, `myLUT`, `RadianceCascade2DGI`, `Candle` | MIT | Yes | Verified via search |
| `libtcod`, `giorgiomarcias/distance_transform` | BSD-3 / Apache-2.0 | Yes | Verified via search |
| `mifki/df-twbt` | Unclear/no standard LICENSE | **Ideas only** | `[verify-raw]` |
| `RawTherapee` software (not CC0 presets) | GPLv3 | **No (ideas only)** | Verified via search |
