#pragma once

#include "gpu.hpp"
#include "../internal.hpp"
#include "../window.hpp"

#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_surface.h>
#include <SDL3/SDL_video.h>
#ifdef WEBGPU_DAWN
#include <dawn/native/OpenGLBackend.h>
#endif

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

namespace aurora::webgpu::wayland_readback {
// Compatibility presentation for Dawn OpenGLES on Wayland (where SwapChainEGL
// only supports 32-bit X11 window handles).
// Primary path: zero-copy double-buffered EGLImage textures wrapped by Dawn
// and blitted on SDL's Wayland GLES swapchain.
// Fallback path: CPU readback + SDL_UpdateWindowSurface.
inline wgpu::Texture target;
inline wgpu::Buffer readback;
inline uint32_t width = 0, height = 0, pitch = 0;
inline std::mutex pendingMutex;
inline std::mutex eglPresentMutex;
struct Image {
  uint32_t width = 0, height = 0, pitch = 0;
  std::vector<uint8_t> pixels;
};
inline Image pending, display, write;
inline bool ready = false;
inline const Module Log{"aurora::wayland-readback"};

inline std::atomic<double> g_publishMsAcc = 0.0;
inline std::atomic<double> g_presentMsAcc = 0.0;
inline std::atomic<double> g_uploadMsAcc = 0.0;
inline std::atomic<double> g_upBufMsAcc = 0.0;
inline std::atomic<double> g_upTexMsAcc = 0.0;
inline std::atomic<double> g_encodeMsAcc = 0.0;
inline std::atomic<double> g_finishMsAcc = 0.0;
inline std::atomic<double> g_submitMsAcc = 0.0;
inline std::atomic<double> g_slotWaitMsAcc = 0.0;
inline std::atomic<double> g_mainFrameMsAcc = 0.0;
inline std::atomic<double> g_afterSubMsAcc = 0.0;
inline std::atomic<double> g_procEvMsAcc = 0.0;
inline std::atomic<uint32_t> g_publishCount = 0;
inline std::atomic<uint32_t> g_splitCountAcc = 0;
inline std::atomic<uint32_t> g_gxDrawCountAcc = 0;

// ---- Zero-copy EGLImage Wayland presentation ----
using GLuint = unsigned int;
using GLenum = unsigned int;
using GLint = int;
using GLsizei = int;
using GLbitfield = unsigned int;
using EGLDisplayT = void*;
using EGLContextT = void*;
using EGLImageKHRT = void*;
using EGLClientBufferT = void*;
using EGLintT = int32_t;
using GenericProc = void (*)();

inline constexpr GLenum kGL_TEXTURE_2D = 0x0DE1;
inline constexpr GLint kGL_RGBA8 = 0x8058;
inline constexpr GLenum kGL_RGBA = 0x1908;
inline constexpr GLenum kGL_UNSIGNED_BYTE = 0x1401;
inline constexpr GLenum kGL_TEXTURE_MIN_FILTER = 0x2801;
inline constexpr GLenum kGL_TEXTURE_MAG_FILTER = 0x2800;
inline constexpr GLenum kGL_TEXTURE_WRAP_S = 0x2802;
inline constexpr GLenum kGL_TEXTURE_WRAP_T = 0x2803;
inline constexpr GLint kGL_NEAREST = 0x2600;
inline constexpr GLint kGL_CLAMP_TO_EDGE = 0x812F;
inline constexpr GLenum kGL_READ_FRAMEBUFFER = 0x8CA8;
inline constexpr GLenum kGL_DRAW_FRAMEBUFFER = 0x8CA9;
inline constexpr GLenum kGL_FRAMEBUFFER = 0x8D40;
inline constexpr GLenum kGL_COLOR_ATTACHMENT0 = 0x8CE0;
inline constexpr GLbitfield kGL_COLOR_BUFFER_BIT = 0x00004000;
inline constexpr GLenum kEGL_GL_TEXTURE_2D_KHR = 0x30B1;

inline SDL_GLContext g_sdlGlCtx = nullptr;
inline EGLDisplayT g_eglDisplay = nullptr;
inline EGLContextT g_eglContext = nullptr;
inline bool g_eglZeroCopy = false;
inline uint32_t g_eglWidth = 0;
inline uint32_t g_eglHeight = 0;
inline uint32_t g_eglWriteIdx = 0;
inline int g_eglReadySlot = -1;

struct EglSlot {
  GLuint glTex = 0;
  GLuint glFbo = 0;
  EGLImageKHRT eglImg = nullptr;
  wgpu::Texture wgpuTex;
  wgpu::Future doneFuture{};
  bool inFlight = false;
};
inline std::array<EglSlot, 2> g_eglSlots{};

inline EGLContextT (*fnEglGetCurrentContext)() = nullptr;
inline GenericProc (*fnEglGetProcAddress)(const char*) = nullptr;
inline EGLImageKHRT (*fnEglCreateImageKHR)(EGLDisplayT, EGLContextT, GLenum, EGLClientBufferT, const EGLintT*) = nullptr;
inline unsigned int (*fnEglDestroyImageKHR)(EGLDisplayT, EGLImageKHRT) = nullptr;
inline void (*fnGlGenTextures)(GLsizei, GLuint*) = nullptr;
inline void (*fnGlDeleteTextures)(GLsizei, const GLuint*) = nullptr;
inline void (*fnGlBindTexture)(GLenum, GLuint) = nullptr;
inline void (*fnGlTexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*) = nullptr;
inline void (*fnGlTexParameteri)(GLenum, GLenum, GLint) = nullptr;
inline void (*fnGlGenFramebuffers)(GLsizei, GLuint*) = nullptr;
inline void (*fnGlDeleteFramebuffers)(GLsizei, const GLuint*) = nullptr;
inline void (*fnGlBindFramebuffer)(GLenum, GLuint) = nullptr;
inline void (*fnGlFramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint) = nullptr;
inline void (*fnGlBlitFramebuffer)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum) = nullptr;
inline void (*fnGlFinish)() = nullptr;

