# dflight Visual Polish Research Report

**Scope & Constraints:** Visual polish for `dflight` (note: `README.md` states **zlib** licence; `TASK.md` states **MIT** — both permissive, compatible with MIT/BSD/zlib/CC0 code, **incompatible** with copying GPL, CC BY-NC-SA, or All-Rights-Reserved code). Target: DF 53 top-down 2D tiles with z-levels, rendered post-map via SDL2 (Windows D3D9 `ps_3_0`, Linux OpenGL, CPU fallback), ~few ms/frame budget, map read on core thread.
**Verification Note:** Research used web search summaries only (no direct raw-page fetcher or shell available); URLs and licences below are from search outputs, and any licence header not quoted verbatim is marked `[verify page before copying code]`.

## Value-for-Effort Ranking

| Rank | Feature | Visual Gain | Runtime Cost | Effort | Needs Backbuffer Read? |
|---:|---|---|---|---|---|
| 1 | Torch flicker (OU/1/f + blackbody) | High | ~0.01 ms CPU | Low (~40 LOC) | No |
| 2 | Sun/moon colour science + Purkinje night | High | ~0.01 ms CPU | Low (~80 LOC) | No |
| 3 | Soft sky-tinted sun shadows | High | +0.2–0.5 ms cached | Low-Med (~90 LOC) | No |
| 4 | Drifting cloud shadows | High | 0.1–0.3 ms | Low-Med (~80 LOC) | No |
| 5 | Fireflies & particles (embers/smoke/dust) | High | 0.15–0.3 ms | Medium (~200 LOC) | No |
| 6 | Rain, snow, splashes & wet puddles | Med-High | 0.2–0.5 ms | Medium (~250 LOC) | No (wet tint via mult) |
| 7 | Fog & volumetric-looking shafts | Med-High | 0.2–0.5 ms | Medium (~250 LOC) | No |
| 8 | Emissive-only bloom (Dual Kawase) | Med-High | 0.3–0.6 ms GPU | Med-High (~300 LOC) | Own RT (Reset-safe) |
| 9 | 2D water (depth, caustics, ripples, refl.) | High (water) | 0.4–0.8 ms GPU | High (~400 LOC) | Only for refr./refl. |
| 10 | Colour grading / 2D strip LUTs (+ ACES) | Medium | 0.2 ms GPU / slow CPU | High (~350 LOC)* | **Yes** (except ACES) |

*\*ACES curve alone inside `glow_shader.h` is Rank-1-easy (~5 LOC, 0 ms, no backbuffer read).*

---

## 1. Torch & Fire Flicker Models (1/f Noise / Ornstein-Uhlenbeck + Blackbody)
- **Sources:** Tanner Helland Kelvin-to-RGB (`https://tannerhelland.com/2012/09/18/convert-temperature-rgb-algorithm-code.html` — BSD/MIT ports reported `[verify page]`); Mitchell Charity blackbody data (`https://www.vendian.org/mncharity/dir3/blackbody/` — scientific reference `[verify licence]`, clean-room Planck math); OU process (standard stochastic math).
- **Idea:** Replace periodic 3-sine flicker with a mean-reverting Ornstein-Uhlenbeck step `x += theta*(mu - x)*dt + sigma*sqrt(dt)*N(0,1)` (or 3-octave 1/f noise) that couples **intensity, radius (±4%), and Kelvin colour** (`1750K` deep orange on dip → `2450K` warm yellow on flare).
- **Gain / Cost / Effort:** High liveliness across torches, campfires, magma / ~0.01 ms CPU / ~40 LOC.
- **Mapping:** Currently `glow_d3d9.cpp` (`upload_lights`, L258–269) and `glow_sdl.cpp` evaluate 3 fixed `sin()` waves (`2.3, 7.1, 13.3` rad/s) and fixed `FIRE`/`MAGMA` constants in `glow_shader.h:41-43`. Store per-light OU state (or hash-indexed 1D value-noise fBM) in `upload_lights`, modulate `radius` slightly, and pass warm-shift factor (or encode temperature via `Lights` texture / blend `FIRE`↔`MAGMA` by flicker intensity in `glow_shader.h:221`). Works identically on D3D9, GL, and SDL CPU.

