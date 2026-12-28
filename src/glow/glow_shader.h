// df-lighting: HLSL for the glow pass (vs_3_0 + ps_3_0), compiled at run time.
#pragma once

namespace glow {

// Positions arrive in render-target pixels; the half pixel is Direct3D 9's
// offset between pixel centres and texel centres.
constexpr const char *SHADER_SOURCE = R"hlsl(
float4 Target : register(c0); // xy = render target size

struct Vertex {
    float4 pos : POSITION;
    float2 tile : TEXCOORD0;
};

Vertex vs_main(float2 pos : POSITION, float2 tile : TEXCOORD0) {
    Vertex o;
    o.pos = float4((pos.x - 0.5) / Target.x * 2.0 - 1.0,
                   1.0 - (pos.y - 0.5) / Target.y * 2.0, 0.0, 1.0);
    o.tile = tile;
    return o;
}

sampler2D Map : register(s0);    // see glow::Scene
// Per light, x, y, radius, intensity; MAX_LIGHTS texels further on, its colour.
sampler2D Lights : register(s1);

sampler2D Bounce : register(s2); // one texel per tile, see bounce::pack

float4 MapInfo : register(c0);   // xy = size in tiles, zw = 1 / texture size
float4 Scene : register(c1);     // x = light count, y = seconds, zw = world origin
// x = strength (0: off), yz = 1 / texture size, w = 1 in the brightening pass
float4 BounceInfo : register(c2);
// x = row of Lights, y = medium present, z = outdoor glow multiplier, w = glass in reach
float4 LightRow : register(c3);

static const int MAX_LIGHTS = 64;
static const int STEPS = 28;
static const float SUB = 4.0;
static const float SOURCE = 0.5; // light source radius in tiles: penumbra width
static const float TONE_SCALE = 0.8771; // see glow::tone
static const float CREVICE_REACH = 0.35; // see glow::crevice
static const float CREVICE_LEVEL = 0.6;
static const float FILL_DITHER = 4.0;

float4 fetch(float2 p) { return tex2Dlod(Map, float4(p * SUB * MapInfo.zw, 0, 0)); }

float3 pane_filter(float2 p) {
    float3 loss = float3(fetch(p + float2(0.125, 0.375)).b,
                         fetch(p + 0.375).b, fetch(p + float2(0.625, 0.375)).b);
    return 1 - fmod(floor(loss * 255 + 0.5), 64) / 63;
}

float medium(float2 from, float2 to, inout float3 tint) {
    float2 delta = abs(to - from);
    float2 dir = sign(to - from);
    float err = delta.x - delta.y;
    float factor = 1.0;
    [loop] for (int i = 0; i < (LightRow.w > 0 ? 18 : 12); ++i) {
        float4 cell = fetch(from + float2(0.875, 0.375));
        float packed = floor(cell.g * 255.0 + 0.5);
        if (LightRow.w > 0 && fmod(floor(cell.b * 255 + 0.5), 64) == 1)
            tint *= pane_filter(from);
        factor *= fmod(packed, 64.0) / 63.0;
        if (all(from == to) || factor <= 0.002)
            break;
        float e2 = 2.0 * err;
        if (e2 >= -delta.y) {
            err -= delta.y;
            from.x += dir.x;
        }
        if (e2 <= delta.x) {
            err += delta.x;
            from.y += dir.y;
        }
    }
    return factor;
}

float hash(float2 p) { return frac(sin(dot(p, float2(12.9898, 78.233))) * 43758.5453); }

float noise(float2 p) {
    float2 i = floor(p), f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(hash(i), hash(i + float2(1, 0)), f.x),
                lerp(hash(i + float2(0, 1)), hash(i + float2(1, 1)), f.x), f.y);
}

// ACES filmic fit by Krzysztof Narkowicz (CC0), as glow::tone.
float tone(float total) {
    float x = total * TONE_SCALE;
    return saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
}

// As glow::dither.
float dither(float2 pixel) {
    float v = 2.0 * frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715)))) - 1.0;
    return (v < 0.0 ? -1.0 : 1.0) * (1.0 - sqrt(saturate(1.0 - abs(v))));
}

// As glow::crevice.
float crevice(float d) { return lerp(CREVICE_LEVEL, 1.0, smoothstep(0.0, CREVICE_REACH, d)); }

