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
 *   - The same surface is copied back into guest memory a flip or more later
 *     (never waiting for the GPU: a busy copy is retried at the next flip),
 *     so frame dumps and any guest code reading the frame see it. A surface
 *     the guest changed behind our back (hash differs from our last readback)
 *     is uploaded on bind.
 *   - VH_SCALE=N (1-6, default 1 = original 640x480; or VH_RES=720p|1080p|1440p|4k) renders every surface at
 *     N times its size; readback downsamples, uploads upsample.
 *
 * Switches: VH_PRESENT=toolkit leaves presentation to the toolkit window
 * (then the readback is synchronous, as it needs the frame at the flip);
 * VH_READBACK=wait waits for a busy copy (the only behaviour up to 0.1.3),
 * VH_READBACK=sync forces the synchronous readback; VH_NO_READBACK=1 skips
 * it (diagnostic: guest memory and dumps go stale). VH_GPU=default takes the
 * adapter Windows hands out instead of the fast one, VH_GPU=warp Microsoft's
 * software one (a second opinion on the picture); VH_D3D_DEBUG=1 logs what
 * the runtime's validation says (needs Windows' "Graphics Tools" feature).
 *
 * Everything runs on the executor's poll thread, one call at a time; the
 * device is created lazily on the first call.
 *
 * Register combiners: when the executor hands over the combiner interface
 * (Nv2aBatch.ex: specular, fog factor and all four stages' coordinates per
 * vertex, plus the combiner state), a second pixel shader evaluates the
 * NV2A combiners per pixel -- a line-for-line port of the toolkit's
 * nv2a_combiner.c (itself after xemu's psh.c), with the stage fetch modes of
 * rc_stage_fetch (none, 2D/3D projective, cube map, pass-through, clip
 * plane). Batches without it (pre-transformed, or a title that never
 * programmed the combiners) take the old path: stage 0 x diffuse.
 * VH_NO_RC=1 forces the old path (comparison). Not modelled: bump-env and
 * dot-product stage modes (read zero, as on the CPU path).
 */
#define COBJMACROS
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d11.h>
#include <d3d11sdklayers.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "nv2a_backend.h"
#include "vh_device_policy.h"
#include "vh_readback_policy.h"
#include "vh_raster_policy.h"
#include "../vh_widescreen.h"

extern ptrdiff_t g_xbox_mem_offset;
extern int vh_native_widescreen_active(void);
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
static ID3D11VertexShader  *s_rc_vs;
static ID3D11PixelShader   *s_rc_ps;
static ID3D11InputLayout   *s_rc_layout;
static ID3D11Buffer        *s_vbx, *s_rc_cb;
static UINT                 s_vbx_pos;
static ID3D11ShaderResourceView *s_white, *s_white_cube;
static ID3D11VertexShader  *s_ffp_vs;          /* fixed-function vertex stage */
static ID3D11InputLayout   *s_ffp_layout;
static ID3D11Buffer        *s_ffp_vb, *s_ffp_ib, *s_ffp_cb;
static UINT                 s_ffp_vb_pos, s_ffp_ib_pos;
#define FFP_VB_BYTES (8u << 20)
#define FFP_IB_BYTES (4u << 20)
#define VSH_VB_BYTES (16u << 20)
static ID3D11Buffer        *s_vsh_vb, *s_vsh_cb;   /* vertex programs (draw_vsh) */
static ID3D11VertexShader  *s_blit_vs;
static ID3D11PixelShader   *s_blit_ps;
static ID3D11SamplerState  *s_blit_linear, *s_blit_point;
static UINT                 s_scale = 1;      /* VH_SCALE */
static UINT                 s_scale_min = 0;  /* VH_SCALE_MIN (default 256, 0 = scale everything): targets smaller than this (both sides) stay 1x */

/* Internal scale of a target of this guest size. */
static UINT scale_for(uint32_t w, uint32_t h)
{
    return (s_scale_min && w < s_scale_min && h < s_scale_min) ? 1u : s_scale;
}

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
"  float2 sp = trunc(i.p.xy * 16.0) / 16.0;\n"
"  float x = sp.x * aa.x * inv_rt.x - 1.0;\n"
"  float y = 1.0 - sp.y * aa.y * inv_rt.y;\n"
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

/* Register-combiner pipeline. The constant buffer carries the combiner
 * state as the title programmed it; the shader interprets it. */
typedef struct {
    float    inv_rt[2], aa[2];
    float    zscale_inv, alpha_ref;
    uint32_t alpha_func;
    float    edge;              /* screen positions in (0, edge] are the surface's left or top edge */
    uint32_t cicw[8], aicw[8], cocw[8], aocw[8], f0[8], f1[8];
    uint32_t final0, final1, final_c0, final_c1;
    uint32_t control, stage_program, fog_color, clip_plane_mode;
    float    tex_scale[4][4];   /* xy: coordinate -> normalised; z: 1 cube bound; w: 1 texture bound */
} RcConsts;

/* Screen positions are snapped to 1/16 pixel (trunc), as the NV2A's
 * rasteriser does (xemu vsh.c roundScreenCoords). XDK D3D adds 0.53125 to
 * every screen position; snapped, that is exactly +0.5 -- a pixel centre --
 * so a full-screen quad from x = 0 covers column 0. Unsnapped it started at
 * 0.53, column 0 was never drawn, and the frame kept a stale 1-pixel line at
 * its left edge (and the top row likewise).
 * Above 1x that half pixel is several columns of its own, which such a quad
 * left uncovered: a thin line of the scene beside the black bars of every
 * cutscene. edge_snap() puts what starts there on the edge itself. */
static const char *k_rc_hlsl =
"cbuffer R : register(b0) {\n"
"  float2 inv_rt; float2 aa; float zscale_inv; float alpha_ref; uint alpha_func; float edge;\n"
"  uint4 cicw[2]; uint4 aicw[2]; uint4 cocw[2]; uint4 aocw[2]; uint4 f0c[2]; uint4 f1c[2];\n"
"  uint4 fin; uint4 misc; float4 tex_scale[4]; };\n"
"#ifndef SPEC\n"          /* the generic shader reads the combiner setup per pixel; spec_source() makes it constant */
"#define K_CICW(s) cicw[(s) >> 2][(s) & 3]\n"
"#define K_AICW(s) aicw[(s) >> 2][(s) & 3]\n"
"#define K_COCW(s) cocw[(s) >> 2][(s) & 3]\n"
"#define K_AOCW(s) aocw[(s) >> 2][(s) & 3]\n"
"#define K_FIN0 fin.x\n"
"#define K_FIN1 fin.y\n"
"#define K_CTL misc.x\n"
"#define K_STG misc.y\n"
"#define K_CLIP misc.w\n"
"#define K_AFUNC alpha_func\n"
"#define K_BOUND(st) (tex_scale[st].w != 0)\n"
"#define K_CUBE(st) (tex_scale[st].z != 0)\n"
"#define K_LOOP\n"
"#endif\n"
"struct VI { float3 p : POSITION; float rhw : TEXCOORD1; float4 c : COLOR0; float2 uv : TEXCOORD0;\n"
"  float4 c1 : COLOR1; float fog : TEXCOORD5; float4 t0 : TEXCOORD6; float4 t1 : TEXCOORD7;\n"
"  float4 t2 : TEXCOORD8; float4 t3 : TEXCOORD9; };\n"
"struct VO { float4 p : SV_Position; float4 c0 : COLOR0; float4 c1 : COLOR1; float fog : TEXCOORD5;\n"
"  float4 t0 : TEXCOORD6; float4 t1 : TEXCOORD7; float4 t2 : TEXCOORD8; float4 t3 : TEXCOORD9; };\n"
"float2 edge_snap(float2 p) { return (p > 0.0 && p <= edge) ? 0.0 : p; }\n"
"VO rc_vs(VI i) {\n"
"  VO o; float w = (i.rhw > 0.0 && i.rhw < 1e30) ? 1.0 / i.rhw : 1.0;\n"
"  float2 sp = edge_snap(trunc(i.p.xy * 16.0) / 16.0);\n"
"  float x = sp.x * aa.x * inv_rt.x - 1.0, y = 1.0 - sp.y * aa.y * inv_rt.y;\n"
"  float z = saturate(i.p.z * zscale_inv);\n"
"  o.p = float4(x * w, y * w, z * w, w); o.c0 = i.c; o.c1 = i.c1; o.fog = i.fog;\n"
"  o.t0 = i.t0; o.t1 = i.t1; o.t2 = i.t2; o.t3 = i.t3; return o; }\n"
"Texture2D tx0 : register(t0); Texture2D tx1 : register(t1); Texture2D tx2 : register(t2); Texture2D tx3 : register(t3);\n"
"TextureCube tc0 : register(t4); TextureCube tc1 : register(t5); TextureCube tc2 : register(t6); TextureCube tc3 : register(t7);\n"
"SamplerState sm0 : register(s0); SamplerState sm1 : register(s1); SamplerState sm2 : register(s2); SamplerState sm3 : register(s3);\n"
"uint U8(uint4 a[2], uint s) { return a[s >> 2][s & 3]; }\n"
"float4 unpackc(uint c) { return float4((c >> 16) & 255, (c >> 8) & 255, c & 255, c >> 24) / 255.0; }\n"
"float map_in(float x, uint b) { float p = max(x, 0.0);\n"
"  switch ((b >> 5) & 7) { case 0: return p; case 1: return 1.0 - saturate(x); case 2: return 2.0 * p - 1.0;\n"
"  case 3: return -2.0 * p + 1.0; case 4: return p - 0.5; case 5: return -p + 0.5; case 6: return x; default: return -x; } }\n"
"float map_out(float x, uint m) { switch (m) { case 0x08: return x - 0.5; case 0x10: return x * 2.0;\n"
"  case 0x18: return (x - 0.5) * 2.0; case 0x20: return x * 4.0; case 0x30: return x * 0.5; default: return x; } }\n"
"float3 rd_rgb(float4 R[16], uint b) { float4 r = R[b & 15]; float3 v = (b & 0x10) ? r.aaa : r.rgb;\n"
"  return float3(map_in(v.x, b), map_in(v.y, b), map_in(v.z, b)); }\n"
"float rd_a(float4 R[16], uint b) { float4 r = R[b & 15]; return map_in((b & 0x10) ? r.a : r.b, b); }\n"
"float4 fetch(uint st, float4 tc, Texture2D t2, TextureCube tcb, SamplerState ss, inout bool keep) {\n"
"  uint mode = (K_STG >> (st * 5)) & 31; float4 sc = tex_scale[st];\n"
"  if (mode == 0) return float4(0, 0, 0, 1);\n"
"  if (mode == 1 || mode == 2) { if (!K_BOUND(st)) return 1; float q = tc.w != 0 ? tc.w : 1.0;\n"
"    return t2.Sample(ss, tc.xy / q * sc.xy); }\n"
"  if (mode == 3) { if (!K_BOUND(st)) return 1; if (K_CUBE(st)) return tcb.Sample(ss, tc.xyz);\n"
"    return t2.Sample(ss, tc.xy * sc.xy); }\n"
"  if (mode == 4) return saturate(tc);\n"
"  if (mode == 5) { [unroll] for (uint j = 0; j < 4; j++) { bool ge = (K_CLIP >> (st * 4 + j)) & 1;\n"
"      if (ge ? tc[j] >= 0 : tc[j] < 0) keep = false; } return 0; }\n"
"  return 0; }\n"
"float4 rc_ps(VO i) : SV_Target {\n"
"  float4 R[16]; float4 t[4]; bool keep = true; uint s, k;\n"
"  t[0] = fetch(0, i.t0, tx0, tc0, sm0, keep); t[1] = fetch(1, i.t1, tx1, tc1, sm1, keep);\n"
"  t[2] = fetch(2, i.t2, tx2, tc2, sm2, keep); t[3] = fetch(3, i.t3, tx3, tc3, sm3, keep);\n"
"  if (!keep) discard;\n"
"  [unroll] for (k = 0; k < 16; k++) R[k] = 0;\n"
"  float4 fogc = unpackc(misc.z); R[3] = float4(fogc.b, fogc.g, fogc.r, saturate(i.fog));\n"
"  R[4] = i.c0; R[5] = i.c1; R[8] = t[0]; R[9] = t[1]; R[10] = t[2]; R[11] = t[3];\n"
"  R[12].a = (K_STG & 31) ? t[0].a : 1.0;\n"
"  uint n = min(K_CTL & 255, 8), flags = K_CTL >> 8;\n"
"  K_LOOP for (s = 0; s < n; s++) {\n"
"    uint icw = K_CICW(s), ocw = K_COCW(s), aicw_ = K_AICW(s), aocw_ = K_AOCW(s);\n"
"    uint fl = ocw >> 12, afl = aocw_ >> 12;\n"
"    R[1] = unpackc(U8(f0c, (flags & 0x010) ? s : 0)); R[2] = unpackc(U8(f1c, (flags & 0x100) ? s : 0));\n"
"    bool mux = (flags & 1) ? R[12].a >= 0.5 : ((int(R[12].a * 255.0) & 1) != 0);\n"
"    float3 A = rd_rgb(R, icw >> 24), B = rd_rgb(R, icw >> 16), C = rd_rgb(R, icw >> 8), D = rd_rgb(R, icw);\n"
"    float aA = rd_a(R, aicw_ >> 24), aB = rd_a(R, aicw_ >> 16), aC = rd_a(R, aicw_ >> 8), aD = rd_a(R, aicw_);\n"
"    float3 pab = (fl & 2) ? dot(A, B).xxx : A * B, pcd = (fl & 1) ? dot(C, D).xxx : C * D;\n"
"    float3 sum = (fl & 4) ? (mux ? pcd : pab) : pab + pcd;\n"
"    uint m = fl & 0x38;\n"
"    float3 ab = clamp(float3(map_out(pab.x, m), map_out(pab.y, m), map_out(pab.z, m)), -1, 1);\n"
"    float3 cd = clamp(float3(map_out(pcd.x, m), map_out(pcd.y, m), map_out(pcd.z, m)), -1, 1);\n"
"    float3 ms = clamp(float3(map_out(sum.x, m), map_out(sum.y, m), map_out(sum.z, m)), -1, 1);\n"
"    float apab = aA * aB, apcd = aC * aD, asum = (afl & 4) ? (mux ? apcd : apab) : apab + apcd;\n"
"    uint am = afl & 0x38;\n"
"    float aab = clamp(map_out(apab, am), -1, 1), acd = clamp(map_out(apcd, am), -1, 1), ams = clamp(map_out(asum, am), -1, 1);\n"
"    uint d;\n"
"    d = (ocw >> 4) & 15; if (d) { R[d].rgb = ab; if (fl & 0x80) R[d].a = ab.z; }\n"
"    d = ocw & 15; if (d) { R[d].rgb = cd; if (fl & 0x40) R[d].a = cd.z; }\n"
"    d = (ocw >> 8) & 15; if (d) R[d].rgb = ms;\n"
"    d = (aocw_ >> 4) & 15; if (d) R[d].a = aab;\n"
"    d = aocw_ & 15; if (d) R[d].a = acd;\n"
"    d = (aocw_ >> 8) & 15; if (d) R[d].a = ams;\n"
"    R[0] = 0; }\n"
"  float4 o;\n"
"  if (K_FIN0 || K_FIN1) {\n"
"    uint ff = K_FIN1 & 255; R[1] = unpackc(fin.z); R[2] = unpackc(fin.w);\n"
"    float3 a = (ff & 0x40) ? 1.0 - R[5].rgb : R[5].rgb, b = (ff & 0x20) ? 1.0 - R[12].rgb : R[12].rgb;\n"
"    R[14] = float4((ff & 0x80) ? saturate(a + b) : a + b, 0);\n"
"    float3 E = rd_rgb(R, K_FIN1 >> 24), F = rd_rgb(R, K_FIN1 >> 16); R[15] = float4(E * F, 0);\n"
"    float3 A = rd_rgb(R, K_FIN0 >> 24), B = rd_rgb(R, K_FIN0 >> 16), C = rd_rgb(R, K_FIN0 >> 8), D = rd_rgb(R, K_FIN0);\n"
"    o = float4(D + C * (1.0 - A) + B * A, rd_a(R, K_FIN1 >> 8));\n"
"  } else o = R[12];\n"
"  o = saturate(o);\n"
"  if (K_AFUNC) {\n"
"    float a = round(o.a * 255.0), r = round(alpha_ref * 255.0); bool ok = true;\n"
"    switch (K_AFUNC - 0x200) {\n"
"      case 0: ok = false; break; case 1: ok = a < r; break; case 2: ok = a == r; break; case 3: ok = a <= r; break;\n"
"      case 4: ok = a > r; break; case 5: ok = a != r; break; case 6: ok = a >= r; break; default: ok = true; break; }\n"
"    if (!ok) discard; }\n"
"  return o; }\n"
"cbuffer F : register(b1) {\n"
"  float4 fm[4]; float4 fmv[16]; float4 ftm[16]; float4 ftp[16];\n"
"  float4 lamb[8]; float4 ldif[8]; float4 lspc[8]; float4 lhalf[8]; float4 ldir[8];\n"
"  float4 lfall[8]; float4 lsdir[8]; float4 lpos[8]; float4 latt[8];\n"
"  float4 scamb; float4 emis; float4 specp; float4 eyep; float4 fplane; float4 vpoff; float4 miscf;\n"
"  uint4 ftg[4]; uint4 ftmen; uint4 fctl; uint4 fctl2; uint4 fctl3; };\n"
"struct FI { float4 pos : POSITION; float4 wt : BLENDWEIGHT; float4 nrm : NORMAL; float4 dif : COLOR0;\n"
"  float4 spc : COLOR1; float2 fogv : TEXCOORD4; float4 t0 : TEXCOORD0; float4 t1 : TEXCOORD1;\n"
"  float4 t2 : TEXCOORD2; float4 t3 : TEXCOORD3; };\n"
"struct VOF { float4 p : SV_Position; float4 c0 : COLOR0; float4 c1 : COLOR1; float fog : TEXCOORD5;\n"
"  float4 t0 : TEXCOORD6; float4 t1 : TEXCOORD7; float4 t2 : TEXCOORD8; float4 t3 : TEXCOORD9;\n"
"  float2 cd : SV_ClipDistance0; };\n"
"float4 m4(float4 a, float4 b, float4 c, float4 d, float4 v) { return float4(dot(a, v), dot(b, v), dot(c, v), dot(d, v)); }\n"
"float3 csrc(uint s, float4 dv, float4 sv) { return s == 1 ? dv.rgb : (s == 2 ? sv.rgb : float3(1, 1, 1)); }\n"
"float fogf(float d) { float px = miscf.z, py = miscf.w, f; uint fm_ = fctl3.x;\n"
"  if (fm_ == 0x800 || fm_ == 0x802) f = px + exp2(d * py * 16.0) - 1.5;\n"
"  else if (fm_ == 0x801 || fm_ == 0x803) f = px + exp2(-d * d * py * py * 32.0) - 1.5;\n"
"  else f = px + d * py - 1.0;\n"
"  if (fm_ == 0x802 || fm_ == 0x803 || fm_ == 0x804) f = abs(f);\n"
"  if (isnan(f)) f = 1.0; return saturate(f); }\n"
"void ffp_light(float4 e, float3 n, float4 dv, float4 sv, out float4 d0, out float4 d1) {\n"
"  uint colmat = fctl.z, mask = fctl.y;\n"
"  uint es = colmat & 3, as_ = (colmat >> 2) & 3, ds = (colmat >> 4) & 3, ss = (colmat >> 6) & 3;\n"
"  if (es == 0 || as_ == 0) { float3 add = 0; if (es != 0) add = csrc(es, dv, sv) * emis.xyz;\n"
"    else if (as_ != 0) add = csrc(as_, dv, sv) * emis.xyz; d0.rgb = scamb.xyz + add; }\n"
"  else d0.rgb = csrc(es, dv, sv) + csrc(as_, dv, sv) * emis.xyz;\n"
"  d0.a = ds == 1 ? dv.a : (ds == 2 ? sv.a : scamb.w);\n"
"  d1 = float4(0, 0, 0, sv.a);\n"
"  float3 tpos = e.xyz / (e.w != 0 ? e.w : 1.0);\n"
"  bool leye = ((fctl.w >> 16) & 1) != 0; float3 vpe = 0;\n"
"  if (leye) { float ew = eyep.w != 0 ? eyep.w : 1.0; vpe = eyep.xyz / ew - tpos; float vl = length(vpe); if (vl > 1e-8) vpe /= vl; }\n"
"  float sL = specp.x, sM = specp.y, sN = specp.z;\n"
"  float3 ca = csrc(as_, dv, sv), cdf = csrc(ds, dv, sv), csp = csrc(ss, dv, sv);\n"
"  [loop] for (uint li = 0; li < 8; li++) {\n"
"    uint kind = (mask >> (2 * li)) & 3; if (kind == 0) continue;\n"
"    float att = 1.0; float3 l, h;\n"
"    if (kind == 1) { l = ldir[li].xyz; float ll = length(l); if (ll > 1e-8) l /= ll;\n"
"      if (leye) { h = l + vpe; float hl = length(h); if (hl > 1e-8) h /= hl; } else h = lhalf[li].xyz; }\n"
"    else { l = lpos[li].xyz - tpos; float d = length(l), range = lspc[li].w;\n"
"      if (range > 0 && d > range) continue;\n"
"      if (d > 1e-8) l /= d; float at = latt[li].x + latt[li].y * d + latt[li].z * d * d; att = at != 0 ? 1.0 / at : 1.0;\n"
"      h = l + vpe; float hl = length(h); if (hl > 1e-8) h /= hl;\n"
"      if (kind == 3) { float sd = dot(lsdir[li].xyz, l) + lsdir[li].w;\n"
"        if (sd <= 0) att = 0; else if (sd < 1) { float fL = lfall[li].x, fM = lfall[li].y, fN = lfall[li].z, f = 0;\n"
"          if (sd > -fL) { float den = fM * sd + fN; if (den == 0) f = 1; else if (den > 0) f = saturate((sd + fL) / den); }\n"
"          att *= f; } } }\n"
"    float ndl = max(0.0, dot(n, l)), ndh = max(0.0, dot(n, h)), pf = 0;\n"
"    if (ndl > 0 && ndh > -sL) { float den = sM * ndh + sN; if (den == 0) pf = 10000.0;\n"
"      else if (den > 0) pf = clamp((ndh + sL) / den, 0.0, 10000.0); }\n"
"    d0.rgb += ca * lamb[li].xyz * att + cdf * ldif[li].xyz * (att * ndl);\n"
"    d1.rgb += csp * lspc[li].xyz * (att * pf); } }\n"
"VOF ffp_vs(FI i) {\n"
"  VOF o; uint skin = fctl.x, cnt = 0; bool mix = false;\n"
"  if (skin == 1) { cnt = 2; mix = true; } else if (skin == 2) cnt = 2; else if (skin == 3) { cnt = 3; mix = true; }\n"
"  else if (skin == 4) cnt = 3; else if (skin == 5) { cnt = 4; mix = true; } else if (skin == 6) cnt = 4;\n"
"  float4 pos = i.pos; float3 nin = i.nrm.xyz; bool haven = i.nrm.w != 0;\n"
"  float4 e = 0; float3 n = 0; uint nm = cnt ? cnt : 1; float rest = 1.0;\n"
"  [loop] for (uint k = 0; k < nm; k++) {\n"
"    float w = 1.0;\n"
"    if (cnt) { if (mix && k == cnt - 1) w = rest; else { w = i.wt[k]; rest -= w; } }\n"
"    float4 r0 = fmv[k * 4], r1 = fmv[k * 4 + 1], r2 = fmv[k * 4 + 2], r3 = fmv[k * 4 + 3];\n"
"    e += w * m4(r0, r1, r2, r3, pos);\n"
"    n += w * float3(dot(r0.xyz, nin), dot(r1.xyz, nin), dot(r2.xyz, nin)); }\n"
"  if (haven) { float nl = length(n); if (nl > 1e-8) n /= nl; } else n = float3(0, 0, 1);\n"
"  float4 clip = m4(fm[0], fm[1], fm[2], fm[3], cnt ? e : pos);\n"
"  float4 dv = i.dif, sv = i.spc, d0, d1;\n"
"  bool lit = fctl2.x != 0 && haven;\n"
"  if (lit) { float3 nl = n; if (fctl3.y != 0 && dot(nl, e.xyz) > 0) nl = -nl; ffp_light(e, nl, dv, sv, d0, d1); }\n"
"  else { d0 = dv; d1 = sv; }\n"
"  if (fctl2.y == 0) d1 = float4(0, 0, 0, 1);\n"
"  else { if ((fctl.w & 1) == 0) { if (lit) d0.rgb += d1.rgb; d1 = sv; } if ((fctl.w & 0x20000) == 0) d1.a = 1.0; }\n"
"  o.c0 = saturate(d0); o.c1 = saturate(d1);\n"
"  float4 tc[4] = { i.t0, i.t1, i.t2, i.t3 };\n"
"  float ul = length(e.xyz); float3 u = ul > 1e-8 ? e.xyz / ul : float3(0, 0, 0);\n"
"  float3 r = u - 2.0 * dot(u, n) * n; float sl = length(float3(r.xy, r.z + 1.0)); float smv = sl > 1e-8 ? 1.0 / (2.0 * sl) : 0.0;\n"
"  [unroll] for (uint st = 0; st < 4; st++) {\n"
"    [unroll] for (uint j = 0; j < 4; j++) { uint g = ftg[st][j];\n"
"      if (g == 0x2400) tc[st][j] = dot(ftp[st * 4 + j], e);\n"
"      else if (g == 0x2401) tc[st][j] = dot(ftp[st * 4 + j], pos);\n"
"      else if (g == 0x2402) { if (j < 2) tc[st][j] = r[j] * smv + 0.5; }\n"
"      else if (g == 0x8511) { if (j < 3) tc[st][j] = n[j]; }\n"
"      else if (g == 0x8512) { if (j < 3) tc[st][j] = r[j]; } }\n"
"    if (ftmen[st] != 0) tc[st] = m4(ftm[st * 4], ftm[st * 4 + 1], ftm[st * 4 + 2], ftm[st * 4 + 3], tc[st]); }\n"
"  o.t0 = tc[0]; o.t1 = tc[1]; o.t2 = tc[2]; o.t3 = tc[3];\n"
"  o.fog = 1.0;\n"
"  if (fctl2.z != 0) { uint gm = fctl2.w; float d;\n"
"    if (gm == 1) d = length(e.xyz);\n"
"    else if (gm == 2 || gm == 3) { d = dot(fplane.xyz, e.xyz) + fplane.w; if (gm == 3) d = abs(d); }\n"
"    else d = i.fogv.x;\n"
"    o.fog = fogf(d); }\n"
"  float w = clip.w;\n"
"  float2 scr = (clip.xy / (abs(w) > 1e-30 ? w : 1e-30) + vpoff.xy) * miscf.xy;\n"
"  scr = edge_snap(trunc(scr * 16.0) / 16.0);\n"
"  float sx = scr.x * w, sy = scr.y * w;\n"
"  o.p = float4(sx * aa.x * inv_rt.x - w, w - sy * aa.y * inv_rt.y, (clip.z + vpoff.z * w) * zscale_inv, w);\n"
"  o.cd = float2(clip.z, w - 1e-3);\n"
"  return o; }\n";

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

/* The faster GPU of a machine that has two. NULL when Windows cannot say (before 10 1803) or offers only the software one. */
static IDXGIAdapter1 *fast_adapter(void)
{
    static const GUID iid_factory6 = { 0xc1b6694f, 0xff09, 0x44a9, { 0xb0, 0x3c, 0x77, 0x90, 0x0a, 0x0a, 0x1d, 0x17 } };
    IDXGIFactory6 *fac = NULL;
    IDXGIAdapter1 *ad = NULL;
    DXGI_ADAPTER_DESC1 d;

    if (FAILED(CreateDXGIFactory1(&iid_factory6, (void **)&fac))) return NULL;
    if (FAILED(IDXGIFactory6_EnumAdapterByGpuPreference(fac, 0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                                        &IID_IDXGIAdapter1, (void **)&ad)))
        ad = NULL;
    IDXGIFactory6_Release(fac);
    if (ad && (FAILED(IDXGIAdapter1_GetDesc1(ad, &d)) || (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE))) {
        IDXGIAdapter1_Release(ad);
        ad = NULL;
    }
    return ad;
}

/* An adapter picked by hand goes with TYPE_UNKNOWN; the last two tries are the one Windows hands out. A runtime without
 * feature level 11.1 refuses the whole list, hence the second try of each. */
static HRESULT device_create(UINT flags)
{
    static const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
    int choice = vh_gpu_choice(getenv("VH_GPU")), i;
    IDXGIAdapter1 *ad = choice == VH_GPU_FAST ? fast_adapter() : NULL;
    D3D_DRIVER_TYPE type = choice == VH_GPU_WARP ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE;
    HRESULT hr = E_FAIL;

    for (i = ad ? 0 : 2; i < 4 && FAILED(hr); i++)
        hr = D3D11CreateDevice(i < 2 ? (IDXGIAdapter *)ad : NULL, i < 2 ? D3D_DRIVER_TYPE_UNKNOWN : type, NULL, flags,
                               levels + (i & 1), 2u - (UINT)(i & 1), D3D11_SDK_VERSION, &s_dev, NULL, &s_ctx);
    if (ad) IDXGIAdapter1_Release(ad);
    return hr;
}

/* The GPU and driver a log came from. */
static void log_adapter(void)
{
    IDXGIDevice *dev = NULL;
    IDXGIAdapter *ad = NULL;
    DXGI_ADAPTER_DESC d;
    LARGE_INTEGER v;
    char name[sizeof d.Description / sizeof d.Description[0] * 3];

    v.QuadPart = 0;
    if (SUCCEEDED(ID3D11Device_QueryInterface(s_dev, &IID_IDXGIDevice, (void **)&dev))
        && SUCCEEDED(IDXGIDevice_GetAdapter(dev, &ad)) && SUCCEEDED(IDXGIAdapter_GetDesc(ad, &d))) {
        IDXGIAdapter_CheckInterfaceSupport(ad, &IID_IDXGIDevice, &v);
        if (!WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, name, sizeof name, NULL, NULL))
            strcpy(name, "?");
        fprintf(stderr, "[D3D11] GPU: %s (%04X:%04X), driver %u.%u.%u.%u, %u MB\n", name, d.VendorId, d.DeviceId,
                HIWORD(v.HighPart), LOWORD(v.HighPart), HIWORD(v.LowPart), LOWORD(v.LowPart),
                (unsigned)(d.DedicatedVideoMemory >> 20));
    }
    if (ad) IDXGIAdapter_Release(ad);
    if (dev) IDXGIDevice_Release(dev);
}