## 2. Sun/Moon Colour Science & Day-Night Gradients
- **Sources:** Hošek–Wilkie skylight model (`https://cgg.mff.cuni.cz/projects/SkylightModelling/` — official C code **3-clause BSD**, MIT/zlib-compatible); Preetham daylight (`https://doi.org/10.1145/311535.311545` — ACM paper, clean-room math); Jensen et al. *Night Rendering* (`http://graphics.ucsd.edu/~henrik/papers/night/night.pdf` — academic paper, clean-room Purkinje shift).
- **Idea:** Pre-bake or fit a 1D elevation LUT from Hošek–Wilkie for authentic solar/sky chromaticity (golden hour orange, crisp blue hour twilight, cool winter vs warm summer zenith), add a 28-day lunar phase modulating `moonlight`, and apply a scotopic **Purkinje shift** at low elevation (crushing red, shifting luminance toward blue-cyan rods).
- **Gain / Cost / Effort:** High outdoor mood upgrade / ~0.01 ms (once per tick) / ~80 LOC.
- **Mapping:** Directly upgrades `sky::sample()` in `sky.h:78-117`, which currently linearly mixes 3 hardcoded RGBs with constant `moonlight = 0.38f`. Also modulate `glow::Scene::sky_dimming` smoothly across twilight and feed distinct `sun_color` vs `sky_ambient_color` into `sun_shadow.h` and `light::Cell::sky_spill`.

## 3. Soft Sky-Tinted Sun Shadows
- **Sources:** Ivan Kutskir *Fastest Gaussian Blur* (`https://www.ivank.net/blogspot/blur/` — **MIT License**, explicitly verified in search, MIT/zlib-compatible).
- **Idea:** Real outdoor shadows are never neutral grey — blocked direct sunlight reveals cool Rayleigh sky light. Replace the single flat fringe step with a fast 2-pass separable box blur (O(1)/texel, radius scaled by `sun.diffuse` + height) and map `levels` (`0..255`) to a sky-tinted shadow palette (e.g. cool indigo-blue at golden hour, soft grey-blue under overcast) instead of `level * 0x010101u`.
- **Gain / Cost / Effort:** High realism & figure-ground contrast / +0.2–0.5 ms CPU **only when view/sun Step changes** (already cached) / ~90 LOC.
- **Mapping:** In `sun_shadow.h:318-340`, keep the byte `levels` buffer (`SAMPLES=8`), optionally run 1–2 separable box-blur passes on `levels` (skipped when `sun.diffuse == 0` if keeping crisp wall bases, or distance-weighted via penumbra band), and replace grayscale packing (`level * 0x010101u`) with `lerp(shadow_tint_rgb, 1.0, level/255)` derived from `sky::State`. Works on all backends via existing SDL2 multiply composite.

## 4. Cloud Shadows (World-Anchored Drifting Noise)
- **Sources:** `Auburn/FastNoiseLite` (`https://github.com/Auburn/FastNoiseLite` — **MIT License**, MIT/zlib-compatible); `ashima/webgl-noise` (`https://github.com/ashima/webgl-noise` — **MIT License**, MIT/zlib-compatible); GodotShaders cloud overlays (`https://godotshaders.com/shader/topdown-game-2d-cloud-shader/`, `https://godotshaders.com/shader/cloud-cast-shadow-shader-2d/` — CC0/MIT `[verify per-page]`); guide (`https://thepixelatedview.com/posts/cloud-shadows/` — blog, ideas only).
- **Idea:** Bake a 256×256 seamless 2D fBM texture once at startup using `FastNoiseLite`. Sample twice with scrolling world-tile UVs `(world_xy * scale + wind * t)` at slightly different speeds/scales, threshold by `sky::Weather::coverage` via `smoothstep`, and multiply gently (`0.75..1.0`) over outdoor tiles.
- **Gain / Cost / Effort:** High outdoor dynamism & sense of weather / ~0.1 ms GPU or ~0.3 ms SDL / ~80 LOC.
- **Mapping:** Mask strictly to `sky && !hidden` (already bit 64 in `glow::Scene::texels` green channel, or `sun_shadow::Geometry::receivers` rects!). Easy to render as a single multiplicative quad over `receivers` using SDL2 tiled/scrolling texture (works with glow off and on CPU fallback) or inside `glow_shader.h` brightening/multiply pass.