inline GenericProc dawn_get_proc(const char* name) {
  if (fnEglGetProcAddress) {
    if (auto p = fnEglGetProcAddress(name)) return p;
  }
  return reinterpret_cast<GenericProc>(SDL_GL_GetProcAddress(name));
}

inline bool init_egl_context(SDL_Window* win) {
  if (!win || !SDL_GetHintBoolean("AURORA_WAYLAND_EGL", true)) return false;
  if (g_sdlGlCtx) return true;
  g_sdlGlCtx = SDL_GL_CreateContext(win);
  if (!g_sdlGlCtx) {
    Log.warn("Wayland EGL: SDL_GL_CreateContext failed: {}", SDL_GetError());
    return false;
  }
  SDL_GL_SetSwapInterval(0);
  g_eglDisplay = SDL_EGL_GetCurrentDisplay();
  fnEglGetCurrentContext = reinterpret_cast<decltype(fnEglGetCurrentContext)>(SDL_EGL_GetProcAddress("eglGetCurrentContext"));
  fnEglGetProcAddress = reinterpret_cast<decltype(fnEglGetProcAddress)>(SDL_EGL_GetProcAddress("eglGetProcAddress"));
  fnEglCreateImageKHR = reinterpret_cast<decltype(fnEglCreateImageKHR)>(SDL_EGL_GetProcAddress("eglCreateImageKHR"));
  fnEglDestroyImageKHR = reinterpret_cast<decltype(fnEglDestroyImageKHR)>(SDL_EGL_GetProcAddress("eglDestroyImageKHR"));
  fnGlGenTextures = reinterpret_cast<decltype(fnGlGenTextures)>(SDL_GL_GetProcAddress("glGenTextures"));
  fnGlDeleteTextures = reinterpret_cast<decltype(fnGlDeleteTextures)>(SDL_GL_GetProcAddress("glDeleteTextures"));
  fnGlBindTexture = reinterpret_cast<decltype(fnGlBindTexture)>(SDL_GL_GetProcAddress("glBindTexture"));
  fnGlTexImage2D = reinterpret_cast<decltype(fnGlTexImage2D)>(SDL_GL_GetProcAddress("glTexImage2D"));
  fnGlTexParameteri = reinterpret_cast<decltype(fnGlTexParameteri)>(SDL_GL_GetProcAddress("glTexParameteri"));
  fnGlGenFramebuffers = reinterpret_cast<decltype(fnGlGenFramebuffers)>(SDL_GL_GetProcAddress("glGenFramebuffers"));
  fnGlDeleteFramebuffers = reinterpret_cast<decltype(fnGlDeleteFramebuffers)>(SDL_GL_GetProcAddress("glDeleteFramebuffers"));
  fnGlBindFramebuffer = reinterpret_cast<decltype(fnGlBindFramebuffer)>(SDL_GL_GetProcAddress("glBindFramebuffer"));
  fnGlFramebufferTexture2D = reinterpret_cast<decltype(fnGlFramebufferTexture2D)>(SDL_GL_GetProcAddress("glFramebufferTexture2D"));
  fnGlBlitFramebuffer = reinterpret_cast<decltype(fnGlBlitFramebuffer)>(SDL_GL_GetProcAddress("glBlitFramebuffer"));
  fnGlFinish = reinterpret_cast<decltype(fnGlFinish)>(SDL_GL_GetProcAddress("glFinish"));
  if (fnEglGetCurrentContext) {
    g_eglContext = fnEglGetCurrentContext();
  }
  SDL_GL_MakeCurrent(nullptr, nullptr);
  const bool ok = g_eglDisplay && g_eglContext && fnEglCreateImageKHR && fnEglDestroyImageKHR &&
                  fnGlGenTextures && fnGlDeleteTextures && fnGlBindTexture && fnGlTexImage2D &&
                  fnGlTexParameteri && fnGlGenFramebuffers && fnGlDeleteFramebuffers &&
                  fnGlBindFramebuffer && fnGlFramebufferTexture2D && fnGlBlitFramebuffer && fnGlFinish;
  if (!ok) {
    Log.warn("Wayland EGL: missing EGLImage/GL entry points, falling back to readback");
    SDL_GL_DestroyContext(g_sdlGlCtx);
    g_sdlGlCtx = nullptr;
    g_eglDisplay = nullptr;
    g_eglContext = nullptr;
    return false;
  }
  Log.info("Wayland EGL: initialized shared EGLDisplay={} for zero-copy presentation", g_eglDisplay);
  return true;
}

