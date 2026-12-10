/**
 * @file    gpu/d3d/hooks/state.cpp
 * @brief   N&B's D3D state calls, hooked with the native ports (d3d_native.h).
 *
 * The render and sampler state setters are the ones N&B's state tables name
 * (D3D::InitializeApiState puts them into every device's dispatch table,
 * which the game's inline SetRenderState / SetSamplerState call through).
 * The rest are D3DDevice_Set* and the CDevice internals that write the ring.
 */
#include "pgr4_title.h"  // pgr4-nx gw: the running executable
#include "renut_engine/gpu/ssasr_host50.h"  // ssasr-nx (2026-11-26, batch 4)
#include <rex/latched_switch.h>  // port 459
#include <cstring>

#include <rex/hook.h>

#include "renut_engine/gpu/banjo_renut_select.h"
#include <rex/types.h>

#include "renut_engine/gpu/d3d/d3d_native.h"
#include "renut_engine/gpu/guest/guest_memory.h"
#include "renut_engine/gpu/banjo_renut_tuning.h"  // blur-nx (2026-11-10, port 76; its key 213): OcclusionQueriesOn
#include "renut_engine/gpu/log.h"
#include "renut_engine/gpu/render/surfaces.h"  // blur-nx (2026-11-10, port 76; its key 215): NoteSurfaceHeader
#include "renut_engine/gpu/backend/queued.h"  // dmc_devil-nx: FlushDeferredVertices (D3DDevice_EndIndexedVertices_hook)
// Port 395 (Gears-NX): real occlusion queries (renut_occlusion_real)
#include "renut_engine/gpu/backend/backend.h"
#include "renut_engine/gpu/banjo_renut_record.h"  // record::ReportCounter
#include "renut_engine/gpu/backend/render_thread.h"
#include "renut_engine/gpu/backend/video.h"
#include "renut_engine/gpu/guest/command_buffers.h"
#include <atomic>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <plume_render_interface.h>
#if defined(PLUME_DEKO3D)
#include <plume_deko3d.h>
#endif
#include <algorithm>
#include <bit>
#include <chrono>

#include <rex/cvar.h>
#include "renut_engine/gpu/occlusion_count_rule.h"  // port 550 (tested)

// katamari-nx (2026-11-24, the collection screen's columns 2 and 4): the game's viewport and scissor calls as given,
// and what the device holds after each, for a short window.
REXCVAR_DEFINE_INT32(katamari_diag_viewport_log_s, 0, "Katamari/Debug",
                     "Diagnostic: this many seconds after the first SetViewport, log the next "
                     "katamari_diag_viewport_log_count SetViewport / SetScissorRect calls with their arguments and the "
                     "device's viewport and window scissor after each ([vplog]; 0 = off)");
REXCVAR_DEFINE_INT32(katamari_diag_viewport_log_count, 400, "Katamari/Debug",
                     "Diagnostic: how many calls katamari_diag_viewport_log_s logs");
// dmc_devil-nx (527367bb, its D3DDevice_EndVertices_hook; BUGLOG DMC-02): see D3DDevice_EndIndexedVertices_hook.
REXCVAR_DEFINE_BOOL(dmc_end_vertices_flush, true, "Banjo/Enhancements",
                    "dmc_devil-nx: the end of a Begin*Vertices draw (EndIndexedVertices, or XDK 21119's called "
                    "EndVertices, where a port binds the same body) queues the device's deferred draw at once, with "
                    "its vertices and indices as the game has written them, as an ordinary draw is queued at its call "
                    "(on the 360 the inline data is complete in the ring at End). Exact: the device's next hook "
                    "copied the same bytes. "
                    "Inert until a port binds the hook. false: the ring pointer restored only, as before")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

using namespace renut::gpu;

namespace {

// Whether this call is in katamari_diag_viewport_log_s's window (game thread only): from that second for 15 s, calls
// that pass 'wanted' (the full-screen ones are thousands a frame), at most katamari_diag_viewport_log_count.
bool ViewportLogOn(bool wanted = true) {
  static const int32_t at = REXCVAR_GET(katamari_diag_viewport_log_s);
  if (at <= 0) [[likely]]
    return false;
  static const auto start = std::chrono::steady_clock::now();
  static int32_t left = REXCVAR_GET(katamari_diag_viewport_log_count);
  const auto since = std::chrono::steady_clock::now() - start;
  if (!wanted || left <= 0 || since < std::chrono::seconds(at) || since > std::chrono::seconds(at + 15))
    return false;
  --left;
  return true;
}

void ViewportLogAfter(const char *what, u32 device) {
  const native::Device d = native::DeviceAt(device);
  if (!d)
    return;
  const auto f = [&](u32 o) { return std::bit_cast<float>(d.W(o)); };
  const u32 tl = d.W(native::off::WindowScissorTL), br = d.W(native::off::WindowScissorBR);
  RGPU_INFO("[vplog]   after {}: viewport {} {} {} {} | scissor rect {} {} {} {} test {} | window {},{} - {},{} | "
            "vport x {} + {} y {} + {}",
            what, f(0x3160), f(0x3164), f(0x3168), f(0x316C), i32(d.W(0x317C)), i32(d.W(0x3180)), i32(d.W(0x3184)),
            i32(d.W(0x3188)), d.W(0x2E48), tl & 0x7FFF, (tl >> 16) & 0x7FFF, br & 0x7FFF, (br >> 16) & 0x7FFF,
            f(0x2908), f(0x290C), f(0x2910), f(0x2914));
}

template <u32 State>
void SetRenderStateHook(u32 device, u32 value) {
  // ssasr-nx (2026-11-26, batch 4 #11): the state's function at compile time; pgr4-nx (A/B 610): the item from the
  // setter line
  const native::SetterHot &h = native::g_setter_hot;
  if (h.on ? h.fixed_states : ::ssasr::host50::On(11)) {
    native::SetRenderStateFixed<State>(native::DeviceAt(device), value);
    return;
  }
  native::SetRenderState(native::DeviceAt(device), State, value);
}

template <u32 State>
void SetSamplerStateHook(u32 device, u32 sampler, u32 value) {
  const native::SetterHot &h = native::g_setter_hot;  // pgr4-nx (A/B 610)
  if (h.on ? h.fixed_samplers : ::ssasr::host50::On(10)) {  // ssasr-nx (2026-11-26, batch 4 #10)
    native::SetSamplerStateFixed<State>(native::DeviceAt(device), sampler, value);
    return;
  }
  native::SetSamplerState(native::DeviceAt(device), sampler, State, value);
}

template <u32 State>
u32 GetRenderStateHook(u32 device) {
  return native::GetRenderState(native::DeviceAt(device), State);
}

template <u32 State>
u32 GetSamplerStateHook(u32 device, u32 sampler) {
  return native::GetSamplerState(native::DeviceAt(device), sampler, State);
}

// The device's AddRef of a resource it hands out (D3DResource_AddRef,
// resource.cpp).
u32 AddRefResource(u32 resource) {
  return native::AddRefResource(resource);
}

// D3DSurface *GetRenderTarget(D3DDevice*, DWORD Index) [0x82636ED0]
u32 D3DDevice_GetRenderTarget_hook(u32 device, u32 index) {
  const native::Device d = native::DeviceAt(device);
  const u32 surface = d && index < 4 ? d.W(native::off::RenderTargets + index * 4) : 0;
  if (surface)
    AddRefResource(surface);
  return surface;
}

// D3DSurface *GetDepthStencilSurface(D3DDevice*) [0x82636F10]
u32 D3DDevice_GetDepthStencilSurface_hook(u32 device) {
  const native::Device d = native::DeviceAt(device);
  const u32 surface = d ? d.W(native::off::DepthStencil) : 0;
  if (surface)
    AddRefResource(surface);
  return surface;
}

// D3DVertexBuffer *GetStreamSource(D3DDevice*, UINT StreamNumber,
//     UINT *pOffsetInBytes, UINT *pStride) [0x82636E40]: the offset is the
// stream's fetch constant address less the buffer's.
u32 D3DDevice_GetStreamSource_hook(u32 device, u32 stream, mapped_u32 offset, mapped_u32 stride) {
  const native::Device d = native::DeviceAt(device);
  if (!d || stream >= 16)
    return 0;
  const u32 buffer = d.W(native::off::StreamSources + stream * 4);
  u32 bytes = 0;
  if (buffer) {
    const u32 fetch = d.W(native::off::TextureFetch + (95 - stream) * 8);
    bytes = fetch - native::GpuAddress(GuestPtr<const be_u32>(buffer)[6]);
    AddRefResource(buffer);
  }
  if (offset)
    *offset = bytes;
  if (stride)
    *stride = u32(d.B(native::off::StreamStrides + stream)) << 2;
  return buffer;
}

// void D3DDevice_GetViewport(D3DDevice*, D3DVIEWPORT9*) [0x82244B18]
void Pgr4SetBlendState_hook(u32 device, u32 index, u32 state) {  // pgr4-nx gw: native::SetBlendState (pgr3-nx's)
  native::SetBlendState(native::DeviceAt(device), index, state);
}
void D3DDevice_GetViewport_hook(u32 device, mapped_u32 viewport) {
  const native::Device d = native::DeviceAt(device);
  if (!d || !viewport)
    return;
  for (u32 i = 0; i < 4; ++i)  // fctidz, the low word
    viewport[i] = u32(native::TruncateToI64(d.F(d3d::kDeviceOffsetViewport + i * 4)));  // dmc_devil-nx: d3d.h's (katamari-nx: 0x3170->0x3160)
  viewport[4] = d.W(d3d::kDeviceOffsetViewport + 16);  // min z, 0x3170 (katamari-nx: 0x3180->0x3170)
  viewport[5] = d.W(d3d::kDeviceOffsetViewport + 20);  // max z, 0x3174 (katamari-nx: 0x3184->0x3174)
}

// void D3DDevice_SetClipPlane(D3DDevice*, DWORD Index, const float *pPlane) [0x826370E8]
void D3DDevice_SetClipPlane_hook(u32 device, u32 index, mapped_u32 plane) {
  native::Device d = native::DeviceAt(device);
  if (!d || !plane || index >= 6)
    return;
  for (u32 i = 0; i < 4; ++i)
    d.SetW(0x2820 + index * 16 + i * 4, plane[i]);
  d.Dirty(4, u64(1) << (54 - index));
}

// void D3DDevice_SetVertexFetchConstant(D3DDevice*, UINT VertexFetchRegister,
//     D3DVertexBuffer*, UINT Offset) [0x82637138]: a vertex fetch slot of the
// 3 in a fetch constant, made a vertex fetch constant first.
void D3DDevice_SetVertexFetchConstant_hook(u32 device, u32 reg, u32 vertex_buffer, u32 offset) {
  native::Device d = native::DeviceAt(device);
  const auto *vb = vertex_buffer ? GuestPtr<const be_u32>(vertex_buffer) : nullptr;
  if (!d || !vb || reg > 0x5F)
    return;
  const u32 slot = (0x5F - reg) / 3;
  const u32 part = (0x5F - reg) - slot * 3;
  const u32 constant = native::off::TextureFetch + slot * 24;
  const u32 type = d.W(constant) & 3;
  if (type == 0 || type == 2)
    std::memset(d.bytes + constant, 0, 24);
  d.TouchRange(constant, 24);  // banjo-nx (2026-10-26, banjo_renut_tags)
  d.SetW(constant, native::Insert(d.W(constant), 1, 0, 2));
  d.Dirty(3, u64(1) << (31 - slot));
  d.SetW(constant + part * 8, native::GpuAddress(u32(vb[6]) + offset));
  d.SetW(constant + part * 8 + 4, native::Insert(u32(vb[7]) - offset, 1, 28, 2));
}

// The boolean and integer shader constants (D3DDevice_Set{Vertex,Pixel}
// ShaderConstant{B,I}): bits from 0x2780 (vertex) / 0x2790 (pixel), a word
// of x, y, z bytes each from 0x27A0 / 0x27E0.
void SetShaderConstantsB(u32 device, u32 base, u32 start, mapped_u32 data, u32 count) {
  native::Device d = native::DeviceAt(device);
  if (!d || !data)
    return;
  // pgr4-nx (2026-12-10, the main game thread's host code): each word's bits gathered and set once (SetW's
  // compare-on-set and mark once a word, not once a bool). The same words, the same marks.
  for (u32 i = 0; i < count;) {
    const u32 first = start & 31;
    const u32 n = std::min<u32>(32 - first, count - i);
    u32 mask = 0, bits = 0;
    for (u32 k = 0; k < n; ++k) {
      mask |= 1u << (first + k);
      bits |= (u32(data[i + k]) & 1) << (first + k);
    }
    const u32 word = base + (start >> 5) * 4;
    d.SetW(word, (d.W(word) & ~mask) | bits);
    i += n;
    start += n;
  }
  d.Dirty(4, u64(1) << 56);
}

void SetShaderConstantsI(u32 device, u32 base, u32 start, mapped_u32 data, u32 count) {
  native::Device d = native::DeviceAt(device);
  if (!d || !data)
    return;
  for (u32 i = 0; i < count; ++i) {
    const u32 x = u32(data[i * 4]) & 0xFF, y = u32(data[i * 4 + 1]) & 0xFF;
    const u32 z = u32(data[i * 4 + 2]) & 0xFF;
    d.SetW(base + (start + i) * 4, (z << 16) | (y << 8) | x);
  }
  d.Dirty(4, u64(1) << 56);
}

// void D3DDevice_SetVertexShaderConstantB(D3DDevice*, UINT StartRegister,
//     const BOOL*, UINT BoolCount) [0x821F0B40], and the others alike.
void D3DDevice_SetVertexShaderConstantB_hook(u32 device, u32 start, mapped_u32 data, u32 count) {
  SetShaderConstantsB(device, 0x2780, start, data, count);
}
void D3DDevice_SetPixelShaderConstantB_hook(u32 device, u32 start, mapped_u32 data, u32 count) {
  SetShaderConstantsB(device, 0x2790, start, data, count);
}
void D3DDevice_SetVertexShaderConstantI_hook(u32 device, u32 start, mapped_u32 data, u32 count) {
  SetShaderConstantsI(device, 0x27A0, start, data, count);
}
void D3DDevice_SetPixelShaderConstantI_hook(u32 device, u32 start, mapped_u32 data, u32 count) {
  SetShaderConstantsI(device, 0x27E0, start, data, count);
}

// void D3DDevice_EndIndexedVertices(D3DDevice*) [0x8263ED90]: the inline end
// of BeginIndexedVertices, back to the ring pointer it saved.
// dmc_devil-nx (527367bb): XDK 21119 ends both Begin*Vertices forms with a called D3DDevice_EndVertices (DmC's
// sub_8253A390, "D3DDevice_EndVertices / EndIndexedVertices"); a port at such an XDK binds this body there:
//   BANJO_RENUT_HOOK(sub_<its address>, D3DDevice_EndIndexedVertices_hook);
// The saved ring pointer is d3d.h's kDeviceOffsetVerticesRingEnd (0x3474 here, the literal before), the one
// BeginVertices / BeginIndexedVertices store, so a port's remap of d3d.h moves both.
void D3DDevice_EndIndexedVertices_hook(u32 device) {
  native::Device d = native::DeviceAt(device);
  if (d)
    d.SetW(native::off::Ring, d.W(d3d::kDeviceOffsetVerticesRingEnd));  // katamari-nx: 0x3484->0x3474
  // dmc_devil-nx (dmc_end_vertices_flush): the draw's data is complete here; queued now rather than at the device's
  // next hook (the same bytes: the game writes a Begin*Vertices draw's data only between Begin and End).
  static std::atomic<int8_t> flush_latch{0};  // port 459: latched without a guard
  const bool flush = ::rex::LatchedFlag(flush_latch, [&] { return bool(REXCVAR_GET(dmc_end_vertices_flush)); });
  if (flush && d)
    FlushDeferredVertices(device);
}

// void D3DDevice_SetTexture(D3DDevice*, DWORD Sampler, D3DBaseTexture*,
//     UINT64 PendingMask3) [0x821FE558]; the mask is the sampler's fetch
// constant bit, which the port derives from Sampler.
void D3DDevice_SetTexture_hook(u32 device, u32 sampler, u32 texture) {
  namespace h50 = ::ssasr::host50;
  if (h50::CensusOn()) [[unlikely]] {  // ssasr-nx (2026-11-26, batch 4 #50, #8): its time, and whether it changed anything
    const native::Device d = native::DeviceAt(device);
    const uint64_t before = d ? native::g_touch[d.slot].chunks : 0;
    if (d)
      native::g_touch[d.slot].chunks = 0;
    const uint64_t t0 = h50::Ticks();
    native::SetTexture(d, sampler, texture);
    h50::Add(h50::kTextureTicks, h50::Ticks() - t0);
    h50::Add(h50::kTextureCalls);
    if (d) {
      if (!native::g_touch[d.slot].chunks)
        h50::Add(h50::kTextureSame);
      native::g_touch[d.slot].chunks |= before;
    }
    return;
  }
  native::SetTexture(native::DeviceAt(device), sampler, texture);
}

// void D3DDevice_SetStreamSource(D3DDevice*, UINT StreamNumber, D3DVertexBuffer*,
//     UINT OffsetInBytes, UINT Stride, UINT64 PendingMask3) [0x821F9438]
void D3DDevice_SetStreamSource_hook(u32 device, u32 stream, u32 vertex_buffer, u32 offset,
                                    u32 stride) {
  namespace h50 = ::ssasr::host50;
  if (h50::CensusOn()) [[unlikely]] {  // ssasr-nx (2026-11-26, batch 4 #50, #12)
    const native::Device d = native::DeviceAt(device);
    const uint64_t before = d ? native::g_touch[d.slot].chunks : 0;
    if (d)
      native::g_touch[d.slot].chunks = 0;
    const uint64_t t0 = h50::Ticks();
    native::SetStreamSource(d, stream, vertex_buffer, offset, stride);
    h50::Add(h50::kStreamTicks, h50::Ticks() - t0);
    h50::Add(h50::kStreamCalls);
    if (d) {
      if (!native::g_touch[d.slot].chunks)
        h50::Add(h50::kStreamSame);
      native::g_touch[d.slot].chunks |= before;
    }
    return;
  }
  native::SetStreamSource(native::DeviceAt(device), stream, vertex_buffer, offset, stride);
}

// void D3DDevice_SetIndices(D3DDevice*, D3DIndexBuffer*) [0x821DE438]
void D3DDevice_SetIndices_hook(u32 device, u32 index_buffer) {
  native::SetIndices(native::DeviceAt(device), index_buffer);
}

// void D3DDevice_SetVertexDeclaration(D3DDevice*, D3DVertexDeclaration*) [0x821D5060]
void D3DDevice_SetVertexDeclaration_hook(u32 device, u32 declaration) {
  native::SetVertexDeclaration(native::DeviceAt(device), declaration);
}

// void D3DDevice_SetViewport(D3DDevice*, const D3DVIEWPORT9*) [0x821F2090]
void D3DDevice_SetViewport_hook(u32 device, u32 viewport) {
  static std::atomic<int8_t> vplog_latch{0};  // port 459: latched without a guard
  const bool vplog = ::rex::LatchedFlag(vplog_latch, [&] { return bool(REXCVAR_GET(katamari_diag_viewport_log_s) > 0); });
  const auto *v = vplog ? GuestPtr<const be_u32>(viewport) : nullptr;
  if (v && ViewportLogOn(u32(v[2]) <= 300 || u32(v[3]) <= 300)) [[unlikely]] {
      RGPU_INFO("[vplog] SetViewport(struct {:08X}): {} {} {} {} z {} {}", viewport, u32(v[0]), u32(v[1]), u32(v[2]),
                u32(v[3]), std::bit_cast<float>(u32(v[4])), std::bit_cast<float>(u32(v[5])));
    native::SetViewport(native::DeviceAt(device), viewport);
    ViewportLogAfter("SetViewport", device);
    return;
  }
  native::SetViewport(native::DeviceAt(device), viewport);
}

// void D3D::SetViewport(D3DDevice*, float X, float Y, float Width, float Height,
//     float MinZ, float MaxZ) [0x821F2110]
void D3D_SetViewport_hook(u32 device, float x, float y, float width, float height, float min_z,
                          float max_z) {
  static std::atomic<int8_t> vplog_latch{0};  // port 459: latched without a guard
  const bool vplog = ::rex::LatchedFlag(vplog_latch, [&] { return bool(REXCVAR_GET(katamari_diag_viewport_log_s) > 0); });
  if (vplog && ViewportLogOn(width <= 300.0f || height <= 300.0f)) [[unlikely]] {
    RGPU_INFO("[vplog] D3D::SetViewport(floats): {} {} {} {} z {} {}", x, y, width, height, min_z, max_z);
    native::SetViewport(native::DeviceAt(device), x, y, width, height, min_z, max_z);
    ViewportLogAfter("D3D::SetViewport", device);
    return;
  }
  native::SetViewport(native::DeviceAt(device), x, y, width, height, min_z, max_z);
}

// void D3DDevice_SetScissorRect(D3DDevice*, const RECT*) [0x821F2368]
void D3DDevice_SetScissorRect_hook(u32 device, mapped_u32 rect) {
  if (!rect)
    return;
  static std::atomic<int8_t> vplog_latch{0};  // port 459: latched without a guard
  const bool vplog = ::rex::LatchedFlag(vplog_latch, [&] { return bool(REXCVAR_GET(katamari_diag_viewport_log_s) > 0); });
  const bool log = vplog && ViewportLogOn(!(u32(rect[0]) == 0 && u32(rect[1]) == 0 &&
                                            ((u32(rect[2]) == 65535 && u32(rect[3]) == 65535) ||
                                             (u32(rect[2]) == 1280 && u32(rect[3]) == 720))));
  if (log) [[unlikely]]
    RGPU_INFO("[vplog] SetScissorRect: {} {} {} {}", i32(u32(rect[0])), i32(u32(rect[1])), i32(u32(rect[2])),
              i32(u32(rect[3])));
  native::SetScissorRect(native::DeviceAt(device), i32(u32(rect[0])), i32(u32(rect[1])),
                         i32(u32(rect[2])), i32(u32(rect[3])));
  if (log) [[unlikely]]
    ViewportLogAfter("SetScissorRect", device);
}

// void D3D::SetSurfaceClip(CDevice*, int, int, int, int) [0x821F2460]: the
// window scissor and per-tile clip packets, nothing else.
void D3D_SetSurfaceClip_hook(u32 /*device*/, u32, u32, u32, u32) {}

// void D3DDevice_SetRenderTarget(D3DDevice*, DWORD Index, D3DSurface*) [0x82248BD0]
void D3DDevice_SetRenderTarget_hook(u32 device, u32 index, u32 surface) {
  NoteSurfaceHeader(surface);  // blur-nx (2026-11-10, port 76; its key 215: blur_renut_stack_surface_headers)
  native::SetRenderTarget(native::DeviceAt(device), index, surface);
}

// void D3DDevice_SetDepthStencilSurface(D3DDevice*, D3DSurface*) [0x82248FB0]
void D3DDevice_SetDepthStencilSurface_hook(u32 device, u32 surface) {
  NoteSurfaceHeader(surface);  // blur-nx (2026-11-10, port 76; its key 215: blur_renut_stack_surface_headers)
  native::SetDepthStencilSurface(native::DeviceAt(device), surface);
}

// void D3D::SetSurfaceInfo(CDevice*, D3DSurface*) [0x82248F20]
void D3D_SetSurfaceInfo_hook(u32 device, u32 surface) {
  native::SetSurfaceInfo(native::DeviceAt(device), surface);
}

// void D3DDevice_SetPredication(D3DDevice*, DWORD PredicationMask) [0x821F9A48]
void D3DDevice_SetPredication_hook(u32 device, u32 mask) {
  native::SetPredication(native::DeviceAt(device), mask);
}

// void D3DDevice_SetCommandBufferPredication(D3DDevice*, DWORD TilePredication,
//     DWORD RunPredication) [0x826411C0]
void D3DDevice_SetCommandBufferPredication_hook(u32 device, u32 tile_predication,
                                                u32 run_predication) {
  native::SetCommandBufferPredication(native::DeviceAt(device), tile_predication,
                                      run_predication);
}

// void D3DDevice_SetShaderGPRAllocation(D3DDevice*, DWORD Flags,
//     DWORD VertexShaderCount, DWORD PixelShaderCount) [0x821EFD38]
void D3DDevice_SetShaderGPRAllocation_hook(u32 device, u32 flags, u32 vertex_count,
                                           u32 pixel_count) {
  native::SetShaderGPRAllocation(native::DeviceAt(device), flags, vertex_count, pixel_count);
}

// void D3D::CleanupGprAllocationSetup(CDevice*) [0x82637208]
void D3D_CleanupGprAllocationSetup_hook(u32 device) {
  native::CleanupGprAllocationSetup(native::DeviceAt(device));
}

// void D3DDevice_SetScreenExtentQueryMode(D3DDevice*, D3DSCREENEXTENTQUERYMODE)
// [0x826414C0]
void D3DDevice_SetScreenExtentQueryMode_hook(u32 device, u32 mode) {
  native::SetScreenExtentQueryMode(native::DeviceAt(device), mode);
}

// void D3DDevice_UnsetAll(D3DDevice*) [0x82634C10]
void D3DDevice_UnsetAll_hook(u32 device) {
  native::UnsetAll(native::DeviceAt(device));
}

// void D3D::ResetAllState(CDevice*, BOOL) [0x82255C98]
void D3D_ResetAllState_hook(u32 device, u32 /*skip_packets*/) {
  native::ResetAllState(native::DeviceAt(device));
}

// void D3D::InvalidateConstants(D3DDevice*) [0x82634B90]
void D3D_InvalidateConstants_hook(u32 device) {
  native::InvalidateConstants(native::DeviceAt(device));
}

// void D3DDevice_BlockUntilIdle(D3DDevice*) [0x82640010] (IDA: the second
// D3D::InvalidateConstants): waits for the device's current fence (N&B calls
// it before releasing a device).
void D3DDevice_BlockUntilIdle_hook(u32 device) {
  native::InvalidateConstantsAndWait(native::DeviceAt(device));
}

} // namespace