## 5. Fireflies & Ambient Particles (Embers, Smoke, Dust Motes)
- **Sources:** SDL2 `SDL_RenderGeometry` (`https://wiki.libsdl.org/SDL2/SDL_RenderGeometry` — **zlib License**, MIT/zlib-compatible, SDL 2.0.18+); `SDL2-Particle-System` (`https://github.com/2D-Particle-System/SDL2-Particle-System` — MIT reported `[verify page]`).
- **Idea:** Maintain a fixed-pool ring buffer (~300–500 particles) rendered in **2 batched draw calls** via `SDL_RenderGeometry` (1 `SDL_BLENDMODE_ADD` pass for fireflies/embers/motes, 1 `SDL_BLENDMODE_BLEND` pass for soft smoke) using a tiny 64×64 procedural sprite atlas (radial glow + soft puff).
  - *Embers:* Spawn on `natural(c)` fire/magma/furnace tiles, rise `-y` with sinusoidal sway, shift yellow→red→fade.
  - *Fireflies:* Spawn outdoors at night (`sky`, clear/calm, near trees/water), damped sine wander + sharp periodic pulse `pow(0.5+0.5*sin(t*w+p), 6)`.
  - *Smoke:* Slow drifting alpha puffs above active fires/smelters; *Dust motes:* faint warm specks in `sky_spill` entrance tiles and `Source::Shaft` openings.
- **Gain / Cost / Effort:** High "living fortress" charm / ~0.15 ms CPU + <0.1 ms GPU / ~200 LOC.
- **Mapping:** Add a self-contained `particles.h` updated at 20–30 Hz (matching `glow_sdl.cpp` `FLICKER_HZ`). Feed spawn candidate lists during the existing core-thread map snapshot (`glow::build` already scans emitters & `sky` tiles), and draw right after the glow pass via runtime-looked-up `SDL_RenderGeometry` (falling back to `SDL_RenderCopyF` on SDL < 2.0.18). Zero shader or D3D9 dependency!

## 6. Rain, Snow, Splashes & Puddle Ripples
- **Sources:** Sébastien Lagarde *Water drop 2a & 3* (`https://seblagarde.wordpress.com/2012/12/27/dynamic-rain-and-its-effects/`, `https://seblagarde.wordpress.com/2013/03/19/water-drop-3-physically-based-wet-surfaces/` — **All Rights Reserved**: **do NOT copy code**; clean-room equations/ideas only); `SDL_RenderGeometry` (`https://wiki.libsdl.org/SDL2/SDL_RenderGeometry` — **zlib**).
- **Idea:** Triggered by `sky::WeatherKind::Rain` / `Snow`:
  - *Rain/Snow:* 2 parallax layers of world-anchored batched quads (`SDL_RenderGeometry`) — wind-slanted semi-transparent streaks (rain) or dual-sine drifting soft discs (snow), culled on `!cell.sky` tiles so rain never falls indoors.
  - *Wet ground & splashes:* Darken outdoor `sky` floor brightness by ~10–15% when raining (Lagarde wet-porosity albedo darkening concept), and spawn short-lived expanding 1-tile ring sprites (from a 4-frame procedural ring atlas) on outdoor tiles and water surfaces for puddle/raindrop ripples.
- **Gain / Cost / Effort:** Med-High atmospheric weather payoff / 0.2–0.5 ms / ~250 LOC.
- **Mapping:** Reuses `particles.h` batcher + `sky::WeatherKind` + `light::Cell::sky` mask. Wet darkening requires only a scalar tweak in `sky.h` / tile lighting pass; splashes spawn strictly on visible `sky && !opaque` tiles. Works uniformly across D3D9, OpenGL, and CPU fallback.

