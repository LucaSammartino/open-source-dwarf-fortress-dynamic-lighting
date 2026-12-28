// Offscreen check of the glow pass on a real Direct3D 9 device: compiles the
// shaders, draws a made-up room, checks pixels and state restoration, writes
// glow.bmp, and survives a device Reset. Not part of the plugin.
#define NOMINMAX
#include <windows.h>
#include <d3d9.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "bounce.h"
#include "fixtures.h"
#include "glow_d3d9.h"

static int bad = 0;
#define CHECK(x) \
    do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++bad; } } while (0)

int main() {
    std::string error;
    if (!glow::compile(error)) {
        std::printf("compile: %s\n", error.c_str());
        return 1;
    }
    std::printf("shaders compiled (vs_3_0, ps_3_0)\n");

    // # wall, ? hidden, M magma, F fire, H hidden magma, s sky floor, . floor
    const char *rows[] = {
        "????????????????????????",
        "?######################?",
        "?#.........#..........#?",
        "?#.........#.....#....#?",
        "?#..MMM....#..........#?",
        "?#.MMMMM...#.....F....#?",
        "?#..MMM...............#?",
        "?#.........#.....#....#?",
        "?#...#.....#..........#?",
        "?#.........#######.####?",
        "?#.........#HHHH#sssss#?",
        "?######################?",
        "????????????????????????",
    };
    const int w = 24, h = 13, px = 40, W = w * px, H = h * px;
    std::vector<light::Cell> cells(w * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            light::Cell &c = cells[y * w + x];
            const char k = rows[y][x];
            c.opaque = k == '#';
            c.hidden = k == '?' || k == 'H';
            c.sky = k == 's';
            if (k == 'M' || k == 'H')
                c.emitter = light::magma();
            if (k == 'F')
                c.emitter = light::fire();
        }
    glow::Scene scene = glow::build(w, h, cells, 100, 200);
    std::printf("lights: %zu\n", scene.lights.size());
    for (const glow::Light &l : scene.lights)
    {
        std::printf("light %.2f %.2f r %.2f i %.2f fire %d\n", l.x, l.y, l.radius, l.intensity,
                    l.fire);
        CHECK(!cells[static_cast<int>(l.y) * w + static_cast<int>(l.x)].hidden);
    }

    HWND window = CreateWindowA("STATIC", "glow", WS_OVERLAPPEDWINDOW, 0, 0, W, H, nullptr,
                                nullptr, nullptr, nullptr);
    IDirect3D9 *d3d = Direct3DCreate9(D3D_SDK_VERSION);
    D3DPRESENT_PARAMETERS pp{};
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.BackBufferWidth = W;
    pp.BackBufferHeight = H;
    pp.BackBufferCount = 1;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.hDeviceWindow = window;
    IDirect3DDevice9 *device = nullptr;
    IDirect3DDevice9Ex *extended = nullptr;
    const DWORD flags = D3DCREATE_HARDWARE_VERTEXPROCESSING;
    HRESULT hr = d3d && window ? d3d->CreateDevice(0, D3DDEVTYPE_HAL, window, flags, &pp, &device)
                               : E_FAIL;
    if (FAILED(hr) && window) {
        // Some drivers expose only a D3D9Ex device.
        IDirect3D9Ex *factory = nullptr;
        hr = Direct3DCreate9Ex(D3D_SDK_VERSION, &factory);
        if (SUCCEEDED(hr)) {
            pp.BackBufferFormat = D3DFMT_UNKNOWN;
            pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
            hr = factory->CreateDeviceEx(0, D3DDEVTYPE_HAL, window, flags | D3DCREATE_NOWINDOWCHANGES,
                                         &pp, nullptr, &extended);
            device = extended;
            factory->Release();
        }
    }
    if (FAILED(hr)) {
        std::printf("no D3D9 device (0x%08lx)\n", static_cast<unsigned long>(hr));
        if (d3d)
            d3d->Release();
        if (window)
            DestroyWindow(window);
        return 1;
    }
    std::printf("using %s\n", extended ? "Direct3D 9Ex" : "Direct3D 9");

    const auto render = [&](float seconds, std::vector<DWORD> &out) {
        IDirect3DSurface9 *target = nullptr, *copy = nullptr;
        device->GetRenderTarget(0, &target);
        // A dim floor, like the map under the tile lighting.
        device->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_XRGB(30, 30, 36), 1.0f, 0);
        const glow::Quad quad{0, 0, static_cast<float>(W), static_cast<float>(H), 0, 0,
                              static_cast<float>(w), static_cast<float>(h)};
        const glow::Clip clip{0, 0, W - px, H};

        // Odd state that must come back unchanged.
        device->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
        device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);

        const bool in_scene = SUCCEEDED(device->BeginScene());
        CHECK(in_scene);
        if (!glow::draw(device, scene, 100, 200, quad, clip, seconds, error, 0.5f)) {
            std::printf("draw: %s\n", error.c_str());
            ++bad;
        }
        device->EndScene();

        DWORD v = 0;
        IDirect3DPixelShader9 *ps = nullptr;
        IDirect3DVertexShader9 *vs = nullptr;
        IDirect3DBaseTexture9 *texture = nullptr;
        device->GetFVF(&v);
        CHECK(v == (D3DFVF_XYZRHW | D3DFVF_DIFFUSE));
        device->GetRenderState(D3DRS_SRCBLEND, &v);
        CHECK(v == D3DBLEND_SRCALPHA);
        device->GetRenderState(D3DRS_SCISSORTESTENABLE, &v);
        CHECK(v == FALSE);
        device->GetSamplerState(0, D3DSAMP_MAGFILTER, &v);
        CHECK(v == D3DTEXF_POINT);
        device->GetPixelShader(&ps);
        device->GetVertexShader(&vs);
        device->GetTexture(0, &texture);
        CHECK(!ps && !vs && !texture);

        device->CreateOffscreenPlainSurface(W, H, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &copy,
                                            nullptr);
        CHECK(SUCCEEDED(device->GetRenderTargetData(target, copy)));
        D3DLOCKED_RECT locked;
        copy->LockRect(&locked, nullptr, D3DLOCK_READONLY);
        out.resize(W * H);
        for (int y = 0; y < H; ++y)
            memcpy(&out[y * W], static_cast<char *>(locked.pBits) + y * locked.Pitch, W * 4);
        copy->UnlockRect();
        copy->Release();
        target->Release();
    };

    std::vector<DWORD> image, later;
    render(1.0f, image);
    const auto red = [&](float tx, float ty) {
        return static_cast<int>((image[static_cast<int>(ty * px) * W + static_cast<int>(tx * px)] >>
                                 16) & 255);
    };
    std::printf("red: magma %d, near %d, beyond wall %d, hidden %d, hidden magma %d\n",
                red(5.5f, 5.5f), red(9.5f, 5.5f), red(12.5f, 3.5f), red(0.5f, 5.5f),
                red(13.5f, 10.5f));
    CHECK(red(5.5f, 5.5f) > 150);
    CHECK(red(9.5f, 5.5f) > 60);
    CHECK(red(5.5f, 9.4f) + 8 < red(3.5f, 9.4f)); // shadow behind the pillar
    CHECK(red(17.5f, 2.5f) < red(15.5f, 2.9f));    // and behind another
    CHECK(red(0.5f, 5.5f) == 30);  // undiscovered: untouched
    CHECK(red(13.5f, 10.5f) == 30); // hidden magma reveals nothing
    CHECK(red(23.5f, 5.5f) == 30); // outside the clip rectangle

    const auto save = [&](const char *name, const std::vector<DWORD> &pixels) {
        BITMAPFILEHEADER file{};
        BITMAPINFOHEADER info{};
        file.bfType = 0x4d42;
        file.bfOffBits = sizeof(file) + sizeof(info);
        file.bfSize = file.bfOffBits + W * H * 4;
        info.biSize = sizeof(info);
        info.biWidth = W;
        info.biHeight = -H;
        info.biPlanes = 1;
        info.biBitCount = 32;
        FILE *f = nullptr;
        fopen_s(&f, name, "wb");
        fwrite(&file, sizeof(file), 1, f);
        fwrite(&info, sizeof(info), 1, f);
        fwrite(pixels.data(), 4, pixels.size(), f);
        fclose(f);
    };
    save("glow.bmp", image);

    // Our resources must not block a Reset, and must still work afterwards.
    CHECK(SUCCEEDED(extended ? extended->ResetEx(&pp, nullptr) : device->Reset(&pp)));
    render(1.4f, later);
    CHECK(later != image); // flicker

    glow::release();
    render(1.0f, later);
    CHECK(later == image); // recreated after release

    const int unfiltered_red = red(9.5f, 5.5f);
    cells[5 * w + 8].pane = light::pane(light::Frame::Window, {0, 1, 0}, false);
    scene = glow::build(w, h, cells, 100, 200);
    render(1.0f, image);
    CHECK(red(9.5f, 5.5f) + 20 < unfiltered_red);
    cells[5 * w + 8].pane = {};
    scene = glow::build(w, h, cells, 100, 200);
    render(1.0f, image);

    // A dense smoke column between the magma and a clear floor tile dims
    // that tile, while the magma on the near side stays equally bright.
    for (int y = 1; y < h - 1; ++y)
        cells[y * w + 8].transmission = 0.1f;
    const int clear_floor = red(9.5f, 5.5f), clear_magma = red(5.5f, 5.5f);
    scene = glow::build(w, h, cells, 100, 200);
    render(1.0f, image);
    CHECK(red(9.5f, 5.5f) + 20 < clear_floor);
    CHECK(red(5.5f, 5.5f) == clear_magma);

    // Reshaping the same linear data in an unchanged texture allocation
    // must update row pitch and padding in both passes.
    for (const bool fill : {false, true}) {
        scene = {};
        scene.w = 8;
        scene.h = 6;
        scene.texels.assign(48 * glow::SUB * glow::SUB, fill ? 0x00ff3f00u : 0xffff3f00u);
        if (fill)
            scene.bounce.assign(48, 0xffff0000u);
        render(1, image);
        CHECK(red(3.5f, 5.5f) > 30 && red(3.5f, 7.5f) == 30);
        std::swap(scene.w, scene.h);
        render(1, image);
        CHECK(red(3.5f, 7.5f) > 30);
    }

    // Any map: stand-in art as dark as DF's under the tile layer, then the glow.
    const auto map_shot = [&](int w2, int h2, int t, const std::vector<light::Cell> &lc,
                              float strength, const char *name) {
        const int W2 = w2 * t, H2 = h2 * t;
        const auto direct = light::solve(w2, h2, lc, light::Rgb{});
        const light::Rgb ambient = light::ambient_color(0.25f);
        const auto tile_light = [&](int x, int y) -> light::Rgb {
            if (x < 0 || y < 0 || x >= w2 || y >= h2)
                return ambient;
            const light::Rgb &d = direct[y * w2 + x];
            return {std::max(d.r, ambient.r), std::max(d.g, ambient.g), std::max(d.b, ambient.b)};
        };
        const auto rock = [&](int x, int y) {
            return x < 0 || y < 0 || x >= w2 || y >= h2 || lc[y * w2 + x].opaque;
        };

        IDirect3DSurface9 *art = nullptr, *target = nullptr;
        device->CreateOffscreenPlainSurface(W2, H2, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &art,
                                            nullptr);
        D3DLOCKED_RECT locked;
        art->LockRect(&locked, nullptr, 0);
        for (int y = 0; y < H2; ++y)
            for (int x = 0; x < W2; ++x) {
                const int tx = x / t, ty = y / t, u = x % t, v = y % t;
                const int noise = ((x / 3) * 37 + (y / 3) * 91 + (x / 3) * (y / 3)) % 17 - 8;
                float r = 108.0f + noise, g = 106.0f + noise, b = 104.0f + noise;
                if (rock(tx, ty)) {
                    // Near black, with a thin rocky edge on the open side.
                    const int e = t / 4;
                    const bool edge = (!rock(tx - 1, ty) && u < e) ||
                                      (!rock(tx + 1, ty) && u >= t - e) ||
                                      (!rock(tx, ty - 1) && v < e) ||
                                      (!rock(tx, ty + 1) && v >= t - e);
                    r = edge ? 80.0f + 3 * noise : 46.0f;
                    g = edge ? 72.0f + 3 * noise : 41.0f;
                    b = edge ? 74.0f + 3 * noise : 52.0f;
                }
#ifdef OLD_TILE_LAYER
                const float fx = static_cast<float>(u) / t, fy = static_cast<float>(v) / t;
                light::Rgb m;
                for (int k = 0; k < 4; ++k) {
                    const int cx = tx + (k & 1), cy = ty + (k >> 1);
                    const float f = ((k & 1) ? fx : 1 - fx) * ((k >> 1) ? fy : 1 - fy) * 0.25f;
                    for (const light::Rgb &c : {tile_light(cx - 1, cy - 1), tile_light(cx, cy - 1),
                                                tile_light(cx - 1, cy), tile_light(cx, cy)}) {
                        m.r += c.r * f;
                        m.g += c.g * f;
                        m.b += c.b * f;
                    }
                }
#else
                const auto wall = [&](int cx, int cy) {
                    return cx >= 0 && cy >= 0 && cx < w2 && cy < h2 && lc[cy * w2 + cx].opaque &&
                           !lc[cy * w2 + cx].hidden;
                };
                const bool shaded = !rock(tx, ty) && !lc[ty * w2 + tx].sky;
                const bool split = rock(tx, ty) || shaded;
                const int n = split ? 2 : 1, step = split ? 1 : 2;
                const float gx = static_cast<float>(u * n) / t, gy = static_cast<float>(v * n) / t;
                const int ix = static_cast<int>(gx), iy = static_cast<int>(gy);
                light::Rgb m;
                for (int k = 0; k < 4; ++k) {
                    const int hx = 2 * tx + (ix + (k & 1)) * step;
                    const int hy = 2 * ty + (iy + (k >> 1)) * step;
                    const light::Rgb c = light::scaled(
                        light::tile_point(hx, hy, tile_light, rock, ambient),
                        shaded ? light::contact_shade(hx, hy, wall) : 1.0f);
                    const float f = ((k & 1) ? gx - ix : 1 - (gx - ix)) *
                                    ((k >> 1) ? gy - iy : 1 - (gy - iy));
                    m.r += c.r * f;
                    m.g += c.g * f;
                    m.b += c.b * f;
                }
#endif
                reinterpret_cast<DWORD *>(static_cast<char *>(locked.pBits) + y * locked.Pitch)[x] =
                    D3DCOLOR_XRGB(static_cast<int>(r * m.r), static_cast<int>(g * m.g),
                                  static_cast<int>(b * m.b));
            }
        art->UnlockRect();

        glow::Scene ls = glow::build(w2, h2, lc, 0, 0);
#ifdef OLD_BOUNCE
        const auto field = bounce::solve(w2, h2, lc, direct);
#else
        const auto field = bounce::solve(w2, h2, lc, direct, bounce::reach(strength));
#endif
        ls.bounce = bounce::pack(w2, lc, field, 0, 0, w2, h2);
        device->GetRenderTarget(0, &target);
        device->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1.0f, 0);
        CHECK(SUCCEEDED(device->UpdateSurface(art, nullptr, target, nullptr)));
        const glow::Quad quad{0, 0, static_cast<float>(W2), static_cast<float>(H2), 0, 0,
                              static_cast<float>(w2), static_cast<float>(h2)};
        device->BeginScene();
        CHECK(glow::draw(device, ls, 0, 0, quad, glow::Clip{0, 0, W2, H2}, 1.0f, error,
                         strength));
        device->EndScene();
        IDirect3DSurface9 *copy = nullptr;
        device->CreateOffscreenPlainSurface(W, H, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &copy,
                                            nullptr);
        CHECK(SUCCEEDED(device->GetRenderTargetData(target, copy)));
        D3DLOCKED_RECT l;
        copy->LockRect(&l, nullptr, D3DLOCK_READONLY);
        std::vector<DWORD> out(W * H);
        for (int y = 0; y < H; ++y)
            memcpy(&out[y * W], static_cast<char *>(l.pBits) + y * l.Pitch, W * 4);
        copy->UnlockRect();
        copy->Release();
        target->Release();
        save(name, out);
        art->Release();
        return out;
    };
    // Mean red over a tile, to even out the art.
    const auto tile_mean = [&](const std::vector<DWORD> &im, int t, int tx, int ty) {
        int sum = 0;
        for (int y = 0; y < t; ++y)
            for (int x = 0; x < t; ++x)
                sum += (im[(ty * t + y) * W + tx * t + x] >> 16) & 255;
        return sum / (t * t);
    };

    // The corridor seen in game: 2x2 magma at the west end, two wide, a bend
    // 19 tiles away, up, then a side room; discovered rock all around. Also a
    // sealed room.
    {
        const int w2 = 36, h2 = 20, t = 24;
        std::vector<light::Cell> lc(w2 * h2);
        for (light::Cell &c : lc)
            c.opaque = true;
        const auto dig = [&](int x0, int y0, int x1, int y1) {
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x)
                    lc[y * w2 + x].opaque = false;
        };
        dig(2, 14, 22, 15);
        dig(21, 4, 22, 13);
        dig(21, 4, 34, 7);
        dig(2, 4, 9, 9); // sealed
        for (int y = 14; y <= 15; ++y)
            for (int x = 2; x <= 3; ++x)
                lc[y * w2 + x].emitter = light::magma();
        const auto off = map_shot(w2, h2, t, lc, 0.0f, "bounce_off.bmp");
        const auto on = map_shot(w2, h2, t, lc, 0.5f, "bounce_on.bmp");
        const auto most = map_shot(w2, h2, t, lc, 1.0f, "bounce_max.bmp");

        const auto red_at = [&](const std::vector<DWORD> &im, float x, float y) {
            return static_cast<int>(
                (im[static_cast<int>(y * t) * W + static_cast<int>(x * t)] >> 16) & 255);
        };
        const auto mean = [&](const std::vector<DWORD> &im, int tx, int ty) {
            return tile_mean(im, t, tx, ty);
        };
        std::printf("floor red off/50/100: 8 tiles %d/%d/%d, bend %d/%d/%d, up the leg %d/%d/%d, "
                    "side room %d/%d/%d, sealed %d/%d/%d\n",
                    mean(off, 10, 14), mean(on, 10, 14), mean(most, 10, 14), mean(off, 21, 14),
                    mean(on, 21, 14), mean(most, 21, 14), mean(off, 21, 9), mean(on, 21, 9),
                    mean(most, 21, 9), mean(off, 28, 5), mean(on, 28, 5), mean(most, 28, 5),
                    mean(off, 5, 6), mean(on, 5, 6), mean(most, 5, 6));
        // The rock around the magma: far sides of the wall tiles, and beyond.
        const int plain = red_at(off, 30.5f, 18.5f);
        const float far_side[][2] = {{1.05f, 14.5f}, {1.05f, 15.5f}, {2.5f, 16.95f},
                                     {3.5f, 13.05f}, {1.05f, 16.95f}, {0.9f, 14.5f},
                                     {2.5f, 17.1f},  {1.3f, 16.7f}};
        int box = 0;
        for (const auto &q : far_side)
            box = std::max(box, red_at(off, q[0], q[1]) - plain);
        // Largest jump between neighbouring pixels across the rock west of the magma.
        int jump = 0;
        for (int x = 2; x < 2 * t - t / 4; ++x)
            jump = std::max(jump, std::abs(red_at(off, (x + 0.5f) / t, 14.5f) -
                                           red_at(off, (x - 0.5f) / t, 14.5f)));
        std::printf("rock around magma: far side red above plain rock %d, largest step %d\n", box,
                    jump);