inline void destroy_egl_slots_locked() {
  for (auto& s : g_eglSlots) {
    if (s.inFlight && g_instance) {
      g_instance.WaitAny(s.doneFuture, UINT64_MAX);
      s.inFlight = false;
    }
    s.wgpuTex = {};
  }
  // EGLImages do not require a current context to destroy. Drop them even if
  // the window/context can no longer be made current.
  for (auto& s : g_eglSlots) {
    if (s.eglImg && fnEglDestroyImageKHR) {
      fnEglDestroyImageKHR(g_eglDisplay, s.eglImg);
      s.eglImg = nullptr;
    }
  }
  auto* win = window::get_sdl_window();
  if (win && g_sdlGlCtx && SDL_GL_MakeCurrent(win, g_sdlGlCtx)) {
    for (auto& s : g_eglSlots) {
      if (s.glFbo && fnGlDeleteFramebuffers) {
        fnGlDeleteFramebuffers(1, &s.glFbo);
        s.glFbo = 0;
      }
      if (s.glTex && fnGlDeleteTextures) {
        fnGlDeleteTextures(1, &s.glTex);
        s.glTex = 0;
      }
    }
    fnGlFinish();
    SDL_GL_MakeCurrent(nullptr, nullptr);
  } else {
    // Context destruction will reclaim the GL objects; never reuse their names.
    for (auto& s : g_eglSlots) {
      s.glFbo = 0;
      s.glTex = 0;
    }
  }
  g_eglWidth = 0;
  g_eglHeight = 0;
  g_eglWriteIdx = 0;
  {
    std::lock_guard lock{pendingMutex};
    g_eglReadySlot = -1;
    ready = false;
  }
}