## 7. Fog & Volumetric-Looking Light Shafts
- **Sources:** Kenny Mitchell *GPU Gems 3 Ch. 13* (`https://developer.nvidia.com/gpugems/gpugems3/part-ii-light-and-shadows/chapter-13-volumetric-light-scattering-as-post` — book copyright, ideas only); Cyanilux *Sun Beams / God Rays* (`https://www.cyanilux.com/tutorials/sun-beams-god-rays-shader-breakdown/` — blog copyright, 2D light-ray beam ideas only); `FastNoiseLite` (`https://github.com/Auburn/FastNoiseLite` — **MIT**).
- **Idea:** Full-screen Mitchell radial blur breaks in top-down orthogonal views and needs backbuffer reads. Instead use two cheap 2D-native techniques:
  - *Layered Fog:* During `WeatherKind::Fog` (outdoor `sky`) or over multi-z open-space chasms/caverns, scroll two alpha-blended `FastNoiseLite` fog textures tinted by sky/ambient (or magma glow over deep magma chasms).
  - *Sunbeams / Light Shafts:* For `borders_indoors` `sky` tiles (`light.h:162`) and `Source::Shaft` openings (`vertical.h`), emit additive soft-gradient trapezoid quads along the 2D sun direction `(dx, dy)` (or slight downward diagonal for stair shafts), modulated by animated diagonal noise streaks and faded out over 3–5 tiles.
- **Gain / Cost / Effort:** Med-High dramatic cave/entrance atmosphere / 0.2–0.5 ms / ~250 LOC.
- **Mapping:** `light.h:162` (`borders_indoors`) and `light.h:19` (`Source::Shaft`) already identify exact beam origins! Render shafts with `SDL_RenderGeometry` (`SDL_BLENDMODE_ADD`) clipped to `!opaque && !hidden` (or in `glow_shader.h` using the `Map` SDF to cleanly stop beams at walls).

## 8. Bloom (Emissive-Only Dual Kawase / Jimenez Pyramid)
- **Sources:** Marius Bjørge / FrostKiwi *Dual Kawase* (`https://blog.frost.kiwi/dual-kawase/` — blog/SIGGRAPH algorithm, clean-room free; CC0 Godot ports exist `[verify per-page]`); Jorge Jimenez *Call of Duty: AW* (`https://www.iryoku.com/next-generation-post-processing-in-call-of-duty-advanced-warfare/` — SIGGRAPH slides, clean-room free).
- **Idea:** Wide soft halos around magma lakes, fires, and torches without reading DF's backbuffer: render `dflight`'s *own* emissive glow pass into a half-res offscreen RT, run 2–3 **Dual Kawase** downsample (5-tap) + upsample (8-tap) passes (faster than Gaussian, immune to firefly aliasing with Jimenez Karis-average weights on pass 1), and additively composite over DF.
- **Gain / Cost / Effort:** Med-High visual richness on magma/torches / 0.3–0.6 ms GPU / ~300 LOC.
- **Mapping:** Currently `glow_d3d9.cpp:3-5` avoids `D3DPOOL_DEFAULT` render targets so `IDirect3DDevice9::Reset` is never blocked. Implementing GPU bloom on classic D3D9 requires releasing/recreating the RT pair around device reset (or supporting D3D9Ex + Linux OpenGL FBOs); on `glow_sdl.cpp`, a cheap 1/4-res Ivan Kutskir MIT box blur on the streaming glow buffer gives matching soft bloom on CPU.

