#include "frame.hpp"

#include "depth_peek.hpp"
#include "pipeline_cache.hpp"
#include "encoding.hpp"
#include "recording.hpp"
#include "render_worker.hpp"
#include "resource_cache.hpp"
#include "tex_copy_conv.hpp"
#include "tex_palette_conv.hpp"
#include "texture_replacement.hpp"
#include "../gx/gx.hpp"
#ifdef AURORA_ENABLE_RMLUI
#include "../rmlui/pipeline.hpp"
#endif
#include "../webgpu/gpu.hpp"
#include "../webgpu/gpu_prof.hpp"
#include "../webgpu/wayland_readback.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <tracy/Tracy.hpp>
#include <magic_enum.hpp>

namespace aurora::gfx {
using namespace detail;
using webgpu::g_device;
using webgpu::g_instance;
using webgpu::g_queue;

namespace {
constexpr Module Log{"aurora::gfx"};

Resources g_resources;

enum class BufferMapState {
  Unmapped,
  Mapping,
  Mapped,
};

std::array<wgpu::Buffer, StagingBufferCount> g_stagingBuffers;
std::array<std::vector<u8>, StagingBufferCount> g_cpuStagingBuffers;
bool g_useCpuStaging = false;
std::array<std::atomic<BufferMapState>, StagingBufferCount> g_mappingStates;
uint32_t g_frameIndex = UINT32_MAX;

std::array<FramePacket, FrameSlotCount> g_framePackets;
uint64_t g_nextFrameId = 1;
render_worker::FrameSlotPool g_frameSlots{FrameSlotCount};
render_worker::FrameSlotPool g_stagingSlots{StagingBufferCount};

struct RuntimeDrawType {
  std::string label;
  DrawCallback draw = nullptr;
  void* userdata = nullptr;
  uint32_t generation = 1;
};

struct RuntimeEncoderTaskType {
  std::string label;
  EncoderTaskCallback callback = nullptr;
  void* userdata = nullptr;
  EncoderTaskCompletionCallback afterSubmit = nullptr;
  uint32_t generation = 1;
};

constexpr uint32_t draw_type_index(DrawTypeId id) { return static_cast<uint32_t>(id & 0xFFFFFFFFu); }
constexpr uint32_t draw_type_generation(DrawTypeId id) { return static_cast<uint32_t>(id >> 32); }
constexpr DrawTypeId make_draw_type_id(uint32_t index, uint32_t generation) {
  return static_cast<DrawTypeId>(generation) << 32 | index;
}

std::vector<RuntimeDrawType> g_runtimeDrawTypes;
std::vector<uint32_t> g_freeDrawTypeSlots;
std::vector<RuntimeEncoderTaskType> g_runtimeEncoderTaskTypes;
std::vector<uint32_t> g_freeEncoderTaskTypeSlots;
std::mutex g_runtimeTypeMutex;

// Requires g_runtimeTypeMutex held.
const RuntimeDrawType* find_runtime_draw_type_locked(DrawTypeId id) {
  const auto idx = draw_type_index(id);
  if (id == InvalidDrawType || idx >= g_runtimeDrawTypes.size()) {
    return nullptr;
  }
  const auto& slot = g_runtimeDrawTypes[idx];
  if (slot.generation != draw_type_generation(id) || slot.draw == nullptr) {
    return nullptr;
  }
  return &slot;
}

// Requires g_runtimeTypeMutex held.
const RuntimeEncoderTaskType* find_runtime_encoder_task_type_locked(EncoderTaskId id) {
  const auto idx = draw_type_index(id);
  if (id == InvalidEncoderTask || idx >= g_runtimeEncoderTaskTypes.size()) {
    return nullptr;
  }
  const auto& slot = g_runtimeEncoderTaskTypes[idx];
  if (slot.generation != draw_type_generation(id) || slot.callback == nullptr) {
    return nullptr;
  }
  return &slot;
}

using PresentClock = std::chrono::steady_clock;
constexpr auto PresentFpsWindow = std::chrono::seconds{1};
std::mutex g_presentStatsMutex;
std::deque<PresentClock::time_point> g_presentTimes;
std::atomic_bool g_processEventsQueued = false;
std::atomic_int64_t g_lastPresentNs = 0;
std::atomic_int64_t g_presentPeriodNs = 0;
std::atomic_int64_t g_cpuFrameTimeNs = 0;
PresentClock::time_point g_cpuFrameStart;
constexpr auto FrameStartSafetyMargin = std::chrono::milliseconds{2};
constexpr auto MaxPacingSample = std::chrono::milliseconds{250};
constexpr uint32_t PacingEmaWeight = 8;

int64_t timestamp_ns(PresentClock::time_point time) {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(time.time_since_epoch()).count();
}

int64_t duration_ns(PresentClock::duration duration) {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(duration).count();
}

void update_ema(std::atomic_int64_t& value, int64_t sample) {
  if (sample <= 0 || sample > duration_ns(MaxPacingSample)) {
    return;
  }

  int64_t current = value.load(std::memory_order_acquire);
  while (true) {
    const int64_t next = current == 0 ? sample : current + (sample - current) / static_cast<int64_t>(PacingEmaWeight);
    if (value.compare_exchange_weak(current, next, std::memory_order_acq_rel, std::memory_order_acquire)) {
      return;
    }
  }
}

void prune_present_times(PresentClock::time_point now) {
  while (!g_presentTimes.empty() && g_presentTimes.front() + PresentFpsWindow < now) {
    g_presentTimes.pop_front();
  }
}

void process_events() {
  ZoneScopedN("ProcessEvents");
  if (g_instance) {
    g_instance.ProcessEvents();
  }
}

void enqueue_process_events() {
  if (render_worker::is_worker_thread()) {
    process_events();
    return;
  }

  bool expected = false;
  if (!g_processEventsQueued.compare_exchange_strong(expected, true, std::memory_order_acq_rel,
                                                     std::memory_order_acquire)) {
    return;
  }

  render_worker::enqueue_work([] {
    process_events();
    g_processEventsQueued.store(false, std::memory_order_release);
  });
}

void wait_for_gpu_progress(std::chrono::nanoseconds sleepDuration) {
  if (render_worker::is_idle()) {
    enqueue_process_events();
  }
  std::this_thread::sleep_for(sleepDuration);
}

void pace_frame_start() {
  ZoneScopedN("Frame start pacing");
  if (g_frameSlots.free_count() == FrameSlotCount) {
    return;
  }

  const int64_t lastPresentNs = g_lastPresentNs.load(std::memory_order_acquire);
  const int64_t presentPeriodNs = g_presentPeriodNs.load(std::memory_order_acquire);
  const int64_t cpuFrameTimeNs = g_cpuFrameTimeNs.load(std::memory_order_acquire);
  if (lastPresentNs == 0 || presentPeriodNs == 0 || cpuFrameTimeNs == 0) {
    return;
  }

  const int64_t safetyMarginNs = duration_ns(FrameStartSafetyMargin);
  const int64_t targetStartNs = lastPresentNs + presentPeriodNs - cpuFrameTimeNs - safetyMarginNs;
  int64_t nowNs = timestamp_ns(PresentClock::now());
  if (targetStartNs <= nowNs) {
    return;
  }

  const double initialWaitMs = static_cast<double>(targetStartNs - nowNs) / 1'000'000.0;
  TracyPlot("aurora: frameStartPaceWaitMs", initialWaitMs);
  while (nowNs < targetStartNs) {
    const int64_t remainingNs = targetStartNs - nowNs;
    const auto sleepDuration =
        remainingNs > 1'000'000 ? std::chrono::milliseconds{1} : std::chrono::nanoseconds{remainingNs};
    wait_for_gpu_progress(sleepDuration);
    nowNs = timestamp_ns(PresentClock::now());
  }
}

void map_staging_buffer(size_t slot, bool releaseSlotOnCompletion = false) {
  auto expected = BufferMapState::Unmapped;
  if (!g_mappingStates[slot].compare_exchange_strong(expected, BufferMapState::Mapping, std::memory_order_acq_rel,
                                                     std::memory_order_acquire)) {
    return;
  }

  g_stagingBuffers[slot].MapAsync(
      wgpu::MapMode::Write, 0, StagingBufferSize, wgpu::CallbackMode::AllowSpontaneous,
      [slot, releaseSlotOnCompletion](wgpu::MapAsyncStatus status, wgpu::StringView message) {
        if (status == wgpu::MapAsyncStatus::CallbackCancelled || status == wgpu::MapAsyncStatus::Aborted) {
          Log.warn("Buffer mapping {}: {}", magic_enum::enum_name(status), message);
          g_mappingStates[slot].store(BufferMapState::Unmapped, std::memory_order_release);
          if (releaseSlotOnCompletion) {
            g_stagingSlots.release(slot);
          }
          return;
        }
        AURORA_ASSERT(status == wgpu::MapAsyncStatus::Success, "Buffer mapping failed: {} {}",
                      magic_enum::enum_name(status), message);
        g_mappingStates[slot].store(BufferMapState::Mapped, std::memory_order_release);
        if (releaseSlotOnCompletion) {
          g_stagingSlots.release(slot);
        }
      });
}
} // namespace

namespace detail {

Resources& resources() noexcept { return g_resources; }

const wgpu::Buffer& staging_buffer(size_t slot) { return g_stagingBuffers[slot]; }
const uint8_t* cpu_staging_data(size_t slot) { return g_cpuStagingBuffers[slot].data(); }
bool use_cpu_staging() noexcept { return g_useCpuStaging; }

std::optional<RegisteredDrawType> find_runtime_draw_type(DrawTypeId id) {
  std::lock_guard lock{g_runtimeTypeMutex};
  const auto* slot = find_runtime_draw_type_locked(id);
  if (slot == nullptr) {
    return std::nullopt;
  }
  return RegisteredDrawType{.draw = slot->draw, .userdata = slot->userdata};
}

std::optional<RegisteredEncoderTaskType> find_runtime_encoder_task_type(EncoderTaskId id) {
  std::lock_guard lock{g_runtimeTypeMutex};
  const auto* slot = find_runtime_encoder_task_type_locked(id);
  if (slot == nullptr) {
    return std::nullopt;
  }
  return RegisteredEncoderTaskType{
      .callback = slot->callback,
      .userdata = slot->userdata,
      .afterSubmit = slot->afterSubmit,
  };
}

} // namespace detail

wgpu::Device device() noexcept { return g_device; }

wgpu::Queue queue() noexcept { return g_queue; }

wgpu::TextureFormat color_format() noexcept { return webgpu::g_graphicsConfig.surfaceConfiguration.format; }

wgpu::TextureFormat depth_format() noexcept { return webgpu::g_graphicsConfig.depthFormat; }

uint32_t sample_count() noexcept { return webgpu::g_graphicsConfig.msaaSamples; }

RenderTargetLayout scene_render_target_layout() noexcept {
  RenderTargetLayout layout{
      .colorAttachmentCount = 1,
      .colorAttachments = {{{
          .semantic = ColorAttachmentSemantic::SceneColor,
          .format = webgpu::g_frameBuffer.format,
          .width = webgpu::g_frameBuffer.size.width,
          .height = webgpu::g_frameBuffer.size.height,
      }}},
      .depthStencilFormat = webgpu::g_graphicsConfig.depthFormat,
      .sampleCount = webgpu::g_graphicsConfig.msaaSamples,
  };
  if (webgpu::g_graphicsConfig.normalBuffer) {
    layout.colorAttachments[layout.colorAttachmentCount++] = {
        .semantic = ColorAttachmentSemantic::Normal,
        .format = webgpu::g_normalBuffer.format,
        .width = webgpu::g_normalBuffer.size.width,
        .height = webgpu::g_normalBuffer.size.height,
    };
  }
  finalize_render_target_layout(layout);
  return layout;
}

bool uses_reversed_z() noexcept { return gx::UseReversedZ; }

DrawTypeId register_draw_type(const DrawTypeDescriptor& desc) {
  if (desc.draw == nullptr) {
    Log.warn("register_draw_type: draw callback is null");
    return InvalidDrawType;
  }

  std::lock_guard lock{g_runtimeTypeMutex};
  uint32_t idx;
  if (!g_freeDrawTypeSlots.empty()) {
    idx = g_freeDrawTypeSlots.back();
    g_freeDrawTypeSlots.pop_back();
  } else {
    idx = static_cast<uint32_t>(g_runtimeDrawTypes.size());
    g_runtimeDrawTypes.emplace_back();
  }
  auto& slot = g_runtimeDrawTypes[idx];
  slot.label = desc.label != nullptr ? desc.label : "";
  slot.draw = desc.draw;
  slot.userdata = desc.userdata;
  return make_draw_type_id(idx, slot.generation);
}

void unregister_draw_type(DrawTypeId type) noexcept {
  std::lock_guard lock{g_runtimeTypeMutex};
  if (find_runtime_draw_type_locked(type) == nullptr) {
    return;
  }
  const auto idx = draw_type_index(type);
  auto& slot = g_runtimeDrawTypes[idx];
  slot.label.clear();
  slot.draw = nullptr;
  slot.userdata = nullptr;
  ++slot.generation;
  g_freeDrawTypeSlots.push_back(idx);
}

EncoderTaskId register_encoder_task_type(const EncoderTaskDescriptor& desc) {
  if (desc.callback == nullptr) {
    Log.warn("register_encoder_task_type: callback is null");
    return InvalidEncoderTask;
  }

  std::lock_guard lock{g_runtimeTypeMutex};
  uint32_t idx;
  if (!g_freeEncoderTaskTypeSlots.empty()) {
    idx = g_freeEncoderTaskTypeSlots.back();
    g_freeEncoderTaskTypeSlots.pop_back();
  } else {
    idx = static_cast<uint32_t>(g_runtimeEncoderTaskTypes.size());
    g_runtimeEncoderTaskTypes.emplace_back();
  }
  auto& slot = g_runtimeEncoderTaskTypes[idx];
  slot.label = desc.label != nullptr ? desc.label : "";
  slot.callback = desc.callback;
  slot.userdata = desc.userdata;
  slot.afterSubmit = desc.afterSubmit;
  return make_draw_type_id(idx, slot.generation);
}

void unregister_encoder_task_type(EncoderTaskId type) noexcept {
  std::lock_guard lock{g_runtimeTypeMutex};
  if (find_runtime_encoder_task_type_locked(type) == nullptr) {
    return;
  }
  const auto idx = draw_type_index(type);
  auto& slot = g_runtimeEncoderTaskTypes[idx];
  slot.label.clear();
  slot.callback = nullptr;
  slot.userdata = nullptr;
  slot.afterSubmit = nullptr;
  ++slot.generation;
  g_freeEncoderTaskTypeSlots.push_back(idx);
}

void initialize() {
  g_frameIndex = 0;
  g_processEventsQueued.store(false, std::memory_order_release);
  g_lastPresentNs.store(0, std::memory_order_release);
  g_presentPeriodNs.store(0, std::memory_order_release);
  g_cpuFrameTimeNs.store(0, std::memory_order_release);
  g_cpuFrameStart = {};
  {
    std::lock_guard lock{g_presentStatsMutex};
    g_presentTimes.clear();
  }
  render_worker::initialize();
  // This appears to take a while and blocks the render thread for periods of time
  // render_worker::set_event_pump([] {
  //   if (g_instance) {
  //     g_instance.ProcessEvents();
  //   }
  // });
  depth_peek::initialize();
  tex_copy_conv::initialize();
  tex_palette_conv::initialize();

  // For uniform & storage buffer offset alignments
  g_device.GetLimits(&g_resources.limits);

  const auto createBuffer = [](wgpu::Buffer& out, wgpu::BufferUsage usage, uint64_t size, const char* label) {
    if (size <= 0) {
      return;
    }
    const wgpu::BufferDescriptor descriptor{
        .label = label,
        .usage = usage,
        .size = size,
    };
    out = g_device.CreateBuffer(&descriptor);
  };
  createBuffer(g_resources.uniformBuffer, wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst, UniformBufferSize,
               "Shared Uniform Buffer");
  createBuffer(g_resources.vertexBuffer,
               wgpu::BufferUsage::Storage | wgpu::BufferUsage::Vertex | wgpu::BufferUsage::CopyDst, VertexBufferSize,
               "Shared Vertex Buffer");
  createBuffer(g_resources.indexBuffer, wgpu::BufferUsage::Index | wgpu::BufferUsage::CopyDst, IndexBufferSize,
               "Shared Index Buffer");
  createBuffer(g_resources.storageBuffer, wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopyDst, StorageBufferSize,
               "Shared Storage Buffer");
  g_useCpuStaging = webgpu::g_gxTextureFetch;
  if (g_useCpuStaging) {
    for (size_t i = 0; i < g_cpuStagingBuffers.size(); ++i) {
      g_cpuStagingBuffers[i].resize(StagingBufferSize);
      g_mappingStates[i].store(BufferMapState::Mapped, std::memory_order_release);
    }
  } else {
    for (size_t i = 0; i < g_stagingBuffers.size(); ++i) {
      const auto label = fmt::format("Staging Buffer {}", i);
      createBuffer(g_stagingBuffers[i], wgpu::BufferUsage::MapWrite | wgpu::BufferUsage::CopySrc, StagingBufferSize,
                   label.c_str());
    }
    for (auto& state : g_mappingStates) {
      state.store(BufferMapState::Unmapped, std::memory_order_release);
    }
    for (size_t slot = 0; slot < g_stagingBuffers.size(); ++slot) {
      map_staging_buffer(slot);
    }
  }

  {
    std::array layoutEntries{
        wgpu::BindGroupLayoutEntry{.binding = 0, .visibility = wgpu::ShaderStage::Vertex},
        wgpu::BindGroupLayoutEntry{.binding = 1, .visibility = wgpu::ShaderStage::Vertex | wgpu::ShaderStage::Fragment},
    };
    std::array entries{wgpu::BindGroupEntry{.binding = 0}, wgpu::BindGroupEntry{.binding = 1}};
    if (webgpu::g_gxTextureFetch) {
      // The fragment fog lookup calls the same WGSL helper, which statically
      // references both textures even when it only reads the array texture.
      layoutEntries[0].visibility |= wgpu::ShaderStage::Fragment;
      const auto createWords = [](uint64_t size, const char* label) {
        const wgpu::TextureDescriptor desc{
            .label = label,
            .usage = wgpu::TextureUsage::CopySrc | wgpu::TextureUsage::CopyDst | wgpu::TextureUsage::TextureBinding,
            .dimension = wgpu::TextureDimension::e2D,
            .size = {GxWordTextureWidth, static_cast<uint32_t>(size / GxWordTextureRowBytes), 1},
            .format = wgpu::TextureFormat::R32Uint,
        };
        return g_device.CreateTexture(&desc);
      };
      g_resources.vertexWords = createWords(VertexBufferSize, "GX Vertex Words");
      g_resources.arrayWords = createWords(StorageBufferSize, "GX Array Words");
      for (auto& entry : layoutEntries) {
        entry.texture = {.sampleType = wgpu::TextureSampleType::Uint,
                         .viewDimension = wgpu::TextureViewDimension::e2D};
      }
      entries[0].textureView = g_resources.vertexWords.CreateView();
      entries[1].textureView = g_resources.arrayWords.CreateView();
    } else {
      for (auto& entry : layoutEntries) {
        entry.buffer.type = wgpu::BufferBindingType::ReadOnlyStorage;
      }
      entries[0].buffer = g_resources.vertexBuffer;
      entries[1].buffer = g_resources.storageBuffer;
    }
    const wgpu::BindGroupLayoutDescriptor layoutDesc{
        .label = "Static bind group layout",
        .entryCount = layoutEntries.size(),
        .entries = layoutEntries.data(),
    };
    g_resources.staticBindGroupLayout = g_device.CreateBindGroupLayout(&layoutDesc);
    const wgpu::BindGroupDescriptor bindGroupDescriptor{
        .label = "Static bind group",
        .layout = g_resources.staticBindGroupLayout,
        .entryCount = entries.size(),
        .entries = entries.data(),
    };
    g_resources.staticBindGroup = g_device.CreateBindGroup(&bindGroupDescriptor);
    g_resources.vertexWordSets.clear();
    g_resources.arrayWordSets.clear();
    g_resources.wordBindGroups.clear();
    if (webgpu::g_gxTextureFetch) {
      const uint32_t sets = detail::word_set_count();
      const uint32_t grp = detail::word_group_size();
      const bool vtxOnly = detail::word_alt_vtx_only();
      g_resources.vertexWordSets.push_back(g_resources.vertexWords);
      g_resources.arrayWordSets.push_back(g_resources.arrayWords);
      g_resources.wordBindGroups.push_back(g_resources.staticBindGroup);
      for (uint32_t i = 1; i < sets; ++i) {
        const wgpu::TextureDescriptor vdesc{
            .label = "GX Vertex Words (alt)",
            .usage = wgpu::TextureUsage::CopySrc | wgpu::TextureUsage::CopyDst | wgpu::TextureUsage::TextureBinding,
            .dimension = wgpu::TextureDimension::e2D,
            .size = {GxWordTextureWidth, static_cast<uint32_t>(VertexBufferSize / GxWordTextureRowBytes), 1},
            .format = wgpu::TextureFormat::R32Uint,
        };
        auto vt = g_device.CreateTexture(&vdesc);
        wgpu::Texture at;
        const bool isGroupStart = (grp > 0) && ((i % grp) == 0);
        if (vtxOnly && !isGroupStart) {
          // Share arrayWords within the same frame group, but still allocate a
          // distinct arrayWords texture for each frame group to avoid cross-frame stalls.
          at = g_resources.arrayWordSets[(i / grp) * grp];
        } else {
          wgpu::TextureDescriptor adesc = vdesc;
          adesc.label = "GX Array Words (alt)";
          adesc.size.height = static_cast<uint32_t>(StorageBufferSize / GxWordTextureRowBytes);
          at = g_device.CreateTexture(&adesc);
        }
        std::array altEntries{
            wgpu::BindGroupEntry{.binding = 0, .textureView = vt.CreateView()},
            wgpu::BindGroupEntry{.binding = 1, .textureView = at.CreateView()},
        };
        const wgpu::BindGroupDescriptor altDesc{
            .label = "Static bind group (alt)",
            .layout = g_resources.staticBindGroupLayout,
            .entryCount = altEntries.size(),
            .entries = altEntries.data(),
        };
        g_resources.wordBindGroups.push_back(g_device.CreateBindGroup(&altDesc));
        g_resources.vertexWordSets.push_back(std::move(vt));
        g_resources.arrayWordSets.push_back(std::move(at));
      }
      Log.info("GX word textures: mode={} sets={} group={} vtxOnly={} gpuCopy={}", detail::mali_wa_mode(), sets,
               detail::word_group_size(), vtxOnly ? 1 : 0, detail::word_alt_gpu_copy() ? 1 : 0);
    }
  }

  {
    constexpr std::array layoutEntries{
        // Uniform buffer (dynamic offset)
        wgpu::BindGroupLayoutEntry{
            .binding = 0,
            .visibility = wgpu::ShaderStage::Vertex | wgpu::ShaderStage::Fragment,
            .buffer =
                wgpu::BufferBindingLayout{
                    .type = wgpu::BufferBindingType::Uniform,
                    .hasDynamicOffset = true,
                },
        },
    };
    const wgpu::BindGroupLayoutDescriptor layoutDesc{
        .label = "Uniform bind group layout",
        .entryCount = layoutEntries.size(),
        .entries = layoutEntries.data(),
    };
    g_resources.uniformBindGroupLayout = g_device.CreateBindGroupLayout(&layoutDesc);
    const std::array entries{
        wgpu::BindGroupEntry{
            .binding = 0,
            .buffer = g_resources.uniformBuffer,
            .size = gx::MaxUniformSize,
        },
    };
    const wgpu::BindGroupDescriptor bindGroupDescriptor{
        .label = "Uniform bind group",
        .layout = g_resources.uniformBindGroupLayout,
        .entryCount = entries.size(),
        .entries = entries.data(),
    };
    g_resources.uniformBindGroup = g_device.CreateBindGroup(&bindGroupDescriptor);
  }

  gx::initialize();
#ifdef AURORA_ENABLE_RMLUI
  rmlui::initialize_pipeline();
#endif
  initialize_pipeline_cache();
}

void shutdown() {
  render_worker::synchronize();
  render_worker::shutdown();
  g_processEventsQueued.store(false, std::memory_order_release);
  g_lastPresentNs.store(0, std::memory_order_release);
  g_presentPeriodNs.store(0, std::memory_order_release);
  g_cpuFrameTimeNs.store(0, std::memory_order_release);
  g_cpuFrameStart = {};
  {
    std::lock_guard lock{g_presentStatsMutex};
    g_presentTimes.clear();
  }
  shutdown_pipeline_cache();
  depth_peek::shutdown();
  tex_copy_conv::shutdown();
  tex_palette_conv::shutdown();
  texture_replacement::shutdown();
  gx::shutdown();
#ifdef AURORA_ENABLE_RMLUI
  rmlui::shutdown_pipeline();
#endif

  shutdown_resource_cache();
  {
    std::lock_guard lock{g_runtimeTypeMutex};
    g_runtimeDrawTypes.clear();
    g_freeDrawTypeSlots.clear();
    g_runtimeEncoderTaskTypes.clear();
    g_freeEncoderTaskTypeSlots.clear();
  }
  g_resources.vertexBuffer = {};
  g_resources.uniformBuffer = {};
  g_resources.indexBuffer = {};
  g_resources.storageBuffer = {};
  g_resources.vertexWords = {};
  g_resources.arrayWords = {};
  g_resources.vertexWordSets.clear();
  g_resources.arrayWordSets.clear();
  g_resources.wordBindGroups.clear();
  g_stagingBuffers.fill({});
  for (auto& buf : g_cpuStagingBuffers) {
    buf.clear();
    buf.shrink_to_fit();
  }
  g_useCpuStaging = false;
  for (auto& packet : g_framePackets) {
    packet = {};
  }
  shutdown_recording();
  detail::shutdown_encoding();
  g_resources.staticBindGroup = {};
  g_resources.staticBindGroupLayout = {};
  g_resources.uniformBindGroup = {};
  g_resources.uniformBindGroupLayout = {};
  g_frameIndex = UINT32_MAX;
  g_frameSlots.reset();
  g_stagingSlots.reset();
  for (auto& state : g_mappingStates) {
    state.store(BufferMapState::Unmapped, std::memory_order_release);
  }
}

bool wait_for_staging_buffer(size_t slot) {
  ZoneScopedN("Wait for buffer map");
  map_staging_buffer(slot);
  while (true) {
    const auto mappingState = g_mappingStates[slot].load(std::memory_order_acquire);
    if (mappingState == BufferMapState::Mapped) {
      return true;
    }
    if (mappingState == BufferMapState::Unmapped) {
      return false;
    }
    wait_for_gpu_progress(std::chrono::milliseconds{1});
  }
}

size_t acquire_frame_slot() {
  ZoneScopedN("Acquire frame slot");
  const auto waitStart = PresentClock::now();
  if (g_useCpuStaging) {
    const size_t slot = g_frameSlots.acquire();
    const double waitMs = std::chrono::duration<double, std::milli>{PresentClock::now() - waitStart}.count();
    webgpu::wayland_readback::g_slotWaitMsAcc += waitMs;
    TracyPlot("aurora: frameSlotWaitMs", waitMs);
    return slot;
  }
  while (true) {
    if (const auto slot = g_frameSlots.try_acquire()) {
      const auto waitDuration = PresentClock::now() - waitStart;
      const double waitMs = std::chrono::duration<double, std::milli>{waitDuration}.count();
      webgpu::wayland_readback::g_slotWaitMsAcc += waitMs;
      TracyPlot("aurora: frameSlotWaitMs", waitMs);
      return *slot;
    }
    wait_for_gpu_progress(std::chrono::microseconds{100});
  }
}

std::optional<size_t> acquire_mapped_staging_buffer() {
  ZoneScopedN("Acquire mapped staging buffer");
  if (g_useCpuStaging) {
    return g_stagingSlots.acquire();
  }
  while (true) {
    if (auto slot = g_stagingSlots.try_acquire()) {
      if (wait_for_staging_buffer(*slot)) {
        return *slot;
      }
      g_stagingSlots.release(*slot);
      return std::nullopt;
    }
    wait_for_gpu_progress(std::chrono::microseconds{100});
  }
}

bool begin_frame() {
  ZoneScoped;
  // pace_frame_start();
  const size_t frameSlot = acquire_frame_slot();
  const auto stagingSlot = acquire_mapped_staging_buffer();
  if (!stagingSlot) {
    g_frameSlots.release(frameSlot);
    return false;
  }

  auto& frame = g_framePackets[frameSlot];
  frame = {};
  frame.frameId = g_nextFrameId++;
  frame.frameIndex = g_frameIndex;
  frame.stagingBuffer = *stagingSlot;
  size_t bufferOffset = 0;
  const auto mapBuffer = [&](ByteBuffer& buf, uint64_t size) {
    if (size <= 0) {
      return;
    }
    u8* ptr = g_useCpuStaging ? (g_cpuStagingBuffers[*stagingSlot].data() + bufferOffset)
                              : static_cast<u8*>(g_stagingBuffers[*stagingSlot].GetMappedRange(bufferOffset, size));
    buf = ByteBuffer{ptr, static_cast<size_t>(size)};
    bufferOffset += size;
  };
  mapBuffer(frame.verts, VertexBufferSize);
  mapBuffer(frame.uniforms, UniformBufferSize);
  mapBuffer(frame.indices, IndexBufferSize);
  mapBuffer(frame.storage, StorageBufferSize);
  if constexpr (UseTextureBuffer) {
    mapBuffer(frame.textureUpload, TextureUploadSize);
  }

  begin_recording(frame, frameSlot);
  begin_pipeline_frame();
  render_worker::enqueue_begin_frame(frame.frameId, [frameSlot] {
    detail::begin_word_frame();
    constexpr wgpu::CommandEncoderDescriptor EncoderDescriptor{.label = "Redraw encoder"};
    g_framePackets[frameSlot].encoder = g_device.CreateCommandEncoder(&EncoderDescriptor);
    webgpu::gpu_prof::frame_begin(g_framePackets[frameSlot].encoder);
  });
  g_cpuFrameStart = PresentClock::now();
  return true;
}

void end_frame(EndFrameCallback callback) {
  ZoneScoped;
  if (g_cpuFrameStart.time_since_epoch().count() != 0) {
    const auto cpuFrameTime = PresentClock::now() - g_cpuFrameStart;
    update_ema(g_cpuFrameTimeNs, duration_ns(cpuFrameTime));
    const double cpuFrameTimeMs = std::chrono::duration<double, std::milli>{cpuFrameTime}.count();
    webgpu::wayland_readback::g_mainFrameMsAcc += cpuFrameTimeMs;
    TracyPlot("aurora: cpuFrameTimeMs", cpuFrameTimeMs);
  }
  const auto recorded = end_recording();
  auto& frame = *recorded.packet;
  const size_t frameSlot = recorded.frameSlot;
  const uint64_t frameId = frame.frameId;
  end_pipeline_frame();
  ++g_frameIndex;

  const size_t stagingSlot = frame.stagingBuffer;
  render_worker::enqueue_end_frame(frameId, [frameSlot, stagingSlot, callback = std::move(callback)]() mutable {
    auto& packet = g_framePackets[frameSlot];
    const auto upT0 = std::chrono::steady_clock::now();
    if (g_useCpuStaging) {
      const auto writeBuf = [](const wgpu::Buffer& dst, ByteBuffer& bytes) {
        if (bytes.size() == 0) return;
        const auto size = AURORA_ALIGN(bytes.size(), 4);
        if (size > bytes.size()) {
          std::memset(bytes.data() + bytes.size(), 0, size - bytes.size());
        }
        g_queue.WriteBuffer(dst, 0, bytes.data(), size);
      };
      const auto uploadWords = [](const wgpu::Texture& tex, ByteBuffer& bytes) {
        if (bytes.size() == 0) return;
        const auto size = AURORA_ALIGN(bytes.size(), GxWordTextureRowBytes);
        if (size > bytes.size()) {
          std::memset(bytes.data() + bytes.size(), 0, size - bytes.size());
        }
        const wgpu::TexelCopyTextureInfo dst{.texture = tex};
        const wgpu::TexelCopyBufferLayout layout{.bytesPerRow = GxWordTextureRowBytes};
        const wgpu::Extent3D extent{GxWordTextureWidth, static_cast<uint32_t>(size / GxWordTextureRowBytes), 1};
        g_queue.WriteTexture(&dst, bytes.data(), size, &layout, &extent);
      };
      // Custom draws and encoder tasks can consume these buffers without going
      // through GX (or marking the vertex buffer as used).
      if (g_resources.vertexBuffer) writeBuf(g_resources.vertexBuffer, packet.verts);
      if (g_resources.storageBuffer) writeBuf(g_resources.storageBuffer, packet.storage);
      writeBuf(g_resources.uniformBuffer, packet.uniforms);
      writeBuf(g_resources.indexBuffer, packet.indices);
      const auto upBufT1 = std::chrono::steady_clock::now();
      webgpu::wayland_readback::g_upBufMsAcc += std::chrono::duration<double, std::milli>(upBufT1 - upT0).count();
      if (g_resources.wordBindGroups.size() > 1) {
        const uint32_t base = detail::word_group_base();
        const uint32_t g = detail::word_group_size();
        const bool vtxOnly = detail::word_alt_vtx_only();
        const bool gpuCopy = detail::word_alt_gpu_copy();
        if (gpuCopy) {
          uploadWords(g_resources.vertexWordSets[base], packet.verts);
          uploadWords(g_resources.arrayWordSets[base], packet.storage);
          wgpu::CommandEncoderDescriptor copyDesc{.label = "GX word copy"};
          auto copyEnc = g_device.CreateCommandEncoder(&copyDesc);
          const auto copyRows = [&](const wgpu::Texture& src, const wgpu::Texture& dst, size_t byteSize) {
            if (byteSize == 0) return;
            const uint32_t rows = static_cast<uint32_t>((byteSize + GxWordTextureRowBytes - 1) / GxWordTextureRowBytes);
            const wgpu::TexelCopyTextureInfo s{.texture = src};
            const wgpu::TexelCopyTextureInfo d{.texture = dst};
            const wgpu::Extent3D ext{GxWordTextureWidth, rows, 1};
            copyEnc.CopyTextureToTexture(&s, &d, &ext);
          };
          for (uint32_t i = base + 1; i < base + g && i < g_resources.vertexWordSets.size(); ++i) {
            copyRows(g_resources.vertexWordSets[base], g_resources.vertexWordSets[i], packet.verts.size());
            if (!vtxOnly) {
              copyRows(g_resources.arrayWordSets[base], g_resources.arrayWordSets[i], packet.storage.size());
            }
          }
          const auto copyBuf = copyEnc.Finish();
          g_queue.Submit(1, &copyBuf);
        } else {
          for (uint32_t i = base; i < base + g && i < g_resources.vertexWordSets.size(); ++i) {
            uploadWords(g_resources.vertexWordSets[i], packet.verts);
            if (!vtxOnly || i == base) {
              uploadWords(g_resources.arrayWordSets[i], packet.storage);
            }
          }
        }
      } else {
        uploadWords(g_resources.vertexWords, packet.verts);
        uploadWords(g_resources.arrayWords, packet.storage);
      }
      const auto upTexT1 = std::chrono::steady_clock::now();
      webgpu::wayland_readback::g_upTexMsAcc += std::chrono::duration<double, std::milli>(upTexT1 - upBufT1).count();
    } else {
      g_stagingBuffers[stagingSlot].Unmap();
      g_mappingStates[stagingSlot].store(BufferMapState::Unmapped, std::memory_order_release);
    }
    const auto upT1 = std::chrono::steady_clock::now();
    webgpu::wayland_readback::g_uploadMsAcc += std::chrono::duration<double, std::milli>(upT1 - upT0).count();
    auto encoder = std::move(packet.encoder);
    const auto stats = packet.stats;
    auto afterSubmitCallbacks = std::move(packet.afterSubmitCallbacks);
    packet = {};
    g_resources.stats.drawCallCount = stats.drawCallCount;
    g_resources.stats.mergedDrawCallCount = stats.mergedDrawCallCount;
    g_resources.stats.lastVertSize = stats.lastVertSize;
    g_resources.stats.lastUniformSize = stats.lastUniformSize;
    g_resources.stats.lastIndexSize = stats.lastIndexSize;
    g_resources.stats.lastStorageSize = stats.lastStorageSize;
    g_resources.stats.lastTextureUploadSize = stats.lastTextureUploadSize;
    if (callback) {
      callback(encoder, std::move(afterSubmitCallbacks));
    }
    g_frameSlots.release(frameSlot);
    const auto peT0 = std::chrono::steady_clock::now();
    expire_cached_bind_groups();
    if (g_useCpuStaging) {
      g_stagingSlots.release(stagingSlot);
    } else {
      map_staging_buffer(stagingSlot, true);
    }
    // CPU staging does not map asynchronously, but other Dawn callbacks still
    // need event processing even when the render worker never goes idle.
    process_events();
    const auto peT1 = std::chrono::steady_clock::now();
    webgpu::wayland_readback::g_procEvMsAcc += std::chrono::duration<double, std::milli>(peT1 - peT0).count();
  });
}

uint32_t current_frame() noexcept { return g_frameIndex; }

void after_submit() noexcept { depth_peek::after_submit(); }

void gpu_synchronize() { render_worker::synchronize(); }

void synchronize() { render_worker::synchronize(); }

void after_present() noexcept {
  const auto now = PresentClock::now();
  const int64_t nowNs = timestamp_ns(now);
  const int64_t previousPresentNs = g_lastPresentNs.exchange(nowNs, std::memory_order_acq_rel);
  if (previousPresentNs != 0) {
    update_ema(g_presentPeriodNs, nowNs - previousPresentNs);
    const double presentPeriodMs = static_cast<double>(g_presentPeriodNs.load(std::memory_order_acquire)) / 1'000'000.0;
    TracyPlot("aurora: presentPeriodMs", presentPeriodMs);
  }
  std::lock_guard lock{g_presentStatsMutex};
  g_presentTimes.push_back(now);
  prune_present_times(now);
}

float calculate_fps() noexcept {
  const auto now = PresentClock::now();
  std::lock_guard lock{g_presentStatsMutex};
  prune_present_times(now);
  if (g_presentTimes.size() < 2) {
    return 0.f;
  }

  const auto elapsed = std::chrono::duration<float>(g_presentTimes.back() - g_presentTimes.front()).count();
  if (elapsed <= 0.f) {
    return 0.f;
  }
  return static_cast<float>(g_presentTimes.size() - 1) / elapsed;
}
} // namespace aurora::gfx

const AuroraStats* aurora_get_stats() { return &aurora::gfx::detail::resources().stats; }
float aurora_get_fps() { return aurora::gfx::calculate_fps(); }