// 1 = the light at distance len along dir is fully visible from p.
float visibility(float2 p, float2 dir, float len, float start) {
    float vis = 1.0;
    float t = start;
    [loop] for (int i = 0; i < STEPS; ++i) {
        if (t >= len || vis <= 0.01)
            break;
        float d = fetch(p + dir * t).r * 2.0 - 1.0;
        float cone = 0.04 + SOURCE * t / len;
        vis = min(vis, saturate((d + cone) / (2.0 * cone)));
        t += clamp(d, 0.12, 1.0);
    }
    return vis * vis * (3.0 - 2.0 * vis);
}

bool open_at(float2 p) { return fetch(p).r > 0.5; }

// Walls are lit on the faces that border open space, fading to nothing before
// the far side.
float wall_visibility(float2 p, float2 tile, float2 light) {
    float2 toward = step(0.0, light - (tile + 0.5)) * 2.0 - 1.0;
    float2 inside = clamp(p - tile, 0.04, 0.96);
    float2 u = p - tile;
    float best = 0.0;
    [loop] for (int face = 0; face < 3; ++face) {
        // The two faces turned to the light, then the corner between them.
        float2 side = face == 0 ? float2(toward.x, 0) : face == 1 ? float2(0, toward.y) : toward;
        bool corner = face == 2;
        if ((!corner || best == 0.0) && open_at(tile + 0.5 + side)) {
            float2 q = tile + inside;
            float2 depth = float2(0, 0); // from the face or corner lit
            if (face != 1) {
                q.x = tile.x + 0.5 + 0.6 * side.x;
                depth.x = side.x > 0.0 ? 1.0 - u.x : u.x;
            }
            if (face != 0) {
                q.y = tile.y + 0.5 + 0.6 * side.y;
                depth.y = side.y > 0.0 ? 1.0 - u.y : u.y;
            }
            float2 to = light - q;
            float len = max(length(to), 0.001);
            best = max(best, visibility(q, to / len, len, 0.0) *
                             (1.0 - smoothstep(0.1, 0.8, length(depth))));
        }
    }
    return best;
}

// rgb = bounce light of a tile, a = 1 if the tile is open.
float4 bounce_tile(float2 tile) {
    return tex2Dlod(Bounce, float4((tile + 0.5) * BounceInfo.yz, 0, 0));
}

// Bilinear between tile centres, using only open tiles that connect to this one
// without passing through a wall or between two walls.
float3 bounce_floor(float2 p, float2 tile) {
    float2 off = p - tile - 0.5;
    float2 side = step(0.0, off) * 2.0 - 1.0;
    float2 f = abs(off);
    float4 here = bounce_tile(tile);
    float4 x = bounce_tile(tile + float2(side.x, 0));
    float4 y = bounce_tile(tile + float2(0, side.y));
    float4 d = bounce_tile(tile + side);
    float wh = (1.0 - f.x) * (1.0 - f.y) * here.a;
    float wx = f.x * (1.0 - f.y) * x.a;
    float wy = (1.0 - f.x) * f.y * y.a;
    float wd = f.x * f.y * d.a * max(x.a, y.a);
    return (here.rgb * wh + x.rgb * wx + y.rgb * wy + d.rgb * wd) /
           max(wh + wx + wy + wd, 0.0001);
}

// A wall shows the bounce of the open tile it faces, fading out before the
// middle of the wall, so nothing reaches the far side.
float3 bounce_wall(float2 p, float2 tile) {
    float2 off = p - tile - 0.5;
    float2 side = step(0.0, off) * 2.0 - 1.0;
    float2 reach = saturate(abs(off) * 2.0); // 1 at the face, 0 at the middle
    float4 x = bounce_tile(tile + float2(side.x, 0));
    float4 y = bounce_tile(tile + float2(0, side.y));
    float4 d = bounce_tile(tile + side);
    float3 best = max(x.rgb * x.a * reach.x, y.rgb * y.a * reach.y);
    // The inside corner of a room faces it only diagonally.
    float corner = d.a * (1.0 - x.a) * (1.0 - y.a) * min(reach.x, reach.y);
    return max(best, d.rgb * corner) * 0.8;
}

// Bounce light at p: its colour times how strongly it shows.
float3 bounce_light(float2 p, float2 tile, bool wall) {
    float3 b;
    if (wall)
        b = bounce_wall(p, tile);
    else
        b = bounce_floor(p, tile);
    float peak = max(b.r, max(b.g, b.b));
    if (peak <= 0.0)
        return float3(0, 0, 0);
    // The power lifts the faint far end.
    float3 fill = b / peak * saturate(pow(peak, 0.7) * BounceInfo.x);
    if (!wall)
        fill *= crevice(fetch(p).r * 2.0 - 1.0);
    return fill;
}

