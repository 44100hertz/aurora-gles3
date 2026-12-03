#include <aurora/aurora.h>
#include <aurora/time.hpp>

#ifdef AURORA_ENABLE_GX
#include "gfx/resources.hpp"
#include "gfx/frame.hpp"
#include "gfx/recording.hpp"
#include "gfx/render_worker.hpp"
#include "gx/command_processor.hpp"
#include "gx/fifo.hpp"
#include "gx/gx.hpp"
#include "gx/gx_gles_direct.hpp"
#include "gx/texture.hpp"
#include "imgui.hpp"
#include "webgpu/gpu.hpp"
#include "webgpu/gpu_prof.hpp"
#include "webgpu/wayland_readback.hpp"
#include <webgpu/webgpu_cpp.h>
#include <imgui.h>
#endif

#ifdef AURORA_ENABLE_RMLUI
#include "rmlui.hpp"
#endif

#include "input.hpp"
#include "internal.hpp"
#include "thread.hpp"
#include "window.hpp"

#include <SDL3/SDL_filesystem.h>
#include <magic_enum.hpp>
#include <fstream>
#include <string>
#include <utility>

#include "system_info.hpp"
#include "tracy/Tracy.hpp"

namespace aurora {
AuroraConfig g_config;
uint32_t g_sdlCustomEventsStart;
char g_gameName[4];

namespace {
constexpr Module Log{"aurora"};

#ifdef AURORA_ENABLE_GX
// GPU
using webgpu::g_device;
using webgpu::g_queue;
using webgpu::g_surface;
std::string screenshotPath;

uint32_t clamp_scissor_coord(double value, uint32_t maximum) noexcept {
  if (!std::isfinite(value)) {
    return 0;
  }
  return static_cast<uint32_t>(std::clamp(value, 0.0, static_cast<double>(maximum)));
}

void set_present_viewport(const wgpu::RenderPassEncoder& pass, const gfx::Viewport& viewport, uint32_t surfaceWidth,
                          uint32_t surfaceHeight) noexcept {
  pass.SetViewport(viewport.left, viewport.top, viewport.width, viewport.height, viewport.znear, viewport.zfar);
  const auto scissorX = clamp_scissor_coord(std::floor(viewport.left), surfaceWidth);
  const auto scissorY = clamp_scissor_coord(std::floor(viewport.top), surfaceHeight);
  const auto scissorRight = clamp_scissor_coord(std::ceil(viewport.left + viewport.width), surfaceWidth);
  const auto scissorBottom = clamp_scissor_coord(std::ceil(viewport.top + viewport.height), surfaceHeight);
  pass.SetScissorRect(scissorX, scissorY, scissorRight - scissorX, scissorBottom - scissorY);
}
#endif

#ifdef AURORA_ENABLE_GX
constexpr std::array PreferredBackendOrder{
#ifdef ENABLE_BACKEND_WEBGPU
    BACKEND_WEBGPU,
#endif
#ifdef DAWN_ENABLE_BACKEND_D3D12
    BACKEND_D3D12,
#endif
#ifdef DAWN_ENABLE_BACKEND_METAL
    BACKEND_METAL,
#endif
#ifdef DAWN_ENABLE_BACKEND_VULKAN
    BACKEND_VULKAN,
#endif
#ifdef DAWN_ENABLE_BACKEND_D3D11
    BACKEND_D3D11,
#endif
// #ifdef DAWN_ENABLE_BACKEND_DESKTOP_GL
//     BACKEND_OPENGL,
// #endif
#ifdef DAWN_ENABLE_BACKEND_OPENGLES
    BACKEND_OPENGLES,
#endif
#ifdef DAWN_ENABLE_BACKEND_NULL
    BACKEND_NULL,
#endif
};
#else
constexpr std::array<AuroraBackend, 0> PreferredBackendOrder{};
#endif

bool g_initialFrame = false;

AuroraInfo initialize(int argc, char* argv[], const AuroraConfig& config) noexcept {
  g_config = config;
  Log.info("Aurora initializing");
  log_system_information();
  if (g_config.appName == nullptr) {
    g_config.appName = "Aurora";
  } else {
    g_config.appName = strdup(g_config.appName);
  }
  if (g_config.userPath == nullptr) {
    g_config.userPath = SDL_GetPrefPath(nullptr, g_config.appName);
  } else {
    g_config.userPath = strdup(g_config.userPath);
  }
  if (g_config.cachePath == nullptr) {
    g_config.cachePath = SDL_GetPrefPath(nullptr, g_config.appName);
  } else {
    g_config.cachePath = strdup(g_config.cachePath);
  }
  if (g_config.resourcesPath == nullptr) {
    g_config.resourcesPath = SDL_GetBasePath();
  } else {
    g_config.resourcesPath = strdup(g_config.resourcesPath);
  }
  if (g_config.msaa == 0) {
    g_config.msaa = 1;
  }
  if (g_config.maxTextureAnisotropy == 0) {
    g_config.maxTextureAnisotropy = 16;
  }
  AURORA_ASSERT(window::initialize(), "Error initializing window");

  g_sdlCustomEventsStart = SDL_RegisterEvents(2);
  AURORA_ASSERT(g_sdlCustomEventsStart != static_cast<uint32_t>(-1), "Failed to allocate user events: {}", SDL_GetError());
  AURORA_ASSERT(window::initialize_event_watch(), "Error initializing SDL event watch");

#ifdef AURORA_ENABLE_GX
  AuroraBackend selectedBackend = config.desiredBackend;
  bool windowCreated = false;
  if (gx::gles_direct::enabled()) {
    selectedBackend = BACKEND_OPENGLES;
    if (window::create_window(BACKEND_OPENGLES) && gx::gles_direct::initialize(window::get_sdl_window())) {
      windowCreated = true;
    } else {
      window::destroy_window();
      AURORA_ASSERT(false, "Failed to initialize direct GX GLES");
    }
  }
  if (!windowCreated && selectedBackend != BACKEND_AUTO && window::create_window(selectedBackend)) {
    if (webgpu::initialize(selectedBackend, config.allowCpuAdapter)) {
      windowCreated = true;
    } else {
      webgpu::wayland_readback::shutdown();
      window::destroy_window();
    }
  }

  if (!windowCreated) {
    for (const auto backendType : PreferredBackendOrder) {
      selectedBackend = backendType;
      if (!window::create_window(selectedBackend)) {
        continue;
      }
      if (webgpu::initialize(selectedBackend, config.allowCpuAdapter)) {
        windowCreated = true;
        break;
      } else {
        webgpu::wayland_readback::shutdown();
        window::destroy_window();
      }
    }
  }

  AURORA_ASSERT(windowCreated, "Error creating window: {}", SDL_GetError());

  // Initialize SDL_Renderer for ImGui when we can't use a Dawn backend
  if (!gx::gles_direct::enabled() && webgpu::g_backendType == wgpu::BackendType::Null) {
    AURORA_ASSERT(window::create_renderer(), "Failed to initialize SDL renderer: {}", SDL_GetError());
  }
#else
  AuroraBackend selectedBackend = BACKEND_NULL;
  AURORA_ASSERT(window::create_window(BACKEND_NULL), "Error creating window: {}", SDL_GetError());
  AURORA_ASSERT(window::create_renderer(), "Failed to initialize SDL renderer: {}", SDL_GetError());
#endif

  window::show_window();
  thread::set_current({
      .name = "Main thread",
      .affinity = thread::Affinity::SharedCache,
  });

#ifdef AURORA_ENABLE_GX
  if (gx::gles_direct::enabled()) {
    gx::fifo::init();
    imgui::create_context();
    const auto size = window::get_window_size();
    gx::gles_direct::resize(size.fb_width, size.fb_height);
    Log.info("Direct GX->GLES 3.2 framebuffer {}x{} scale {}", size.fb_width, size.fb_height, size.scale);
    g_initialFrame = true;
    g_config.desiredBackend = selectedBackend;
    return {
        .backend = selectedBackend,
        .userPath = g_config.userPath,
        .cachePath = g_config.cachePath,
        .window = window::get_sdl_window(),
        .windowSize = size,
    };
  }
  gfx::initialize();
  gx::fifo::init();
  imgui::create_context();
#endif
  const auto size = window::get_window_size();
  Log.info("Using framebuffer size {}x{} scale {}", size.fb_width, size.fb_height, size.scale);
#ifdef AURORA_ENABLE_GX
  if (g_config.imGuiInitCallback != nullptr) {
    g_config.imGuiInitCallback(&size);
  }
  imgui::initialize();
#endif

#ifdef AURORA_ENABLE_RMLUI
  rmlui::initialize(size);
#endif

  g_initialFrame = true;
  g_config.desiredBackend = selectedBackend;
  return {
      .backend = selectedBackend,
      .userPath = g_config.userPath,
      .cachePath = g_config.cachePath,
      .window = window::get_sdl_window(),
      .windowSize = size,
  };
}

void shutdown() noexcept {
#ifdef AURORA_ENABLE_GX
  gx::fifo::shutdown();
  if (gx::gles_direct::enabled()) {
    gx::gles_direct::shutdown();
    ImGui::DestroyContext();
    input::shutdown();
    window::shutdown();
    return;
  }
  gfx::render_worker::synchronize();
#ifdef AURORA_ENABLE_RMLUI
  rmlui::shutdown();
#endif
  imgui::shutdown();
  gfx::shutdown();
  webgpu::wayland_readback::shutdown();
  webgpu::shutdown();
#endif
  input::shutdown();
  window::shutdown();
}

const AuroraEvent* update() noexcept {
  ZoneScoped;
  if (g_initialFrame) {
    g_initialFrame = false;
    input::initialize();
  }
#ifdef AURORA_ENABLE_GX
  if (gx::gles_direct::enabled()) {
    return window::poll_events();
  }
  gx::update();
  if (webgpu::g_waylandReadbackPresent && webgpu::wayland_readback::present()) {
    gfx::after_present();
  }
#endif
  return window::poll_events();
}

bool begin_frame() noexcept {
  ZoneScoped;
#ifdef AURORA_ENABLE_GX
  if (gx::gles_direct::enabled()) {
    if (!window::is_presentable() || window::is_paused()) {
      return false;
    }
    gx::gles_direct::begin_frame();
    gx::fifo::begin_frame();
    return true;
  }
  {
    if (!window::is_presentable()) {
      webgpu::release_surface();
      return false;
    }
    if (window::is_paused()) {
      return false;
    }
    if (!g_surface) {
      webgpu::refresh_surface(true);
      if (!g_surface) {
        return false;
      }
    }
  }

  imgui::new_frame(window::get_window_size());
  if (!gfx::begin_frame()) {
    return false;
  }
  gx::fifo::begin_frame();
#endif
  return true;
}

void end_frame() noexcept {
  ZoneScoped;
#ifdef AURORA_ENABLE_GX
  if (gx::gles_direct::enabled()) {
    gx::fifo::drain();
    gx::fifo::end_frame();
    gx::gles_direct::end_frame();
    gfx::after_present();
    return;
  }
  gx::fifo::drain();
  gx::fifo::end_frame();
  gx::texture::end_frame();
  gfx::finish();
  auto imguiDrawData = imgui::freeze();

  const size_t presentSlot = gfx::detail::current_frame_slot();
  const auto& presentSource = webgpu::g_graphicsConfig.msaaSamples > 1
                                  ? webgpu::present_source() : webgpu::efb_color_for_slot(presentSlot);
  const auto viewport = webgpu::calculate_present_viewport(webgpu::g_graphicsConfig.surfaceConfiguration.width,
                                                           webgpu::g_graphicsConfig.surfaceConfiguration.height,
                                                           presentSource.size.width, presentSource.size.height);

  wgpu::BindGroup rmlBindGroup;
  bool rmlOverlay = false;
#if AURORA_ENABLE_RMLUI
  if (rmlui::is_initialized()) {
    auto rmlFrame = rmlui::record_frame(viewport);
    rmlBindGroup = std::move(rmlFrame.bindGroup);
    rmlOverlay = rmlFrame.overlay;
  }
#endif

  auto capturePath = std::exchange(screenshotPath, {});
  gfx::end_frame([presentSlot, capturePath = std::move(capturePath), rmlBindGroup = std::move(rmlBindGroup), rmlOverlay, viewport,
                  imguiDrawData = std::move(imguiDrawData)](
                     wgpu::CommandEncoder& encoder, std::vector<gfx::AfterSubmitCallback> afterSubmitCallbacks) {
    const auto finT0 = std::chrono::steady_clock::now();
    // Keep the SDL blit out of the entire acquire/submit/completion interval.
    std::unique_lock<std::mutex> presentLock{webgpu::wayland_readback::eglPresentMutex, std::defer_lock};
    if (webgpu::g_waylandReadbackPresent) presentLock.lock();
    wgpu::Texture currentTexture;
    wgpu::TextureView currentView;
    auto surfaceStatus = wgpu::SurfaceGetCurrentTextureStatus::Error;
    {
      window::SurfaceLock surfaceLock;
      if (window::is_presentable() && g_surface) {
        ZoneScopedN("Acquire texture");
        if (webgpu::g_waylandReadbackPresent) {
          const auto& config = webgpu::g_graphicsConfig.surfaceConfiguration;
          currentTexture = webgpu::wayland_readback::acquire(config.width, config.height);
        } else {
          wgpu::SurfaceTexture surfaceTexture;
          g_surface.GetCurrentTexture(&surfaceTexture);
          surfaceStatus = surfaceTexture.status;
          if (surfaceStatus == wgpu::SurfaceGetCurrentTextureStatus::SuccessOptimal) {
            currentTexture = std::move(surfaceTexture.texture);
          }
        }
        if (currentTexture) currentView = currentTexture.CreateView();
      }
    }

    wgpu::Buffer captureBuffer;
    uint32_t captureWidth = 0, captureHeight = 0, capturePitch = 0;
    bool captureBgra = false;
    if (!capturePath.empty()) {
      const auto& source = webgpu::g_graphicsConfig.msaaSamples > 1
                               ? webgpu::present_source() : webgpu::efb_color_for_slot(presentSlot);
      captureWidth = source.size.width;
      captureHeight = source.size.height;
      capturePitch = (captureWidth * 4 + 255) & ~255u;
      captureBgra = source.format == wgpu::TextureFormat::BGRA8Unorm;
      const wgpu::BufferDescriptor desc{.label = "Screenshot readback",
          .usage = wgpu::BufferUsage::MapRead | wgpu::BufferUsage::CopyDst,
          .size = uint64_t{capturePitch} * captureHeight};
      captureBuffer = g_device.CreateBuffer(&desc);
      const wgpu::TexelCopyTextureInfo src{.texture = source.texture};
      const wgpu::TexelCopyBufferInfo dst{.layout = {.bytesPerRow = capturePitch}, .buffer = captureBuffer};
      const wgpu::Extent3D size{captureWidth, captureHeight, 1};
      encoder.CopyTextureToBuffer(&src, &dst, &size);
    }
    const bool canPresent = currentTexture && currentView;
    if (canPresent) {
      wgpu::BindGroup presentBindGroup;
      if (rmlBindGroup && !rmlOverlay) {
        presentBindGroup = rmlBindGroup;
      } else {
        const auto& slotSource = webgpu::g_graphicsConfig.msaaSamples > 1
                                     ? webgpu::present_source() : webgpu::efb_color_for_slot(presentSlot);
        const auto& resampledSource = webgpu::resample_present_source(encoder, viewport, &slotSource);
        if (&resampledSource == &slotSource) {
          presentBindGroup = webgpu::copy_bind_group_for_slot(presentSlot);
        } else {
          presentBindGroup = webgpu::create_copy_bind_group(resampledSource);
        }
      }
      {
        const std::array attachments{
            wgpu::RenderPassColorAttachment{
                .view = currentView,
                .loadOp = wgpu::LoadOp::Clear,
                .storeOp = wgpu::StoreOp::Store,
            },
        };
        const wgpu::RenderPassDescriptor renderPassDescriptor{
            .label = "EFB copy render pass",
            .colorAttachmentCount = attachments.size(),
            .colorAttachments = attachments.data(),
            .timestampWrites = webgpu::gpu_prof::pass_writes("Present blit"),
        };
        const auto pass = encoder.BeginRenderPass(&renderPassDescriptor);
        // Copy EFB -> XFB (swapchain)
        pass.SetPipeline(webgpu::g_CopyPipeline);
        pass.SetBindGroup(0, presentBindGroup, 0, nullptr);
        set_present_viewport(pass, viewport, webgpu::g_graphicsConfig.surfaceConfiguration.width,
                             webgpu::g_graphicsConfig.surfaceConfiguration.height);

        pass.Draw(3);
        if (rmlBindGroup && rmlOverlay) {
          pass.SetPipeline(webgpu::g_CopyPremultipliedAlphaPipeline);
          pass.SetBindGroup(0, rmlBindGroup, 0, nullptr);
          pass.Draw(3);
        }
        pass.End();
      }
      if (imguiDrawData) {
        const std::array attachments{
            wgpu::RenderPassColorAttachment{
                .view = currentView,
                .loadOp = wgpu::LoadOp::Load,
                .storeOp = wgpu::StoreOp::Store,
            },
        };
        const wgpu::RenderPassDescriptor renderPassDescriptor{
            .label = "ImGui render pass",
            .colorAttachmentCount = attachments.size(),
            .colorAttachments = attachments.data(),
            .timestampWrites = webgpu::gpu_prof::pass_writes("ImGui"),
        };
        const auto pass = encoder.BeginRenderPass(&renderPassDescriptor);
        pass.SetViewport(0.f, 0.f, static_cast<float>(webgpu::g_graphicsConfig.surfaceConfiguration.width),
                         static_cast<float>(webgpu::g_graphicsConfig.surfaceConfiguration.height), 0.f, 1.f);
        imgui::render(pass, imguiDrawData);
        pass.End();
      }
      if (webgpu::g_waylandReadbackPresent) {
        webgpu::wayland_readback::copy_to_buffer(encoder);
      }
    } else {
      Log.info("Skipping present; window not presentable");
    }
    webgpu::gpu_prof::frame_end(encoder);
    const wgpu::CommandBufferDescriptor cmdBufDescriptor{.label = "Redraw command buffer"};
    const auto buffer = encoder.Finish(&cmdBufDescriptor);
    const auto finT1 = std::chrono::steady_clock::now();
    webgpu::wayland_readback::g_finishMsAcc += std::chrono::duration<double, std::milli>(finT1 - finT0).count();
    {
      ZoneScopedN("Queue Submit");
      const auto st0 = std::chrono::steady_clock::now();
      g_queue.Submit(1, &buffer);
      const auto st1 = std::chrono::steady_clock::now();
      webgpu::wayland_readback::g_submitMsAcc += std::chrono::duration<double, std::milli>(st1 - st0).count();
    }
    if (captureBuffer) {
      const auto size = uint64_t{capturePitch} * captureHeight;
      wgpu::MapAsyncStatus result = wgpu::MapAsyncStatus::CallbackCancelled;
      const auto future = captureBuffer.MapAsync(wgpu::MapMode::Read, 0, size, wgpu::CallbackMode::WaitAnyOnly,
          [&](wgpu::MapAsyncStatus status, wgpu::StringView) { result = status; });
      const auto waited = webgpu::g_instance.WaitAny(future, UINT64_MAX);
      if (waited == wgpu::WaitStatus::Success && result == wgpu::MapAsyncStatus::Success) {
        const auto* data = static_cast<const uint8_t*>(captureBuffer.GetConstMappedRange(0, size));
        std::ofstream out(capturePath, std::ios::binary);
        out << "P6\n" << captureWidth << ' ' << captureHeight << "\n255\n";
        for (uint32_t y = 0; y < captureHeight; ++y) {
          for (uint32_t x = 0; x < captureWidth; ++x) {
            const auto* pixel = data + size_t{y} * capturePitch + x * 4;
            const char rgb[]{static_cast<char>(pixel[captureBgra ? 2 : 0]), static_cast<char>(pixel[1]),
                             static_cast<char>(pixel[captureBgra ? 0 : 2])};
            out.write(rgb, 3);
          }
        }
        if (out) Log.info("Saved screenshot: {}", capturePath);
        else Log.error("Failed to save screenshot: {}", capturePath);
        captureBuffer.Unmap();
      } else {
        Log.error("Failed to map screenshot: {}", capturePath);
      }
    }
    webgpu::gpu_prof::after_submit();
    if (webgpu::g_waylandReadbackPresent) {
      if (canPresent) webgpu::wayland_readback::publish();
    } else if (canPresent && g_surface) {
      ZoneScopedN("Present");
      wgpu::ConvertibleStatus status = wgpu::Status::Error;
      {
        window::SurfaceLock surfaceLock;
        if (window::is_presentable()) {
          status = g_surface.Present();
        }
      }
      if (status) {
        gfx::after_present();
      } else {
        Log.warn("Surface present failed");
        webgpu::release_surface();
      }
    } else if (g_surface) {
      switch (surfaceStatus) {
      case wgpu::SurfaceGetCurrentTextureStatus::Timeout:
        Log.warn("Surface texture acquisition timed out");
        break;
      case wgpu::SurfaceGetCurrentTextureStatus::SuccessSuboptimal:
      case wgpu::SurfaceGetCurrentTextureStatus::Outdated:
        Log.info("Surface texture is {}, reconfiguring swapchain", magic_enum::enum_name(surfaceStatus));
        window::push_custom_event(window::CustomEvent::RefreshSurface);
        break;
      case wgpu::SurfaceGetCurrentTextureStatus::Lost:
        Log.warn("Surface texture is {}, releasing surface", magic_enum::enum_name(surfaceStatus));
        webgpu::release_surface();
        break;
      case wgpu::SurfaceGetCurrentTextureStatus::Error:
        Log.warn("Surface texture is {}, dropping surface", magic_enum::enum_name(surfaceStatus));
        g_surface = {};
        break;
      default:
        if (!window::is_presentable()) {
          webgpu::release_surface();
        } else {
          Log.error("Failed to get surface texture: {}", magic_enum::enum_name(surfaceStatus));
        }
        break;
      }
    }
    if (presentLock.owns_lock()) presentLock.unlock();
    const auto asT0 = std::chrono::steady_clock::now();
    for (auto& callback : afterSubmitCallbacks) {
      if (callback) {
        callback();
      }
    }
    gfx::after_submit();
    const auto asT1 = std::chrono::steady_clock::now();
    webgpu::wayland_readback::g_afterSubMsAcc += std::chrono::duration<double, std::milli>(asT1 - asT0).count();

    TracyPlotConfig("aurora: lastVertSize", tracy::PlotFormatType::Memory, false, true, 0);
    TracyPlotConfig("aurora: lastUniformSize", tracy::PlotFormatType::Memory, false, true, 0);
    TracyPlotConfig("aurora: lastIndexSize", tracy::PlotFormatType::Memory, false, true, 0);
    TracyPlotConfig("aurora: lastStorageSize", tracy::PlotFormatType::Memory, false, true, 0);
    TracyPlotConfig("aurora: lastTextureUploadSize", tracy::PlotFormatType::Memory, false, true, 0);

    const auto& stats = gfx::detail::resources().stats;
    TracyPlot("aurora: queuedPipelines", static_cast<int64_t>(stats.queuedPipelines));
    TracyPlot("aurora: createdPipelines", static_cast<int64_t>(stats.createdPipelines));
    TracyPlot("aurora: drawCallCount", static_cast<int64_t>(stats.drawCallCount));
    TracyPlot("aurora: mergedDrawCallCount", static_cast<int64_t>(stats.mergedDrawCallCount));
    TracyPlot("aurora: lastVertSize", static_cast<int64_t>(stats.lastVertSize));
    TracyPlot("aurora: lastUniformSize", static_cast<int64_t>(stats.lastUniformSize));
    TracyPlot("aurora: lastIndexSize", static_cast<int64_t>(stats.lastIndexSize));
    TracyPlot("aurora: lastStorageSize", static_cast<int64_t>(stats.lastStorageSize));
    TracyPlot("aurora: lastTextureUploadSize", static_cast<int64_t>(stats.lastTextureUploadSize));
  });

#endif
}
} // namespace
} // namespace aurora

