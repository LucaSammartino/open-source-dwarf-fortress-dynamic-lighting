// df-lighting: Direct3D 9 side of the glow pass.
//
// Only shaders, a vertex declaration and D3DPOOL_MANAGED textures are kept
// between frames: all survive IDirect3DDevice9::Reset, so resizing and alt-tab
// are never blocked. The state block lives within one frame.

#include "glow_d3d9.h"

#ifdef _WIN32

#include "glow_shader.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d9.h>
#include <d3dcompiler.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace glow {
namespace {

std::vector<DWORD> vs_code, ps_code; // written once by compile()

// Render thread only.
struct Resources {
    IDirect3DDevice9 *device = nullptr; // not owned; the resources keep it alive
    IDirect3DVertexShader9 *vs = nullptr;
    IDirect3DPixelShader9 *ps = nullptr;
    IDirect3DVertexDeclaration9 *declaration = nullptr;
    IDirect3DTexture9 *map = nullptr;
    IDirect3DTexture9 *lights = nullptr;
    int map_w = 0, map_h = 0;
    std::vector<std::uint32_t> uploaded;
    IDirect3DTexture9 *bounce = nullptr;
    int bounce_w = 0, bounce_h = 0;
    std::vector<std::uint32_t> bounce_uploaded;
} res;

template <typename T> void drop(T *&p) {
    if (p)
        p->Release();
    p = nullptr;
}

bool failed(HRESULT hr, const char *what, std::string &error) {
    if (SUCCEEDED(hr))
        return false;
    char text[160];
    std::snprintf(text, sizeof(text), "%s failed (0x%08lx)", what,
                  static_cast<unsigned long>(hr));
    error = text;
    return true;
}

bool compile_one(pD3DCompile d3d_compile, const char *entry, const char *profile,
                 std::vector<DWORD> &code, std::string &error) {
    ID3DBlob *blob = nullptr, *messages = nullptr;
    const HRESULT hr = d3d_compile(SHADER_SOURCE, std::strlen(SHADER_SOURCE), "glow.hlsl",
                                   nullptr, nullptr, entry, profile,
                                   D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &blob, &messages);
    const bool ok = SUCCEEDED(hr) && blob;
    if (ok) {
        code.resize(blob->GetBufferSize() / sizeof(DWORD));
        std::memcpy(code.data(), blob->GetBufferPointer(), code.size() * sizeof(DWORD));
    } else {
        error = std::string("shader ") + entry + " did not compile";
        if (messages)
            error += std::string(": ") + static_cast<const char *>(messages->GetBufferPointer());
    }
    drop(blob);
    drop(messages);
    return ok;
}

bool create(IDirect3DDevice9 *device, std::string &error) {
    if (res.device == device)
        return true;
    release();
    res.device = device;

    D3DCAPS9 caps;
    if (failed(device->GetDeviceCaps(&caps), "GetDeviceCaps", error))
        return false;
    if (caps.PixelShaderVersion < D3DPS_VERSION(3, 0) ||
        caps.VertexShaderVersion < D3DVS_VERSION(3, 0)) {
        error = "the graphics device has no shader model 3.0";
        return false;
    }
    const D3DVERTEXELEMENT9 elements[] = {
        {0, 0, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0},
        {0, 8, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0},
        D3DDECL_END()};
    return !failed(device->CreateVertexShader(vs_code.data(), &res.vs), "CreateVertexShader",
                   error) &&
           !failed(device->CreatePixelShader(ps_code.data(), &res.ps), "CreatePixelShader",
                   error) &&
           !failed(device->CreateVertexDeclaration(elements, &res.declaration),
                   "CreateVertexDeclaration", error) &&
           !failed(device->CreateTexture(MAX_LIGHTS, 1, 1, 0, D3DFMT_A32B32G32R32F,
                                         D3DPOOL_MANAGED, &res.lights, nullptr),
                   "CreateTexture (lights)", error);
}

int power_of_two(int n) {
    int p = 64;
    while (p < n)
        p *= 2;
    return p;
}

bool upload_map(const Scene &s, std::string &error) {
    const int w = s.w * SUB, h = s.h * SUB;
    const int tw = power_of_two(w), th = power_of_two(h);
    if (!res.map || tw != res.map_w || th != res.map_h) {
        drop(res.map);
        res.uploaded.clear();
        if (failed(res.device->CreateTexture(tw, th, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED,
                                             &res.map, nullptr),
                   "CreateTexture (map)", error))
            return false;
        res.map_w = tw;
        res.map_h = th;
    }
    if (res.uploaded == s.texels)
        return true;
    D3DLOCKED_RECT locked;
    if (failed(res.map->LockRect(0, &locked, nullptr, 0), "LockRect (map)", error))
        return false;
    for (int y = 0; y < th; ++y) {
        auto *row = reinterpret_cast<std::uint32_t *>(static_cast<char *>(locked.pBits) +
                                                      static_cast<size_t>(y) * locked.Pitch);
        // The unused part of the texture reads as undiscovered rock.
        int x = 0;
        if (y < h) {
            std::memcpy(row, &s.texels[static_cast<size_t>(y) * w], w * sizeof(std::uint32_t));
            x = w;
        }
        for (; x < tw; ++x)
            row[x] = 0x0000ff00u;
    }
    res.map->UnlockRect(0);
    res.uploaded = s.texels;
    return true;
}

bool upload_bounce(const Scene &s, std::string &error) {
    const int tw = power_of_two(s.w), th = power_of_two(s.h);
    if (!res.bounce || tw != res.bounce_w || th != res.bounce_h) {
        drop(res.bounce);
        res.bounce_uploaded.clear();
        if (failed(res.device->CreateTexture(tw, th, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED,
                                             &res.bounce, nullptr),
                   "CreateTexture (bounce)", error))
            return false;
        res.bounce_w = tw;
        res.bounce_h = th;
    }
    if (res.bounce_uploaded == s.bounce)
        return true;
    D3DLOCKED_RECT locked;
    if (failed(res.bounce->LockRect(0, &locked, nullptr, 0), "LockRect (bounce)", error))
        return false;
    for (int y = 0; y < th; ++y) {
        char *row = static_cast<char *>(locked.pBits) + static_cast<size_t>(y) * locked.Pitch;
        std::memset(row, 0, tw * sizeof(std::uint32_t));
        if (y < s.h)
            std::memcpy(row, &s.bounce[static_cast<size_t>(y) * s.w],
                        s.w * sizeof(std::uint32_t));
    }
    res.bounce->UnlockRect(0);
    res.bounce_uploaded = s.bounce;
    return true;
}

// Flicker is applied here, so the shader stays free of it.
bool upload_lights(const Scene &s, float seconds, std::string &error) {
    D3DLOCKED_RECT locked;
    if (failed(res.lights->LockRect(0, &locked, nullptr, 0), "LockRect (lights)", error))
        return false;
    float *out = static_cast<float *>(locked.pBits);
    std::memset(out, 0, MAX_LIGHTS * 4 * sizeof(float));
    for (size_t i = 0; i < s.lights.size() && i < MAX_LIGHTS; ++i) {
        const Light &l = s.lights[i];
        const float slow = std::sin(seconds * 2.3f + l.phase);
        const float mid = std::sin(seconds * 7.1f + l.phase * 2.7f);
        const float fast = std::sin(seconds * 13.3f + l.phase * 4.1f);
        const float flicker = l.fire ? 1.0f + 0.09f * mid + 0.06f * fast
                                     : 1.0f + 0.07f * slow + 0.025f * mid;
        const float sway = l.fire ? 0.07f : 0.02f; // makes shadow edges breathe
        out[i * 4 + 0] = l.x + sway * mid;
        out[i * 4 + 1] = l.y + sway * fast;
        out[i * 4 + 2] = l.radius;
        out[i * 4 + 3] = (l.fire ? -1.0f : 1.0f) * l.intensity * flicker;
    }
    res.lights->UnlockRect(0);
    return true;
}

void set_state(IDirect3DDevice9 *d, const Clip &clip, UINT target_w, UINT target_h) {
    const D3DVIEWPORT9 viewport{0, 0, target_w, target_h, 0.0f, 1.0f};
    d->SetViewport(&viewport);
    const RECT scissor{clip.left, clip.top, clip.right, clip.bottom};
    d->SetScissorRect(&scissor);

    d->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    d->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    d->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
    d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
    d->SetRenderState(D3DRS_COLORWRITEENABLE,
                      D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN |
                          D3DCOLORWRITEENABLE_BLUE);
    d->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    d->SetRenderState(D3DRS_ZENABLE, FALSE);
    d->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    d->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    d->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
    d->SetRenderState(D3DRS_FOGENABLE, FALSE);
    d->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
    d->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);