/* VH_D3D_DEBUG=1: the runtime's validation messages (warnings and worse), the first three of each kind. */
static ID3D11InfoQueue *s_debug;

static void debug_drain(void)
{
    static struct { int id; unsigned n; } seen[64];
    union { D3D11_MESSAGE m; char raw[4096]; } b;
    UINT64 i, count;

    if (!s_debug) return;
    count = ID3D11InfoQueue_GetNumStoredMessages(s_debug);
    for (i = 0; i < count; i++) {
        SIZE_T len = sizeof b;
        int k = 0;
        if (FAILED(ID3D11InfoQueue_GetMessage(s_debug, i, &b.m, &len)) || b.m.Severity > D3D11_MESSAGE_SEVERITY_WARNING)
            continue;
        while (k < 63 && seen[k].n && seen[k].id != (int)b.m.ID) k++;
        seen[k].id = (int)b.m.ID;
        if (++seen[k].n <= 3 || seen[k].n % 100000u == 0)
            fprintf(stderr, "[D3D11] validation %d x%u severity %d: %.*s\n", (int)b.m.ID, seen[k].n, (int)b.m.Severity,
                    (int)b.m.DescriptionByteLength, b.m.pDescription);
    }
    ID3D11InfoQueue_ClearStoredMessages(s_debug);
}

