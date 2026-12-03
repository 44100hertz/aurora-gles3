#pragma once

#include <aurora/aurora.h>
#include <dolphin/gx/GXEnum.h>

#include <cstdint>

struct SDL_Window;

namespace aurora::gx::gles_direct {

struct BloomParams {
  bool enabled = false;
  uint8_t mode = 0;       // 0 = ONE, 1 = INVDSTCLR
  uint8_t point = 128;    // threshold [0..255]
  uint8_t blureSize = 64;
  uint8_t blureRatio = 128;
  uint8_t monoColor[4] = {0, 0, 0, 0};
  uint8_t blendColor[4] = {255, 255, 255, 255};
  float bloomMultiplier = 1.0f;
  float aspectInvScale = 1.0f; // mDoGph_gInf_c::getInvScale()
};
bool shader_bloom_enabled() noexcept;
void draw_bloom(const BloomParams& params) noexcept;

bool enabled() noexcept;
bool initialize(SDL_Window* window) noexcept;
void shutdown() noexcept;
void resize(uint32_t width, uint32_t height) noexcept;
void begin_frame() noexcept;
void end_frame() noexcept;
void request_screenshot_ppm(const char* path) noexcept;
void draw_prim(GXPrimitive prim, GXVtxFmt fmt, uint16_t vtxCount, const uint8_t* vtxData, uint32_t vtxBytes,
               const uint8_t* indices = nullptr, uint32_t indexCount = 0) noexcept;
bool try_draw_display_list(const void* data, uint32_t nbytes) noexcept;
void copy_tex(const void* dest, bool clear) noexcept;
void begin_offscreen(uint32_t width, uint32_t height) noexcept;
void end_offscreen() noexcept;
void evict_texture(uint32_t texObjId) noexcept;
void evict_copy_texture(const void* dest) noexcept;
void invalidate_textures() noexcept;
bool is_offscreen() noexcept;
void get_render_target_size(uint32_t& width, uint32_t& height) noexcept;

} // namespace aurora::gx::gles_direct
