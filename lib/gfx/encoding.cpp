#include "encoding.hpp"

#include "frame.hpp"

#include "clear.hpp"
#include "depth_peek.hpp"
#include "pipeline_cache.hpp"
#include "tex_copy_conv.hpp"
#include "tex_palette_conv.hpp"
#include "../gx/gx.hpp"
#include "../gx/pipeline.hpp"
#ifdef AURORA_ENABLE_RMLUI
#include "../rmlui/pipeline.hpp"
#endif
#include "../webgpu/gpu.hpp"
#include "../webgpu/gpu_prof.hpp"
#include "../webgpu/wayland_readback.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include <absl/container/flat_hash_map.h>
#include <SDL3/SDL_hints.h>
#include <tracy/Tracy.hpp>

namespace aurora::gfx {
using namespace detail;
using webgpu::g_device;
using webgpu::g_queue;

namespace {
constexpr Module Log{"aurora::gfx"};
WGPURenderPipeline g_currentPipeline = nullptr;

void apply_viewport(const wgpu::RenderPassEncoder& pass, const Viewport& vp) {
  const float minDepth = gx::UseReversedZ ? 1.f - vp.zfar : vp.znear;
  const float maxDepth = gx::UseReversedZ ? 1.f - vp.znear : vp.zfar;
  pass.SetViewport(vp.left, vp.top, vp.width, vp.height, minDepth, maxDepth);
}

void apply_scissor(const wgpu::RenderPassEncoder& pass, const ClipRect& sc, const wgpu::Extent3D& size) {
  const auto x = std::clamp(static_cast<uint32_t>(sc.x), 0u, size.width);
  const auto y = std::clamp(static_cast<uint32_t>(sc.y), 0u, size.height);
  const auto w = std::clamp(static_cast<uint32_t>(sc.width), 0u, size.width - x);
  const auto h = std::clamp(static_cast<uint32_t>(sc.height), 0u, size.height - y);
  pass.SetScissorRect(x, y, w, h);
}

DrawContext make_draw_context(const RenderPass& passInfo) {
  auto& res = resources();
  return {
      .device = g_device,
      .queue = g_queue,
      .vertexBuffer = res.vertexBuffer,
      .indexBuffer = res.indexBuffer,
      .uniformBuffer = res.uniformBuffer,
      .storageBuffer = res.storageBuffer,
      .layout = passInfo.target_layout(),
  };
}

void render_custom_draw(const CustomDrawCommand& draw, const wgpu::RenderPassEncoder& pass,
                        const RenderPass& passInfo) {
  const auto drawType = find_runtime_draw_type(draw.type);
  if (!drawType) {
    // Unregistered between record and replay; the command is a no-op.
    return;
  }

  const auto context = make_draw_context(passInfo);
  drawType->draw(context, pass, draw.payload.data(), draw.payloadSize, drawType->userdata);
}

void execute_encoder_task(wgpu::CommandEncoder& cmd, FramePacket& frame, const EncoderTask& task) {
  const auto taskType = find_runtime_encoder_task_type(task.type);
  if (!taskType) {
    // Unregistered between record and encode; the task is a no-op.
    return;
  }

  auto& res = resources();
  const EncoderTaskContext context{
      .device = g_device,
      .queue = g_queue,
      .vertexBuffer = res.vertexBuffer,
      .indexBuffer = res.indexBuffer,
      .uniformBuffer = res.uniformBuffer,
      .storageBuffer = res.storageBuffer,
  };
  taskType->callback(context, cmd, task.payload.data(), task.payloadSize, taskType->userdata);
  if (taskType->afterSubmit != nullptr) {
    const auto payload = task.payload;
    const auto payloadSize = task.payloadSize;
    const auto callback = taskType->afterSubmit;
    const auto userdata = taskType->userdata;
    frame.afterSubmitCallbacks.emplace_back([payload, payloadSize, callback, userdata] {
      const EncoderTaskCompletionContext completionContext{
          .device = g_device,
          .queue = g_queue,
      };
      callback(completionContext, payload.data(), payloadSize, userdata);
    });
  }
}

struct DummyBarrierState {
  wgpu::BindGroupLayout bgLayout;
  wgpu::BindGroup bg;
  wgpu::PipelineLayout pipeLayout;
  wgpu::Texture tex;
  wgpu::Sampler sampler;
  absl::flat_hash_map<HashType, wgpu::RenderPipeline> pipelines;
};

DummyBarrierState& dummy_barrier_state() {
  static DummyBarrierState state;
  return state;
}

const RenderTargetLayout* g_currentPassLayout = nullptr;
PipelineRef g_prevGxPipeline = 0;
bool g_lastDrawWasGx = false;
uint32_t g_wordFrame = 0;
uint32_t g_wordBase = 0;
uint32_t g_wordAlt = 0;

const wgpu::BindGroup& current_static_bg() {
  auto& res = resources();
  if (res.wordBindGroups.size() > 1) {
    return res.wordBindGroups[g_wordBase + g_wordAlt];
  }
  return res.staticBindGroup;
}

void alternate_word_set(const wgpu::RenderPassEncoder& pass) {
  const uint32_t g = word_group_size();
  if (g <= 1) return;
  g_wordAlt = (g_wordAlt + 1) % g;
  webgpu::wayland_readback::g_splitCountAcc++;
  pass.SetBindGroup(0, current_static_bg());
}

wgpu::RenderPipeline get_dummy_barrier_pipeline(const RenderTargetLayout& layout, bool useNoopBlend) {
  auto& st = dummy_barrier_state();
  const HashType key = layout.key ^ (useNoopBlend ? 0x9e3779b97f4a7c15ull : 0ull);
  auto it = st.pipelines.find(key);
  if (it != st.pipelines.end()) return it->second;

  if (!st.tex) {
    const wgpu::TextureDescriptor td{
        .label = "Mali dummy barrier tex",
        .usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst,
        .dimension = wgpu::TextureDimension::e2D,
        .size = {1, 1, 1},
        .format = wgpu::TextureFormat::RGBA8Unorm,
    };
    st.tex = g_device.CreateTexture(&td);
    const uint32_t zero = 0;
    const wgpu::TexelCopyTextureInfo dst{.texture = st.tex};
    const wgpu::TexelCopyBufferLayout ly{.bytesPerRow = 4};
    const wgpu::Extent3D ext{1, 1, 1};
    g_queue.WriteTexture(&dst, &zero, 4, &ly, &ext);
    const wgpu::SamplerDescriptor sd{.label = "Mali dummy barrier sampler"};
    st.sampler = g_device.CreateSampler(&sd);
    const std::array bglEntries{
        wgpu::BindGroupLayoutEntry{
            .binding = 0,
            .visibility = wgpu::ShaderStage::Vertex | wgpu::ShaderStage::Fragment,
            .texture = {.sampleType = wgpu::TextureSampleType::Float, .viewDimension = wgpu::TextureViewDimension::e2D},
        },
        wgpu::BindGroupLayoutEntry{
            .binding = 1,
            .visibility = wgpu::ShaderStage::Vertex | wgpu::ShaderStage::Fragment,
            .texture = {.sampleType = wgpu::TextureSampleType::Float, .viewDimension = wgpu::TextureViewDimension::e2D},
        },
        wgpu::BindGroupLayoutEntry{
            .binding = 2,
            .visibility = wgpu::ShaderStage::Fragment,
            .sampler = {.type = wgpu::SamplerBindingType::Filtering},
        },
    };
    const wgpu::BindGroupLayoutDescriptor bgld{
        .label = "Mali dummy barrier BGL",
        .entryCount = bglEntries.size(),
        .entries = bglEntries.data(),
    };
    st.bgLayout = g_device.CreateBindGroupLayout(&bgld);
    const auto view = st.tex.CreateView();
    const std::array bgEntries{
        wgpu::BindGroupEntry{.binding = 0, .textureView = view},
        wgpu::BindGroupEntry{.binding = 1, .textureView = view},
        wgpu::BindGroupEntry{.binding = 2, .sampler = st.sampler},
    };
    const wgpu::BindGroupDescriptor bgd{
        .label = "Mali dummy barrier BG",
        .layout = st.bgLayout,
        .entryCount = bgEntries.size(),
        .entries = bgEntries.data(),
    };
    st.bg = g_device.CreateBindGroup(&bgd);
    const std::array bgls{st.bgLayout, st.bgLayout, st.bgLayout};
    const wgpu::PipelineLayoutDescriptor pld{
        .label = "Mali dummy barrier PL",
        .bindGroupLayoutCount = bgls.size(),
        .bindGroupLayouts = bgls.data(),
    };
    st.pipeLayout = g_device.CreatePipelineLayout(&pld);
  }

  std::string code = R"(
@group(0) @binding(0) var t0: texture_2d<f32>;
@group(0) @binding(1) var t1: texture_2d<f32>;
@group(2) @binding(0) var t2: texture_2d<f32>;
@group(2) @binding(2) var s2: sampler;
@vertex fn vs(@builtin(vertex_index) vid: u32) -> @builtin(position) vec4f {
  let a = textureLoad(t0, vec2i(0, 0), 0).x + textureLoad(t1, vec2i(0, 0), 0).x;
  var p = array<vec2f, 3>(vec2f(-1.0, -1.0), vec2f(-0.995, -1.0), vec2f(-1.0, -0.995));
  return vec4f(p[vid] + vec2f(a * 0.0), 0.0, 1.0);
}
)";
  if (layout.colorAttachmentCount > 0) {
    code += "struct Out {\n";
    for (uint32_t i = 0; i < layout.colorAttachmentCount; ++i) {
      code += fmt::format("  @location({}) c{}: vec4f,\n", i, i);
    }
    code += "};\n@fragment fn fs() -> Out {\n  let v = textureSample(t2, s2, vec2f(0.5, 0.5)) * 0.0;\n  var o: Out;\n";
    for (uint32_t i = 0; i < layout.colorAttachmentCount; ++i) {
      code += fmt::format("  o.c{} = v;\n", i);
    }
    code += "  return o;\n}\n";
  }
  wgpu::ShaderSourceWGSL wgsl{};
  wgsl.code = code.c_str();
  wgpu::ShaderModuleDescriptor smDesc{.nextInChain = &wgsl, .label = "Mali dummy barrier"};
  auto shader = g_device.CreateShaderModule(&smDesc);
  const wgpu::BlendState noopBlend{
      .color = {.operation = wgpu::BlendOperation::Add,
                .srcFactor = wgpu::BlendFactor::Zero,
                .dstFactor = wgpu::BlendFactor::One},
      .alpha = {.operation = wgpu::BlendOperation::Add,
                .srcFactor = wgpu::BlendFactor::Zero,
                .dstFactor = wgpu::BlendFactor::One},
  };
  std::array<wgpu::ColorTargetState, MaxColorAttachments> targets{};
  for (uint32_t i = 0; i < layout.colorAttachmentCount; ++i) {
    targets[i] = {
        .format = layout.colorAttachments[i].format,
        .blend = useNoopBlend ? &noopBlend : nullptr,
        .writeMask = useNoopBlend ? wgpu::ColorWriteMask::All : wgpu::ColorWriteMask::None,
    };
  }
  wgpu::FragmentState frag{
      .module = shader,
      .entryPoint = "fs",
      .targetCount = layout.colorAttachmentCount,
      .targets = targets.data(),
  };
  wgpu::DepthStencilState ds{};
  const wgpu::DepthStencilState* dsPtr = nullptr;
  if (layout.depthStencilFormat != wgpu::TextureFormat::Undefined) {
    ds = {.format = layout.depthStencilFormat,
          .depthWriteEnabled = wgpu::OptionalBool::False,
          .depthCompare = wgpu::CompareFunction::Always};
    dsPtr = &ds;
  }
  wgpu::RenderPipelineDescriptor desc{
      .label = "Mali dummy barrier pipeline",
      .layout = st.pipeLayout,
      .vertex = {.module = shader, .entryPoint = "vs"},
      .primitive = {.topology = wgpu::PrimitiveTopology::TriangleList},
      .depthStencil = dsPtr,
      .multisample = {.count = layout.sampleCount},
      .fragment = layout.colorAttachmentCount > 0 ? &frag : nullptr,
  };
  auto pipe = g_device.CreateRenderPipeline(&desc);
  st.pipelines.emplace(key, pipe);
  return pipe;
}

int pass_draw_cap() {
  static const int cap = [] {
    if (const char* s = SDL_GetHint("AURORA_GX_PASS_CAP")) return std::atoi(s);
    return 0;
  }();
  return webgpu::g_gxTextureFetch ? cap : 0;
}

size_t pass_draw_count(const RenderPass& info) {
  return std::count_if(info.commands.begin(), info.commands.end(), [](const auto& cmd) {
    return cmd.type == CommandType::Draw && cmd.data.draw.encoder != nullptr;
  });
}

void set_segment_stores(const RenderPass& info,
                        std::array<wgpu::RenderPassColorAttachment, MaxColorAttachments>& attachments,
                        wgpu::RenderPassDepthStencilAttachment& depth, bool intermediate) {
  for (uint32_t i = 0; i < info.colorAttachmentCount; ++i) {
    attachments[i].storeOp = intermediate ? wgpu::StoreOp::Store : info.colorAttachments[i].storeOp;
  }
  if (info.hasDepth) depth.depthStoreOp = intermediate ? wgpu::StoreOp::Store : info.depthStoreOp;
  if (info.hasStencil) depth.stencilStoreOp = intermediate ? wgpu::StoreOp::Store : info.stencilStoreOp;
}

void render_pass(wgpu::CommandEncoder& encoder, wgpu::RenderPassEncoder& pass,
                 const wgpu::RenderPassDescriptor& initialDesc,
                 std::array<wgpu::RenderPassColorAttachment, MaxColorAttachments>& attachments,
                 wgpu::RenderPassDepthStencilAttachment& depthStencilAttachment,
                 FramePacket& frame, RenderPass& passInfo) {
  ZoneScoped;
  const int maxDrawsPerPass = pass_draw_cap();
  size_t remainingDraws = pass_draw_count(passInfo);
  const auto passLayout = passInfo.target_layout();
  g_currentPassLayout = &passLayout;
  g_prevGxPipeline = 0;
  g_currentPipeline = nullptr;
  gx::reset_pass_state(true);
  int drawsInPass = 0;
#ifdef AURORA_GFX_DEBUG_GROUPS
  std::vector<std::string> lastDebugGroupStack;
#endif
  Viewport currentViewport{};
  ClipRect currentScissor{};
  bool hasViewport = false;
  bool hasScissor = false;
  const auto restoreRasterState = [&] {
    const auto& size = passInfo.colorAttachments[SceneColorAttachmentIndex].size;
    if (hasViewport) {
      apply_viewport(pass, currentViewport);
    } else if (passInfo.colorAttachmentCount > 0) {
      pass.SetViewport(0, 0, static_cast<float>(size.width), static_cast<float>(size.height), 0, 1);
    }
    if (hasScissor) {
      apply_scissor(pass, currentScissor, size);
    } else if (passInfo.colorAttachmentCount > 0) {
      pass.SetScissorRect(0, 0, size.width, size.height);
    }
  };

  // Bind bind group for the whole pass
  pass.SetBindGroup(0, current_static_bg());
  pass.SetBindGroup(2, gx::g_emptyTextureBindGroup);

  for (auto& cmd : passInfo.commands) {
#ifdef AURORA_GFX_DEBUG_GROUPS
    {
      size_t firstDiff = lastDebugGroupStack.size();
      for (size_t i = 0; i < lastDebugGroupStack.size(); ++i) {
        if (i >= cmd.debugGroupStack.size() || cmd.debugGroupStack[i] != lastDebugGroupStack[i]) {
          firstDiff = i;
          break;
        }
      }
      for (size_t i = firstDiff; i < lastDebugGroupStack.size(); ++i) {
        pass.PopDebugGroup();
      }
      for (size_t i = firstDiff; i < cmd.debugGroupStack.size(); ++i) {
        pass.PushDebugGroup(cmd.debugGroupStack[i].c_str());
      }
      lastDebugGroupStack = cmd.debugGroupStack;
    }
#endif
    switch (cmd.type) {
    case CommandType::SetViewport: {
      const auto& vp = cmd.data.setViewport;
      apply_viewport(pass, vp);
      currentViewport = vp;
      hasViewport = true;
    } break;
    case CommandType::SetScissor: {
      const auto& sc = cmd.data.setScissor;
      apply_scissor(pass, sc, passInfo.colorAttachments[SceneColorAttachmentIndex].size);
      currentScissor = sc;
      hasScissor = true;
    } break;
    case CommandType::Draw: {
      auto& draw = cmd.data.draw;
      if (draw.encoder != nullptr) {
        if (webgpu::g_gxTextureFetch && maxDrawsPerPass > 0 && drawsInPass >= maxDrawsPerPass) {
#ifdef AURORA_GFX_DEBUG_GROUPS
          for (size_t i = 0; i < lastDebugGroupStack.size(); ++i) pass.PopDebugGroup();
#endif
          pass.End();
          set_segment_stores(passInfo, attachments, depthStencilAttachment,
                             remainingDraws > static_cast<size_t>(maxDrawsPerPass));
          for (uint32_t i = 0; i < passInfo.colorAttachmentCount; ++i) {
            attachments[i].loadOp = wgpu::LoadOp::Load;
          }
          if (passInfo.depthStencilView) {
            if (passInfo.hasDepth) depthStencilAttachment.depthLoadOp = wgpu::LoadOp::Load;
            if (passInfo.hasStencil) depthStencilAttachment.stencilLoadOp = wgpu::LoadOp::Load;
          }
          auto continuationDesc = initialDesc;
          // The original timestamp query slots may only be written once.
          continuationDesc.timestampWrites = nullptr;
          pass = encoder.BeginRenderPass(&continuationDesc);
#ifdef AURORA_GFX_DEBUG_GROUPS
          for (const auto& group : lastDebugGroupStack) pass.PushDebugGroup(group.c_str());
#endif
          g_currentPipeline = nullptr;
          g_prevGxPipeline = 0;
          gx::reset_pass_state(false);
          pass.SetBindGroup(0, current_static_bg());
          pass.SetBindGroup(2, gx::g_emptyTextureBindGroup);
          restoreRasterState();
          drawsInPass = 0;
        }
        --remainingDraws;
        g_lastDrawWasGx = false;
        draw.encoder(draw.payload.data(), pass, passInfo);
        drawsInPass++;
        if (!g_lastDrawWasGx) {
          g_prevGxPipeline = 0;
          g_currentPipeline = nullptr;
          gx::reset_pass_state(false);
          pass.SetBindGroup(0, current_static_bg());
          pass.SetBindGroup(2, gx::g_emptyTextureBindGroup);
          restoreRasterState();
        }
      }
    } break;
    case CommandType::CustomDraw: {
      render_custom_draw(cmd.data.customDraw, pass, passInfo);
      g_currentPipeline = nullptr;
      g_prevGxPipeline = 0;
      gx::reset_pass_state(false);
      pass.SetBindGroup(0, current_static_bg());
      pass.SetBindGroup(2, gx::g_emptyTextureBindGroup);
      restoreRasterState();
    } break;
    case CommandType::DebugMarker: {
#if defined(AURORA_GFX_DEBUG_GROUPS)
      pass.InsertDebugMarker(wgpu::StringView(frame.debugMarkers[cmd.data.debugMarkerIndex]));
#endif
    } break;
    }
  }

#ifdef AURORA_GFX_DEBUG_GROUPS
  for (size_t i = 0; i < lastDebugGroupStack.size(); ++i) {
    pass.PopDebugGroup();
  }
#endif
  g_currentPassLayout = nullptr;
  g_prevGxPipeline = 0;
  gx::reset_pass_state(true);
}

void render(wgpu::CommandEncoder& cmd, FramePacket& frame, RenderPass& passInfo, uint32_t passIndex) {
  ZoneScoped;
  if (!passInfo.sealed) {
    return;
  }

  for (const auto& conv : passInfo.paletteConvs) {
    tex_palette_conv::run(cmd, conv);
  }
  if (passInfo.discardable) {
    // This pass has no effect and can be safely discarded (e.g. an empty EFB segment between two back-to-back pass
    // breaks, or an unresolved offscreen pass).
    return;
  }

  std::array<wgpu::RenderPassColorAttachment, MaxColorAttachments> attachments{};
  for (uint32_t i = 0; i < passInfo.colorAttachmentCount; ++i) {
    const auto& source = passInfo.colorAttachments[i];
    attachments[i] = {
        .view = source.view,
        .resolveTarget = source.resolveView,
        .loadOp = source.loadOp != wgpu::LoadOp::Undefined ? source.loadOp
                                                           : (source.clear ? wgpu::LoadOp::Clear : wgpu::LoadOp::Load),
        .storeOp = source.storeOp,
        .clearValue =
            {
                .r = source.clearValue.x(),
                .g = source.clearValue.y(),
                .b = source.clearValue.z(),
                .a = source.clearValue.w(),
            },
    };
  }
  wgpu::RenderPassDepthStencilAttachment depthStencilAttachment{};
  const wgpu::RenderPassDepthStencilAttachment* depthStencilAttachmentPtr = nullptr;
  if (passInfo.depthStencilView) {
    depthStencilAttachment = {
        .view = passInfo.depthStencilView,
        .depthLoadOp = passInfo.hasDepth ? (passInfo.depthLoadOp != wgpu::LoadOp::Undefined
                                                ? passInfo.depthLoadOp
                                                : (passInfo.clearDepth ? wgpu::LoadOp::Clear : wgpu::LoadOp::Load))
                                         : wgpu::LoadOp::Undefined,
        .depthStoreOp = passInfo.hasDepth ? passInfo.depthStoreOp : wgpu::StoreOp::Undefined,
        .depthClearValue = passInfo.clearDepthValue,
        .stencilLoadOp = passInfo.hasStencil ? passInfo.stencilLoadOp : wgpu::LoadOp::Undefined,
        .stencilStoreOp = passInfo.hasStencil ? passInfo.stencilStoreOp : wgpu::StoreOp::Undefined,
        .stencilClearValue = passInfo.stencilClearValue,
    };
    depthStencilAttachmentPtr = &depthStencilAttachment;
  }
  const auto label = passInfo.label.empty() ? fmt::format("Render pass {}", passIndex)
                                            : fmt::format("{} {}", passInfo.label, passIndex);
  static const bool dumpPasses = SDL_GetHintBoolean("AURORA_DUMP_PASSES", false);
  if (dumpPasses && frame.frameIndex == 300) {
    const auto sz = passInfo.colorAttachmentCount > 0 ? passInfo.colorAttachments[0].size : wgpu::Extent3D{};
    const auto rsz = passInfo.resolveTarget ? passInfo.resolveTarget->size : wgpu::Extent3D{};
    Log.info("PASS[{}] '{}' {}x{} ca={} depth={} cmds={} load={} dload={} dstore={} res={}({}x{} fmt={}) snapC={} snapD={}",
             passIndex, label, sz.width, sz.height, passInfo.colorAttachmentCount, passInfo.hasDepth ? 1 : 0,
             passInfo.commands.size(), static_cast<int>(attachments[0].loadOp),
             static_cast<int>(depthStencilAttachment.depthLoadOp),
             static_cast<int>(depthStencilAttachment.depthStoreOp),
             passInfo.resolveTarget ? 1 : 0, rsz.width, rsz.height, static_cast<int>(passInfo.resolveFormat),
             passInfo.snapshotColorDst ? 1 : 0, passInfo.snapshotDepthDst ? 1 : 0);
  }
  const wgpu::RenderPassDescriptor renderPassDescriptor{
      .label = label.c_str(),
      .colorAttachmentCount = passInfo.colorAttachmentCount,
      .colorAttachments = attachments.data(),
      .depthStencilAttachment = depthStencilAttachmentPtr,
      .timestampWrites = webgpu::gpu_prof::pass_writes(label),
  };

  const int cap = pass_draw_cap();
  set_segment_stores(passInfo, attachments, depthStencilAttachment,
                     cap > 0 && pass_draw_count(passInfo) > static_cast<size_t>(cap));
  auto pass = cmd.BeginRenderPass(&renderPassDescriptor);
  render_pass(cmd, pass, renderPassDescriptor, attachments, depthStencilAttachment, frame, passInfo);
  pass.End();

  if (passInfo.captureDepthSnapshot) {
    depth_peek::encode_frame_snapshot(cmd, passInfo.copySourceDepthView,
                                      passInfo.colorAttachments[SceneColorAttachmentIndex].size, passInfo.msaaSamples);
  }

  if (passInfo.resolveTarget) {
    const auto& dstSize = passInfo.resolveTarget->size;
    const bool needsConversion = tex_copy_conv::needs_conversion(passInfo.resolveFormat);
    const bool needsScaling = dstSize.width != static_cast<uint32_t>(passInfo.resolveRect.width) ||
                              dstSize.height != static_cast<uint32_t>(passInfo.resolveRect.height);
    const bool isDepth = gx::is_depth_format(passInfo.resolveFormat);
    if (isDepth && passInfo.msaaSamples > 1) {
      Log.fatal("Depth tex copies from multisampled EFB targets are not supported");
    }
    const tex_copy_conv::ConvRequest convReq{
        .fmt = passInfo.resolveFormat,
        .srcFmt = passInfo.resolveSourceFormat,
        .srcView = isDepth ? passInfo.copySourceDepthView : passInfo.copySourceView,
        .uniformRange = passInfo.resolveUniformRange,
        .dst = passInfo.resolveTarget,
        .sampleFilter = needsScaling ? tex_copy_conv::SampleFilter::Linear : tex_copy_conv::SampleFilter::Nearest,
    };
    const bool needsOpaqueAlpha = !isDepth && !gx::efb_has_alpha(convReq.srcFmt);
    const bool sameFormat =
        passInfo.resolveTarget->format == passInfo.colorAttachments[SceneColorAttachmentIndex].format;
    if (needsConversion) {
      tex_copy_conv::run(cmd, convReq);
    } else if (needsScaling || needsOpaqueAlpha || !sameFormat) {
      tex_copy_conv::blit(cmd, convReq);
    } else {
      const webgpu::gpu_prof::Zone zone{cmd, "EFB copy"};
      const wgpu::TexelCopyTextureInfo src{
          .texture = passInfo.copySourceTexture,
          .origin =
              wgpu::Origin3D{
                  .x = static_cast<uint32_t>(passInfo.resolveRect.x),
                  .y = static_cast<uint32_t>(passInfo.resolveRect.y),
              },
      };
      const wgpu::TexelCopyTextureInfo dst{
          .texture = passInfo.resolveTarget->texture,
      };
      const wgpu::Extent3D size{
          .width = static_cast<uint32_t>(passInfo.resolveRect.width),
          .height = static_cast<uint32_t>(passInfo.resolveRect.height),
          .depthOrArrayLayers = 1,
      };
      cmd.CopyTextureToTexture(&src, &dst, &size);
    }
  }

  if (passInfo.snapshotColorDst) {
    const webgpu::gpu_prof::Zone zone{cmd, "Pass snapshot"};
    const wgpu::TexelCopyTextureInfo src{
        .texture = passInfo.copySourceTexture,
    };
    const wgpu::TexelCopyTextureInfo dst{
        .texture = passInfo.snapshotColorDst,
    };
    const wgpu::Extent3D size{
        .width = passInfo.colorAttachments[SceneColorAttachmentIndex].size.width,
        .height = passInfo.colorAttachments[SceneColorAttachmentIndex].size.height,
        .depthOrArrayLayers = 1,
    };
    cmd.CopyTextureToTexture(&src, &dst, &size);
  }
  if (passInfo.snapshotDepthDst) {
    tex_copy_conv::snapshot_depth(cmd, passInfo.copySourceDepthView, passInfo.msaaSamples, passInfo.snapshotDepthDst);
  }
  if (passInfo.snapshotNormalDst) {
    const webgpu::gpu_prof::Zone zone{cmd, "Normal snapshot"};
    const wgpu::TexelCopyTextureInfo src{
        .texture = passInfo.copySourceNormalTexture,
    };
    const wgpu::TexelCopyTextureInfo dst{
        .texture = passInfo.snapshotNormalDst,
    };
    const wgpu::Extent3D size{
        .width = passInfo.colorAttachments[SceneColorAttachmentIndex].size.width,
        .height = passInfo.colorAttachments[SceneColorAttachmentIndex].size.height,
        .depthOrArrayLayers = 1,
    };
    cmd.CopyTextureToTexture(&src, &dst, &size);
  }
}

constexpr uint64_t VertexStagingOffset = 0;
constexpr uint64_t UniformStagingOffset = VertexStagingOffset + VertexBufferSize;
constexpr uint64_t IndexStagingOffset = UniformStagingOffset + UniformBufferSize;
constexpr uint64_t StorageStagingOffset = IndexStagingOffset + IndexBufferSize;
constexpr uint64_t TextureUploadStagingOffset = StorageStagingOffset + StorageBufferSize;

constexpr uint32_t align_down_copy_offset(uint32_t value) noexcept { return value & ~3u; }

void copy_staging_buffer_range(wgpu::CommandEncoder& cmd, const FramePacket& frame, uint32_t& copied,
                               uint32_t highWater, uint64_t stagingOffset, const wgpu::Buffer& dst,
                               const wgpu::Texture& words = {}) {
  if (highWater <= copied) {
    return;
  }
  const uint32_t copyStart = align_down_copy_offset(copied);
  const uint32_t copyEnd = AURORA_ALIGN(highWater, 4);
  const auto& staging = staging_buffer(frame.stagingBuffer);
  cmd.CopyBufferToBuffer(staging, stagingOffset + copyStart, dst, copyStart, copyEnd - copyStart);
  if (words) {
    // Recopy a partial row if later operations extend the high-water mark into it.
    const uint32_t firstRow = copied / GxWordTextureRowBytes;
    const uint32_t endRow = (highWater + GxWordTextureRowBytes - 1) / GxWordTextureRowBytes;
    const wgpu::TexelCopyBufferInfo src{
        .layout = {.offset = stagingOffset + uint64_t{firstRow} * GxWordTextureRowBytes,
                   .bytesPerRow = GxWordTextureRowBytes},
        .buffer = staging,
    };
    const wgpu::TexelCopyTextureInfo tex{.texture = words, .origin = {0, firstRow, 0}};
    const wgpu::Extent3D size{GxWordTextureWidth, endRow - firstRow, 1};
    cmd.CopyBufferToTexture(&src, &tex, &size);
  }
  copied = highWater;
}

bool needs_staging_copy(const FramePacket& frame, const FrameOp& op) {
  const auto& highWater = op.highWater;
  if (highWater.verts > frame.copied.verts || highWater.uniforms > frame.copied.uniforms ||
      highWater.indices > frame.copied.indices || highWater.storage > frame.copied.storage) {
    return true;
  }
  if constexpr (UseTextureBuffer) {
    return op.textureUploads.size() > frame.copied.textureUploadCount;
  }
  return false;
}

void copy_staging_to_high_water(wgpu::CommandEncoder& cmd, FramePacket& frame, const FrameOp& op) {
  if (!needs_staging_copy(frame, op)) {
    return;
  }
  const webgpu::gpu_prof::Zone zone{cmd, "Staging copies"};
  const auto& highWater = op.highWater;
  auto& res = resources();
  if (use_cpu_staging()) {
    frame.copied.verts = highWater.verts;
    frame.copied.uniforms = highWater.uniforms;
    frame.copied.indices = highWater.indices;
    frame.copied.storage = highWater.storage;
  } else {
    copy_staging_buffer_range(cmd, frame, frame.copied.verts, highWater.verts, VertexStagingOffset,
                              res.vertexBuffer, res.vertexWords);
    copy_staging_buffer_range(cmd, frame, frame.copied.uniforms, highWater.uniforms, UniformStagingOffset,
                              res.uniformBuffer);
    copy_staging_buffer_range(cmd, frame, frame.copied.indices, highWater.indices, IndexStagingOffset, res.indexBuffer);
    copy_staging_buffer_range(cmd, frame, frame.copied.storage, highWater.storage, StorageStagingOffset,
                              res.storageBuffer, res.arrayWords);
  }

  if constexpr (UseTextureBuffer) {
    for (size_t i = frame.copied.textureUploadCount; i < op.textureUploads.size(); ++i) {
      const auto& item = *op.textureUploads[i];
      const uint32_t copyBytesPerRow = AURORA_ALIGN(item.layout.bytesPerRow, 256);
      if (use_cpu_staging() && !item.buffer) {
        // Queue writes would execute before all commands in this encoder, including
        // earlier render passes. Snapshot only this upload into a mapped copy source.
        // Recording already pads each row to 256 bytes, despite recording the
        // unpadded bytesPerRow in the layout. Do not repack it a second time.
        // The recording path currently reserves only one image per upload.
        AURORA_ASSERT(item.size.depthOrArrayLayers <= 1, "Layered staged texture uploads are not supported");
        const uint64_t size = uint64_t{copyBytesPerRow} * item.layout.rowsPerImage;
        const wgpu::BufferDescriptor desc{.label = "CPU texture upload",
                                          .usage = wgpu::BufferUsage::CopySrc,
                                          .size = size,
                                          .mappedAtCreation = true};
        auto staging = g_device.CreateBuffer(&desc);
        const uint8_t* src = cpu_staging_data(frame.stagingBuffer) + TextureUploadStagingOffset + item.layout.offset;
        std::memcpy(staging.GetMappedRange(0, size), src, size);
        staging.Unmap();
        const wgpu::TexelCopyBufferInfo buf{
            .layout = {.bytesPerRow = copyBytesPerRow, .rowsPerImage = item.layout.rowsPerImage},
            .buffer = staging,
        };
        cmd.CopyBufferToTexture(&buf, &item.tex, &item.size);
      } else {
        const wgpu::TexelCopyBufferInfo buf{
            .layout =
                wgpu::TexelCopyBufferLayout{
                    .offset = item.buffer ? item.layout.offset : item.layout.offset + TextureUploadStagingOffset,
                    .bytesPerRow = copyBytesPerRow,
                    .rowsPerImage = item.layout.rowsPerImage,
                },
            .buffer = item.buffer ? item.buffer : staging_buffer(frame.stagingBuffer),
        };
        cmd.CopyBufferToTexture(&buf, &item.tex, &item.size);
      }
    }
    frame.copied.textureUpload = highWater.textureUpload;
    frame.copied.textureUploadCount = op.textureUploads.size();
  }
}
} // namespace

