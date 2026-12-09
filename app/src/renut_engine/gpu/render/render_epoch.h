// pgr4-nx (2026-12-09, A/B 562): the fast path's combined epoch. The six epochs FastDrawLocked compares at every draw
// (the surface and framebuffer epochs, the texture frame, texture, depth and layout epochs) are each its own global
// behind its own GOT entry in render/draw.cpp. Each is an EpochVar now: every write to one (an increment, an
// assignment) also moves g_render_epoch, so a draw that finds g_render_epoch where the draw before left it, with that
// draw's copies of all six current then (FastState::render_epoch), knows all six are unchanged from one load.
// Reads are as before (the conversion to uint64_t). g_render_epoch starts at 1 and only grows (0: no stamp).
#pragma once
#include <cstdint>

namespace renut::gpu {
extern uint64_t g_render_epoch;  // render/draw.cpp
struct EpochVar {
  uint64_t v;
  operator uint64_t() const { return v; }
  EpochVar &operator=(uint64_t x) {
    v = x;
    ++g_render_epoch;
    return *this;
  }
  EpochVar &operator++() {
    ++v;
    ++g_render_epoch;
    return *this;
  }
  uint64_t operator++(int) {
    const uint64_t was = v;
    ++v;
    ++g_render_epoch;
    return was;
  }
  EpochVar &operator+=(uint64_t x) {
    v += x;
    ++g_render_epoch;
    return *this;
  }
};
}  // namespace renut::gpu