// blur-nx (2026-11-10/11, port 76; its key 213: blur_renut_occlusion_queries): D3DQuery_GetData's answer. Renut runs no
// GPU packets, so the counts an occlusion query waits for never come: under Renut, Issue(END) leaves the sample blocks
// as they were (zeros, then whatever the memory held) and GetData said "not ready" to every query for ever, so whatever
// a game hides by a query was never drawn (Blur's light glows, the tail lights' red glow). AnswerOcclusionQuery, called
// before the game's own GetData runs, writes into every block of an issued occlusion query what the reference's GPU
// writes at the ZPASS event (the SDK's command_processor.cpp, ExecutePacketType3_EVENT_WRITE_ZPD): the block zeroed,
// Total_A and ZPass_A = 1000 samples passed (little-endian, as the GPU writes them), and clears the issue's fence word,
// which GetData compares with the GPU's read pointer: the counts are in.
// The query object as XDK 2.0.11164's GetData reads it (blur-nx, sub_8224CD70; D3DQuery_Issue is sub_8224CAE8, the two
// functions holding the 0xFFFFFEED sentinel): type 9 (occlusion) at +4, issued (bit 0x40) in the byte at +20, the fence
// at +24, up to 30 sample-block pointers from +28 and their number at +148, 64-byte blocks (END counts at +0, BEGIN at
// +32). A game at another XDK checks its own GetData against this before it registers it.
// Not hooked in the base: Beautiful Katamari's XDK 2.0.5632 image links no D3DQuery_Issue / GetData (no instruction or
// data word of it holds 0xFFFFFEED). A game whose image has GetData adds RENUT_D3DQUERY_GETDATA_HOOK(sub_<address>) to
// the hook list below (or calls AnswerOcclusionQuery from a GetData hook of its own), and runs post-codegen again
// (tools/post_codegen.py: direct_calls.py --redo) so GetData's callers go through the hooked entry.
namespace renut::gpu::native {
namespace {
constexpr u32 kQueryFakeSamples = 1000;  // the SDK's query_occlusion_fake_sample_count
u32 QueryBe(const u8 *p) { return u32(p[0]) << 24 | u32(p[1]) << 16 | u32(p[2]) << 8 | u32(p[3]); }
void QueryLe(u8 *p, u32 v) {
  p[0] = u8(v);
  p[1] = u8(v >> 8);
  p[2] = u8(v >> 16);
  p[3] = u8(v >> 24);
}
}  // namespace

// blur-nx (2026-11-11, port 76; its key 213): a query block's physical address as the game's GetData forms it from a
// pointer at query +28: (p & 0x1FFFFFFF) + (((p >> 20) + 0x200) & 0x1000), read through the 0xC0000000 mapping. A
// pointer in the 0xE0000000 range (Blur's blocks: E6D8DFC0) is a page further on (the console's 4 KB offset of that
// range). Answers written at the pointer's own page were never read: GetData read the sentinel there and said not ready.
u32 QueryBlockPhysical(u32 p) { return (p & 0x1FFFFFFFu) + ((((p >> 20) + 0x200u) & 0x1000u)); }

// Port 395 (Gears-NX, StevensND/Gears-NX 1.0.0, 2026-11-20; renut_occlusion_real, off): real occlusion queries. A game
// that culls by occlusion queries (Gears' UE3 culls nearly everything it draws by them) read "1000 samples passed" for
// every one, so nothing behind a wall was ever culled. With this on (deko3d), the game's D3DQuery_Issue (a port's
// RENUT_D3DQUERY_ISSUE_HOOK) puts a samples-passed report of the GPU (DkCounter_SamplesPassed) into the render
// thread's stream at BEGIN and END, in order with the draws, into a ring of report pairs; AnswerOcclusionQuery (the
// port's RENUT_D3DQUERY_GETDATA_HOOK, blur_renut_occlusion_queries on) answers END minus BEGIN once the GPU has written
// both (each report's timestamp word, zeroed when its pair is handed out, no longer 0), and 1000 until then, as before:
// never a wait (UE3 spins on GetData until it is ready, so a query the GPU has not run yet reads visible instead of
// stalling the game on the GPU). Gears' console: 442,000 -> 317,000-335,000 draws a 10 s, GPU 28.5 -> 24.1 ms, render
// thread 23.2 -> 16.4 ms, 23 -> 26-27 fps; a picture change only in that culled primitives are not drawn, as on the 360.
// The query object's layout (the type at +4, the issued state, the fence, the blocks and their count) is the XDK's:
// this file's is Blur's XDK; Gears' 2.0.3529 had to change AnswerOcclusionQuery's offsets (its docs/gears-notes.md).
REXCVAR_DEFINE_BOOL(renut_occlusion_real, false, "Banjo/Renut",
                    "deko3d, with blur_renut_occlusion_queries and a port's D3DQuery_Issue and GetData hooks: occlusion "
                    "queries answered with the GPU's real count of samples passed when it is in by the time the game "
                    "asks (visible until then): primitives behind walls culled as on the 360 (Gears-NX: 23 -> 26-27 "
                    "fps). false: every query reads 1000 samples passed, as before")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace {
constexpr u32 kOcclusionPairs = 4096;  // ~100 queries a frame: a pair is handed out again ~40 frames later
// Port 550 (fnxf_xiii-2, renut_edram_stencil): report pairs of the renderer's own draws inside an open query, after the
// query pairs in the same pool (OcclusionExcludeBeginLocked); a query pair keeps up to kExclusionsPerPair of them.
constexpr u32 kExcludePairs = 64, kExclusionsPerPair = 4;
std::unique_ptr<plume::RenderQueryPool> g_occlusion_pool;           // render thread
std::atomic<const volatile uint64_t *> g_occlusion_words{nullptr};  // its memory (CPU uncached), 2 words a report
std::atomic<bool> g_occlusion_pool_asked{false};
std::mutex g_occlusion_mutex;
struct OcclusionPair {
  u32 pair = 0;
  bool ended = false;
  // pgr3-nx (2026-12-01, OcclusionLatest): the ended pairs this query object had before, newest first. A game that
  // issues the same query every frame and reads it before issuing it again (PGR3's sun glare) would never find its
  // newest pair in: under Renut the render thread and the GPU run a frame or two behind the game.
  u32 older[3] = {};
  u32 older_count = 0;
  uint64_t begun_ns = 0;  // pgr3-nx: when the newest pair's BEGIN was issued (steady clock), for OcclusionLatest
};
std::unordered_map<u32, OcclusionPair> g_occlusion_queries;  // by query object; g_occlusion_mutex
u32 g_occlusion_next = 0;
std::atomic<uint64_t> g_occlusion_counts[4];  // answered with a count above 0, with 0, not in yet, without a pair
// pgr3-nx (2026-12-01): host samples per guest sample of each pair's draws (the render thread's
// g_occlusion_draw_ratio at its END; 0: no draw between, taken as 1).
std::atomic<float> g_occlusion_ratio[kOcclusionPairs];
// Port 550: each query pair's exclusions (the renderer's own draws while it was open: indices into the exclusion pairs);
// g_occlusion_mutex. Render thread: the open pair and the next exclusion pair.
struct OcclusionExclusions {
  u32 slot[kExclusionsPerPair] = {};
  u32 count = 0;
};
OcclusionExclusions g_occlusion_excl[kOcclusionPairs];
u32 g_occlusion_open_pair = UINT32_MAX;
u32 g_occlusion_excl_next = 0;
int32_t g_occlusion_excl_pending = -1;  // the exclusion pair begun and not ended (-1: none)
}  // namespace
bool g_occlusion_query_open = false;  // render thread: between a BEGIN and its END (draw.cpp keeps such draws)
float g_occlusion_draw_ratio = 0.0f;  // render thread: render/draw.cpp's BindTargets, inside a query (pgr3-nx)

bool RealOcclusionOn() {
#if defined(PLUME_DEKO3D)
  static const bool on = REXCVAR_GET(renut_occlusion_real) && IsDeko3D() && banjo::renut_gpu::OcclusionQueriesOn();
  return on;
#else
  return false;
#endif
}

namespace {
void OcclusionReportLocked(u32 index) {
#if defined(PLUME_DEKO3D)
  VideoState &s = State();
  // Through the record wrapper: with the deko3d command stage (port 251) the list is the stage's proxy (plume's own call
  // on it aborted deko3d at the first query in Gears-NX).
  if (s.command_list && g_occlusion_pool)
    banjo::renut_gpu::record::ReportCounter(s.command_list, g_occlusion_pool.get(), index, 2);  // DkCounter_SamplesPassed
#else
  (void)index;
#endif
}
}  // namespace

// D3DQuery_Issue(query, flags), on the game's thread, after the game's own: BEGIN (flags bit 2) hands the query a pair
// and queues its first report, END (bit 1) its second; the draws between went into the stream in between (the deferred
// Begin*Vertices ones are flushed first).
void NoteOcclusionIssue(u32 query, u32 flags) {
  if (!RealOcclusionOn())
    return;
  const u8 *q = GuestPtr<u8>(query);
  if (!q || QueryBe(q + 4) != 9 || !(flags & 3))
    return;
  const u32 device_va = QueryBe(q);
  if (IsRecordingCommandBuffer(device_va))
    return;
  const volatile uint64_t *words = g_occlusion_words.load(std::memory_order_acquire);
  if (!words) {
    if (!g_occlusion_pool_asked.exchange(true)) {
      render_thread::Queue([] {
        VideoState &s = State();
        g_occlusion_pool = s.device ? s.device->createQueryPool((kOcclusionPairs + kExcludePairs) * 2) : nullptr;
#if defined(PLUME_DEKO3D)
        if (g_occlusion_pool)
          g_occlusion_words.store(plume::Deko3DQueryPoolWords(g_occlusion_pool.get()), std::memory_order_release);
#endif
        RGPU_INFO("[renut] occlusion queries: a ring of {} report pairs {} (renut_occlusion_real)", kOcclusionPairs,
                  g_occlusion_pool ? "made" : "NOT made");
      });
    }
    return;
  }
  FlushDeferredVertices(device_va);
  u32 index;
  {
    std::lock_guard lock(g_occlusion_mutex);
    if (flags & 2) {  // BEGIN
      const u32 pair = g_occlusion_next++ % kOcclusionPairs;
      auto *w = const_cast<uint64_t *>(words) + size_t(pair) * 4;  // both reports' value and timestamp words
      w[0] = w[1] = w[2] = w[3] = 0;
      OcclusionPair next{pair, false};
      next.begun_ns = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch()).count());
      // pgr3-nx (2026-12-01): the query's earlier pairs kept, newest first (OcclusionLatest); OcclusionSamples (Gears)
      // reads only the newest, as before.
      if (const auto it = g_occlusion_queries.find(query); it != g_occlusion_queries.end()) {
        const OcclusionPair &was = it->second;
        if (was.ended)
          next.older[next.older_count++] = was.pair;
        for (u32 i = 0; i < was.older_count && next.older_count < 3; ++i)
          next.older[next.older_count++] = was.older[i];
      }
      g_occlusion_queries[query] = next;
      g_occlusion_excl[pair].count = 0;  // port 550: the pair's exclusions start again
      index = pair * 2;
    } else {  // END
      const auto it = g_occlusion_queries.find(query);
      if (it == g_occlusion_queries.end() || it->second.ended)
        return;
      it->second.ended = true;
      index = it->second.pair * 2 + 1;
    }
  }
  const bool begin = (flags & 2) != 0;
  render_thread::Queue([index, begin] {
    OcclusionReportLocked(index);
    // pgr3-nx (2026-12-01): the units of the pair's count, from the targets its draws went to (BindTargets).
    if (begin)
      g_occlusion_draw_ratio = 0.0f;
    else
      g_occlusion_ratio[index / 2].store(g_occlusion_draw_ratio, std::memory_order_release);
    g_occlusion_query_open = begin;
    g_occlusion_open_pair = begin ? index / 2 : UINT32_MAX;  // port 550: the pair the renderer's own draws are taken off
  });
}

// Port 550 (fnxf_xiii-2, renut_edram_stencil; gpu/occlusion_count_rule.h): the renderer's own samples inside a query
// pair (its exclusions' report pairs); false while any of them is not written yet.
bool PairOwnSamples(u32 pair, const volatile uint64_t *words, uint64_t &own) {
  own = 0;
  OcclusionExclusions excl;
  {
    std::lock_guard lock(g_occlusion_mutex);
    excl = g_occlusion_excl[pair % kOcclusionPairs];
  }
  for (u32 i = 0; i < excl.count && i < kExclusionsPerPair; ++i) {
    const volatile uint64_t *w = words + size_t(kOcclusionPairs + excl.slot[i] % kExcludePairs) * 4;
    if (!w[1] || !w[3])
      return false;
    own += OcclusionOwnSamples(w[0], w[2]);
  }
  return true;
}

// Port 550 (renut_edram_stencil, render/draw.cpp EdramStencilFromColourLocked): render thread, State().mutex held. The
// renderer's own draws between these two, while a game query is open, are kept out of its count: a pair of reports of
// their own around them, taken off the query's when it is answered. Nothing while no query is open.
void OcclusionExcludeBeginLocked() {
  g_occlusion_excl_pending = -1;
  if (!RealOcclusionOn() || !g_occlusion_query_open || g_occlusion_open_pair >= kOcclusionPairs)
    return;
  const volatile uint64_t *words = g_occlusion_words.load(std::memory_order_acquire);
  if (!words)
    return;
  const u32 e = g_occlusion_excl_next++ % kExcludePairs;
  auto *w = const_cast<uint64_t *>(words) + size_t(kOcclusionPairs + e) * 4;
  w[0] = w[1] = w[2] = w[3] = 0;
  OcclusionReportLocked((kOcclusionPairs + e) * 2);
  g_occlusion_excl_pending = int32_t(e);
}

void OcclusionExcludeEndLocked() {
  if (g_occlusion_excl_pending < 0)
    return;
  const u32 e = u32(g_occlusion_excl_pending);
  g_occlusion_excl_pending = -1;
  OcclusionReportLocked((kOcclusionPairs + e) * 2 + 1);
  if (g_occlusion_open_pair >= kOcclusionPairs)
    return;
  std::lock_guard lock(g_occlusion_mutex);
  OcclusionExclusions &x = g_occlusion_excl[g_occlusion_open_pair];
  if (x.count < kExclusionsPerPair) {
    x.slot[x.count++] = e;
  } else {
    static std::atomic<bool> told{false};
    if (!told.exchange(true))
      RGPU_INFO("[renut] occlusion queries: more than {} renderer draws in one query: the rest counted as the game's "
                "(renut_edram_stencil)", kExclusionsPerPair);
  }
}

// pgr3-nx (2026-12-01, the user: "please fix the sun glare"; renut_occlusion_real): the newest of a query object's
// pairs (its last BEGIN / END, then up to three before it) that the GPU has written both reports of, its count in
// guest samples (divided by g_occlusion_ratio: the render scale squared and the host's samples per pixel over the
// guest's). Unlike OcclusionSamples (Gears: the newest pair or visible), a game reading a query each frame before it
// issues it again gets a count a frame or two old.
// The answer (d3d_native.h OcclusionAnswer): kOcclusionIn with the count; kOcclusionPending while the query was issued
// under a second ago and no pair is in (a GetData hook answers "not ready", S_FALSE, as the console's D3D does while its
// GPU has not written the counts); kOcclusionNever for a query never issued (the console's GetData then sums blocks
// holding no counts: S_OK, 0 samples; PGR3's glare issues a query only after a GetData that said S_OK, so answering
// S_FALSE there stopped every glare query for good: Ryujinx run ryuglare4); kOcclusionStale when it has been pending
// for a second (a GPU that writes no reports: the hook answers as without real queries); kOcclusionOff.
int OcclusionLatest(u32 query, u32 &samples) {
  if (!RealOcclusionOn())
    return kOcclusionOff;
  const volatile uint64_t *words = g_occlusion_words.load(std::memory_order_acquire);
  if (!words)
    return kOcclusionNever;  // the pool is being made: its first query is issued after this answer
  u32 pairs[4];
  u32 count = 0;
  bool known = false;
  uint64_t begun_ns = 0;
  {
    std::lock_guard lock(g_occlusion_mutex);
    const auto it = g_occlusion_queries.find(query);
    if (it != g_occlusion_queries.end()) {
      known = true;
      begun_ns = it->second.begun_ns;
      if (it->second.ended)
        pairs[count++] = it->second.pair;
      for (u32 i = 0; i < it->second.older_count; ++i)
        pairs[count++] = it->second.older[i];
    }
  }
  bool in = false;
  for (u32 i = 0; i < count && !in; ++i) {
    const volatile uint64_t *w = words + size_t(pairs[i]) * 4;
    if (!w[1] || !w[3])
      continue;
    const uint64_t a = w[0], b = w[2];
    if (b < a)
      continue;
    uint64_t own = 0;  // port 550: the renderer's own draws inside it
    if (!PairOwnSamples(pairs[i], words, own))
      continue;
    float ratio = g_occlusion_ratio[pairs[i]].load(std::memory_order_acquire);
    if (!(ratio > 0.0f))
      ratio = 1.0f;
    samples = u32(std::min(double(OcclusionGameSamples(a, b, own)) / double(ratio) + 0.5, double(0xFFFFFFFFu)));
    g_occlusion_counts[samples ? 0 : 1].fetch_add(1, std::memory_order_relaxed);
    in = true;
  }
  int answer = kOcclusionIn;
  if (!in) {
    const uint64_t now_ns = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                         std::chrono::steady_clock::now().time_since_epoch()).count());
    answer = !known ? kOcclusionNever : now_ns - begun_ns < 1'000'000'000ull ? kOcclusionPending : kOcclusionStale;
    g_occlusion_counts[answer == kOcclusionPending ? 2 : 3].fetch_add(1, std::memory_order_relaxed);
  }
  static std::atomic<uint32_t> calls{0};
  const uint32_t n = calls.fetch_add(1, std::memory_order_relaxed) + 1;
  if (n <= 4 || n % 2000 == 0)
    RGPU_INFO("[renut] occlusion queries (renut_occlusion_real, OcclusionLatest), so far: {} with the GPU's count ({} "
              "of them 0 samples), {} not in yet, {} never issued or stale; this one {:08X}: {}",
              g_occlusion_counts[0].load() + g_occlusion_counts[1].load(), g_occlusion_counts[1].load(),
              g_occlusion_counts[2].load(), g_occlusion_counts[3].load(), query,
              in ? fmt::format("{} samples", samples)
                 : std::string(answer == kOcclusionPending ? "not in yet"
                               : answer == kOcclusionNever ? "never issued" : "stale"));
  return answer;
}

// The samples GetData reads for an issued query: the GPU's count once both reports are in, else the fallback.
u32 OcclusionSamples(u32 query, u32 fallback) {
  if (!RealOcclusionOn())
    return fallback;
  const volatile uint64_t *words = g_occlusion_words.load(std::memory_order_acquire);
  u32 pair = 0;
  bool have = false;
  {
    std::lock_guard lock(g_occlusion_mutex);
    const auto it = g_occlusion_queries.find(query);
    if (it != g_occlusion_queries.end() && it->second.ended) {
      pair = it->second.pair;
      have = true;
    }
  }
  u32 samples = fallback;
  if (!have || !words) {
    g_occlusion_counts[3].fetch_add(1, std::memory_order_relaxed);
  } else {
    const volatile uint64_t *w = words + size_t(pair) * 4;
    uint64_t own = 0;  // port 550: the renderer's own draws inside it
    if (w[1] && w[3] && PairOwnSamples(pair, words, own)) {
      const uint64_t a = w[0], b = w[2];
      samples = b >= a ? u32(std::min<uint64_t>(OcclusionGameSamples(a, b, own), 0xFFFFFFFFull)) : fallback;
      g_occlusion_counts[samples ? 0 : 1].fetch_add(1, std::memory_order_relaxed);
    } else {
      g_occlusion_counts[2].fetch_add(1, std::memory_order_relaxed);
    }
  }
  static std::atomic<uint32_t> calls{0};
  if ((calls.fetch_add(1, std::memory_order_relaxed) + 1) % 5000 == 0)
    RGPU_INFO("[renut] occlusion queries (renut_occlusion_real), so far: {} answered with the GPU's count ({} of them 0 "
              "samples: culled), {} not in yet (visible), {} without a pair (visible)",
              g_occlusion_counts[0].load() + g_occlusion_counts[1].load(), g_occlusion_counts[1].load(),
              g_occlusion_counts[2].load(), g_occlusion_counts[3].load());
  return samples;
}

bool AnswerOcclusionQuery(u32 query) {
  if (!banjo::renut_gpu::OcclusionQueriesOn())
    return false;
  u8 *q = GuestPtr<u8>(query);
  if (!q || QueryBe(q + 4) != 9 || !(q[20] & 0x40))
    return false;
  const u32 blocks = std::min<u32>(QueryBe(q + 148), 30);
  // Port 395 (Gears-NX): the GPU's count in the first block and 0 in the rest with renut_occlusion_real; off, 1000 in
  // every block, as before.
  const bool real = RealOcclusionOn();
  u32 samples = real ? OcclusionSamples(query, kQueryFakeSamples) : kQueryFakeSamples;
  bool answered = false;
  for (u32 i = 0; i < blocks; ++i) {
    const u32 pointer = QueryBe(q + 28 + 4 * i);
    if (!pointer)
      continue;
    // Every issued query, not only blocks holding the sentinel (under Renut they hold zeros or leftover memory): the
    // reference's answer for every query is 1000 passed.
    u8 *block = GuestPhysicalPtr<u8>(QueryBlockPhysical(pointer));
    std::memset(block, 0, 64);
    QueryLe(block + 0, samples);   // Total_A
    QueryLe(block + 16, samples);  // ZPass_A
    if (real)
      samples = 0;  // port 395: the later blocks add nothing (the count is the first block's)
    answered = true;
  }
  if (answered) {
    std::memset(q + 24, 0, 4);
    static uint32_t logged = 0;
    if (logged++ < 4)
      RGPU_INFO("[renut] occlusion query {:08X}: {} block(s) answered with {} samples passed, as the reference's GPU "
                "does (blur_renut_occlusion_queries)", query, blocks, kQueryFakeSamples);
  }
  return answered;
}
}  // namespace renut::gpu::native

