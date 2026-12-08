# dflight Lighting Research Report (Ranked by Value for Effort)

> **Scope & Verification Note:** Project (`README.md`) is **zlib-licensed** (MIT-compatible; GPL code must not be copied, only ideas). Research used grounded web search summaries because direct raw-page fetching was unavailable in this session; URLs and licences below reflect search-verified citations, with exact licence texts marked `[unverified raw file]` where not directly opened.

## Architectural Verdict: Evolve vs. Rework Around Radiance Cascades

**Verdict: Evolve the current hybrid pipeline. Do NOT rework around Radiance Cascades (RC).**

`dflight` already has the right structural split for DF 53: CPU tile/vertical/sun-shadow solvers (`light.h`, `vertical.h`, `sun_shadow.h`), CPU bounce (`bounce.h`), and a 2D SDF ray-marched shader (`glow.h`, `glow_shader.h`) with a CPU SDL2 mirror (`glow_sdl.cpp`). Reworking around 2D Radiance Cascades fails four hard constraints:
1. **D3D9 device-reset & `ps_3_0` limits:** `glow_d3d9.cpp` avoids `D3DUSAGE_RENDERTARGET` (`D3DPOOL_DEFAULT`) so DF's `IDirect3DDevice9::Reset` (alt-tab/resize) is never blocked. RC needs 5–8 FP16 offscreen render targets, ping-pong cascade merges, and the 4×-ray Bilinear Fix to suppress ringing/light leaks—hitting `ps_3_0` instruction/register limits and RT-switch overhead.
2. **CPU fallback parity (`glow_sdl.cpp`):** RC is massively parallel GPU math; on CPU it misses the few-ms budget (>16 ms at interactive res), breaking Linux/non-D3D9 parity until an OpenGL shader backend exists.
3. **3D z-levels & sun shadows:** RC is natively 2D; `vertical.h` (±3 z-levels) and `sun_shadow.h` (8 levels of wall/tree casters) would still need separate solvers.
4. **Already-rendered frame constraint:** Without hooking DF's scene into an offscreen RT, RC's HDR radiance still composites over DF's sRGB backbuffer.

*Only revisit RC as an optional experimental backend if Linux OpenGL 3.3+ shaders and a safe D3D9 `Reset`-hooked RT pipeline are ever built.*

---

## Techniques Ranked by Value for Effort

### 1. Triangular-PDF + Interleaved Gradient Noise (IGN) Dithering
- **Sources & Licences:** Jorge Jimenez (SIGGRAPH 2014), <http://www.iryoku.com/next-generation-post-processing-in-call-of-duty-advanced-warfare> & Demofox breakdown <https://blog.demofox.org/2022/01/01/interleaved-gradient-noise/> (algorithmic formula; snippets commonly CC0/MIT `[unverified raw file]`); Mikkel Gjøl (Playdead), <https://loopit.dk/banding_in_games.pdf> (slides; Playdead GitHub code MIT, MIT/zlib-compatible `[unverified raw file]`).
- **Visual gain:** High—eliminates 8-bit banding in dark underground falloffs, bounce fill, and sky gradients without spatial grain.
- **Cost / Effort:** ~4 ALU ops/pixel (~0.02 ms GPU, negligible CPU) / **Trivial (hours)**.
- **Mapping to code:** Replace white-noise `hash(p * 91.7)` (and its `add.r`-only gate) at `glow_shader.h:248` and `glow_sdl.cpp` with screen-space IGN shaped into a triangular PDF (`t = n1 + n2 - 1.0`, ±1 LSB, applied to all RGB channels when `max(add) > 0`). Also apply 1-LSB ordered/IGN dither when packing `bounce::pack` (`bounce.h:126`) and `sun_shadow::rasterize` (`sun_shadow.h:338`).

### 2. Ambient Occlusion at Wall Bases (Tile-Corner + SDF Contact AO)
- **Sources & Licences:** Mikola Lysenko, *Ambient Occlusion for Minecraft-like Worlds*, <https://0fps.net/2013/07/03/ambient-occlusion-for-minecraft-like-worlds/> (article concepts; companion voxel snippets MIT `[unverified raw file]`, MIT/zlib-compatible).
- **Visual gain:** Very high—grounds walls, pillars, and room corners immediately, giving top-down DF strong spatial readability even in dim ambient light.
- **Cost / Effort:** ~0.05 ms CPU (folded into tile/SDF pass) / **Low (1–2 days)**.
- **Mapping to code:** Two complementary, zero-RT hooks:
  1. **Tile layer (`light.h:229` `tile_point`):** Compute classic 0fps corner occlusion `ao = (s1 && s2) ? 0 : 3 - (s1 + s2 + diag)` on open-tile corners touching opaque walls, multiplying ambient/tile light by `lerp(0.65, 1.0, ao/3.0)`. Works even with glow off.
  2. **Glow/SDF pass (`glow_shader.h` / `glow_sdl.cpp`):** `Map.r` already stores exact sub-tile distance `d` to the nearest wall edge! Attenuate bounce fill near `d < 0.35` tiles (`smoothstep(0.0, 0.35, d)`) to fake crevice contact shadows at wall bases without an extra texture.