static int device_up(void)
{
    static const GUID iid_info_queue = { 0x6543dbb6, 0x1b48, 0x42f5, { 0xab, 0x82, 0xe9, 0x7e, 0xc7, 0x43, 0x26, 0xf6 } };
    ID3DBlob *vsb = NULL, *psb = NULL;
    HRESULT hr = E_FAIL;

    if (s_dev && !s_failed) return 1;
    if (s_failed) return 0;
    s_failed = 1;   /* cleared at the end; any early return leaves it set */
    if (getenv("VH_D3D_DEBUG")) {
        hr = device_create(D3D11_CREATE_DEVICE_DEBUG);
        if (FAILED(hr) || FAILED(ID3D11Device_QueryInterface(s_dev, &iid_info_queue, (void **)&s_debug)))
            fprintf(stderr, "[D3D11] no validation layer (0x%08lX)\n", (unsigned long)hr);
    }
    if (FAILED(hr)) hr = device_create(0);
    if (FAILED(hr)) {
        fprintf(stderr, "[D3D11] D3D11CreateDevice failed 0x%08lX\n", (unsigned long)hr);
        return 0;
    }
    log_adapter();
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
        D3D11_INPUT_ELEMENT_DESC el[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 1, DXGI_FORMAT_R32_FLOAT,          0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "COLOR",    0, DXGI_FORMAT_B8G8R8A8_UNORM,     0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 20, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "COLOR",    1, DXGI_FORMAT_B8G8R8A8_UNORM,     1, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 5, DXGI_FORMAT_R32_FLOAT,          1, 4,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 6, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 8,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 7, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 8, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 40, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 9, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 56, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        };
        D3D11_BUFFER_DESC bd = { (VB_BYTES / sizeof(Nv2aVertex)) * sizeof(Nv2aVertexEx),
                                 D3D11_USAGE_DYNAMIC, D3D11_BIND_VERTEX_BUFFER,
                                 D3D11_CPU_ACCESS_WRITE, 0, 0 };
        D3D11_BUFFER_DESC cd = { (sizeof(RcConsts) + 15) & ~15u, D3D11_USAGE_DYNAMIC,
                                 D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
        if (!compile_src(k_rc_hlsl, "rc_vs", "vs_5_0", &vsb)
            || !compile_src(k_rc_hlsl, "rc_ps", "ps_5_0", &psb))
            return 0;
        ID3D11Device_CreateVertexShader(s_dev, ID3D10Blob_GetBufferPointer(vsb),
                                        ID3D10Blob_GetBufferSize(vsb), NULL, &s_rc_vs);
        ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(psb),
                                       ID3D10Blob_GetBufferSize(psb), NULL, &s_rc_ps);
        ID3D11Device_CreateInputLayout(s_dev, el, 10, ID3D10Blob_GetBufferPointer(vsb),
                                       ID3D10Blob_GetBufferSize(vsb), &s_rc_layout);
        ID3D10Blob_Release(vsb);
        ID3D10Blob_Release(psb);
        ID3D11Device_CreateBuffer(s_dev, &bd, NULL, &s_vbx);
        ID3D11Device_CreateBuffer(s_dev, &cd, NULL, &s_rc_cb);
        {
            static const uint32_t white[6] = { 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                               0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu };
            D3D11_SUBRESOURCE_DATA sd[6];
            D3D11_TEXTURE2D_DESC td;
            ID3D11Texture2D *t = NULL;
            int f;
            for (f = 0; f < 6; f++) { sd[f].pSysMem = &white[f]; sd[f].SysMemPitch = 4; sd[f].SysMemSlicePitch = 4; }
            memset(&td, 0, sizeof td);
            td.Width = td.Height = 1; td.MipLevels = 1; td.ArraySize = 1;
            td.Format = DXGI_FORMAT_B8G8R8A8_UNORM; td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_IMMUTABLE; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            if (SUCCEEDED(ID3D11Device_CreateTexture2D(s_dev, &td, sd, &t))) {
                ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)t, NULL, &s_white);
                ID3D11Texture2D_Release(t);
            }
            td.ArraySize = 6; td.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE;
            if (SUCCEEDED(ID3D11Device_CreateTexture2D(s_dev, &td, sd, &t))) {
                ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)t, NULL, &s_white_cube);
                ID3D11Texture2D_Release(t);
            }
        }
        if (!s_rc_vs || !s_rc_ps || !s_rc_layout || !s_vbx || !s_rc_cb || !s_white || !s_white_cube) {
            fprintf(stderr, "[D3D11] combiner pipeline creation failed\n");
            return 0;
        }
    }
    {
        /* The fixed-function vertex stage (Nv2aFfpVertex in, the combiner
         * pixel shader's inputs out). Optional: without it the executor
         * keeps transforming on the CPU. */
        D3D11_INPUT_ELEMENT_DESC el[] = {
            { "POSITION",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0,   D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "BLENDWEIGHT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "NORMAL",      0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "COLOR",       0, DXGI_FORMAT_B8G8R8A8_UNORM,     0, 48,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "COLOR",       1, DXGI_FORMAT_B8G8R8A8_UNORM,     0, 52,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD",    4, DXGI_FORMAT_R32G32_FLOAT,       0, 56,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 64,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD",    1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 80,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD",    2, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 96,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD",    3, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 112, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        };
        D3D11_BUFFER_DESC vd = { FFP_VB_BYTES, D3D11_USAGE_DYNAMIC, D3D11_BIND_VERTEX_BUFFER,
                                 D3D11_CPU_ACCESS_WRITE, 0, 0 };
        D3D11_BUFFER_DESC id = { FFP_IB_BYTES, D3D11_USAGE_DYNAMIC, D3D11_BIND_INDEX_BUFFER,
                                 D3D11_CPU_ACCESS_WRITE, 0, 0 };
        D3D11_BUFFER_DESC cd = { (sizeof(Nv2aFfpConstants) + 15) & ~15u, D3D11_USAGE_DYNAMIC,
                                 D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
        if (compile_src(k_rc_hlsl, "ffp_vs", "vs_5_0", &vsb)) {
            ID3D11Device_CreateVertexShader(s_dev, ID3D10Blob_GetBufferPointer(vsb),
                                            ID3D10Blob_GetBufferSize(vsb), NULL, &s_ffp_vs);
            ID3D11Device_CreateInputLayout(s_dev, el, 10, ID3D10Blob_GetBufferPointer(vsb),
                                           ID3D10Blob_GetBufferSize(vsb), &s_ffp_layout);
            ID3D10Blob_Release(vsb);
            ID3D11Device_CreateBuffer(s_dev, &vd, NULL, &s_ffp_vb);
            ID3D11Device_CreateBuffer(s_dev, &id, NULL, &s_ffp_ib);
            ID3D11Device_CreateBuffer(s_dev, &cd, NULL, &s_ffp_cb);
        }
        if (!s_ffp_vs || !s_ffp_layout || !s_ffp_vb || !s_ffp_ib || !s_ffp_cb) {
            fprintf(stderr, "[D3D11] fixed-function vertex stage unavailable\n");
            s_ffp_vs = NULL;
            nv2a_backend_enable_ffp(0);
        }
    }
    {
        D3D11_BUFFER_DESC vd = { VSH_VB_BYTES, D3D11_USAGE_DYNAMIC, D3D11_BIND_VERTEX_BUFFER,
                                 D3D11_CPU_ACCESS_WRITE, 0, 0 };
        D3D11_BUFFER_DESC cd = { 194 * 16, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER,
                                 D3D11_CPU_ACCESS_WRITE, 0, 0 };
        ID3D11Device_CreateBuffer(s_dev, &vd, NULL, &s_vsh_vb);
        ID3D11Device_CreateBuffer(s_dev, &cd, NULL, &s_vsh_cb);
        if (!s_vsh_vb || !s_vsh_cb || !s_ffp_ib || getenv("RECOMP_VSH_CPU"))
            nv2a_backend_enable_vsh(NULL);
    }
    {
        const char *e = getenv("VH_SCALE");
        int n = e ? atoi(e) : 0;
        if (n <= 0) {   /* VH_RES=480|720|1080|1440|2160 (or 720p, 4k): smallest whole scale of 480 lines that covers it */
            const char *r = getenv("VH_RES");
            int h = r ? atoi(r) : 0;
            if (r && (r[0] == '4' || r[0] == '8') && (r[1] == 'k' || r[1] == 'K')) h = r[0] == '4' ? 2160 : 4320;
            n = h > 0 ? (h + 479) / 480 : 1;
        }
        s_scale = (UINT)(n < 1 ? 1 : n > 6 ? 6 : n);   /* 6x = 3840x2880 */
        e = getenv("VH_SCALE_MIN");
        /* Default 256: the 126x126 shadow map must stay 1x -- at 2x+ the ground came out 35% solid black */
        s_scale_min = (UINT)(e ? (atoi(e) > 0 ? atoi(e) : 0) : 256);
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
        rd.ScissorEnable = TRUE;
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
    fprintf(stderr, "[D3D11] NV2A back end up (internal scale %ux = %ux%u)\n", s_scale,
            640u * s_scale, 480u * s_scale);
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
    UINT sc;                 /* internal scale of this target (scale_for) */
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
/* The last target drawn at the screen's size (the widest seen): what a flip
 * shows. s_last_drawn alone presented Van Helsing's 126x126 shadow map, full
 * screen, whenever the next frame's shadow pass ran before the flip landed
 * (about 1 frame in 20 in the village) -- a black flash. */
static Target     *s_last_screen;
static uint32_t    s_screen_w;
static unsigned long long s_stat_offscreen_flips;
static DepthTarget *s_bound_zt;
static unsigned    s_clock;
static uint32_t   *s_conv;       /* conversion scratch */
static size_t      s_conv_cap;

/* Per-frame render-to-texture counters, printed as [RTT] for every frame VH_PRESENT_DUMP writes (so each dumped
 * frame has a line saying how the small targets -- the 126x126 shadow map -- were drawn and sampled). */
static unsigned s_f_small_draws, s_f_rtt_small, s_f_rtt_feedback, s_f_evicted_tex, s_f_small_new, s_f_small_reup;
static uint32_t s_f_small_va;
static uint32_t s_evicted_va[16];
static int s_rtt_log = -1;              /* VH_RTT_LOG=N: first N small-target creations / samples, with shapes */
static int s_dump_on;                   /* the VH_PRESENT_DUMP flag existed at the last present */
static int rtt_log(void)
{
    if (!s_dump_on) return 0;
    if (s_rtt_log < 0) { const char *e = getenv("VH_RTT_LOG"); s_rtt_log = e ? atoi(e) : 0; }
    return s_rtt_log > 0 ? s_rtt_log-- : 0;
}
static unsigned s_evicted_n;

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
static void set_scissor(LONG x0, LONG y0, LONG x1, LONG y1);
static void blit(ID3D11ShaderResourceView *src, ID3D11RenderTargetView *dst,
                 float x, float y, float w, float h, int linear)
{
    D3D11_VIEWPORT vp = { x, y, w, h, 0, 1 };
    ID3D11ShaderResourceView *none = NULL;
    ID3D11SamplerState *ss = linear ? s_blit_linear : s_blit_point;
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &dst, NULL);
    ID3D11DeviceContext_OMSetBlendState(s_ctx, NULL, NULL, 0xFFFFFFFFu);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, NULL, 0);
    ID3D11DeviceContext_RSSetState(s_ctx, s_rs);        /* not the title's last culling */
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
    set_scissor(0, 0, 16384, 16384);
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
    if (t->sc == 1) {
        ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)t->tex, 0, NULL,
                                              px, t->w * 4, 0);
    } else if (native_get(&s_up, t->w, t->h)) {
        ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_up.tex, 0, NULL,
                                              px, t->w * 4, 0);
        blit(s_up.srv, t->rtv, 0, 0, (float)(t->w * t->sc), (float)(t->h * t->sc), 1);
    }
    t->guest_hash = sparse_hash(t->va, surface_bytes(t));
}

/* ── readback into guest memory ──────────────────────────────────────── */

/* Two staging copies: the flip completes the last one queued and queues the
 * finished surface in the other. While the GPU has not reached that copy the
 * flip leaves both alone (VH_READBACK_SKIP) or waits for it
 * (VH_READBACK_WAIT). Completion finds the target by its generation, so a
 * surface recycled meanwhile is simply skipped. */
typedef struct {
    ID3D11Texture2D *staging;
    UINT w, h;
    unsigned gen;
    int pending;
} Readback;

static Readback s_rb[2];
static unsigned s_rb_next, s_rb_busy_flips;
static unsigned s_target_gen;