inline bool resize_egl_targets(uint32_t w, uint32_t h) {
#ifdef WEBGPU_DAWN
  if (!g_sdlGlCtx || !g_device || w == 0 || h == 0) return false;
  std::lock_guard presLock{eglPresentMutex};
  if (g_eglZeroCopy && g_eglWidth == w && g_eglHeight == h) return true;
  destroy_egl_slots_locked();

  auto* win = window::get_sdl_window();
  if (!win || !SDL_GL_MakeCurrent(win, g_sdlGlCtx)) {
    Log.warn("Wayland EGL: MakeCurrent failed in resize_egl_targets: {}", SDL_GetError());
    g_eglZeroCopy = false;
    return false;
  }

  bool createdAll = true;
  for (auto& s : g_eglSlots) {
    fnGlGenTextures(1, &s.glTex);
    fnGlBindTexture(kGL_TEXTURE_2D, s.glTex);
    fnGlTexParameteri(kGL_TEXTURE_2D, kGL_TEXTURE_MIN_FILTER, kGL_NEAREST);
    fnGlTexParameteri(kGL_TEXTURE_2D, kGL_TEXTURE_MAG_FILTER, kGL_NEAREST);
    fnGlTexParameteri(kGL_TEXTURE_2D, kGL_TEXTURE_WRAP_S, kGL_CLAMP_TO_EDGE);
    fnGlTexParameteri(kGL_TEXTURE_2D, kGL_TEXTURE_WRAP_T, kGL_CLAMP_TO_EDGE);
    fnGlTexImage2D(kGL_TEXTURE_2D, 0, kGL_RGBA8, static_cast<GLsizei>(w), static_cast<GLsizei>(h), 0, kGL_RGBA,
                   kGL_UNSIGNED_BYTE, nullptr);
    fnGlGenFramebuffers(1, &s.glFbo);
    fnGlBindFramebuffer(kGL_FRAMEBUFFER, s.glFbo);
    fnGlFramebufferTexture2D(kGL_FRAMEBUFFER, kGL_COLOR_ATTACHMENT0, kGL_TEXTURE_2D, s.glTex, 0);
    s.eglImg = fnEglCreateImageKHR(g_eglDisplay, g_eglContext, kEGL_GL_TEXTURE_2D_KHR,
                                   reinterpret_cast<EGLClientBufferT>(static_cast<uintptr_t>(s.glTex)), nullptr);
    if (!s.eglImg) {
      Log.warn("Wayland EGL: eglCreateImageKHR failed for {}x{}", w, h);
      createdAll = false;
      break;
    }
  }
  fnGlBindFramebuffer(kGL_FRAMEBUFFER, 0);
  fnGlBindTexture(kGL_TEXTURE_2D, 0);
  fnGlFinish();
  SDL_GL_MakeCurrent(nullptr, nullptr);

  if (!createdAll) {
    destroy_egl_slots_locked();
    g_eglZeroCopy = false;
    return false;
  }

  for (auto& s : g_eglSlots) {
    WGPUTextureDescriptor td{};
    td.label = {"Wayland EGL target", WGPU_STRLEN};
    td.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc;
    td.dimension = WGPUTextureDimension_2D;
    td.size = {w, h, 1};
    td.format = WGPUTextureFormat_RGBA8Unorm;
    td.mipLevelCount = 1;
    td.sampleCount = 1;
    dawn::native::opengl::ExternalImageDescriptorEGLImage extDesc{};
    extDesc.cTextureDescriptor = &td;
    extDesc.isInitialized = true;
    extDesc.image = s.eglImg;
    WGPUTexture raw = dawn::native::opengl::WrapExternalEGLImage(g_device.Get(), &extDesc);
    if (!raw) {
      Log.warn("Wayland EGL: WrapExternalEGLImage failed for {}x{}", w, h);
      createdAll = false;
      break;
    }
    s.wgpuTex = wgpu::Texture::Acquire(raw);
  }

  if (!createdAll) {
    destroy_egl_slots_locked();
    g_eglZeroCopy = false;
    return false;
  }
  g_eglWidth = w;
  g_eglHeight = h;
  g_eglZeroCopy = true;
  Log.info("Wayland EGL: zero-copy EGLImage swapchain active ({}x{})", w, h);
  return true;
#else
  (void)w;
  (void)h;
  return false;
#endif
}

