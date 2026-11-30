/*
 * GabrielRecomp - Direct3D 11 back end for the xboxrecomp NV2A executor.
 *
 * The executor (tools/xboxrecomp/src/kernel/nv2a_pb_exec.c) decodes Van
 * Helsing's pushbuffer and hands decoded work to a registered Nv2aBackend:
 * clears, triangle batches already transformed to surface pixels, and flips.
 * By default it rasterises on the CPU, which caps the game at ~4 fps; with a
 * do-nothing back end the same frames run at ~30 fps, so the GPU does the
 * pixels here.
 *
 * Model:
 *   - Every colour surface the title draws into (by guest address + size) is
 *     a BGRA8 render target here; every depth surface a D24S8 target.
 *   - A texture whose address is one of those render targets is sampled
 *     straight from the GPU copy (render-to-texture: the floor reflection).
 *     Other textures are decoded from guest memory with the executor's own
 *     decoder (nv2a_backend_decode_texture) and cached, keyed by address /
 *     size / format and a sparse content hash.
 *   - At each flip (present_sync) the surface drawn last is presented through
 *     a flip-model swap chain of ours on the toolkit's window
 *     (RECOMP_FB_WINDOW; the window keeps keys, title and dumps and stops
 *     drawing), scaled and letterboxed on the GPU.
 *   - The same surface is copied back into guest memory one flip later
 *     (asynchronous: no GPU stall), so frame dumps and any guest code reading
 *     the frame see it. A surface the guest changed behind our back (hash
 *     differs from our last readback) is uploaded on bind.
 *   - VH_SCALE=N (1-4, default 1 = original 640x480) renders every surface at
 *     N times its size; readback downsamples, uploads upsample.
 *
 * Switches: VH_PRESENT=toolkit leaves presentation to the toolkit window
 * (then the readback is synchronous, as it needs the frame at the flip);
 * VH_READBACK=sync forces the synchronous readback; VH_NO_READBACK=1 skips
 * it (diagnostic: guest memory and dumps go stale).
 *
 * Everything runs on the executor's poll thread, one call at a time; the
 * device is created lazily on the first call.
 *
 * Not modelled yet (the Nv2aBatch interface does not carry them): register
 * combiners and texture stages 1-3 (stage 0 is modulated by the diffuse
 * colour), fog, culling (the executor already culls nothing; CullNone here).
 */
#define COBJMACROS
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d3dcompiler.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "nv2a_backend.h"

extern ptrdiff_t g_xbox_mem_offset;
#define GUEST(va) ((uint8_t *)((uintptr_t)g_xbox_mem_offset + (uintptr_t)(va)))

/* ── device ──────────────────────────────────────────────────────────── */

static ID3D11Device        *s_dev;
static ID3D11DeviceContext *s_ctx;
static int                  s_failed;
static ID3D11VertexShader  *s_vs;
static ID3D11PixelShader   *s_ps;
static ID3D11InputLayout   *s_layout;
static ID3D11Buffer        *s_vb;
static ID3D11Buffer        *s_cb;
static ID3D11RasterizerState *s_rs;
static UINT                 s_vb_pos;
static ID3D11VertexShader  *s_blit_vs;
static ID3D11PixelShader   *s_blit_ps;
static ID3D11SamplerState  *s_blit_linear, *s_blit_point;
static UINT                 s_scale = 1;      /* VH_SCALE */

#define VB_BYTES (8u << 20)

typedef struct {
    float inv_rt[2];      /* 2/width, 2/height (real pixels) */
    float aa[2];          /* logical -> real pixel scale */
    float inv_tex[2];     /* 1/texture width, height (texels) */
    float zscale_inv;
    float alpha_ref;      /* 0..1 */
    uint32_t textured;
    uint32_t alpha_func;  /* 0: alpha test off, else GL func 0x200..0x207 */
    uint32_t pad[2];
} Consts;

static const char *k_hlsl =
"cbuffer C : register(b0) {\n"
"  float2 inv_rt; float2 aa; float2 inv_tex; float zscale_inv; float alpha_ref;\n"
"  uint textured; uint alpha_func; uint2 pad; };\n"
"struct VI { float3 p : POSITION; float rhw : TEXCOORD1; float4 c : COLOR; float2 uv : TEXCOORD0; };\n"
"struct VO { float4 p : SV_Position; float4 c : COLOR; float2 uv : TEXCOORD0; };\n"
"VO vs_main(VI i) {\n"
"  VO o; float w = (i.rhw > 0.0 && i.rhw < 1e30) ? 1.0 / i.rhw : 1.0;\n"
"  float x = i.p.x * aa.x * inv_rt.x - 1.0;\n"
"  float y = 1.0 - i.p.y * aa.y * inv_rt.y;\n"
"  float z = saturate(i.p.z * zscale_inv);\n"
"  o.p = float4(x * w, y * w, z * w, w); o.c = i.c; o.uv = i.uv * inv_tex; return o; }\n"
"Texture2D t0 : register(t0); SamplerState s0 : register(s0);\n"
"float4 ps_main(VO i) : SV_Target {\n"
"  float4 c = i.c;\n"
"  if (textured) c *= t0.Sample(s0, i.uv);\n"
"  if (alpha_func) {\n"
"    float a = round(c.a * 255.0), r = round(alpha_ref * 255.0); bool ok = true;\n"
"    switch (alpha_func - 0x200) {\n"
"      case 0: ok = false; break;        case 1: ok = a <  r; break;\n"
"      case 2: ok = a == r; break;       case 3: ok = a <= r; break;\n"
"      case 4: ok = a >  r; break;       case 5: ok = a != r; break;\n"
"      case 6: ok = a >= r; break;       default: ok = true; break; }\n"
"    if (!ok) discard; }\n"
"  return c; }\n";

/* A triangle covering the viewport (from the vertex id), sampling t0. */
static const char *k_blit_hlsl =
"Texture2D t0 : register(t0); SamplerState s0 : register(s0);\n"
"struct BO { float4 p : SV_Position; float2 uv : TEXCOORD0; };\n"
"BO blit_vs(uint i : SV_VertexID) { BO o; float2 q = float2((i << 1) & 2, i & 2);\n"
"  o.uv = q; o.p = float4(q * float2(2, -2) + float2(-1, 1), 0, 1); return o; }\n"
"float4 blit_ps(BO i) : SV_Target { return float4(t0.Sample(s0, i.uv).rgb, 1); }\n";