/* Zero means the same staging copy is still in flight and must be retried. */
static int readback_complete(Readback *r, UINT flags)
{
    D3D11_MAPPED_SUBRESOURCE m;
    HRESULT hr;
    Target *t = NULL;
    uint32_t x, y;
    int i;
    if (!r->pending) return 1;
    for (i = 0; i < MAX_TARGETS; i++)
        if (s_rt[i].tex && s_rt[i].gen == r->gen) { t = &s_rt[i]; break; }
    if (!t || t->w != r->w || t->h != r->h) {
        r->pending = 0;
        return 1;
    }
    hr = ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)r->staging, 0, D3D11_MAP_READ, flags, &m);
    if (flags && hr == DXGI_ERROR_WAS_STILL_DRAWING) return 0;
    r->pending = 0;
    if (FAILED(hr)) return 1;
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
    return 1;
}

static void readback_enqueue(Readback *r, Target *t)
{
    if (r->pending)
        readback_complete(r, 0);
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
    if (t->sc == 1) {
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
static int readback_try(void *opaque, unsigned slot)
{
    (void)opaque;
    return readback_complete(&s_rb[slot], D3D11_MAP_FLAG_DO_NOT_WAIT);
}

static void readback_queue(void *opaque, unsigned slot)
{
    readback_enqueue(&s_rb[slot], opaque);
}

static void target_readback(Target *t, int mode)
{
    if (!t || !t->tex) return;
    if (mode == VH_READBACK_SYNC) {
        readback_enqueue(&s_rb[0], t);
        readback_complete(&s_rb[0], 0);
        return;
    }
    if (mode == VH_READBACK_SKIP) {
        if (!vh_readback_step(&s_rb_next, readback_try, readback_queue, t))
            ++s_rb_busy_flips;
        return;
    }
    readback_complete(&s_rb[s_rb_next ^ 1], 0);
    readback_enqueue(&s_rb[s_rb_next], t);
    s_rb_next ^= 1;
}

static void target_free(Target *t)
{
    if (t->tex && t->va) s_evicted_va[s_evicted_n++ & 15] = t->va;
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

/* The surface a draw lands on is its address, pitch and format; SET_SURFACE_CLIP is a window onto it and says nothing about
 * its size. Van Helsing narrows the window in the middle of a frame: to 126x126 inside its 128x128 shadow maps, and to
 * 639x340 for the quad that blends the last frame over this one in cutscenes. Taking each window for a surface of its own
 * threw the finished frame away and refilled it from guest memory, frames old: the picture stood still, cycling through the
 * title's three buffers. The texture covers the widest window seen; it only ever grows, and keeps its pixels when it does. */
static Target *target_get(const Nv2aSurface *s)
{
    uint32_t w = s->clip_x + s->width, h = s->clip_y + s->height;
    Target *t = target_find(s->color_va), old;
    D3D11_TEXTURE2D_DESC d;
    int i;

    memset(&old, 0, sizeof old);
    if (t && t->pitch == s->pitch && t->bpp == s->bytes_per_pixel) {
        if (t->w >= w && t->h >= h) {
            if (t != s_bound_rt && sparse_hash(t->va, surface_bytes(t)) != t->guest_hash) {
                /* the guest wrote it behind our back -- checked when the target is
                 * (re)bound, not on every draw into the target already bound */
                if (t->w < 256) s_f_small_reup++;
                target_upload(t);
            }
            t->last_use = ++s_clock;
            return t;
        }
        if (w < t->w) w = t->w;
        if (h < t->h) h = t->h;
        old = *t;
    } else {
        if (!t) {
            t = &s_rt[0];
            for (i = 1; i < MAX_TARGETS && t->tex; i++)
                if (!s_rt[i].tex || s_rt[i].last_use < t->last_use) t = &s_rt[i];
        }
        if (s->width < 256 && rtt_log())
            fprintf(stderr, "[RTT] new target %08X %ux%u pitch %u bpp %u (replacing %08X %ux%u pitch %u bpp %u)\n",
                    s->color_va, w, h, s->pitch, s->bytes_per_pixel, t->va, t->w, t->h, t->pitch, t->bpp);
        if (t == s_last_drawn) s_last_drawn = NULL;
        if (t == s_last_screen) s_last_screen = NULL;
        target_free(t);
    }
    if (t == s_bound_rt) s_bound_rt = NULL;
    memset(t, 0, sizeof *t);
    memset(&d, 0, sizeof d);
    t->sc = scale_for(w, h);
    d.Width = w * t->sc; d.Height = h * t->sc;
    d.MipLevels = 1; d.ArraySize = 1;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &d, NULL, &t->tex))) {
        memset(t, 0, sizeof *t);
        if (old.tex) { *t = old; t->last_use = ++s_clock; return t; }    /* draw into what there is */
        return NULL;
    }
    ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)t->tex, NULL, &t->rtv);
    ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)t->tex, NULL, &t->srv);
    t->va = s->color_va; t->w = w; t->h = h;
    t->pitch = s->pitch; t->bpp = s->bytes_per_pixel;
    t->gen = ++s_target_gen;
    if (t->w < 256) s_f_small_new++;
    target_upload(t);
    if (old.tex) {
        blit(old.srv, t->rtv, 0, 0, (float)(old.w * t->sc), (float)(old.h * t->sc), 1);
        ID3D11ShaderResourceView_Release(old.srv);
        ID3D11RenderTargetView_Release(old.rtv);
        ID3D11Texture2D_Release(old.tex);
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
        d.Width = w * scale_for(w, h); d.Height = h * scale_for(w, h); d.MipLevels = 1; d.ArraySize = 1;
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

/* Every rasteriser state has the scissor on; this is the rectangle last set. */
static void set_scissor(LONG x0, LONG y0, LONG x1, LONG y1)
{
    static D3D11_RECT now;
    D3D11_RECT r = { x0, y0, x1, y1 };
    if (!memcmp(&r, &now, sizeof r)) return;
    now = r;
    ID3D11DeviceContext_RSSetScissorRects(s_ctx, 1, &r);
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
    z = depth_get(zeta_va, t->w, t->h);          /* the surface's size, not the clip's */
    if (t != s_bound_rt || z != s_bound_zt) {
        D3D11_VIEWPORT vp = { 0, 0, (float)(t->w * t->sc), (float)(t->h * t->sc), 0, 1 };
        ID3D11ShaderResourceView *none = NULL;
        ID3D11DeviceContext_PSSetShaderResources(s_ctx, 0, 1, &none);
        ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &t->rtv, z ? z->dsv : NULL);
        ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
        s_bound_rt = t;
        s_bound_zt = z;
    }
    set_scissor((LONG)(s->clip_x * t->sc), (LONG)(s->clip_y * t->sc), (LONG)((s->clip_x + s->width) * t->sc),
                (LONG)((s->clip_y + s->height) * t->sc));
    return 1;
}

/* ── textures ────────────────────────────────────────────────────────── */

typedef struct {
    uint32_t offset, w, h, pitch, color, palette, cube;
    uint64_t hash;
    ID3D11Texture2D *tex;
    ID3D11ShaderResourceView *srv;
    unsigned last_use;
    UINT mips;
    unsigned epoch;          /* s_tex_epoch when the hash was last checked */
} TexEntry;

#define MAX_TEX 512
static TexEntry s_tex[MAX_TEX];
static unsigned long long s_stat_tex_new, s_stat_tex_changed;

static uint32_t tex_bytes_estimate(const Nv2aTexture *t)
{
    if (t->cube && t->face_stride) return t->face_stride * 6;
    if (t->face_stride) return t->face_stride;      /* exact: one face with its mips */
    if (t->pitch) return t->pitch * t->height;
    return t->width * t->height * 4 > 0x400000u ? 0x400000u : t->width * t->height;
}

/* Texture lookups happen per stage per draw (thousands a frame): a
 * direct-mapped index in front of the LRU table, and the content hash checked
 * once per frame per texture (s_tex_epoch moves on at every flip). A title
 * rewriting a texture between two draws of the same frame shows the old
 * contents for that frame. */
static unsigned s_tex_epoch = 1;
static TexEntry *s_tex_index[1024];

static int tex_key_match(const TexEntry *c, const Nv2aTexture *t)
{
    return c->tex && c->offset == t->offset && c->w == t->width && c->h == t->height
        && c->pitch == t->pitch && c->color == t->color && c->palette == t->palette
        && c->cube == (t->cube && t->face_stride ? 1u : 0u);
}

static ID3D11ShaderResourceView *texture_srv(const Nv2aTexture *t)
{
    TexEntry *e = NULL, *lru = &s_tex[0];
    uint64_t h;
    int i;
    unsigned slot = ((t->offset >> 7) ^ (t->offset >> 17) ^ t->color) & 1023u;
    Target *rt = target_find(t->offset);

    if (rt) {                                    /* render-to-texture */
        if (rt == s_bound_rt) {                  /* feedback: sample nothing */
            s_f_rtt_feedback++;
            if (rt->w < 256 && rtt_log())
                fprintf(stderr, "[RTT] feedback %08X as tex %ux%u fmt %02X while drawing it\n", t->offset, t->width, t->height, t->color);
            return NULL;
        }
        if (rt->w < 256) {
            s_f_rtt_small++; s_f_small_va = rt->va;
            if (rtt_log())
                fprintf(stderr, "[RTT] sample %08X as tex %ux%u fmt %02X pitch %u texel_coords %u -> target %ux%u pitch %u%s\n",
                        t->offset, t->width, t->height, t->color, t->pitch, t->texel_coords, rt->w, rt->h, rt->pitch,
                        rt == s_bound_rt ? " (BOUND)" : "");
        }
        return rt->srv;
    }
    for (i = 0; i < 16; i++)
        if (s_evicted_va[i] && s_evicted_va[i] == t->offset) { s_f_evicted_tex++; break; }
    if (!t->width || !t->height || t->width > 4096 || t->height > 4096)
        return NULL;
    {
        TexEntry *c = s_tex_index[slot];
        if (c && tex_key_match(c, t) && c->epoch == s_tex_epoch) {
            c->last_use = ++s_clock;
            return c->srv;
        }
    }
    h = sparse_hash(t->offset, tex_bytes_estimate(t));
    if (t->palette)
        h ^= sparse_hash(t->palette, 1024) * 31u;
    if (s_tex_index[slot] && tex_key_match(s_tex_index[slot], t))
        e = s_tex_index[slot];
    else
        for (i = 0; i < MAX_TEX; i++) {
            TexEntry *c = &s_tex[i];
            if (tex_key_match(c, t)) { e = c; break; }
            if (!c->tex) lru = c;
            else if (lru->tex && c->last_use < lru->last_use) lru = c;
        }
    if (e && e->hash == h) {
        e->last_use = ++s_clock;
        e->epoch = s_tex_epoch;
        s_tex_index[slot] = e;
        return e->srv;
    }
    if (!e) {
        /* the fast path may have skipped the LRU scan */
        for (i = 0; i < MAX_TEX; i++) {
            TexEntry *c = &s_tex[i];
            if (!c->tex) { lru = c; break; }
            if (lru->tex && c->last_use < lru->last_use) lru = c;
        }
    }
    s_tex_index[slot] = NULL;
    {
        /* DXT1/3/5 are BC1/2/3 block for block: upload the title's own blocks
         * and mip chain instead of decoding every texel on the CPU (most of
         * this game's textures are DXT1). VH_NO_BC=1 decodes as before. */
        static int no_bc = -1;
        DXGI_FORMAT bf = DXGI_FORMAT_UNKNOWN;
        uint32_t bb = 0;
        if (no_bc < 0) no_bc = getenv("VH_NO_BC") != NULL;
        if (!no_bc && !t->texel_coords && !(t->width & 3) && !(t->height & 3)) {
            if (t->color == 0x0C) { bf = DXGI_FORMAT_BC1_UNORM; bb = 8; }
            else if (t->color == 0x0E) { bf = DXGI_FORMAT_BC2_UNORM; bb = 16; }
            else if (t->color == 0x0F) { bf = DXGI_FORMAT_BC3_UNORM; bb = 16; }
        }
        if (bb) {
            uint32_t cube = (t->cube && t->face_stride) ? 1u : 0u, faces = cube ? 6u : 1u, f, lv;
            uint32_t levels = t->levels ? t->levels : 1, maxl = 1;
            D3D11_TEXTURE2D_DESC d;
            while ((t->width >> maxl) || (t->height >> maxl)) maxl++;
            if (levels > maxl) levels = maxl;
            if (e && e->mips != levels) {          /* same key, different chain */
                ID3D11ShaderResourceView_Release(e->srv);
                ID3D11Texture2D_Release(e->tex);
                memset(e, 0, sizeof *e);
                e = NULL;
            }
            if (e) s_stat_tex_changed++; else s_stat_tex_new++;
            if (!e) {
                e = lru;
                if (e->srv) ID3D11ShaderResourceView_Release(e->srv);
                if (e->tex) ID3D11Texture2D_Release(e->tex);
                memset(e, 0, sizeof *e);
                memset(&d, 0, sizeof d);
                d.Width = t->width; d.Height = t->height; d.MipLevels = levels; d.ArraySize = faces;
                d.Format = bf; d.SampleDesc.Count = 1;
                d.Usage = D3D11_USAGE_DEFAULT;
                d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                d.MiscFlags = cube ? D3D11_RESOURCE_MISC_TEXTURECUBE : 0;
                if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &d, NULL, &e->tex))) {
                    memset(e, 0, sizeof *e);
                    return NULL;
                }
                ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)e->tex, NULL, &e->srv);
                e->offset = t->offset; e->w = t->width; e->h = t->height;
                e->pitch = t->pitch; e->color = t->color; e->palette = t->palette; e->cube = cube;
                e->mips = levels;
            }
            for (f = 0; f < faces; f++) {
                uint32_t off = t->offset + f * t->face_stride;
                for (lv = 0; lv < levels; lv++) {
                    uint32_t w = t->width >> lv, hh = t->height >> lv, bw, bh;
                    if (!w) w = 1;
                    if (!hh) hh = 1;
                    bw = (w + 3) / 4; bh = (hh + 3) / 4;
                    ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)e->tex,
                                                          f * levels + lv, NULL, GUEST(off), bw * bb, 0);
                    off += bw * bh * bb;
                }
            }
            e->hash = h;
            e->last_use = ++s_clock;
            e->epoch = s_tex_epoch;
            s_tex_index[slot] = e;
            return e->srv;
        }
    }
    {
        uint32_t cube = (t->cube && t->face_stride) ? 1u : 0u, faces = cube ? 6u : 1u, f;
        size_t face_px = (size_t)t->width * t->height;
        uint32_t *px = scratch(face_px * faces);
        D3D11_TEXTURE2D_DESC d;
        if (!px)
            return NULL;
        for (f = 0; f < faces; f++) {
            Nv2aTexture face = *t;
            face.offset = t->offset + f * t->face_stride;
            face.cube = 0;
            if (!nv2a_backend_decode_texture(&face, px + f * face_px))
                return NULL;
        }
        if (e) s_stat_tex_changed++; else s_stat_tex_new++;
        {
            static int lg = -1;
            if (lg < 0) { const char *v = getenv("VH_TEX_LOG"); lg = v ? atoi(v) : 0; }
            if (lg > 0 && e) {
                lg--;
                fprintf(stderr, "[D3D11] tex changed %08X %ux%u fmt %02X pitch %u pal %08X cube %u levels %u\n",
                        t->offset, t->width, t->height, t->color, t->pitch, t->palette, t->cube, t->levels);
            }
        }
        if (!e) {
            e = lru;
            if (e->srv) ID3D11ShaderResourceView_Release(e->srv);
            if (e->tex) ID3D11Texture2D_Release(e->tex);
            memset(e, 0, sizeof *e);
            memset(&d, 0, sizeof d);
            d.Width = t->width; d.Height = t->height; d.MipLevels = 0; d.ArraySize = faces;
            d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1;
            d.Usage = D3D11_USAGE_DEFAULT;
            d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            d.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS | (cube ? D3D11_RESOURCE_MISC_TEXTURECUBE : 0);
            if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &d, NULL, &e->tex))) {
                memset(e, 0, sizeof *e);
                return NULL;
            }
            ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)e->tex, NULL, &e->srv);
            e->offset = t->offset; e->w = t->width; e->h = t->height;
            e->pitch = t->pitch; e->color = t->color; e->palette = t->palette; e->cube = cube;
            ID3D11Texture2D_GetDesc(e->tex, &d);
            e->mips = d.MipLevels;
        }
        for (f = 0; f < faces; f++)
            ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)e->tex,
                                                  f * e->mips, NULL,
                                                  px + f * face_px, t->width * 4, 0);
        ID3D11DeviceContext_GenerateMips(s_ctx, e->srv);
        e->hash = h;
        e->last_use = ++s_clock;
        e->epoch = s_tex_epoch;
        s_tex_index[slot] = e;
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
static StateEntry s_blend_cache[MAX_STATE], s_depth_cache[MAX_STATE], s_samp_cache[MAX_STATE], s_raster_cache[MAX_STATE];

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