inline wgpu::Texture acquire(uint32_t w, uint32_t h) {
  if (w == 0 || h == 0) return {};
  if (g_eglZeroCopy) {
    if (w != g_eglWidth || h != g_eglHeight) return {};
    return g_eglSlots[g_eglWriteIdx].wgpuTex;
  }
  if (target && w == width && h == height) return target;
  width = w;
  height = h;
  pitch = AURORA_ALIGN(w * 4, 256);
  const wgpu::TextureDescriptor descriptor{
      .label = "Wayland readback target",
      .usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::CopySrc,
      .dimension = wgpu::TextureDimension::e2D,
      .size = {w, h, 1},
      .format = wgpu::TextureFormat::RGBA8Unorm,
  };
  const wgpu::BufferDescriptor bufferDescriptor{
      .label = "Wayland present readback",
      .usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::MapRead,
      .size = uint64_t{pitch} * h,
  };
  target = g_device.CreateTexture(&descriptor);
  readback = g_device.CreateBuffer(&bufferDescriptor);
  return target;
}

inline bool skip_copy() {
  static const bool skip = SDL_GetHintBoolean("AURORA_WAYLAND_SKIP_READBACK", false);
  return skip;
}

inline void copy_to_buffer(const wgpu::CommandEncoder& encoder) {
  if (g_eglZeroCopy || skip_copy()) return;
  const wgpu::TexelCopyTextureInfo src{.texture = target};
  const wgpu::TexelCopyBufferInfo dst{.layout = {.bytesPerRow = pitch}, .buffer = readback};
  const wgpu::Extent3D size{width, height, 1};
  encoder.CopyTextureToBuffer(&src, &dst, &size);
}

inline void publish() {
  if (!g_eglZeroCopy && skip_copy()) return;
  const auto t0 = std::chrono::steady_clock::now();
  if (g_eglZeroCopy) {
    const uint32_t curIdx = g_eglWriteIdx;
    wgpu::QueueWorkDoneStatus result = wgpu::QueueWorkDoneStatus::CallbackCancelled;
    auto future = g_queue.OnSubmittedWorkDone(
        wgpu::CallbackMode::WaitAnyOnly, [&](wgpu::QueueWorkDoneStatus status, wgpu::StringView) { result = status; });
    if (g_instance.WaitAny(future, UINT64_MAX) != wgpu::WaitStatus::Success) {
      Log.fatal("Wayland EGL: failed to wait for rendering");
      return;
    }
    if (result != wgpu::QueueWorkDoneStatus::Success) {
      Log.warn("Wayland EGL: rendering did not complete successfully");
      return;
    }
    {
      std::lock_guard lock{pendingMutex};
      g_eglReadySlot = static_cast<int>(curIdx);
      ready = true;
    }
    g_eglWriteIdx = curIdx ^ 1u;
    const auto t1 = std::chrono::steady_clock::now();
    g_publishMsAcc += std::chrono::duration<double, std::milli>(t1 - t0).count();
    g_publishCount++;
    return;
  }
  const auto size = uint64_t{pitch} * height;
  wgpu::MapAsyncStatus result = wgpu::MapAsyncStatus::CallbackCancelled;
  const auto future = readback.MapAsync(wgpu::MapMode::Read, 0, size, wgpu::CallbackMode::WaitAnyOnly,
                                        [&](wgpu::MapAsyncStatus status, wgpu::StringView) { result = status; });
  if (g_instance.WaitAny(future, UINT64_MAX) != wgpu::WaitStatus::Success) {
    Log.fatal("Could not wait for the Wayland presentation frame");
  }
  if (result != wgpu::MapAsyncStatus::Success) {
    Log.warn("Could not map the Wayland presentation frame");
    return;
  }
  write.width = width;
  write.height = height;
  write.pitch = pitch;
  write.pixels.resize(size);
  const auto* mapped = readback.GetConstMappedRange(0, size);
  if (!mapped) {
    Log.warn("Could not access the mapped Wayland presentation frame");
    readback.Unmap();
    return;
  }
  std::memcpy(write.pixels.data(), mapped, size);
  readback.Unmap();
  const auto t1 = std::chrono::steady_clock::now();
  g_publishMsAcc += std::chrono::duration<double, std::milli>(t1 - t0).count();
  g_publishCount++;
  std::lock_guard lock{pendingMutex};
  std::swap(write, pending);
  ready = true;
}