static int compile_src(const char *src, const char *entry, const char *target, ID3DBlob **out)
{
    ID3DBlob *err = NULL;
    HRESULT hr = D3DCompile(src, strlen(src), "gabriel_nv2a", NULL, NULL,
                            entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, out, &err);
    if (FAILED(hr)) {
        fprintf(stderr, "[D3D11] shader %s failed: %s\n", entry,
                err ? (const char *)ID3D10Blob_GetBufferPointer(err) : "?");
        if (err) ID3D10Blob_Release(err);
        return 0;
    }
    if (err) ID3D10Blob_Release(err);
    return 1;
}

static int compile(const char *entry, const char *target, ID3DBlob **out)
{
    return compile_src(k_hlsl, entry, target, out);
}

static int device_up(void)
{
    static const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
    ID3DBlob *vsb = NULL, *psb = NULL;
    HRESULT hr;

    if (s_dev && !s_failed) return 1;
    if (s_failed) return 0;
    s_failed = 1;   /* cleared at the end; any early return leaves it set */
    hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, levels, 2,
                           D3D11_SDK_VERSION, &s_dev, NULL, &s_ctx);
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, levels + 1, 1,
                               D3D11_SDK_VERSION, &s_dev, NULL, &s_ctx);
    }
    if (FAILED(hr)) {
        fprintf(stderr, "[D3D11] D3D11CreateDevice failed 0x%08lX\n", (unsigned long)hr);
        return 0;
    }
    if (!compile("vs_main", "vs_5_0", &vsb) || !compile("ps_main", "ps_5_0", &psb))
        return 0;
    ID3D11Device_CreateVertexShader(s_dev, ID3D10Blob_GetBufferPointer(vsb),
                                    ID3D10Blob_GetBufferSize(vsb), NULL, &s_vs);
    ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(psb),
                                   ID3D10Blob_GetBufferSize(psb), NULL, &s_ps);
    {
        D3D11_INPUT_ELEMENT_DESC el[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 1, DXGI_FORMAT_R32_FLOAT,       0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "COLOR",    0, DXGI_FORMAT_B8G8R8A8_UNORM,  0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 20, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        };
        hr = ID3D11Device_CreateInputLayout(s_dev, el, 4, ID3D10Blob_GetBufferPointer(vsb),
                                            ID3D10Blob_GetBufferSize(vsb), &s_layout);
        if (FAILED(hr)) { fprintf(stderr, "[D3D11] input layout failed\n"); return 0; }
    }
    ID3D10Blob_Release(vsb);
    ID3D10Blob_Release(psb);
    {
        D3D11_SAMPLER_DESC sd;
        if (!compile_src(k_blit_hlsl, "blit_vs", "vs_5_0", &vsb)
            || !compile_src(k_blit_hlsl, "blit_ps", "ps_5_0", &psb))
            return 0;
        ID3D11Device_CreateVertexShader(s_dev, ID3D10Blob_GetBufferPointer(vsb),
                                        ID3D10Blob_GetBufferSize(vsb), NULL, &s_blit_vs);
        ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(psb),
                                       ID3D10Blob_GetBufferSize(psb), NULL, &s_blit_ps);
        ID3D10Blob_Release(vsb);
        ID3D10Blob_Release(psb);
        memset(&sd, 0, sizeof sd);
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        ID3D11Device_CreateSamplerState(s_dev, &sd, &s_blit_linear);
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        ID3D11Device_CreateSamplerState(s_dev, &sd, &s_blit_point);
        if (!s_blit_vs || !s_blit_ps || !s_blit_linear || !s_blit_point) {
            fprintf(stderr, "[D3D11] blit resources failed\n");
            return 0;
        }
    }
    {
        const char *e = getenv("VH_SCALE");
        int n = e ? atoi(e) : 1;
        s_scale = (UINT)(n >= 1 && n <= 4 ? n : 1);
    }
    {
        D3D11_BUFFER_DESC bd = { VB_BYTES, D3D11_USAGE_DYNAMIC, D3D11_BIND_VERTEX_BUFFER,
                                 D3D11_CPU_ACCESS_WRITE, 0, 0 };
        D3D11_BUFFER_DESC cd = { sizeof(Consts), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER,
                                 D3D11_CPU_ACCESS_WRITE, 0, 0 };
        D3D11_RASTERIZER_DESC rd;
        memset(&rd, 0, sizeof rd);
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthClipEnable = FALSE;
        if (FAILED(ID3D11Device_CreateBuffer(s_dev, &bd, NULL, &s_vb))
            || FAILED(ID3D11Device_CreateBuffer(s_dev, &cd, NULL, &s_cb))
            || FAILED(ID3D11Device_CreateRasterizerState(s_dev, &rd, &s_rs))) {
            fprintf(stderr, "[D3D11] buffer/state creation failed\n");
            return 0;
        }
    }
    {
        UINT stride = sizeof(Nv2aVertex), off = 0;
        ID3D11DeviceContext_IASetInputLayout(s_ctx, s_layout);
        ID3D11DeviceContext_IASetPrimitiveTopology(s_ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ID3D11DeviceContext_IASetVertexBuffers(s_ctx, 0, 1, &s_vb, &stride, &off);
        ID3D11DeviceContext_VSSetShader(s_ctx, s_vs, NULL, 0);
        ID3D11DeviceContext_PSSetShader(s_ctx, s_ps, NULL, 0);
        ID3D11DeviceContext_VSSetConstantBuffers(s_ctx, 0, 1, &s_cb);
        ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 0, 1, &s_cb);
        ID3D11DeviceContext_RSSetState(s_ctx, s_rs);
    }
    s_failed = 0;
    fprintf(stderr, "[D3D11] NV2A back end up (hardware device, internal scale %ux)\n", s_scale);
    return 1;
}

/* ── sparse content hash ─────────────────────────────────────────────── */

static uint64_t sparse_hash(uint32_t va, uint32_t bytes)
{
    uint64_t h = 1469598103934665603ull ^ bytes;
    uint32_t n = bytes / 4, step, i;
    const uint32_t *p = (const uint32_t *)GUEST(va);
    if (!n) return h;
    step = n > 512 ? n / 512 : 1;
    for (i = 0; i < n; i += step)
        h = (h ^ p[i]) * 1099511628211ull;
    h = (h ^ p[n - 1]) * 1099511628211ull;
    return h;
}

/* ── render targets ──────────────────────────────────────────────────── */