/* VH_OFFSET_STATS=1: how many pixels pass the depth test in the draws the title gives a polygon offset (its shadows), one
 * line per frame, from occlusion queries read some frames later without waiting. A shadow that fights the ground for the
 * same depth (VH-006) shows as a count that is low and jumps from frame to frame. */
#define OFFSET_QUERIES 64
typedef struct { ID3D11Query *q[OFFSET_QUERIES]; int n, closed; unsigned frame; } OffsetQueries;
static OffsetQueries s_offq[6];
static unsigned s_offq_open, s_offq_read, s_offq_frame;
static int s_offset_stats = -1, s_offset_draw;

/* The rasterizer state with the title's polygon offset (D3D ZBIAS) and face culling.
 *
 * Offset: Van Helsing lays its projected shadows over the ground with ZBIAS 2 (factor -0.5, units -2): without it shadow and
 * ground land on the same depth and the shadow flickers and breaks into stripes (VH-006). D3D11's bias has the same formula,
 * in units of this back end's 24-bit depth, so a 16-bit surface's units are rescaled; the slope is per real pixel here, `sc`
 * times smaller than per console pixel.
 *
 * Culling: SET_CULL_FACE picks the side to drop and SET_FRONT_FACE the winding of a front face on screen (0x900 clockwise,
 * 0x901 counter-clockwise), as D3D11 defines them. It needs strips whose triangles all wind the same way, so main.c turns
 * RECOMP_STRIP_ALT_WINDING on.
 *
 * VH_NO_POLY_OFFSET=1 and VH_NO_CULL=1 ignore them (comparison). */
static ID3D11RasterizerState *raster_state(const Nv2aRenderState *r, UINT sc)
{
    static int no_offset = -1, no_cull;
    uint32_t key[6] = { 1, 0, 0, 0, 0, 0 };
    float slope = 0;
    ID3D11RasterizerState *s;
    D3D11_RASTERIZER_DESC d;
    if (no_offset < 0) {
        no_offset = getenv("VH_NO_POLY_OFFSET") != NULL;
        no_cull = getenv("VH_NO_CULL") != NULL;
    }
    if (!no_offset && r->poly_offset_enable) {
        slope = vh_slope_bias(r->poly_offset_factor, sc);
        key[1] = (uint32_t)vh_depth_bias(r->poly_offset_units, r->depth_max);
        memcpy(&key[2], &slope, 4);
    }
    if (!no_cull && (key[3] = (uint32_t)vh_cull_side(r->cull_enable, r->cull_face)) != VH_CULL_NONE)
        key[4] = (uint32_t)vh_front_is_ccw(r->front_face);
    if (!key[1] && !key[2] && !key[3])
        return s_rs;
    if ((s = (ID3D11RasterizerState *)state_lookup(s_raster_cache, key)))
        return s;
    fprintf(stderr, "[D3D11] raster state: depth bias %d slope %g, cull %s (SET_CULL_FACE %X, SET_FRONT_FACE %X)\n",
            (int)(int32_t)key[1], slope, key[3] == VH_CULL_NONE ? "none" : key[3] == VH_CULL_FRONT ? "front" : "back",
            r->cull_face, r->front_face);
    memset(&d, 0, sizeof d);
    d.FillMode = D3D11_FILL_SOLID;
    d.CullMode = key[3] == VH_CULL_NONE ? D3D11_CULL_NONE : key[3] == VH_CULL_FRONT ? D3D11_CULL_FRONT : D3D11_CULL_BACK;
    d.FrontCounterClockwise = key[4] != 0;
    d.DepthClipEnable = FALSE;
    d.ScissorEnable = TRUE;
    d.DepthBias = (INT)(int32_t)key[1];
    d.SlopeScaledDepthBias = slope;
    if (FAILED(ID3D11Device_CreateRasterizerState(s_dev, &d, &s)))
        return s_rs;
    state_store(s_raster_cache, key, s);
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
    uint32_t key[6] = { t->addr_u, t->addr_v, mag == 1 ? 1u : 0u,
                        t->border ? t->border_color : 0u, t->border, 0 };
    ID3D11SamplerState *s;
    D3D11_SAMPLER_DESC d;
    if ((s = (ID3D11SamplerState *)state_lookup(s_samp_cache, key)))
        return s;
    memset(&d, 0, sizeof d);
    d.Filter = key[2] ? D3D11_FILTER_MIN_MAG_MIP_POINT : D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    d.AddressU = map_addr(t->addr_u);
    d.AddressV = map_addr(t->addr_v);
    d.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    if (t->border) {
        d.BorderColor[0] = ((t->border_color >> 16) & 0xFF) / 255.0f;
        d.BorderColor[1] = ((t->border_color >> 8) & 0xFF) / 255.0f;
        d.BorderColor[2] = (t->border_color & 0xFF) / 255.0f;
        d.BorderColor[3] = (t->border_color >> 24) / 255.0f;
    }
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
static LONGLONG s_t_draw, s_t_tex, s_t_sync, s_t_clear, s_t_readback, s_t_present;
static LONGLONG s_t_dxgi_present;
static unsigned s_dxgi_present_calls;
static LONGLONG qpc(void) { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }

static void be_draw(const Nv2aSurface *s, const Nv2aBatch *b);

/* A clear of part of the surface. D3D11 clears whole views only, so a quad writes the values, whatever was there. */
static void clear_part(const Nv2aSurface *s, const Nv2aRenderState *rs, uint32_t flags, uint32_t argb, uint32_t zstencil)
{
    static const int right[6] = { 0, 1, 0, 1, 1, 0 }, low[6] = { 0, 0, 1, 0, 1, 1 };
    Nv2aRenderState r;
    Nv2aVertex v[6];
    Nv2aBatch b;
    int i;

    memset(&r, 0, sizeof r);
    memset(v, 0, sizeof v);
    memset(&b, 0, sizeof b);
    r.zeta_va = rs->zeta_va;
    r.color_mask = (flags & 0xF0u) ? 0x01010101u : 0;
    r.depth_max = 16777215.0f;
    r.depth_test_enable = r.depth_write = flags & 1u;
    r.depth_func = r.stencil_func = 0x207;                                  /* GL_ALWAYS */
    r.stencil_enable = (flags >> 1) & 1u;
    r.stencil_ref = zstencil & 0xFFu;
    r.stencil_func_mask = r.stencil_write_mask = 0xFFu;
    r.stencil_fail = r.stencil_zfail = r.stencil_zpass = 0x1E01;            /* GL_REPLACE */
    for (i = 0; i < 6; i++) {
        v[i].x = (float)(s->clip_x + (right[i] ? s->width : 0)) / (float)(s->aa_sx ? s->aa_sx : 1);
        v[i].y = (float)(s->clip_y + (low[i] ? s->height : 0)) / (float)(s->aa_sy ? s->aa_sy : 1);
        v[i].z = (float)(zstencil >> 8);
        v[i].rhw = 1.0f;
        v[i].diffuse = argb;
    }
    b.vertices = v; b.count = 6; b.state = &r;
    be_draw(s, &b);
}

static void be_clear(const Nv2aSurface *s, const Nv2aRenderState *rs,
                     uint32_t flags, uint32_t argb, uint32_t zstencil)
{
    LONGLONG t0 = qpc();
    if (!device_up() || !bind_surface(s, rs->zeta_va))
        return;
    if (s->clear_x0 || s->clear_y0 || s->clear_x1 < s_bound_rt->w || s->clear_y1 < s_bound_rt->h) {
        Nv2aSurface part = *s;
        uint32_t x1 = s->clear_x1 < s_bound_rt->w ? s->clear_x1 : s_bound_rt->w;
        uint32_t y1 = s->clear_y1 < s_bound_rt->h ? s->clear_y1 : s_bound_rt->h;
        if (s->clear_x0 >= x1 || s->clear_y0 >= y1)
            return;
        part.clip_x = s->clear_x0; part.width = x1 - s->clear_x0;
        part.clip_y = s->clear_y0; part.height = y1 - s->clear_y0;
        clear_part(&part, rs, flags, argb, zstencil);
        s_stat_clears++;
        return;
    }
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

/* Copy n vertices of `stride` bytes into a dynamic ring buffer; returns the
 * byte offset they landed at, or ~0u. */
static UINT vb_put(ID3D11Buffer *vb, UINT *pos, UINT cap, const void *src, UINT bytes)
{
    D3D11_MAPPED_SUBRESOURCE m;
    D3D11_MAP mode = D3D11_MAP_WRITE_NO_OVERWRITE;
    UINT at;
    if (*pos + bytes > cap) { *pos = 0; mode = D3D11_MAP_WRITE_DISCARD; }
    if (FAILED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)vb, 0, mode, 0, &m)))
        return ~0u;
    memcpy((uint8_t *)m.pData + *pos, src, bytes);
    ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)vb, 0);
    at = *pos;
    *pos += (bytes + 15) & ~15u;
    return at;
}

static void set_output_state(const Nv2aRenderState *r)
{
    ID3D11BlendState *bs = blend_state(r);
    ID3D11DepthStencilState *ds;
    float bf[4] = { ((r->blend_color >> 16) & 0xFF) / 255.0f, ((r->blend_color >> 8) & 0xFF) / 255.0f,
                    (r->blend_color & 0xFF) / 255.0f, ((r->blend_color >> 24) & 0xFF) / 255.0f };
    if ((r->blend_src == 0x8003 || r->blend_src == 0x8004
         || r->blend_dst == 0x8003 || r->blend_dst == 0x8004))
        bf[0] = bf[1] = bf[2] = bf[3];
    ID3D11DeviceContext_OMSetBlendState(s_ctx, bs, bf, 0xFFFFFFFFu);
    ds = depth_state(r, s_bound_zt != NULL);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, ds, r->stencil_ref & 0xFF);
    ID3D11DeviceContext_RSSetState(s_ctx, raster_state(r, s_bound_rt ? s_bound_rt->sc : 1));
    s_offset_draw = r->poly_offset_enable != 0;
}

/* Around one draw call: begin = 1 before it, 0 after. */
static void offset_query(int begin)
{
    static const D3D11_QUERY_DESC desc = { D3D11_QUERY_OCCLUSION, 0 };
    OffsetQueries *f = &s_offq[s_offq_open];
    if (s_offset_stats <= 0 || !s_offset_draw || f->closed || f->n >= OFFSET_QUERIES) return;
    if (!f->q[f->n] && FAILED(ID3D11Device_CreateQuery(s_dev, &desc, &f->q[f->n]))) {
        s_offset_stats = 0;
        return;
    }
    if (begin)
        ID3D11DeviceContext_Begin(s_ctx, (ID3D11Asynchronous *)f->q[f->n]);
    else
        ID3D11DeviceContext_End(s_ctx, (ID3D11Asynchronous *)f->q[f->n++]);
}