namespace detail {
void encode_op(wgpu::CommandEncoder& cmd, FramePacket& frame, const FrameOp& op) {
  const auto encT0 = std::chrono::steady_clock::now();
  copy_staging_to_high_water(cmd, frame, op);
  switch (op.type) {
  case FrameOpType::RenderPass:
    if (op.renderPass != nullptr) {
      render(cmd, frame, *op.renderPass, op.index);
    }
    break;
  case FrameOpType::TextureCopy:
    if (op.textureCopy != nullptr) {
      const webgpu::gpu_prof::Zone zone{cmd, "Texture copy"};
      cmd.CopyTextureToTexture(&op.textureCopy->src, &op.textureCopy->dst, &op.textureCopy->size);
    }
    break;
  case FrameOpType::EncoderTask:
    if (op.encoderTask != nullptr) {
      execute_encoder_task(cmd, frame, *op.encoderTask);
    }
    break;
  }
  const auto encT1 = std::chrono::steady_clock::now();
  webgpu::wayland_readback::g_encodeMsAcc += std::chrono::duration<double, std::milli>(encT1 - encT0).count();
}
void emit_mali_barrier(const wgpu::RenderPassEncoder& pass) {
  if (!webgpu::g_gxTextureFetch || !g_currentPassLayout) return;
  webgpu::wayland_readback::g_splitCountAcc++;
  pass.SetPipeline(get_dummy_barrier_pipeline(*g_currentPassLayout, false));
  const auto& dummyBg = dummy_barrier_state().bg;
  pass.SetBindGroup(0, dummyBg);
  pass.SetBindGroup(1, dummyBg);
  pass.SetBindGroup(2, dummyBg);
  pass.Draw(3);
  pass.SetBindGroup(0, current_static_bg());
  pass.SetBindGroup(2, gx::g_emptyTextureBindGroup);
  g_currentPipeline = nullptr;
  gx::reset_pass_state(false);
}

void before_gx_draw(PipelineRef pipeline, const wgpu::RenderPassEncoder& pass) {
  static const bool barrierAll = SDL_GetHintBoolean("AURORA_GX_BARRIER_ALL", false);
  g_lastDrawWasGx = true;
  webgpu::wayland_readback::g_gxDrawCountAcc++;
  // Mali-G52 (libmali g13p0) hits slot 1 DATA_INVALID_FAULT when consecutive
  // executed GX draws in the same render pass reuse the same program/texture
  // bindings while fetching vertex data from textures. A zero-write 1-triangle
  // barrier draw with a dummy texture breaks that driver state-cache bug
  // without splitting the render pass.
  if (webgpu::g_gxTextureFetch && g_currentPassLayout) {
    const int mode = mali_wa_mode();
    const bool same = g_prevGxPipeline != 0 && (barrierAll || pipeline == g_prevGxPipeline);
    if (mode == 1 && same) {
      emit_mali_barrier(pass);
    } else if (mode == 2) {
      static const bool altAll = SDL_GetHintBoolean("AURORA_GX_ALT_ALL", false);
      if (altAll || same) {
        alternate_word_set(pass);
      }
    }
  }
  g_prevGxPipeline = pipeline;
}

bool between_gx_prepass(const wgpu::RenderPassEncoder& pass) {
  if (!webgpu::g_gxTextureFetch) return false;
  switch (mali_wa_mode()) {
  case 1:
    emit_mali_barrier(pass);
    return true;
  case 2:
    alternate_word_set(pass);
    return false;
  default:
    return false;
  }
}

int mali_wa_mode() noexcept {
  static const int mode = [] {
    const char* s = SDL_GetHint("AURORA_GX_MALI_WA");
    if (!s || !*s) return 2;
    const std::string v{s};
    if (v == "none" || v == "0") return 0;
    if (v == "alttex" || v == "2") return 2;
    return 1;
  }();
  return mode;
}

uint32_t word_set_count() noexcept {
  static const uint32_t count = [] {
    uint32_t n = mali_wa_mode() == 2 ? 4u : 1u;
    if (const char* s = SDL_GetHint("AURORA_GX_WORD_SETS")) {
      const int v = std::atoi(s);
      if (v >= 1 && v <= 8) n = static_cast<uint32_t>(v);
    }
    return n;
  }();
  return count;
}

uint32_t word_group_size() noexcept {
  static const uint32_t g = std::min(word_set_count(), mali_wa_mode() == 2 ? 2u : 1u);
  return g;
}

void begin_word_frame() noexcept {
  const uint32_t g = word_group_size();
  const uint32_t groups = std::max(1u, word_set_count() / g);
  g_wordBase = (g_wordFrame++ % groups) * g;
  g_wordAlt = 0;
}

uint32_t word_group_base() noexcept { return g_wordBase; }

bool word_alt_vtx_only() noexcept {
  static const bool v = SDL_GetHintBoolean("AURORA_GX_ALT_VTX_ONLY", true);
  return v;
}

bool word_alt_gpu_copy() noexcept {
  static const bool v = SDL_GetHintBoolean("AURORA_GX_ALT_GPU_COPY", false);
  return v;
}

void shutdown_encoding() {
  gx::reset_pass_state(true);
  auto& st = dummy_barrier_state();
  st.pipelines.clear();
  st.pipeLayout = {};
  st.bg = {};
  st.bgLayout = {};
  st.sampler = {};
  st.tex = {};
}
} // namespace detail

void bind_pipeline(const wgpu::RenderPipeline& pipeline, const wgpu::RenderPassEncoder& pass) {
  if (pipeline.Get() == g_currentPipeline) {
    return;
  }
  pass.SetPipeline(pipeline);
  g_currentPipeline = pipeline.Get();
}

bool bind_pipeline(PipelineRef ref, const wgpu::RenderPassEncoder& pass) {
  CompiledPipeline pipeline;
  if (!get_pipeline(ref, pipeline)) {
    return false;
  }
  AURORA_ASSERT(!pipeline.prepass, "Prepass pipelines require individual binding");
  bind_pipeline(pipeline.main, pass);
  return true;
}
} // namespace aurora::gfx