// blur-nx (2026-11-10/11, port 76; its key 213): D3DQuery_GetData(query, data, size, flags) at the game's own address:
// the answer above, then the game's GetData (its __imp__), whose result the game gets. Under the emulated renderer the
// game's GetData alone (BANJO_RENUT_HOOK). One line in the hook list: RENUT_D3DQUERY_GETDATA_HOOK(sub_8224CD70);
// (blur-nx's address; the base registers none, see AnswerOcclusionQuery).
#define RENUT_D3DQUERY_GETDATA_HOOK(subroutine)                                                                   \
  REX_IMPORT(__imp__##subroutine, renut_query_get_data_original_##subroutine, u32(u32, u32, u32, u32));          \
  static u32 renut_query_get_data_##subroutine(u32 query, u32 data, u32 size, u32 flags) {                        \
    ::renut::gpu::native::AnswerOcclusionQuery(query);                                                            \
    return renut_query_get_data_original_##subroutine(query, data, size, flags);                                  \
  }                                                                                                               \
  BANJO_RENUT_HOOK(subroutine, renut_query_get_data_##subroutine)

// Port 395 (Gears-NX; renut_occlusion_real): a port's D3DQuery_Issue (the device at query +0, flags bit 2 BEGIN, bit 1
// END), the game's own first, then the query's report into the render thread's stream. One line in the hook list:
// RENUT_D3DQUERY_ISSUE_HOOK(sub_82242AC0); (Gears' address; the base registers none).
#define RENUT_D3DQUERY_ISSUE_HOOK(subroutine)                                                                     \
  REX_IMPORT(__imp__##subroutine, renut_query_issue_original_##subroutine, void(u32, u32));                       \
  static void renut_query_issue_##subroutine(u32 query, u32 flags) {                                              \
    renut_query_issue_original_##subroutine(query, flags);                                                        \
    ::renut::gpu::native::NoteOcclusionIssue(query, flags);                                                       \
  }                                                                                                               \
  BANJO_RENUT_HOOK(subroutine, renut_query_issue_##subroutine)

// Render states, by their index in N&B's table (off_82E506F0).
BANJO_RENUT_HOOK(sub_826C3DF0, SetRenderStateHook<10>);  // D3DDevice_SetRenderState_ZEnable  // katamari-nx: N&B sub_82635740, render state 10 setter (state tables, this game index 10)  // pgr4-nx: Katamari sub_824DC2F8 (D3DDevice_SetRenderState_ZEnable: render state table row 10 (Katamari 824DC2F8))
BANJO_RENUT_HOOK(sub_8205EAA0, SetRenderStateHook<10>);  // pgr4-nx gw: gw.xex's twin of sub_826C3DF0
BANJO_RENUT_HOOK(sub_826C3E60, SetRenderStateHook<11>);  // D3DDevice_SetRenderState_ZFunc  // katamari-nx: N&B sub_821CB040, render state 11 setter (state tables, this game index 11)  // pgr4-nx: Katamari sub_824DC368 (D3DDevice_SetRenderState_ZFunc: render state table row 11 (Katamari 824DC368))
BANJO_RENUT_HOOK(sub_8205EB10, SetRenderStateHook<11>);  // pgr4-nx gw: gw.xex's twin of sub_826C3E60
BANJO_RENUT_HOOK(sub_826C3E30, SetRenderStateHook<12>);  // D3DDevice_SetRenderState_ZWriteEnable  // katamari-nx: N&B sub_82635780, render state 12 setter (state tables, this game index 12)  // pgr4-nx: Katamari sub_824DC338 (D3DDevice_SetRenderState_ZWriteEnable: render state table row 12 (Katamari 824DC338))
BANJO_RENUT_HOOK(sub_8205EAE0, SetRenderStateHook<12>);  // pgr4-nx gw: gw.xex's twin of sub_826C3E30
BANJO_RENUT_HOOK(sub_826C36D0, SetRenderStateHook<13>);  // D3DDevice_SetRenderState_FillMode  // katamari-nx: N&B sub_8225D148, render state 13 setter (state tables, this game index 13)  // pgr4-nx: Katamari sub_824DBBD8 (D3DDevice_SetRenderState_FillMode: render state table row 13 (Katamari 824DBBD8))
BANJO_RENUT_HOOK(sub_8205E380, SetRenderStateHook<13>);  // pgr4-nx gw: gw.xex's twin of sub_826C36D0
BANJO_RENUT_HOOK(sub_826C36A0, SetRenderStateHook<14>);  // D3DDevice_SetRenderState_CullMode  // katamari-nx: N&B sub_8225D168, render state 14 setter (state tables, this game index 14)  // pgr4-nx: Katamari sub_824DBBA8 (D3DDevice_SetRenderState_CullMode: render state table row 14 (Katamari 824DBBA8))
BANJO_RENUT_HOOK(sub_8205E350, SetRenderStateHook<14>);  // pgr4-nx gw: gw.xex's twin of sub_826C36A0
BANJO_RENUT_HOOK(sub_826C3738, SetRenderStateHook<15>);  // D3DDevice_SetRenderState_AlphaBlendEnable  // katamari-nx: N&B sub_821F9748, render state 15 setter (state tables, this game index 15)  // pgr4-nx: Katamari sub_824DBC40 (D3DDevice_SetRenderState_AlphaBlendEnable: render state table row 15 (Katamari 824DBC40))
BANJO_RENUT_HOOK(sub_8205E3E8, SetRenderStateHook<15>);  // pgr4-nx gw: gw.xex's twin of sub_826C3738
BANJO_RENUT_HOOK(sub_826C3AC8, SetRenderStateHook<16>);  // D3DDevice_SetRenderState_SeparateAlphaBlendEnable  // katamari-nx: N&B sub_821F96C0, render state 16 setter (state tables, this game index 16)  // pgr4-nx: Katamari sub_824DBFD0 (D3DDevice_SetRenderState_SeparateAlphaBlendEnable: render state table row 16 (Katamari 824DBFD0))
BANJO_RENUT_HOOK(sub_8205E778, SetRenderStateHook<16>);  // pgr4-nx gw: gw.xex's twin of sub_826C3AC8
BANJO_RENUT_HOOK(sub_826C3BF8, SetRenderStateHook<17>);  // D3DDevice_SetRenderState_BlendFactor  // katamari-nx: N&B sub_8223D118, render state 17 setter (state tables, this game index 17)  // pgr4-nx: Katamari sub_824DC100 (D3DDevice_SetRenderState_BlendFactor: render state table row 17 (Katamari 824DC100))
BANJO_RENUT_HOOK(sub_8205E8A8, SetRenderStateHook<17>);  // pgr4-nx gw: gw.xex's twin of sub_826C3BF8
BANJO_RENUT_HOOK(sub_826C3858, SetRenderStateHook<18>);  // D3DDevice_SetRenderState_SrcBlend  // katamari-nx: N&B sub_821FF1D0, render state 18 setter (state tables, this game index 18)  // pgr4-nx: Katamari sub_824DBD60 (D3DDevice_SetRenderState_SrcBlend: render state table row 18 (Katamari 824DBD60))
BANJO_RENUT_HOOK(sub_8205E508, SetRenderStateHook<18>);  // pgr4-nx gw: gw.xex's twin of sub_826C3858
BANJO_RENUT_HOOK(sub_826C38E8, SetRenderStateHook<19>);  // D3DDevice_SetRenderState_DestBlend  // katamari-nx: N&B sub_821FF8D8, render state 19 setter (state tables, this game index 19)  // pgr4-nx: Katamari sub_824DBDF0 (D3DDevice_SetRenderState_DestBlend: render state table row 19 (Katamari 824DBDF0))
BANJO_RENUT_HOOK(sub_8205E598, SetRenderStateHook<19>);  // pgr4-nx gw: gw.xex's twin of sub_826C38E8
BANJO_RENUT_HOOK(sub_826C37C8, SetRenderStateHook<20>);  // D3DDevice_SetRenderState_BlendOp  // katamari-nx: N&B sub_821F54F0, render state 20 setter (state tables, this game index 20)  // pgr4-nx: Katamari sub_824DBCD0 (D3DDevice_SetRenderState_BlendOp: render state table row 20 (Katamari 824DBCD0))
BANJO_RENUT_HOOK(sub_8205E478, SetRenderStateHook<20>);  // pgr4-nx gw: gw.xex's twin of sub_826C37C8
BANJO_RENUT_HOOK(sub_826C39E8, SetRenderStateHook<21>);  // D3DDevice_SetRenderState_SrcBlendAlpha  // katamari-nx: N&B sub_82235CD8, render state 21 setter (state tables, this game index 21)  // pgr4-nx: Katamari sub_824DBEF0 (D3DDevice_SetRenderState_SrcBlendAlpha: render state table row 21 (Katamari 824DBEF0))
BANJO_RENUT_HOOK(sub_8205E698, SetRenderStateHook<21>);  // pgr4-nx gw: gw.xex's twin of sub_826C39E8
BANJO_RENUT_HOOK(sub_826C3A58, SetRenderStateHook<22>);  // D3DDevice_SetRenderState_DestBlendAlpha  // katamari-nx: N&B sub_821EFB00, render state 22 setter (state tables, this game index 22)  // pgr4-nx: Katamari sub_824DBF60 (D3DDevice_SetRenderState_DestBlendAlpha: render state table row 22 (Katamari 824DBF60))
BANJO_RENUT_HOOK(sub_8205E708, SetRenderStateHook<22>);  // pgr4-nx gw: gw.xex's twin of sub_826C3A58
BANJO_RENUT_HOOK(sub_826C3978, SetRenderStateHook<23>);  // D3DDevice_SetRenderState_BlendOpAlpha  // katamari-nx: N&B sub_821EE830, render state 23 setter (state tables, this game index 23)  // pgr4-nx: Katamari sub_824DBE80 (D3DDevice_SetRenderState_BlendOpAlpha: render state table row 23 (Katamari 824DBE80))
BANJO_RENUT_HOOK(sub_8205E628, SetRenderStateHook<23>);  // pgr4-nx gw: gw.xex's twin of sub_826C3978
BANJO_RENUT_HOOK(sub_826C3700, SetRenderStateHook<24>);  // D3DDevice_SetRenderState_AlphaTestEnable  // katamari-nx: N&B sub_82635498, render state 24 setter (state tables, this game index 24)  // pgr4-nx: Katamari sub_824DBC08 (D3DDevice_SetRenderState_AlphaTestEnable: render state table row 24 (Katamari 824DBC08))
BANJO_RENUT_HOOK(sub_8205E3B0, SetRenderStateHook<24>);  // pgr4-nx gw: gw.xex's twin of sub_826C3700
BANJO_RENUT_HOOK(sub_826C3B60, SetRenderStateHook<25>);  // D3DDevice_SetRenderState_AlphaRef  // katamari-nx: N&B sub_82635550, render state 25 setter (state tables, this game index 25)  // pgr4-nx: Katamari sub_824DC068 (D3DDevice_SetRenderState_AlphaRef: render state table row 25 (Katamari 824DC068))
BANJO_RENUT_HOOK(sub_8205E810, SetRenderStateHook<25>);  // pgr4-nx gw: gw.xex's twin of sub_826C3B60
BANJO_RENUT_HOOK(sub_826C3BC8, SetRenderStateHook<26>);  // D3DDevice_SetRenderState_AlphaFunc  // katamari-nx: N&B sub_826355B8, render state 26 setter (state tables, this game index 26)  // pgr4-nx: Katamari sub_824DC0D0 (D3DDevice_SetRenderState_AlphaFunc: render state table row 26 (Katamari 824DC0D0))
BANJO_RENUT_HOOK(sub_8205E878, SetRenderStateHook<26>);  // pgr4-nx gw: gw.xex's twin of sub_826C3BC8
BANJO_RENUT_HOOK(sub_826C3E98, SetRenderStateHook<27>);  // D3DDevice_SetRenderState_StencilEnable  // katamari-nx: N&B sub_826357C0, render state 27 setter (state tables, this game index 27)  // pgr4-nx: Katamari sub_824DC3A0 (D3DDevice_SetRenderState_StencilEnable: render state table row 27 (Katamari 824DC3A0))
BANJO_RENUT_HOOK(sub_8205EB48, SetRenderStateHook<27>);  // pgr4-nx gw: gw.xex's twin of sub_826C3E98
BANJO_RENUT_HOOK(sub_826C3ED8, SetRenderStateHook<28>);  // D3DDevice_SetRenderState_TwoSidedStencilMode  // katamari-nx: N&B sub_82635800, render state 28 setter (state tables, this game index 28)  // pgr4-nx: Katamari sub_824DC3E0 (D3DDevice_SetRenderState_TwoSidedStencilMode: render state table row 28 (Katamari 824DC3E0))
BANJO_RENUT_HOOK(sub_8205EB88, SetRenderStateHook<28>);  // pgr4-nx gw: gw.xex's twin of sub_826C3ED8
BANJO_RENUT_HOOK(sub_826C3F40, SetRenderStateHook<29>);  // D3DDevice_SetRenderState_StencilFail  // katamari-nx: N&B sub_82635868, render state 29 setter (state tables, this game index 29)  // pgr4-nx: Katamari sub_824DC448 (D3DDevice_SetRenderState_StencilFail: render state table row 29 (Katamari 824DC448))
BANJO_RENUT_HOOK(sub_8205EBF0, SetRenderStateHook<29>);  // pgr4-nx gw: gw.xex's twin of sub_826C3F40
BANJO_RENUT_HOOK(sub_826C3F78, SetRenderStateHook<30>);  // D3DDevice_SetRenderState_StencilZFail  // katamari-nx: N&B sub_826358A0, render state 30 setter (state tables, this game index 30)  // pgr4-nx: Katamari sub_824DC480 (D3DDevice_SetRenderState_StencilZFail: render state table row 30 (Katamari 824DC480))
BANJO_RENUT_HOOK(sub_8205EC28, SetRenderStateHook<30>);  // pgr4-nx gw: gw.xex's twin of sub_826C3F78
BANJO_RENUT_HOOK(sub_826C3FB0, SetRenderStateHook<31>);  // D3DDevice_SetRenderState_StencilPass  // katamari-nx: N&B sub_826358D8, render state 31 setter (state tables, this game index 31)  // pgr4-nx: Katamari sub_824DC4B8 (D3DDevice_SetRenderState_StencilPass: render state table row 31 (Katamari 824DC4B8))
BANJO_RENUT_HOOK(sub_8205EC60, SetRenderStateHook<31>);  // pgr4-nx gw: gw.xex's twin of sub_826C3FB0
BANJO_RENUT_HOOK(sub_826C3F10, SetRenderStateHook<32>);  // D3DDevice_SetRenderState_StencilFunc  // katamari-nx: N&B sub_82635838, render state 32 setter (state tables, this game index 32)  // pgr4-nx: Katamari sub_824DC418 (D3DDevice_SetRenderState_StencilFunc: render state table row 32 (Katamari 824DC418))
BANJO_RENUT_HOOK(sub_8205EBC0, SetRenderStateHook<32>);  // pgr4-nx gw: gw.xex's twin of sub_826C3F10
BANJO_RENUT_HOOK(sub_826C40B0, SetRenderStateHook<33>);  // D3DDevice_SetRenderState_StencilRef  // katamari-nx: N&B sub_826359D8, render state 33 setter (state tables, this game index 33)  // pgr4-nx: Katamari sub_824DC5B8 (D3DDevice_SetRenderState_StencilRef: render state table row 33 (Katamari 824DC5B8))
BANJO_RENUT_HOOK(sub_8205ED60, SetRenderStateHook<33>);  // pgr4-nx gw: gw.xex's twin of sub_826C40B0
BANJO_RENUT_HOOK(sub_826C40D0, SetRenderStateHook<34>);  // D3DDevice_SetRenderState_StencilMask  // katamari-nx: N&B sub_826359F8, render state 34 setter (state tables, this game index 34)  // pgr4-nx: Katamari sub_824DC5D8 (D3DDevice_SetRenderState_StencilMask: render state table row 34 (Katamari 824DC5D8))
BANJO_RENUT_HOOK(sub_8205ED80, SetRenderStateHook<34>);  // pgr4-nx gw: gw.xex's twin of sub_826C40D0
BANJO_RENUT_HOOK(sub_826C40F0, SetRenderStateHook<35>);  // D3DDevice_SetRenderState_StencilWriteMask  // katamari-nx: N&B sub_82635A18, render state 35 setter (state tables, this game index 35)  // pgr4-nx: Katamari sub_824DC5F8 (D3DDevice_SetRenderState_StencilWriteMask: render state table row 35 (Katamari 824DC5F8))
BANJO_RENUT_HOOK(sub_8205EDA0, SetRenderStateHook<35>);  // pgr4-nx gw: gw.xex's twin of sub_826C40F0
BANJO_RENUT_HOOK(sub_826C4010, SetRenderStateHook<36>);  // D3DDevice_SetRenderState_CCWStencilFail  // katamari-nx: N&B sub_82635938, render state 36 setter (state tables, this game index 36)  // pgr4-nx: Katamari sub_824DC518 (D3DDevice_SetRenderState_CCWStencilFail: render state table row 36 (Katamari 824DC518))
BANJO_RENUT_HOOK(sub_8205ECC0, SetRenderStateHook<36>);  // pgr4-nx gw: gw.xex's twin of sub_826C4010
BANJO_RENUT_HOOK(sub_826C4048, SetRenderStateHook<37>);  // D3DDevice_SetRenderState_CCWStencilZFail  // katamari-nx: N&B sub_82635970, render state 37 setter (state tables, this game index 37)  // pgr4-nx: Katamari sub_824DC550 (D3DDevice_SetRenderState_CCWStencilZFail: render state table row 37 (Katamari 824DC550))
BANJO_RENUT_HOOK(sub_8205ECF8, SetRenderStateHook<37>);  // pgr4-nx gw: gw.xex's twin of sub_826C4048
BANJO_RENUT_HOOK(sub_826C4080, SetRenderStateHook<38>);  // D3DDevice_SetRenderState_CCWStencilPass  // katamari-nx: N&B sub_826359A8, render state 38 setter (state tables, this game index 38)  // pgr4-nx: Katamari sub_824DC588 (D3DDevice_SetRenderState_CCWStencilPass: render state table row 38 (Katamari 824DC588))
BANJO_RENUT_HOOK(sub_8205ED30, SetRenderStateHook<38>);  // pgr4-nx gw: gw.xex's twin of sub_826C4080
BANJO_RENUT_HOOK(sub_826C3FE0, SetRenderStateHook<39>);  // D3DDevice_SetRenderState_CCWStencilFunc  // katamari-nx: N&B sub_82635908, render state 39 setter (state tables, this game index 39)  // pgr4-nx: Katamari sub_824DC4E8 (D3DDevice_SetRenderState_CCWStencilFunc: render state table row 39 (Katamari 824DC4E8))
BANJO_RENUT_HOOK(sub_8205EC90, SetRenderStateHook<39>);  // pgr4-nx gw: gw.xex's twin of sub_826C3FE0
BANJO_RENUT_HOOK(sub_826C4110, SetRenderStateHook<40>);  // D3DDevice_SetRenderState_CCWStencilRef  // katamari-nx: N&B sub_82635A38, render state 40 setter (state tables, this game index 40)  // pgr4-nx: Katamari sub_824DC618 (D3DDevice_SetRenderState_CCWStencilRef: render state table row 40 (Katamari 824DC618))
BANJO_RENUT_HOOK(sub_8205EDC0, SetRenderStateHook<40>);  // pgr4-nx gw: gw.xex's twin of sub_826C4110
BANJO_RENUT_HOOK(sub_826C4130, SetRenderStateHook<41>);  // D3DDevice_SetRenderState_CCWStencilMask  // katamari-nx: N&B sub_82635A58, render state 41 setter (state tables, this game index 41)  // pgr4-nx: Katamari sub_824DC638 (D3DDevice_SetRenderState_CCWStencilMask: render state table row 41 (Katamari 824DC638))
BANJO_RENUT_HOOK(sub_8205EDE0, SetRenderStateHook<41>);  // pgr4-nx gw: gw.xex's twin of sub_826C4130
BANJO_RENUT_HOOK(sub_826C4150, SetRenderStateHook<42>);  // D3DDevice_SetRenderState_CCWStencilWriteMask  // katamari-nx: N&B sub_82635A78, render state 42 setter (state tables, this game index 42)  // pgr4-nx: Katamari sub_824DC658 (D3DDevice_SetRenderState_CCWStencilWriteMask: render state table row 42 (Katamari 824DC658))
BANJO_RENUT_HOOK(sub_8205EE00, SetRenderStateHook<42>);  // pgr4-nx gw: gw.xex's twin of sub_826C4150
BANJO_RENUT_HOOK(sub_826C4170, SetRenderStateHook<43>);  // D3DDevice_SetRenderState_ClipPlaneEnable  // katamari-nx: N&B sub_8225D188, render state 43 setter (state tables, this game index 43)  // pgr4-nx: Katamari sub_824DC678 (D3DDevice_SetRenderState_ClipPlaneEnable: render state table row 43 (Katamari 824DC678))
BANJO_RENUT_HOOK(sub_8205EE20, SetRenderStateHook<43>);  // pgr4-nx gw: gw.xex's twin of sub_826C4170
BANJO_RENUT_HOOK(sub_826C4498, SetRenderStateHook<44>);  // D3DDevice_SetRenderState_PointSize  // katamari-nx: N&B sub_82635CC0, render state 44 setter (state tables, this game index 44)  // pgr4-nx: Katamari sub_824DC9A0 (D3DDevice_SetRenderState_PointSize: render state table row 44 (Katamari 824DC9A0))
BANJO_RENUT_HOOK(sub_8205F148, SetRenderStateHook<44>);  // pgr4-nx gw: gw.xex's twin of sub_826C4498
BANJO_RENUT_HOOK(sub_826C44F8, SetRenderStateHook<45>);  // D3DDevice_SetRenderState_PointSizeMin  // katamari-nx: N&B sub_82635D20, render state 45 setter (state tables, this game index 45)  // pgr4-nx: Katamari sub_824DCA00 (D3DDevice_SetRenderState_PointSizeMin: render state table row 45 (Katamari 824DCA00))
BANJO_RENUT_HOOK(sub_8205F1A8, SetRenderStateHook<45>);  // pgr4-nx gw: gw.xex's twin of sub_826C44F8
BANJO_RENUT_HOOK(sub_826C4488, SetRenderStateHook<46>);  // D3DDevice_SetRenderState_PointSpriteEnable  // katamari-nx: N&B sub_82635CB0, render state 46 setter (state tables, this game index 46)  // pgr4-nx: Katamari sub_824DC990 (D3DDevice_SetRenderState_PointSpriteEnable: render state table row 46 (Katamari 824DC990))
BANJO_RENUT_HOOK(sub_8205F138, SetRenderStateHook<46>);  // pgr4-nx gw: gw.xex's twin of sub_826C4488
BANJO_RENUT_HOOK(sub_826C4550, SetRenderStateHook<47>);  // D3DDevice_SetRenderState_PointSizeMax  // katamari-nx: N&B sub_822371C0, render state 47 setter (state tables, this game index 47)  // pgr4-nx: Katamari sub_824DCA58 (D3DDevice_SetRenderState_PointSizeMax: render state table row 47 (Katamari 824DCA58))
BANJO_RENUT_HOOK(sub_8205F200, SetRenderStateHook<47>);  // pgr4-nx gw: gw.xex's twin of sub_826C4550
BANJO_RENUT_HOOK(sub_826C4338, SetRenderStateHook<48>);  // D3DDevice_SetRenderState_MultiSampleAntiAlias  // katamari-nx: N&B sub_82635B98, render state 48 setter (state tables, this game index 48)  // pgr4-nx: Katamari sub_824DC840 (D3DDevice_SetRenderState_MultiSampleAntiAlias: render state table row 48 (Katamari 824DC840))
BANJO_RENUT_HOOK(sub_8205EFE8, SetRenderStateHook<48>);  // pgr4-nx gw: gw.xex's twin of sub_826C4338
BANJO_RENUT_HOOK(sub_826C4368, SetRenderStateHook<49>);  // D3DDevice_SetRenderState_MultiSampleMask  // katamari-nx: N&B sub_82635BC8, render state 49 setter (state tables, this game index 49)  // pgr4-nx: Katamari sub_824DC870 (D3DDevice_SetRenderState_MultiSampleMask: render state table row 49 (Katamari 824DC870))
BANJO_RENUT_HOOK(sub_8205F018, SetRenderStateHook<49>);  // pgr4-nx gw: gw.xex's twin of sub_826C4368
BANJO_RENUT_HOOK(sub_826C6368, SetRenderStateHook<50>);  // D3DDevice_SetRenderState_ScissorTestEnable  // katamari-nx: N&B sub_82635AA8, render state 50 setter (state tables, this game index 50)  // pgr4-nx: Katamari sub_824DE720 (D3DDevice_SetRenderState_ScissorTestEnable: render state table row 50 (Katamari 824DE720))
BANJO_RENUT_HOOK(sub_82060EC8, SetRenderStateHook<50>);  // pgr4-nx gw: gw.xex's twin of sub_826C6368
BANJO_RENUT_HOOK(sub_826C41C8, SetRenderStateHook<51>);  // D3DDevice_SetRenderState_SlopeScaleDepthBias  // katamari-nx: N&B sub_82635AC0, render state 51 setter (state tables, this game index 51)  // pgr4-nx: Katamari sub_824DC6D0 (D3DDevice_SetRenderState_SlopeScaleDepthBias: render state table row 51 (Katamari 824DC6D0))
BANJO_RENUT_HOOK(sub_8205EE78, SetRenderStateHook<51>);  // pgr4-nx gw: gw.xex's twin of sub_826C41C8
BANJO_RENUT_HOOK(sub_826C4290, SetRenderStateHook<52>);  // D3DDevice_SetRenderState_DepthBias  // katamari-nx: N&B sub_821CAFA8, render state 52 setter (state tables, this game index 52)  // pgr4-nx: Katamari sub_824DC798 (D3DDevice_SetRenderState_DepthBias: render state table row 52 (Katamari 824DC798))
BANJO_RENUT_HOOK(sub_8205EF40, SetRenderStateHook<52>);  // pgr4-nx gw: gw.xex's twin of sub_826C4290
BANJO_RENUT_HOOK(sub_826C4388, SetRenderStateHook<53>);  // D3DDevice_SetRenderState_ColorWriteEnable  // katamari-nx: N&B sub_821CAF70, render state 53 setter (state tables, this game index 53)  // pgr4-nx: Katamari sub_824DC890 (D3DDevice_SetRenderState_ColorWriteEnable: render state table row 53 (Katamari 824DC890))
BANJO_RENUT_HOOK(sub_8205F038, SetRenderStateHook<53>);  // pgr4-nx gw: gw.xex's twin of sub_826C4388
BANJO_RENUT_HOOK(sub_826C43C8, SetRenderStateHook<54>);  // D3DDevice_SetRenderState_ColorWriteEnable1  // katamari-nx: N&B sub_82635BF0, render state 54 setter (state tables, this game index 54)  // pgr4-nx: Katamari sub_824DC8D0 (D3DDevice_SetRenderState_ColorWriteEnable1: render state table row 54 (Katamari 824DC8D0))
BANJO_RENUT_HOOK(sub_8205F078, SetRenderStateHook<54>);  // pgr4-nx gw: gw.xex's twin of sub_826C43C8
BANJO_RENUT_HOOK(sub_826C4408, SetRenderStateHook<55>);  // D3DDevice_SetRenderState_ColorWriteEnable2  // katamari-nx: N&B sub_82635C30, render state 55 setter (state tables, this game index 55)  // pgr4-nx: Katamari sub_824DC910 (D3DDevice_SetRenderState_ColorWriteEnable2: render state table row 55 (Katamari 824DC910))
BANJO_RENUT_HOOK(sub_8205F0B8, SetRenderStateHook<55>);  // pgr4-nx gw: gw.xex's twin of sub_826C4408
BANJO_RENUT_HOOK(sub_826C4448, SetRenderStateHook<56>);  // D3DDevice_SetRenderState_ColorWriteEnable3  // katamari-nx: N&B sub_82635C70, render state 56 setter (state tables, this game index 56)  // pgr4-nx: Katamari sub_824DC950 (D3DDevice_SetRenderState_ColorWriteEnable3: render state table row 56 (Katamari 824DC950))
BANJO_RENUT_HOOK(sub_8205F0F8, SetRenderStateHook<56>);  // pgr4-nx gw: gw.xex's twin of sub_826C4448
BANJO_RENUT_HOOK(sub_826C4C88, SetRenderStateHook<57>);  // D3DDevice_SetRenderState_TessellationMode  // katamari-nx: N&B sub_826363C8, render state 57 setter (state tables, this game index 57)  // pgr4-nx: Katamari sub_824DD190 (D3DDevice_SetRenderState_TessellationMode: render state table row 57 (Katamari 824DD190))
BANJO_RENUT_HOOK(sub_8205F938, SetRenderStateHook<57>);  // pgr4-nx gw: gw.xex's twin of sub_826C4C88
BANJO_RENUT_HOOK(sub_826C4C18, SetRenderStateHook<58>);  // D3DDevice_SetRenderState_MinTessellationLevel  // katamari-nx: N&B sub_82636358, render state 58 setter (state tables, this game index 58)  // pgr4-nx: Katamari sub_824DD120 (D3DDevice_SetRenderState_MinTessellationLevel: render state table row 58 (Katamari 824DD120))
BANJO_RENUT_HOOK(sub_8205F8C8, SetRenderStateHook<58>);  // pgr4-nx gw: gw.xex's twin of sub_826C4C18
BANJO_RENUT_HOOK(sub_826C4C50, SetRenderStateHook<59>);  // D3DDevice_SetRenderState_MaxTessellationLevel  // katamari-nx: N&B sub_82636390, render state 59 setter (state tables, this game index 59)  // pgr4-nx: Katamari sub_824DD158 (D3DDevice_SetRenderState_MaxTessellationLevel: render state table row 59 (Katamari 824DD158))
BANJO_RENUT_HOOK(sub_8205F900, SetRenderStateHook<59>);  // pgr4-nx gw: gw.xex's twin of sub_826C4C50
BANJO_RENUT_HOOK(sub_826C45A8, SetRenderStateHook<60>);  // D3DDevice_SetRenderState_Wrap0  // katamari-nx: N&B sub_82635D88, render state 60 setter (state tables, this game index 60)  // pgr4-nx: Katamari sub_824DCAB0 (D3DDevice_SetRenderState_Wrap0: render state table row 60 (Katamari 824DCAB0))
BANJO_RENUT_HOOK(sub_8205F258, SetRenderStateHook<60>);  // pgr4-nx gw: gw.xex's twin of sub_826C45A8
BANJO_RENUT_HOOK(sub_826C45C8, SetRenderStateHook<61>);  // D3DDevice_SetRenderState_Wrap1  // katamari-nx: N&B sub_82635DA8, render state 61 setter (state tables, this game index 61)  // pgr4-nx: Katamari sub_824DCAD0 (D3DDevice_SetRenderState_Wrap1: render state table row 61 (Katamari 824DCAD0))
BANJO_RENUT_HOOK(sub_8205F278, SetRenderStateHook<61>);  // pgr4-nx gw: gw.xex's twin of sub_826C45C8
BANJO_RENUT_HOOK(sub_826C45F0, SetRenderStateHook<62>);  // D3DDevice_SetRenderState_Wrap2  // katamari-nx: N&B sub_82635DD0, render state 62 setter (state tables, this game index 62)  // pgr4-nx: Katamari sub_824DCAF8 (D3DDevice_SetRenderState_Wrap2: render state table row 62 (Katamari 824DCAF8))
BANJO_RENUT_HOOK(sub_8205F2A0, SetRenderStateHook<62>);  // pgr4-nx gw: gw.xex's twin of sub_826C45F0
BANJO_RENUT_HOOK(sub_826C4618, SetRenderStateHook<63>);  // D3DDevice_SetRenderState_Wrap3  // katamari-nx: N&B sub_82635DF8, render state 63 setter (state tables, this game index 63)  // pgr4-nx: Katamari sub_824DCB20 (D3DDevice_SetRenderState_Wrap3: render state table row 63 (Katamari 824DCB20))
BANJO_RENUT_HOOK(sub_8205F2C8, SetRenderStateHook<63>);  // pgr4-nx gw: gw.xex's twin of sub_826C4618
BANJO_RENUT_HOOK(sub_826C4640, SetRenderStateHook<64>);  // D3DDevice_SetRenderState_Wrap4  // katamari-nx: N&B sub_82635E20, render state 64 setter (state tables, this game index 64)  // pgr4-nx: Katamari sub_824DCB48 (D3DDevice_SetRenderState_Wrap4: render state table row 64 (Katamari 824DCB48))
BANJO_RENUT_HOOK(sub_8205F2F0, SetRenderStateHook<64>);  // pgr4-nx gw: gw.xex's twin of sub_826C4640
BANJO_RENUT_HOOK(sub_826C4668, SetRenderStateHook<65>);  // D3DDevice_SetRenderState_Wrap5  // katamari-nx: N&B sub_82635E48, render state 65 setter (state tables, this game index 65)  // pgr4-nx: Katamari sub_824DCB70 (D3DDevice_SetRenderState_Wrap5: render state table row 65 (Katamari 824DCB70))
BANJO_RENUT_HOOK(sub_8205F318, SetRenderStateHook<65>);  // pgr4-nx gw: gw.xex's twin of sub_826C4668
BANJO_RENUT_HOOK(sub_826C4690, SetRenderStateHook<66>);  // D3DDevice_SetRenderState_Wrap6  // katamari-nx: N&B sub_82635E70, render state 66 setter (state tables, this game index 66)  // pgr4-nx: Katamari sub_824DCB98 (D3DDevice_SetRenderState_Wrap6: render state table row 66 (Katamari 824DCB98))
BANJO_RENUT_HOOK(sub_8205F340, SetRenderStateHook<66>);  // pgr4-nx gw: gw.xex's twin of sub_826C4690
BANJO_RENUT_HOOK(sub_826C46B8, SetRenderStateHook<67>);  // D3DDevice_SetRenderState_Wrap7  // katamari-nx: N&B sub_82635E98, render state 67 setter (state tables, this game index 67)  // pgr4-nx: Katamari sub_824DCBC0 (D3DDevice_SetRenderState_Wrap7: render state table row 67 (Katamari 824DCBC0))
BANJO_RENUT_HOOK(sub_8205F368, SetRenderStateHook<67>);  // pgr4-nx gw: gw.xex's twin of sub_826C46B8
BANJO_RENUT_HOOK(sub_826C46D8, SetRenderStateHook<68>);  // D3DDevice_SetRenderState_Wrap8  // katamari-nx: N&B sub_82635EB8, render state 68 setter (state tables, this game index 68)  // pgr4-nx: Katamari sub_824DCBE0 (D3DDevice_SetRenderState_Wrap8: render state table row 68 (Katamari 824DCBE0))
BANJO_RENUT_HOOK(sub_8205F388, SetRenderStateHook<68>);  // pgr4-nx gw: gw.xex's twin of sub_826C46D8
BANJO_RENUT_HOOK(sub_826C46F8, SetRenderStateHook<69>);  // D3DDevice_SetRenderState_Wrap9  // katamari-nx: N&B sub_82635ED8, render state 69 setter (state tables, this game index 69)  // pgr4-nx: Katamari sub_824DCC00 (D3DDevice_SetRenderState_Wrap9: render state table row 69 (Katamari 824DCC00))
BANJO_RENUT_HOOK(sub_8205F3A8, SetRenderStateHook<69>);  // pgr4-nx gw: gw.xex's twin of sub_826C46F8
BANJO_RENUT_HOOK(sub_826C4720, SetRenderStateHook<70>);  // D3DDevice_SetRenderState_Wrap10  // katamari-nx: N&B sub_82635F00, render state 70 setter (state tables, this game index 70)  // pgr4-nx: Katamari sub_824DCC28 (D3DDevice_SetRenderState_Wrap10: render state table row 70 (Katamari 824DCC28))
BANJO_RENUT_HOOK(sub_8205F3D0, SetRenderStateHook<70>);  // pgr4-nx gw: gw.xex's twin of sub_826C4720
BANJO_RENUT_HOOK(sub_826C4748, SetRenderStateHook<71>);  // D3DDevice_SetRenderState_Wrap11  // katamari-nx: N&B sub_82635F28, render state 71 setter (state tables, this game index 71)  // pgr4-nx: Katamari sub_824DCC50 (D3DDevice_SetRenderState_Wrap11: render state table row 71 (Katamari 824DCC50))
BANJO_RENUT_HOOK(sub_8205F3F8, SetRenderStateHook<71>);  // pgr4-nx gw: gw.xex's twin of sub_826C4748
BANJO_RENUT_HOOK(sub_826C4770, SetRenderStateHook<72>);  // D3DDevice_SetRenderState_Wrap12  // katamari-nx: N&B sub_82635F50, render state 72 setter (state tables, this game index 72)  // pgr4-nx: Katamari sub_824DCC78 (D3DDevice_SetRenderState_Wrap12: render state table row 72 (Katamari 824DCC78))
BANJO_RENUT_HOOK(sub_8205F420, SetRenderStateHook<72>);  // pgr4-nx gw: gw.xex's twin of sub_826C4770
BANJO_RENUT_HOOK(sub_826C4798, SetRenderStateHook<73>);  // D3DDevice_SetRenderState_Wrap13  // katamari-nx: N&B sub_82635F78, render state 73 setter (state tables, this game index 73)  // pgr4-nx: Katamari sub_824DCCA0 (D3DDevice_SetRenderState_Wrap13: render state table row 73 (Katamari 824DCCA0))
BANJO_RENUT_HOOK(sub_8205F448, SetRenderStateHook<73>);  // pgr4-nx gw: gw.xex's twin of sub_826C4798
BANJO_RENUT_HOOK(sub_826C47C0, SetRenderStateHook<74>);  // D3DDevice_SetRenderState_Wrap14  // katamari-nx: N&B sub_82635FA0, render state 74 setter (state tables, this game index 74)  // pgr4-nx: Katamari sub_824DCCC8 (D3DDevice_SetRenderState_Wrap14: render state table row 74 (Katamari 824DCCC8))
BANJO_RENUT_HOOK(sub_8205F470, SetRenderStateHook<74>);  // pgr4-nx gw: gw.xex's twin of sub_826C47C0
BANJO_RENUT_HOOK(sub_826C47E8, SetRenderStateHook<75>);  // D3DDevice_SetRenderState_Wrap15  // katamari-nx: N&B sub_82635FC8, render state 75 setter (state tables, this game index 75)  // pgr4-nx: Katamari sub_824DCCF0 (D3DDevice_SetRenderState_Wrap15: render state table row 75 (Katamari 824DCCF0))
BANJO_RENUT_HOOK(sub_8205F498, SetRenderStateHook<75>);  // pgr4-nx gw: gw.xex's twin of sub_826C47E8
BANJO_RENUT_HOOK(sub_826C4908, SetRenderStateHook<76>);  // D3DDevice_SetRenderState_ViewportEnable  // katamari-nx: N&B sub_821D53E8, render state 76 setter (state tables, this game index 76)  // pgr4-nx: Katamari sub_824DCE10 (D3DDevice_SetRenderState_ViewportEnable: render state table row 76 (Katamari 824DCE10))
BANJO_RENUT_HOOK(sub_8205F5B8, SetRenderStateHook<76>);  // pgr4-nx gw: gw.xex's twin of sub_826C4908
BANJO_RENUT_HOOK(sub_826C4958, SetRenderStateHook<77>);  // D3DDevice_SetRenderState_HighPrecisionBlendEnable  // katamari-nx: N&B sub_826360F8, render state 77 setter (state tables, this game index 77)  // pgr4-nx: Katamari sub_824DCE60 (D3DDevice_SetRenderState_HighPrecisionBlendEnable: render state table row 77 (Katamari 824DCE60))
BANJO_RENUT_HOOK(sub_8205F608, SetRenderStateHook<77>);  // pgr4-nx gw: gw.xex's twin of sub_826C4958
BANJO_RENUT_HOOK(sub_826C4A08, SetRenderStateHook<78>);  // D3DDevice_SetRenderState_HighPrecisionBlendEnable1  // katamari-nx: N&B sub_82636190, render state 78 setter (state tables, this game index 78)  // pgr4-nx: Katamari sub_824DCF10 (D3DDevice_SetRenderState_HighPrecisionBlendEnable1: render state table row 78 (Katamari 824DCF10))
BANJO_RENUT_HOOK(sub_8205F6B8, SetRenderStateHook<78>);  // pgr4-nx gw: gw.xex's twin of sub_826C4A08
BANJO_RENUT_HOOK(sub_826C4AB8, SetRenderStateHook<79>);  // D3DDevice_SetRenderState_HighPrecisionBlendEnable2  // katamari-nx: N&B sub_82636228, render state 79 setter (state tables, this game index 79)  // pgr4-nx: Katamari sub_824DCFC0 (D3DDevice_SetRenderState_HighPrecisionBlendEnable2: render state table row 79 (Katamari 824DCFC0))
BANJO_RENUT_HOOK(sub_8205F768, SetRenderStateHook<79>);  // pgr4-nx gw: gw.xex's twin of sub_826C4AB8
BANJO_RENUT_HOOK(sub_826C4B68, SetRenderStateHook<80>);  // D3DDevice_SetRenderState_HighPrecisionBlendEnable3  // katamari-nx: N&B sub_826362C0, render state 80 setter (state tables, this game index 80)  // pgr4-nx: Katamari sub_824DD070 (D3DDevice_SetRenderState_HighPrecisionBlendEnable3: render state table row 80 (Katamari 824DD070))
BANJO_RENUT_HOOK(sub_8205F818, SetRenderStateHook<80>);  // pgr4-nx gw: gw.xex's twin of sub_826C4B68
BANJO_RENUT_HOOK(sub_826C4CC0, SetRenderStateHook<81>);  // D3DDevice_SetRenderState_HalfPixelOffset  // katamari-nx: N&B sub_82636400, render state 81 setter (state tables, this game index 81)  // pgr4-nx: Katamari sub_824DD1C8 (D3DDevice_SetRenderState_HalfPixelOffset: render state table row 81 (Katamari 824DD1C8))
BANJO_RENUT_HOOK(sub_8205F970, SetRenderStateHook<81>);  // pgr4-nx gw: gw.xex's twin of sub_826C4CC0
BANJO_RENUT_HOOK(sub_826C4CF8, SetRenderStateHook<82>);  // D3DDevice_SetRenderState_PrimitiveResetEnable  // katamari-nx: N&B sub_82636438, render state 82 setter (state tables, this game index 82)  // pgr4-nx: Katamari sub_824DD200 (D3DDevice_SetRenderState_PrimitiveResetEnable: render state table row 82 (Katamari 824DD200))
BANJO_RENUT_HOOK(sub_8205F9A8, SetRenderStateHook<82>);  // pgr4-nx gw: gw.xex's twin of sub_826C4CF8
BANJO_RENUT_HOOK(sub_826C4D28, SetRenderStateHook<83>);  // D3DDevice_SetRenderState_PrimitiveResetIndex  // katamari-nx: N&B sub_82636468, render state 83 setter (state tables, this game index 83)  // pgr4-nx: Katamari sub_824DD230 (D3DDevice_SetRenderState_PrimitiveResetIndex: render state table row 83 (Katamari 824DD230))
BANJO_RENUT_HOOK(sub_8205F9D8, SetRenderStateHook<83>);  // pgr4-nx gw: gw.xex's twin of sub_826C4D28
BANJO_RENUT_HOOK(sub_826C4D50, SetRenderStateHook<84>);  // D3DDevice_SetRenderState_AlphaToMaskEnable  // katamari-nx: N&B sub_82636490, render state 84 setter (state tables, this game index 84)  // pgr4-nx: Katamari sub_824DD258 (D3DDevice_SetRenderState_AlphaToMaskEnable: render state table row 84 (Katamari 824DD258))
BANJO_RENUT_HOOK(sub_8205FA00, SetRenderStateHook<84>);  // pgr4-nx gw: gw.xex's twin of sub_826C4D50
BANJO_RENUT_HOOK(sub_826C4D80, SetRenderStateHook<85>);  // D3DDevice_SetRenderState_AlphaToMaskOffsets  // katamari-nx: N&B sub_826364C0, render state 85 setter (state tables, this game index 85)  // pgr4-nx: Katamari sub_824DD288 (D3DDevice_SetRenderState_AlphaToMaskOffsets: render state table row 85 (Katamari 824DD288))
BANJO_RENUT_HOOK(sub_8205FA30, SetRenderStateHook<85>);  // pgr4-nx gw: gw.xex's twin of sub_826C4D80
BANJO_RENUT_HOOK(sub_826C4DB8, SetRenderStateHook<86>);  // D3DDevice_SetRenderState_GuardBand_X  // katamari-nx: N&B sub_826364E8, render state 86 setter (state tables, this game index 86)  // pgr4-nx: Katamari sub_824DD2C0 (D3DDevice_SetRenderState_GuardBand_X: render state table row 86 (Katamari 824DD2C0))
BANJO_RENUT_HOOK(sub_8205FA68, SetRenderStateHook<86>);  // pgr4-nx gw: gw.xex's twin of sub_826C4DB8
BANJO_RENUT_HOOK(sub_826C4DE8, SetRenderStateHook<87>);  // D3DDevice_SetRenderState_GuardBand_Y  // katamari-nx: N&B sub_82636518, render state 87 setter (state tables, this game index 87)  // pgr4-nx: Katamari sub_824DD2F0 (D3DDevice_SetRenderState_GuardBand_Y: render state table row 87 (Katamari 824DD2F0))
BANJO_RENUT_HOOK(sub_8205FA98, SetRenderStateHook<87>);  // pgr4-nx gw: gw.xex's twin of sub_826C4DE8
BANJO_RENUT_HOOK(sub_826C4E18, SetRenderStateHook<88>);  // D3DDevice_SetRenderState_DiscardBand_X  // katamari-nx: N&B sub_82636548, render state 88 setter (state tables, this game index 88)  // pgr4-nx: Katamari sub_824DD320 (D3DDevice_SetRenderState_DiscardBand_X: render state table row 88 (Katamari 824DD320))
BANJO_RENUT_HOOK(sub_8205FAC8, SetRenderStateHook<88>);  // pgr4-nx gw: gw.xex's twin of sub_826C4E18
BANJO_RENUT_HOOK(sub_826C4E40, SetRenderStateHook<89>);  // D3DDevice_SetRenderState_DiscardBand_Y  // katamari-nx: N&B sub_82636570, render state 89 setter (state tables, this game index 89)  // pgr4-nx: Katamari sub_824DD348 (D3DDevice_SetRenderState_DiscardBand_Y: render state table row 89 (Katamari 824DD348))
BANJO_RENUT_HOOK(sub_8205FAF0, SetRenderStateHook<89>);  // pgr4-nx gw: gw.xex's twin of sub_826C4E40
BANJO_RENUT_HOOK(sub_826C4F08, SetRenderStateHook<90>);  // D3DDevice_SetRenderState_HiStencilEnable  // katamari-nx: N&B sub_826365E0, render state 90 setter (state tables, this game index 90)  // pgr4-nx: Katamari sub_824DD410 (D3DDevice_SetRenderState_HiStencilEnable: render state table row 90 (Katamari 824DD410))
BANJO_RENUT_HOOK(sub_8205FBB8, SetRenderStateHook<90>);  // pgr4-nx gw: gw.xex's twin of sub_826C4F08
BANJO_RENUT_HOOK(sub_826C4F38, SetRenderStateHook<91>);  // D3DDevice_SetRenderState_HiStencilWriteEnable  // katamari-nx: N&B sub_82636610, render state 91 setter (state tables, this game index 91)  // pgr4-nx: Katamari sub_824DD440 (D3DDevice_SetRenderState_HiStencilWriteEnable: render state table row 91 (Katamari 824DD440))
BANJO_RENUT_HOOK(sub_8205FBE8, SetRenderStateHook<91>);  // pgr4-nx gw: gw.xex's twin of sub_826C4F38
BANJO_RENUT_HOOK(sub_826C4F68, SetRenderStateHook<92>);  // D3DDevice_SetRenderState_HiStencilFunc  // katamari-nx: N&B sub_82636640, render state 92 setter (state tables, this game index 92)  // pgr4-nx: Katamari sub_824DD470 (D3DDevice_SetRenderState_HiStencilFunc: render state table row 92 (Katamari 824DD470))
BANJO_RENUT_HOOK(sub_8205FC18, SetRenderStateHook<92>);  // pgr4-nx gw: gw.xex's twin of sub_826C4F68
BANJO_RENUT_HOOK(sub_826C4F98, SetRenderStateHook<93>);  // D3DDevice_SetRenderState_HiStencilRef  // katamari-nx: N&B sub_82636670, render state 93 setter (state tables, this game index 93)  // pgr4-nx: Katamari sub_824DD4A0 (D3DDevice_SetRenderState_HiStencilRef: render state table row 93 (Katamari 824DD4A0))
BANJO_RENUT_HOOK(sub_8205FC48, SetRenderStateHook<93>);  // pgr4-nx gw: gw.xex's twin of sub_826C4F98
BANJO_RENUT_HOOK(sub_826C4FB8, SetRenderStateHook<94>);  // D3DDevice_SetRenderState_PresentInterval  // katamari-nx: N&B sub_82636690, render state 94 setter (state tables, this game index 94)  // pgr4-nx: Katamari sub_824DD4C0 (D3DDevice_SetRenderState_PresentInterval: render state table row 94 (Katamari 824DD4C0))
BANJO_RENUT_HOOK(sub_8205FC68, SetRenderStateHook<94>);  // pgr4-nx gw: gw.xex's twin of sub_826C4FB8
BANJO_RENUT_HOOK(sub_826C4FC8, SetRenderStateHook<95>);  // D3DDevice_SetRenderState_PresentImmediateThreshold  // katamari-nx: N&B sub_826366A0, render state 95 setter (state tables, this game index 95)  // pgr4-nx: Katamari sub_824DD4D0 (D3DDevice_SetRenderState_PresentImmediateThreshold: render state table row 95 (Katamari 824DD4D0))
BANJO_RENUT_HOOK(sub_8205FC78, SetRenderStateHook<95>);  // pgr4-nx gw: gw.xex's twin of sub_826C4FC8
BANJO_RENUT_HOOK(sub_826C4E70, SetRenderStateHook<96>);  // D3DDevice_SetRenderState_HiZEnable  // katamari-nx: N&B sub_826365A0, render state 96 setter (state tables, this game index 96)  // pgr4-nx: Katamari sub_824DD378 (D3DDevice_SetRenderState_HiZEnable: render state table row 96 (Katamari 824DD378))
BANJO_RENUT_HOOK(sub_8205FB20, SetRenderStateHook<96>);  // pgr4-nx gw: gw.xex's twin of sub_826C4E70
BANJO_RENUT_HOOK(sub_826C4EA0, SetRenderStateHook<97>);  // D3DDevice_SetRenderState_HiZWriteEnable  // katamari-nx: N&B sub_82257938, render state 97 setter (state tables, this game index 97)  // pgr4-nx: Katamari sub_824DD3A8 (D3DDevice_SetRenderState_HiZWriteEnable: render state table row 97 (Katamari 824DD3A8))
BANJO_RENUT_HOOK(sub_8205FB50, SetRenderStateHook<97>);  // pgr4-nx gw: gw.xex's twin of sub_826C4EA0
BANJO_RENUT_HOOK(sub_826C3D18, SetRenderStateHook<98>);  // D3DDevice_SetRenderState_LastPixel  // katamari-nx: N&B sub_82635660, render state 98 setter (state tables, this game index 98)  // pgr4-nx: Katamari sub_824DC220 (D3DDevice_SetRenderState_LastPixel: render state table row 98 (Katamari 824DC220))
BANJO_RENUT_HOOK(sub_8205E9C8, SetRenderStateHook<98>);  // pgr4-nx gw: gw.xex's twin of sub_826C3D18
BANJO_RENUT_HOOK(sub_826C3D50, SetRenderStateHook<99>);  // D3DDevice_SetRenderState_LineWidth  // katamari-nx: N&B sub_82635698, render state 99 setter (state tables, this game index 99)  // pgr4-nx: Katamari sub_824DC258 (D3DDevice_SetRenderState_LineWidth: render state table row 99 (Katamari 824DC258))
BANJO_RENUT_HOOK(sub_8205EA00, SetRenderStateHook<99>);  // pgr4-nx gw: gw.xex's twin of sub_826C3D50
BANJO_RENUT_HOOK(sub_826C3DC0, SetRenderStateHook<100>);  // D3DDevice_SetRenderState_Buffer2Frames  // katamari-nx: N&B sub_82635710, render state 100 setter (state tables, this game index 100)  // pgr4-nx: Katamari sub_824DC2C8 (D3DDevice_SetRenderState_Buffer2Frames: render state table row 100 (Katamari 824DC2C8))
BANJO_RENUT_HOOK(sub_8205EA70, SetRenderStateHook<100>);  // pgr4-nx gw: gw.xex's twin of sub_826C3DC0

// Sampler states, by their index in N&B's table (off_82E50BD0).
BANJO_RENUT_HOOK(sub_826C5728, SetSamplerStateHook<0>);  // D3DDevice_SetSamplerState_AddressU  // katamari-nx: N&B sub_8224B2C0, sampler state 0 setter (state tables, this game index 0)  // pgr4-nx: Katamari sub_824DDC30 (D3DDevice_SetSamplerState_AddressU: sampler state table row 0 (Katamari 824DDC30))
BANJO_RENUT_HOOK(sub_820603D8, SetSamplerStateHook<0>);  // pgr4-nx gw: gw.xex's twin of sub_826C5728
BANJO_RENUT_HOOK(sub_826C5778, SetSamplerStateHook<1>);  // D3DDevice_SetSamplerState_AddressV  // katamari-nx: N&B sub_821DB8C8, sampler state 1 setter (state tables, this game index 1)  // pgr4-nx: Katamari sub_824DDC80 (D3DDevice_SetSamplerState_AddressV: sampler state table row 1 (Katamari 824DDC80))
BANJO_RENUT_HOOK(sub_82060428, SetSamplerStateHook<1>);  // pgr4-nx gw: gw.xex's twin of sub_826C5778
BANJO_RENUT_HOOK(sub_826C57C8, SetSamplerStateHook<2>);  // D3DDevice_SetSamplerState_AddressW  // katamari-nx: N&B sub_82636C30, sampler state 2 setter (state tables, this game index 2)  // pgr4-nx: Katamari sub_824DDCD0 (D3DDevice_SetSamplerState_AddressW: sampler state table row 2 (Katamari 824DDCD0))
BANJO_RENUT_HOOK(sub_82060478, SetSamplerStateHook<2>);  // pgr4-nx gw: gw.xex's twin of sub_826C57C8
BANJO_RENUT_HOOK(sub_826C56B8, SetSamplerStateHook<3>);  // D3DDevice_SetSamplerState_BorderColor  // katamari-nx: N&B sub_82636B90, sampler state 3 setter (state tables, this game index 3)  // pgr4-nx: Katamari sub_824DDBC0 (D3DDevice_SetSamplerState_BorderColor: sampler state table row 3 (Katamari 824DDBC0))
BANJO_RENUT_HOOK(sub_82060368, SetSamplerStateHook<3>);  // pgr4-nx gw: gw.xex's twin of sub_826C56B8
BANJO_RENUT_HOOK(sub_826C5178, SetSamplerStateHook<4>);  // D3DDevice_SetSamplerState_MagFilter  // katamari-nx: N&B sub_821FE308, sampler state 4 setter (state tables, this game index 4)  // pgr4-nx: Katamari sub_824DD680 (D3DDevice_SetSamplerState_MagFilter: sampler state table row 4 (Katamari 824DD680))
BANJO_RENUT_HOOK(sub_8205FE28, SetSamplerStateHook<4>);  // pgr4-nx gw: gw.xex's twin of sub_826C5178
BANJO_RENUT_HOOK(sub_826C4FE8, SetSamplerStateHook<5>);  // D3DDevice_SetSamplerState_MinFilter  // katamari-nx: N&B sub_821FE3D0, sampler state 5 setter (state tables, this game index 5)  // pgr4-nx: Katamari sub_824DD4F0 (D3DDevice_SetSamplerState_MinFilter: sampler state table row 5 (Katamari 824DD4F0))
BANJO_RENUT_HOOK(sub_8205FC98, SetSamplerStateHook<5>);  // pgr4-nx gw: gw.xex's twin of sub_826C4FE8
BANJO_RENUT_HOOK(sub_826C5308, SetSamplerStateHook<6>);  // D3DDevice_SetSamplerState_MipFilter  // katamari-nx: N&B sub_8225D108, sampler state 6 setter (state tables, this game index 6)  // pgr4-nx: Katamari sub_824DD810 (D3DDevice_SetSamplerState_MipFilter: sampler state table row 6 (Katamari 824DD810))
BANJO_RENUT_HOOK(sub_8205FFB8, SetSamplerStateHook<6>);  // pgr4-nx gw: gw.xex's twin of sub_826C5308
BANJO_RENUT_HOOK(sub_826C5518, SetSamplerStateHook<7>);  // D3DDevice_SetSamplerState_MipMapLodBias  // katamari-nx: N&B sub_82636A58, sampler state 7 setter (state tables, this game index 7)  // pgr4-nx: Katamari sub_824DDA20 (D3DDevice_SetSamplerState_MipMapLodBias: sampler state table row 7 (Katamari 824DDA20))
BANJO_RENUT_HOOK(sub_820601C8, SetSamplerStateHook<7>);  // pgr4-nx gw: gw.xex's twin of sub_826C5518
BANJO_RENUT_HOOK(sub_826C55B8, SetSamplerStateHook<8>);  // D3DDevice_SetSamplerState_MaxMipLevel  // katamari-nx: N&B sub_821FE6D8, sampler state 8 setter (state tables, this game index 8)  // pgr4-nx: Katamari sub_824DDAC0 (D3DDevice_SetSamplerState_MaxMipLevel: sampler state table row 8 (Katamari 824DDAC0))
BANJO_RENUT_HOOK(sub_82060268, SetSamplerStateHook<8>);  // pgr4-nx gw: gw.xex's twin of sub_826C55B8
BANJO_RENUT_HOOK(sub_826C53F8, SetSamplerStateHook<9>);  // D3DDevice_SetSamplerState_MaxAnisotropy  // katamari-nx: N&B sub_82636938, sampler state 9 setter (state tables, this game index 9)  // pgr4-nx: Katamari sub_824DD900 (D3DDevice_SetSamplerState_MaxAnisotropy: sampler state table row 9 (Katamari 824DD900))
BANJO_RENUT_HOOK(sub_820600A8, SetSamplerStateHook<9>);  // pgr4-nx gw: gw.xex's twin of sub_826C53F8
BANJO_RENUT_HOOK(sub_826C5270, SetSamplerStateHook<10>);  // D3DDevice_SetSamplerState_MagFilterZ  // katamari-nx: N&B sub_826367D8, sampler state 10 setter (state tables, this game index 10)  // pgr4-nx: Katamari sub_824DD778 (D3DDevice_SetSamplerState_MagFilterZ: sampler state table row 10 (Katamari 824DD778))
BANJO_RENUT_HOOK(sub_8205FF20, SetSamplerStateHook<10>);  // pgr4-nx gw: gw.xex's twin of sub_826C5270
BANJO_RENUT_HOOK(sub_826C50E0, SetSamplerStateHook<11>);  // D3DDevice_SetSamplerState_MinFilterZ  // katamari-nx: N&B sub_826366F8, sampler state 11 setter (state tables, this game index 11)  // pgr4-nx: Katamari sub_824DD5E8 (D3DDevice_SetSamplerState_MinFilterZ: sampler state table row 11 (Katamari 824DD5E8))
BANJO_RENUT_HOOK(sub_8205FD90, SetSamplerStateHook<11>);  // pgr4-nx gw: gw.xex's twin of sub_826C50E0
BANJO_RENUT_HOOK(sub_826C5360, SetSamplerStateHook<12>);  // D3DDevice_SetSamplerState_SeparateZFilterEnable  // katamari-nx: N&B sub_82636890, sampler state 12 setter (state tables, this game index 12)  // pgr4-nx: Katamari sub_824DD868 (D3DDevice_SetSamplerState_SeparateZFilterEnable: sampler state table row 12 (Katamari 824DD868))
BANJO_RENUT_HOOK(sub_82060010, SetSamplerStateHook<12>);  // pgr4-nx gw: gw.xex's twin of sub_826C5360
BANJO_RENUT_HOOK(sub_826C5638, SetSamplerStateHook<13>);  // D3DDevice_SetSamplerState_MinMipLevel  // katamari-nx: N&B sub_82636B10, sampler state 13 setter (state tables, this game index 13)  // pgr4-nx: Katamari sub_824DDB40 (D3DDevice_SetSamplerState_MinMipLevel: sampler state table row 13 (Katamari 824DDB40))
BANJO_RENUT_HOOK(sub_820602E8, SetSamplerStateHook<13>);  // pgr4-nx gw: gw.xex's twin of sub_826C5638
BANJO_RENUT_HOOK(sub_826C5818, SetSamplerStateHook<14>);  // D3DDevice_SetSamplerState_TrilinearThreshold  // katamari-nx: N&B sub_82636C80, sampler state 14 setter (state tables, this game index 14)  // pgr4-nx: Katamari sub_824DDD20 (D3DDevice_SetSamplerState_TrilinearThreshold: sampler state table row 14 (Katamari 824DDD20))
BANJO_RENUT_HOOK(sub_820604C8, SetSamplerStateHook<14>);  // pgr4-nx gw: gw.xex's twin of sub_826C5818
BANJO_RENUT_HOOK(sub_826C5470, SetSamplerStateHook<15>);  // D3DDevice_SetSamplerState_AnisotropyBias  // katamari-nx: N&B sub_826369B0, sampler state 15 setter (state tables, this game index 15)  // pgr4-nx: Katamari sub_824DD978 (D3DDevice_SetSamplerState_AnisotropyBias: sampler state table row 15 (Katamari 824DD978))
BANJO_RENUT_HOOK(sub_82060120, SetSamplerStateHook<15>);  // pgr4-nx gw: gw.xex's twin of sub_826C5470
BANJO_RENUT_HOOK(sub_826C5870, SetSamplerStateHook<16>);  // D3DDevice_SetSamplerState_HGradientExpBias  // katamari-nx: N&B sub_82636CD8, sampler state 16 setter (state tables, this game index 16)  // pgr4-nx: Katamari sub_824DDD78 (D3DDevice_SetSamplerState_HGradientExpBias: sampler state table row 16 (Katamari 824DDD78))
BANJO_RENUT_HOOK(sub_82060520, SetSamplerStateHook<16>);  // pgr4-nx gw: gw.xex's twin of sub_826C5870
BANJO_RENUT_HOOK(sub_826C58C8, SetSamplerStateHook<17>);  // D3DDevice_SetSamplerState_VGradientExpBias  // katamari-nx: N&B sub_82636D30, sampler state 17 setter (state tables, this game index 17)  // pgr4-nx: Katamari sub_824DDDD0 (D3DDevice_SetSamplerState_VGradientExpBias: sampler state table row 17 (Katamari 824DDDD0))
BANJO_RENUT_HOOK(sub_82060578, SetSamplerStateHook<17>);  // pgr4-nx gw: gw.xex's twin of sub_826C58C8
BANJO_RENUT_HOOK(sub_826C5920, SetSamplerStateHook<18>);  // D3DDevice_SetSamplerState_WhiteBorderColorW  // katamari-nx: N&B sub_82636D88, sampler state 18 setter (state tables, this game index 18)  // pgr4-nx: Katamari sub_824DDE28 (D3DDevice_SetSamplerState_WhiteBorderColorW: sampler state table row 18 (Katamari 824DDE28))
BANJO_RENUT_HOOK(sub_820605D0, SetSamplerStateHook<18>);  // pgr4-nx gw: gw.xex's twin of sub_826C5920
BANJO_RENUT_HOOK(sub_826C5978, SetSamplerStateHook<19>);  // D3DDevice_SetSamplerState_PointBorderEnable  // katamari-nx: N&B sub_82636DE0, sampler state 19 setter (state tables, this game index 19)  // pgr4-nx: Katamari sub_824DDE80 (D3DDevice_SetSamplerState_PointBorderEnable: sampler state table row 19 (Katamari 824DDE80))
BANJO_RENUT_HOOK(sub_82060628, SetSamplerStateHook<19>);  // pgr4-nx gw: gw.xex's twin of sub_826C5978

BANJO_RENUT_HOOK(sub_826C8D60, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture  // katamari-nx: N&B sub_821FE558, signature 0.82 (next 0.39)  // pgr4-nx: Katamari sub_824D2640 (D3DDevice_SetTexture: in order, signature 0.86 (next 0.16))
BANJO_RENUT_HOOK(sub_820646F8, D3DDevice_SetTexture_hook);  // pgr4-nx gw: gw.xex's twin of sub_826C8D60
BANJO_RENUT_HOOK(sub_828417E0, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_82860B20, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_8284D658, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_8246E290, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_8284F428, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_82461D60, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_8283D930, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_82859E30, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_824881C8, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_8283D120, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_8233E9D0, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_8204CB10, D3DDevice_SetTexture_hook);  // pgr4-nx gw: gw.xex's twin of sub_8233E9D0
BANJO_RENUT_HOOK(sub_8283B580, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_82419100, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_82376EF8, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_82054048, D3DDevice_SetTexture_hook);  // pgr4-nx gw: gw.xex's twin of sub_82376EF8
BANJO_RENUT_HOOK(sub_824C0558, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_82469038, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_8285AEB8, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_8248A420, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_82858948, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_822B3110, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_820477B0, D3DDevice_SetTexture_hook);  // pgr4-nx gw: gw.xex's twin of sub_822B3110
BANJO_RENUT_HOOK(sub_8237C1C0, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_82422CB8, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_82326CE0, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_82049F20, D3DDevice_SetTexture_hook);  // pgr4-nx gw: gw.xex's twin of sub_82326CE0
BANJO_RENUT_HOOK(sub_8285C940, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_82872270, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_8285D8F0, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_82845550, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_82869188, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_82878318, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_8285DE10, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_82871570, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // katamari-nx: N&B sub_82BF2578, signature 1.00 (next 0.71)  // pgr4-nx: Katamari sub_824A3D40's out-of-line SetTexture, one of PGR4's 31 identical copies (struct signature)
BANJO_RENUT_HOOK(sub_826C5B28, D3DDevice_SetStreamSource_hook);  // D3DDevice_SetStreamSource  // katamari-nx: N&B sub_821F9438, signature 0.83 (next 0.38)  // pgr4-nx: Katamari sub_824DDFE0 (D3DDevice_SetStreamSource: the alignment (0.99))
BANJO_RENUT_HOOK(sub_82060788, D3DDevice_SetStreamSource_hook);  // pgr4-nx gw: gw.xex's twin of sub_826C5B28
BANJO_RENUT_HOOK(sub_826C5CD0, D3DDevice_SetIndices_hook);  // D3DDevice_SetIndices  // katamari-nx: N&B sub_821DE438, signature 0.76 (next 0.34)  // pgr4-nx: Katamari sub_824DE188 (D3DDevice_SetIndices: the alignment (0.97))
BANJO_RENUT_HOOK(sub_820608A8, D3DDevice_SetIndices_hook);  // pgr4-nx gw: gw.xex's twin of sub_826C5CD0
BANJO_RENUT_HOOK(sub_826CA348, D3DDevice_SetVertexDeclaration_hook);  // D3DDevice_SetVertexDeclaration  // katamari-nx: N&B sub_821D5060, D3DDevice_SetVertexDeclaration: 5 instructions, VertexDeclaration +11812 (N&B +11824); sig 0.67/0.43  // pgr4-nx: Katamari sub_824D4B48 (D3DDevice_SetVertexDeclaration: Katamari table, in order, signature 1.00 (next 0.05))
BANJO_RENUT_HOOK(sub_82069948, D3DDevice_SetVertexDeclaration_hook);  // pgr4-nx gw: gw.xex's twin of sub_826CA348
BANJO_RENUT_HOOK(sub_826C6378, D3DDevice_SetViewport_hook);  // D3DDevice_SetViewport  // katamari-nx: N&B sub_821F2090, D3DDevice_SetViewport: sig 0.63/0.30  // pgr4-nx: Katamari sub_824DE730 (D3DDevice_SetViewport: both signature tables (5632, 6534), aligned 1.00)
BANJO_RENUT_HOOK(sub_82060ED8, D3DDevice_SetViewport_hook);  // pgr4-nx gw: gw.xex's twin of sub_826C6378
BANJO_RENUT_HOOK(sub_826C6100, D3D_SetViewport_hook);  // D3D_SetViewport  // katamari-nx: N&B sub_821F2110, D3D_SetViewport: sig 0.64/0.27  // pgr4-nx: Katamari sub_824DE4B8 (D3D_SetViewport: one signature table and the alignment (1.00))
BANJO_RENUT_HOOK(sub_82060C60, D3D_SetViewport_hook);  // pgr4-nx gw: gw.xex's twin of sub_826C6100
BANJO_RENUT_HOOK(sub_826C59D8, D3DDevice_SetScissorRect_hook);  // D3DDevice_SetScissorRect  // katamari-nx: N&B sub_821F2368, D3DDevice_SetScissorRect: Present's tail calls it; sig 0.49/0.24  // pgr4-nx: Katamari sub_824DDEE0 (D3DDevice_SetScissorRect: one signature table and the alignment (1.00))
BANJO_RENUT_HOOK(sub_82060688, D3DDevice_SetScissorRect_hook);  // pgr4-nx gw: gw.xex's twin of sub_826C59D8
BANJO_RENUT_HOOK(sub_826C33C0, D3D_SetSurfaceClip_hook);  // D3D_SetSurfaceClip  // katamari-nx: N&B sub_821F2460, signature 0.83 (next 0.37)  // pgr4-nx: Katamari sub_824DB8C8 (D3D_SetSurfaceClip: Katamari table, signature 1.00 (next 0.42))
BANJO_RENUT_HOOK(sub_8205E070, D3D_SetSurfaceClip_hook);  // pgr4-nx gw: gw.xex's twin of sub_826C33C0
BANJO_RENUT_HOOK(sub_826C64B0, D3DDevice_SetRenderTarget_hook);  // D3DDevice_SetRenderTarget  // katamari-nx: N&B sub_82248BD0, D3DDevice_SetRenderTarget: InitializePresentationParameters calls it after CreateSurface, as N&B's; sig 0.62/0.31  // pgr4-nx: Katamari sub_824DE868 (D3DDevice_SetRenderTarget: the alignment (0.97))
BANJO_RENUT_HOOK(sub_82061010, D3DDevice_SetRenderTarget_hook);  // pgr4-nx gw: gw.xex's twin of sub_826C64B0
BANJO_RENUT_HOOK(sub_826C6818, D3DDevice_SetDepthStencilSurface_hook);  // D3DDevice_SetDepthStencilSurface  // katamari-nx: N&B sub_82248FB0, D3DDevice_SetDepthStencilSurface: likewise after the depth surface; sig 0.71/0.30  // pgr4-nx: Katamari sub_824DEBD0 (D3DDevice_SetDepthStencilSurface: the alignment (0.97))
BANJO_RENUT_HOOK(sub_82061378, D3DDevice_SetDepthStencilSurface_hook);  // pgr4-nx gw: gw.xex's twin of sub_826C6818
BANJO_RENUT_HOOK(sub_826C6418, D3D_SetSurfaceInfo_hook);  // D3D_SetSurfaceInfo  // katamari-nx: N&B sub_82248F20, D3D_SetSurfaceInfo: sig 0.57/0.19; full viewport 0x820FAEB4  // pgr4-nx: Katamari sub_824DE7D0 (D3D_SetSurfaceInfo: one signature table and the alignment (1.00))
BANJO_RENUT_HOOK(sub_82060F78, D3D_SetSurfaceInfo_hook);  // pgr4-nx gw: gw.xex's twin of sub_826C6418
BANJO_RENUT_HOOK(sub_826D1AC8, D3DDevice_SetPredication_hook);  // D3DDevice_SetPredication  // katamari-nx: N&B sub_821F9A48, D3DDevice_SetPredication: sig 0.69 (SetCommandBufferPredication's best is the same function at 0.63: XDK 2.0.5632 has one)  // pgr4-nx: Katamari sub_824EFA58 (D3DDevice_SetPredication: signature 1.00 (next 0.87))
BANJO_RENUT_HOOK(sub_820717D0, D3DDevice_SetPredication_hook);  // pgr4-nx gw: gw.xex's twin of sub_826D1AC8
BANJO_RENUT_UNHOOKED_HOOK_SHARED(sub_826411C0, D3DDevice_SetCommandBufferPredication_hook);  // D3DDevice_SetCommandBufferPredication  // katamari-nx: not hooked (D3DDevice_SetCommandBufferPredication: see SetPredication)
BANJO_RENUT_HOOK(sub_826CA598, D3DDevice_SetShaderGPRAllocation_hook);  // D3DDevice_SetShaderGPRAllocation  // katamari-nx: N&B sub_821EFD38, signature 0.78 (next 0.30)  // pgr4-nx: Katamari sub_824D4CD8 (D3DDevice_SetShaderGPRAllocation: in order, signature 0.84 (next 0.30))
BANJO_RENUT_HOOK(sub_82069AD8, D3DDevice_SetShaderGPRAllocation_hook);  // pgr4-nx gw: gw.xex's twin of sub_826CA598
BANJO_RENUT_HOOK(sub_826C9648, D3D_CleanupGprAllocationSetup_hook);  // D3D_CleanupGprAllocationSetup  // katamari-nx: N&B sub_82637208, signature 0.98 (next 0.13)  // pgr4-nx: Katamari sub_824D3FE0 (D3D_CleanupGprAllocationSetup: Poker Smash table, in order, signature 1.00 (next 0.06))
BANJO_RENUT_HOOK(sub_82069030, D3D_CleanupGprAllocationSetup_hook);  // pgr4-nx gw: gw.xex's twin of sub_826C9648
BANJO_RENUT_HOOK(sub_826D3538, D3DDevice_SetScreenExtentQueryMode_hook);  // D3DDevice_SetScreenExtentQueryMode  // katamari-nx: N&B sub_826414C0, signature 1.00 (next 0.75)  // pgr4-nx: Katamari sub_824E67C8 (D3DDevice_SetScreenExtentQueryMode: Poker Smash table, signature 1.00 (next 0.75))
BANJO_RENUT_HOOK(sub_8206E118, D3DDevice_SetScreenExtentQueryMode_hook);  // pgr4-nx gw: gw.xex's twin of sub_826D3538
BANJO_RENUT_HOOK(sub_826CD160, D3DDevice_UnsetAll_hook);  // D3DDevice_UnsetAll  // katamari-nx: N&B sub_82634C10, signature 0.81 (next 0.34)  // pgr4-nx: Katamari sub_824D0488 (D3DDevice_UnsetAll: signature 0.97 (next 0.32))
BANJO_RENUT_HOOK(sub_82064B58, D3DDevice_UnsetAll_hook);  // pgr4-nx gw: gw.xex's twin of sub_826CD160
BANJO_RENUT_HOOK(sub_826C6008, D3D_ResetAllState_hook);  // D3D_ResetAllState  // katamari-nx: N&B sub_82255C98, D3D_ResetAllState: sig 0.73/0.33; the device init sub_824E18D0 calls it last  // pgr4-nx: Katamari sub_824DE3C0 (D3D_ResetAllState: the alignment (0.98))
BANJO_RENUT_HOOK(sub_82060B68, D3D_ResetAllState_hook);  // pgr4-nx gw: gw.xex's twin of sub_826C6008
BANJO_RENUT_UNHOOKED_HOOK_SHARED(sub_82634B90, D3D_InvalidateConstants_hook);  // D3D_InvalidateConstants  // katamari-nx: not hooked (D3D_InvalidateConstants: ambiguous (0.65 / 0.61))
BANJO_RENUT_HOOK(sub_826CEB48, D3DDevice_BlockUntilIdle_hook);  // D3DDevice_BlockUntilIdle  // katamari-nx: N&B sub_82640010, signature 0.87 (next 0.63)  // pgr4-nx: Katamari sub_824E0518 (D3DDevice_BlockUntilIdle: in order, signature 1.00 (next 0.35))
BANJO_RENUT_HOOK(sub_82068480, D3DDevice_BlockUntilIdle_hook);  // pgr4-nx gw: gw.xex's twin of sub_826CEB48
// Through a thunk (j_D3DDevice_SetRenderTarget 0x82636EC8).
BANJO_RENUT_UNHOOKED_HOOK(sub_82636EC8, D3DDevice_SetRenderTarget_hook);  // D3DDevice_SetRenderTarget_Thunk  // katamari-nx: not hooked (signature too weak or ambiguous (sub_8257F318 1.00, next 1.00))
BANJO_RENUT_UNHOOKED_HOOK(sub_82636ED0, D3DDevice_GetRenderTarget_hook);  // D3DDevice_GetRenderTarget  // katamari-nx: not hooked (signature too weak or ambiguous (sub_824B12B8 0.63, next 0.63))
BANJO_RENUT_UNHOOKED_HOOK(sub_82636F10, D3DDevice_GetDepthStencilSurface_hook);  // D3DDevice_GetDepthStencilSurface  // katamari-nx: not hooked (signature too weak or ambiguous (sub_824B12B8 0.69, next 0.69))
BANJO_RENUT_UNHOOKED_HOOK(sub_82636E40, D3DDevice_GetStreamSource_hook);  // D3DDevice_GetStreamSource  // katamari-nx: not hooked (signature too weak or ambiguous (sub_824DE100 0.56, next 0.42))
BANJO_RENUT_UNHOOKED_HOOK(sub_82244B18, D3DDevice_GetViewport_hook);  // D3DDevice_GetViewport  // katamari-nx: not hooked (signature too weak or ambiguous (sub_824DC1A0 0.20, next 0.11))
BANJO_RENUT_UNHOOKED_HOOK(sub_826370E8, D3DDevice_SetClipPlane_hook);  // D3DDevice_SetClipPlane  // katamari-nx: not hooked (signature too weak or ambiguous (sub_824D5048 0.34, next 0.33))
BANJO_RENUT_UNHOOKED_HOOK(sub_82637138, D3DDevice_SetVertexFetchConstant_hook);  // D3DDevice_SetVertexFetchConstant  // katamari-nx: not hooked (signature too weak or ambiguous (sub_824DE100 0.38, next 0.29))
BANJO_RENUT_HOOK(sub_826C9B18, D3DDevice_SetVertexShaderConstantB_hook);  // D3DDevice_SetVertexShaderConstantB  // katamari-nx: N&B sub_821F0B40, signature 0.84 (next 0.77)  // pgr4-nx: Katamari sub_824D4470 (D3DDevice_SetVertexShaderConstantB: both signature tables (5632, 6534))
BANJO_RENUT_HOOK(sub_826C9B78, D3DDevice_SetPixelShaderConstantB_hook);  // D3DDevice_SetPixelShaderConstantB  // katamari-nx: N&B sub_82237208, signature 0.84 (next 0.77)  // pgr4-nx: Katamari sub_824D44D0 (D3DDevice_SetPixelShaderConstantB: both signature tables (5632, 6534))
BANJO_RENUT_UNHOOKED_HOOK(sub_826374B0, D3DDevice_SetVertexShaderConstantI_hook);  // D3DDevice_SetVertexShaderConstantI  // katamari-nx: not hooked (signature too weak or ambiguous (sub_824D4588 0.33, next 0.33))
BANJO_RENUT_UNHOOKED_HOOK(sub_82637500, D3DDevice_SetPixelShaderConstantI_hook);  // D3DDevice_SetPixelShaderConstantI  // katamari-nx: not hooked (signature too weak or ambiguous (sub_824D4588 0.33, next 0.33))
BANJO_RENUT_UNHOOKED_HOOK(sub_8263ED90, D3DDevice_EndIndexedVertices_hook);  // D3DDevice_EndIndexedVertices  // katamari-nx: not hooked (signature too weak or ambiguous (sub_8255A1E8 0.63, next 0.31))

// Render state getters, by their index in N&B's table (off_82E506F0, field 0).
BANJO_RENUT_HOOK(sub_826C3E28, GetRenderStateHook<10>);  // D3DDevice_GetRenderState_ZEnable  // katamari-nx: N&B sub_82635778, render state 10 getter (state tables, this game index 10)  // pgr4-nx: Katamari sub_824DC330 (D3DDevice_GetRenderState_ZEnable: render state table row 10 (Katamari 824DC330))
BANJO_RENUT_HOOK(sub_8205EAD8, GetRenderStateHook<10>);  // pgr4-nx gw: gw.xex's twin of sub_826C3E28
BANJO_RENUT_HOOK(sub_826C3E88, GetRenderStateHook<11>);  // D3DDevice_GetRenderState_ZFunc  // katamari-nx: N&B sub_826357B0, render state 11 getter (state tables, this game index 11)  // pgr4-nx: Katamari sub_824DC390 (D3DDevice_GetRenderState_ZFunc: render state table row 11 (Katamari 824DC390))
BANJO_RENUT_HOOK(sub_8205EB38, GetRenderStateHook<11>);  // pgr4-nx gw: gw.xex's twin of sub_826C3E88
BANJO_RENUT_HOOK(sub_826C3E50, GetRenderStateHook<12>);  // D3DDevice_GetRenderState_ZWriteEnable  // katamari-nx: N&B sub_826357A0, render state 12 getter (state tables, this game index 12)  // pgr4-nx: Katamari sub_824DC358 (D3DDevice_GetRenderState_ZWriteEnable: render state table row 12 (Katamari 824DC358))
BANJO_RENUT_HOOK(sub_8205EB00, GetRenderStateHook<12>);  // pgr4-nx gw: gw.xex's twin of sub_826C3E50
BANJO_RENUT_HOOK(sub_826C36F0, GetRenderStateHook<13>);  // D3DDevice_GetRenderState_FillMode  // katamari-nx: N&B sub_82635488, render state 13 getter (state tables, this game index 13)  // pgr4-nx: Katamari sub_824DBBF8 (D3DDevice_GetRenderState_FillMode: render state table row 13 (Katamari 824DBBF8))
BANJO_RENUT_HOOK(sub_8205E3A0, GetRenderStateHook<13>);  // pgr4-nx gw: gw.xex's twin of sub_826C36F0
BANJO_RENUT_HOOK(sub_826C36C0, GetRenderStateHook<14>);  // D3DDevice_GetRenderState_CullMode  // katamari-nx: N&B sub_82635478, render state 14 getter (state tables, this game index 14)  // pgr4-nx: Katamari sub_824DBBC8 (D3DDevice_GetRenderState_CullMode: render state table row 14 (Katamari 824DBBC8))
BANJO_RENUT_HOOK(sub_8205E370, GetRenderStateHook<14>);  // pgr4-nx gw: gw.xex's twin of sub_826C36C0
BANJO_RENUT_HOOK(sub_826C37B8, GetRenderStateHook<15>);  // D3DDevice_GetRenderState_AlphaBlendEnable  // katamari-nx: N&B sub_826354D0, render state 15 getter (state tables, this game index 15)  // pgr4-nx: Katamari sub_824DBCC0 (D3DDevice_GetRenderState_AlphaBlendEnable: render state table row 15 (Katamari 824DBCC0))
BANJO_RENUT_HOOK(sub_8205E468, GetRenderStateHook<15>);  // pgr4-nx gw: gw.xex's twin of sub_826C37B8
BANJO_RENUT_HOOK(sub_826C3B50, GetRenderStateHook<16>);  // D3DDevice_GetRenderState_SeparateAlphaBlendEnable  // katamari-nx: N&B sub_82635540, render state 16 getter (state tables, this game index 16)  // pgr4-nx: Katamari sub_824DC058 (D3DDevice_GetRenderState_SeparateAlphaBlendEnable: render state table row 16 (Katamari 824DC058))
BANJO_RENUT_HOOK(sub_8205E800, GetRenderStateHook<16>);  // pgr4-nx gw: gw.xex's twin of sub_826C3B50
BANJO_RENUT_HOOK(sub_826C3C98, GetRenderStateHook<17>);  // D3DDevice_GetRenderState_BlendFactor  // katamari-nx: N&B sub_826355E8, render state 17 getter (state tables, this game index 17)  // pgr4-nx: Katamari sub_824DC1A0 (D3DDevice_GetRenderState_BlendFactor: render state table row 17 (Katamari 824DC1A0))
BANJO_RENUT_HOOK(sub_8205E948, GetRenderStateHook<17>);  // pgr4-nx gw: gw.xex's twin of sub_826C3C98
BANJO_RENUT_HOOK(sub_826C38D8, GetRenderStateHook<18>);  // D3DDevice_GetRenderState_SrcBlend  // katamari-nx: N&B sub_826354F0, render state 18 getter (state tables, this game index 18)  // pgr4-nx: Katamari sub_824DBDE0 (D3DDevice_GetRenderState_SrcBlend: render state table row 18 (Katamari 824DBDE0))
BANJO_RENUT_HOOK(sub_8205E588, GetRenderStateHook<18>);  // pgr4-nx gw: gw.xex's twin of sub_826C38D8
BANJO_RENUT_HOOK(sub_826C3968, GetRenderStateHook<19>);  // D3DDevice_GetRenderState_DestBlend  // katamari-nx: N&B sub_82635500, render state 19 getter (state tables, this game index 19)  // pgr4-nx: Katamari sub_824DBE70 (D3DDevice_GetRenderState_DestBlend: render state table row 19 (Katamari 824DBE70))
BANJO_RENUT_HOOK(sub_8205E618, GetRenderStateHook<19>);  // pgr4-nx gw: gw.xex's twin of sub_826C3968
BANJO_RENUT_HOOK(sub_826C3848, GetRenderStateHook<20>);  // D3DDevice_GetRenderState_BlendOp  // katamari-nx: N&B sub_826354E0, render state 20 getter (state tables, this game index 20)  // pgr4-nx: Katamari sub_824DBD50 (D3DDevice_GetRenderState_BlendOp: render state table row 20 (Katamari 824DBD50))
BANJO_RENUT_HOOK(sub_8205E4F8, GetRenderStateHook<20>);  // pgr4-nx gw: gw.xex's twin of sub_826C3848
BANJO_RENUT_HOOK(sub_826C3A48, GetRenderStateHook<21>);  // D3DDevice_GetRenderState_SrcBlendAlpha  // katamari-nx: N&B sub_82635520, render state 21 getter (state tables, this game index 21)  // pgr4-nx: Katamari sub_824DBF50 (D3DDevice_GetRenderState_SrcBlendAlpha: render state table row 21 (Katamari 824DBF50))
BANJO_RENUT_HOOK(sub_8205E6F8, GetRenderStateHook<21>);  // pgr4-nx gw: gw.xex's twin of sub_826C3A48
BANJO_RENUT_HOOK(sub_826C3AB8, GetRenderStateHook<22>);  // D3DDevice_GetRenderState_DestBlendAlpha  // katamari-nx: N&B sub_82635530, render state 22 getter (state tables, this game index 22)  // pgr4-nx: Katamari sub_824DBFC0 (D3DDevice_GetRenderState_DestBlendAlpha: render state table row 22 (Katamari 824DBFC0))
BANJO_RENUT_HOOK(sub_8205E768, GetRenderStateHook<22>);  // pgr4-nx gw: gw.xex's twin of sub_826C3AB8
BANJO_RENUT_HOOK(sub_826C39D8, GetRenderStateHook<23>);  // D3DDevice_GetRenderState_BlendOpAlpha  // katamari-nx: N&B sub_82635510, render state 23 getter (state tables, this game index 23)  // pgr4-nx: Katamari sub_824DBEE0 (D3DDevice_GetRenderState_BlendOpAlpha: render state table row 23 (Katamari 824DBEE0))
BANJO_RENUT_HOOK(sub_8205E688, GetRenderStateHook<23>);  // pgr4-nx gw: gw.xex's twin of sub_826C39D8
BANJO_RENUT_HOOK(sub_826C3728, GetRenderStateHook<24>);  // D3DDevice_GetRenderState_AlphaTestEnable  // katamari-nx: N&B sub_826354C0, render state 24 getter (state tables, this game index 24)  // pgr4-nx: Katamari sub_824DBC30 (D3DDevice_GetRenderState_AlphaTestEnable: render state table row 24 (Katamari 824DBC30))
BANJO_RENUT_HOOK(sub_8205E3D8, GetRenderStateHook<24>);  // pgr4-nx gw: gw.xex's twin of sub_826C3728
BANJO_RENUT_HOOK(sub_826C3B98, GetRenderStateHook<25>);  // D3DDevice_GetRenderState_AlphaRef  // katamari-nx: N&B sub_82635588, render state 25 getter (state tables, this game index 25)  // pgr4-nx: Katamari sub_824DC0A0 (D3DDevice_GetRenderState_AlphaRef: render state table row 25 (Katamari 824DC0A0))
BANJO_RENUT_HOOK(sub_8205E848, GetRenderStateHook<25>);  // pgr4-nx gw: gw.xex's twin of sub_826C3B98
BANJO_RENUT_HOOK(sub_826C3BE8, GetRenderStateHook<26>);  // D3DDevice_GetRenderState_AlphaFunc  // katamari-nx: N&B sub_826355D8, render state 26 getter (state tables, this game index 26)  // pgr4-nx: Katamari sub_824DC0F0 (D3DDevice_GetRenderState_AlphaFunc: render state table row 26 (Katamari 824DC0F0))
BANJO_RENUT_HOOK(sub_8205E898, GetRenderStateHook<26>);  // pgr4-nx gw: gw.xex's twin of sub_826C3BE8
BANJO_RENUT_HOOK(sub_826C3ED0, GetRenderStateHook<27>);  // D3DDevice_GetRenderState_StencilEnable  // katamari-nx: N&B sub_826357F8, render state 27 getter (state tables, this game index 27)  // pgr4-nx: Katamari sub_824DC3D8 (D3DDevice_GetRenderState_StencilEnable: render state table row 27 (Katamari 824DC3D8))
BANJO_RENUT_HOOK(sub_8205EB80, GetRenderStateHook<27>);  // pgr4-nx gw: gw.xex's twin of sub_826C3ED0
BANJO_RENUT_HOOK(sub_826C3F00, GetRenderStateHook<28>);  // D3DDevice_GetRenderState_TwoSidedStencilMode  // katamari-nx: N&B sub_82635828, render state 28 getter (state tables, this game index 28)  // pgr4-nx: Katamari sub_824DC408 (D3DDevice_GetRenderState_TwoSidedStencilMode: render state table row 28 (Katamari 824DC408))
BANJO_RENUT_HOOK(sub_8205EBB0, GetRenderStateHook<28>);  // pgr4-nx gw: gw.xex's twin of sub_826C3F00
BANJO_RENUT_HOOK(sub_826C3F68, GetRenderStateHook<29>);  // D3DDevice_GetRenderState_StencilFail  // katamari-nx: N&B sub_82635890, render state 29 getter (state tables, this game index 29)  // pgr4-nx: Katamari sub_824DC470 (D3DDevice_GetRenderState_StencilFail: render state table row 29 (Katamari 824DC470))
BANJO_RENUT_HOOK(sub_8205EC18, GetRenderStateHook<29>);  // pgr4-nx gw: gw.xex's twin of sub_826C3F68
BANJO_RENUT_HOOK(sub_826C3FA0, GetRenderStateHook<30>);  // D3DDevice_GetRenderState_StencilZFail  // katamari-nx: N&B sub_826358C8, render state 30 getter (state tables, this game index 30)  // pgr4-nx: Katamari sub_824DC4A8 (D3DDevice_GetRenderState_StencilZFail: render state table row 30 (Katamari 824DC4A8))
BANJO_RENUT_HOOK(sub_8205EC50, GetRenderStateHook<30>);  // pgr4-nx gw: gw.xex's twin of sub_826C3FA0
BANJO_RENUT_HOOK(sub_826C3FD0, GetRenderStateHook<31>);  // D3DDevice_GetRenderState_StencilPass  // katamari-nx: N&B sub_826358F8, render state 31 getter (state tables, this game index 31)  // pgr4-nx: Katamari sub_824DC4D8 (D3DDevice_GetRenderState_StencilPass: render state table row 31 (Katamari 824DC4D8))
BANJO_RENUT_HOOK(sub_8205EC80, GetRenderStateHook<31>);  // pgr4-nx gw: gw.xex's twin of sub_826C3FD0
BANJO_RENUT_HOOK(sub_826C3F30, GetRenderStateHook<32>);  // D3DDevice_GetRenderState_StencilFunc  // katamari-nx: N&B sub_82635858, render state 32 getter (state tables, this game index 32)  // pgr4-nx: Katamari sub_824DC438 (D3DDevice_GetRenderState_StencilFunc: render state table row 32 (Katamari 824DC438))
BANJO_RENUT_HOOK(sub_8205EBE0, GetRenderStateHook<32>);  // pgr4-nx gw: gw.xex's twin of sub_826C3F30
BANJO_RENUT_HOOK(sub_826C40C8, GetRenderStateHook<33>);  // D3DDevice_GetRenderState_StencilRef  // katamari-nx: N&B sub_826359F0, render state 33 getter (state tables, this game index 33)  // pgr4-nx: Katamari sub_824DC5D0 (D3DDevice_GetRenderState_StencilRef: render state table row 33 (Katamari 824DC5D0))
BANJO_RENUT_HOOK(sub_8205ED78, GetRenderStateHook<33>);  // pgr4-nx gw: gw.xex's twin of sub_826C40C8
BANJO_RENUT_HOOK(sub_826C40E8, GetRenderStateHook<34>);  // D3DDevice_GetRenderState_StencilMask  // katamari-nx: N&B sub_82635A10, render state 34 getter (state tables, this game index 34)  // pgr4-nx: Katamari sub_824DC5F0 (D3DDevice_GetRenderState_StencilMask: render state table row 34 (Katamari 824DC5F0))
BANJO_RENUT_HOOK(sub_8205ED98, GetRenderStateHook<34>);  // pgr4-nx gw: gw.xex's twin of sub_826C40E8
BANJO_RENUT_HOOK(sub_826C4108, GetRenderStateHook<35>);  // D3DDevice_GetRenderState_StencilWriteMask  // katamari-nx: N&B sub_82635A30, render state 35 getter (state tables, this game index 35)  // pgr4-nx: Katamari sub_824DC610 (D3DDevice_GetRenderState_StencilWriteMask: render state table row 35 (Katamari 824DC610))
BANJO_RENUT_HOOK(sub_8205EDB8, GetRenderStateHook<35>);  // pgr4-nx gw: gw.xex's twin of sub_826C4108
BANJO_RENUT_HOOK(sub_826C4038, GetRenderStateHook<36>);  // D3DDevice_GetRenderState_CCWStencilFail  // katamari-nx: N&B sub_82635960, render state 36 getter (state tables, this game index 36)  // pgr4-nx: Katamari sub_824DC540 (D3DDevice_GetRenderState_CCWStencilFail: render state table row 36 (Katamari 824DC540))
BANJO_RENUT_HOOK(sub_8205ECE8, GetRenderStateHook<36>);  // pgr4-nx gw: gw.xex's twin of sub_826C4038
BANJO_RENUT_HOOK(sub_826C4070, GetRenderStateHook<37>);  // D3DDevice_GetRenderState_CCWStencilZFail  // katamari-nx: N&B sub_82635998, render state 37 getter (state tables, this game index 37)  // pgr4-nx: Katamari sub_824DC578 (D3DDevice_GetRenderState_CCWStencilZFail: render state table row 37 (Katamari 824DC578))
BANJO_RENUT_HOOK(sub_8205ED20, GetRenderStateHook<37>);  // pgr4-nx gw: gw.xex's twin of sub_826C4070
BANJO_RENUT_HOOK(sub_826C40A0, GetRenderStateHook<38>);  // D3DDevice_GetRenderState_CCWStencilPass  // katamari-nx: N&B sub_826359C8, render state 38 getter (state tables, this game index 38)  // pgr4-nx: Katamari sub_824DC5A8 (D3DDevice_GetRenderState_CCWStencilPass: render state table row 38 (Katamari 824DC5A8))
BANJO_RENUT_HOOK(sub_8205ED50, GetRenderStateHook<38>);  // pgr4-nx gw: gw.xex's twin of sub_826C40A0
BANJO_RENUT_HOOK(sub_826C4000, GetRenderStateHook<39>);  // D3DDevice_GetRenderState_CCWStencilFunc  // katamari-nx: N&B sub_82635928, render state 39 getter (state tables, this game index 39)  // pgr4-nx: Katamari sub_824DC508 (D3DDevice_GetRenderState_CCWStencilFunc: render state table row 39 (Katamari 824DC508))
BANJO_RENUT_HOOK(sub_8205ECB0, GetRenderStateHook<39>);  // pgr4-nx gw: gw.xex's twin of sub_826C4000
BANJO_RENUT_HOOK(sub_826C4128, GetRenderStateHook<40>);  // D3DDevice_GetRenderState_CCWStencilRef  // katamari-nx: N&B sub_82635A50, render state 40 getter (state tables, this game index 40)  // pgr4-nx: Katamari sub_824DC630 (D3DDevice_GetRenderState_CCWStencilRef: render state table row 40 (Katamari 824DC630))
BANJO_RENUT_HOOK(sub_8205EDD8, GetRenderStateHook<40>);  // pgr4-nx gw: gw.xex's twin of sub_826C4128
BANJO_RENUT_HOOK(sub_826C4148, GetRenderStateHook<41>);  // D3DDevice_GetRenderState_CCWStencilMask  // katamari-nx: N&B sub_82635A70, render state 41 getter (state tables, this game index 41)  // pgr4-nx: Katamari sub_824DC650 (D3DDevice_GetRenderState_CCWStencilMask: render state table row 41 (Katamari 824DC650))
BANJO_RENUT_HOOK(sub_8205EDF8, GetRenderStateHook<41>);  // pgr4-nx gw: gw.xex's twin of sub_826C4148
BANJO_RENUT_HOOK(sub_826C4168, GetRenderStateHook<42>);  // D3DDevice_GetRenderState_CCWStencilWriteMask  // katamari-nx: N&B sub_82635A90, render state 42 getter (state tables, this game index 42)  // pgr4-nx: Katamari sub_824DC670 (D3DDevice_GetRenderState_CCWStencilWriteMask: render state table row 42 (Katamari 824DC670))
BANJO_RENUT_HOOK(sub_8205EE18, GetRenderStateHook<42>);  // pgr4-nx gw: gw.xex's twin of sub_826C4168
BANJO_RENUT_HOOK(sub_826C41B0, GetRenderStateHook<43>);  // D3DDevice_GetRenderState_ClipPlaneEnable  // katamari-nx: N&B sub_82635A98, render state 43 getter (state tables, this game index 43)  // pgr4-nx: Katamari sub_824DC6B8 (D3DDevice_GetRenderState_ClipPlaneEnable: render state table row 43 (Katamari 824DC6B8))
BANJO_RENUT_HOOK(sub_8205EE60, GetRenderStateHook<43>);  // pgr4-nx gw: gw.xex's twin of sub_826C41B0
BANJO_RENUT_HOOK(sub_826C44E8, GetRenderStateHook<44>);  // D3DDevice_GetRenderState_PointSize  // katamari-nx: N&B sub_82635D10, render state 44 getter (state tables, this game index 44)  // pgr4-nx: Katamari sub_824DC9F0 (D3DDevice_GetRenderState_PointSize: render state table row 44 (Katamari 824DC9F0))
BANJO_RENUT_HOOK(sub_8205F198, GetRenderStateHook<44>);  // pgr4-nx gw: gw.xex's twin of sub_826C44E8
BANJO_RENUT_HOOK(sub_826C4540, GetRenderStateHook<45>);  // D3DDevice_GetRenderState_PointSizeMin  // katamari-nx: N&B sub_82635D68, render state 45 getter (state tables, this game index 45)  // pgr4-nx: Katamari sub_824DCA48 (D3DDevice_GetRenderState_PointSizeMin: render state table row 45 (Katamari 824DCA48))
BANJO_RENUT_HOOK(sub_8205F1F0, GetRenderStateHook<45>);  // pgr4-nx gw: gw.xex's twin of sub_826C4540
BANJO_RENUT_HOOK(sub_826C4490, GetRenderStateHook<46>);  // D3DDevice_GetRenderState_PointSpriteEnable  // katamari-nx: N&B sub_82635CB8, render state 46 getter (state tables, this game index 46)  // pgr4-nx: Katamari sub_824DC998 (D3DDevice_GetRenderState_PointSpriteEnable: render state table row 46 (Katamari 824DC998))
BANJO_RENUT_HOOK(sub_8205F140, GetRenderStateHook<46>);  // pgr4-nx gw: gw.xex's twin of sub_826C4490
BANJO_RENUT_HOOK(sub_826C4598, GetRenderStateHook<47>);  // D3DDevice_GetRenderState_PointSizeMax  // katamari-nx: N&B sub_82635D78, render state 47 getter (state tables, this game index 47)  // pgr4-nx: Katamari sub_824DCAA0 (D3DDevice_GetRenderState_PointSizeMax: render state table row 47 (Katamari 824DCAA0))
BANJO_RENUT_HOOK(sub_8205F248, GetRenderStateHook<47>);  // pgr4-nx gw: gw.xex's twin of sub_826C4598
BANJO_RENUT_HOOK(sub_826C4358, GetRenderStateHook<48>);  // D3DDevice_GetRenderState_MultiSampleAntiAlias  // katamari-nx: N&B sub_82635BB8, render state 48 getter (state tables, this game index 48)  // pgr4-nx: Katamari sub_824DC860 (D3DDevice_GetRenderState_MultiSampleAntiAlias: render state table row 48 (Katamari 824DC860))
BANJO_RENUT_HOOK(sub_8205F008, GetRenderStateHook<48>);  // pgr4-nx gw: gw.xex's twin of sub_826C4358
BANJO_RENUT_HOOK(sub_826C4380, GetRenderStateHook<49>);  // D3DDevice_GetRenderState_MultiSampleMask  // katamari-nx: N&B sub_82635BE0, render state 49 getter (state tables, this game index 49)  // pgr4-nx: Katamari sub_824DC888 (D3DDevice_GetRenderState_MultiSampleMask: render state table row 49 (Katamari 824DC888))
BANJO_RENUT_HOOK(sub_8205F030, GetRenderStateHook<49>);  // pgr4-nx gw: gw.xex's twin of sub_826C4380
BANJO_RENUT_HOOK(sub_826C41C0, GetRenderStateHook<50>);  // D3DDevice_GetRenderState_ScissorTestEnable  // katamari-nx: N&B sub_82635AB8, render state 50 getter (state tables, this game index 50)  // pgr4-nx: Katamari sub_824DC6C8 (D3DDevice_GetRenderState_ScissorTestEnable: render state table row 50 (Katamari 824DC6C8))
BANJO_RENUT_HOOK(sub_8205EE70, GetRenderStateHook<50>);  // pgr4-nx gw: gw.xex's twin of sub_826C41C0
BANJO_RENUT_HOOK(sub_826C4270, GetRenderStateHook<51>);  // D3DDevice_GetRenderState_SlopeScaleDepthBias  // katamari-nx: N&B sub_82635B68, render state 51 getter (state tables, this game index 51)  // pgr4-nx: Katamari sub_824DC778 (D3DDevice_GetRenderState_SlopeScaleDepthBias: render state table row 51 (Katamari 824DC778))
BANJO_RENUT_HOOK(sub_8205EF20, GetRenderStateHook<51>);  // pgr4-nx gw: gw.xex's twin of sub_826C4270
BANJO_RENUT_HOOK(sub_826C4328, GetRenderStateHook<52>);  // D3DDevice_GetRenderState_DepthBias  // katamari-nx: N&B sub_82635B88, render state 52 getter (state tables, this game index 52)  // pgr4-nx: Katamari sub_824DC830 (D3DDevice_GetRenderState_DepthBias: render state table row 52 (Katamari 824DC830))
BANJO_RENUT_HOOK(sub_8205EFD8, GetRenderStateHook<52>);  // pgr4-nx gw: gw.xex's twin of sub_826C4328
BANJO_RENUT_HOOK(sub_826C43C0, GetRenderStateHook<53>);  // D3DDevice_GetRenderState_ColorWriteEnable  // katamari-nx: N&B sub_82635BE8, render state 53 getter (state tables, this game index 53)  // pgr4-nx: Katamari sub_824DC8C8 (D3DDevice_GetRenderState_ColorWriteEnable: render state table row 53 (Katamari 824DC8C8))
BANJO_RENUT_HOOK(sub_8205F070, GetRenderStateHook<53>);  // pgr4-nx gw: gw.xex's twin of sub_826C43C0
BANJO_RENUT_HOOK(sub_826C4400, GetRenderStateHook<54>);  // D3DDevice_GetRenderState_ColorWriteEnable1  // katamari-nx: N&B sub_82635C28, render state 54 getter (state tables, this game index 54)  // pgr4-nx: Katamari sub_824DC908 (D3DDevice_GetRenderState_ColorWriteEnable1: render state table row 54 (Katamari 824DC908))
BANJO_RENUT_HOOK(sub_8205F0B0, GetRenderStateHook<54>);  // pgr4-nx gw: gw.xex's twin of sub_826C4400
BANJO_RENUT_HOOK(sub_826C4440, GetRenderStateHook<55>);  // D3DDevice_GetRenderState_ColorWriteEnable2  // katamari-nx: N&B sub_82635C68, render state 55 getter (state tables, this game index 55)  // pgr4-nx: Katamari sub_824DC948 (D3DDevice_GetRenderState_ColorWriteEnable2: render state table row 55 (Katamari 824DC948))
BANJO_RENUT_HOOK(sub_8205F0F0, GetRenderStateHook<55>);  // pgr4-nx gw: gw.xex's twin of sub_826C4440
BANJO_RENUT_HOOK(sub_826C4480, GetRenderStateHook<56>);  // D3DDevice_GetRenderState_ColorWriteEnable3  // katamari-nx: N&B sub_82635CA8, render state 56 getter (state tables, this game index 56)  // pgr4-nx: Katamari sub_824DC988 (D3DDevice_GetRenderState_ColorWriteEnable3: render state table row 56 (Katamari 824DC988))
BANJO_RENUT_HOOK(sub_8205F130, GetRenderStateHook<56>);  // pgr4-nx gw: gw.xex's twin of sub_826C4480
BANJO_RENUT_HOOK(sub_826C4CB0, GetRenderStateHook<57>);  // D3DDevice_GetRenderState_TessellationMode  // katamari-nx: N&B sub_826363F0, render state 57 getter (state tables, this game index 57)  // pgr4-nx: Katamari sub_824DD1B8 (D3DDevice_GetRenderState_TessellationMode: render state table row 57 (Katamari 824DD1B8))
BANJO_RENUT_HOOK(sub_8205F960, GetRenderStateHook<57>);  // pgr4-nx gw: gw.xex's twin of sub_826C4CB0
BANJO_RENUT_HOOK(sub_826C4C40, GetRenderStateHook<58>);  // D3DDevice_GetRenderState_MinTessellationLevel  // katamari-nx: N&B sub_82636380, render state 58 getter (state tables, this game index 58)  // pgr4-nx: Katamari sub_824DD148 (D3DDevice_GetRenderState_MinTessellationLevel: render state table row 58 (Katamari 824DD148))
BANJO_RENUT_HOOK(sub_8205F8F0, GetRenderStateHook<58>);  // pgr4-nx gw: gw.xex's twin of sub_826C4C40
BANJO_RENUT_HOOK(sub_826C4C78, GetRenderStateHook<59>);  // D3DDevice_GetRenderState_MaxTessellationLevel  // katamari-nx: N&B sub_826363B8, render state 59 getter (state tables, this game index 59)  // pgr4-nx: Katamari sub_824DD180 (D3DDevice_GetRenderState_MaxTessellationLevel: render state table row 59 (Katamari 824DD180))
BANJO_RENUT_HOOK(sub_8205F928, GetRenderStateHook<59>);  // pgr4-nx gw: gw.xex's twin of sub_826C4C78
BANJO_RENUT_HOOK(sub_826C4808, GetRenderStateHook<60>);  // D3DDevice_GetRenderState_Wrap0  // katamari-nx: N&B sub_82635FE8, render state 60 getter (state tables, this game index 60)  // pgr4-nx: Katamari sub_824DCD10 (D3DDevice_GetRenderState_Wrap0: render state table row 60 (Katamari 824DCD10))
BANJO_RENUT_HOOK(sub_8205F4B8, GetRenderStateHook<60>);  // pgr4-nx gw: gw.xex's twin of sub_826C4808
BANJO_RENUT_HOOK(sub_826C4818, GetRenderStateHook<61>);  // D3DDevice_GetRenderState_Wrap1  // katamari-nx: N&B sub_82635FF8, render state 61 getter (state tables, this game index 61)  // pgr4-nx: Katamari sub_824DCD20 (D3DDevice_GetRenderState_Wrap1: render state table row 61 (Katamari 824DCD20))
BANJO_RENUT_HOOK(sub_8205F4C8, GetRenderStateHook<61>);  // pgr4-nx gw: gw.xex's twin of sub_826C4818
BANJO_RENUT_HOOK(sub_826C4828, GetRenderStateHook<62>);  // D3DDevice_GetRenderState_Wrap2  // katamari-nx: N&B sub_82636008, render state 62 getter (state tables, this game index 62)  // pgr4-nx: Katamari sub_824DCD30 (D3DDevice_GetRenderState_Wrap2: render state table row 62 (Katamari 824DCD30))
BANJO_RENUT_HOOK(sub_8205F4D8, GetRenderStateHook<62>);  // pgr4-nx gw: gw.xex's twin of sub_826C4828
BANJO_RENUT_HOOK(sub_826C4838, GetRenderStateHook<63>);  // D3DDevice_GetRenderState_Wrap3  // katamari-nx: N&B sub_82636018, render state 63 getter (state tables, this game index 63)  // pgr4-nx: Katamari sub_824DCD40 (D3DDevice_GetRenderState_Wrap3: render state table row 63 (Katamari 824DCD40))
BANJO_RENUT_HOOK(sub_8205F4E8, GetRenderStateHook<63>);  // pgr4-nx gw: gw.xex's twin of sub_826C4838
BANJO_RENUT_HOOK(sub_826C4848, GetRenderStateHook<64>);  // D3DDevice_GetRenderState_Wrap4  // katamari-nx: N&B sub_82636028, render state 64 getter (state tables, this game index 64)  // pgr4-nx: Katamari sub_824DCD50 (D3DDevice_GetRenderState_Wrap4: render state table row 64 (Katamari 824DCD50))
BANJO_RENUT_HOOK(sub_8205F4F8, GetRenderStateHook<64>);  // pgr4-nx gw: gw.xex's twin of sub_826C4848
BANJO_RENUT_HOOK(sub_826C4858, GetRenderStateHook<65>);  // D3DDevice_GetRenderState_Wrap5  // katamari-nx: N&B sub_82636038, render state 65 getter (state tables, this game index 65)  // pgr4-nx: Katamari sub_824DCD60 (D3DDevice_GetRenderState_Wrap5: render state table row 65 (Katamari 824DCD60))
BANJO_RENUT_HOOK(sub_8205F508, GetRenderStateHook<65>);  // pgr4-nx gw: gw.xex's twin of sub_826C4858
BANJO_RENUT_HOOK(sub_826C4868, GetRenderStateHook<66>);  // D3DDevice_GetRenderState_Wrap6  // katamari-nx: N&B sub_82636048, render state 66 getter (state tables, this game index 66)  // pgr4-nx: Katamari sub_824DCD70 (D3DDevice_GetRenderState_Wrap6: render state table row 66 (Katamari 824DCD70))
BANJO_RENUT_HOOK(sub_8205F518, GetRenderStateHook<66>);  // pgr4-nx gw: gw.xex's twin of sub_826C4868
BANJO_RENUT_HOOK(sub_826C4878, GetRenderStateHook<67>);  // D3DDevice_GetRenderState_Wrap7  // katamari-nx: N&B sub_82636058, render state 67 getter (state tables, this game index 67)  // pgr4-nx: Katamari sub_824DCD80 (D3DDevice_GetRenderState_Wrap7: render state table row 67 (Katamari 824DCD80))
BANJO_RENUT_HOOK(sub_8205F528, GetRenderStateHook<67>);  // pgr4-nx gw: gw.xex's twin of sub_826C4878
BANJO_RENUT_HOOK(sub_826C4888, GetRenderStateHook<68>);  // D3DDevice_GetRenderState_Wrap8  // katamari-nx: N&B sub_82636068, render state 68 getter (state tables, this game index 68)  // pgr4-nx: Katamari sub_824DCD90 (D3DDevice_GetRenderState_Wrap8: render state table row 68 (Katamari 824DCD90))
BANJO_RENUT_HOOK(sub_8205F538, GetRenderStateHook<68>);  // pgr4-nx gw: gw.xex's twin of sub_826C4888
BANJO_RENUT_HOOK(sub_826C4898, GetRenderStateHook<69>);  // D3DDevice_GetRenderState_Wrap9  // katamari-nx: N&B sub_82636078, render state 69 getter (state tables, this game index 69)  // pgr4-nx: Katamari sub_824DCDA0 (D3DDevice_GetRenderState_Wrap9: render state table row 69 (Katamari 824DCDA0))
BANJO_RENUT_HOOK(sub_8205F548, GetRenderStateHook<69>);  // pgr4-nx gw: gw.xex's twin of sub_826C4898
BANJO_RENUT_HOOK(sub_826C48A8, GetRenderStateHook<70>);  // D3DDevice_GetRenderState_Wrap10  // katamari-nx: N&B sub_82636088, render state 70 getter (state tables, this game index 70)  // pgr4-nx: Katamari sub_824DCDB0 (D3DDevice_GetRenderState_Wrap10: render state table row 70 (Katamari 824DCDB0))
BANJO_RENUT_HOOK(sub_8205F558, GetRenderStateHook<70>);  // pgr4-nx gw: gw.xex's twin of sub_826C48A8
BANJO_RENUT_HOOK(sub_826C48B8, GetRenderStateHook<71>);  // D3DDevice_GetRenderState_Wrap11  // katamari-nx: N&B sub_82636098, render state 71 getter (state tables, this game index 71)  // pgr4-nx: Katamari sub_824DCDC0 (D3DDevice_GetRenderState_Wrap11: render state table row 71 (Katamari 824DCDC0))
BANJO_RENUT_HOOK(sub_8205F568, GetRenderStateHook<71>);  // pgr4-nx gw: gw.xex's twin of sub_826C48B8
BANJO_RENUT_HOOK(sub_826C48C8, GetRenderStateHook<72>);  // D3DDevice_GetRenderState_Wrap12  // katamari-nx: N&B sub_826360A8, render state 72 getter (state tables, this game index 72)  // pgr4-nx: Katamari sub_824DCDD0 (D3DDevice_GetRenderState_Wrap12: render state table row 72 (Katamari 824DCDD0))
BANJO_RENUT_HOOK(sub_8205F578, GetRenderStateHook<72>);  // pgr4-nx gw: gw.xex's twin of sub_826C48C8
BANJO_RENUT_HOOK(sub_826C48D8, GetRenderStateHook<73>);  // D3DDevice_GetRenderState_Wrap13  // katamari-nx: N&B sub_826360B8, render state 73 getter (state tables, this game index 73)  // pgr4-nx: Katamari sub_824DCDE0 (D3DDevice_GetRenderState_Wrap13: render state table row 73 (Katamari 824DCDE0))
BANJO_RENUT_HOOK(sub_8205F588, GetRenderStateHook<73>);  // pgr4-nx gw: gw.xex's twin of sub_826C48D8
BANJO_RENUT_HOOK(sub_826C48E8, GetRenderStateHook<74>);  // D3DDevice_GetRenderState_Wrap14  // katamari-nx: N&B sub_826360C8, render state 74 getter (state tables, this game index 74)  // pgr4-nx: Katamari sub_824DCDF0 (D3DDevice_GetRenderState_Wrap14: render state table row 74 (Katamari 824DCDF0))
BANJO_RENUT_HOOK(sub_8205F598, GetRenderStateHook<74>);  // pgr4-nx gw: gw.xex's twin of sub_826C48E8
BANJO_RENUT_HOOK(sub_826C48F8, GetRenderStateHook<75>);  // D3DDevice_GetRenderState_Wrap15  // katamari-nx: N&B sub_826360D8, render state 75 getter (state tables, this game index 75)  // pgr4-nx: Katamari sub_824DCE00 (D3DDevice_GetRenderState_Wrap15: render state table row 75 (Katamari 824DCE00))
BANJO_RENUT_HOOK(sub_8205F5A8, GetRenderStateHook<75>);  // pgr4-nx gw: gw.xex's twin of sub_826C48F8
BANJO_RENUT_HOOK(sub_826C4948, GetRenderStateHook<76>);  // D3DDevice_GetRenderState_ViewportEnable  // katamari-nx: N&B sub_826360E8, render state 76 getter (state tables, this game index 76)  // pgr4-nx: Katamari sub_824DCE50 (D3DDevice_GetRenderState_ViewportEnable: render state table row 76 (Katamari 824DCE50))
BANJO_RENUT_HOOK(sub_8205F5F8, GetRenderStateHook<76>);  // pgr4-nx gw: gw.xex's twin of sub_826C4948
BANJO_RENUT_HOOK(sub_826C4A00, GetRenderStateHook<77>);  // D3DDevice_GetRenderState_HighPrecisionBlendEnable  // katamari-nx: N&B sub_82636188, render state 77 getter (state tables, this game index 77)  // pgr4-nx: Katamari sub_824DCF08 (D3DDevice_GetRenderState_HighPrecisionBlendEnable: render state table row 77 (Katamari 824DCF08))
BANJO_RENUT_HOOK(sub_8205F6B0, GetRenderStateHook<77>);  // pgr4-nx gw: gw.xex's twin of sub_826C4A00
BANJO_RENUT_HOOK(sub_826C4AB0, GetRenderStateHook<78>);  // D3DDevice_GetRenderState_HighPrecisionBlendEnable1  // katamari-nx: N&B sub_82636220, render state 78 getter (state tables, this game index 78)  // pgr4-nx: Katamari sub_824DCFB8 (D3DDevice_GetRenderState_HighPrecisionBlendEnable1: render state table row 78 (Katamari 824DCFB8))
BANJO_RENUT_HOOK(sub_8205F760, GetRenderStateHook<78>);  // pgr4-nx gw: gw.xex's twin of sub_826C4AB0
BANJO_RENUT_HOOK(sub_826C4B60, GetRenderStateHook<79>);  // D3DDevice_GetRenderState_HighPrecisionBlendEnable2  // katamari-nx: N&B sub_826362B8, render state 79 getter (state tables, this game index 79)  // pgr4-nx: Katamari sub_824DD068 (D3DDevice_GetRenderState_HighPrecisionBlendEnable2: render state table row 79 (Katamari 824DD068))
BANJO_RENUT_HOOK(sub_8205F810, GetRenderStateHook<79>);  // pgr4-nx gw: gw.xex's twin of sub_826C4B60
BANJO_RENUT_HOOK(sub_826C4C10, GetRenderStateHook<80>);  // D3DDevice_GetRenderState_HighPrecisionBlendEnable3  // katamari-nx: N&B sub_82636350, render state 80 getter (state tables, this game index 80)  // pgr4-nx: Katamari sub_824DD118 (D3DDevice_GetRenderState_HighPrecisionBlendEnable3: render state table row 80 (Katamari 824DD118))
BANJO_RENUT_HOOK(sub_8205F8C0, GetRenderStateHook<80>);  // pgr4-nx gw: gw.xex's twin of sub_826C4C10
BANJO_RENUT_HOOK(sub_826C4CE8, GetRenderStateHook<81>);  // D3DDevice_GetRenderState_HalfPixelOffset  // katamari-nx: N&B sub_82636428, render state 81 getter (state tables, this game index 81)  // pgr4-nx: Katamari sub_824DD1F0 (D3DDevice_GetRenderState_HalfPixelOffset: render state table row 81 (Katamari 824DD1F0))
BANJO_RENUT_HOOK(sub_8205F998, GetRenderStateHook<81>);  // pgr4-nx gw: gw.xex's twin of sub_826C4CE8
BANJO_RENUT_HOOK(sub_826C4D18, GetRenderStateHook<82>);  // D3DDevice_GetRenderState_PrimitiveResetEnable  // katamari-nx: N&B sub_82636458, render state 82 getter (state tables, this game index 82)  // pgr4-nx: Katamari sub_824DD220 (D3DDevice_GetRenderState_PrimitiveResetEnable: render state table row 82 (Katamari 824DD220))
BANJO_RENUT_HOOK(sub_8205F9C8, GetRenderStateHook<82>);  // pgr4-nx gw: gw.xex's twin of sub_826C4D18
BANJO_RENUT_HOOK(sub_826C4D48, GetRenderStateHook<83>);  // D3DDevice_GetRenderState_PrimitiveResetIndex  // katamari-nx: N&B sub_82636488, render state 83 getter (state tables, this game index 83)  // pgr4-nx: Katamari sub_824DD250 (D3DDevice_GetRenderState_PrimitiveResetIndex: render state table row 83 (Katamari 824DD250))
BANJO_RENUT_HOOK(sub_8205F9F8, GetRenderStateHook<83>);  // pgr4-nx gw: gw.xex's twin of sub_826C4D48
BANJO_RENUT_HOOK(sub_826C4D70, GetRenderStateHook<84>);  // D3DDevice_GetRenderState_AlphaToMaskEnable  // katamari-nx: N&B sub_826364B0, render state 84 getter (state tables, this game index 84)  // pgr4-nx: Katamari sub_824DD278 (D3DDevice_GetRenderState_AlphaToMaskEnable: render state table row 84 (Katamari 824DD278))
BANJO_RENUT_HOOK(sub_8205FA20, GetRenderStateHook<84>);  // pgr4-nx gw: gw.xex's twin of sub_826C4D70
BANJO_RENUT_HOOK(sub_826C4DA0, GetRenderStateHook<85>);  // D3DDevice_GetRenderState_AlphaToMaskOffsets  // katamari-nx: N&B sub_826364E0, render state 85 getter (state tables, this game index 85)  // pgr4-nx: Katamari sub_824DD2A8 (D3DDevice_GetRenderState_AlphaToMaskOffsets: render state table row 85 (Katamari 824DD2A8))
BANJO_RENUT_HOOK(sub_8205FA50, GetRenderStateHook<85>);  // pgr4-nx gw: gw.xex's twin of sub_826C4DA0
BANJO_RENUT_HOOK(sub_826C4DE0, GetRenderStateHook<86>);  // D3DDevice_GetRenderState_GuardBand_X  // katamari-nx: N&B sub_82636510, render state 86 getter (state tables, this game index 86)  // pgr4-nx: Katamari sub_824DD2E8 (D3DDevice_GetRenderState_GuardBand_X: render state table row 86 (Katamari 824DD2E8))
BANJO_RENUT_HOOK(sub_8205FA90, GetRenderStateHook<86>);  // pgr4-nx gw: gw.xex's twin of sub_826C4DE0
BANJO_RENUT_HOOK(sub_826C4E10, GetRenderStateHook<87>);  // D3DDevice_GetRenderState_GuardBand_Y  // katamari-nx: N&B sub_82636540, render state 87 getter (state tables, this game index 87)  // pgr4-nx: Katamari sub_824DD318 (D3DDevice_GetRenderState_GuardBand_Y: render state table row 87 (Katamari 824DD318))
BANJO_RENUT_HOOK(sub_8205FAC0, GetRenderStateHook<87>);  // pgr4-nx gw: gw.xex's twin of sub_826C4E10
BANJO_RENUT_HOOK(sub_826C4E38, GetRenderStateHook<88>);  // D3DDevice_GetRenderState_DiscardBand_X  // katamari-nx: N&B sub_82636568, render state 88 getter (state tables, this game index 88)  // pgr4-nx: Katamari sub_824DD340 (D3DDevice_GetRenderState_DiscardBand_X: render state table row 88 (Katamari 824DD340))
BANJO_RENUT_HOOK(sub_8205FAE8, GetRenderStateHook<88>);  // pgr4-nx gw: gw.xex's twin of sub_826C4E38
BANJO_RENUT_HOOK(sub_826C4E68, GetRenderStateHook<89>);  // D3DDevice_GetRenderState_DiscardBand_Y  // katamari-nx: N&B sub_82636598, render state 89 getter (state tables, this game index 89)  // pgr4-nx: Katamari sub_824DD370 (D3DDevice_GetRenderState_DiscardBand_Y: render state table row 89 (Katamari 824DD370))
BANJO_RENUT_HOOK(sub_8205FB18, GetRenderStateHook<89>);  // pgr4-nx gw: gw.xex's twin of sub_826C4E68
BANJO_RENUT_HOOK(sub_826C4F28, GetRenderStateHook<90>);  // D3DDevice_GetRenderState_HiStencilEnable  // katamari-nx: N&B sub_82636600, render state 90 getter (state tables, this game index 90)  // pgr4-nx: Katamari sub_824DD430 (D3DDevice_GetRenderState_HiStencilEnable: render state table row 90 (Katamari 824DD430))
BANJO_RENUT_HOOK(sub_8205FBD8, GetRenderStateHook<90>);  // pgr4-nx gw: gw.xex's twin of sub_826C4F28
BANJO_RENUT_HOOK(sub_826C4F58, GetRenderStateHook<91>);  // D3DDevice_GetRenderState_HiStencilWriteEnable  // katamari-nx: N&B sub_82636630, render state 91 getter (state tables, this game index 91)  // pgr4-nx: Katamari sub_824DD460 (D3DDevice_GetRenderState_HiStencilWriteEnable: render state table row 91 (Katamari 824DD460))
BANJO_RENUT_HOOK(sub_8205FC08, GetRenderStateHook<91>);  // pgr4-nx gw: gw.xex's twin of sub_826C4F58
BANJO_RENUT_HOOK(sub_826C4F88, GetRenderStateHook<92>);  // D3DDevice_GetRenderState_HiStencilFunc  // katamari-nx: N&B sub_82636660, render state 92 getter (state tables, this game index 92)  // pgr4-nx: Katamari sub_824DD490 (D3DDevice_GetRenderState_HiStencilFunc: render state table row 92 (Katamari 824DD490))
BANJO_RENUT_HOOK(sub_8205FC38, GetRenderStateHook<92>);  // pgr4-nx gw: gw.xex's twin of sub_826C4F88
BANJO_RENUT_HOOK(sub_826C4FB0, GetRenderStateHook<93>);  // D3DDevice_GetRenderState_HiStencilRef  // katamari-nx: N&B sub_82636688, render state 93 getter (state tables, this game index 93)  // pgr4-nx: Katamari sub_824DD4B8 (D3DDevice_GetRenderState_HiStencilRef: render state table row 93 (Katamari 824DD4B8))
BANJO_RENUT_HOOK(sub_8205FC60, GetRenderStateHook<93>);  // pgr4-nx gw: gw.xex's twin of sub_826C4FB0
BANJO_RENUT_HOOK(sub_826C4FC0, GetRenderStateHook<94>);  // D3DDevice_GetRenderState_PresentInterval  // katamari-nx: N&B sub_82636698, render state 94 getter (state tables, this game index 94)  // pgr4-nx: Katamari sub_824DD4C8 (D3DDevice_GetRenderState_PresentInterval: render state table row 94 (Katamari 824DD4C8))
BANJO_RENUT_HOOK(sub_8205FC70, GetRenderStateHook<94>);  // pgr4-nx gw: gw.xex's twin of sub_826C4FC0
BANJO_RENUT_HOOK(sub_826C4FD8, GetRenderStateHook<95>);  // D3DDevice_GetRenderState_PresentImmediateThreshold  // katamari-nx: N&B sub_826366B0, render state 95 getter (state tables, this game index 95)  // pgr4-nx: Katamari sub_824DD4E0 (D3DDevice_GetRenderState_PresentImmediateThreshold: render state table row 95 (Katamari 824DD4E0))
BANJO_RENUT_HOOK(sub_8205FC88, GetRenderStateHook<95>);  // pgr4-nx gw: gw.xex's twin of sub_826C4FD8
BANJO_RENUT_HOOK(sub_826C4E90, GetRenderStateHook<96>);  // D3DDevice_GetRenderState_HiZEnable  // katamari-nx: N&B sub_826365C0, render state 96 getter (state tables, this game index 96)  // pgr4-nx: Katamari sub_824DD398 (D3DDevice_GetRenderState_HiZEnable: render state table row 96 (Katamari 824DD398))
BANJO_RENUT_HOOK(sub_8205FB40, GetRenderStateHook<96>);  // pgr4-nx gw: gw.xex's twin of sub_826C4E90
BANJO_RENUT_HOOK(sub_826C4EF8, GetRenderStateHook<97>);  // D3DDevice_GetRenderState_HiZWriteEnable  // katamari-nx: N&B sub_826365D0, render state 97 getter (state tables, this game index 97)  // pgr4-nx: Katamari sub_824DD400 (D3DDevice_GetRenderState_HiZWriteEnable: render state table row 97 (Katamari 824DD400))
BANJO_RENUT_HOOK(sub_8205FBA8, GetRenderStateHook<97>);  // pgr4-nx gw: gw.xex's twin of sub_826C4EF8
BANJO_RENUT_HOOK(sub_826C3D40, GetRenderStateHook<98>);  // D3DDevice_GetRenderState_LastPixel  // katamari-nx: N&B sub_82635688, render state 98 getter (state tables, this game index 98)  // pgr4-nx: Katamari sub_824DC248 (D3DDevice_GetRenderState_LastPixel: render state table row 98 (Katamari 824DC248))
BANJO_RENUT_HOOK(sub_8205E9F0, GetRenderStateHook<98>);  // pgr4-nx gw: gw.xex's twin of sub_826C3D40
BANJO_RENUT_HOOK(sub_826C3D90, GetRenderStateHook<99>);  // D3DDevice_GetRenderState_LineWidth  // katamari-nx: N&B sub_826356D8, render state 99 getter (state tables, this game index 99)  // pgr4-nx: Katamari sub_824DC298 (D3DDevice_GetRenderState_LineWidth: render state table row 99 (Katamari 824DC298))
BANJO_RENUT_HOOK(sub_8205EA40, GetRenderStateHook<99>);  // pgr4-nx gw: gw.xex's twin of sub_826C3D90
BANJO_RENUT_HOOK(sub_826C3DE0, GetRenderStateHook<100>);  // D3DDevice_GetRenderState_Buffer2Frames  // katamari-nx: N&B sub_82635730, render state 100 getter (state tables, this game index 100)  // pgr4-nx: Katamari sub_824DC2E8 (D3DDevice_GetRenderState_Buffer2Frames: render state table row 100 (Katamari 824DC2E8))
BANJO_RENUT_HOOK(sub_8205EA90, GetRenderStateHook<100>);  // pgr4-nx gw: gw.xex's twin of sub_826C3DE0

// Sampler state getters (off_82E50BD0, field 0).
BANJO_RENUT_HOOK(sub_826C5760, GetSamplerStateHook<0>);  // D3DDevice_GetSamplerState_AddressU  // katamari-nx: N&B sub_82636C00, sampler state 0 getter (state tables, this game index 0)  // pgr4-nx: Katamari sub_824DDC68 (D3DDevice_GetSamplerState_AddressU: sampler state table row 0 (Katamari 824DDC68))
BANJO_RENUT_HOOK(sub_82060410, GetSamplerStateHook<0>);  // pgr4-nx gw: gw.xex's twin of sub_826C5760
BANJO_RENUT_HOOK(sub_826C57B0, GetSamplerStateHook<1>);  // D3DDevice_GetSamplerState_AddressV  // katamari-nx: N&B sub_82636C18, sampler state 1 getter (state tables, this game index 1)  // pgr4-nx: Katamari sub_824DDCB8 (D3DDevice_GetSamplerState_AddressV: sampler state table row 1 (Katamari 824DDCB8))
BANJO_RENUT_HOOK(sub_82060460, GetSamplerStateHook<1>);  // pgr4-nx gw: gw.xex's twin of sub_826C57B0
BANJO_RENUT_HOOK(sub_826C5800, GetSamplerStateHook<2>);  // D3DDevice_GetSamplerState_AddressW  // katamari-nx: N&B sub_82636C68, sampler state 2 getter (state tables, this game index 2)  // pgr4-nx: Katamari sub_824DDD08 (D3DDevice_GetSamplerState_AddressW: sampler state table row 2 (Katamari 824DDD08))
BANJO_RENUT_HOOK(sub_820604B0, GetSamplerStateHook<2>);  // pgr4-nx gw: gw.xex's twin of sub_826C5800
BANJO_RENUT_HOOK(sub_826C5708, GetSamplerStateHook<3>);  // D3DDevice_GetSamplerState_BorderColor  // katamari-nx: N&B sub_82636BD8, sampler state 3 getter (state tables, this game index 3)  // pgr4-nx: Katamari sub_824DDC10 (D3DDevice_GetSamplerState_BorderColor: sampler state table row 3 (Katamari 824DDC10))
BANJO_RENUT_HOOK(sub_820603B8, GetSamplerStateHook<3>);  // pgr4-nx gw: gw.xex's twin of sub_826C5708
BANJO_RENUT_HOOK(sub_826C5238, GetSamplerStateHook<4>);  // D3DDevice_GetSamplerState_MagFilter  // katamari-nx: N&B sub_826367A0, sampler state 4 getter (state tables, this game index 4)  // pgr4-nx: Katamari sub_824DD740 (D3DDevice_GetSamplerState_MagFilter: sampler state table row 4 (Katamari 824DD740))
BANJO_RENUT_HOOK(sub_8205FEE8, GetSamplerStateHook<4>);  // pgr4-nx gw: gw.xex's twin of sub_826C5238
BANJO_RENUT_HOOK(sub_826C50A8, GetSamplerStateHook<5>);  // D3DDevice_GetSamplerState_MinFilter  // katamari-nx: N&B sub_826366C0, sampler state 5 getter (state tables, this game index 5)  // pgr4-nx: Katamari sub_824DD5B0 (D3DDevice_GetSamplerState_MinFilter: sampler state table row 5 (Katamari 824DD5B0))
BANJO_RENUT_HOOK(sub_8205FD58, GetSamplerStateHook<5>);  // pgr4-nx gw: gw.xex's twin of sub_826C50A8
BANJO_RENUT_HOOK(sub_826C5348, GetSamplerStateHook<6>);  // D3DDevice_GetSamplerState_MipFilter  // katamari-nx: N&B sub_82636878, sampler state 6 getter (state tables, this game index 6)  // pgr4-nx: Katamari sub_824DD850 (D3DDevice_GetSamplerState_MipFilter: sampler state table row 6 (Katamari 824DD850))
BANJO_RENUT_HOOK(sub_8205FFF8, GetSamplerStateHook<6>);  // pgr4-nx gw: gw.xex's twin of sub_826C5348
BANJO_RENUT_HOOK(sub_826C5578, GetSamplerStateHook<7>);  // D3DDevice_GetSamplerState_MipMapLodBias  // katamari-nx: N&B sub_82636AB8, sampler state 7 getter (state tables, this game index 7)  // pgr4-nx: Katamari sub_824DDA80 (D3DDevice_GetSamplerState_MipMapLodBias: sampler state table row 7 (Katamari 824DDA80))
BANJO_RENUT_HOOK(sub_82060228, GetSamplerStateHook<7>);  // pgr4-nx gw: gw.xex's twin of sub_826C5578
BANJO_RENUT_HOOK(sub_826C5628, GetSamplerStateHook<8>);  // D3DDevice_GetSamplerState_MaxMipLevel  // katamari-nx: N&B sub_82636B00, sampler state 8 getter (state tables, this game index 8)  // pgr4-nx: Katamari sub_824DDB30 (D3DDevice_GetSamplerState_MaxMipLevel: sampler state table row 8 (Katamari 824DDB30))
BANJO_RENUT_HOOK(sub_820602D8, GetSamplerStateHook<8>);  // pgr4-nx gw: gw.xex's twin of sub_826C5628
BANJO_RENUT_HOOK(sub_826C5460, GetSamplerStateHook<9>);  // D3DDevice_GetSamplerState_MaxAnisotropy  // katamari-nx: N&B sub_826369A0, sampler state 9 getter (state tables, this game index 9)  // pgr4-nx: Katamari sub_824DD968 (D3DDevice_GetSamplerState_MaxAnisotropy: sampler state table row 9 (Katamari 824DD968))
BANJO_RENUT_HOOK(sub_82060110, GetSamplerStateHook<9>);  // pgr4-nx gw: gw.xex's twin of sub_826C5460
BANJO_RENUT_HOOK(sub_826C52F8, GetSamplerStateHook<10>);  // D3DDevice_GetSamplerState_MagFilterZ  // katamari-nx: N&B sub_82636868, sampler state 10 getter (state tables, this game index 10)  // pgr4-nx: Katamari sub_824DD800 (D3DDevice_GetSamplerState_MagFilterZ: sampler state table row 10 (Katamari 824DD800))
BANJO_RENUT_HOOK(sub_8205FFA8, GetSamplerStateHook<10>);  // pgr4-nx gw: gw.xex's twin of sub_826C52F8
BANJO_RENUT_HOOK(sub_826C5168, GetSamplerStateHook<11>);  // D3DDevice_GetSamplerState_MinFilterZ  // katamari-nx: N&B sub_82636790, sampler state 11 getter (state tables, this game index 11)  // pgr4-nx: Katamari sub_824DD670 (D3DDevice_GetSamplerState_MinFilterZ: sampler state table row 11 (Katamari 824DD670))
BANJO_RENUT_HOOK(sub_8205FE18, GetSamplerStateHook<11>);  // pgr4-nx gw: gw.xex's twin of sub_826C5168
BANJO_RENUT_HOOK(sub_826C53E8, GetSamplerStateHook<12>);  // D3DDevice_GetSamplerState_SeparateZFilterEnable  // katamari-nx: N&B sub_82636928, sampler state 12 getter (state tables, this game index 12)  // pgr4-nx: Katamari sub_824DD8F0 (D3DDevice_GetSamplerState_SeparateZFilterEnable: sampler state table row 12 (Katamari 824DD8F0))
BANJO_RENUT_HOOK(sub_82060098, GetSamplerStateHook<12>);  // pgr4-nx gw: gw.xex's twin of sub_826C53E8
BANJO_RENUT_HOOK(sub_826C56A8, GetSamplerStateHook<13>);  // D3DDevice_GetSamplerState_MinMipLevel  // katamari-nx: N&B sub_82636B80, sampler state 13 getter (state tables, this game index 13)  // pgr4-nx: Katamari sub_824DDBB0 (D3DDevice_GetSamplerState_MinMipLevel: sampler state table row 13 (Katamari 824DDBB0))
BANJO_RENUT_HOOK(sub_82060358, GetSamplerStateHook<13>);  // pgr4-nx gw: gw.xex's twin of sub_826C56A8
BANJO_RENUT_HOOK(sub_826C5858, GetSamplerStateHook<14>);  // D3DDevice_GetSamplerState_TrilinearThreshold  // katamari-nx: N&B sub_82636CC0, sampler state 14 getter (state tables, this game index 14)  // pgr4-nx: Katamari sub_824DDD60 (D3DDevice_GetSamplerState_TrilinearThreshold: sampler state table row 14 (Katamari 824DDD60))
BANJO_RENUT_HOOK(sub_82060508, GetSamplerStateHook<14>);  // pgr4-nx gw: gw.xex's twin of sub_826C5858
BANJO_RENUT_HOOK(sub_826C54D0, GetSamplerStateHook<15>);  // D3DDevice_GetSamplerState_AnisotropyBias  // katamari-nx: N&B sub_82636A10, sampler state 15 getter (state tables, this game index 15)  // pgr4-nx: Katamari sub_824DD9D8 (D3DDevice_GetSamplerState_AnisotropyBias: sampler state table row 15 (Katamari 824DD9D8))
BANJO_RENUT_HOOK(sub_82060180, GetSamplerStateHook<15>);  // pgr4-nx gw: gw.xex's twin of sub_826C54D0
BANJO_RENUT_HOOK(sub_826C58B0, GetSamplerStateHook<16>);  // D3DDevice_GetSamplerState_HGradientExpBias  // katamari-nx: N&B sub_82636D18, sampler state 16 getter (state tables, this game index 16)  // pgr4-nx: Katamari sub_824DDDB8 (D3DDevice_GetSamplerState_HGradientExpBias: sampler state table row 16 (Katamari 824DDDB8))
BANJO_RENUT_HOOK(sub_82060560, GetSamplerStateHook<16>);  // pgr4-nx gw: gw.xex's twin of sub_826C58B0
BANJO_RENUT_HOOK(sub_826C5908, GetSamplerStateHook<17>);  // D3DDevice_GetSamplerState_VGradientExpBias  // katamari-nx: N&B sub_82636D70, sampler state 17 getter (state tables, this game index 17)  // pgr4-nx: Katamari sub_824DDE10 (D3DDevice_GetSamplerState_VGradientExpBias: sampler state table row 17 (Katamari 824DDE10))
BANJO_RENUT_HOOK(sub_820605B8, GetSamplerStateHook<17>);  // pgr4-nx gw: gw.xex's twin of sub_826C5908
BANJO_RENUT_HOOK(sub_826C5960, GetSamplerStateHook<18>);  // D3DDevice_GetSamplerState_WhiteBorderColorW  // katamari-nx: N&B sub_82636DC8, sampler state 18 getter (state tables, this game index 18)  // pgr4-nx: Katamari sub_824DDE68 (D3DDevice_GetSamplerState_WhiteBorderColorW: sampler state table row 18 (Katamari 824DDE68))
BANJO_RENUT_HOOK(sub_82060610, GetSamplerStateHook<18>);  // pgr4-nx gw: gw.xex's twin of sub_826C5960
BANJO_RENUT_HOOK(sub_826C59C0, GetSamplerStateHook<19>);  // D3DDevice_GetSamplerState_PointBorderEnable  // katamari-nx: N&B sub_82636E28, sampler state 19 getter (state tables, this game index 19)  // pgr4-nx: Katamari sub_824DDEC8 (D3DDevice_GetSamplerState_PointBorderEnable: sampler state table row 19 (Katamari 824DDEC8))
BANJO_RENUT_HOOK(sub_82060670, GetSamplerStateHook<19>);  // pgr4-nx gw: gw.xex's twin of sub_826C59C0
BANJO_RENUT_HOOK(sub_82060B10, Pgr4SetBlendState_hook);  // D3DDevice_SetBlendState  // pgr4-nx gw: gw.xex only (6132's, the blend control word at +0x2938 / +0x2938 + 4 * (index + 7))