#ifndef OLD_BOUNCE
        CHECK(mean(on, 21, 14) >= mean(off, 21, 14) + 15); // the bend reads
        CHECK(mean(on, 21, 9) >= mean(off, 21, 9) + 5);    // and some of the leg
        CHECK(mean(most, 28, 5) >= mean(on, 28, 5) + 5);   // 100 reaches further
        CHECK(mean(on, 21, 14) < mean(on, 10, 14));        // direct stays brighter
        // The bounce brightens the corridor less beside its wall than along its
        // middle, compared with the same art without bounce light.
        const auto lift = [&](int row) {
            int with = 0, without = 0;
            for (int x = 11 * t; x < 19 * t; ++x) {
                with += (on[(14 * t + row) * W + x] >> 16) & 255;
                without += (off[(14 * t + row) * W + x] >> 16) & 255;
            }
            return static_cast<float>(with) / std::max(without, 1);
        };
        std::printf("bounce lift beside the wall %.2f, mid corridor %.2f\n", lift(1), lift(t - 1));
        CHECK(lift(1) > 1.0f && lift(1) + 0.15f < lift(t - 1));
        CHECK(mean(most, 5, 6) == mean(off, 5, 6));        // sealed
        CHECK(box <= 2);
#endif
    }

    // An entrance: daylit corridor tiles x 1 to 6, indoors from x 7 on. Walking
    // in, the floor must never get brighter, with or without the bounce.
    {
        const int w2 = 30, h2 = 6, t = 24;
        std::vector<light::Cell> lc(w2 * h2);
        for (int y = 0; y < h2; ++y)
            for (int x = 0; x < w2; ++x) {
                light::Cell &c = lc[y * w2 + x];
                c.opaque = y < 2 || y > 3 || x < 1 || x > 28;
                c.sky = !c.opaque && x <= 6;
                c.sky_color = {1.0f, 0.98f, 0.88f}; // summer noon in sky.h, not pure white
                c.sky_spill.color.g *= c.sky_color.g;
                c.sky_spill.color.b *= c.sky_color.b;
            }
        const auto off = map_shot(w2, h2, t, lc, 0.0f, "entrance_off.bmp");
        const auto on = map_shot(w2, h2, t, lc, 0.5f, "entrance_on.bmp");
        int rise = 0;
        std::printf("entrance floor red off/on:");
        for (int x = 3; x <= 16; ++x) { // daylit up to x 6
            std::printf(" %d/%d", tile_mean(off, t, x, 2), tile_mean(on, t, x, 2));
            if (x >= 7)
                rise = std::max(rise, tile_mean(on, t, x, 2) - tile_mean(on, t, x - 1, 2));
        }
        std::printf("\nentrance: largest rise going in %d\n", rise);
        CHECK(rise <= 3);
        // Nor may the bounce start with a visible line at the mouth: compare what it
        // adds in the quarter tile on each side of it.
        const auto strip = [&](const std::vector<DWORD> &im, int from, int to) {
            int sum = 0;
            for (int y = 2 * t; y < 4 * t; ++y)
                for (int x = from; x < to; ++x)
                    sum += (im[y * w2 * t + x] >> 16) & 255;
            return static_cast<float>(sum) / ((to - from) * 2 * t);
        };
        const auto most = map_shot(w2, h2, t, lc, 1.0f, "entrance_max.bmp");
        const int mouth = 7 * t, q = t / 4;
        const auto line = [&](const std::vector<DWORD> &im) {
            const float in = strip(im, mouth, mouth + q) - strip(off, mouth, mouth + q);
            return in - (strip(im, mouth - q, mouth) - strip(off, mouth - q, mouth));
        };
        std::printf("entrance: line at the mouth %.1f, at full bounce %.1f\n", line(on), line(most));
        CHECK(line(on) <= 0.5f && line(most) <= 0.5f);
    }

    // Fixtures in one room: a torch on the west wall, a chandelier, and a stand
    // torch behind a closed door.
    {
        const int w2 = 34, h2 = 9, t = 24;
        std::vector<light::Cell> lc(w2 * h2);
        for (int y = 0; y < h2; ++y)
            for (int x = 0; x < w2; ++x)
                lc[y * w2 + x].opaque = y < 1 || y > 7 || x < 1 || x > 32 || x == 12 || x == 22;
        lc[4 * w2 + 1].emitter = fixtures::emitter(fixtures::WALL_W);
        lc[4 * w2 + 17].emitter = fixtures::emitter(fixtures::CHANDELIER);
        lc[4 * w2 + 24].emitter = fixtures::emitter(fixtures::STAND);
        const auto shut = map_shot(w2, h2, t, lc, 0.5f, "fixtures.bmp");
        lc[4 * w2 + 22].opaque = false; // the door opens
        const auto open = map_shot(w2, h2, t, lc, 0.5f, "fixtures_open.bmp");
        std::printf("fixtures red: wall torch 3 east %d, 3 north-east %d, chandelier 3 west %d; "
                    "past the door shut %d, open %d\n",
                    tile_mean(shut, t, 4, 4), tile_mean(shut, t, 3, 2), tile_mean(shut, t, 14, 4),
                    tile_mean(shut, t, 20, 4), tile_mean(open, t, 20, 4));
        CHECK(tile_mean(shut, t, 4, 4) > 60);
        CHECK(tile_mean(shut, t, 14, 4) > 60);
        CHECK(tile_mean(open, t, 20, 4) > tile_mean(shut, t, 20, 4) + 5);
    }

    // Magma channels all over: hundreds of lights. The same spot of the pattern
    // (every 24 tiles) must look alike at the edges and in the middle.
    {
        const int w2 = 120, h2 = 60, t = 8;
        std::vector<light::Cell> lc(w2 * h2);
        for (int y = 0; y < h2; ++y)
            for (int x = 0; x < w2; ++x)
                if (y % 12 < 3)
                    lc[y * w2 + x].emitter = light::magma();
        const auto im = map_shot(w2, h2, t, lc, 0.0f, "lake.bmp");
        const auto strip = [&](int tx) { // floor beside a channel
            int sum = 0;
            for (int dx = 0; dx < 3; ++dx)
                sum += tile_mean(im, t, tx + dx, 28);
            return sum / 3;
        };
        std::printf("lake floor red at tiles 12, 60, 108: %d %d %d\n", strip(12), strip(60),
                    strip(105));
        CHECK(std::abs(strip(12) - strip(60)) <= 8);
        CHECK(std::abs(strip(105) - strip(60)) <= 8);
    }

    glow::release();
    CHECK(device->Release() == 0); // nothing leaked
    if (d3d)
        d3d->Release();
    DestroyWindow(window);

    std::printf(bad ? "%d checks failed\n" : "glow harness: all checks passed\n", bad);
    return bad ? 1 : 0;
}