static void offset_stats_frame(void)
{
    OffsetQueries *f = &s_offq[s_offq_open];
    if (s_offset_stats < 0) s_offset_stats = getenv("VH_OFFSET_STATS") != NULL;
    if (!s_offset_stats) return;
    s_offq_frame++;
    if (!f->closed) {
        f->closed = 1;
        f->frame = s_offq_frame;
        s_offq_open = (s_offq_open + 1) % 6;
    }
    while ((f = &s_offq[s_offq_read])->closed) {
        UINT64 sum = 0, px;
        int i;
        for (i = 0; i < f->n; i++) {
            if (ID3D11DeviceContext_GetData(s_ctx, (ID3D11Asynchronous *)f->q[i], &px, sizeof px, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK)
                return;
            sum += px;
        }
        if (f->n)
            fprintf(stderr, "[OFFSET] frame %u: %d draws, %llu pixels\n", f->frame, f->n, (unsigned long long)sum);
        f->n = f->closed = 0;
        s_offq_read = (s_offq_read + 1) % 6;
    }
}

static unsigned long long s_stat_rc_draws;

/* ---- one pixel shader per combiner setup (VH-012) ----
 *
 * rc_ps interprets the register combiners: an indexed register file, a loop and a switch per input, for every pixel, plus a
 * `discard` that keeps the GPU from rejecting hidden pixels early. At 1x that is nothing; at 4x (16 times the pixels) the
 * skeleton fight ran at 24-32 fps waiting for the GPU. The same HLSL with the setup as constants folds to the few
 * instructions the title asked for. Shaders compile on a worker thread and the generic one draws until each is ready, so a new
 * setup costs no hitch. Lookup is O(1) per draw (hash table, plus the previous draw's key). VH_PS_GENERIC=1: only rc_ps. */
typedef struct {
    uint32_t cicw[8], aicw[8], cocw[8], aocw[8];
    uint32_t final0, final1, control, stage_program, clip_plane_mode, alpha_func, tex_flags, used;
} SpecKey;
typedef struct { SpecKey key; volatile LONG state; ID3D11PixelShader *ps; } SpecPs;   /* state: 0 building, 1 ready, -2 failed */
#define SPEC_MAX 1024                           /* a power of two; full: the generic shader */
static SpecPs s_spec[SPEC_MAX];
static int s_spec_queue[SPEC_MAX], s_spec_qn, s_spec_count;
static CRITICAL_SECTION s_spec_lock;
static CONDITION_VARIABLE s_spec_cv;
static volatile LONG s_spec_built, s_spec_failed;
static unsigned long long s_stat_spec_draws;

/* The parts of the setup that change the code, unused ones zeroed so equivalent setups share a shader. */
static void spec_key(SpecKey *q, const RcConsts *k)
{
    uint32_t n = k->control & 255, i;
    memset(q, 0, sizeof *q);
    if (n > 8) n = 8;
    for (i = 0; i < n; i++) {
        q->cicw[i] = k->cicw[i]; q->aicw[i] = k->aicw[i];
        q->cocw[i] = k->cocw[i]; q->aocw[i] = k->aocw[i];
    }
    q->control = n | (k->control & 0x11100u);    /* stage count; mux on MSB, per-stage factor 0 / 1 */
    q->final0 = k->final0; q->final1 = k->final1;
    q->stage_program = k->stage_program & 0xFFFFFu;
    q->alpha_func = k->alpha_func;
    q->used = 1;
    for (i = 0; i < 4; i++) {
        uint32_t mode = (k->stage_program >> (i * 5)) & 31;
        if (mode == 5) q->clip_plane_mode |= k->clip_plane_mode & (0xFu << (i * 4));
        if (mode >= 1 && mode <= 3 && k->tex_scale[i][3] != 0) q->tex_flags |= 1u << i;
        if (mode == 3 && k->tex_scale[i][2] != 0) q->tex_flags |= 16u << i;
    }
}

static char *spec_source(const SpecKey *q)
{
    static const char *const name[4] = { "CICW", "AICW", "COCW", "AOCW" };
    const uint32_t *arr[4] = { q->cicw, q->aicw, q->cocw, q->aocw };
    size_t cap = strlen(k_rc_hlsl) + 2048, at;
    char *src = (char *)malloc(cap);
    int i;
    if (!src) return NULL;
    at = (size_t)snprintf(src, cap, "#define SPEC 1\n");
    for (i = 0; i < 4; i++)
        at += (size_t)snprintf(src + at, cap - at, "static const uint S_%s[8] = { %uu, %uu, %uu, %uu, %uu, %uu, %uu, %uu };\n"
                               "#define K_%s(s) S_%s[s]\n", name[i], arr[i][0], arr[i][1], arr[i][2], arr[i][3], arr[i][4],
                               arr[i][5], arr[i][6], arr[i][7], name[i], name[i]);
    at += (size_t)snprintf(src + at, cap - at,
                           "#define K_FIN0 %uu\n#define K_FIN1 %uu\n#define K_CTL %uu\n#define K_STG %uu\n#define K_CLIP %uu\n"
                           "#define K_AFUNC %uu\n#define K_BOUND(st) (((%uu >> (st)) & 1) != 0)\n"
                           "#define K_CUBE(st) (((%uu >> ((st) + 4)) & 1) != 0)\n#define K_LOOP [unroll]\n",
                           q->final0, q->final1, q->control, q->stage_program, q->clip_plane_mode, q->alpha_func,
                           q->tex_flags, q->tex_flags);
    if (at >= cap || at + strlen(k_rc_hlsl) + 1 > cap) { free(src); return NULL; }
    memcpy(src + at, k_rc_hlsl, strlen(k_rc_hlsl) + 1);
    return src;
}

static DWORD WINAPI spec_worker(LPVOID p)
{
    (void)p;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    for (;;) {
        SpecPs *g;
        ID3DBlob *blob = NULL;
        char *src;
        EnterCriticalSection(&s_spec_lock);
        while (!s_spec_qn)
            SleepConditionVariableCS(&s_spec_cv, &s_spec_lock, INFINITE);
        g = &s_spec[s_spec_queue[--s_spec_qn]];          /* the newest first: it is on screen now */
        LeaveCriticalSection(&s_spec_lock);
        src = spec_source(&g->key);
        if (src && compile_src(src, "rc_ps", "ps_5_0", &blob)) {
            ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob), NULL, &g->ps);
            ID3D10Blob_Release(blob);
        }
        free(src);
        InterlockedIncrement(g->ps ? &s_spec_built : &s_spec_failed);
        InterlockedExchange(&g->state, g->ps ? 1 : -2);
    }
    return 0;
}

/* The shader for this setup, or the generic one while it is being built. */
static ID3D11PixelShader *spec_ps(const RcConsts *k)
{
    static int on = -1;
    static SpecPs *last;
    SpecKey q;
    const uint32_t *w = (const uint32_t *)&q;
    uint32_t h = 2166136261u, i;
    SpecPs *g = NULL;

    if (on < 0) {
        on = getenv("VH_PS_GENERIC") == NULL;
        if (on) {
            HANDLE t;
            InitializeCriticalSection(&s_spec_lock);
            InitializeConditionVariable(&s_spec_cv);
            t = CreateThread(NULL, 0, spec_worker, NULL, 0, NULL);
            if (t) CloseHandle(t); else on = 0;
        }
    }
    if (!on) return s_rc_ps;
    spec_key(&q, k);
    if (last && !memcmp(&last->key, &q, sizeof q)) {
        g = last;
    } else {
        for (i = 0; i < sizeof q / 4; i++) h = (h ^ w[i]) * 16777619u;
        h ^= h >> 15;
        for (i = 0; i < SPEC_MAX; i++, h++) {
            g = &s_spec[h & (SPEC_MAX - 1)];
            if (!g->key.used || !memcmp(&g->key, &q, sizeof q)) break;
        }
        if (!g->key.used) {
            if (s_spec_count >= SPEC_MAX - 1) return s_rc_ps;     /* keep one slot free: the probe above ends there */
            s_spec_count++;
            g->key = q;
            EnterCriticalSection(&s_spec_lock);
            s_spec_queue[s_spec_qn++] = (int)(g - s_spec);
            LeaveCriticalSection(&s_spec_lock);
            WakeConditionVariable(&s_spec_cv);
        }
        last = g;
    }
    if (g->state != 1) return s_rc_ps;
    s_stat_spec_draws++;
    return g->ps;
}

/* Combiner constants, textures, shaders and output state for one batch. */
static int rc_bind(const Nv2aSurface *s, const Nv2aBatch *b, ID3D11VertexShader *vs,
                   ID3D11InputLayout *layout)
{
    const Nv2aRenderState *r = b->state;
    const Nv2aCombiner *rc = b->combiner;
    D3D11_MAPPED_SUBRESOURCE m;
    RcConsts k;
    ID3D11ShaderResourceView *srv2[4], *srvc[4];
    ID3D11SamplerState *ss[4];
    int st;
    LONGLONG tt;

    memset(&k, 0, sizeof k);
    k.inv_rt[0] = 2.0f / (float)s_bound_rt->w;
    k.inv_rt[1] = 2.0f / (float)s_bound_rt->h;
    k.aa[0] = (float)(s->aa_sx ? s->aa_sx : 1);
    k.aa[1] = (float)(s->aa_sy ? s->aa_sy : 1);
    k.zscale_inv = 1.0f / (r->depth_max > 1.0f ? r->depth_max : 16777215.0f);
    k.alpha_func = r->alpha_test_enable ? (r->alpha_func ? r->alpha_func : 0x207) : 0;
    k.alpha_ref = (float)(r->alpha_ref & 0xFF) / 255.0f;
    k.edge = s_bound_rt->sc > 1 ? 0.5f : 0.0f;
    memcpy(k.cicw, rc->color_icw, sizeof k.cicw);
    memcpy(k.aicw, rc->alpha_icw, sizeof k.aicw);
    memcpy(k.cocw, rc->color_ocw, sizeof k.cocw);
    memcpy(k.aocw, rc->alpha_ocw, sizeof k.aocw);
    memcpy(k.f0, rc->factor0, sizeof k.f0);
    memcpy(k.f1, rc->factor1, sizeof k.f1);
    k.final0 = rc->final0; k.final1 = rc->final1;
    k.final_c0 = rc->final_c0; k.final_c1 = rc->final_c1;
    k.control = rc->control; k.stage_program = rc->stage_program;
    k.fog_color = b->fog_color; k.clip_plane_mode = b->clip_plane_mode;

    tt = qpc();
    for (st = 0; st < 4; st++) {
        const Nv2aTexture *t = b->stages[st];
        uint32_t mode = (rc->stage_program >> (st * 5)) & 0x1F;
        ID3D11ShaderResourceView *v = NULL;
        srv2[st] = s_white;
        srvc[st] = s_white_cube;
        ss[st] = s_blit_linear;
        if (!t || mode == 0 || mode > 3)
            continue;                       /* no texture read by this stage */
        v = texture_srv(t);
        if (!v)
            continue;                       /* samples white, as on the CPU path */
        ss[st] = sampler_state(t);
        k.tex_scale[st][3] = 1.0f;
        if (t->cube && t->face_stride && !target_find(t->offset)) {
            srvc[st] = v;
            k.tex_scale[st][2] = 1.0f;
        } else {
            srv2[st] = v;
            k.tex_scale[st][0] = t->texel_coords ? 1.0f / (float)t->width : 1.0f;
            k.tex_scale[st][1] = t->texel_coords ? 1.0f / (float)t->height : 1.0f;
        }
    }
    s_t_tex += qpc() - tt;

    if (FAILED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)s_rc_cb, 0,
                                       D3D11_MAP_WRITE_DISCARD, 0, &m)))
        return 0;
    memcpy(m.pData, &k, sizeof k);
    ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)s_rc_cb, 0);

    ID3D11DeviceContext_IASetInputLayout(s_ctx, layout);
    ID3D11DeviceContext_VSSetShader(s_ctx, vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(s_ctx, spec_ps(&k), NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(s_ctx, 0, 1, &s_rc_cb);
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 0, 1, &s_rc_cb);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 0, 4, srv2);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 4, 4, srvc);
    ID3D11DeviceContext_PSSetSamplers(s_ctx, 0, 4, ss);
    set_output_state(r);
    return 1;
}

/* The register-combiner path: two vertex streams, four stages. */
static void draw_rc(const Nv2aSurface *s, const Nv2aBatch *b)
{
    uint32_t done = 0;

    if (!rc_bind(s, b, s_rc_vs, s_rc_layout))
        return;
    while (done < b->count) {
        UINT cap_v = (VB_BYTES / sizeof(Nv2aVertex)) / 3 * 3 - 6;
        UINT n = b->count - done;
        UINT o0, o1, strides[2] = { sizeof(Nv2aVertex), sizeof(Nv2aVertexEx) }, offs[2];
        ID3D11Buffer *vbs[2] = { s_vb, s_vbx };
        if (n > cap_v) n = cap_v;
        o0 = vb_put(s_vb, &s_vb_pos, VB_BYTES, b->vertices + done, n * sizeof(Nv2aVertex));
        o1 = vb_put(s_vbx, &s_vbx_pos, (VB_BYTES / sizeof(Nv2aVertex)) * sizeof(Nv2aVertexEx),
                    b->ex + done, n * sizeof(Nv2aVertexEx));
        if (o0 == ~0u || o1 == ~0u)
            return;
        offs[0] = o0; offs[1] = o1;
        ID3D11DeviceContext_IASetVertexBuffers(s_ctx, 0, 2, vbs, strides, offs);
        offset_query(1);
        ID3D11DeviceContext_Draw(s_ctx, n, 0);
        offset_query(0);
        done += n;
    }
    s_stat_rc_draws++;
}

/* An untransformed fixed-function batch: the vertex stage runs in ffp_vs,
 * the pixels through the same combiner shader as draw_rc. */
static unsigned long long s_stat_ffp_draws;
static int rc_bind(const Nv2aSurface *s, const Nv2aBatch *b, ID3D11VertexShader *vs,
                   ID3D11InputLayout *layout);

static float row_dot(const float *r, const float *v)
{
    return r[0] * v[0] + r[1] * v[1] + r[2] * v[2] + r[3] * v[3];
}

/* Native 16:9: the horizontal scale for a full-screen quad the title laid out for 4:3 (vh_wide_quad_scale), and the
 * quad's centre in surface pixels. 1 for everything else, and always in the original 4:3 layout. */
static float wide_quad_scale(const Nv2aSurface *s, const Nv2aBatch *b, float *centre)
{
    const Nv2aFfpBatch *f = b->ffp;
    const Nv2aFfpConstants *k = f->k;
    const Nv2aTexture *t = b->stages[0];
    const float width = (float)(s_bound_rt->w / (s->aa_sx ? s->aa_sx : 1));      /* the surface, not the clip */
    const float height = (float)(s_bound_rt->h / (s->aa_sy ? s->aa_sy : 1));
    float quad[4] = { 1e9f, -1e9f, 1e9f, -1e9f }, uv[4] = { 1e9f, -1e9f, 1e9f, -1e9f };
    int movie, copy;
    uint32_t i;

    if (f->nvertices != 4 || k->ctl[0] || b->state->depth_test_enable || !t || !vh_native_widescreen_active())
        return 1.0f;
    movie = t->color == 0x24 || t->color == 0x25;           /* YUV: only the movie player uses it */
    copy = t->texel_coords && (float)t->width == width && (float)t->height == height && target_find(t->offset);
    if (!movie && !copy)
        return 1.0f;
    for (i = 0; i < 4; i++) {
        const float *p = f->vertices[i].pos, *a = f->vertices[i].tex[0], *q = k->texmat[0];
        const float w = row_dot(k->composite + 12, p);
        const float x = row_dot(k->composite, p) / w + k->vp_off[0];
        const float y = row_dot(k->composite + 4, p) / w + k->vp_off[1];
        const float u = k->texmat_enable[0] ? row_dot(q, a) : a[0];
        const float v = k->texmat_enable[0] ? row_dot(q + 4, a) : a[1];
        if (x < quad[0]) quad[0] = x;
        if (x > quad[1]) quad[1] = x;
        if (y < quad[2]) quad[2] = y;
        if (y > quad[3]) quad[3] = y;
        if (u < uv[0]) uv[0] = u;
        if (u > uv[1]) uv[1] = u;
        if (v < uv[2]) uv[2] = v;
        if (v > uv[3]) uv[3] = v;
    }
    copy = copy && vh_wide_near(uv[0], 0.0f) && vh_wide_near(uv[1], width) && vh_wide_near(uv[2], 0.0f) &&
           vh_wide_near(uv[3], height);
    *centre = (quad[0] + quad[1]) * 0.5f;
    return vh_wide_quad_scale(quad, width, height, copy, movie);
}