inline bool present() {
  // Same lock order as resize and publish; also prevents slot reuse while blitting.
  std::lock_guard presLock{eglPresentMutex};
  int slotToPresent = -1;
  {
    std::lock_guard lock{pendingMutex};
    if (!ready) return false;
    if (g_eglZeroCopy) {
      slotToPresent = g_eglReadySlot;
      g_eglReadySlot = -1;
    } else {
      std::swap(display, pending);
    }
    ready = false;
  }
  const auto t0 = std::chrono::steady_clock::now();
  auto* sdlWindow = window::get_sdl_window();
  if (!sdlWindow || !window::is_presentable()) return false;
  bool ok = false;
  uint32_t outW = display.width;
  uint32_t outH = display.height;
  if (g_eglZeroCopy) {
    if (slotToPresent < 0) return false;
    if (!g_eglZeroCopy || !g_sdlGlCtx || g_eglSlots[slotToPresent].glFbo == 0) return false;
    if (!SDL_GL_MakeCurrent(sdlWindow, g_sdlGlCtx)) return false;
    static const bool noFlip = SDL_GetHintBoolean("AURORA_EGL_NOFLIP", false);
    int winW = static_cast<int>(g_eglWidth);
    int winH = static_cast<int>(g_eglHeight);
    SDL_GetWindowSizeInPixels(sdlWindow, &winW, &winH);
    fnGlBindFramebuffer(kGL_READ_FRAMEBUFFER, g_eglSlots[slotToPresent].glFbo);
    fnGlBindFramebuffer(kGL_DRAW_FRAMEBUFFER, 0);
    if (noFlip) {
      fnGlBlitFramebuffer(0, 0, static_cast<GLint>(g_eglWidth), static_cast<GLint>(g_eglHeight),
                          0, 0, winW, winH, kGL_COLOR_BUFFER_BIT, kGL_NEAREST);
    } else {
      fnGlBlitFramebuffer(0, 0, static_cast<GLint>(g_eglWidth), static_cast<GLint>(g_eglHeight),
                          0, winH, winW, 0, kGL_COLOR_BUFFER_BIT, kGL_NEAREST);
    }
    fnGlBindFramebuffer(kGL_FRAMEBUFFER, 0);
    ok = SDL_GL_SwapWindow(sdlWindow);
    // The next Dawn submission may overwrite this image in another context.
    fnGlFinish();
    SDL_GL_MakeCurrent(nullptr, nullptr);
    outW = g_eglWidth;
    outH = g_eglHeight;
  } else {
    struct ReleaseContext {
      ~ReleaseContext() {
        if (SDL_GL_GetCurrentContext()) SDL_GL_MakeCurrent(nullptr, nullptr);
      }
    } release;
    auto* windowSurface = SDL_GetWindowSurface(sdlWindow);
    if (!windowSurface) {
      Log.warn("Could not get Wayland window surface: {}", SDL_GetError());
      return false;
    }
    auto* source = SDL_CreateSurfaceFrom(display.width, display.height, SDL_PIXELFORMAT_RGBA32,
                                         display.pixels.data(), display.pitch);
    if (!source) return false;
    SDL_SetSurfaceBlendMode(source, SDL_BLENDMODE_NONE);
    const bool copied = SDL_BlitSurfaceScaled(source, nullptr, windowSurface, nullptr, SDL_SCALEMODE_NEAREST);
    SDL_DestroySurface(source);
    ok = copied && SDL_UpdateWindowSurface(sdlWindow);
  }
  const auto t1 = std::chrono::steady_clock::now();
  g_presentMsAcc += std::chrono::duration<double, std::milli>(t1 - t0).count();
  if (ok && SDL_GetHintBoolean("AURORA_LOG_FPS", false)) {
    static uint32_t fpsFrames = 0;
    static auto fpsStart = std::chrono::steady_clock::now();
    fpsFrames++;
    const auto now = std::chrono::steady_clock::now();
    const double secs = std::chrono::duration<double>(now - fpsStart).count();
    if (secs >= 5.0) {
      const double pubMs = g_publishCount ? (g_publishMsAcc / g_publishCount) : 0.0;
      const double upMs = g_publishCount ? (g_uploadMsAcc / g_publishCount) : 0.0;
      const double upBufMs = g_publishCount ? (g_upBufMsAcc / g_publishCount) : 0.0;
      const double upTexMs = g_publishCount ? (g_upTexMsAcc / g_publishCount) : 0.0;
      const double encMs = g_publishCount ? (g_encodeMsAcc / g_publishCount) : 0.0;
      const double finMs = g_publishCount ? (g_finishMsAcc / g_publishCount) : 0.0;
      const double subMs = g_publishCount ? (g_submitMsAcc / g_publishCount) : 0.0;
      const double waitMs = g_publishCount ? (g_slotWaitMsAcc / g_publishCount) : 0.0;
      const double mainMs = g_publishCount ? (g_mainFrameMsAcc / g_publishCount) : 0.0;
      const double asMs = g_publishCount ? (g_afterSubMsAcc / g_publishCount) : 0.0;
      const double peMs = g_publishCount ? (g_procEvMsAcc / g_publishCount) : 0.0;
      const double presMs = fpsFrames ? (g_presentMsAcc / fpsFrames) : 0.0;
      Log.info("FPS: {:.1f} ({}f/{:.1f}s {}x{} {}) main={:.1f} wait={:.1f} enc={:.1f} up={:.1f}(b={:.1f},t={:.1f}) fin={:.1f} sub={:.1f} pub={:.1f} as={:.1f} pe={:.1f} pres={:.1f} draws={:.0f} wa={:.0f}",
               fpsFrames / secs, fpsFrames, secs, outW, outH, g_eglZeroCopy ? "egl" : "rb", mainMs, waitMs, encMs,
               upMs, upBufMs, upTexMs, finMs, subMs, pubMs, asMs, peMs, presMs,
               fpsFrames ? double(g_gxDrawCountAcc) / fpsFrames : 0.0,
               fpsFrames ? double(g_splitCountAcc) / fpsFrames : 0.0);
      fpsFrames = 0;
      g_publishMsAcc = 0.0;
      g_presentMsAcc = 0.0;
      g_uploadMsAcc = 0.0;
      g_upBufMsAcc = 0.0;
      g_upTexMsAcc = 0.0;
      g_encodeMsAcc = 0.0;
      g_finishMsAcc = 0.0;
      g_submitMsAcc = 0.0;
      g_slotWaitMsAcc = 0.0;
      g_mainFrameMsAcc = 0.0;
      g_afterSubMsAcc = 0.0;
      g_procEvMsAcc = 0.0;
      g_publishCount = 0;
      g_splitCountAcc = 0;
      g_gxDrawCountAcc = 0;
      fpsStart = now;
    }
  }
  return ok;
}

inline void shutdown() {
  {
    std::lock_guard presLock{eglPresentMutex};
    destroy_egl_slots_locked();
    if (g_sdlGlCtx) {
      SDL_GL_DestroyContext(g_sdlGlCtx);
      g_sdlGlCtx = nullptr;
    }
    g_eglDisplay = nullptr;
    g_eglContext = nullptr;
    g_eglZeroCopy = false;
    target = {};
    readback = {};
    std::lock_guard lock{pendingMutex};
    pending = {};
    write = {};
    display = {};
    ready = false;
  }
}
} // namespace aurora::webgpu::wayland_readback
