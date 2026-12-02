#pragma once

#include "types.hpp"

namespace aurora::gfx {
inline constexpr bool UseTextureBuffer = true;
#ifdef AURORA_STAGING_BUFFER_COUNT
inline constexpr uint64_t UniformBufferSize = 4194304;  // 4 MiB
inline constexpr uint64_t VertexBufferSize = 2097152;   // 2 MiB
inline constexpr uint64_t IndexBufferSize = 1048576;    // 1 MiB
inline constexpr uint64_t StorageBufferSize = 4194304;  // 4 MiB
inline constexpr uint64_t TextureUploadSize = 8388608;  // 8 MiB
#else
inline constexpr uint64_t UniformBufferSize = 25165824; // 24 MiB
inline constexpr uint64_t VertexBufferSize = 5242880;   // 5 MiB
inline constexpr uint64_t IndexBufferSize = 2097152;    // 2 MiB
inline constexpr uint64_t StorageBufferSize = 8388608;  // 8 MiB
inline constexpr uint64_t TextureUploadSize = 25165824; // 24 MiB
#endif
inline constexpr uint32_t GxWordTextureWidth = 1024;
inline constexpr uint32_t GxWordTextureRowBytes = GxWordTextureWidth * sizeof(uint32_t);
static_assert(VertexBufferSize % GxWordTextureRowBytes == 0 && StorageBufferSize % GxWordTextureRowBytes == 0);

namespace detail {
struct Resources {
  wgpu::Buffer vertexBuffer;
  wgpu::Buffer uniformBuffer;
  wgpu::Buffer indexBuffer;
  wgpu::Buffer storageBuffer;
  wgpu::Texture vertexWords;
  wgpu::Texture arrayWords;
  wgpu::BindGroupLayout staticBindGroupLayout;
  wgpu::BindGroup staticBindGroup;
  // Mali texture-fetch workaround: optional extra copies of the GX word
  // textures (index 0 aliases vertexWords/arrayWords/staticBindGroup).
  std::vector<wgpu::Texture> vertexWordSets;
  std::vector<wgpu::Texture> arrayWordSets;
  std::vector<wgpu::BindGroup> wordBindGroups;
  wgpu::BindGroupLayout uniformBindGroupLayout;
  wgpu::BindGroup uniformBindGroup;
  wgpu::Limits limits;
  AuroraStats stats{};
};

Resources& resources() noexcept;
} // namespace detail
} // namespace aurora::gfx