typedef struct {
    uint32_t va, w, h, pitch, bpp;
    ID3D11Texture2D *tex;
    ID3D11RenderTargetView *rtv;
    ID3D11ShaderResourceView *srv;
    uint64_t guest_hash;     /* hash of guest memory after our last readback/upload */
    unsigned last_use;
    unsigned gen;            /* identity across slot reuse (pending readbacks) */
} Target;

typedef struct {
    uint32_t va, w, h;
    ID3D11Texture2D *tex;
    ID3D11DepthStencilView *dsv;
    unsigned last_use;
} DepthTarget;

#define MAX_TARGETS 24
static Target      s_rt[MAX_TARGETS];
static DepthTarget s_zt[MAX_TARGETS];
static Target     *s_bound_rt, *s_last_drawn;
static DepthTarget *s_bound_zt;
static unsigned    s_clock;
static uint32_t   *s_conv;       /* conversion scratch */
static size_t      s_conv_cap;

static uint32_t *scratch(size_t px)
{
    if (px > s_conv_cap) {
        free(s_conv);
        s_conv = (uint32_t *)malloc(px * 4);
        s_conv_cap = s_conv ? px : 0;
    }
    return s_conv;
}

static uint32_t surface_bytes(const Target *t) { return t->pitch * t->h; }

/* ── GPU blit (scaling, presentation) ─────────────────────────────────── */

/* src stretched into dst's rectangle. Leaves the NV2A pipeline bound again,
 * with no surface: the next clear/draw rebinds its own. */
static void blit(ID3D11ShaderResourceView *src, ID3D11RenderTargetView *dst,
                 float x, float y, float w, float h, int linear)
{
    D3D11_VIEWPORT vp = { x, y, w, h, 0, 1 };
    ID3D11ShaderResourceView *none = NULL;
    ID3D11SamplerState *ss = linear ? s_blit_linear : s_blit_point;
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &dst, NULL);
    ID3D11DeviceContext_OMSetBlendState(s_ctx, NULL, NULL, 0xFFFFFFFFu);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, NULL, 0);
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
    ID3D11DeviceContext_IASetInputLayout(s_ctx, NULL);
    ID3D11DeviceContext_VSSetShader(s_ctx, s_blit_vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(s_ctx, s_blit_ps, NULL, 0);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 0, 1, &src);
    ID3D11DeviceContext_PSSetSamplers(s_ctx, 0, 1, &ss);
    ID3D11DeviceContext_Draw(s_ctx, 3, 0);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 0, 1, &none);
    ID3D11DeviceContext_IASetInputLayout(s_ctx, s_layout);
    ID3D11DeviceContext_VSSetShader(s_ctx, s_vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(s_ctx, s_ps, NULL, 0);
    s_bound_rt = NULL;
    s_bound_zt = NULL;
}

/* A guest-size (unscaled) BGRA8 texture, recreated when the size changes:
 * the upload source and the readback resolve target when VH_SCALE > 1. */
typedef struct {
    UINT w, h;
    ID3D11Texture2D *tex;
    ID3D11ShaderResourceView *srv;
    ID3D11RenderTargetView *rtv;
} Native;

static Native s_up, s_res;

static int native_get(Native *n, UINT w, UINT h)
{
    D3D11_TEXTURE2D_DESC d;
    if (n->tex && n->w == w && n->h == h)
        return 1;
    if (n->srv) ID3D11ShaderResourceView_Release(n->srv);
    if (n->rtv) ID3D11RenderTargetView_Release(n->rtv);
    if (n->tex) ID3D11Texture2D_Release(n->tex);
    memset(n, 0, sizeof *n);
    memset(&d, 0, sizeof d);
    d.Width = w; d.Height = h; d.MipLevels = 1; d.ArraySize = 1;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &d, NULL, &n->tex)))
        return 0;
    ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)n->tex, NULL, &n->srv);
    ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)n->tex, NULL, &n->rtv);
    n->w = w; n->h = h;
    return n->srv && n->rtv;
}

static void target_upload(Target *t)
{
    uint32_t *px = scratch((size_t)t->w * t->h), x, y;
    if (!px) return;
    for (y = 0; y < t->h; y++) {
        const uint8_t *row = GUEST(t->va + y * t->pitch);
        if (t->bpp == 4) {
            memcpy(px + (size_t)y * t->w, row, (size_t)t->w * 4);
        } else {
            const uint16_t *r16 = (const uint16_t *)row;
            for (x = 0; x < t->w; x++) {
                uint32_t c = r16[x];
                uint32_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
                px[(size_t)y * t->w + x] = 0xFF000000u | ((r << 3 | r >> 2) << 16)
                                         | ((g << 2 | g >> 4) << 8) | (b << 3 | b >> 2);
            }
        }
    }
    if (s_scale == 1) {
        ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)t->tex, 0, NULL,
                                              px, t->w * 4, 0);
    } else if (native_get(&s_up, t->w, t->h)) {
        ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_up.tex, 0, NULL,
                                              px, t->w * 4, 0);
        blit(s_up.srv, t->rtv, 0, 0, (float)(t->w * s_scale), (float)(t->h * s_scale), 1);
    }
    t->guest_hash = sparse_hash(t->va, surface_bytes(t));
}

/* ── readback into guest memory ──────────────────────────────────────── */

/* Two staging copies in flight: the flip enqueues a copy of the finished
 * surface and completes the previous flip's, which the GPU is done with by
 * then -- one frame of latency in guest memory and no stall. Completion
 * finds the target by its generation, so a surface recycled meanwhile is
 * simply skipped. */
typedef struct {
    ID3D11Texture2D *staging;
    UINT w, h;
    unsigned gen;
    int pending;
} Readback;

static Readback s_rb[2];
static int      s_rb_next;
static unsigned s_target_gen;

static void readback_complete(Readback *r)
{
    D3D11_MAPPED_SUBRESOURCE m;
    Target *t = NULL;
    uint32_t x, y;
    int i;
    if (!r->pending) return;
    r->pending = 0;
    for (i = 0; i < MAX_TARGETS; i++)
        if (s_rt[i].tex && s_rt[i].gen == r->gen) { t = &s_rt[i]; break; }
    if (!t || t->w != r->w || t->h != r->h)
        return;
    if (FAILED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)r->staging, 0, D3D11_MAP_READ, 0, &m)))
        return;
    for (y = 0; y < t->h; y++) {
        const uint8_t *src = (const uint8_t *)m.pData + (size_t)y * m.RowPitch;
        uint8_t *dst = GUEST(t->va + y * t->pitch);
        if (t->bpp == 4) {
            memcpy(dst, src, (size_t)t->w * 4);
        } else {
            const uint32_t *s32 = (const uint32_t *)src;
            uint16_t *d16 = (uint16_t *)dst;
            for (x = 0; x < t->w; x++) {
                uint32_t c = s32[x];
                d16[x] = (uint16_t)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F));
            }
        }
    }
    ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)r->staging, 0);
    t->guest_hash = sparse_hash(t->va, surface_bytes(t));
}