static void draw_ffp(const Nv2aSurface *s, const Nv2aBatch *b)
{
    const Nv2aFfpBatch *f = b->ffp;
    D3D11_MAPPED_SUBRESOURCE m;
    UINT vbytes = f->nvertices * (UINT)sizeof(Nv2aFfpVertex);
    UINT ibytes = f->nindices * 4u;
    UINT vo, io, stride = sizeof(Nv2aFfpVertex);
    float centre = 0.0f, scale = wide_quad_scale(s, b, &centre);

    if (!s_ffp_vs || vbytes > FFP_VB_BYTES || ibytes > FFP_IB_BYTES)
        return;
    if (!rc_bind(s, b, s_ffp_vs, s_ffp_layout))
        return;
    if (FAILED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)s_ffp_cb, 0,
                                       D3D11_MAP_WRITE_DISCARD, 0, &m)))
        return;
    memcpy(m.pData, f->k, sizeof *f->k);
    if (scale != 1.0f)
        vh_wide_scale_x(((Nv2aFfpConstants *)m.pData)->composite, f->k->composite, f->k->composite + 12, scale,
                        centre, f->k->vp_off[0]);
    ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)s_ffp_cb, 0);
    vo = vb_put(s_ffp_vb, &s_ffp_vb_pos, FFP_VB_BYTES, f->vertices, vbytes);
    io = vb_put(s_ffp_ib, &s_ffp_ib_pos, FFP_IB_BYTES, f->indices, ibytes);
    if (vo == ~0u || io == ~0u)
        return;
    ID3D11DeviceContext_VSSetConstantBuffers(s_ctx, 1, 1, &s_ffp_cb);
    ID3D11DeviceContext_IASetVertexBuffers(s_ctx, 0, 1, &s_ffp_vb, &stride, &vo);
    ID3D11DeviceContext_IASetIndexBuffer(s_ctx, s_ffp_ib, DXGI_FORMAT_R32_UINT, io);
    offset_query(1);
    ID3D11DeviceContext_DrawIndexed(s_ctx, f->nindices, 0, 0);
    offset_query(0);
    s_stat_ffp_draws++;
}


/* ---- the title's vertex programs on the GPU (nv2a_backend_enable_vsh) ----
 *
 * The executor hands over each program once as HLSL (nv2a_vsh_interp.c
 * writes it, a function vp_main returning this file's VOF) and then batches
 * of raw inputs plus the 192 constants. Programs compile on a worker thread:
 * until one is ready its batches stay on the CPU path, so a new program costs
 * no hitch, only a few frames of the old speed. */
#define VSH_PROGRAMS 1024
typedef struct {
    uint64_t hash;
    volatile LONG state;            /* 0 building, 1 ready, -2 failed */
    uint32_t nused;
    char *src;
    ID3D11VertexShader *vs;
    ID3D11InputLayout *layout;
} VshProg;
static VshProg s_vsh[VSH_PROGRAMS];
static UINT s_vsh_vb_pos;
static CRITICAL_SECTION s_vsh_lock;
static CONDITION_VARIABLE s_vsh_cv;
static int s_vsh_queue[VSH_PROGRAMS], s_vsh_qn;
static unsigned long long s_stat_vsh_draws;
static volatile LONG s_vsh_built, s_vsh_failed;

static const char *k_vsh_prelude =
"cbuffer PV : register(b2) { float4 c[192]; float4 pmisc; uint4 pctl; };\n"
"float4 cr(int k) { return (k < 0 || k >= 192) ? c[0] : c[k]; }\n"
"float pfog(float d) { if (pctl.x == 0) return 1.0; float px = pmisc.z, py = pmisc.w, f; uint fm_ = pctl.y;\n"
"  if (isinf(d)) return (fm_ == 0x801 || fm_ == 0x802 || fm_ == 0x803) ? 0.0 : 1.0;\n"
"  if (fm_ == 0x800 || fm_ == 0x802) f = px + exp2(d * py * 16.0) - 1.5;\n"
"  else if (fm_ == 0x801 || fm_ == 0x803) f = px + exp2(-d * d * py * py * 32.0) - 1.5;\n"
"  else f = px + d * py - 1.0;\n"
"  if (fm_ == 0x802 || fm_ == 0x803 || fm_ == 0x804) f = abs(f);\n"
"  if (isnan(f)) f = 1.0; return saturate(f); }\n";

static VshProg *vsh_find(uint64_t hash, int insert)
{
    uint32_t i = (uint32_t)(hash ^ (hash >> 32)) & (VSH_PROGRAMS - 1), n;
    for (n = 0; n < VSH_PROGRAMS; n++, i = (i + 1) & (VSH_PROGRAMS - 1)) {
        if (s_vsh[i].hash == hash)
            return &s_vsh[i];
        if (!s_vsh[i].hash)
            return insert ? &s_vsh[i] : NULL;
    }
    return NULL;
}

static DWORD WINAPI vsh_worker(LPVOID p)
{
    (void)p;
    for (;;) {
        VshProg *g;
        ID3DBlob *blob = NULL;
        D3D11_INPUT_ELEMENT_DESC el[16];
        uint32_t j;
        int ok = 0;

        EnterCriticalSection(&s_vsh_lock);
        while (!s_vsh_qn)
            SleepConditionVariableCS(&s_vsh_cv, &s_vsh_lock, INFINITE);
        g = &s_vsh[s_vsh_queue[--s_vsh_qn]];
        LeaveCriticalSection(&s_vsh_lock);

        if (compile_src(g->src, "vp_main", "vs_5_0", &blob)) {
            ID3D11Device_CreateVertexShader(s_dev, ID3D10Blob_GetBufferPointer(blob),
                                            ID3D10Blob_GetBufferSize(blob), NULL, &g->vs);
            for (j = 0; j < g->nused; j++) {
                el[j].SemanticName = "ATTR";
                el[j].SemanticIndex = j;
                el[j].Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
                el[j].InputSlot = 0;
                el[j].AlignedByteOffset = 16 * j;
                el[j].InputSlotClass = D3D11_INPUT_PER_VERTEX_DATA;
                el[j].InstanceDataStepRate = 0;
            }
            if (g->nused)
                ID3D11Device_CreateInputLayout(s_dev, el, g->nused, ID3D10Blob_GetBufferPointer(blob),
                                               ID3D10Blob_GetBufferSize(blob), &g->layout);
            ID3D10Blob_Release(blob);
            ok = g->vs && (g->layout || !g->nused);
        }
        free(g->src);
        g->src = NULL;
        if (ok) InterlockedIncrement(&s_vsh_built);
        else InterlockedIncrement(&s_vsh_failed);
        InterlockedExchange(&g->state, ok ? 1 : -2);
    }
    return 0;
}

static int vsh_prepare(uint64_t hash, uint32_t nused, const char *src)
{
    static int started;
    VshProg *g = vsh_find(hash, 0);
    size_t a, b, c;

    if (g)
        return (int)g->state;
    if (!src)
        return -1;
    g = vsh_find(hash, 1);
    if (!g)
        return -2;                                  /* table full: CPU */
    g->hash = hash;
    g->nused = nused;
    if (!*src || nused > 16 || !s_dev) {
        g->state = -2;
        return -2;
    }
    a = strlen(k_rc_hlsl); b = strlen(k_vsh_prelude); c = strlen(src);
    g->src = (char *)malloc(a + b + c + 1);
    if (!g->src) { g->state = -2; return -2; }
    memcpy(g->src, k_rc_hlsl, a);
    memcpy(g->src + a, k_vsh_prelude, b);
    memcpy(g->src + a + b, src, c + 1);
    g->state = 0;
    if (!started) {
        started = 1;
        InitializeCriticalSection(&s_vsh_lock);
        InitializeConditionVariable(&s_vsh_cv);
        CloseHandle(CreateThread(NULL, 0, vsh_worker, NULL, 0, NULL));
    }
    EnterCriticalSection(&s_vsh_lock);
    s_vsh_queue[s_vsh_qn++] = (int)(g - s_vsh);
    LeaveCriticalSection(&s_vsh_lock);
    WakeConditionVariable(&s_vsh_cv);
    return 0;
}

static void draw_vsh(const Nv2aSurface *s, const Nv2aBatch *b)
{
    const Nv2aVshBatch *v = b->vsh;
    VshProg *g = vsh_find(v->hash, 0);
    D3D11_MAPPED_SUBRESOURCE m;
    UINT stride = v->nused ? v->nused * 16u : 16u;
    UINT vbytes = v->nvertices * stride, ibytes = v->nindices * 4u, vo = 0, io;

    if (!g || g->state != 1 || !s_vsh_vb || !s_vsh_cb || ibytes > FFP_IB_BYTES)
        return;
    if (v->nused && vbytes > VSH_VB_BYTES)
        return;
    if (!rc_bind(s, b, g->vs, g->layout))
        return;
    if (FAILED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)s_vsh_cb, 0,
                                       D3D11_MAP_WRITE_DISCARD, 0, &m)))
        return;
    memcpy(m.pData, v->c, 192 * 16);
    memcpy((uint8_t *)m.pData + 192 * 16, v->misc, 16);
    memcpy((uint8_t *)m.pData + 193 * 16, v->ctl, 16);
    ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)s_vsh_cb, 0);
    if (v->nused) {
        vo = vb_put(s_vsh_vb, &s_vsh_vb_pos, VSH_VB_BYTES, v->inputs, vbytes);
        if (vo == ~0u)
            return;
    }
    io = vb_put(s_ffp_ib, &s_ffp_ib_pos, FFP_IB_BYTES, v->indices, ibytes);
    if (io == ~0u)
        return;
    ID3D11DeviceContext_VSSetConstantBuffers(s_ctx, 2, 1, &s_vsh_cb);
    ID3D11DeviceContext_IASetVertexBuffers(s_ctx, 0, 1, &s_vsh_vb, &stride, &vo);
    ID3D11DeviceContext_IASetIndexBuffer(s_ctx, s_ffp_ib, DXGI_FORMAT_R32_UINT, io);
    offset_query(1);
    ID3D11DeviceContext_DrawIndexed(s_ctx, v->nindices, 0, 0);
    offset_query(0);
    s_stat_vsh_draws++;
}

static void be_draw(const Nv2aSurface *s, const Nv2aBatch *b)
{
    const Nv2aRenderState *r = b->state;
    D3D11_MAPPED_SUBRESOURCE m;
    Consts k;
    ID3D11ShaderResourceView *srv = NULL;
    uint32_t done = 0;
    LONGLONG t0 = qpc(), tt;
    static int no_rc = -1;

    if (!b->count || !device_up() || !bind_surface(s, r->zeta_va))
        return;
    if (no_rc < 0)
        no_rc = getenv("VH_NO_RC") != NULL;
    if (b->ffp) {
        draw_ffp(s, b);
        goto done_draw;
    }
    if (b->vsh) {
        draw_vsh(s, b);
        goto done_draw;
    }
    if (b->ex && b->combiner && !no_rc) {
        draw_rc(s, b);
        goto done_draw;
    }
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
    if (srv && b->texture->cube && b->texture->face_stride && !target_find(b->texture->offset))
        srv = NULL;                     /* a cube map: this path samples 2D only */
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
    ID3D11DeviceContext_IASetInputLayout(s_ctx, s_layout);
    ID3D11DeviceContext_VSSetShader(s_ctx, s_vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(s_ctx, s_ps, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(s_ctx, 0, 1, &s_cb);
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 0, 1, &s_cb);
    set_output_state(r);

    while (done < b->count) {
        UINT cap_v = (VB_BYTES / sizeof(Nv2aVertex)) / 3 * 3 - 6;
        UINT n = b->count - done, o, stride = sizeof(Nv2aVertex);
        if (n > cap_v) n = cap_v;
        o = vb_put(s_vb, &s_vb_pos, VB_BYTES, b->vertices + done, n * sizeof(Nv2aVertex));
        if (o == ~0u)
            return;
        ID3D11DeviceContext_IASetVertexBuffers(s_ctx, 0, 1, &s_vb, &stride, &o);
        offset_query(1);
        ID3D11DeviceContext_Draw(s_ctx, n, 0);
        offset_query(0);
        done += n;
    }
done_draw:
    if (s_bound_rt && s_bound_rt->w < 256) { s_f_small_draws++; s_f_small_va = s_bound_rt->va; }
    s_last_drawn = s_bound_rt;
    if (s_bound_rt && s_bound_rt->w >= s_screen_w) {
        s_screen_w = s_bound_rt->w;
        s_last_screen = s_bound_rt;
    }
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
    IDXGIDevice1 *dxdev = NULL;
    IDXGIAdapter *ad = NULL;
    IDXGIFactory2 *fac = NULL;
    DXGI_SWAP_CHAIN_DESC1 d;
    UINT queue = vh_frame_queue(getenv("VH_FRAME_QUEUE"));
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
    d.BufferCount = VH_BACK_BUFFERS;
    d.Scaling = DXGI_SCALING_STRETCH;
    d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    d.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    hr = ID3D11Device_QueryInterface(s_dev, &IID_IDXGIDevice1, (void **)&dxdev);
    if (SUCCEEDED(hr)) hr = IDXGIDevice1_SetMaximumFrameLatency(dxdev, queue);
    if (SUCCEEDED(hr)) hr = IDXGIDevice1_GetAdapter(dxdev, &ad);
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
    if (dxdev) IDXGIDevice1_Release(dxdev);
    if (FAILED(hr)) {
        fprintf(stderr, "[D3D11] swap chain failed (0x%08lX): the toolkit window presents\n",
                (unsigned long)hr);
        if (s_chain) { IDXGISwapChain1_Release(s_chain); s_chain = NULL; }
        s_present_mode = 0;
        xbox_FramebufferWindowSetExternal(0);
        return 0;
    }
    fprintf(stderr, "[D3D11] presenting on the window (%ux%u back buffer, internal %ux, vsync %s, queue %u)\n",
            s_bb_w, s_bb_h, s_scale, s_vsync ? "on" : "off", queue);
    return 1;
}


/* VH_PRESENT_DUMP=<flag file>: while the file exists, every presented frame
 * is written as <flag file>_NNNNN.bmp straight from the target the window
 * shows (at its internal scale), plus its va -- what the player saw, frame by frame.
 * The toolkit's RECOMP_FB_DUMP_FLIPS reads guest memory, which the async
 * readback fills one flip late, so its sequences flicker on their own. */
static int present_dump(const Target *t)
{
    static const char *flag = (const char *)-1;
    static ID3D11Texture2D *st;
    static UINT sw, sh;                 /* real (scaled) size of the target */
    static unsigned n;
    D3D11_MAPPED_SUBRESOURCE m;
    char path[600];
    FILE *f;
    UINT y;

    if (flag == (const char *)-1) flag = getenv("VH_PRESENT_DUMP");
    if (!flag) return 0;
    f = fopen(flag, "rb");
    s_dump_on = f != NULL;
    if (!f) return 0;
    fclose(f);
    if (!st || sw != t->w * t->sc || sh != t->h * t->sc) {
        D3D11_TEXTURE2D_DESC d;
        if (st) ID3D11Texture2D_Release(st);
        st = NULL;
        memset(&d, 0, sizeof d);
        d.Width = t->w * t->sc; d.Height = t->h * t->sc; d.MipLevels = 1; d.ArraySize = 1;
        d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1;
        d.Usage = D3D11_USAGE_STAGING; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &d, NULL, &st))) return 0;
        sw = t->w * t->sc; sh = t->h * t->sc;
    }
    ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)st, (ID3D11Resource *)t->tex);
    if (FAILED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)st, 0, D3D11_MAP_READ, 0, &m))) return 0;
    fprintf(stderr, "[RTT] dump %05u: small-target draws %u, sampled %u, feedback %u, evicted-addr tex %u, small new %u, small re-upload %u, va %08X\n",
            n, s_f_small_draws, s_f_rtt_small, s_f_rtt_feedback, s_f_evicted_tex, s_f_small_new, s_f_small_reup, s_f_small_va);
    snprintf(path, sizeof path, "%s_%05u_%08X.bmp", flag, n++, t->va);
    f = fopen(path, "wb");
    if (f) {
        uint32_t rowb = sw * 4, img = rowb * sh, hdr[13];
        uint16_t bm = 0x4D42;
        memset(hdr, 0, sizeof hdr);
        hdr[0] = 54 + img; hdr[2] = 54; hdr[3] = 40; hdr[4] = sw; hdr[5] = sh;
        hdr[6] = 1 | (32u << 16); hdr[8] = img;
        fwrite(&bm, 2, 1, f); fwrite(hdr, 4, 13, f);
        for (y = 0; y < sh; y++)
            fwrite((uint8_t *)m.pData + (size_t)(sh - 1 - y) * m.RowPitch, 1, rowb, f);
        fclose(f);
    }
    ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)st, 0);
    return 1;
}