    for (DWORD i = 0; i < 3; ++i) {
        const DWORD filter = i == 0 ? D3DTEXF_LINEAR : D3DTEXF_POINT;
        d->SetSamplerState(i, D3DSAMP_MINFILTER, filter);
        d->SetSamplerState(i, D3DSAMP_MAGFILTER, filter);
        d->SetSamplerState(i, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        d->SetSamplerState(i, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        d->SetSamplerState(i, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        d->SetSamplerState(i, D3DSAMP_SRGBTEXTURE, FALSE);
    }
}

} // namespace

bool compile(std::string &error) {
    if (!vs_code.empty() && !ps_code.empty())
        return true;
    // Left loaded: the compiler may be shared with the game or other plugins.
    static HMODULE library = LoadLibraryA("d3dcompiler_47.dll");
    const auto d3d_compile =
        library ? reinterpret_cast<pD3DCompile>(
                      reinterpret_cast<void *>(GetProcAddress(library, "D3DCompile")))
                : nullptr;
    if (!d3d_compile) {
        error = "d3dcompiler_47.dll is not available";
        return false;
    }
    std::vector<DWORD> vs, ps;
    if (!compile_one(d3d_compile, "vs_main", "vs_3_0", vs, error) ||
        !compile_one(d3d_compile, "ps_main", "ps_3_0", ps, error))
        return false;
    vs_code = std::move(vs);
    ps_code = std::move(ps);
    return true;
}

bool draw(IDirect3DDevice9 *device, const Scene &scene, int world_x0, int world_y0,
          const Quad &q, const Clip &clip, float seconds, std::string &error, float bounce) {
    if (scene.texels.empty() || clip.right <= clip.left || clip.bottom <= clip.top)
        return true;
    if (vs_code.empty() || ps_code.empty()) {
        error = "the shaders are not compiled";
        return false;
    }
    // A lost device (alt-tab from full screen) is not an error: skip the frame.
    if (device->TestCooperativeLevel() != D3D_OK)
        return true;
    if (!create(device, error) || !upload_map(scene, error) ||
        !upload_lights(scene, seconds, error))
        return false;
    const bool bouncing =
        bounce > 0.0f && scene.bounce.size() == static_cast<size_t>(scene.w) * scene.h;
    if (bouncing && !upload_bounce(scene, error))
        return false;

    IDirect3DSurface9 *target = nullptr;
    D3DSURFACE_DESC desc;
    if (failed(device->GetRenderTarget(0, &target), "GetRenderTarget", error))
        return false;
    const HRESULT described = target->GetDesc(&desc);
    target->Release();
    if (failed(described, "GetDesc", error))
        return false;

    // Captures the current state on creation; includes shaders, textures,
    // vertex declaration, FVF, stream sources, viewport and scissor.
    IDirect3DStateBlock9 *saved = nullptr;
    if (failed(device->CreateStateBlock(D3DSBT_ALL, &saved), "CreateStateBlock", error))
        return false;
    // Fails harmlessly when a scene is already open.
    const bool own_scene = SUCCEEDED(device->BeginScene());

    set_state(device, clip, desc.Width, desc.Height);
    device->SetVertexShader(res.vs);
    device->SetPixelShader(res.ps);
    device->SetVertexDeclaration(res.declaration);
    device->SetStreamSourceFreq(0, 1);
    device->SetTexture(0, res.map);
    device->SetTexture(1, res.lights);

    const float target_info[4] = {static_cast<float>(desc.Width),
                                  static_cast<float>(desc.Height), 0, 0};
    device->SetVertexShaderConstantF(0, target_info, 1);
    // World coordinates are wrapped to keep the noise precise.
    const float constants[8] = {
        static_cast<float>(scene.w), static_cast<float>(scene.h), 1.0f / res.map_w,
        1.0f / res.map_h,
        static_cast<float>(scene.lights.size()), seconds,
        static_cast<float>(world_x0 & 255), static_cast<float>(world_y0 & 255)};
    device->SetPixelShaderConstantF(0, constants, 2);
    device->SetTexture(2, bouncing ? res.bounce : nullptr);
    // Full effect from half strength; above that mostly the reach grows.
    float bounce_info[4] = {bouncing ? std::fmin(1.3f, 2.0f * bounce) : 0.0f,
                            bouncing ? 1.0f / res.bounce_w : 0.0f,
                            bouncing ? 1.0f / res.bounce_h : 0.0f, 0.0f};
    device->SetPixelShaderConstantF(2, bounce_info, 1);

    const float vertices[4][4] = {{q.left, q.top, q.tile_left, q.tile_top},
                                  {q.right, q.top, q.tile_right, q.tile_top},
                                  {q.left, q.bottom, q.tile_left, q.tile_bottom},
                                  {q.right, q.bottom, q.tile_right, q.tile_bottom}};
    HRESULT drawn = S_OK;
    if (bouncing) { // brighten what is there: dst * (1 + fill)
        bounce_info[3] = 1.0f;
        device->SetPixelShaderConstantF(2, bounce_info, 1);
        device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_DESTCOLOR);
        drawn = device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, vertices, sizeof(vertices[0]));
        device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
        bounce_info[3] = 0.0f;
        device->SetPixelShaderConstantF(2, bounce_info, 1);
    }
    if (SUCCEEDED(drawn))
        drawn = device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, vertices, sizeof(vertices[0]));

    if (own_scene)
        device->EndScene();
    const HRESULT restored = saved->Apply();
    saved->Release();
    return !failed(drawn, "DrawPrimitiveUP", error) &&
           !failed(restored, "restoring device state", error);
}

void release() {
    drop(res.vs);
    drop(res.ps);
    drop(res.declaration);
    drop(res.map);
    drop(res.lights);
    drop(res.bounce);
    res.device = nullptr;
    res.map_w = res.map_h = 0;
    res.bounce_w = res.bounce_h = 0;
    res.uploaded.clear();
    res.bounce_uploaded.clear();
}

void release_device(IDirect3DDevice9 *device) { device->Release(); }

void pin_module() {
    HMODULE self = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                       reinterpret_cast<LPCSTR>(&vs_code), &self);
}

} // namespace glow

#else // no Direct3D

namespace glow {

bool compile(std::string &error) {
    error = "the glow pass is only supported on Windows (Direct3D 9)";
    return false;
}

bool draw(IDirect3DDevice9 *, const Scene &, int, int, const Quad &, const Clip &, float,
          std::string &error, float) {
    return compile(error);
}

void release() {}

void release_device(IDirect3DDevice9 *) {}

void pin_module() {}

} // namespace glow

#endif
