#pragma once

#include "../internal.hpp"

#include <cstdint>

namespace aurora::gx::fifo {

struct ProcessResult {
  uint32_t bytesProcessed;
  bool drawDone;
};

// Process GX FIFO commands until the next draw done event or end of buffer
ProcessResult process(const uint8_t* data, uint32_t size) noexcept;
void clear_draw_cache() noexcept;

#ifdef DUSK_GX_GLES_DRAW_PROBE
// Probe-only sink. Install/remove only while no FIFO worker is active.
// Returns true to consume this draw without submitting it to WebGPU.
using DirectDrawProbe = bool (*)(uint8_t primitive, uint8_t format, uint16_t count,
                                 const uint8_t* bytes, uint32_t size) noexcept;
void set_direct_draw_probe(DirectDrawProbe probe) noexcept;
#endif

} // namespace aurora::gx::fifo