static void readback_enqueue(Readback *r, Target *t)
{
    if (r->pending)
        readback_complete(r);
    if (!r->staging || r->w != t->w || r->h != t->h) {
        D3D11_TEXTURE2D_DESC d;
        if (r->staging) ID3D11Texture2D_Release(r->staging);
        r->staging = NULL;
        memset(&d, 0, sizeof d);
        d.Width = t->w; d.Height = t->h; d.MipLevels = 1; d.ArraySize = 1;
        d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1;
        d.Usage = D3D11_USAGE_STAGING; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &d, NULL, &r->staging)))
            return;
        r->w = t->w; r->h = t->h;
    }
    if (s_scale == 1) {
        ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)r->staging, (ID3D11Resource *)t->tex);
    } else {
        if (!native_get(&s_res, t->w, t->h))
            return;
        blit(t->srv, s_res.rtv, 0, 0, (float)t->w, (float)t->h, 1);
        ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)r->staging, (ID3D11Resource *)s_res.tex);
    }
    r->gen = t->gen;
    r->pending = 1;
}

/* sync: the frame is in guest memory when this returns (the toolkit window
 * presents from there). async: the previous flip's frame is. */
static void target_readback(Target *t, int sync)
{
    if (!t || !t->tex) return;
    if (sync) {
        readback_enqueue(&s_rb[0], t);
        readback_complete(&s_rb[0]);
        return;
    }
    readback_complete(&s_rb[s_rb_next ^ 1]);
    readback_enqueue(&s_rb[s_rb_next], t);
    s_rb_next ^= 1;
}

static void target_free(Target *t)
{
    if (t->srv) ID3D11ShaderResourceView_Release(t->srv);
    if (t->rtv) ID3D11RenderTargetView_Release(t->rtv);
    if (t->tex) ID3D11Texture2D_Release(t->tex);
    memset(t, 0, sizeof *t);
}

static Target *target_find(uint32_t va)
{
    int i;
    for (i = 0; i < MAX_TARGETS; i++)
        if (s_rt[i].tex && s_rt[i].va == va)
            return &s_rt[i];
    return NULL;
}

static Target *target_get(const Nv2aSurface *s)
{
    Target *t = NULL, *lru = &s_rt[0];
    int i;
    for (i = 0; i < MAX_TARGETS; i++) {
        Target *c = &s_rt[i];
        if (c->tex && c->va == s->color_va && c->w == s->width && c->h == s->height
            && c->pitch == s->pitch && c->bpp == s->bytes_per_pixel) { t = c; break; }
        if (!c->tex) { lru = c; }
        else if (lru->tex && c->last_use < lru->last_use) lru = c;
    }
    if (!t) {
        D3D11_TEXTURE2D_DESC d;
        Target *old = target_find(s->color_va);   /* same address, new shape */
        if (old) lru = old;
        if (lru == s_bound_rt) s_bound_rt = NULL;
        if (lru == s_last_drawn) s_last_drawn = NULL;
        target_free(lru);
        t = lru;
        memset(&d, 0, sizeof d);
        d.Width = s->width * s_scale; d.Height = s->height * s_scale;
        d.MipLevels = 1; d.ArraySize = 1;
        d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1;
        d.Usage = D3D11_USAGE_DEFAULT;
        d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &d, NULL, &t->tex))) {
            memset(t, 0, sizeof *t);
            return NULL;
        }
        ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)t->tex, NULL, &t->rtv);
        ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)t->tex, NULL, &t->srv);
        t->va = s->color_va; t->w = s->width; t->h = s->height;
        t->pitch = s->pitch; t->bpp = s->bytes_per_pixel;
        t->gen = ++s_target_gen;
        target_upload(t);
    } else if (sparse_hash(t->va, surface_bytes(t)) != t->guest_hash) {
        target_upload(t);               /* the guest wrote it behind our back */
    }
    t->last_use = ++s_clock;
    return t;
}

static DepthTarget *depth_get(uint32_t va, uint32_t w, uint32_t h)
{
    DepthTarget *z = NULL, *lru = &s_zt[0];
    int i;
    if (!va) return NULL;
    for (i = 0; i < MAX_TARGETS; i++) {
        DepthTarget *c = &s_zt[i];
        if (c->tex && c->va == va && c->w == w && c->h == h) { z = c; break; }
        if (!c->tex) lru = c;
        else if (lru->tex && c->last_use < lru->last_use) lru = c;
    }
    if (!z) {
        D3D11_TEXTURE2D_DESC d;
        if (lru == s_bound_zt) s_bound_zt = NULL;
        if (lru->dsv) ID3D11DepthStencilView_Release(lru->dsv);
        if (lru->tex) ID3D11Texture2D_Release(lru->tex);
        memset(lru, 0, sizeof *lru);
        z = lru;
        memset(&d, 0, sizeof d);
        d.Width = w * s_scale; d.Height = h * s_scale; d.MipLevels = 1; d.ArraySize = 1;
        d.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; d.SampleDesc.Count = 1;
        d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &d, NULL, &z->tex))) {
            memset(z, 0, sizeof *z);
            return NULL;
        }
        ID3D11Device_CreateDepthStencilView(s_dev, (ID3D11Resource *)z->tex, NULL, &z->dsv);
        z->va = va; z->w = w; z->h = h;
        ID3D11DeviceContext_ClearDepthStencilView(s_ctx, z->dsv,
            D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
    }
    z->last_use = ++s_clock;
    return z;
}

static int bind_surface(const Nv2aSurface *s, uint32_t zeta_va)
{
    Target *t;
    DepthTarget *z;
    if (!s->color_va || !s->width || !s->height || !s->pitch
        || (s->bytes_per_pixel != 4 && s->bytes_per_pixel != 2))
        return 0;
    t = target_get(s);
    if (!t) return 0;
    z = depth_get(zeta_va, s->width, s->height);
    if (t != s_bound_rt || z != s_bound_zt) {
        D3D11_VIEWPORT vp = { 0, 0, (float)(t->w * s_scale), (float)(t->h * s_scale), 0, 1 };
        ID3D11ShaderResourceView *none = NULL;
        ID3D11DeviceContext_PSSetShaderResources(s_ctx, 0, 1, &none);
        ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &t->rtv, z ? z->dsv : NULL);
        ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
        s_bound_rt = t;
        s_bound_zt = z;
    }
    return 1;
}