// C API bindings
AuroraInfo aurora_initialize(int argc, char* argv[], const AuroraConfig* config) {
  return aurora::initialize(argc, argv, *config);
}
void aurora_shutdown() { aurora::shutdown(); }
const AuroraEvent* aurora_update() { return aurora::update(); }
bool aurora_begin_frame() { return aurora::begin_frame(); }
void aurora_end_frame() { aurora::end_frame(); }
void aurora_request_screenshot_ppm(const char* path) {
#ifdef AURORA_ENABLE_GX
  if (aurora::gx::gles_direct::enabled()) {
    aurora::gx::gles_direct::request_screenshot_ppm(path);
  } else {
    aurora::screenshotPath = path ? path : "";
  }
#else
  (void)path;
#endif
}
bool aurora_gles_direct_shader_bloom_enabled(void) {
#ifdef AURORA_ENABLE_GX
  return aurora::gx::gles_direct::shader_bloom_enabled();
#else
  return false;
#endif
}
void aurora_gles_direct_draw_bloom(const AuroraDirectBloomParams* params) {
#ifdef AURORA_ENABLE_GX
  if (!params) return;
  aurora::gx::fifo::drain();
  aurora::gx::gles_direct::BloomParams bp;
  bp.enabled = params->enabled;
  bp.mode = params->mode;
  bp.point = params->point;
  bp.blureSize = params->blureSize;
  bp.blureRatio = params->blureRatio;
  for (int i = 0; i < 4; ++i) {
    bp.monoColor[i] = params->monoColor[i];
    bp.blendColor[i] = params->blendColor[i];
  }
  bp.bloomMultiplier = params->bloomMultiplier;
  bp.aspectInvScale = params->aspectInvScale;
  aurora::gx::gles_direct::draw_bloom(bp);
#else
  (void)params;
#endif
}
AuroraBackend aurora_get_backend() { return aurora::g_config.desiredBackend; }
const AuroraBackend* aurora_get_available_backends(size_t* count) {
  if (count != nullptr) {
    *count = aurora::PreferredBackendOrder.size();
  }
  return aurora::PreferredBackendOrder.data();
}
void aurora_set_log_level(AuroraLogLevel level) { aurora::g_config.logLevel = level; }
void aurora_set_pause_on_focus_lost(bool value) { aurora::g_config.pauseOnFocusLost = value; }
void aurora_set_background_input(bool value) {
  aurora::g_config.allowJoystickBackgroundEvents = value;
  aurora::window::set_background_input(value);
}
void aurora_set_resampler(AuroraSampler sampler) {
#ifdef AURORA_ENABLE_GX
  aurora::webgpu::set_resampler(sampler);
#else
  (void)sampler;
#endif
}
void aurora_set_timescale(float scale) { aurora::time::set_scale(scale); }
float aurora_get_timescale() { return aurora::time::scale(); }