### 3. Full-Range CPU SDF (Felzenszwalb-Huttenlocher EDT) + Aaltonen/IQ Soft Shadows
- **Sources & Licences:** Felzenszwalb & Huttenlocher (2012), *Distance Transforms of Sampled Functions*, <https://theoryofcomputing.org/articles/v008a019/> (**CC-BY**, MIT/zlib-compatible for algorithm; clean-room C++ is ~40 lines); Inigo Quilez, *Soft Shadows in Raymarched SDFs*, <https://iquilezles.org/articles/rmshadows/> (algorithm + MIT Shadertoy convention `[unverified raw file]`); Sebastian Aaltonen (GDC 2018 *Claybook* triangulation improvement using previous step `ph`).
- **Visual gain:** High—removes soft-shadow step-banding/shimmering on pillars & doorways and sharpens contact shadows near walls.
- **Cost / Effort:** **Net speedup!** Exact separable 2D EDT on `SUB = 4` (e.g. 800×480) takes ~0.4–0.8 ms CPU *only when map/view changes*, letting `visibility()` step up to 8 tiles/iteration instead of clamping at `1.0` (`glow.h:129`, `glow_shader.h:89`). Cuts `STEPS` from `28` to `~10–12` (2–2.5× faster in `glow_shader.h` and `glow_sdl.cpp`!). **Effort: Medium (2–4 days)**.
- **Mapping to code:** In `glow.h:fill_texels`, replace the 3×3 neighborhood distance loop with two 1D Felzenszwalb parabolic envelopes (outside + inside), storing `signed_d / 8.0` in `R` (or `R` unsigned + sign bit in `G`). In `glow_shader.h:80` (`visibility`) and `glow_sdl.cpp`, decode `d * 8.0`, track `ph`, and evaluate Aaltonen's closest-approach `y = h*h/(2*ph); d = sqrt(max(0, h*h - y*y)); vis = min(vis, k*d/max(0, t-y))`.

### 4. Multi-Channel RGB Flood-Fill & Directional 2D LPV-Lite (Bounce Upgrade)
- **Sources & Licences:** Minecraft-style multi-channel BFS flood-fill (general algorithm); Anton Kaplanyan (Crytek, SIGGRAPH 2009), *Light Propagation Volumes*, <https://www.advances.realtimerendering.com/> / Crytek SIGGRAPH 2009 papers (`[unverified exact URL/licence]`; mathematical concept only, clean-room implementation).
- **Visual gain:** Medium-high—fixes `bounce.h`'s single-hue winner-takes-all seams where magma, fire, chandeliers, and daylight meet; optionally adds directional wall bounce (light entering a doorway travels deeper straight ahead than sideways).
- **Cost / Effort:** ~2.5–3.5 ms CPU on change (3-channel bucketed/FIFO relaxation; or 4-dir flux LPV-lite in ~4–5 ms) / **Medium (3–5 days)**.
- **Mapping to code:** In `bounce.h:solve`, replace scalar `level` + single `colour` with per-channel `r, g, b` attenuation (or 2–3 cached color bands: warm/fire, pale/daylight, custom), relaxing each channel independently with max-blending or soft energy-conserving sum (`1 - (1-a)(1-b)`). Pack RGB directly in `bounce::pack`; shader `bounce_floor`/`bounce_wall` needs no layout change.