/* ── textures ────────────────────────────────────────────────────────── */

typedef struct {
    uint32_t offset, w, h, pitch, color;
    uint64_t hash;
    ID3D11Texture2D *tex;
    ID3D11ShaderResourceView *srv;
    unsigned last_use;
} TexEntry;

#define MAX_TEX 512
static TexEntry s_tex[MAX_TEX];

static uint32_t tex_bytes_estimate(const Nv2aTexture *t)
{
    if (t->pitch) return t->pitch * t->height;
    return t->width * t->height * 4 > 0x400000u ? 0x400000u : t->width * t->height;
}

static ID3D11ShaderResourceView *texture_srv(const Nv2aTexture *t)
{
    TexEntry *e = NULL, *lru = &s_tex[0];
    uint64_t h;
    int i;
    Target *rt = target_find(t->offset);

    if (rt) {                                    /* render-to-texture */
        if (rt == s_bound_rt) return NULL;      /* feedback: sample nothing */
        return rt->srv;
    }
    if (!t->width || !t->height || t->width > 4096 || t->height > 4096)
        return NULL;
    h = sparse_hash(t->offset, tex_bytes_estimate(t));
    for (i = 0; i < MAX_TEX; i++) {
        TexEntry *c = &s_tex[i];
        if (c->tex && c->offset == t->offset && c->w == t->width && c->h == t->height
            && c->pitch == t->pitch && c->color == t->color) { e = c; break; }
        if (!c->tex) lru = c;
        else if (lru->tex && c->last_use < lru->last_use) lru = c;
    }
    if (e && e->hash == h) {
        e->last_use = ++s_clock;
        return e->srv;
    }
    {
        uint32_t *px = scratch((size_t)t->width * t->height);
        D3D11_TEXTURE2D_DESC d;
        if (!px || !nv2a_backend_decode_texture(t, px))
            return NULL;
        if (!e) {
            e = lru;
            if (e->srv) ID3D11ShaderResourceView_Release(e->srv);
            if (e->tex) ID3D11Texture2D_Release(e->tex);
            memset(e, 0, sizeof *e);
            memset(&d, 0, sizeof d);
            d.Width = t->width; d.Height = t->height; d.MipLevels = 0; d.ArraySize = 1;
            d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1;
            d.Usage = D3D11_USAGE_DEFAULT;
            d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            d.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
            if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &d, NULL, &e->tex))) {
                memset(e, 0, sizeof *e);
                return NULL;
            }
            ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)e->tex, NULL, &e->srv);
            e->offset = t->offset; e->w = t->width; e->h = t->height;
            e->pitch = t->pitch; e->color = t->color;
        }
        ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)e->tex, 0, NULL,
                                              px, t->width * 4, 0);
        ID3D11DeviceContext_GenerateMips(s_ctx, e->srv);
        e->hash = h;
        e->last_use = ++s_clock;
        return e->srv;
    }
}

/* ── state objects (small caches keyed by the NV2A values) ───────────── */

static D3D11_BLEND map_blend(uint32_t f, int alpha)
{
    switch (f) {
    case 0x0000: return D3D11_BLEND_ZERO;
    case 0x0001: return D3D11_BLEND_ONE;
    case 0x0300: return alpha ? D3D11_BLEND_SRC_ALPHA : D3D11_BLEND_SRC_COLOR;
    case 0x0301: return alpha ? D3D11_BLEND_INV_SRC_ALPHA : D3D11_BLEND_INV_SRC_COLOR;
    case 0x0302: return D3D11_BLEND_SRC_ALPHA;
    case 0x0303: return D3D11_BLEND_INV_SRC_ALPHA;
    case 0x0304: return D3D11_BLEND_DEST_ALPHA;
    case 0x0305: return D3D11_BLEND_INV_DEST_ALPHA;
    case 0x0306: return alpha ? D3D11_BLEND_DEST_ALPHA : D3D11_BLEND_DEST_COLOR;
    case 0x0307: return alpha ? D3D11_BLEND_INV_DEST_ALPHA : D3D11_BLEND_INV_DEST_COLOR;
    case 0x0308: return alpha ? D3D11_BLEND_ONE : D3D11_BLEND_SRC_ALPHA_SAT;
    case 0x8001: case 0x8003: return D3D11_BLEND_BLEND_FACTOR;
    case 0x8002: case 0x8004: return D3D11_BLEND_INV_BLEND_FACTOR;
    default:     return D3D11_BLEND_ONE;
    }
}

static D3D11_BLEND_OP map_blend_op(uint32_t e)
{
    switch (e) {
    case 0x800A: return D3D11_BLEND_OP_SUBTRACT;
    case 0x800B: return D3D11_BLEND_OP_REV_SUBTRACT;
    case 0x8007: return D3D11_BLEND_OP_MIN;
    case 0x8008: return D3D11_BLEND_OP_MAX;
    default:     return D3D11_BLEND_OP_ADD;
    }
}

static D3D11_COMPARISON_FUNC map_cmp(uint32_t f)
{
    if (f >= 0x200 && f <= 0x207) return (D3D11_COMPARISON_FUNC)(f - 0x200 + 1);
    return D3D11_COMPARISON_ALWAYS;
}

static D3D11_STENCIL_OP map_sop(uint32_t op)
{
    switch (op) {
    case 0x0000: return D3D11_STENCIL_OP_ZERO;
    case 0x1E01: return D3D11_STENCIL_OP_REPLACE;
    case 0x1E02: return D3D11_STENCIL_OP_INCR_SAT;
    case 0x1E03: return D3D11_STENCIL_OP_DECR_SAT;
    case 0x150A: return D3D11_STENCIL_OP_INVERT;
    case 0x8507: return D3D11_STENCIL_OP_INCR;
    case 0x8508: return D3D11_STENCIL_OP_DECR;
    default:     return D3D11_STENCIL_OP_KEEP;
    }
}

typedef struct { uint32_t key[6]; void *obj; } StateEntry;
#define MAX_STATE 256
static StateEntry s_blend_cache[MAX_STATE], s_depth_cache[MAX_STATE], s_samp_cache[MAX_STATE];

static void *state_lookup(StateEntry *c, const uint32_t key[6])
{
    int i;
    for (i = 0; i < MAX_STATE && c[i].obj; i++)
        if (!memcmp(c[i].key, key, sizeof c[i].key))
            return c[i].obj;
    return NULL;
}