/* VH_ASPECT: how the 4:3 frame fills a window of another shape.
 *   fit     (default) the console's 4:3, black bars at the sides of a wide window
 *   stretch fills the window, the picture is widened (circles become ovals)
 *   zoom    fills the window keeping proportions, cropping the top and bottom
 *   blur    4:3 in the middle, a blurred copy of the frame behind it where the bars were
 *   native  fit an anamorphic frame to 16:9 once the title's native camera mode is active */
enum { ASPECT_FIT, ASPECT_STRETCH, ASPECT_ZOOM, ASPECT_BLUR };
static int s_aspect = -1;
static Native s_bg1, s_bg2, s_bg3;

static void aspect_init(void)
{
    const char *e = getenv("VH_ASPECT");
    s_aspect = ASPECT_FIT;
    if (!e) return;
    if (!_stricmp(e, "stretch")) s_aspect = ASPECT_STRETCH;
    else if (!_stricmp(e, "zoom")) s_aspect = ASPECT_ZOOM;
    else if (!_stricmp(e, "blur")) s_aspect = ASPECT_BLUR;
    fprintf(stderr, "[D3D11] VH_ASPECT=%s\n", e);
}

/* VH_GPU_TIME=1: the GPU's time from the first command of a frame to its last (before Present), from timestamp queries in a
 * ring read a few frames later without waiting. It includes any gap in which the GPU waited for this thread, so it is the
 * GPU's cost only where the frame is GPU-bound. Queue: frames handed over and not finished yet, counted after each Present;
 * a pad press shows up that many frames later. */
typedef struct { ID3D11Query *span, *a, *b; int state; } GpuTimer;     /* 0 free, 1 open, 2 closed, result pending */
static GpuTimer s_gt[6];
static unsigned s_gt_open, s_gt_read, s_gpu_frames, s_gt_queued, s_gt_looks;
static double s_gpu_ms;

static void gpu_timer(int begin)
{
    static int on = -1;
    GpuTimer *g;
    if (on < 0) {
        const char *e = getenv("VH_GPU_TIME");
        D3D11_QUERY_DESC d = { D3D11_QUERY_TIMESTAMP_DISJOINT, 0 }, t = { D3D11_QUERY_TIMESTAMP, 0 };
        int i;
        on = e && *e == '1';
        for (i = 0; on && i < 6; i++)
            if (FAILED(ID3D11Device_CreateQuery(s_dev, &d, &s_gt[i].span)) || FAILED(ID3D11Device_CreateQuery(s_dev, &t, &s_gt[i].a))
                || FAILED(ID3D11Device_CreateQuery(s_dev, &t, &s_gt[i].b)))
                on = 0;
    }
    if (!on) return;
    g = &s_gt[s_gt_open];
    if (!begin) {
        if (g->state != 1) return;
        ID3D11DeviceContext_End(s_ctx, (ID3D11Asynchronous *)g->b);
        ID3D11DeviceContext_End(s_ctx, (ID3D11Asynchronous *)g->span);
        g->state = 2;
        s_gt_open = (s_gt_open + 1) % 6;
        return;
    }
    while (s_gt[s_gt_read].state == 2) {
        GpuTimer *r = &s_gt[s_gt_read];
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj;
        UINT64 ta, tb;
        if (ID3D11DeviceContext_GetData(s_ctx, (ID3D11Asynchronous *)r->span, &dj, sizeof dj, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK
            || ID3D11DeviceContext_GetData(s_ctx, (ID3D11Asynchronous *)r->a, &ta, sizeof ta, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK
            || ID3D11DeviceContext_GetData(s_ctx, (ID3D11Asynchronous *)r->b, &tb, sizeof tb, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK)
            break;
        if (!dj.Disjoint && dj.Frequency && tb > ta) {
            s_gpu_ms += (double)(tb - ta) * 1000.0 / (double)dj.Frequency;
            s_gpu_frames++;
        }
        r->state = 0;
        s_gt_read = (s_gt_read + 1) % 6;
    }
    s_gt_queued += (s_gt_open + 6 - s_gt_read) % 6;
    s_gt_looks++;
    if (g->state) return;                       /* every slot still in flight: this frame goes unmeasured */
    ID3D11DeviceContext_Begin(s_ctx, (ID3D11Asynchronous *)g->span);
    ID3D11DeviceContext_End(s_ctx, (ID3D11Asynchronous *)g->a);
    g->state = 1;
}

/* The driver can take the GPU away (hang, crash, update). The picture stops there while the game goes on, so the log must say it. */
static void note_present(HRESULT hr)
{
    static int told;
    if (SUCCEEDED(hr) || told) return;
    told = 1;
    fprintf(stderr, "[D3D11] Present failed 0x%08lX, device 0x%08lX: the picture stops here\n",
            (unsigned long)hr, (unsigned long)ID3D11Device_GetDeviceRemovedReason(s_dev));
}

static void present_frame(const Target *t)
{
    static const float black[4] = { 0, 0, 0, 1 };
    UINT cw, ch;
    float w, h;
    LONGLONG start;
    HRESULT hr;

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
    if (s_aspect < 0) aspect_init();
    vh_wide_fit((float)cw, (float)ch, vh_native_widescreen_active(), s_aspect == ASPECT_ZOOM, &w, &h);
    if (s_aspect == ASPECT_STRETCH) { w = (float)cw; h = (float)ch; }
    if (s_aspect == ASPECT_BLUR && (float)cw * 3.0f > (float)ch * 4.0f + 1.0f
        && native_get(&s_bg1, 320, 240) && native_get(&s_bg2, 80, 60) && native_get(&s_bg3, 20, 15)) {
        blit(t->srv, s_bg1.rtv, 0, 0, 320, 240, 1);          /* 4x down, three times: a soft backdrop */
        blit(s_bg1.srv, s_bg2.rtv, 0, 0, 80, 60, 1);
        blit(s_bg2.srv, s_bg3.rtv, 0, 0, 20, 15, 1);
        blit(s_bg3.srv, s_bb_rtv, 0, 0, (float)cw, (float)ch, 1);
    }
    blit(t->srv, s_bb_rtv, ((float)cw - w) * 0.5f, ((float)ch - h) * 0.5f, w, h, 1);
    /* Host call duration, not GPU execution time or a count of displayed frames. */
    gpu_timer(0);
    offset_stats_frame();
    start = qpc();
    hr = IDXGISwapChain1_Present(s_chain, s_vsync, 0);
    s_t_dxgi_present += qpc() - start;
    note_present(hr);
    gpu_timer(1);
    ++s_dxgi_present_calls;
}

static void be_present_sync(void)
{
    static int rb_mode = -1;
    LONGLONG t0 = qpc(), section;
    int own, mode;
    Target *t = s_last_screen ? s_last_screen : s_last_drawn;
    if (s_last_screen && s_last_drawn && s_last_screen != s_last_drawn)
        s_stat_offscreen_flips++;

    if (!s_dev || s_failed || !t) return;
    if (rb_mode < 0)
        rb_mode = vh_readback_mode(getenv("VH_READBACK"), getenv("VH_NO_READBACK") != NULL);
    own = presenter_ready();
    mode = rb_mode;
    if (!own && mode != VH_READBACK_OFF) {
        /* The toolkit window shows guest memory now: this frame, not an older copy still in flight. */
        s_rb[0].pending = s_rb[1].pending = 0;
        s_rb_next = 0;
        mode = VH_READBACK_SYNC;
    }
    if (mode != VH_READBACK_OFF) {
        section = qpc();
        target_readback(t, mode);
        s_t_readback += qpc() - section;
    }
    if (own) {
        present_dump(t);
        section = qpc();
        present_frame(t);
        s_t_present += qpc() - section;
    }
    s_f_small_draws = s_f_rtt_small = s_f_rtt_feedback = s_f_evicted_tex = s_f_small_new = s_f_small_reup = 0;
    s_t_sync += qpc() - t0;
}

/* Hitches: a frame that took longer than VH_HITCH_MS (default 60, 0 = off) since the previous flip is logged with where the time
 * went: inside this back end (draw/tex/clear/sync, from the running totals' deltas) or outside it (the executor, the guest, file
 * I/O, the vblank pacing). Position in the log tells what else happened (file opens). First 300 only (VH_HITCH_MAX). */
static LONGLONG hc_last_q, hc_draw, hc_tex, hc_clear, hc_sync;
static unsigned long long hc_new, hc_chg, hc_draws;

static void hitch_check(LONGLONG now_q)
{
#define last_q hc_last_q
#define p_draw hc_draw
#define p_tex hc_tex
#define p_clear hc_clear
#define p_sync hc_sync
#define p_new hc_new
#define p_chg hc_chg
#define p_draws hc_draws
    static unsigned long long frame_no;
    static long p_built;
    static double limit = -1.0;
    static long printed, most = 300;
    LARGE_INTEGER f;
    double ms_per_tick, dt;
    QueryPerformanceFrequency(&f);
    ms_per_tick = 1000.0 / (double)f.QuadPart;
    if (limit < 0) {
        const char *e = getenv("VH_HITCH_MS"), *n = getenv("VH_HITCH_MAX");
        limit = e ? atof(e) : 60.0;
        if (n) most = atol(n);
    }
    frame_no++;
    if (last_q && limit > 0 && printed < most) {
        dt = (double)(now_q - last_q) * ms_per_tick;
        if (dt > limit) {
            double d_draw = (double)(s_t_draw - p_draw) * ms_per_tick, d_tex = (double)(s_t_tex - p_tex) * ms_per_tick;
            double d_clear = (double)(s_t_clear - p_clear) * ms_per_tick, d_sync = (double)(s_t_sync - p_sync) * ms_per_tick;
            double inside = d_draw + d_clear + d_sync;
            printed++;
            fprintf(stderr, "[HITCH] flip=%llu dt=%.1f ms | in back end %.1f (draw %.1f of which tex %.1f, clear %.1f, sync %.1f) | outside %.1f"
                    " | draws %llu, tex new %llu changed %llu, vsh programs built +%ld\n",
                    frame_no, dt, inside, d_draw, d_tex, d_clear, d_sync, dt - inside,
                    s_stat_draws - p_draws, s_stat_tex_new - p_new, s_stat_tex_changed - p_chg, (long)s_vsh_built - p_built);
        }
    }
    last_q = now_q;
    p_draw = s_t_draw; p_tex = s_t_tex; p_clear = s_t_clear; p_sync = s_t_sync;
    p_new = s_stat_tex_new; p_chg = s_stat_tex_changed; p_draws = s_stat_draws; p_built = (long)s_vsh_built;
#undef last_q
#undef p_draw
#undef p_tex
#undef p_clear
#undef p_sync
#undef p_new
#undef p_chg
#undef p_draws
}

/* The 10 s stats reset the totals the deltas are taken against: restart the baseline from zero. */
static void hitch_reset_snapshots(void)
{
    hc_draw = hc_tex = hc_clear = hc_sync = 0;
    hc_new = hc_chg = hc_draws = 0;
}

static void be_flip(void)
{
    static DWORD t0;
    DWORD now = GetTickCount();
    s_stat_flips++;
    s_tex_epoch++;
    debug_drain();
    hitch_check(qpc());
    if (!t0) t0 = now;
    if (now - t0 >= 10000) {
        LARGE_INTEGER f;
        double ms, nf = s_stat_flips ? (double)s_stat_flips : 1.0;
        QueryPerformanceFrequency(&f);
        ms = 1000.0 / (double)f.QuadPart / nf;
        fprintf(stderr, "[D3D11] %.1f fps, %llu draws, %llu tris, %llu clears in %.1f s"
                " | rc %llu ffp %llu vsh %llu (progs %ld, failed %ld) | offscreen-last flips %llu | tex new %llu changed %llu | per frame ms: draw %.2f (tex %.2f) clear %.2f sync %.2f | readback %.2f present %.2f busy flips %u"
                " | dxgi present %.2f calls %u"
                " | ps spec %llu (built %ld, failed %ld) | gpu %.2f ms in %u frames, queue %.2f\n",
                s_stat_flips * 1000.0 / (now - t0), s_stat_draws, s_stat_tris, s_stat_clears,
                (now - t0) / 1000.0, s_stat_rc_draws, s_stat_ffp_draws, s_stat_vsh_draws,
                (long)s_vsh_built, (long)s_vsh_failed, s_stat_offscreen_flips, s_stat_tex_new, s_stat_tex_changed,
                s_t_draw * ms, s_t_tex * ms, s_t_clear * ms, s_t_sync * ms,
                s_t_readback * ms, s_t_present * ms, s_rb_busy_flips,
                s_t_dxgi_present * ms, s_dxgi_present_calls,
                s_stat_spec_draws, (long)s_spec_built, (long)s_spec_failed,
                s_gpu_frames ? s_gpu_ms / s_gpu_frames : 0.0, s_gpu_frames,
                s_gt_looks ? (double)s_gt_queued / s_gt_looks : 0.0);
        s_stat_ffp_draws = s_stat_vsh_draws = s_stat_offscreen_flips = s_stat_tex_new = s_stat_tex_changed = 0;
        s_stat_flips = s_stat_draws = s_stat_tris = s_stat_clears = 0;
        s_t_draw = s_t_tex = s_t_sync = s_t_clear = 0;
        s_t_readback = s_t_present = 0;
        s_t_dxgi_present = 0;
        s_dxgi_present_calls = 0;
        s_stat_spec_draws = 0;
        s_gpu_ms = 0; s_gpu_frames = 0;
        s_gt_queued = s_gt_looks = 0;
        s_rb_busy_flips = 0;
        s_stat_rc_draws = 0;
        hitch_reset_snapshots();
        t0 = now;
    }
}

static const Nv2aBackend s_backend = { be_clear, be_draw, be_flip };

void gabriel_d3d11_backend_register(void)
{
    nv2a_backend_register_with_present_sync(&s_backend, be_present_sync);
    nv2a_backend_enable_ffp(1);
    nv2a_backend_enable_vsh(vsh_prepare);
    fprintf(stderr, "[D3D11] NV2A back end registered (VH_RENDERER=cpu for the CPU rasteriser)\n");
}
