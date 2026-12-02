#include "pipeline.hpp"

#include "../gfx/encoding.hpp"
#include "../gfx/resources.hpp"
#include "../gfx/pipeline_cache.hpp"
#include "../gfx/resource_cache.hpp"

#include "gx_fmt.hpp"
#include "shader_info.hpp"

#include <cstring>
#include <tracy/Tracy.hpp>

namespace aurora::gx {

gfx::CompiledPipeline create_pipeline(const PipelineConfig& config, const gfx::RenderTargetLayout& layout) {
  ZoneScoped;
  const auto hash = xxh3_hash(layout.key, xxh3_hash(config, static_cast<HashType>(gfx::ShaderType::GX)));
  const auto create = [&](const PipelineOptions& options, const char* passName) {
    const auto shader = build_shader(config.shaderConfig, layout, options.dstAlphaMode);
    const auto label = fmt::format("GX Pipeline {:x} {}", hash, passName);
    return build_pipeline(config, layout, options, {}, shader, label.c_str());
  };

  PipelineOptions options{
      .colorUpdate = config.colorUpdate,
      .alphaUpdate = config.alphaUpdate,
      .depthUpdate = config.depthUpdate,
  };
  gfx::CompiledPipeline pipeline;
  if (config.alphaUpdate && config.dstAlpha != UINT32_MAX && config.dstAlpha != 0) {
    const auto usesSourceAlpha = [](GXBlendFactor factor) {
      return factor == GX_BL_SRCALPHA || factor == GX_BL_INVSRCALPHA;
    };
    const bool needsSourceAlpha = config.colorUpdate && config.blendMode == GX_BM_BLEND &&
                                  (usesSourceAlpha(config.blendFacSrc) || usesSourceAlpha(config.blendFacDst));
    if (!needsSourceAlpha) {
      options.dstAlphaMode = DstAlphaMode::Replace;
    } else if (webgpu::g_dualSourceBlendingSupported && layout.colorAttachmentCount == 1) {
      options.dstAlphaMode = DstAlphaMode::DualSource;
    } else {
      // Write alpha before RGB, no depth write
      auto alpha = options;
      alpha.dstAlphaMode = DstAlphaMode::Replace;
      alpha.colorUpdate = false;
      alpha.depthUpdate = false;
      pipeline.prepass = create(alpha, "alpha");
      if (!pipeline.prepass) {
        return {};
      }
      options.alphaUpdate = false;
    }
  }
  pipeline.main = create(options, "main");
  if (!pipeline.main) {
    return {};
  }
  return pipeline;
}

namespace {
gfx::PipelineRef g_lastPipelineRef = 0;
gfx::CompiledPipeline g_lastCompiled{};
gfx::BindGroupRef g_lastTexBgRef = 0;
uint32_t g_lastUniformOffset = UINT32_MAX;
DrawImmediateData g_lastImm{};
bool g_hasLastImm = false;
uint32_t g_lastDstAlpha = UINT32_MAX;
bool g_indexBufferBound = false;
} // namespace

void reset_pass_state(bool clearPipelineCache) noexcept {
  if (clearPipelineCache) {
    g_lastPipelineRef = 0;
    g_lastCompiled = {};
  }
  g_lastTexBgRef = 0;
  g_lastUniformOffset = UINT32_MAX;
  g_hasLastImm = false;
  g_lastDstAlpha = UINT32_MAX;
  g_indexBufferBound = false;
}

void render(const DrawData& data, const wgpu::RenderPassEncoder& pass) {
  if (data.pipeline != g_lastPipelineRef) {
    gfx::CompiledPipeline fetched;
    if (!gfx::get_pipeline(data.pipeline, fetched)) {
      return;
    }
    g_lastPipelineRef = data.pipeline;
    g_lastCompiled = std::move(fetched);
  }
  const auto& pipeline = g_lastCompiled;
  gfx::detail::before_gx_draw(data.pipeline, pass);
  const auto& resources = gfx::detail::resources();
  if (!g_hasLastImm || std::memcmp(&g_lastImm, &data.immediateData, sizeof(data.immediateData)) != 0) {
    pass.SetImmediates(0, &data.immediateData, sizeof(data.immediateData));
    g_lastImm = data.immediateData;
    g_hasLastImm = true;
  }
  if (data.uniformRange.offset != g_lastUniformOffset) {
    const std::array offsets{data.uniformRange.offset};
    pass.SetBindGroup(1, resources.uniformBindGroup, offsets.size(), offsets.data());
    g_lastUniformOffset = data.uniformRange.offset;
  }
  if (data.bindGroups.textureBindGroup && data.bindGroups.textureBindGroup != g_lastTexBgRef) {
    pass.SetBindGroup(2, gfx::find_bind_group(data.bindGroups.textureBindGroup));
    g_lastTexBgRef = data.bindGroups.textureBindGroup;
  }
  if (data.indexCount != 0 && !g_indexBufferBound) {
    pass.SetIndexBuffer(resources.indexBuffer, wgpu::IndexFormat::Uint16, 0, gfx::IndexBufferSize);
    g_indexBufferBound = true;
  }
  if (data.dstAlpha != UINT32_MAX && data.dstAlpha != g_lastDstAlpha) {
    const wgpu::Color color{0.f, 0.f, 0.f, data.dstAlpha / 255.f};
    pass.SetBlendConstant(&color);
    g_lastDstAlpha = data.dstAlpha;
  }
  const auto draw = [&] {
    if (data.indexCount == 0) {
      pass.Draw(data.vtxCount, data.instanceCount);
    } else {
      pass.DrawIndexed(data.indexCount, data.instanceCount, data.idxRange.offset >> 1);
    }
  };
  if (pipeline.prepass) {
    gfx::bind_pipeline(pipeline.prepass, pass);
    draw();
    if (gfx::detail::between_gx_prepass(pass)) {
      pass.SetImmediates(0, &data.immediateData, sizeof(data.immediateData));
      g_lastImm = data.immediateData;
      g_hasLastImm = true;
      if (data.indexCount != 0) {
        pass.SetIndexBuffer(resources.indexBuffer, wgpu::IndexFormat::Uint16, 0, gfx::IndexBufferSize);
        g_indexBufferBound = true;
      }
      const std::array offsets{data.uniformRange.offset};
      pass.SetBindGroup(1, resources.uniformBindGroup, offsets.size(), offsets.data());
      g_lastUniformOffset = data.uniformRange.offset;
      if (data.bindGroups.textureBindGroup) {
        pass.SetBindGroup(2, gfx::find_bind_group(data.bindGroups.textureBindGroup));
        g_lastTexBgRef = data.bindGroups.textureBindGroup;
      }
    }
  }
  gfx::bind_pipeline(pipeline.main, pass);
  draw();
}

} // namespace aurora::gx