static void state_store(StateEntry *c, const uint32_t key[6], void *obj)
{
    int i;
    for (i = 0; i < MAX_STATE; i++)
        if (!c[i].obj) { memcpy(c[i].key, key, sizeof c[i].key); c[i].obj = obj; return; }
}

static ID3D11BlendState *blend_state(const Nv2aRenderState *r)
{
    uint32_t key[6] = { r->blend_enable ? 1u : 0u, r->blend_src, r->blend_dst,
                        r->blend_eq, r->color_mask, 0 };
    ID3D11BlendState *b;
    D3D11_BLEND_DESC d;
    UINT8 mask = 0;
    if (!r->blend_enable) { key[1] = key[2] = key[3] = 0; }
    if ((b = (ID3D11BlendState *)state_lookup(s_blend_cache, key)))
        return b;
    memset(&d, 0, sizeof d);
    if (r->color_mask & 0x00010000u) mask |= D3D11_COLOR_WRITE_ENABLE_RED;
    if (r->color_mask & 0x00000100u) mask |= D3D11_COLOR_WRITE_ENABLE_GREEN;
    if (r->color_mask & 0x00000001u) mask |= D3D11_COLOR_WRITE_ENABLE_BLUE;
    if (r->color_mask & 0x01000000u) mask |= D3D11_COLOR_WRITE_ENABLE_ALPHA;
    d.RenderTarget[0].BlendEnable = r->blend_enable ? TRUE : FALSE;
    d.RenderTarget[0].SrcBlend = map_blend(r->blend_src, 0);
    d.RenderTarget[0].DestBlend = map_blend(r->blend_dst, 0);
    d.RenderTarget[0].BlendOp = map_blend_op(r->blend_eq);
    d.RenderTarget[0].SrcBlendAlpha = map_blend(r->blend_src, 1);
    d.RenderTarget[0].DestBlendAlpha = map_blend(r->blend_dst, 1);
    d.RenderTarget[0].BlendOpAlpha = map_blend_op(r->blend_eq);
    d.RenderTarget[0].RenderTargetWriteMask = mask;
    if (FAILED(ID3D11Device_CreateBlendState(s_dev, &d, &b)))
        return NULL;
    state_store(s_blend_cache, key, b);
    return b;
}

static ID3D11DepthStencilState *depth_state(const Nv2aRenderState *r, int has_z)
{
    uint32_t key[6];
    ID3D11DepthStencilState *s;
    D3D11_DEPTH_STENCIL_DESC d;
    int st = has_z && r->stencil_enable;
    key[0] = (has_z && r->depth_test_enable ? 1u : 0u) | (r->depth_write ? 2u : 0u) | (st ? 4u : 0u);
    key[1] = r->depth_func;
    key[2] = st ? r->stencil_func : 0;
    key[3] = st ? (r->stencil_func_mask & 0xFF) | ((r->stencil_write_mask & 0xFF) << 8) : 0;
    key[4] = st ? r->stencil_fail : 0;
    key[5] = st ? (r->stencil_zfail & 0xFFFF) | (r->stencil_zpass << 16) : 0;
    if ((s = (ID3D11DepthStencilState *)state_lookup(s_depth_cache, key)))
        return s;
    memset(&d, 0, sizeof d);
    d.DepthEnable = (key[0] & 1) ? TRUE : FALSE;
    d.DepthWriteMask = r->depth_write ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
    d.DepthFunc = map_cmp(r->depth_func);
    d.StencilEnable = st ? TRUE : FALSE;
    d.StencilReadMask = st ? (UINT8)r->stencil_func_mask : 0xFF;
    d.StencilWriteMask = st ? (UINT8)r->stencil_write_mask : 0xFF;
    d.FrontFace.StencilFunc = st ? map_cmp(r->stencil_func) : D3D11_COMPARISON_ALWAYS;
    d.FrontFace.StencilFailOp = map_sop(st ? r->stencil_fail : 0x1E00);
    d.FrontFace.StencilDepthFailOp = map_sop(st ? r->stencil_zfail : 0x1E00);
    d.FrontFace.StencilPassOp = map_sop(st ? r->stencil_zpass : 0x1E00);
    d.BackFace = d.FrontFace;
    if (FAILED(ID3D11Device_CreateDepthStencilState(s_dev, &d, &s)))
        return NULL;
    state_store(s_depth_cache, key, s);
    return s;
}

static D3D11_TEXTURE_ADDRESS_MODE map_addr(uint32_t a)
{
    switch (a) {
    case 1:  return D3D11_TEXTURE_ADDRESS_WRAP;
    case 2:  return D3D11_TEXTURE_ADDRESS_MIRROR;
    case 4:  return D3D11_TEXTURE_ADDRESS_BORDER;
    default: return D3D11_TEXTURE_ADDRESS_CLAMP;
    }
}

static ID3D11SamplerState *sampler_state(const Nv2aTexture *t)
{
    uint32_t mag = (t->filter >> 24) & 0xF;
    uint32_t key[6] = { t->addr_u, t->addr_v, mag == 1 ? 1u : 0u, 0, 0, 0 };
    ID3D11SamplerState *s;
    D3D11_SAMPLER_DESC d;
    if ((s = (ID3D11SamplerState *)state_lookup(s_samp_cache, key)))
        return s;
    memset(&d, 0, sizeof d);
    d.Filter = key[2] ? D3D11_FILTER_MIN_MAG_MIP_POINT : D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    d.AddressU = map_addr(t->addr_u);
    d.AddressV = map_addr(t->addr_v);
    d.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    d.MaxLOD = D3D11_FLOAT32_MAX;
    d.ComparisonFunc = D3D11_COMPARISON_NEVER;
    if (FAILED(ID3D11Device_CreateSamplerState(s_dev, &d, &s)))
        return NULL;
    state_store(s_samp_cache, key, s);
    return s;
}

/* ── back end entry points ───────────────────────────────────────────── */

static unsigned long long s_stat_draws, s_stat_tris, s_stat_clears, s_stat_flips;
/* Host time spent inside the back end (QPC ticks), reported with the fps line:
 * draw (incl. texture decode/upload), present_sync (readback), and the gap
 * between back-end calls (executor decode/transform + waiting for the guest). */
static LONGLONG s_t_draw, s_t_tex, s_t_sync, s_t_clear;
static LONGLONG qpc(void) { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }

static void be_clear(const Nv2aSurface *s, const Nv2aRenderState *rs,
                     uint32_t flags, uint32_t argb, uint32_t zstencil)
{
    LONGLONG t0 = qpc();
    if (!device_up() || !bind_surface(s, rs->zeta_va))
        return;
    if (flags & 0xF0u) {
        float c[4] = { ((argb >> 16) & 0xFF) / 255.0f, ((argb >> 8) & 0xFF) / 255.0f,
                       (argb & 0xFF) / 255.0f, ((argb >> 24) & 0xFF) / 255.0f };
        ID3D11DeviceContext_ClearRenderTargetView(s_ctx, s_bound_rt->rtv, c);
    }
    if ((flags & 0x3u) && s_bound_zt) {
        UINT f = ((flags & 1u) ? D3D11_CLEAR_DEPTH : 0) | ((flags & 2u) ? D3D11_CLEAR_STENCIL : 0);
        ID3D11DeviceContext_ClearDepthStencilView(s_ctx, s_bound_zt->dsv, f,
            (float)(zstencil >> 8) / 16777215.0f, (UINT8)(zstencil & 0xFF));
    }
    s_stat_clears++;
    s_t_clear += qpc() - t0;
}

static void be_draw(const Nv2aSurface *s, const Nv2aBatch *b)
{
    const Nv2aRenderState *r = b->state;
    D3D11_MAPPED_SUBRESOURCE m;
    Consts k;
    ID3D11ShaderResourceView *srv = NULL;
    ID3D11BlendState *bs;
    ID3D11DepthStencilState *ds;
    uint32_t done = 0;
    LONGLONG t0 = qpc(), tt;

    if (!b->count || !device_up() || !bind_surface(s, r->zeta_va))
        return;
    memset(&k, 0, sizeof k);
    k.inv_rt[0] = 2.0f / (float)s_bound_rt->w;
    k.inv_rt[1] = 2.0f / (float)s_bound_rt->h;
    k.aa[0] = (float)(s->aa_sx ? s->aa_sx : 1);
    k.aa[1] = (float)(s->aa_sy ? s->aa_sy : 1);
    k.zscale_inv = 1.0f / (r->depth_max > 1.0f ? r->depth_max : 16777215.0f);
    k.alpha_func = r->alpha_test_enable ? (r->alpha_func ? r->alpha_func : 0x207) : 0;
    k.alpha_ref = (float)(r->alpha_ref & 0xFF) / 255.0f;
    tt = qpc();
    srv = b->texture ? texture_srv(b->texture) : NULL;
    s_t_tex += qpc() - tt;
    if (srv) {
        ID3D11SamplerState *ss = sampler_state(b->texture);
        k.textured = 1;
        k.inv_tex[0] = 1.0f / (float)b->texture->width;
        k.inv_tex[1] = 1.0f / (float)b->texture->height;
        ID3D11DeviceContext_PSSetShaderResources(s_ctx, 0, 1, &srv);
        ID3D11DeviceContext_PSSetSamplers(s_ctx, 0, 1, &ss);
    } else {
        k.inv_tex[0] = k.inv_tex[1] = 1.0f;
    }
    if (SUCCEEDED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)s_cb, 0,
                                          D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        memcpy(m.pData, &k, sizeof k);
        ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)s_cb, 0);
    }
    bs = blend_state(r);
    {
        float bf[4] = { ((r->blend_color >> 16) & 0xFF) / 255.0f, ((r->blend_color >> 8) & 0xFF) / 255.0f,
                        (r->blend_color & 0xFF) / 255.0f, ((r->blend_color >> 24) & 0xFF) / 255.0f };
        if ((r->blend_src == 0x8003 || r->blend_src == 0x8004
             || r->blend_dst == 0x8003 || r->blend_dst == 0x8004))
            bf[0] = bf[1] = bf[2] = bf[3];
        ID3D11DeviceContext_OMSetBlendState(s_ctx, bs, bf, 0xFFFFFFFFu);
    }
    ds = depth_state(r, s_bound_zt != NULL);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, ds, r->stencil_ref & 0xFF);

    while (done < b->count) {
        const UINT vsz = sizeof(Nv2aVertex);
        UINT max_verts = (VB_BYTES / vsz) / 3 * 3;
        UINT n = b->count - done;
        D3D11_MAP mode = D3D11_MAP_WRITE_NO_OVERWRITE;
        if (n > max_verts) n = max_verts;
        if ((s_vb_pos + n) * vsz > VB_BYTES) { s_vb_pos = 0; mode = D3D11_MAP_WRITE_DISCARD; }
        if (FAILED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)s_vb, 0, mode, 0, &m)))
            return;
        memcpy((uint8_t *)m.pData + (size_t)s_vb_pos * vsz, b->vertices + done, (size_t)n * vsz);
        ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)s_vb, 0);
        ID3D11DeviceContext_Draw(s_ctx, n, s_vb_pos);
        s_vb_pos += n;
        done += n;
    }
    s_last_drawn = s_bound_rt;
    s_stat_draws++;
    s_stat_tris += b->count / 3;
    s_t_draw += qpc() - t0;
}

/* ── presentation: a swap chain of ours on the toolkit's window ──────── */

extern HWND xbox_FramebufferWindowHwnd(void);
extern void xbox_FramebufferWindowSetExternal(int on);
extern int  xbox_FramebufferWindowExternalReady(void);

static IDXGISwapChain1        *s_chain;
static ID3D11RenderTargetView *s_bb_rtv;
static UINT                    s_bb_w, s_bb_h;
static HWND                    s_hwnd;
static int                     s_present_mode = -1;   /* 0 toolkit, 1 ours */
static UINT                    s_vsync;

static int bb_rtv(void)
{
    ID3D11Texture2D *back = NULL;
    if (FAILED(IDXGISwapChain1_GetBuffer(s_chain, 0, &IID_ID3D11Texture2D, (void **)&back)))
        return 0;
    ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)back, NULL, &s_bb_rtv);
    ID3D11Texture2D_Release(back);
    return s_bb_rtv != NULL;
}

static void client_size(UINT *w, UINT *h)
{
    RECT r;
    GetClientRect(s_hwnd, &r);
    *w = r.right > r.left ? (UINT)(r.right - r.left) : 0;
    *h = r.bottom > r.top ? (UINT)(r.bottom - r.top) : 0;
}

/* 1 once our swap chain is up. The window is asked to step aside first
 * (it releases its own D3D11 presenter, a window takes one), so this
 * usually succeeds on the flip after the first. */