## 9. 2D Water Shaders (Depth, Caustics, Ripples, Reflections)
- **Sources:** `FastNoiseLite` / `webgl-noise` (**MIT** — use for clean-room Voronoi/value-noise caustics); GodotShaders 2D water (`https://godotshaders.com/` — CC0/MIT `[verify specific shader page]`); Dave_Hoskins/Joltz0r *Tileable Water Caustic* (`https://www.shadertoy.com/view/MdlXz8` — **CC BY-NC-SA 3.0**: **NOT MIT-compatible — do NOT copy code**, study concept only).
- **Idea:** Split into **no-backbuffer** (high value) vs **backbuffer** (high cost):
  - *Depth & Caustics (no backbuffer):* Read DF tile liquid depth (`1..7`) on core thread. Multiply shallow→deep water with Beer-Lambert-like cyan→deep-teal tint; overlay two oppositely-scrolling cellular/sine caustic sheets (pre-baked looping texture or `ps_3_0` noise) masked to water tiles and scaled by local light.
  - *Specular Ripples:* Highlight scrolling wave crests toward sun/torch directions additively.
  - *Refraction / Flipped Reflections:* Requires copying DF's backbuffer (`StretchRect` / `glCopyTexSubImage2D`), distorting UVs by ripple normals, and vertically flipping tiles above shorelines. High cost/complexity; skip for CPU fallback.
- **Gain / Cost / Effort:** High on rivers/aquifers / 0.4–0.8 ms GPU + minor core-thread depth read / ~400 LOC.
- **Mapping:** Extend `light::Cell` with `uint8_t water_depth` (0–7) and pack a water mask texture alongside `glow::Scene::texels` (all 4 channels of `Map` are currently full). Render caustics/ripples in a lightweight second `ps_3_0` pass (or tiled SDL2 looping animation for CPU fallback).

## 10. Colour Grading / 2D Strip LUTs & Filmic Tone Mapping
- **Sources:** *GPU Gems 2 Ch. 24* (`https://developer.nvidia.com/gpugems/gpugems2/part-iii-high-quality-rendering/chapter-24-using-lookup-tables-accelerate-color` — book copyright, standard 2D-strip math clean-room free); Krzysztof Narkowicz *ACES Filmic Tone Mapping* (`https://knarkowicz.wordpress.com/2016/01/06/aces-filmic-tone-mapping-curve/` — **CC0 / MIT**, verified in search, MIT/zlib-compatible).
- **Idea:**
  - *Immediate zero-cost win:* Replace `1.0 - exp(-1.7 * total)` in `glow_shader.h:227` (and `glow_sdl.cpp` `ExpLut`) with Narkowicz's ACES polynomial so overlapping torches/magma roll off smoothly without washing out warm hues.
  - *Full-screen 2D Strip LUT:* Pack a `16³` (`256×16`) or `32³` (`1024×32`) LUT as a horizontal strip; sample twice (`floor`/`ceil` of Blue) with half-texel offsets (`0.5 / dim`) and `lerp` in `ps_3_0` (2 `tex2D` ops) to grade seasons, biomes, or Purkinje night vision.
- **Gain / Cost / Effort:** Medium (easy to over-grade pixel art) / ~0.2 ms GPU (impractical on pure CPU at 1080p) / ~350 LOC for backbuffer capture + `Reset` hook + GL path.
- **Mapping:** Because a LUT transforms *existing* DF pixels rather than multiplying/adding over them, it requires copying the backbuffer inside `clip` (strictly excluding DF UI!). Defer full-screen LUTs until a shared post-process backbuffer capture exists (which would simultaneously enable full-scene bloom and water refraction/reflections).

---

## Cross-Cutting Pipeline Recommendation
1. **Zero-backbuffer first (Ranks 1–7):** All seven top-ranked upgrades require **no backbuffer readback**, **no D3D9 `Reset` hook**, and work across Windows D3D9, Linux OpenGL, and SDL2 CPU fallback (using `sky.h`, `sun_shadow.h`, `glow_d3d9.cpp`, and a shared `SDL_RenderGeometry` particle/weather/shaft batcher).
2. **Optional Post-Process Layer later (Ranks 8–10):** If adding an offscreen RT + `IDirect3DDevice9::Reset` management (and Linux OpenGL FBO parity), build it **once** to unlock Dual Kawase bloom, water refraction/reflections, and 2D strip LUT colour grading together.