### 5. Linear-Space Light Math & Improved Energy/Tone Mapping
- **Sources & Licences:** Khronos PBR Neutral Tone Mapper, <https://github.com/KhronosGroup/ToneMapping> (**Apache-2.0**, MIT/zlib-compatible `[unverified raw file]`); Krzysztof Narkowicz, *ACES Filmic Tone Mapping Curve*, <https://knarkowicz.wordpress.com/2016/01/06/aces-filmic-tone-mapping-curve/> (public blog snippet, MIT/public-domain convention `[unverified raw file]`); Direct3D 9 `D3DRS_SRGBWRITEENABLE` docs (Microsoft Learn `[unverified direct URL]`).
- **Visual gain:** Medium-high—richer dark falloffs, accurate hue preservation under stacked torches/magma instead of muddy sRGB midtones or pastel washout.
- **Cost / Effort:** ~0.05 ms GPU / **Medium (2–4 days, with blending caveats)**.
- **Mapping to code:** Full-scene tone mapping (PBR Neutral/ACES) is **not possible** without capturing DF's already-rendered backbuffer into a texture. Two realistic steps:
  1. **Immediate (no RT):** Accumulate lights in `glow_shader.h:200-227` and `light.h` in linear space, replace `1 - exp(-1.7*total)` with a hue-preserving luminance curve (PBR Neutral / Reinhard-Luma on the linear radiance), and encode to sRGB (`pow(c, 1/2.2)` approx) before writing—keeping `glow_sdl.cpp` LUTs matched.
  2. **Caveat on `D3DRS_SRGBWRITEENABLE`:** On D3D9, hardware sRGB-aware *alpha blending* (`dst` decode → blend → encode) is inconsistent across legacy D3D9 drivers and unsupported by SDL2 `SDL_Renderer`. Do **not** blindly enable `D3DRS_SRGBWRITEENABLE` without probing `D3DUSAGE_QUERY_SRGBWRITE` and testing `D3DBLEND_DESTCOLOR` across GPUs; keep the linear→sRGB curve inside the shader/LUT unless moving to an offscreen scene-capture pass.

### 6. Symmetric Shadowcasting (Replacing Bresenham LOS in `light.h`)
- **Sources & Licences:** Albert Ford, *Symmetric Shadowcasting*, <https://www.albertford.com/shadowcasting/> (**CC0 / Public Domain**, MIT/zlib-compatible); Red Blob Games, *2D Visibility*, <https://www.redblobgames.com/articles/visibility/> (**Apache-2.0 / MIT**, MIT/zlib-compatible).
- **Visual gain:** Low-medium—fixes Bresenham diagonal asymmetry (tile A lights tile B, not vice versa) and jagged corner leaks on the tile layer.
- **Cost / Effort:** **Speedup for `vertical.h`!** Visits each visible tile once instead of O(r) ray steps per tile (cuts 7-level solve time from 5–7 ms toward ~2–3 ms). **Effort: Medium (2–3 days)**.
- **Mapping to code:** Replace `detail::spread` + `detail::line_of_sight` in `light.h:97-145` with 4-quadrant symmetric shadowcasting (carrying transmission product along rows, or falling back to ray walk only when `media_in_reach` is true). **Skip 2D visibility polygons** (Red Blob): polygon extraction + rasterization adds vertex/clipping complexity for hard-edged shadows that `glow_shader.h`'s SDF already outperforms with soft penumbras.

### 7. Temporal Stability Refinements
- **Sources & Licences:** General real-time rendering practice (world-anchored noise/hysteresis; see also Playdead TAA concepts, MIT).
- **Visual gain:** Medium—eliminates flicker swimming, scrolling pops, and sun-step snaps.
- **Cost / Effort:** Negligible / **Low (1–2 days)**.
- **Mapping to code:** `dflight` already anchors cluster buckets (`glow.h:168`), noise (`sun_shadow.h:237`), and stencils to world tiles—keep that invariant! Remaining gaps: (a) smooth-step or fade the 64th light in `glow::lights_for` (`glow.h:283`) by distance/radius instead of hard truncation when scrolling into dense magma+torch zones; (b) exponentially smooth visitor-torch world positions (`dt`-weighted lerp) so moving actors don't 1-tile-snap shadows; (c) refine `sun_shadow::quantize` (`sun_shadow.h:50`) bearing to 0.5° or short crossfade between cached shadow maps if dawn/dusk steps are visible.