float4 ps_main(float2 p : TEXCOORD0, float2 pixel : VPOS) : COLOR0 {
    if (any(p < 0.0) || any(p >= MapInfo.xy))
        return float4(0, 0, 0, 0);
    float4 flags = fetch((floor(p * SUB) + 0.5) / SUB);
    float packed = floor(flags.g * 255.0 + 0.5);
    if (packed >= 128.0) // undiscovered: reveal nothing
        return float4(0, 0, 0, 0);
    bool sky = packed >= 64.0;
    bool wall = flags.b > 0.75;
    float2 tile = floor(p);
    // Daylit tiles need no fill light.
    float3 fill = float3(0, 0, 0);
    if (BounceInfo.x > 0.0 && !sky)
        fill = bounce_light(p, tile, wall);
    // Drawn first, as dst * (1 + this): it brings out the dark map art, which
    // adding light alone would only wash over.
    if (BounceInfo.w > 0.0) {
        // The result is rounded once here and once with the light added below, so
        // it needs a dither of its own. It is scaled by the dark map underneath:
        // FILL_DITHER makes it one colour step at a level of 64. Never more than
        // the fill, so that it adds nothing where there is none.
        float peak = max(fill.r, max(fill.g, fill.b));
        return float4(fill + dither(pixel + 31.0) * min(FILL_DITHER / 255.0, peak), 1.0);
    }

    float3 color = float3(0, 0, 0);
    float total = 0.0;
    [loop] for (int i = 0; i < MAX_LIGHTS; ++i) {
        if (i >= Scene.x)
            break;
        float4 l = tex2Dlod(Lights, float4((i + 0.5) / (2 * MAX_LIGHTS), LightRow.x, 0, 0));
        float len = max(length(l.xy - p), 0.001);
        float fall = saturate(1.0 - len / l.z);
        float strength = fall * fall * l.w;
        // Nested "if" rather than "continue": fxc turned an early continue
        // here into skipping the remaining lights as well.
        if (strength > 0.002) {
            // Shadows are cast from near the middle of the light's tile: a wall
            // torch sits close to its wall, which would otherwise shade it.
            float2 source = floor(l.xy) + clamp(frac(l.xy), 0.4, 0.6);
            float2 to = source - p;
            float far = max(length(to), 0.001);
            if (wall)
                strength *= wall_visibility(p, tile, source);
            else
                strength *= visibility(p, to / far, far, 0.03);
            float3 tint = 1;
            if (LightRow.y > 0.0 && strength > 0.002)
                strength *= medium(floor(source), tile, tint);
            color += tex2Dlod(Lights, float4((i + MAX_LIGHTS + 0.5) / (2 * MAX_LIGHTS),
                                              LightRow.x, 0, 0)).rgb * strength * tint;
            total += strength;
        }
    }

    // Overlapping lights saturate softly instead of clipping to white.
    float3 add = color / max(total, 0.0001) * 0.55 * tone(total);
    if (wall)
        add *= 0.85;

    add += fill * 0.11;

    // Magma and fire shine by themselves, with slowly moving hot spots.
    float shine = tex2Dlod(Map, float4(p * SUB * MapInfo.zw, 0, 0)).a;
    if (shine > 0.0) {
        float2 world = p + Scene.zw;
        bool fire = flags.b > 0.25 && !wall;
        float speed = fire ? 3.0 : 0.7;
        float n = noise(world * 1.7 + float2(0.6, 0.35) * Scene.y * speed) * 0.6 +
                  noise(world * 3.9 - float2(0.3, 0.8) * Scene.y * speed) * 0.4;
        float3 hot = fire ? float3(0.50, 0.34, 0.12) : float3(0.46, 0.22, 0.05);
        if (LightRow.w > 0 && !wall)
            hot *= pane_filter(tile);
        add += hot * shine * (0.45 + 1.1 * n * n);
    }

    if (sky)
        add *= LightRow.z;
    // Dither away banding in the long falloff.
    add += dither(pixel) / 255.0 * step(0.002, max(add.r, max(add.g, add.b)));
    return float4(saturate(add), 1.0);
}
)hlsl";

} // namespace glow
