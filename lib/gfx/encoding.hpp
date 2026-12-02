#pragma once

#include "frame_packet.hpp"

namespace aurora::gfx {

bool bind_pipeline(PipelineRef ref, const wgpu::RenderPassEncoder& pass);
void bind_pipeline(const wgpu::RenderPipeline& pipeline, const wgpu::RenderPassEncoder& pass);

namespace detail {
void encode_op(wgpu::CommandEncoder& encoder, FramePacket& frame, const FrameOp& op);
void before_gx_draw(PipelineRef pipeline, const wgpu::RenderPassEncoder& pass);
void emit_mali_barrier(const wgpu::RenderPassEncoder& pass);
// Called between a GX alpha prepass draw and its main draw.
// Returns true if bind groups 1/2 must be rebound by the caller.
bool between_gx_prepass(const wgpu::RenderPassEncoder& pass);
// Mali workaround mode: 0 = none, 1 = dummy barrier draw, 2 = alternate word texture sets.
int mali_wa_mode() noexcept;
// Number of GX word texture sets and how many are used per frame (group size).
uint32_t word_set_count() noexcept;
uint32_t word_group_size() noexcept;
// Selects the word-set group for the frame being encoded (render worker thread).
void begin_word_frame() noexcept;
uint32_t word_group_base() noexcept;
bool word_alt_vtx_only() noexcept;
bool word_alt_gpu_copy() noexcept;
void shutdown_encoding();
}

} // namespace aurora::gfx