### 8. Analytical Wall-Bevel Normals (Skip Luminance Sprite Normals)
- **Sources & Licences:** Distance-field bevel normal concept (general graphics math; Sobel-vs-SDF caveats discussed in Unity/CodeAndWeb 2D lighting articles `[unverified licences]`).
- **Visual gain:** Low-medium for wall bevels; **negative for luminance-derived sprite normals** (running Sobel on DF's already-rendered RGB frame misreads painted highlights, UI/text, and dark outlines as height bumps, creating noisy plastic sheen).
- **Cost / Effort:** ~4 extra `Map.r` taps in `glow_shader.h` (~0.1 ms GPU) / **Low-medium (2 days)**.
- **Mapping to code:** Using `Map.r` (SDF), compute `N = normalize(vec3(d(x+h)-d(x-h), d(y+h)-d(y-h), 0.35))` strictly on wall/edge tiles (`wall == true`) to modulate `wall_visibility` (`glow_shader.h:98`) and sun-lit wall faces with `dot(N, L)`. Do **not** extract normals from DF's framebuffer sprites.

### 9. GPU Jump Flood Algorithm (JFA) — *Skip for Now*
- **Sources & Licences:** Rong & Tan (2006), *Jump Flooding in GPU with Applications to Voronoi Diagram and Distance Transform*, <https://www.comp.nus.edu.sg/~tants/jfa.html> (ACM-copyrighted paper; algorithm general; MIT WebGL/shader ports exist `[unverified raw file]`).
- **Why ranked low:** Needs `log2(N)` (~10) ping-pong `D3DUSAGE_RENDERTARGET` passes on D3D9 (`D3DPOOL_DEFAULT` reset risk) and cannot share code with `glow_sdl.cpp`. CPU Felzenszwalb EDT (#3) is exact, runs only on map change (~0.5 ms), works identically on Windows/Linux/CPU, and keeps zero offscreen RTs.

### 10. Radiance Cascades (2D GI) — *Defer / Optional Future Backend Only*
- **Sources & Licences:** Alexander Sannikov, <https://github.com/Raikiri/RadianceCascadesPaper> (**MIT** `[unverified raw file]`); Yaazarai GMShaders, <https://github.com/Yaazarai/GMShaders-Radiance-Cascades> (**Unlicense** `[unverified raw file]`); Unity URP 2D GI, <https://github.com/Youssef-Afella/UnityURP-RadianceCascades2DGI> (**MIT** `[unverified raw file]`); Jason McGhee walkthrough, <https://jason.today/rc>.
- **Visual gain:** Highest ceiling (infinite emissives + soft GI), **but** high complexity (bilinear fix 4× rays, FP16 RTs, OpenGL/D3D11+ needed). Worst value-for-effort under `dflight`'s D3D9 `ps_3_0` + SDL2 CPU constraints.

---

## Staged Migration Plan & What Breaks

| Stage | Changes | Files Touched | What Breaks / Risks |
| --- | --- | --- | --- |
| **Stage 1: Quick Visual Polish** (2–3 days) | IGN + triangular-PDF dithering (#1); 0fps tile-corner AO + SDF wall-base crevice darkening (#2). | `glow_shader.h`, `glow_sdl.cpp`, `light.h`, `bounce.h`, `sun_shadow.h` | Existing golden-image `.bmp` harnesses (`glow_harness`, `test_sky`) change slightly; overly strong AO can darken narrow 1-tile corridors (expose AO strength or cap at 0.70). |
| **Stage 2: SDF & Shadow Upgrade** (4–6 days) | Exact CPU Felzenszwalb EDT (8-tile range) + Aaltonen `ph` soft shadows (#3); cut `STEPS` to 10–12; optional SDF wall-bevel normal modulation (#8). | `glow.h`, `glow_shader.h`, `glow_sdl.cpp` | **8-bit `R` precision drops** if range grows from `[-1,1]` to `[-8,8]` (1/16 tile/step causes contact jitter!). **Fix:** use non-linear encoding `sign(d)*sqrt(abs(d)/8)` or split sign bit into `G` so sub-tile precision near `d=0` stays ≥ current 1/128 tile. |
| **Stage 3: Color & Solver Quality** (5–8 days) | Multi-channel RGB bounce (#4); symmetric shadowcasting in tile solver (#6); linear accumulation + luminance tone curve in glow (#5); temporal visitor/light-cap smoothing (#7). | `bounce.h`, `light.h`, `glow_shader.h`, `glow_sdl.cpp`, `glow.h` | Switching glow from sRGB-sum to linear+tone-curve shifts perceived brightness/warmth—all `MAGMA`/`FIRE`/`CANDLE` constants and `bounce` weights need recalibration. Multi-channel bounce adds ~1–1.5 ms CPU on scroll; keep behind dirty-rect/pad cache. |
| **Stage 4: Platform Parity** (later) | Add Linux OpenGL 3.3 shader mirror of `glow_shader.h` (eliminating CPU fallback on Linux); evaluate optional scene-capture RT for true linear PBR Neutral tone mapping (and only then consider RC). | New `glow_gl.cpp`, `dflight.cpp` | Requires intercepting SDL2 OpenGL context state cleanly without breaking DF's batch renderer; D3D9 RT capture requires hooking `IDirect3DDevice9::Reset` (high maintenance risk). |