static int presenter_ready(void)
{
    IDXGIDevice *dxdev = NULL;
    IDXGIAdapter *ad = NULL;
    IDXGIFactory2 *fac = NULL;
    DXGI_SWAP_CHAIN_DESC1 d;
    HRESULT hr;

    if (s_chain) return 1;
    if (s_present_mode < 0) {
        const char *e = getenv("VH_PRESENT"), *v = getenv("VH_VSYNC");
        s_present_mode = (e && !strcmp(e, "toolkit")) ? 0 : 1;
        s_vsync = (v && *v == '1') ? 1u : 0u;
    }
    if (!s_present_mode) return 0;
    if (!(s_hwnd = xbox_FramebufferWindowHwnd())) return 0;
    xbox_FramebufferWindowSetExternal(1);
    if (!xbox_FramebufferWindowExternalReady()) return 0;

    client_size(&s_bb_w, &s_bb_h);
    if (!s_bb_w || !s_bb_h) { s_bb_w = 640; s_bb_h = 480; }
    memset(&d, 0, sizeof d);
    d.Width = s_bb_w; d.Height = s_bb_h;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.BufferCount = 2;
    d.Scaling = DXGI_SCALING_STRETCH;
    d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    d.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    hr = ID3D11Device_QueryInterface(s_dev, &IID_IDXGIDevice, (void **)&dxdev);
    if (SUCCEEDED(hr)) hr = IDXGIDevice_GetAdapter(dxdev, &ad);
    if (SUCCEEDED(hr)) hr = IDXGIAdapter_GetParent(ad, &IID_IDXGIFactory2, (void **)&fac);
    if (SUCCEEDED(hr))
        hr = IDXGIFactory2_CreateSwapChainForHwnd(fac, (IUnknown *)s_dev, s_hwnd, &d, NULL, NULL, &s_chain);
    if (SUCCEEDED(hr)) {
        /* F11 / Alt+Enter are the window's (borderless), not DXGI's. */
        IDXGIFactory2_MakeWindowAssociation(fac, s_hwnd, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
        if (!bb_rtv()) hr = E_FAIL;
    }
    if (fac) IDXGIFactory2_Release(fac);
    if (ad) IDXGIAdapter_Release(ad);
    if (dxdev) IDXGIDevice_Release(dxdev);
    if (FAILED(hr)) {
        fprintf(stderr, "[D3D11] swap chain failed (0x%08lX): the toolkit window presents\n",
                (unsigned long)hr);
        if (s_chain) { IDXGISwapChain1_Release(s_chain); s_chain = NULL; }
        s_present_mode = 0;
        xbox_FramebufferWindowSetExternal(0);
        return 0;
    }
    fprintf(stderr, "[D3D11] presenting on the window (%ux%u back buffer, internal %ux, vsync %s)\n",
            s_bb_w, s_bb_h, s_scale, s_vsync ? "on" : "off");
    return 1;
}

static void present_frame(const Target *t)
{
    static const float black[4] = { 0, 0, 0, 1 };
    UINT cw, ch;
    float sx, sy, k, w, h;

    client_size(&cw, &ch);
    if (!cw || !ch) return;                     /* minimised */
    if (cw != s_bb_w || ch != s_bb_h) {
        ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 0, NULL, NULL);
        s_bound_rt = NULL; s_bound_zt = NULL;
        if (s_bb_rtv) { ID3D11RenderTargetView_Release(s_bb_rtv); s_bb_rtv = NULL; }
        if (FAILED(IDXGISwapChain1_ResizeBuffers(s_chain, 0, cw, ch, DXGI_FORMAT_UNKNOWN, 0))
            || !bb_rtv())
            return;
        s_bb_w = cw; s_bb_h = ch;
    }
    ID3D11DeviceContext_ClearRenderTargetView(s_ctx, s_bb_rtv, black);
    /* 4:3, the console's output, letterboxed into the client area. */
    sx = (float)cw / 4.0f;
    sy = (float)ch / 3.0f;
    k = sx < sy ? sx : sy;
    w = 4.0f * k; h = 3.0f * k;
    blit(t->srv, s_bb_rtv, ((float)cw - w) * 0.5f, ((float)ch - h) * 0.5f, w, h, 1);
    IDXGISwapChain1_Present(s_chain, s_vsync, 0);
}

static void be_present_sync(void)
{
    static int rb_mode = -1;            /* 0 none, 1 async, 2 sync */
    LONGLONG t0 = qpc();
    int own, mode;
    Target *t = s_last_drawn;

    if (!s_dev || s_failed || !t) return;
    if (rb_mode < 0) {
        const char *e = getenv("VH_READBACK");
        rb_mode = getenv("VH_NO_READBACK") ? 0 : (e && !strcmp(e, "sync")) ? 2 : 1;
    }
    own = presenter_ready();
    mode = rb_mode;
    if (!own && mode == 1)
        mode = 2;                       /* the toolkit window shows guest memory now */
    if (mode)
        target_readback(t, mode == 2);
    if (own)
        present_frame(t);
    s_t_sync += qpc() - t0;
}

static void be_flip(void)
{
    static DWORD t0;
    DWORD now = GetTickCount();
    s_stat_flips++;
    if (!t0) t0 = now;
    if (now - t0 >= 10000) {
        LARGE_INTEGER f;
        double ms, nf = s_stat_flips ? (double)s_stat_flips : 1.0;
        QueryPerformanceFrequency(&f);
        ms = 1000.0 / (double)f.QuadPart / nf;
        fprintf(stderr, "[D3D11] %.1f fps, %llu draws, %llu tris, %llu clears in %.1f s"
                " | per frame ms: draw %.2f (tex %.2f) clear %.2f sync %.2f\n",
                s_stat_flips * 1000.0 / (now - t0), s_stat_draws, s_stat_tris, s_stat_clears,
                (now - t0) / 1000.0, s_t_draw * ms, s_t_tex * ms, s_t_clear * ms, s_t_sync * ms);
        s_stat_flips = s_stat_draws = s_stat_tris = s_stat_clears = 0;
        s_t_draw = s_t_tex = s_t_sync = s_t_clear = 0;
        t0 = now;
    }
}

static const Nv2aBackend s_backend = { be_clear, be_draw, be_flip };

void gabriel_d3d11_backend_register(void)
{
    nv2a_backend_register_with_present_sync(&s_backend, be_present_sync);
    fprintf(stderr, "[D3D11] NV2A back end registered (VH_RENDERER=cpu for the CPU rasteriser)\n");
}
