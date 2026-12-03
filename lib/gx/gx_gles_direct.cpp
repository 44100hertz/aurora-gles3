#include "gx_gles_direct.hpp"

#include "gx.hpp"
#include <dolphin/gx/GXAurora.h>
#include "../internal.hpp"
#include "../window.hpp"

#ifdef DUSK_GX_GLES_TEXTURES
#include <TevShaderGen.h>
#include <integration/e2e.h>
#include <tex_decode/tex_decode.h>
#include <vtx_layout/vtx_layout.h>
#endif

#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_video.h>
#include <absl/container/flat_hash_map.h>
#include <absl/container/flat_hash_set.h>
#define XXH_STATIC_LINKING_ONLY
#include <xxhash.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace aurora::gx::gles_direct {

#ifndef DUSK_GX_GLES_TEXTURES

bool enabled() noexcept { return false; }
bool shader_bloom_enabled() noexcept { return false; }
void draw_bloom(const BloomParams&) noexcept {}
bool initialize(SDL_Window*) noexcept { return false; }
void shutdown() noexcept {}
void resize(uint32_t, uint32_t) noexcept {}
void begin_frame() noexcept {}
void end_frame() noexcept {}
void request_screenshot_ppm(const char*) noexcept {}
void draw_prim(GXPrimitive, GXVtxFmt, uint16_t, const uint8_t*, uint32_t, const uint8_t*, uint32_t) noexcept {}
bool try_draw_display_list(const void*, uint32_t) noexcept { return false; }
void copy_tex(const void*, bool) noexcept {}
void begin_offscreen(uint32_t, uint32_t) noexcept {}
void end_offscreen() noexcept {}
void evict_texture(uint32_t) noexcept {}
void evict_copy_texture(const void*) noexcept {}
void invalidate_textures() noexcept {}
bool is_offscreen() noexcept { return false; }
void get_render_target_size(uint32_t& w, uint32_t& h) noexcept { w = 0; h = 0; }

#else

namespace {

constexpr Module Log{"aurora::gx-gles"};
std::string screenshotPath;

using GLenum = unsigned int;
using GLboolean = unsigned char;
using GLbitfield = unsigned int;
using GLint = int;
using GLsizei = int;
using GLuint = unsigned int;
using GLfloat = float;
using GLchar = char;
using GLsizeiptr = ptrdiff_t;
using GLintptr = ptrdiff_t;
using GLsync = struct __GLsync*;
using GLuint64 = uint64_t;

// GLES 3.2 constants
constexpr GLenum kGL_FALSE = 0;
constexpr GLenum kGL_TRUE = 1;
constexpr GLenum kGL_TRIANGLES = 0x0004;
constexpr GLenum kGL_LINES = 0x0001;
constexpr GLenum kGL_LINE_STRIP = 0x0003;
constexpr GLenum kGL_POINTS = 0x0000;
constexpr GLenum kGL_UNSIGNED_BYTE = 0x1401;
constexpr GLenum kGL_UNSIGNED_SHORT = 0x1403;
constexpr GLenum kGL_FLOAT = 0x1406;
constexpr GLenum kGL_COLOR_BUFFER_BIT = 0x00004000;
constexpr GLenum kGL_DEPTH_BUFFER_BIT = 0x00000100;
constexpr GLenum kGL_STENCIL_BUFFER_BIT = 0x00000400;
constexpr GLenum kGL_NEVER = 0x0200;
constexpr GLenum kGL_LESS = 0x0201;
constexpr GLenum kGL_EQUAL = 0x0202;
constexpr GLenum kGL_LEQUAL = 0x0203;
constexpr GLenum kGL_GREATER = 0x0204;
constexpr GLenum kGL_NOTEQUAL = 0x0205;
constexpr GLenum kGL_GEQUAL = 0x0206;
constexpr GLenum kGL_ALWAYS = 0x0207;
constexpr GLenum kGL_ZERO = 0;
constexpr GLenum kGL_ONE = 1;
constexpr GLenum kGL_SRC_COLOR = 0x0300;
constexpr GLenum kGL_ONE_MINUS_SRC_COLOR = 0x0301;
constexpr GLenum kGL_SRC_ALPHA = 0x0302;
constexpr GLenum kGL_ONE_MINUS_SRC_ALPHA = 0x0303;
constexpr GLenum kGL_DST_ALPHA = 0x0304;
constexpr GLenum kGL_ONE_MINUS_DST_ALPHA = 0x0305;
constexpr GLenum kGL_DST_COLOR = 0x0306;
constexpr GLenum kGL_ONE_MINUS_DST_COLOR = 0x0307;
constexpr GLenum kGL_FUNC_ADD = 0x8006;
constexpr GLenum kGL_FUNC_REVERSE_SUBTRACT = 0x800B;
constexpr GLenum kGL_BLEND = 0x0BE2;
constexpr GLenum kGL_DEPTH_TEST = 0x0B71;
constexpr GLenum kGL_CULL_FACE = 0x0B44;
constexpr GLenum kGL_SCISSOR_TEST = 0x0C11;
constexpr GLenum kGL_FRONT = 0x0404;
constexpr GLenum kGL_BACK = 0x0405;
constexpr GLenum kGL_FRONT_AND_BACK = 0x0408;
constexpr GLenum kGL_CW = 0x0900;
constexpr GLenum kGL_CCW = 0x0901;
constexpr GLenum kGL_TEXTURE_2D = 0x0DE1;
constexpr GLenum kGL_TEXTURE0 = 0x84C0;
constexpr GLenum kGL_RGBA = 0x1908;
constexpr GLenum kGL_RGBA8 = 0x8058;
constexpr GLenum kGL_DEPTH24_STENCIL8 = 0x88F0;
constexpr GLenum kGL_DEPTH_COMPONENT24 = 0x81A6;
constexpr GLenum kGL_DEPTH_COMPONENT = 0x1902;
constexpr GLenum kGL_UNSIGNED_INT = 0x1405;
constexpr GLenum kGL_TEXTURE_MIN_FILTER = 0x2801;
constexpr GLint kGL_NEAREST_MIPMAP_NEAREST = 0x2700;
constexpr GLint kGL_LINEAR_MIPMAP_NEAREST = 0x2701;
constexpr GLint kGL_NEAREST_MIPMAP_LINEAR = 0x2702;
constexpr GLint kGL_LINEAR_MIPMAP_LINEAR = 0x2703;
constexpr GLenum kGL_TEXTURE_MAG_FILTER = 0x2800;
constexpr GLenum kGL_TEXTURE_WRAP_S = 0x2802;
constexpr GLenum kGL_TEXTURE_WRAP_T = 0x2803;
constexpr GLint kGL_NEAREST = 0x2600;
constexpr GLint kGL_LINEAR = 0x2601;
constexpr GLint kGL_REPEAT = 0x2901;
constexpr GLint kGL_CLAMP_TO_EDGE = 0x812F;
constexpr GLint kGL_MIRRORED_REPEAT = 0x8370;
constexpr GLenum kGL_ARRAY_BUFFER = 0x8892;
constexpr GLenum kGL_ELEMENT_ARRAY_BUFFER = 0x8893;
constexpr GLenum kGL_STREAM_DRAW = 0x88E0;
constexpr GLenum kGL_STATIC_DRAW = 0x88E4;
constexpr GLbitfield kGL_MAP_WRITE_BIT = 0x0002;
constexpr GLbitfield kGL_MAP_PERSISTENT_BIT = 0x0040;
constexpr GLbitfield kGL_MAP_COHERENT_BIT = 0x0080;
constexpr GLbitfield kGL_MAP_FLUSH_EXPLICIT_BIT = 0x0010;
constexpr GLbitfield kGL_MAP_UNSYNCHRONIZED_BIT = 0x0020;
constexpr GLenum kGL_VERTEX_SHADER = 0x8B31;
constexpr GLenum kGL_FRAGMENT_SHADER = 0x8B30;
constexpr GLenum kGL_COMPILE_STATUS = 0x8B81;
constexpr GLenum kGL_LINK_STATUS = 0x8B82;
constexpr GLenum kGL_PROGRAM_BINARY_LENGTH = 0x8741;
constexpr GLenum kGL_PROGRAM_BINARY_RETRIEVABLE_HINT = 0x8257;
constexpr GLenum kGL_FRAMEBUFFER = 0x8D40;
constexpr GLenum kGL_READ_FRAMEBUFFER = 0x8CA8;
constexpr GLenum kGL_DRAW_FRAMEBUFFER = 0x8CA9;
constexpr GLenum kGL_RENDERBUFFER = 0x8D41;
constexpr GLenum kGL_COLOR_ATTACHMENT0 = 0x8CE0;
constexpr GLenum kGL_DEPTH_ATTACHMENT = 0x8D00;
constexpr GLenum kGL_DEPTH_STENCIL_ATTACHMENT = 0x821A;
constexpr GLenum kGL_FRAMEBUFFER_COMPLETE = 0x8CD5;
constexpr GLenum kGL_UNPACK_ALIGNMENT = 0x0CF5;
constexpr GLenum kGL_VENDOR = 0x1F00;
constexpr GLenum kGL_RENDERER = 0x1F01;
constexpr GLenum kGL_VERSION = 0x1F02;

struct GLProcs {
  const unsigned char* (*GetString)(GLenum) = nullptr;
  void (*GetIntegerv)(GLenum, GLint*) = nullptr;
  GLenum (*GetError)() = nullptr;
  void (*Enable)(GLenum) = nullptr;
  void (*Disable)(GLenum) = nullptr;
  void (*Viewport)(GLint, GLint, GLsizei, GLsizei) = nullptr;
  void (*Scissor)(GLint, GLint, GLsizei, GLsizei) = nullptr;
  void (*DepthRangef)(GLfloat, GLfloat) = nullptr;
  void (*ClearColor)(GLfloat, GLfloat, GLfloat, GLfloat) = nullptr;
  void (*ClearDepthf)(GLfloat) = nullptr;
  void (*Clear)(GLbitfield) = nullptr;
  void (*ColorMask)(GLboolean, GLboolean, GLboolean, GLboolean) = nullptr;
  void (*DepthMask)(GLboolean) = nullptr;
  void (*DepthFunc)(GLenum) = nullptr;
  void (*BlendFunc)(GLenum, GLenum) = nullptr;
  void (*BlendEquation)(GLenum) = nullptr;
  void (*CullFace)(GLenum) = nullptr;
  void (*FrontFace)(GLenum) = nullptr;
  void (*PixelStorei)(GLenum, GLint) = nullptr;
  void (*ReadPixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void*) = nullptr;
  void (*GenVertexArrays)(GLsizei, GLuint*) = nullptr;
  void (*DeleteVertexArrays)(GLsizei, const GLuint*) = nullptr;
  void (*BindVertexArray)(GLuint) = nullptr;
  void (*GenBuffers)(GLsizei, GLuint*) = nullptr;
  void (*DeleteBuffers)(GLsizei, const GLuint*) = nullptr;
  void (*BindBuffer)(GLenum, GLuint) = nullptr;
  void (*BufferData)(GLenum, GLsizeiptr, const void*, GLenum) = nullptr;
  void (*BufferStorageEXT)(GLenum, GLsizeiptr, const void*, GLbitfield) = nullptr;
  void (*BufferSubData)(GLenum, GLintptr, GLsizeiptr, const void*) = nullptr;
  void* (*MapBufferRange)(GLenum, GLintptr, GLsizeiptr, GLbitfield) = nullptr;
  void (*FlushMappedBufferRange)(GLenum, GLintptr, GLsizeiptr) = nullptr;
  GLboolean (*UnmapBuffer)(GLenum) = nullptr;
  void (*EnableVertexAttribArray)(GLuint) = nullptr;
  void (*DisableVertexAttribArray)(GLuint) = nullptr;
  void (*VertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*) = nullptr;
  void (*VertexAttribFormat)(GLuint, GLint, GLenum, GLboolean, GLuint) = nullptr;
  void (*VertexAttribBinding)(GLuint, GLuint) = nullptr;
  void (*BindVertexBuffer)(GLuint, GLuint, GLintptr, GLsizei) = nullptr;
  void (*DrawElements)(GLenum, GLsizei, GLenum, const void*) = nullptr;
  void (*DrawArrays)(GLenum, GLint, GLsizei) = nullptr;
  GLuint (*CreateShader)(GLenum) = nullptr;
  void (*ShaderSource)(GLuint, GLsizei, const GLchar* const*, const GLint*) = nullptr;
  void (*CompileShader)(GLuint) = nullptr;
  void (*GetShaderiv)(GLuint, GLenum, GLint*) = nullptr;
  void (*GetShaderInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*) = nullptr;
  void (*DeleteShader)(GLuint) = nullptr;
  GLuint (*CreateProgram)() = nullptr;
  void (*AttachShader)(GLuint, GLuint) = nullptr;
  void (*LinkProgram)(GLuint) = nullptr;
  void (*GetProgramBinary)(GLuint, GLsizei, GLsizei*, GLenum*, void*) = nullptr;
  void (*ProgramBinary)(GLuint, GLenum, const void*, GLsizei) = nullptr;
  void (*ProgramParameteri)(GLuint, GLenum, GLint) = nullptr;
  void (*GetProgramiv)(GLuint, GLenum, GLint*) = nullptr;
  void (*GetProgramInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*) = nullptr;
  void (*DeleteProgram)(GLuint) = nullptr;
  void (*UseProgram)(GLuint) = nullptr;
  GLint (*GetUniformLocation)(GLuint, const GLchar*) = nullptr;
  void (*Uniform1i)(GLint, GLint) = nullptr;
  void (*Uniform2i)(GLint, GLint, GLint) = nullptr;
  void (*Uniform3i)(GLint, GLint, GLint, GLint) = nullptr;
  void (*Uniform4iv)(GLint, GLsizei, const GLint*) = nullptr;
  void (*Uniform3f)(GLint, GLfloat, GLfloat, GLfloat) = nullptr;
  void (*Uniform3fv)(GLint, GLsizei, const GLfloat*) = nullptr;
  void (*Uniform4fv)(GLint, GLsizei, const GLfloat*) = nullptr;
  void (*Uniform1fv)(GLint, GLsizei, const GLfloat*) = nullptr;
  void (*UniformMatrix3fv)(GLint, GLsizei, GLboolean, const GLfloat*) = nullptr;
  void (*UniformMatrix4fv)(GLint, GLsizei, GLboolean, const GLfloat*) = nullptr;
  void (*ActiveTexture)(GLenum) = nullptr;
  void (*GenTextures)(GLsizei, GLuint*) = nullptr;
  void (*DeleteTextures)(GLsizei, const GLuint*) = nullptr;
  void (*BindTexture)(GLenum, GLuint) = nullptr;
  void (*TexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*) = nullptr;
  void (*TexSubImage2D)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void*) = nullptr;
  void (*TexParameteri)(GLenum, GLenum, GLint) = nullptr;
  void (*GenerateMipmap)(GLenum) = nullptr;
  void (*GenFramebuffers)(GLsizei, GLuint*) = nullptr;
  void (*DeleteFramebuffers)(GLsizei, const GLuint*) = nullptr;
  void (*BindFramebuffer)(GLenum, GLuint) = nullptr;
  void (*FramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint) = nullptr;
  void (*FramebufferRenderbuffer)(GLenum, GLenum, GLenum, GLuint) = nullptr;
  GLenum (*CheckFramebufferStatus)(GLenum) = nullptr;
  void (*BlitFramebuffer)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum) = nullptr;
  void (*InvalidateFramebuffer)(GLenum, GLsizei, const GLenum*) = nullptr;
  void (*Finish)() = nullptr;
  GLsync (*FenceSync)(GLenum, GLbitfield) = nullptr;
  GLenum (*ClientWaitSync)(GLsync, GLbitfield, GLuint64) = nullptr;
  void (*DeleteSync)(GLsync) = nullptr;
  void (*MemoryBarrier)(GLbitfield) = nullptr;
  void (*GenRenderbuffers)(GLsizei, GLuint*) = nullptr;
  void (*DeleteRenderbuffers)(GLsizei, const GLuint*) = nullptr;
  void (*BindRenderbuffer)(GLenum, GLuint) = nullptr;
  void (*RenderbufferStorage)(GLenum, GLenum, GLsizei, GLsizei) = nullptr;
};

template <typename T>
bool load_gl(T& fn, const char* name) {
  fn = reinterpret_cast<T>(SDL_GL_GetProcAddress(name));
  if (!fn) {
    Log.error("Missing GLES proc: {}", name);
    return false;
  }
  return true;
}

template <typename T, size_t N> struct UniformCache {
  std::array<T, N> value{};
  bool valid = false;
  bool changed(const T* data) {
    if (valid && std::memcmp(value.data(), data, sizeof(T) * N) == 0) return false;
    std::memcpy(value.data(), data, sizeof(T) * N);
    valid = true;
    return true;
  }
};

struct CachedProgram {
  UniformCache<GLint, 16> tevReg, konst;
  UniformCache<GLint, 2> alphaRef;
  UniformCache<GLint, 3> fogColor;
  UniformCache<float, 16> mvp, modelView;
  UniformCache<float, 9> nrmMtx;
  UniformCache<float, 160> posPalette;
  UniformCache<float, 90> nrmPalette;
  UniformCache<float, 3> fogParams;
  UniformCache<float, 8> matColor, ambColor;
  UniformCache<float, 96> texRows;
  UniformCache<float, 256> postMatrix;
  UniformCache<float, 24> lightPos, lightDir, lightCosAtt, lightDistAtt;
  UniformCache<float, 32> lightColor;
  GLuint program = 0;
  bool failed = false;
  GLint u_mvp = -1;
  GLint u_modelView = -1, u_ambColor = -1;
  GLint u_lightPos = -1, u_lightDir = -1, u_lightColor = -1, u_lightCosAtt = -1, u_lightDistAtt = -1;
  GLint u_posPalette = -1;
  GLint u_nrmMtx = -1;
  GLint u_nrmPalette = -1;
  GLint u_texMatrix = -1;
  GLint u_texRows = -1;
  GLint u_postMatrix = -1;
  GLint u_matColor = -1;
  GLint u_tevReg = -1;
  GLint u_konst = -1;
  GLint u_alphaRef = -1;
  GLint u_fogParams = -1;
  GLint u_fogColor = -1;
  GLint u_fogViewport = -1;
  GLint u_fogRange = -1;
  std::array<GLint, 8> u_tex{};
  std::array<GLint, 8> u_indTex{};
};

struct TexCacheKey {
  const void* data = nullptr;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t format = 0;
  const void* tlutData = nullptr;
  uint32_t tlutFormat = 0;

  bool operator==(const TexCacheKey& o) const = default;
  template <typename H>
  friend H AbslHashValue(H h, const TexCacheKey& k) {
    return H::combine(std::move(h), k.data, k.width, k.height, k.format, k.tlutData, k.tlutFormat);
  }
};

struct SamplerCache { GLint wrapS = 0, wrapT = 0, minFilter = 0, magFilter = 0; };

struct CachedTex : SamplerCache {
  GLuint glTex = 0;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t texObjId = 0;
  uint32_t texDataVersion = 0;
  uint32_t tlutVersion = 0;
  bool hasMips = false;
};

struct FboTarget : SamplerCache {
  GLuint fbo = 0;
  GLuint colorTex = 0;
  GLuint depthRb = 0;
  uint32_t width = 0;
  uint32_t height = 0;
  uint64_t copyVersion = 0;
  GLuint palTex = 0, palFbo = 0, palLutTex = 0;
  uint64_t palCopyVer = 0;
  uint64_t palTlutHash = 0;
  bool palTlutHashValid = false;
  const void* palTlutData = nullptr;
  uint32_t palTlutFmt = 0, palTlutVer = 0, palNumEntries = 0;
  GXTexFmt palTexFmt = GX_TF_RGBA8;
  GLint palWrapS = 0, palWrapT = 0, palMinF = 0, palMagF = 0;
};

struct CopyTargetSlot {
  std::vector<FboTarget> variants;
  size_t activeIndex = 0;
  FboTarget* active() noexcept { return activeIndex < variants.size() ? &variants[activeIndex] : nullptr; }
};

struct DiskBinary {
  GLenum format = 0;
  std::vector<uint8_t> data;
};

struct OutputAttr { GLint comps; GLenum type; GLboolean normalized; size_t offset; };
struct CachedDisplayList {
  size_t vboOff = 0, iboOff = 0;
  GLsizei indexCount = 0;
  uint32_t vtxCount = 0;
  size_t outStride = 0, bytes = 0;
  int outputCount = 0;
  std::array<OutputAttr, 16> outputAttrs{};
};
struct SlotTextureCache {
  GXTexObj_ obj{};
  const void* tlutData = nullptr;
  uint32_t tlutFormat = 0, tlutVersion = 0, tlutEntries = 0;
  GLuint glTex = 0;
};

// Producer-owned texture metadata and frame payloads. The worker must never
// dereference the game-owned pointer in a ResolvedTexBinding's obj snapshot.
struct ResolvedTexBinding {
  uint8_t kind = 0; // 0 = white, 1 = handle, 2 = copy target
  uint32_t handle = 0;
  const void* copyDest = nullptr;
  GXTexObj_ obj{};
  uint8_t tlutFormat = 0;
  uint16_t tlutBytesLen = 0;
  uint32_t tlutOffset = 0;
  uint64_t tlutHash = 0;
};

struct ValidatedTexId {
  uint32_t id = 0, texDataVersion = 0, tlutVersion = 0;
  bool valid = false;
};

struct ProducerTexMeta {
  uint32_t handle = 0;
  std::array<ValidatedTexId, 8> ids{};
  uint64_t contentHash = 0;
  uint32_t lastUsedFrame = 0;
  uint8_t nextId = 0;
  bool orphan = false;
};

struct TexUpload {
  uint32_t handle = 0;
  uint32_t texObjId = 0;
  uint32_t width = 0;
  uint32_t height = 0;
  bool wantsMips = false;
  std::vector<uint8_t> rgba;
};

enum class CmdOp : uint8_t {
  BeginFrame, Resize, SyncState, UploadTex, Draw, CopyTex, BeginOffscreen,
  EndOffscreen, EvictTex, EvictCopyTex, InvalidateTextures, ClearDlCache,
  Screenshot, EndFrame, Bloom,
};

struct CmdBeginFramePayload { uint32_t winW, winH; float clearColor[4]; uint32_t ringIdx; uint8_t usedStaging; };
struct CmdResizePayload { uint32_t w, h; };
struct CmdDrawPayload {
  GXPrimitive prim;
  GXVtxFmt fmt;
  uint32_t vtxCount, drawIndexCount;
  uint8_t drawArrays, isStaticDl, staging;
  size_t vOff, iOff, outStride;
  int outputCount;
  OutputAttr attrs[16];
};
struct CmdCopyTexPayload {
  const void* dest;
  uint8_t clear;
  gfx::ClipRect src;
  GXTexFmt fmt;
  uint32_t dstW, dstH;
  gfx::Viewport logicalVp;
  Vec4<float> clearColor;
  uint32_t clearDepth;
};
struct CmdOffscreenPayload { uint32_t w, h; };

struct FastByteBuf {
  uint8_t* ptr = nullptr;
  size_t len = 0, cap = 0;
  FastByteBuf() = default;
  FastByteBuf(const FastByteBuf&) = delete;
  FastByteBuf& operator=(const FastByteBuf&) = delete;
  FastByteBuf(FastByteBuf&& other) noexcept
      : ptr(std::exchange(other.ptr, nullptr)), len(std::exchange(other.len, 0)), cap(std::exchange(other.cap, 0)) {}
  FastByteBuf& operator=(FastByteBuf&& other) noexcept {
    if (this != &other) {
      std::free(ptr);
      ptr = std::exchange(other.ptr, nullptr);
      len = std::exchange(other.len, 0);
      cap = std::exchange(other.cap, 0);
    }
    return *this;
  }
  ~FastByteBuf() { std::free(ptr); }
  void clear() { len = 0; }
  bool empty() const { return len == 0; }
  size_t size() const { return len; }
  uint8_t* data() { return ptr; }
  const uint8_t* data() const { return ptr; }
  void ensure(size_t extra) {
    if (extra > SIZE_MAX - len) std::abort();
    if (len + extra > cap) {
      const size_t grown = cap > SIZE_MAX / 2 ? SIZE_MAX : (cap ? cap * 2 : size_t(2 * 1024 * 1024));
      const size_t newCap = std::max(grown, len + extra);
      auto* newPtr = static_cast<uint8_t*>(std::realloc(ptr, newCap));
      if (!newPtr) std::abort();
      ptr = newPtr;
      cap = newCap;
    }
  }
  void append(const void* src, size_t n) {
    if (!n) return;
    ensure(n);
    std::memcpy(ptr + len, src, n);
    len += n;
  }
};

struct FrameSlot {
  FastByteBuf cmds;
  std::vector<uint8_t> tlutBytes;
  std::vector<TexUpload> texUploads;
  std::vector<uint8_t> stagingVbo;
  std::vector<uint8_t> stagingIbo;
  uint32_t ringIdx = 0;
  size_t vboUsed = 0, iboUsed = 0;
  size_t staticDlVboFlushStart = 0, staticDlVboFlushLen = 0;
  size_t staticDlIboFlushStart = 0, staticDlIboFlushLen = 0;
  bool usedStaging = false;
  bool hasStaticDlDraw = false;
  bool inFlight = false;
  double prodGameMs = 0;
  double prodWaitMs = 0;
  double prodUnpMs = 0;
};

// Command payloads are copied rather than cast: byte storage need not be aligned.
static void cmd_write_bytes(FrameSlot& slot, const void* data, size_t size) {
  slot.cmds.append(data, size);
}

template <typename T>
static void cmd_write(FrameSlot& slot, const T& v) {
  static_assert(std::is_trivially_destructible_v<T>);
  slot.cmds.append(&v, sizeof(v));
}

template <typename T>
static T cmd_read(const uint8_t*& p, const uint8_t* end) {
  static_assert(std::is_trivially_destructible_v<T>);
  if (p > end || static_cast<size_t>(end - p) < sizeof(T)) {
    p = end;
    return T{};
  }
  T v;
  std::memcpy(&v, p, sizeof(v));
  p += sizeof(v);
  return v;
}

struct ProdSlotTexCache {
  TexCacheKey key{};
  uint32_t texObjId = 0;
  uint32_t texDataVersion = 0;
  uint32_t tlutVersion = 0;
  uint32_t handle = 0;
  bool valid = false;
  uint32_t lastUsedFrame = 0;
};

struct DirectState {
  GLProcs gl{};
  SDL_Window* window = nullptr;
  SDL_GLContext ctx = nullptr;
  bool initialized = false;
  bool threaded = false;
  GXState workerGxState;
  FrameSlot frameSlots[2];
  std::thread workerThread;
  std::mutex queueMtx;
  std::condition_variable queueCv;
  std::deque<int> submitQueue; // Slot indices, -1 shutdown, -2 GPU idle, -3 grow rings.
  bool gpuSyncDone = false;
  bool workerRunning = false;
  bool workerInitDone = false;
  bool workerInitOk = false;
  double accProdWaitMs = 0.0, accProdUnpMs = 0.0, accWrkrMs = 0.0;
  uint32_t prodRingIdx = 0;
  bool prodFrameActive = false;
  std::vector<const void*> pendingEvictCopy;
  bool pendingInvalidateTex = false;
  bool pendingClearDlCache = false;
  bool prodNeedsFullSync = true;
  uint8_t prodPendingUniMask = 0x3F;
  uint8_t prodPendingVtxFmtMask = 0xFF;
  std::string prodScreenshotPath;
  int prodFrameIdx = 0;
  uint32_t nextTexHandle = 1;
  absl::flat_hash_map<TexCacheKey, ProducerTexMeta> prodTextures;
  absl::flat_hash_map<uint32_t, std::vector<TexCacheKey>> prodTexIds;
  uint32_t prodTexFrame = 0;
  std::array<ProdSlotTexCache, MaxTextures> prodSlotTex{};
  absl::flat_hash_set<const void*> prodCopyTargets;
  absl::flat_hash_map<uint32_t, CachedTex> workerTextures;
  std::array<ResolvedTexBinding, MaxTextures> workerTexBindings{};
  bool prodInOffscreen = false;
  uint32_t prodOffscreenW = 0, prodOffscreenH = 0;
  uint32_t prodWinW = 960, prodWinH = 544;
  bool prodHasSavedVp = false;
  gfx::Viewport prodSavedVp{};
  gfx::ClipRect prodSavedSc{};
  bool logFps = false;
  GLuint maxTextureSize = 4096;
  uint32_t winWidth = 960;
  uint32_t winHeight = 544;
  float scale = 0.667f;
  float scaleX = 0.f; // 0: same as scale
  bool directFb = false;
  uint64_t driverHash = 0;
  bool diskCacheDirty = false;
  absl::flat_hash_map<uint64_t, DiskBinary> diskBinaries;

  FboTarget efb{};
  FboTarget bloomQ1{}, bloomQ2{}, bloomE{}, bloomMono{};
  std::array<GLuint, 4> bloomPrograms{};
  GLuint bloomVao = 0;
  absl::flat_hash_map<uint64_t, FboTarget> offscreenPool;
  FboTarget* activeOffscreen = nullptr;
  bool inOffscreen = false;
  bool hasSavedOffscreenVp = false;
  gfx::Viewport savedOffscreenVp{};
  gfx::ClipRect savedOffscreenSc{};
  bool efbClearedThisFrame = false;

  GLuint vao = 0, palVao = 0, palProg = 0;
  GLint palSrc = -1, palLut = -1, palIsC4 = -1, palMaxIdx = -1;
  GLuint boundIbo = ~GLuint(0);
  std::array<GLuint, 3> vbos{};
  std::array<GLuint, 3> ibos{};
  GLuint stagingVbo = 0, stagingIbo = 0;
  bool curFrameUsedStaging = false;
  std::array<GLsync, 3> ringFences{};
  std::array<uint8_t*, 3> ringVboPtr{}, ringIboPtr{};
  bool persistent = false;
  bool ringPersistent = false;
  size_t growVboNeed = 0, growIboNeed = 0;
  bool frameReady = false;
  std::array<bool, 3> ringUnsafe{};
  std::array<size_t, 3> ringVboCapacity{};
  std::array<size_t, 3> ringIboCapacity{};
  uint32_t ringIdx = 0;
  GLuint whiteTex = 0;
  size_t vboCapacity = 4 * 1024 * 1024;
  size_t iboCapacity = 1024 * 1024;
  size_t vboOffset = 0;
  size_t iboOffset = 0;

  std::array<GLuint, 8> boundTex{};
  int activeTexUnit = -1;
  GLuint boundFbo = ~GLuint(0);
  int curColorMask = -1, curDepthTest = -1, curDepthFunc = -1, curDepthMask = -1;
  int curBlendMode = -1, curBlendSrc = -1, curBlendDst = -1, curCullMode = -1;
  std::array<GLint, 4> curVp{}, curScissor{};
  std::array<GLfloat, 2> curDepthRange{};
  bool hasVp = false, hasDepthRange = false, hasScissor = false;
  int curScissorEnabled = -1;
  GLuint boundProgram = 0;
  int maxEnabledAttribs = 0;
  int lastOutputCount = -1;
  std::array<OutputAttr, 16> lastOutputAttrs{};
  std::array<SlotTextureCache, 8> slotTextures{};
  CachedProgram* lastProg = nullptr;
  GXVtxFmt lastDrawFmt = GX_MAX_VTXFMT;
  bool lastAnyPostMtx = false;

  absl::flat_hash_map<uint64_t, CachedProgram> programs;
  absl::flat_hash_map<TexCacheKey, CachedTex> textures;
  absl::flat_hash_map<const void*, CopyTargetSlot> copyTargets;
  absl::flat_hash_map<uint64_t, CachedDisplayList> dlCache;
  size_t dlCacheBytes = 0;
  GLuint staticDlVbo = 0, staticDlIbo = 0;
  uint8_t* staticDlVboPtr = nullptr;
  uint8_t* staticDlIboPtr = nullptr;
  size_t staticDlVboPos = 0, staticDlIboPos = 0;
  static constexpr size_t kStaticDlVboCap = 16u * 1024u * 1024u;
  static constexpr size_t kStaticDlIboCap = 4u * 1024u * 1024u;

  std::vector<uint8_t> scratchVtx;
  std::vector<uint16_t> scratchIdx;

  // Same-state dynamic triangle draw batcher
  bool batchActive = false;
  GXVtxFmt batchFmt = GX_MAX_VTXFMT;
  size_t batchOutStride = 0;
  int batchOutputCount = 0;
  std::array<OutputAttr, 16> batchOutputAttrs{};
  std::vector<uint8_t> batchVtx;
  std::vector<uint16_t> batchIdx;
  uint32_t batchVtxCount = 0;

  // Perf counters
  uint32_t frameCount = 0;
  uint32_t drawCount = 0;
  uint32_t compileCount = 0;
  uint32_t compileFails = 0;
  std::chrono::steady_clock::time_point fpsStart{};
  std::chrono::steady_clock::time_point lastEndFrame{};
  bool hasLastEndFrame = false;
  // Per-interval accumulators (ms) and event counts
  double accGameMs = 0.0;
  double accBeginMs = 0.0;
  double accDrawMs = 0.0;
  double accUnpMs = 0.0;
  double accShdMs = 0.0;
  double accMapMs = 0.0;
  double accGlDrwMs = 0.0;
  double accCopyMs = 0.0;
  double accBlitMs = 0.0;
  double accSwapMs = 0.0;
  uint64_t accVtxCount = 0;
  uint64_t accVboBytes = 0;
  uint32_t accProgMiss = 0;
  uint32_t accTexMiss = 0;
  uint32_t accTexEvict = 0;
  uint32_t accTexInv = 0;
  uint32_t accVboOvfl = 0;
  // Per-frame accumulators (for hitch detection)
  double frameGameMs = 0.0;
  double frameBeginMs = 0.0;
  double frameDrawMs = 0.0;
  double frameCopyMs = 0.0;
  uint32_t frameProgMiss = 0;
  uint32_t frameTexMiss = 0;
  uint32_t frameTexInv = 0;
  uint32_t frameVboOvfl = 0;
};

DirectState g_st;
inline GXState& exec_gx() noexcept { return g_st.threaded ? g_st.workerGxState : g_gxState; }

[[maybe_unused]] static bool prod_write_stream(FrameSlot& slot, const void* vData, size_t vBytes,
                                               const void* iData, size_t iBytes,
                                               size_t& outVOff, size_t& outIOff) noexcept {
  const auto idx = slot.ringIdx;
  const size_t va = (vBytes + 15u) & ~size_t(15u), ia = (iBytes + 15u) & ~size_t(15u);
  if (!slot.usedStaging && (!g_st.ringPersistent || !g_st.ringVboPtr[idx] || !g_st.ringIboPtr[idx] ||
      g_st.vboOffset > g_st.ringVboCapacity[idx] || va > g_st.ringVboCapacity[idx] - g_st.vboOffset ||
      g_st.iboOffset > g_st.ringIboCapacity[idx] || ia > g_st.ringIboCapacity[idx] - g_st.iboOffset))
    slot.usedStaging = true;
  if (!slot.usedStaging) {
    outVOff = g_st.vboOffset; outIOff = g_st.iboOffset;
    if (vBytes) std::memcpy(g_st.ringVboPtr[idx] + outVOff, vData, vBytes);
    if (iBytes) std::memcpy(g_st.ringIboPtr[idx] + outIOff, iData, iBytes);
    g_st.vboOffset += va; g_st.iboOffset += ia;
  } else {
    outVOff = slot.stagingVbo.size(); outIOff = slot.stagingIbo.size();
    slot.stagingVbo.resize(outVOff + va); slot.stagingIbo.resize(outIOff + ia);
    if (vBytes) std::memcpy(slot.stagingVbo.data() + outVOff, vData, vBytes);
    if (iBytes) std::memcpy(slot.stagingIbo.data() + outIOff, iData, iBytes);
  }
  return true;
}

uint32_t scaled_height(uint32_t size) {
  return static_cast<uint32_t>(std::max(1.0, std::round(double(size) * g_st.scale)));
}
// Width may use its own scale, for non-square pixels that still fill the window.
uint32_t scaled_width(uint32_t size) {
  return static_cast<uint32_t>(std::max(1.0, std::round(double(size) * (g_st.scaleX > 0.f ? g_st.scaleX : g_st.scale))));
}

constexpr uint32_t kDiskCacheVersion = 5;

std::string disk_cache_path() {
  return std::string(g_config.cachePath ? g_config.cachePath : "/tmp") + "/gx_gles_progs.bin";
}

template <typename T> bool read_value(std::istream& in, T& value) {
  return static_cast<bool>(in.read(reinterpret_cast<char*>(&value), sizeof(value)));
}
template <typename T> void write_value(std::ostream& out, const T& value) {
  out.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

void load_disk_cache() {
  auto& g = g_st.gl;
  std::string driver;
  for (GLenum name : {kGL_VENDOR, kGL_RENDERER, kGL_VERSION}) {
    const char* s = reinterpret_cast<const char*>(g.GetString(name));
    if (!s) return;
    driver += s;
  }
  g_st.driverHash = XXH64(driver.data(), driver.size(), 0);
  if (!g.ProgramBinary) return;
  std::ifstream in(disk_cache_path(), std::ios::binary);
  uint32_t magic, version, count;
  uint64_t hash;
  if (!read_value(in, magic) || !read_value(in, version) || !read_value(in, hash) || !read_value(in, count) ||
      magic != 0x47584742 || version != kDiskCacheVersion || hash != g_st.driverHash || count > 65536) return;
  // Reject truncated or unreasonably large caches before allocating binary data.
  in.seekg(0, std::ios::end);
  const auto end = in.tellg();
  in.seekg(20, std::ios::beg);
  absl::flat_hash_map<uint64_t, DiskBinary> binaries;
  for (uint32_t i = 0; i < count; ++i) {
    uint64_t key;
    uint32_t format, size;
    if (!read_value(in, key) || !read_value(in, format) || !read_value(in, size) || size == 0 ||
        size > 64 * 1024 * 1024 || in.tellg() < 0 || end - in.tellg() < static_cast<std::streamoff>(size)) return;
    DiskBinary bin{format, std::vector<uint8_t>(size)};
    if (!in.read(reinterpret_cast<char*>(bin.data.data()), size)) return;
    binaries[key] = std::move(bin);
  }
  g_st.diskBinaries = std::move(binaries);
}

void save_disk_cache() {
  const std::string path = disk_cache_path(), tmp = path + ".tmp";
  std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
  const uint32_t magic = 0x47584742, version = kDiskCacheVersion, count = static_cast<uint32_t>(g_st.diskBinaries.size());
  write_value(out, magic); write_value(out, version); write_value(out, g_st.driverHash); write_value(out, count);
  for (const auto& [key, bin] : g_st.diskBinaries) {
    const uint32_t size = static_cast<uint32_t>(bin.data.size());
    write_value(out, key); write_value(out, bin.format); write_value(out, size);
    out.write(reinterpret_cast<const char*>(bin.data.data()), size);
  }
  out.close();
  if (!out || std::rename(tmp.c_str(), path.c_str()) != 0) {
    std::remove(tmp.c_str());
    Log.warn("Could not write GLES program cache: {}", path);
  }
}

void invalidate_texture_bindings() { g_st.boundTex.fill(~GLuint(0)); g_st.activeTexUnit = -1; }
void reset_gl_state_cache() {
  g_st.lastOutputCount = -1;
  g_st.slotTextures = {};
  g_st.lastProg = nullptr;
  invalidate_texture_bindings();
  g_st.boundFbo = ~GLuint(0);
  g_st.boundIbo = ~GLuint(0);
  g_st.hasVp = g_st.hasDepthRange = g_st.hasScissor = false;
  g_st.curScissorEnabled = -1;
  g_st.curColorMask = g_st.curDepthTest = g_st.curDepthFunc = g_st.curDepthMask = -1;
  g_st.curBlendMode = g_st.curBlendSrc = g_st.curBlendDst = g_st.curCullMode = -1;
}
void bind_ibo(GLuint ibo) {
  if (g_st.boundIbo != ibo) { g_st.gl.BindBuffer(kGL_ELEMENT_ARRAY_BUFFER, ibo); g_st.boundIbo = ibo; }
}
void bind_texture(int unit, GLuint tex) {
  auto& g = g_st.gl;
  if (g_st.activeTexUnit != unit) { g.ActiveTexture(kGL_TEXTURE0 + unit); g_st.activeTexUnit = unit; }
  if (g_st.boundTex[unit] != tex) { g.BindTexture(kGL_TEXTURE_2D, tex); g_st.boundTex[unit] = tex; }
}
GLint map_gl_wrap(GXTexWrapMode) noexcept;
GLint map_gl_filter(GXTexFilter) noexcept;
GLint map_gl_min_filter(GXTexFilter, bool) noexcept;
template <typename T, typename O>
void apply_sampler(T& cache, const O& obj, bool hasMips = false) {
  auto set = [&](GLenum param, GLint value, GLint& current) {
    if (current != value) { g_st.slotTextures = {}; g_st.gl.TexParameteri(kGL_TEXTURE_2D, param, value); current = value; }
  };
  set(kGL_TEXTURE_WRAP_S, map_gl_wrap(obj.wrap_s()), cache.wrapS);
  set(kGL_TEXTURE_WRAP_T, map_gl_wrap(obj.wrap_t()), cache.wrapT);
  set(kGL_TEXTURE_MIN_FILTER, map_gl_min_filter(obj.min_filter(), hasMips), cache.minFilter);
  set(kGL_TEXTURE_MAG_FILTER, map_gl_filter(obj.mag_filter()), cache.magFilter);
}


bool load_all_procs(GLProcs& g) {
  bool ok = true;
  ok &= load_gl(g.GetString, "glGetString");
  ok &= load_gl(g.GetIntegerv, "glGetIntegerv");
  ok &= load_gl(g.GetError, "glGetError");
  ok &= load_gl(g.Enable, "glEnable");
  ok &= load_gl(g.Disable, "glDisable");
  ok &= load_gl(g.Viewport, "glViewport");
  ok &= load_gl(g.Scissor, "glScissor");
  ok &= load_gl(g.DepthRangef, "glDepthRangef");
  ok &= load_gl(g.ClearColor, "glClearColor");
  ok &= load_gl(g.ClearDepthf, "glClearDepthf");
  ok &= load_gl(g.Clear, "glClear");
  ok &= load_gl(g.ColorMask, "glColorMask");
  ok &= load_gl(g.DepthMask, "glDepthMask");
  ok &= load_gl(g.DepthFunc, "glDepthFunc");
  ok &= load_gl(g.BlendFunc, "glBlendFunc");
  ok &= load_gl(g.BlendEquation, "glBlendEquation");
  ok &= load_gl(g.CullFace, "glCullFace");
  ok &= load_gl(g.FrontFace, "glFrontFace");
  ok &= load_gl(g.PixelStorei, "glPixelStorei");
  ok &= load_gl(g.ReadPixels, "glReadPixels");
  ok &= load_gl(g.GenVertexArrays, "glGenVertexArrays");
  ok &= load_gl(g.DeleteVertexArrays, "glDeleteVertexArrays");
  ok &= load_gl(g.BindVertexArray, "glBindVertexArray");
  ok &= load_gl(g.GenBuffers, "glGenBuffers");
  ok &= load_gl(g.DeleteBuffers, "glDeleteBuffers");
  ok &= load_gl(g.BindBuffer, "glBindBuffer");
  ok &= load_gl(g.BufferData, "glBufferData");
  ok &= load_gl(g.BufferSubData, "glBufferSubData");
  ok &= load_gl(g.MapBufferRange, "glMapBufferRange");
  g.FlushMappedBufferRange = reinterpret_cast<decltype(g.FlushMappedBufferRange)>(SDL_GL_GetProcAddress("glFlushMappedBufferRange"));
  ok &= load_gl(g.UnmapBuffer, "glUnmapBuffer");
  ok &= load_gl(g.EnableVertexAttribArray, "glEnableVertexAttribArray");
  ok &= load_gl(g.DisableVertexAttribArray, "glDisableVertexAttribArray");
  ok &= load_gl(g.VertexAttribPointer, "glVertexAttribPointer");
  g.VertexAttribFormat = reinterpret_cast<decltype(g.VertexAttribFormat)>(SDL_GL_GetProcAddress("glVertexAttribFormat"));
  g.VertexAttribBinding = reinterpret_cast<decltype(g.VertexAttribBinding)>(SDL_GL_GetProcAddress("glVertexAttribBinding"));
  g.BindVertexBuffer = reinterpret_cast<decltype(g.BindVertexBuffer)>(SDL_GL_GetProcAddress("glBindVertexBuffer"));
  ok &= load_gl(g.DrawElements, "glDrawElements");
  ok &= load_gl(g.DrawArrays, "glDrawArrays");
  ok &= load_gl(g.CreateShader, "glCreateShader");
  ok &= load_gl(g.ShaderSource, "glShaderSource");
  ok &= load_gl(g.CompileShader, "glCompileShader");
  ok &= load_gl(g.GetShaderiv, "glGetShaderiv");
  ok &= load_gl(g.GetShaderInfoLog, "glGetShaderInfoLog");
  ok &= load_gl(g.DeleteShader, "glDeleteShader");
  ok &= load_gl(g.CreateProgram, "glCreateProgram");
  ok &= load_gl(g.AttachShader, "glAttachShader");
  ok &= load_gl(g.LinkProgram, "glLinkProgram");
  ok &= load_gl(g.GetProgramiv, "glGetProgramiv");
  ok &= load_gl(g.GetProgramInfoLog, "glGetProgramInfoLog");
  ok &= load_gl(g.DeleteProgram, "glDeleteProgram");
  ok &= load_gl(g.UseProgram, "glUseProgram");
  ok &= load_gl(g.GetUniformLocation, "glGetUniformLocation");
  ok &= load_gl(g.Uniform1i, "glUniform1i");
  ok &= load_gl(g.Uniform2i, "glUniform2i");
  ok &= load_gl(g.Uniform3i, "glUniform3i");
  ok &= load_gl(g.Uniform4iv, "glUniform4iv");
  ok &= load_gl(g.Uniform3f, "glUniform3f");
  ok &= load_gl(g.Uniform3fv, "glUniform3fv");
  ok &= load_gl(g.Uniform4fv, "glUniform4fv");
  ok &= load_gl(g.Uniform1fv, "glUniform1fv");
  ok &= load_gl(g.UniformMatrix3fv, "glUniformMatrix3fv");
  ok &= load_gl(g.UniformMatrix4fv, "glUniformMatrix4fv");
  ok &= load_gl(g.ActiveTexture, "glActiveTexture");
  ok &= load_gl(g.GenTextures, "glGenTextures");
  ok &= load_gl(g.DeleteTextures, "glDeleteTextures");
  ok &= load_gl(g.BindTexture, "glBindTexture");
  ok &= load_gl(g.TexImage2D, "glTexImage2D");
  ok &= load_gl(g.TexSubImage2D, "glTexSubImage2D");
  ok &= load_gl(g.TexParameteri, "glTexParameteri");
  g.GenerateMipmap = reinterpret_cast<decltype(g.GenerateMipmap)>(SDL_GL_GetProcAddress("glGenerateMipmap"));
  g.InvalidateFramebuffer = reinterpret_cast<decltype(g.InvalidateFramebuffer)>(SDL_GL_GetProcAddress("glInvalidateFramebuffer"));
  ok &= load_gl(g.Finish, "glFinish");
  g.FenceSync = reinterpret_cast<decltype(g.FenceSync)>(SDL_GL_GetProcAddress("glFenceSync"));
  g.ClientWaitSync = reinterpret_cast<decltype(g.ClientWaitSync)>(SDL_GL_GetProcAddress("glClientWaitSync"));
  g.DeleteSync = reinterpret_cast<decltype(g.DeleteSync)>(SDL_GL_GetProcAddress("glDeleteSync"));
  g.MemoryBarrier = reinterpret_cast<decltype(g.MemoryBarrier)>(SDL_GL_GetProcAddress("glMemoryBarrier"));
  ok &= load_gl(g.GenFramebuffers, "glGenFramebuffers");
  ok &= load_gl(g.DeleteFramebuffers, "glDeleteFramebuffers");
  ok &= load_gl(g.BindFramebuffer, "glBindFramebuffer");
  ok &= load_gl(g.FramebufferTexture2D, "glFramebufferTexture2D");
  ok &= load_gl(g.FramebufferRenderbuffer, "glFramebufferRenderbuffer");
  ok &= load_gl(g.CheckFramebufferStatus, "glCheckFramebufferStatus");
  ok &= load_gl(g.BlitFramebuffer, "glBlitFramebuffer");
  ok &= load_gl(g.GenRenderbuffers, "glGenRenderbuffers");
  ok &= load_gl(g.DeleteRenderbuffers, "glDeleteRenderbuffers");
  ok &= load_gl(g.BindRenderbuffer, "glBindRenderbuffer");
  ok &= load_gl(g.RenderbufferStorage, "glRenderbufferStorage");
  return ok;
}

void destroy_fbo(FboTarget& f) {
  invalidate_texture_bindings();
  g_st.boundFbo = ~GLuint(0);
  if (f.fbo) g_st.gl.DeleteFramebuffers(1, &f.fbo);
  if (f.colorTex) g_st.gl.DeleteTextures(1, &f.colorTex);
  if (f.palTex) g_st.gl.DeleteTextures(1, &f.palTex);
  if (f.palLutTex) g_st.gl.DeleteTextures(1, &f.palLutTex);
  if (f.palFbo) g_st.gl.DeleteFramebuffers(1, &f.palFbo);
  if (f.depthRb) g_st.gl.DeleteRenderbuffers(1, &f.depthRb);
  f = {};
}

bool ensure_fbo(FboTarget& f, uint32_t w, uint32_t h, bool withDepth) {
  if (w == 0 || h == 0) return false;
  if (f.fbo && f.width == w && f.height == h && (!withDepth || f.depthRb != 0)) {
    return true;
  }
  destroy_fbo(f);
  auto& g = g_st.gl;
  g.GenTextures(1, &f.colorTex);
  g.BindTexture(kGL_TEXTURE_2D, f.colorTex);
  g.TexParameteri(kGL_TEXTURE_2D, kGL_TEXTURE_MIN_FILTER, kGL_LINEAR);
  g.TexParameteri(kGL_TEXTURE_2D, kGL_TEXTURE_MAG_FILTER, kGL_LINEAR);
  g.TexParameteri(kGL_TEXTURE_2D, kGL_TEXTURE_WRAP_S, kGL_CLAMP_TO_EDGE);
  g.TexParameteri(kGL_TEXTURE_2D, kGL_TEXTURE_WRAP_T, kGL_CLAMP_TO_EDGE);
  f.minFilter = f.magFilter = kGL_LINEAR;
  f.wrapS = f.wrapT = kGL_CLAMP_TO_EDGE;
  invalidate_texture_bindings();
  g_st.boundFbo = ~GLuint(0);
  g.TexImage2D(kGL_TEXTURE_2D, 0, kGL_RGBA8, static_cast<GLsizei>(w), static_cast<GLsizei>(h), 0, kGL_RGBA,
               kGL_UNSIGNED_BYTE, nullptr);
  g.GenFramebuffers(1, &f.fbo);
  g.BindFramebuffer(kGL_FRAMEBUFFER, f.fbo);
  g.FramebufferTexture2D(kGL_FRAMEBUFFER, kGL_COLOR_ATTACHMENT0, kGL_TEXTURE_2D, f.colorTex, 0);
  if (withDepth) {
    g.GenRenderbuffers(1, &f.depthRb);
    g.BindRenderbuffer(kGL_RENDERBUFFER, f.depthRb);
    g.RenderbufferStorage(kGL_RENDERBUFFER, kGL_DEPTH24_STENCIL8, static_cast<GLsizei>(w), static_cast<GLsizei>(h));
    g.FramebufferRenderbuffer(kGL_FRAMEBUFFER, kGL_DEPTH_STENCIL_ATTACHMENT, kGL_RENDERBUFFER, f.depthRb);
  }
  const GLenum status = g.CheckFramebufferStatus(kGL_FRAMEBUFFER);
  g.BindFramebuffer(kGL_FRAMEBUFFER, 0);
  if (status != kGL_FRAMEBUFFER_COMPLETE) {
    Log.error("FBO {}x{} incomplete: 0x{:x}", w, h, status);
    destroy_fbo(f);
    return false;
  }
  f.width = w;
  f.height = h;
  return true;
}

const FboTarget& active_target() noexcept {
  return (g_st.inOffscreen && g_st.activeOffscreen && g_st.activeOffscreen->fbo) ? *g_st.activeOffscreen : g_st.efb;
}

// ---- Big/Little-endian vertex readers ----
inline uint16_t read_u16(const uint8_t* p, bool le) noexcept {
  if (le) {
    uint16_t v;
    std::memcpy(&v, p, 2);
    return v;
  }
  return static_cast<uint16_t>((uint16_t{p[0]} << 8) | p[1]);
}

inline uint32_t read_u32(const uint8_t* p, bool le) noexcept {
  if (le) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
  }
  return (uint32_t{p[0]} << 24) | (uint32_t{p[1]} << 16) | (uint32_t{p[2]} << 8) | p[3];
}

inline float read_f32(const uint8_t* p, bool le) noexcept {
  const uint32_t w = read_u32(p, le);
  float f;
  std::memcpy(&f, &w, 4);
  return f;
}

inline float read_comp(const uint8_t* p, GXCompType type, float scale, bool le) noexcept {
  switch (type) {
  case GX_U8:
    return static_cast<float>(p[0]) * scale;
  case GX_S8:
    return static_cast<float>(static_cast<int8_t>(p[0])) * scale;
  case GX_U16:
    return static_cast<float>(read_u16(p, le)) * scale;
  case GX_S16:
    return static_cast<float>(static_cast<int16_t>(read_u16(p, le))) * scale;
  case GX_F32:
    return read_f32(p, le);
  default:
    return 0.0f;
  }
}

inline size_t comp_byte_size(GXCompType type) noexcept {
  switch (type) {
  case GX_U8:
  case GX_S8:
    return 1;
  case GX_U16:
  case GX_S16:
    return 2;
  case GX_F32:
    return 4;
  default:
    return 1;
  }
}

inline size_t color_byte_size(GXCompType type) noexcept {
  switch (type) {
  case GX_RGB565:
  case GX_RGBA4:
    return 2;
  case GX_RGB8:
  case GX_RGBA6:
    return 3;
  case GX_RGBX8:
  case GX_RGBA8:
    return 4;
  default:
    return 4;
  }
}

inline void read_color_rgba8(const uint8_t* p, GXCompType type, bool le, uint8_t out[4]) noexcept {
  switch (type) {
  case GX_RGB565: {
    const uint16_t v = read_u16(p, le);
    out[0] = static_cast<uint8_t>(((v >> 11) & 0x1F) * 255 / 31);
    out[1] = static_cast<uint8_t>(((v >> 5) & 0x3F) * 255 / 63);
    out[2] = static_cast<uint8_t>((v & 0x1F) * 255 / 31);
    out[3] = 255;
  } break;
  case GX_RGB8:
    out[0] = p[0];
    out[1] = p[1];
    out[2] = p[2];
    out[3] = 255;
    break;
  case GX_RGBX8:
    out[0] = p[0];
    out[1] = p[1];
    out[2] = p[2];
    out[3] = 255;
    break;
  case GX_RGBA4: {
    const uint16_t v = read_u16(p, le);
    out[0] = static_cast<uint8_t>(((v >> 12) & 0xF) * 17);
    out[1] = static_cast<uint8_t>(((v >> 8) & 0xF) * 17);
    out[2] = static_cast<uint8_t>(((v >> 4) & 0xF) * 17);
    out[3] = static_cast<uint8_t>((v & 0xF) * 17);
  } break;
  case GX_RGBA6: {
    const uint32_t v = le ? (uint32_t{p[0]} | (uint32_t{p[1]} << 8) | (uint32_t{p[2]} << 16))
                          : ((uint32_t{p[0]} << 16) | (uint32_t{p[1]} << 8) | p[2]);
    out[0] = static_cast<uint8_t>(((v >> 18) & 0x3F) * 255 / 63);
    out[1] = static_cast<uint8_t>(((v >> 12) & 0x3F) * 255 / 63);
    out[2] = static_cast<uint8_t>(((v >> 6) & 0x3F) * 255 / 63);
    out[3] = static_cast<uint8_t>((v & 0x3F) * 255 / 63);
  } break;
  case GX_RGBA8:
  default:
    out[0] = p[0];
    out[1] = p[1];
    out[2] = p[2];
    out[3] = p[3];
    break;
  }
}

// ---- GXState -> gx-gles enum converters ----
::gx::ColorArg map_color_arg(GXTevColorArg a) noexcept {
  using C = ::gx::ColorArg;
  switch (a) {
  case GX_CC_CPREV: return C::PrevColor;
  case GX_CC_APREV: return C::PrevAlpha;
  case GX_CC_C0: return C::Reg0Color;
  case GX_CC_A0: return C::Reg0Alpha;
  case GX_CC_C1: return C::Reg1Color;
  case GX_CC_A1: return C::Reg1Alpha;
  case GX_CC_C2: return C::Reg2Color;
  case GX_CC_A2: return C::Reg2Alpha;
  case GX_CC_TEXC: return C::TexColor;
  case GX_CC_TEXA: return C::TexAlpha;
  case GX_CC_RASC: return C::RasColor;
  case GX_CC_RASA: return C::RasAlpha;
  case GX_CC_ONE: return C::One;
  case GX_CC_HALF: return C::Half;
  case GX_CC_KONST: return C::Konst;
  default: return C::Zero;
  }
}

::gx::AlphaArg map_alpha_arg(GXTevAlphaArg a) noexcept {
  using A = ::gx::AlphaArg;
  switch (a) {
  case GX_CA_APREV: return A::Prev;
  case GX_CA_A0: return A::Reg0;
  case GX_CA_A1: return A::Reg1;
  case GX_CA_A2: return A::Reg2;
  case GX_CA_TEXA: return A::Tex;
  case GX_CA_RASA: return A::Ras;
  case GX_CA_KONST: return A::Konst;
  default: return A::Zero;
  }
}

::gx::Register map_reg(GXTevRegID r) noexcept {
  switch (r) {
  case GX_TEVREG0: return ::gx::Register::Reg0;
  case GX_TEVREG1: return ::gx::Register::Reg1;
  case GX_TEVREG2: return ::gx::Register::Reg2;
  default: return ::gx::Register::Prev;
  }
}

::gx::Op map_op(GXTevOp o) noexcept {
  using O = ::gx::Op;
  switch (o) {
  case GX_TEV_ADD: return O::Add;
  case GX_TEV_SUB: return O::Sub;
  case GX_TEV_COMP_R8_GT: return O::R8Gt;
  case GX_TEV_COMP_R8_EQ: return O::R8Eq;
  case GX_TEV_COMP_GR16_GT: return O::GR16Gt;
  case GX_TEV_COMP_GR16_EQ: return O::GR16Eq;
  case GX_TEV_COMP_BGR24_GT: return O::BGR24Gt;
  case GX_TEV_COMP_BGR24_EQ: return O::BGR24Eq;
  case GX_TEV_COMP_RGB8_GT: return O::RGB8Gt;
  case GX_TEV_COMP_RGB8_EQ: return O::RGB8Eq;
  default: return O::Add;
  }
}

::gx::Bias map_bias(GXTevBias b) noexcept {
  switch (b) {
  case GX_TB_ADDHALF: return ::gx::Bias::AddHalf;
  case GX_TB_SUBHALF: return ::gx::Bias::SubHalf;
  default: return ::gx::Bias::Zero;
  }
}

::gx::Scale map_scale(GXTevScale s) noexcept {
  switch (s) {
  case GX_CS_SCALE_2: return ::gx::Scale::Two;
  case GX_CS_SCALE_4: return ::gx::Scale::Four;
  case GX_CS_DIVIDE_2: return ::gx::Scale::Divide2;
  default: return ::gx::Scale::One;
  }
}

::gx::Channel map_chan(GXTevColorChan c) noexcept {
  switch (c) {
  case GX_CH_RED: return ::gx::Channel::R;
  case GX_CH_GREEN: return ::gx::Channel::G;
  case GX_CH_BLUE: return ::gx::Channel::B;
  default: return ::gx::Channel::A;
  }
}

::gx::Raster map_raster(GXChannelID ch) noexcept {
  switch (ch) {
  case GX_COLOR0:
  case GX_ALPHA0:
  case GX_COLOR0A0:
    return ::gx::Raster::Color0;
  case GX_COLOR1:
  case GX_ALPHA1:
  case GX_COLOR1A1:
    return ::gx::Raster::Color1;
  case GX_ALPHA_BUMP:
    return ::gx::Raster::AlphaBump;
  case GX_ALPHA_BUMPN:
    return ::gx::Raster::NormalizedAlphaBump;
  default:
    return ::gx::Raster::Zero;
  }
}

::gx::Compare map_compare(GXCompare c) noexcept {
  using C = ::gx::Compare;
  switch (c) {
  case GX_NEVER: return C::Never;
  case GX_LESS: return C::Less;
  case GX_EQUAL: return C::Equal;
  case GX_LEQUAL: return C::LEqual;
  case GX_GREATER: return C::Greater;
  case GX_NEQUAL: return C::NEqual;
  case GX_GEQUAL: return C::GEqual;
  default: return C::Always;
  }
}

::gx::AlphaLogic map_alpha_op(GXAlphaOp op) noexcept {
  switch (op) {
  case GX_AOP_AND: return ::gx::AlphaLogic::And;
  case GX_AOP_OR: return ::gx::AlphaLogic::Or;
  case GX_AOP_XOR: return ::gx::AlphaLogic::Xor;
  default: return ::gx::AlphaLogic::Xnor;
  }
}

::gx::FogType map_fog(GXFogType t) noexcept {
  switch (t) {
  case GX_FOG_PERSP_LIN:
  case GX_FOG_ORTHO_LIN:
    return ::gx::FogType::Linear;
  case GX_FOG_PERSP_EXP:
  case GX_FOG_ORTHO_EXP:
    return ::gx::FogType::Exp;
  case GX_FOG_PERSP_EXP2:
  case GX_FOG_ORTHO_EXP2:
    return ::gx::FogType::Exp2;
  case GX_FOG_PERSP_REVEXP:
  case GX_FOG_ORTHO_REVEXP:
    return ::gx::FogType::InvExp;
  case GX_FOG_PERSP_REVEXP2:
  case GX_FOG_ORTHO_REVEXP2:
    return ::gx::FogType::InvExp2;
  default:
    return ::gx::FogType::None;
  }
}

GLenum map_gl_compare(GXCompare c) noexcept {
  switch (c) {
  case GX_NEVER: return kGL_NEVER;
  case GX_LESS: return kGL_LESS;
  case GX_EQUAL: return kGL_EQUAL;
  case GX_LEQUAL: return kGL_LEQUAL;
  case GX_GREATER: return kGL_GREATER;
  case GX_NEQUAL: return kGL_NOTEQUAL;
  case GX_GEQUAL: return kGL_GEQUAL;
  default: return kGL_ALWAYS;
  }
}

GLenum map_gl_blend_src(GXBlendFactor f) noexcept {
  switch (f) {
  case GX_BL_ZERO: return kGL_ZERO;
  case GX_BL_ONE: return kGL_ONE;
  case GX_BL_SRCCLR: return kGL_DST_COLOR;
  case GX_BL_INVSRCCLR: return kGL_ONE_MINUS_DST_COLOR;
  case GX_BL_SRCALPHA: return kGL_SRC_ALPHA;
  case GX_BL_INVSRCALPHA: return kGL_ONE_MINUS_SRC_ALPHA;
  case GX_BL_DSTALPHA: return kGL_DST_ALPHA;
  case GX_BL_INVDSTALPHA: return kGL_ONE_MINUS_DST_ALPHA;
  default: return kGL_ONE;
  }
}

GLenum map_gl_blend_dst(GXBlendFactor f) noexcept {
  switch (f) {
  case GX_BL_ZERO: return kGL_ZERO;
  case GX_BL_ONE: return kGL_ONE;
  case GX_BL_SRCCLR: return kGL_SRC_COLOR;
  case GX_BL_INVSRCCLR: return kGL_ONE_MINUS_SRC_COLOR;
  case GX_BL_SRCALPHA: return kGL_SRC_ALPHA;
  case GX_BL_INVSRCALPHA: return kGL_ONE_MINUS_SRC_ALPHA;
  case GX_BL_DSTALPHA: return kGL_DST_ALPHA;
  case GX_BL_INVDSTALPHA: return kGL_ONE_MINUS_DST_ALPHA;
  default: return kGL_ZERO;
  }
}

GLint map_gl_wrap(GXTexWrapMode m) noexcept {
  switch (m) {
  case GX_REPEAT: return kGL_REPEAT;
  case GX_MIRROR: return kGL_MIRRORED_REPEAT;
  default: return kGL_CLAMP_TO_EDGE;
  }
}

GLint map_gl_filter(GXTexFilter f) noexcept {
  switch (f) {
  case GX_NEAR:
  case GX_NEAR_MIP_NEAR:
  case GX_NEAR_MIP_LIN:
    return kGL_NEAREST;
  default:
    return kGL_LINEAR;
  }
}

GLint map_gl_min_filter(GXTexFilter f, bool hasMips) noexcept {
  if (!hasMips) return map_gl_filter(f);
  switch (f) {
  case GX_NEAR: return kGL_NEAREST;
  case GX_NEAR_MIP_NEAR: return kGL_NEAREST_MIPMAP_NEAREST;
  case GX_NEAR_MIP_LIN: return kGL_NEAREST_MIPMAP_LINEAR;
  case GX_LIN_MIP_NEAR: return kGL_LINEAR_MIPMAP_NEAREST;
  case GX_LIN_MIP_LIN: return kGL_LINEAR_MIPMAP_LINEAR;
  default: return kGL_LINEAR;
  }
}

GLuint compile_shader(GLenum type, const std::string& src);

bool ensure_palette_program() {
  if (g_st.palProg) return true;
  auto& g = g_st.gl;
  const GLuint vs = compile_shader(kGL_VERTEX_SHADER, R"(#version 320 es
void main() {
  vec2 p = vec2((gl_VertexID & 1) * 4 - 1, (gl_VertexID & 2) * 2 - 1);
  gl_Position = vec4(p, 0.0, 1.0);
})");
  const GLuint fs = compile_shader(kGL_FRAGMENT_SHADER, R"(#version 320 es
precision highp float;
precision highp int;
uniform sampler2D u_src, u_lut;
uniform int u_isC4, u_maxIdx;
out vec4 fragColor;
void main() {
  int rawByte = int(texelFetch(u_src, ivec2(gl_FragCoord.xy), 0).r * 255.0 + 0.5);
  int idx = min(u_isC4 != 0 ? (rawByte >> 4) : rawByte, u_maxIdx);
  fragColor = texelFetch(u_lut, ivec2(idx, 0), 0);
})");
  if (vs && fs) {
    GLuint prog = g.CreateProgram();
    g.AttachShader(prog, vs); g.AttachShader(prog, fs); g.LinkProgram(prog);
    GLint ok = 0; g.GetProgramiv(prog, kGL_LINK_STATUS, &ok);
    if (ok) {
      g_st.palProg = prog;
      g_st.palSrc = g.GetUniformLocation(prog, "u_src");
      g_st.palLut = g.GetUniformLocation(prog, "u_lut");
      g_st.palIsC4 = g.GetUniformLocation(prog, "u_isC4");
      g_st.palMaxIdx = g.GetUniformLocation(prog, "u_maxIdx");
      g.GenVertexArrays(1, &g_st.palVao);
    } else {
      std::array<char, 1024> log{};
      g.GetProgramInfoLog(prog, static_cast<GLsizei>(log.size()), nullptr, log.data());
      Log.error("GLES palette program link failed: {}", log.data());
      g.DeleteProgram(prog);
    }
  }
  if (vs) g.DeleteShader(vs);
  if (fs) g.DeleteShader(fs);
  return g_st.palProg != 0;
}

static bool texture_decode_format(uint32_t format, ::gx::tex_decode::Format& fmt) noexcept {
  namespace td = ::gx::tex_decode;
  switch (format) {
  case GX_TF_I4: fmt = td::Format::I4; break;
  case GX_TF_I8: fmt = td::Format::I8; break;
  case GX_TF_IA4: fmt = td::Format::IA4; break;
  case GX_TF_IA8: fmt = td::Format::IA8; break;
  case GX_TF_RGB565: fmt = td::Format::RGB565; break;
  case GX_TF_RGB5A3: fmt = td::Format::RGB5A3; break;
  case GX_TF_RGBA8: fmt = td::Format::RGBA8; break;
  case GX_TF_CMPR: fmt = td::Format::CMPR; break;
  case GX_TF_C4: fmt = td::Format::CI4; break;
  case GX_TF_C8: fmt = td::Format::CI8; break;
  case GX_TF_C14X2: fmt = td::Format::CI14X2; break;
  default: return false;
  }
  return true;
}

bool decode_gx_texture(const GXTexObj_& obj, const GXTlutObj_* tlutObj, ::gx::tex_decode::Image& img) noexcept {
  namespace td = ::gx::tex_decode;
  td::Format fmt;
  if (!texture_decode_format(obj.format(), fmt)) return false;
  const bool copyIntensityToAlpha = obj.format() == GX_TF_I4 || obj.format() == GX_TF_I8;

  td::Tlut tlutData;
  const td::Tlut* tlutPtr = nullptr;
  if (is_palette_format(obj.format())) {
    if (!tlutObj || !tlutObj->data || tlutObj->numEntries == 0) {
      return false;
    }
    switch (tlutObj->format) {
    case GX_TL_IA8: tlutData.format = td::TlutFormat::IA8; break;
    case GX_TL_RGB565: tlutData.format = td::TlutFormat::RGB565; break;
    case GX_TL_RGB5A3: tlutData.format = td::TlutFormat::RGB5A3; break;
    default: tlutData.format = td::TlutFormat::RGB5A3; break;
    }
    const size_t tlutBytes = static_cast<size_t>(tlutObj->numEntries) * 2;
    tlutData.bytes.resize(tlutBytes);
    std::memcpy(tlutData.bytes.data(), tlutObj->data, tlutBytes);
    tlutPtr = &tlutData;
  }

  const size_t encSize = td::EncodedSize(fmt, obj.width(), obj.height());
  if (!td::Decode(fmt, obj.width(), obj.height(), static_cast<const uint8_t*>(obj.data), encSize, img, tlutPtr)) {
    return false;
  }
  if (copyIntensityToAlpha) {
    for (size_t i = 0; i < img.rgba.size(); i += 4) {
      img.rgba[i + 3] = img.rgba[i];
    }
  }

  return true;
}

// ---- Texture lookup / decode via gx-gles ----
GLuint resolve_texture(GXTexMapID id) {
  auto& gx = exec_gx();
  const auto& obj = gx.loadedTextures[id];
  const auto* slotTlut = is_palette_format(obj.format()) && obj.tlut < MaxTluts
      ? &gx.loadedTluts[obj.tlut] : nullptr;
  auto& slotCache = g_st.slotTextures[id];
  const auto& prev = slotCache.obj;
  if (slotCache.glTex && prev.texObjId == obj.texObjId && prev.texDataVersion == obj.texDataVersion &&
      prev.data == obj.data && prev.width() == obj.width() && prev.height() == obj.height() &&
      prev.format() == obj.format() && prev.mode0 == obj.mode0 && prev.tlut == obj.tlut &&
      slotCache.tlutData == (slotTlut ? slotTlut->data : nullptr) &&
      slotCache.tlutFormat == (slotTlut ? static_cast<uint32_t>(slotTlut->format) : 0u) &&
      slotCache.tlutVersion == (slotTlut ? slotTlut->tlutDataVersion : 0u) &&
      slotCache.tlutEntries == (slotTlut ? slotTlut->numEntries : 0u)) {
    bind_texture(static_cast<int>(id), slotCache.glTex);
    return slotCache.glTex;
  }
  const auto remember = [&](GLuint tex) {
    slotCache.obj = obj;
    slotCache.tlutData = slotTlut ? slotTlut->data : nullptr;
    slotCache.tlutFormat = slotTlut ? static_cast<uint32_t>(slotTlut->format) : 0u;
    slotCache.tlutVersion = slotTlut ? slotTlut->tlutDataVersion : 0u;
    slotCache.tlutEntries = slotTlut ? slotTlut->numEntries : 0u;
    slotCache.glTex = tex;
    return tex;
  };
  const auto fallback = [&](const char* reason) {
    static unsigned warnings = 0;
    if (warnings < 10) {
      ++warnings;
      Log.warn("GLES texture fallback ({}): format={} width={} height={} texObjId={}", reason,
               static_cast<unsigned>(obj.format()), obj.width(), obj.height(), obj.texObjId);
    }
    return g_st.whiteTex;
  };
  if (obj.width() == 0 || obj.height() == 0) {
    return g_st.whiteTex;
  }
  // Check if this address is an EFB copy target
  if (auto it = g_st.copyTargets.find(obj.data); it != g_st.copyTargets.end() &&
      it->second.active() && it->second.active()->colorTex != 0) {
    auto& target = *it->second.active();
    const auto* tlut = is_palette_format(obj.format()) && obj.tlut < MaxTluts
                           ? &gx.loadedTluts[obj.tlut] : nullptr;
    if (tlut && tlut->data && tlut->numEntries > 0) {
      auto& g = g_st.gl;
      if (!target.palTex || target.palCopyVer != target.copyVersion || target.palTlutData != tlut->data ||
          target.palTlutFmt != static_cast<uint32_t>(tlut->format) || target.palTlutVer != tlut->tlutDataVersion ||
          target.palNumEntries != tlut->numEntries || target.palTexFmt != obj.format()) {
        if (tlut->numEntries > 256 || !ensure_palette_program()) return fallback("palette pass unavailable");
        const auto savedTextures = g_st.boundTex;
        const bool lutChanged = !target.palLutTex || target.palTlutData != tlut->data ||
            target.palTlutFmt != static_cast<uint32_t>(tlut->format) ||
            target.palTlutVer != tlut->tlutDataVersion || target.palNumEntries != tlut->numEntries;
        if (lutChanged) {
          std::vector<uint8_t> out(size_t(tlut->numEntries) * 4);
          const auto* palette = static_cast<const uint8_t*>(tlut->data);
          const auto expand = [](unsigned value, unsigned max) { return static_cast<uint8_t>((value * 255) / max); };
          for (size_t i = 0; i < tlut->numEntries; ++i) {
            const uint16_t v = read_u16(palette + i * 2, false);
            auto* rgba = out.data() + i * 4;
            if (tlut->format == GX_TL_IA8) {
              rgba[0] = rgba[1] = rgba[2] = v & 0xff; rgba[3] = v >> 8;
            } else if (tlut->format == GX_TL_RGB565) {
              rgba[0] = expand((v >> 11) & 31, 31); rgba[1] = expand((v >> 5) & 63, 63);
              rgba[2] = expand(v & 31, 31); rgba[3] = 255;
            } else if (v & 0x8000) {
              rgba[0] = expand((v >> 10) & 31, 31); rgba[1] = expand((v >> 5) & 31, 31);
              rgba[2] = expand(v & 31, 31); rgba[3] = 255;
            } else {
              rgba[0] = expand((v >> 8) & 15, 15); rgba[1] = expand((v >> 4) & 15, 15);
              rgba[2] = expand(v & 15, 15); rgba[3] = expand((v >> 12) & 7, 7);
            }
          }
          if (!target.palLutTex) g.GenTextures(1, &target.palLutTex);
          bind_texture(1, target.palLutTex);
          g.TexParameteri(kGL_TEXTURE_2D, kGL_TEXTURE_MIN_FILTER, kGL_NEAREST);
          g.TexParameteri(kGL_TEXTURE_2D, kGL_TEXTURE_MAG_FILTER, kGL_NEAREST);
          g.TexParameteri(kGL_TEXTURE_2D, kGL_TEXTURE_WRAP_S, kGL_CLAMP_TO_EDGE);
          g.TexParameteri(kGL_TEXTURE_2D, kGL_TEXTURE_WRAP_T, kGL_CLAMP_TO_EDGE);
          g.PixelStorei(kGL_UNPACK_ALIGNMENT, 1);
          g.TexImage2D(kGL_TEXTURE_2D, 0, kGL_RGBA8, tlut->numEntries, 1, 0, kGL_RGBA, kGL_UNSIGNED_BYTE, out.data());
        }
        if (!target.palTex) {
          g.GenTextures(1, &target.palTex);
          bind_texture(0, target.palTex);
          g.TexImage2D(kGL_TEXTURE_2D, 0, kGL_RGBA8, target.width, target.height, 0, kGL_RGBA, kGL_UNSIGNED_BYTE, nullptr);
          g.GenFramebuffers(1, &target.palFbo);
          g.BindFramebuffer(kGL_FRAMEBUFFER, target.palFbo);
          g.FramebufferTexture2D(kGL_FRAMEBUFFER, kGL_COLOR_ATTACHMENT0, kGL_TEXTURE_2D, target.palTex, 0);
          if (g.CheckFramebufferStatus(kGL_FRAMEBUFFER) != kGL_FRAMEBUFFER_COMPLETE) {
            Log.error("GLES palette framebuffer incomplete");
            g.BindFramebuffer(kGL_FRAMEBUFFER, active_target().fbo);
            g_st.boundFbo = active_target().fbo;
            g.DeleteFramebuffers(1, &target.palFbo); target.palFbo = 0;
            g.DeleteTextures(1, &target.palTex); target.palTex = 0;
            invalidate_texture_bindings();
            for (int unit = 0; unit < 2; ++unit)
              if (savedTextures[unit] != ~GLuint(0)) bind_texture(unit, savedTextures[unit]);
            return fallback("palette framebuffer incomplete");
          }
        }
        g.BindFramebuffer(kGL_FRAMEBUFFER, target.palFbo);
        g.Viewport(0, 0, target.width, target.height);
        g.Disable(kGL_SCISSOR_TEST); g.Disable(kGL_BLEND); g.Disable(kGL_DEPTH_TEST); g.Disable(kGL_CULL_FACE);
        g.ColorMask(kGL_TRUE, kGL_TRUE, kGL_TRUE, kGL_TRUE);
        const GLuint prevProg = g_st.boundProgram;
        g.UseProgram(g_st.palProg);
        bind_texture(0, target.colorTex); bind_texture(1, target.palLutTex);
        g.Uniform1i(g_st.palSrc, 0); g.Uniform1i(g_st.palLut, 1);
        g.Uniform1i(g_st.palIsC4, obj.format() == GX_TF_C4); g.Uniform1i(g_st.palMaxIdx, tlut->numEntries - 1);
        g.BindVertexArray(g_st.palVao);
        g.DrawArrays(kGL_TRIANGLES, 0, 3);
        g.BindVertexArray(g_st.vao);
        g.BindFramebuffer(kGL_FRAMEBUFFER, active_target().fbo);
        g_st.boundFbo = active_target().fbo;
        if (prevProg) g.UseProgram(prevProg);
        g_st.boundProgram = prevProg; g_st.lastProg = nullptr;
        g_st.hasVp = false; g_st.curScissorEnabled = -1;
        g_st.curBlendMode = g_st.curDepthTest = g_st.curCullMode = g_st.curColorMask = -1;
        for (int unit = 0; unit < 2; ++unit)
          if (savedTextures[unit] != ~GLuint(0)) bind_texture(unit, savedTextures[unit]);
        g_st.activeTexUnit = -1;
        target.palCopyVer = target.copyVersion;
        target.palTlutData = tlut->data;
        target.palTlutFmt = static_cast<uint32_t>(tlut->format);
        target.palTlutVer = tlut->tlutDataVersion;
        target.palNumEntries = tlut->numEntries;
        target.palTexFmt = static_cast<GXTexFmt>(obj.format());
      }
      bind_texture(static_cast<int>(id), target.palTex);
      SamplerCache sampler{target.palWrapS, target.palWrapT, target.palMinF, target.palMagF};
      apply_sampler(sampler, obj);
      target.palWrapS = sampler.wrapS; target.palWrapT = sampler.wrapT;
      target.palMinF = sampler.minFilter; target.palMagF = sampler.magFilter;
      return remember(target.palTex);
    }
    bind_texture(static_cast<int>(id), target.colorTex);
    apply_sampler(target, obj);
    return remember(target.colorTex);
  }
  if (!obj.data) return g_st.whiteTex;

  const bool isPal = is_palette_format(obj.format());
  const GXTlutObj_* tlutObj = (isPal && obj.tlut < MaxTluts) ? &gx.loadedTluts[obj.tlut] : nullptr;

  const uint32_t curTlutVer = tlutObj ? tlutObj->tlutDataVersion : 0u;
  TexCacheKey key{
      .data = obj.data,
      .width = obj.width(),
      .height = obj.height(),
      .format = obj.format(),
      .tlutData = tlutObj ? tlutObj->data : nullptr,
      .tlutFormat = tlutObj ? static_cast<uint32_t>(tlutObj->format) : 0u,
  };
  CachedTex* existing = nullptr;
  if (auto it = g_st.textures.find(key); it != g_st.textures.end()) {
    if (it->second.texDataVersion == obj.texDataVersion && it->second.tlutVersion == curTlutVer && it->second.texObjId == obj.texObjId) {
      bind_texture(static_cast<int>(id), it->second.glTex);
      const bool wantsMips = obj.min_filter() >= GX_NEAR_MIP_NEAR && g_st.gl.GenerateMipmap != nullptr;
      if (wantsMips && !it->second.hasMips) {
        g_st.gl.GenerateMipmap(kGL_TEXTURE_2D);
        it->second.hasMips = true;
      }
      apply_sampler(it->second, obj, it->second.hasMips);
      return remember(it->second.glTex);
    }
    existing = &it->second;
  }

  g_st.accTexMiss++;
  g_st.frameTexMiss++;
  if (obj.width() > g_st.maxTextureSize || obj.height() > g_st.maxTextureSize) return fallback("oversized");
  ::gx::tex_decode::Image img;
  if (!decode_gx_texture(obj, tlutObj, img)) return fallback("decode failure");

  auto& g = g_st.gl;
  const bool wantsMips = obj.min_filter() >= GX_NEAR_MIP_NEAR && g.GenerateMipmap != nullptr;
  if (existing && existing->glTex && existing->width == img.width && existing->height == img.height) {
    bind_texture(static_cast<int>(id), existing->glTex);
    g.PixelStorei(kGL_UNPACK_ALIGNMENT, 1);
    g.TexSubImage2D(kGL_TEXTURE_2D, 0, 0, 0, static_cast<GLsizei>(img.width), static_cast<GLsizei>(img.height),
                    kGL_RGBA, kGL_UNSIGNED_BYTE, img.rgba.data());
    if (wantsMips || existing->hasMips) {
      g.GenerateMipmap(kGL_TEXTURE_2D);
      existing->hasMips = true;
    }
    existing->texObjId = obj.texObjId;
    existing->texDataVersion = obj.texDataVersion;
    existing->tlutVersion = curTlutVer;
    apply_sampler(*existing, obj, existing->hasMips);
    return remember(existing->glTex);
  }
  GLuint glTex = 0;
  g.GenTextures(1, &glTex);
  invalidate_texture_bindings();
  bind_texture(static_cast<int>(id), glTex);
  g.PixelStorei(kGL_UNPACK_ALIGNMENT, 1);
  g.TexImage2D(kGL_TEXTURE_2D, 0, kGL_RGBA8, static_cast<GLsizei>(img.width), static_cast<GLsizei>(img.height), 0,
               kGL_RGBA, kGL_UNSIGNED_BYTE, img.rgba.data());
  CachedTex entry{};
  entry.glTex = glTex; entry.width = img.width; entry.height = img.height; entry.texObjId = obj.texObjId;
  entry.texDataVersion = obj.texDataVersion; entry.tlutVersion = curTlutVer;
  if (wantsMips) {
    g.GenerateMipmap(kGL_TEXTURE_2D);
    entry.hasMips = true;
  }
  apply_sampler(entry, obj, entry.hasMips);
  g_st.textures.insert_or_assign(key, entry);
  return remember(glTex);
}

static uint8_t compute_needed_uni_mask(const GXState& gx) noexcept {
  uint8_t mask = gx.vtxDesc[GX_VA_PNMTXIDX] != GX_NONE ? 1 : 0;
  for (size_t i = 0; i < gx.colorChannelConfig.size(); ++i)
    if (gx.colorChannelConfig[i].lightingEnabled) mask |= 2;
  for (size_t i = 0; i < gx.numTexGens && i < gx.tcgs.size(); ++i) {
    if (static_cast<uint32_t>(gx.tcgs[i].mtx) >= GX_PNMTX0 &&
        static_cast<uint32_t>(gx.tcgs[i].mtx) <= GX_PNMTX9) mask |= 1;
    if (gx.tcgs[i].postMtx != GX_PTIDENTITY) mask |= 4;
    if (gx.tcgs[i].mtx != GX_IDENTITY) mask |= 16;
  }
  if (gx.numIndStages > 0) mask |= 8;
  if (gx.numTexGens > 0) mask |= 32;
  return mask;
}

static void remove_tex_index(uint32_t id, const TexCacheKey& key) noexcept {
  auto it = g_st.prodTexIds.find(id);
  if (it == g_st.prodTexIds.end()) return;
  auto& keys = it->second;
  keys.erase(std::remove(keys.begin(), keys.end(), key), keys.end());
  if (keys.empty()) g_st.prodTexIds.erase(it);
}

static void clear_tex_ids(const TexCacheKey& key, ProducerTexMeta& meta) noexcept {
  for (auto& id : meta.ids) {
    if (id.valid) remove_tex_index(id.id, key);
    id.valid = false;
  }
  meta.nextId = 0;
}

static void add_tex_id(const TexCacheKey& key, ProducerTexMeta& meta, uint32_t id,
                       uint32_t version, uint32_t tlutVersion) noexcept {
  // Keep at most one tuple per object in an entry, so the reverse index is unique.
  for (auto& old : meta.ids) {
    if (old.valid && old.id == id) {
      remove_tex_index(old.id, key);
      old.valid = false;
    }
  }
  auto& dst = meta.ids[meta.nextId];
  if (dst.valid) remove_tex_index(dst.id, key);
  dst = {id, version, tlutVersion, true};
  meta.nextId = (meta.nextId + 1) % meta.ids.size();
  g_st.prodTexIds[id].push_back(key);
  meta.orphan = false;
  // A replaced tuple must not survive in the slot shortcut.
  for (auto& entry : g_st.prodSlotTex)
    if (entry.valid && entry.key == key) entry.valid = false;
}

static bool texture_content_hash(const GXTexObj_& obj, const GXTlutObj_* tlut, uint64_t& hash) noexcept {
  namespace td = ::gx::tex_decode;
  td::Format fmt;
  if (!obj.data || !obj.width() || !obj.height() || !texture_decode_format(obj.format(), fmt)) return false;
  const bool pal = is_palette_format(obj.format());
  if (pal && (!tlut || !tlut->data || !tlut->numEntries)) return false;
  XXH3_state_t state;
  XXH3_64bits_reset(&state);
  XXH3_64bits_update(&state, obj.data, td::EncodedSize(fmt, obj.width(), obj.height()));
  if (pal) {
    XXH3_64bits_update(&state, tlut->data, size_t(tlut->numEntries) * 2);
    XXH3_64bits_update(&state, &tlut->numEntries, sizeof(tlut->numEntries));
  }
  hash = XXH3_64bits_digest(&state);
  return true;
}

static void emit_sync_state(FrameSlot& slot, GXVtxFmt fmt, uint8_t dirty, uint8_t sendUniMask) noexcept {
  const auto& gx = g_gxState;
  uint8_t usedTexMask = 0;
  auto mark = [&](GXTexMapID id) {
    if (id >= GX_TEXMAP0 && id < GX_MAX_TEXMAP)
      usedTexMask |= static_cast<uint8_t>(1u << static_cast<unsigned>(id));
  };
  for (size_t i = 0; i < gx.numTevStages && i < gx.tevStages.size(); ++i) mark(gx.tevStages[i].texMapId);
  for (size_t i = 0; i < gx.numIndStages && i < gx.indStages.size(); ++i) mark(gx.indStages[i].texMapId);
  std::array<ResolvedTexBinding, MaxTextures> bindings{};
  if (dirty & (DirtyPipeline | DirtyTextures)) {
    for (size_t i = 0; i < MaxTextures; ++i) {
      if (!(usedTexMask & (1u << i))) continue;
      const auto& obj = gx.loadedTextures[i];
      auto& b = bindings[i];
      if (!obj.data || !obj.width() || !obj.height()) continue;
      const auto* tlut = is_palette_format(obj.format()) && obj.tlut < MaxTluts ? &gx.loadedTluts[obj.tlut] : nullptr;
      if (g_st.prodCopyTargets.contains(obj.data)) {
        b.kind = 2; b.copyDest = obj.data; b.obj = obj;
        if (tlut && tlut->data && tlut->numEntries && tlut->numEntries <= 32767 &&
            slot.tlutBytes.size() <= UINT32_MAX - size_t(tlut->numEntries) * 2) {
          b.tlutFormat = static_cast<uint8_t>(tlut->format);
          b.tlutBytesLen = static_cast<uint16_t>(tlut->numEntries * 2);
          b.tlutOffset = static_cast<uint32_t>(slot.tlutBytes.size());
          const auto* bytes = static_cast<const uint8_t*>(tlut->data);
          slot.tlutBytes.insert(slot.tlutBytes.end(), bytes, bytes + b.tlutBytesLen);
          b.tlutHash = XXH64(slot.tlutBytes.data() + b.tlutOffset, b.tlutBytesLen, 0);
        }
        continue;
      }
      const uint32_t tlutVersion = tlut ? tlut->tlutDataVersion : 0;
      TexCacheKey key{.data = obj.data, .width = obj.width(), .height = obj.height(), .format = obj.format(),
                      .tlutData = tlut ? tlut->data : nullptr,
                      .tlutFormat = tlut ? static_cast<uint32_t>(tlut->format) : 0u};
      auto& cached = g_st.prodSlotTex[i];
      if (cached.valid && cached.key == key && cached.texDataVersion == obj.texDataVersion &&
          cached.tlutVersion == tlutVersion && cached.texObjId == obj.texObjId) {
        if (cached.lastUsedFrame != g_st.prodTexFrame) {
          auto hit = g_st.prodTextures.find(key);
          if (hit != g_st.prodTextures.end()) hit->second.lastUsedFrame = g_st.prodTexFrame;
          cached.lastUsedFrame = g_st.prodTexFrame;
        }
        b.kind = 1; b.handle = cached.handle; b.obj = obj;
        continue;
      }
      auto hit = g_st.prodTextures.find(key);
      bool validated = false;
      if (hit != g_st.prodTextures.end()) {
        for (const auto& id : hit->second.ids)
          if (id.valid && id.id == obj.texObjId && id.texDataVersion == obj.texDataVersion &&
              id.tlutVersion == tlutVersion) { validated = true; break; }
      }
      uint64_t hash = 0;
      if (!validated) {
        if (!texture_content_hash(obj, tlut, hash)) continue;
        if (hit != g_st.prodTextures.end() && hit->second.contentHash == hash) {
          add_tex_id(key, hit->second, obj.texObjId, obj.texDataVersion, tlutVersion);
          validated = true;
        }
      }
      if (!validated) {
        ::gx::tex_decode::Image img;
        if (!decode_gx_texture(obj, tlut, img)) continue;
        if (hit == g_st.prodTextures.end()) {
          ProducerTexMeta meta{};
          meta.handle = g_st.nextTexHandle++;
          hit = g_st.prodTextures.emplace(key, std::move(meta)).first;
        } else {
          clear_tex_ids(key, hit->second);
        }
        auto& meta = hit->second;
        meta.contentHash = hash;
        add_tex_id(key, meta, obj.texObjId, obj.texDataVersion, tlutVersion);
        const uint32_t idx = static_cast<uint32_t>(slot.texUploads.size());
        slot.texUploads.push_back({meta.handle, obj.texObjId, img.width, img.height,
                                   obj.min_filter() >= GX_NEAR_MIP_NEAR, std::move(img.rgba)});
        cmd_write(slot, CmdOp::UploadTex); cmd_write(slot, idx);
      }
      hit->second.lastUsedFrame = g_st.prodTexFrame;
      hit->second.orphan = false;
      cached = {key, obj.texObjId, obj.texDataVersion, tlutVersion, hit->second.handle, true, g_st.prodTexFrame};
      b.kind = 1; b.handle = hit->second.handle; b.obj = obj;
    }
  }
  slot.cmds.ensure(4096);
  cmd_write(slot, CmdOp::SyncState); cmd_write(slot, dirty); cmd_write(slot, fmt);
  cmd_write(slot, gx.renderViewport); cmd_write(slot, gx.renderScissor);
  if (dirty & DirtyPipeline) {
    cmd_write(slot, gx.numChans);
    cmd_write(slot, gx.numIndStages);
    cmd_write(slot, gx.numTevStages);
    cmd_write(slot, gx.numTexGens);
    cmd_write(slot, gx.cullMode);
    cmd_write(slot, gx.blendMode);
    cmd_write(slot, gx.blendFacSrc);
    cmd_write(slot, gx.blendFacDst);
    cmd_write(slot, gx.blendOp);
    cmd_write(slot, gx.depthFunc);
    cmd_write(slot, gx.depthCompare);
    cmd_write(slot, gx.depthUpdate);
    cmd_write(slot, gx.colorUpdate);
    cmd_write(slot, gx.alphaUpdate);
    cmd_write(slot, gx.dstAlpha);
    cmd_write(slot, gx.alphaCompare);
    cmd_write(slot, gx.zCompLocBeforeTex);
    cmd_write(slot, gx.fog.type);
    cmd_write(slot, gx.lineWidth);
    cmd_write(slot, gx.pointSize);
    cmd_write(slot, gx.frontOffset);
    cmd_write(slot, gx.frontScale);
    cmd_write(slot, gx.backOffset);
    cmd_write(slot, gx.backScale);
    cmd_write(slot, gx.clamp);
    cmd_write(slot, gx.colorChannelConfig);
    for (size_t i = 0; i < gx.numTexGens && i < gx.tcgs.size(); ++i) cmd_write(slot, gx.tcgs[i]);
    for (size_t i = 0; i < gx.numTevStages && i < gx.tevStages.size(); ++i) cmd_write(slot, gx.tevStages[i]);
    cmd_write(slot, gx.tevSwapTable);
    for (size_t i = 0; i < gx.numIndStages && i < gx.indStages.size(); ++i) cmd_write(slot, gx.indStages[i]);
    cmd_write(slot, gx.vtxDesc);
    cmd_write(slot, gx.vtxFmts[fmt]);
    if (static_cast<size_t>(fmt) < 8) g_st.prodPendingVtxFmtMask &= ~(1u << fmt);
  }
  if (dirty & DirtyUniform) {
    const uint8_t uniMask = sendUniMask;
    cmd_write(slot, uniMask);
    cmd_write(slot, gx.currentPnMtx);
    if (uniMask & 1) cmd_write(slot, gx.pnMtx);
    else if (gx.currentPnMtx < MaxPnMtx) cmd_write(slot, gx.pnMtx[gx.currentPnMtx]);
    cmd_write(slot, gx.proj);
    cmd_write(slot, gx.projType);
    cmd_write(slot, gx.fog);
    cmd_write(slot, gx.colorRegs);
    cmd_write(slot, gx.kcolors);
    cmd_write(slot, gx.colorChannelState);
    if (uniMask & 2) cmd_write(slot, gx.lights);
    if (uniMask & 16) cmd_write(slot, gx.texMtxs);
    if (uniMask & 4) cmd_write(slot, gx.ptTexMtxs);
    if (uniMask & 8) cmd_write(slot, gx.indTexMtxs);
    if (uniMask & 32) cmd_write(slot, gx.texCoordScales);
    g_st.prodPendingUniMask &= ~sendUniMask;
    cmd_write(slot, gx.logicalViewport);
    cmd_write(slot, gx.logicalScissor);
    cmd_write(slot, gx.clearColor);
    cmd_write(slot, gx.clearDepth);
  } else if (dirty & DirtyImmediates) {
    cmd_write(slot, gx.currentPnMtx);
    if (gx.currentPnMtx < MaxPnMtx) cmd_write(slot, gx.pnMtx[gx.currentPnMtx]);
    cmd_write(slot, gx.logicalViewport);
    cmd_write(slot, gx.logicalScissor);
    cmd_write(slot, gx.clearColor);
    cmd_write(slot, gx.clearDepth);
  }
  if (dirty & (DirtyPipeline | DirtyTextures)) {
    cmd_write(slot, usedTexMask);
    for (size_t i = 0; i < MaxTextures; ++i)
      if (usedTexMask & (1u << i)) cmd_write(slot, bindings[i]);
  }
}

// Decode the state payload in the same order as emit_sync_state.
static void read_worker_sync_state(const uint8_t*& p, const uint8_t* end) noexcept {
  auto& gx = g_st.workerGxState;
  const auto dirty = cmd_read<uint8_t>(p, end);
  const auto fmt = cmd_read<GXVtxFmt>(p, end);
#define READ_GX(field) gx.field = cmd_read<decltype(gx.field)>(p, end)
  READ_GX(renderViewport); READ_GX(renderScissor);
  if (dirty & DirtyPipeline) {
    READ_GX(numChans); READ_GX(numIndStages); READ_GX(numTevStages); READ_GX(numTexGens);
    READ_GX(cullMode); READ_GX(blendMode); READ_GX(blendFacSrc); READ_GX(blendFacDst);
    READ_GX(blendOp); READ_GX(depthFunc); READ_GX(depthCompare); READ_GX(depthUpdate);
    READ_GX(colorUpdate); READ_GX(alphaUpdate); READ_GX(dstAlpha); READ_GX(alphaCompare);
    READ_GX(zCompLocBeforeTex); READ_GX(fog.type); READ_GX(lineWidth); READ_GX(pointSize);
    READ_GX(frontOffset); READ_GX(frontScale); READ_GX(backOffset); READ_GX(backScale);
    READ_GX(clamp);
#define READ_ELEMENTS(field, count) \
    for (size_t i = 0; i < (count) && i < gx.field.size(); ++i) \
      gx.field[i] = cmd_read<std::remove_reference_t<decltype(gx.field[i])>>(p, end)
    READ_GX(colorChannelConfig);
    READ_ELEMENTS(tcgs, gx.numTexGens);
    READ_ELEMENTS(tevStages, gx.numTevStages);
    READ_GX(tevSwapTable);
    READ_ELEMENTS(indStages, gx.numIndStages);
    READ_GX(vtxDesc);
    using VtxFmt = std::remove_reference_t<decltype(gx.vtxFmts[fmt])>;
    const auto vtxFmt = cmd_read<VtxFmt>(p, end);
    if (static_cast<size_t>(fmt) < gx.vtxFmts.size()) gx.vtxFmts[fmt] = vtxFmt;
  }
  if (dirty & DirtyUniform) {
    const auto uniMask = cmd_read<uint8_t>(p, end);
    READ_GX(currentPnMtx);
    if (uniMask & 1) { READ_GX(pnMtx); }
    else if (gx.currentPnMtx < MaxPnMtx)
      gx.pnMtx[gx.currentPnMtx] = cmd_read<std::remove_reference_t<decltype(gx.pnMtx[0])>>(p, end);
    READ_GX(proj); READ_GX(projType); READ_GX(fog);
    READ_GX(colorRegs); READ_GX(kcolors);
    READ_GX(colorChannelState);
    if (uniMask & 2) { READ_GX(lights); }
    if (uniMask & 16) { READ_GX(texMtxs); }
    if (uniMask & 4) { READ_GX(ptTexMtxs); }
    if (uniMask & 8) { READ_GX(indTexMtxs); }
    if (uniMask & 32) { READ_GX(texCoordScales); }
    READ_GX(logicalViewport); READ_GX(logicalScissor); READ_GX(clearColor); READ_GX(clearDepth);
  } else if (dirty & DirtyImmediates) {
    READ_GX(currentPnMtx);
    if (gx.currentPnMtx < MaxPnMtx)
      gx.pnMtx[gx.currentPnMtx] = cmd_read<std::remove_reference_t<decltype(gx.pnMtx[0])>>(p, end);
    READ_GX(logicalViewport); READ_GX(logicalScissor); READ_GX(clearColor); READ_GX(clearDepth);
  }
#undef READ_ELEMENTS
#undef READ_GX
  if (dirty & (DirtyPipeline | DirtyTextures)) {
    const auto mask = cmd_read<uint8_t>(p, end);
    for (size_t i = 0; i < MaxTextures; ++i)
      if (mask & (1u << i)) g_st.workerTexBindings[i] = cmd_read<ResolvedTexBinding>(p, end);
  }
  gx.dirty |= dirty;
}

static void upload_worker_texture(const TexUpload& u) noexcept {
  auto& entry = g_st.workerTextures[u.handle];
  auto& g = g_st.gl;
  if (entry.glTex && entry.width == u.width && entry.height == u.height) {
    bind_texture(0, entry.glTex);
    g.PixelStorei(kGL_UNPACK_ALIGNMENT, 1);
    g.TexSubImage2D(kGL_TEXTURE_2D, 0, 0, 0, static_cast<GLsizei>(u.width), static_cast<GLsizei>(u.height),
                    kGL_RGBA, kGL_UNSIGNED_BYTE, u.rgba.data());
    if ((u.wantsMips || entry.hasMips) && g.GenerateMipmap) {
      g.GenerateMipmap(kGL_TEXTURE_2D);
      entry.hasMips = true;
    }
    entry.texObjId = u.texObjId;
    return;
  }
  if (entry.glTex) g.DeleteTextures(1, &entry.glTex);
  GLuint glTex = 0;
  g.GenTextures(1, &glTex);
  invalidate_texture_bindings();
  bind_texture(0, glTex);
  g.PixelStorei(kGL_UNPACK_ALIGNMENT, 1);
  g.TexImage2D(kGL_TEXTURE_2D, 0, kGL_RGBA8, static_cast<GLsizei>(u.width), static_cast<GLsizei>(u.height), 0,
               kGL_RGBA, kGL_UNSIGNED_BYTE, u.rgba.data());
  entry = CachedTex{};
  entry.glTex = glTex; entry.width = u.width; entry.height = u.height; entry.texObjId = u.texObjId;
  if (u.wantsMips && g.GenerateMipmap) {
    g.GenerateMipmap(kGL_TEXTURE_2D);
    entry.hasMips = true;
  }
}

} // namespace

void clear_dl_cache();
static bool ensure_static_dl_buffers() noexcept;
static bool exec_prepare_draw_state(GXVtxFmt, uint8_t, const ResolvedTexBinding*, const std::vector<uint8_t>*) noexcept;
static void exec_draw_gl(GXPrimitive, GXVtxFmt, uint32_t, uint32_t, bool, bool, bool, size_t, size_t, size_t,
                         const OutputAttr*, int, uint8_t, uint32_t) noexcept;
static void begin_offscreen_gl(uint32_t width, uint32_t height) noexcept;
static void end_offscreen_gl() noexcept;
static void copy_tex_gl(const void* dest, bool clear) noexcept;
static void evict_copy_texture_gl(const void* dest) noexcept;
static void draw_bloom_gl(const BloomParams& p) noexcept;

static void execute_frame_slot(FrameSlot& slot) noexcept {
  if (slot.cmds.empty()) return;
  const uint8_t* p = slot.cmds.data();
  const uint8_t* end = p + slot.cmds.size();
  auto& g = g_st.gl;
  auto& gx = g_st.workerGxState;
  using Clock = std::chrono::steady_clock;
  const auto start = Clock::now();
  double drawMs = 0, copyMs = 0, swapMs = 0;
  std::string path;
  while (p < end) {
    switch (cmd_read<CmdOp>(p, end)) {
    case CmdOp::Bloom: { draw_bloom_gl(cmd_read<BloomParams>(p, end)); break; }
    case CmdOp::BeginFrame: {
      const auto b = cmd_read<CmdBeginFramePayload>(p, end);
      g_st.curFrameUsedStaging = (b.usedStaging != 0);
      reset_gl_state_cache();
      if (b.winW != g_st.winWidth || b.winH != g_st.winHeight) {
        g_st.winWidth = b.winW; g_st.winHeight = b.winH;
        if (g_st.directFb) { g_st.efb.width = b.winW; g_st.efb.height = b.winH; }
        else ensure_fbo(g_st.efb, scaled_width(b.winW), scaled_height(b.winH), true);
      }
      if (b.ringIdx >= g_st.vbos.size()) return;
      if (auto& fence = g_st.ringFences[b.ringIdx]; fence) {
        if (g.ClientWaitSync) {
          GLenum result;
          do { result = g.ClientWaitSync(fence, 0x00000001, 500000000ULL); }
          while (result == 0x911B); // TIMEOUT_EXPIRED
          if (result == 0x911D && g.Finish) g.Finish(); // WAIT_FAILED
        } else if (g.Finish) {
          g.Finish();
        }
        if (g.DeleteSync) g.DeleteSync(fence);
        fence = nullptr;
      }
      g.BindVertexArray(g_st.vao);
      g.BindBuffer(kGL_ARRAY_BUFFER, g_st.vbos[b.ringIdx]);
      g.BindBuffer(kGL_ELEMENT_ARRAY_BUFFER, g_st.ibos[b.ringIdx]);
      g_st.boundIbo = g_st.ibos[b.ringIdx]; g_st.ringIdx = b.ringIdx;
      if (b.usedStaging) {
        if (g_st.ringPersistent) {
          if (!g_st.stagingVbo) g.GenBuffers(1, &g_st.stagingVbo);
          if (!g_st.stagingIbo) g.GenBuffers(1, &g_st.stagingIbo);
          g.BindBuffer(kGL_ARRAY_BUFFER, g_st.stagingVbo);
          g.BindBuffer(kGL_ELEMENT_ARRAY_BUFFER, g_st.stagingIbo);
          g_st.boundIbo = g_st.stagingIbo;
        }
        g.BufferData(kGL_ARRAY_BUFFER, static_cast<GLsizeiptr>(slot.stagingVbo.size()), slot.stagingVbo.data(), kGL_STREAM_DRAW);
        g.BufferData(kGL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(slot.stagingIbo.size()), slot.stagingIbo.data(), kGL_STREAM_DRAW);
      }
      if (g_st.persistent) {
        g.BindBuffer(kGL_ARRAY_BUFFER, g_st.vbos[b.ringIdx]);
        g.BindBuffer(kGL_ELEMENT_ARRAY_BUFFER, g_st.ibos[b.ringIdx]);
        g_st.boundIbo = g_st.ibos[b.ringIdx];
        if (g.FlushMappedBufferRange) {
          if (slot.vboUsed) g.FlushMappedBufferRange(kGL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(slot.vboUsed));
          if (slot.iboUsed) g.FlushMappedBufferRange(kGL_ELEMENT_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(slot.iboUsed));
          if (slot.staticDlVboFlushLen && g_st.staticDlVbo) {
            g.BindBuffer(kGL_ARRAY_BUFFER, g_st.staticDlVbo);
            g.FlushMappedBufferRange(kGL_ARRAY_BUFFER, static_cast<GLintptr>(slot.staticDlVboFlushStart),
                                     static_cast<GLsizeiptr>(slot.staticDlVboFlushLen));
            g.BindBuffer(kGL_ARRAY_BUFFER, g_st.vbos[b.ringIdx]);
          }
          if (slot.staticDlIboFlushLen && g_st.staticDlIbo) {
            g.BindBuffer(kGL_ELEMENT_ARRAY_BUFFER, g_st.staticDlIbo);
            g.FlushMappedBufferRange(kGL_ELEMENT_ARRAY_BUFFER, static_cast<GLintptr>(slot.staticDlIboFlushStart),
                                     static_cast<GLsizeiptr>(slot.staticDlIboFlushLen));
            g.BindBuffer(kGL_ELEMENT_ARRAY_BUFFER, g_st.ibos[b.ringIdx]);
            g_st.boundIbo = g_st.ibos[b.ringIdx];
          }
        }
        if (g.MemoryBarrier) g.MemoryBarrier(0x00000001u /* GL_VERTEX_ATTRIB_ARRAY_BARRIER_BIT */ |
                                             0x00000002u /* GL_ELEMENT_ARRAY_BARRIER_BIT */ |
                                             0x00000200u /* GL_BUFFER_UPDATE_BARRIER_BIT */);
      }
      g.BindFramebuffer(kGL_FRAMEBUFFER, g_st.efb.fbo);
      g.Disable(kGL_SCISSOR_TEST); g.ColorMask(kGL_TRUE, kGL_TRUE, kGL_TRUE, kGL_TRUE); g.DepthMask(kGL_TRUE);
      g.ClearColor(b.clearColor[0], b.clearColor[1], b.clearColor[2], b.clearColor[3]);
      g.ClearDepthf(1.f); g.Clear(kGL_COLOR_BUFFER_BIT | kGL_DEPTH_BUFFER_BIT);
      g_st.efbClearedThisFrame = true;
      break;
    }
    case CmdOp::Resize: {
      const auto r = cmd_read<CmdResizePayload>(p, end);
      g_st.winWidth = r.w; g_st.winHeight = r.h;
      if (g_st.directFb) { g_st.efb.width = r.w; g_st.efb.height = r.h; }
      else ensure_fbo(g_st.efb, scaled_width(r.w), scaled_height(r.h), true);
      break;
    }
    case CmdOp::SyncState: read_worker_sync_state(p, end); break;
    case CmdOp::UploadTex: {
      const auto idx = cmd_read<uint32_t>(p, end);
      if (idx < slot.texUploads.size()) upload_worker_texture(slot.texUploads[idx]);
      break;
    }
    case CmdOp::Draw: {
      const auto d = cmd_read<CmdDrawPayload>(p, end);
      const auto t = Clock::now();
      if (exec_prepare_draw_state(d.fmt, gx.dirty, g_st.workerTexBindings.data(), &slot.tlutBytes)) {
        exec_draw_gl(d.prim, d.fmt, d.vtxCount, d.drawIndexCount, d.drawArrays != 0, d.isStaticDl != 0,
                     d.staging != 0, d.vOff, d.iOff, d.outStride, d.attrs, d.outputCount, gx.dirty, slot.ringIdx);
        ++g_st.drawCount;
      }
      drawMs += std::chrono::duration<double, std::milli>(Clock::now() - t).count();
      break;
    }
    case CmdOp::CopyTex: {
      const auto c = cmd_read<CmdCopyTexPayload>(p, end);
      gx.texCopySrc = c.src; gx.texCopyFmt = c.fmt; gx.texCopyDstWidth = c.dstW; gx.texCopyDstHeight = c.dstH;
      gx.logicalViewport = c.logicalVp; gx.clearColor = c.clearColor; gx.clearDepth = c.clearDepth;
      const auto t = Clock::now();
      copy_tex_gl(c.dest, c.clear != 0);
      copyMs += std::chrono::duration<double, std::milli>(Clock::now() - t).count();
      break;
    }
    case CmdOp::BeginOffscreen: {
      const auto o = cmd_read<CmdOffscreenPayload>(p, end);
      begin_offscreen_gl(o.w, o.h); break;
    }
    case CmdOp::EndOffscreen: end_offscreen_gl(); break;
    case CmdOp::EvictTex: {
      const auto handle = cmd_read<uint32_t>(p, end);
      if (auto it = g_st.workerTextures.find(handle); it != g_st.workerTextures.end()) {
        if (it->second.glTex) g.DeleteTextures(1, &it->second.glTex);
        g_st.workerTextures.erase(it);
      }
      g_st.slotTextures = {}; g_st.lastProg = nullptr; invalidate_texture_bindings();
      break;
    }
    case CmdOp::EvictCopyTex: {
      const auto dest = cmd_read<const void*>(p, end);
      evict_copy_texture_gl(dest); break;
    }
    case CmdOp::InvalidateTextures:
      for (auto& [_, tex] : g_st.workerTextures) if (tex.glTex) g.DeleteTextures(1, &tex.glTex);
      g_st.workerTextures.clear(); g_st.slotTextures = {}; g_st.lastProg = nullptr; invalidate_texture_bindings();
      break;
    case CmdOp::ClearDlCache:
      if (!g_st.persistent) { clear_dl_cache(); (void)ensure_static_dl_buffers(); }
      break;
    case CmdOp::Screenshot: {
      const auto len = cmd_read<uint32_t>(p, end);
      if (len > static_cast<size_t>(end - p)) return;
      path.assign(reinterpret_cast<const char*>(p), len); p += len; break;
    }
    case CmdOp::EndFrame: {
      if (!path.empty()) {
        const auto w = g_st.efb.width, h = g_st.efb.height;
        std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4);
        g.BindFramebuffer(kGL_READ_FRAMEBUFFER, g_st.efb.fbo);
        g.ReadPixels(0, 0, w, h, kGL_RGBA, kGL_UNSIGNED_BYTE, rgba.data());
        std::ofstream out(path, std::ios::binary);
        out << "P6\n" << w << ' ' << h << "\n255\n";
        for (uint32_t y = h; y > 0; --y)
          for (uint32_t x = 0; x < w; ++x)
            out.write(reinterpret_cast<const char*>(&rgba[(static_cast<size_t>(y - 1) * w + x) * 4]), 3);
        if (out) Log.info("Saved direct GLES screenshot: {}", path);
        else Log.error("Failed to save direct GLES screenshot: {}", path);
        path.clear();
      }
      reset_gl_state_cache();
      g.Disable(kGL_SCISSOR_TEST);
      if (g_st.efb.fbo) {
        g.BindFramebuffer(kGL_READ_FRAMEBUFFER, g_st.efb.fbo); g.BindFramebuffer(kGL_DRAW_FRAMEBUFFER, 0);
        if (g.InvalidateFramebuffer) g.InvalidateFramebuffer(kGL_READ_FRAMEBUFFER, 1, &kGL_DEPTH_ATTACHMENT);
        g.BlitFramebuffer(0, 0, static_cast<GLint>(g_st.efb.width), static_cast<GLint>(g_st.efb.height),
                          0, 0, static_cast<GLint>(g_st.winWidth), static_cast<GLint>(g_st.winHeight), kGL_COLOR_BUFFER_BIT,
                          (g_st.efb.width != g_st.winWidth || g_st.efb.height != g_st.winHeight) ? kGL_LINEAR : kGL_NEAREST);
        if (g.InvalidateFramebuffer) g.InvalidateFramebuffer(kGL_READ_FRAMEBUFFER, 1, &kGL_COLOR_ATTACHMENT0);
      }
      g.BindFramebuffer(kGL_FRAMEBUFFER, 0);
      const auto swapStart = Clock::now();
      SDL_GL_SwapWindow(g_st.window);
      if (g.FenceSync && g.ClientWaitSync && slot.ringIdx < g_st.ringFences.size()) {
        if (g_st.ringFences[slot.ringIdx] && g.DeleteSync) g.DeleteSync(g_st.ringFences[slot.ringIdx]);
        g_st.ringFences[slot.ringIdx] = g.FenceSync(0x9117, 0);
        if (!g_st.ringFences[slot.ringIdx] && g.Finish) g.Finish();
      } else if (g.Finish) {
        g.Finish();
      }
      // Ensure the ring buffer slot that the producer will reuse on frame K+2 is GPU-idle
      // before we mark this frame slot free.
      const uint32_t nextProdRing = (slot.ringIdx + 2u) % static_cast<uint32_t>(g_st.ringFences.size());
      if (auto& oldFence = g_st.ringFences[nextProdRing]; oldFence) {
        if (g.ClientWaitSync) {
          GLenum result;
          do { result = g.ClientWaitSync(oldFence, 0x00000001, 500000000ULL); }
          while (result == 0x911B);
          if (result == 0x911D && g.Finish) g.Finish(); // WAIT_FAILED
        } else if (g.Finish) {
          g.Finish();
        }
        if (g.DeleteSync) g.DeleteSync(oldFence);
        oldFence = nullptr;
      }
      const auto now = Clock::now();
      swapMs += std::chrono::duration<double, std::milli>(now - swapStart).count();
      ++g_st.frameCount;
      g_st.accGameMs += slot.prodGameMs; g_st.accBeginMs += slot.prodWaitMs; g_st.accUnpMs += slot.prodUnpMs;
      g_st.accBlitMs += std::chrono::duration<double, std::milli>(now - start).count();
      g_st.accDrawMs += drawMs; g_st.accCopyMs += copyMs; g_st.accSwapMs += swapMs;
      const double secs = std::chrono::duration<double>(now - g_st.fpsStart).count();
      if (g_st.logFps && secs >= 5.0) {
        const double n = g_st.frameCount ? g_st.frameCount : 1;
        Log.info("GX-GLES-MT: {:.1f} FPS {}x{} (game={:.1f}ms wait={:.1f}ms unp={:.1f}ms wrkr={:.1f}ms drw={:.1f}ms cpy={:.1f}ms swp={:.1f}ms draws={})",
                 g_st.frameCount / secs, g_st.efb.width, g_st.efb.height, g_st.accGameMs / n, g_st.accBeginMs / n, g_st.accUnpMs / n,
                 g_st.accBlitMs / n, g_st.accDrawMs / n, g_st.accCopyMs / n, g_st.accSwapMs / n, g_st.drawCount);
        g_st.frameCount = g_st.drawCount = 0;
        g_st.accGameMs = g_st.accBeginMs = g_st.accUnpMs = g_st.accBlitMs = g_st.accDrawMs = g_st.accCopyMs = g_st.accSwapMs = 0;
        g_st.fpsStart = now;
      }
      break;
    }
    default: return;
    }
  }
}

namespace {

static GLuint resolve_texture_worker(GXTexMapID id, const ResolvedTexBinding& b,
                                     const std::vector<uint8_t>& tlutBytes) noexcept {
  const auto white = [&]() { bind_texture(static_cast<int>(id), g_st.whiteTex); return g_st.whiteTex; };
  if (b.kind == 1) {
    auto it = g_st.workerTextures.find(b.handle);
    if (it == g_st.workerTextures.end() || !it->second.glTex) return white();
    auto& entry = it->second;
    bind_texture(static_cast<int>(id), entry.glTex);
    if (b.obj.min_filter() >= GX_NEAR_MIP_NEAR && !entry.hasMips && g_st.gl.GenerateMipmap) {
      g_st.gl.GenerateMipmap(kGL_TEXTURE_2D);
      entry.hasMips = true;
    }
    apply_sampler(entry, b.obj, entry.hasMips);
    return entry.glTex;
  }
  if (b.kind == 2) {
    auto it = g_st.copyTargets.find(b.copyDest);
    if (it == g_st.copyTargets.end() || !it->second.active() || !it->second.active()->colorTex) return white();
    auto& target = *it->second.active();
    const auto& obj = b.obj;
    if (b.tlutBytesLen > 0) {
      if (b.tlutOffset > tlutBytes.size() || b.tlutBytesLen > tlutBytes.size() - b.tlutOffset ||
          (b.tlutBytesLen & 1)) return white();
      GXTlutObj_ snapshot{};
      snapshot.data = tlutBytes.data() + b.tlutOffset;
      snapshot.numEntries = b.tlutBytesLen / 2;
      snapshot.format = static_cast<GXTlutFmt>(b.tlutFormat);
      const auto* tlut = &snapshot;
    if (tlut && tlut->data && tlut->numEntries > 0) {
      auto& g = g_st.gl;
      const bool lutChanged = !target.palLutTex || !target.palTlutHashValid || target.palTlutData != nullptr ||
          target.palTlutHash != b.tlutHash || target.palTlutFmt != static_cast<uint32_t>(tlut->format) ||
          target.palNumEntries != tlut->numEntries;
      if (!target.palTex || lutChanged || target.palCopyVer != target.copyVersion || target.palTexFmt != obj.format()) {
        if (tlut->numEntries > 256 || !ensure_palette_program()) return white();
        const auto savedTextures = g_st.boundTex;
        if (lutChanged) {
          target.palTlutHashValid = false;
          std::vector<uint8_t> out(size_t(tlut->numEntries) * 4);
          const auto* palette = static_cast<const uint8_t*>(tlut->data);
          const auto expand = [](unsigned value, unsigned max) { return static_cast<uint8_t>((value * 255) / max); };
          for (size_t i = 0; i < tlut->numEntries; ++i) {
            const uint16_t v = read_u16(palette + i * 2, false);
            auto* rgba = out.data() + i * 4;
            if (tlut->format == GX_TL_IA8) {
              rgba[0] = rgba[1] = rgba[2] = v & 0xff; rgba[3] = v >> 8;
            } else if (tlut->format == GX_TL_RGB565) {
              rgba[0] = expand((v >> 11) & 31, 31); rgba[1] = expand((v >> 5) & 63, 63);
              rgba[2] = expand(v & 31, 31); rgba[3] = 255;
            } else if (v & 0x8000) {
              rgba[0] = expand((v >> 10) & 31, 31); rgba[1] = expand((v >> 5) & 31, 31);
              rgba[2] = expand(v & 31, 31); rgba[3] = 255;
            } else {
              rgba[0] = expand((v >> 8) & 15, 15); rgba[1] = expand((v >> 4) & 15, 15);
              rgba[2] = expand(v & 15, 15); rgba[3] = expand((v >> 12) & 7, 7);
            }
          }
          if (!target.palLutTex) g.GenTextures(1, &target.palLutTex);
          bind_texture(1, target.palLutTex);
          g.TexParameteri(kGL_TEXTURE_2D, kGL_TEXTURE_MIN_FILTER, kGL_NEAREST);
          g.TexParameteri(kGL_TEXTURE_2D, kGL_TEXTURE_MAG_FILTER, kGL_NEAREST);
          g.TexParameteri(kGL_TEXTURE_2D, kGL_TEXTURE_WRAP_S, kGL_CLAMP_TO_EDGE);
          g.TexParameteri(kGL_TEXTURE_2D, kGL_TEXTURE_WRAP_T, kGL_CLAMP_TO_EDGE);
          g.PixelStorei(kGL_UNPACK_ALIGNMENT, 1);
          g.TexImage2D(kGL_TEXTURE_2D, 0, kGL_RGBA8, tlut->numEntries, 1, 0, kGL_RGBA, kGL_UNSIGNED_BYTE, out.data());
        }
        if (!target.palTex) {
          g.GenTextures(1, &target.palTex);
          bind_texture(0, target.palTex);
          g.TexImage2D(kGL_TEXTURE_2D, 0, kGL_RGBA8, target.width, target.height, 0, kGL_RGBA, kGL_UNSIGNED_BYTE, nullptr);
          g.GenFramebuffers(1, &target.palFbo);
          g.BindFramebuffer(kGL_FRAMEBUFFER, target.palFbo);
          g.FramebufferTexture2D(kGL_FRAMEBUFFER, kGL_COLOR_ATTACHMENT0, kGL_TEXTURE_2D, target.palTex, 0);
          if (g.CheckFramebufferStatus(kGL_FRAMEBUFFER) != kGL_FRAMEBUFFER_COMPLETE) {
            Log.error("GLES palette framebuffer incomplete");
            g.BindFramebuffer(kGL_FRAMEBUFFER, active_target().fbo);
            g_st.boundFbo = active_target().fbo;
            g.DeleteFramebuffers(1, &target.palFbo); target.palFbo = 0;
            g.DeleteTextures(1, &target.palTex); target.palTex = 0;
            invalidate_texture_bindings();
            for (int unit = 0; unit < 2; ++unit)
              if (savedTextures[unit] != ~GLuint(0)) bind_texture(unit, savedTextures[unit]);
            return white();
          }
        }
        g.BindFramebuffer(kGL_FRAMEBUFFER, target.palFbo);
        g.Viewport(0, 0, target.width, target.height);
        g.Disable(kGL_SCISSOR_TEST); g.Disable(kGL_BLEND); g.Disable(kGL_DEPTH_TEST); g.Disable(kGL_CULL_FACE);
        g.ColorMask(kGL_TRUE, kGL_TRUE, kGL_TRUE, kGL_TRUE);
        const GLuint prevProg = g_st.boundProgram;
        g.UseProgram(g_st.palProg);
        bind_texture(0, target.colorTex); bind_texture(1, target.palLutTex);
        g.Uniform1i(g_st.palSrc, 0); g.Uniform1i(g_st.palLut, 1);
        g.Uniform1i(g_st.palIsC4, obj.format() == GX_TF_C4); g.Uniform1i(g_st.palMaxIdx, tlut->numEntries - 1);
        g.BindVertexArray(g_st.palVao);
        g.DrawArrays(kGL_TRIANGLES, 0, 3);
        g.BindVertexArray(g_st.vao);
        g.BindFramebuffer(kGL_FRAMEBUFFER, active_target().fbo);
        g_st.boundFbo = active_target().fbo;
        if (prevProg) g.UseProgram(prevProg);
        g_st.boundProgram = prevProg; g_st.lastProg = nullptr;
        g_st.hasVp = false; g_st.curScissorEnabled = -1;
        g_st.curBlendMode = g_st.curDepthTest = g_st.curCullMode = g_st.curColorMask = -1;
        for (int unit = 0; unit < 2; ++unit)
          if (savedTextures[unit] != ~GLuint(0)) bind_texture(unit, savedTextures[unit]);
        g_st.activeTexUnit = -1;
        target.palCopyVer = target.copyVersion;
        target.palTlutData = tlut->data;
        target.palTlutFmt = static_cast<uint32_t>(tlut->format);
        target.palTlutVer = tlut->tlutDataVersion;
        target.palNumEntries = tlut->numEntries;
        target.palTexFmt = static_cast<GXTexFmt>(obj.format());
      }
      bind_texture(static_cast<int>(id), target.palTex);
      SamplerCache sampler{target.palWrapS, target.palWrapT, target.palMinF, target.palMagF};
      apply_sampler(sampler, obj);
      target.palWrapS = sampler.wrapS; target.palWrapT = sampler.wrapT;
      target.palMinF = sampler.minFilter; target.palMagF = sampler.magFilter;
      target.palTlutData = nullptr; // Marks the content-hashed worker cache.
      target.palTlutHash = b.tlutHash;
      target.palTlutHashValid = true;
      return target.palTex;
    }
    }
    bind_texture(static_cast<int>(id), target.colorTex);
    apply_sampler(target, obj);
    return target.colorTex;
  }
  return white();
}

// ---- Shader compilation & caching ----
GLuint compile_shader(GLenum type, const std::string& src) {
  auto& g = g_st.gl;
  const GLuint sh = g.CreateShader(type);
  const char* p = src.c_str();
  const GLint len = static_cast<GLint>(src.size());
  g.ShaderSource(sh, 1, &p, &len);
  g.CompileShader(sh);
  GLint ok = 0;
  g.GetShaderiv(sh, kGL_COMPILE_STATUS, &ok);
  if (!ok) {
    std::array<char, 1024> buf{};
    g.GetShaderInfoLog(sh, static_cast<GLsizei>(buf.size()), nullptr, buf.data());
    if (g_st.compileFails < 10) {
      Log.error("GLES {} shader compile failed: {}", type == kGL_VERTEX_SHADER ? "VS" : "FS", buf.data());
    }
    g_st.compileFails++;
    g.DeleteShader(sh);
    return 0;
  }
  return sh;
}

CachedProgram& get_or_compile_program(uint64_t key, const ::gx::vtx::VertexFormat& vtxFmt,
                                      const ::gx::vtx::XFState& xf, const ::gx::TevState& tev) {
  CachedProgram entry{};
  try {
    auto& g = g_st.gl;
    GLuint prog = 0;
    if (g.ProgramBinary) {
      auto it = g_st.diskBinaries.find(key);
      if (it != g_st.diskBinaries.end()) {
        prog = g.CreateProgram();
        g.ProgramBinary(prog, it->second.format, it->second.data.data(), static_cast<GLsizei>(it->second.data.size()));
        GLint ok = 0;
        g.GetProgramiv(prog, kGL_LINK_STATUS, &ok);
        if (!ok) {
          g.DeleteProgram(prog); prog = 0;
          g_st.diskBinaries.erase(it);
          g_st.diskCacheDirty = true;
        }
      }
    }
    GLuint vs = 0, fs = 0;
    if (!prog) {
      const auto sources = ::gx::integration::build(vtxFmt, xf, tev);
      vs = compile_shader(kGL_VERTEX_SHADER, sources.vertex);
      fs = compile_shader(kGL_FRAGMENT_SHADER, sources.fragment);
      if (vs && fs) {
        prog = g.CreateProgram();
        if (g.ProgramParameteri && g.GetProgramBinary && g.ProgramBinary)
          g.ProgramParameteri(prog, kGL_PROGRAM_BINARY_RETRIEVABLE_HINT, kGL_TRUE);
        g.AttachShader(prog, vs);
        g.AttachShader(prog, fs);
        g.LinkProgram(prog);
      }
    }
    if (prog) {
      GLint ok = 0;
      g.GetProgramiv(prog, kGL_LINK_STATUS, &ok);
      if (!ok) {
        std::array<char, 1024> buf{};
        g.GetProgramInfoLog(prog, static_cast<GLsizei>(buf.size()), nullptr, buf.data());
        if (g_st.compileFails < 10) {
          Log.error("GLES program link failed: {}", buf.data());
        }
        g_st.compileFails++;
        g.DeleteProgram(prog);
        entry.failed = true;
      } else {
        entry.program = prog;
        if (vs && fs && g.GetProgramBinary && g.ProgramBinary && g.ProgramParameteri) {
          GLint len = 0;
          g.GetProgramiv(prog, kGL_PROGRAM_BINARY_LENGTH, &len);
          if (len > 0 && len <= 64 * 1024 * 1024) {
            DiskBinary bin;
            bin.data.resize(static_cast<size_t>(len));
            GLsizei written = 0;
            g.GetProgramBinary(prog, len, &written, &bin.format, bin.data.data());
            if (written > 0 && written <= len) {
              bin.data.resize(static_cast<size_t>(written));
              g_st.diskBinaries[key] = std::move(bin);
              g_st.diskCacheDirty = true;
            }
          }
        }
        g_st.accProgMiss++;
        g_st.frameProgMiss++;
        entry.u_mvp = g.GetUniformLocation(prog, "u_modelViewProjection");
        entry.u_modelView = g.GetUniformLocation(prog, "u_modelView");
        entry.u_ambColor = g.GetUniformLocation(prog, "u_ambColor");
        entry.u_lightPos = g.GetUniformLocation(prog, "u_lightPos");
        entry.u_lightDir = g.GetUniformLocation(prog, "u_lightDir");
        entry.u_lightColor = g.GetUniformLocation(prog, "u_lightColor");
        entry.u_lightCosAtt = g.GetUniformLocation(prog, "u_lightCosAtt");
        entry.u_lightDistAtt = g.GetUniformLocation(prog, "u_lightDistAtt");
        entry.u_posPalette = g.GetUniformLocation(prog, "u_positionPalette");
        entry.u_nrmMtx = g.GetUniformLocation(prog, "u_normalMatrix");
        entry.u_nrmPalette = g.GetUniformLocation(prog, "u_normalPalette");
        entry.u_texMatrix = g.GetUniformLocation(prog, "u_texMatrix");
        entry.u_texRows = g.GetUniformLocation(prog, "u_texRows");
        entry.u_postMatrix = g.GetUniformLocation(prog, "u_postMatrix");
        entry.u_matColor = g.GetUniformLocation(prog, "u_matColor");
        entry.u_tevReg = g.GetUniformLocation(prog, "u_tevReg");
        entry.u_konst = g.GetUniformLocation(prog, "u_konst");
        entry.u_alphaRef = g.GetUniformLocation(prog, "u_alphaRef");
        entry.u_fogParams = g.GetUniformLocation(prog, "u_fogParams");
        entry.u_fogColor = g.GetUniformLocation(prog, "u_fogColor");
        entry.u_fogViewport = g.GetUniformLocation(prog, "u_fogViewport");
        entry.u_fogRange = g.GetUniformLocation(prog, "u_fogRange");
        for (int i = 0; i < 8; ++i) {
          const std::string tName = "u_tex" + std::to_string(i);
          const std::string iName = "u_indTex" + std::to_string(i);
          entry.u_tex[i] = g.GetUniformLocation(prog, tName.c_str());
          entry.u_indTex[i] = g.GetUniformLocation(prog, iName.c_str());
        }
        // Sampler bindings are program state and survive subsequent glUseProgram calls.
        g.UseProgram(prog);
        g_st.boundProgram = prog;
        for (int i = 0; i < 8; ++i) {
          if (entry.u_tex[i] >= 0) g.Uniform1i(entry.u_tex[i], i);
        }
        g_st.compileCount++;
      }
    } else {
      entry.failed = true;
    }
    if (vs) g_st.gl.DeleteShader(vs);
    if (fs) g_st.gl.DeleteShader(fs);
  } catch (const std::exception& e) {
    if (g_st.compileFails < 10) {
      Log.error("gx-gles shader gen exception: {}", e.what());
    }
    g_st.compileFails++;
    entry.failed = true;
  }

  auto [it, _] = g_st.programs.emplace(key, entry);
  return it->second;
}

// ---- Matrix helpers ----
void mat4_mul(const float a[16], const float b[16], float out[16]) noexcept {
  for (int r = 0; r < 4; ++r) {
    for (int c = 0; c < 4; ++c) {
      out[r * 4 + c] = a[r * 4 + 0] * b[0 * 4 + c] + a[r * 4 + 1] * b[1 * 4 + c] +
                       a[r * 4 + 2] * b[2 * 4 + c] + a[r * 4 + 3] * b[3 * 4 + c];
    }
  }
}

// GLES requires transpose=false; convert our row-major matrices to column-major.
void transpose_matrices(float* matrices, int dimension, int count = 1) noexcept {
  for (int n = 0; n < count; ++n) {
    float* m = matrices + n * dimension * dimension;
    for (int r = 0; r < dimension; ++r) {
      for (int c = r + 1; c < dimension; ++c) std::swap(m[r * dimension + c], m[c * dimension + r]);
    }
  }
}

void build_gl_proj(float out[16]) noexcept {
  auto& gx = exec_gx();
  // Aurora stores gx.proj in GX NDC Z [-1, 0].
  // Convert row 2 to OpenGL NDC Z [-1, 1]: z_gl = 2 * z_gx + w.
  const auto& p = gx.proj;
  for (int r = 0; r < 4; ++r) {
    for (int c = 0; c < 4; ++c) {
      out[r * 4 + c] = p[r][c];
    }
  }
  for (int c = 0; c < 4; ++c) {
    out[2 * 4 + c] = 2.0f * p[2][c] + p[3][c];
  }
}

void mat3x4_to_mat4(const Mat3x4<float>& m, float out[16]) noexcept {
  const auto* f = reinterpret_cast<const float*>(&m);
  for (int i = 0; i < 12; ++i) out[i] = f[i];
  out[12] = 0.f;
  out[13] = 0.f;
  out[14] = 0.f;
  out[15] = 1.f;
}

void mat3x4_to_mat3(const Mat3x4<float>& m, float out[9]) noexcept {
  const auto* f = reinterpret_cast<const float*>(&m);
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; c < 3; ++c) {
      out[r * 3 + c] = f[r * 4 + c];
    }
  }
}

} // namespace

bool enabled() noexcept {
  static const bool on = SDL_GetHintBoolean("AURORA_DIRECT_GX_GLES", false);
  return on;
}

bool shader_bloom_enabled() noexcept {
  return enabled() && g_st.initialized && !g_st.directFb && SDL_GetHintBoolean("AURORA_DIRECT_GX_SHADER_BLOOM", true);
}

static bool ensure_static_dl_buffers() noexcept;

static bool init_gl_resources(SDL_Window* window) noexcept {
  if (!SDL_GL_MakeCurrent(window, g_st.ctx)) return false;
  SDL_GL_SetSwapInterval(0);
  if (!load_all_procs(g_st.gl)) {
    SDL_GL_MakeCurrent(nullptr, nullptr);
    return false;
  }

  auto& g = g_st.gl;
  GLint maxTex = 0;
  g.GetIntegerv(0x0D33 /* GL_MAX_TEXTURE_SIZE */, &maxTex);
  g_st.maxTextureSize = static_cast<GLuint>(std::max(maxTex, 4096));
  g.GetProgramBinary = reinterpret_cast<decltype(g.GetProgramBinary)>(SDL_GL_GetProcAddress("glGetProgramBinary"));
  g.ProgramBinary = reinterpret_cast<decltype(g.ProgramBinary)>(SDL_GL_GetProcAddress("glProgramBinary"));
  g.ProgramParameteri = reinterpret_cast<decltype(g.ProgramParameteri)>(SDL_GL_GetProcAddress("glProgramParameteri"));
  load_disk_cache();
  g_st.directFb = SDL_GetHintBoolean("AURORA_DIRECT_GX_DIRECT_FB", false);
  if (const char* hint = SDL_GetHint("AURORA_DIRECT_GX_SCALE")) {
    char* end = nullptr;
    const float scale = std::strtof(hint, &end);
    if (end != hint && *end == '\0' && std::isfinite(scale)) g_st.scale = std::clamp(scale, 0.25f, 2.0f);
  }
  if (const char* hint = SDL_GetHint("AURORA_DIRECT_GX_SCALE_X")) {
    char* end = nullptr;
    const float scale = std::strtof(hint, &end);
    if (end != hint && *end == '\0' && std::isfinite(scale)) g_st.scaleX = std::clamp(scale, 0.25f, 2.0f);
  }
  const char* exts = reinterpret_cast<const char*>(g.GetString(0x1F03 /* GL_EXTENSIONS */));
  g.BufferStorageEXT = reinterpret_cast<decltype(g.BufferStorageEXT)>(SDL_GL_GetProcAddress("glBufferStorageEXT"));
  const bool hasBufStorage = exts && std::strstr(exts, "GL_EXT_buffer_storage") != nullptr;
  Log.info("Direct GX->GLES 3.2 active: {} / {} / {} (bufStorage={} fence={} invFB={})",
           reinterpret_cast<const char*>(g.GetString(kGL_VENDOR)),
           reinterpret_cast<const char*>(g.GetString(kGL_RENDERER)),
           reinterpret_cast<const char*>(g.GetString(kGL_VERSION)),
           hasBufStorage ? 1 : 0, (g.FenceSync && g.ClientWaitSync && g.DeleteSync) ? 1 : 0,
           g.InvalidateFramebuffer ? 1 : 0);

  int w = 960, h = 544;
  SDL_GetWindowSizeInPixels(window, &w, &h);
  g_st.winWidth = static_cast<uint32_t>(std::max(w, 1));
  g_st.winHeight = static_cast<uint32_t>(std::max(h, 1));

  if (g_st.directFb) {
    g_st.efb.width = g_st.winWidth;
    g_st.efb.height = g_st.winHeight;
  } else if (!ensure_fbo(g_st.efb, scaled_width(g_st.winWidth), scaled_height(g_st.winHeight), true)) {
    destroy_fbo(g_st.efb);
    SDL_GL_MakeCurrent(nullptr, nullptr);
    return false;
  }

  g.GenVertexArrays(1, &g_st.vao);
  g.BindVertexArray(g_st.vao);
  g.GenBuffers(static_cast<GLsizei>(g_st.vbos.size()), g_st.vbos.data());
  g.GenBuffers(static_cast<GLsizei>(g_st.ibos.size()), g_st.ibos.data());
  g_st.persistent = hasBufStorage && g.BufferStorageEXT && g.FenceSync && g.ClientWaitSync && g.DeleteSync;
  const bool explicitFlush = g_st.threaded && g.FlushMappedBufferRange;
  const GLbitfield storageFlags = kGL_MAP_WRITE_BIT | kGL_MAP_PERSISTENT_BIT |
                                  (explicitFlush ? 0 : kGL_MAP_COHERENT_BIT);
  const GLbitfield mapFlags = storageFlags | (explicitFlush ? kGL_MAP_FLUSH_EXPLICIT_BIT : 0);
  for (size_t i = 0; i < g_st.vbos.size(); ++i) {
    g.BindBuffer(kGL_ARRAY_BUFFER, g_st.vbos[i]);
    if (g_st.persistent) {
      g.BufferStorageEXT(kGL_ARRAY_BUFFER, g_st.vboCapacity, nullptr, storageFlags);
      g_st.ringVboPtr[i] = static_cast<uint8_t*>(g.MapBufferRange(kGL_ARRAY_BUFFER, 0, g_st.vboCapacity, mapFlags));
    } else g.BufferData(kGL_ARRAY_BUFFER, g_st.vboCapacity, nullptr, kGL_STREAM_DRAW);
    g.BindBuffer(kGL_ELEMENT_ARRAY_BUFFER, g_st.ibos[i]);
    if (g_st.persistent) {
      g.BufferStorageEXT(kGL_ELEMENT_ARRAY_BUFFER, g_st.iboCapacity, nullptr, storageFlags);
      g_st.ringIboPtr[i] = static_cast<uint8_t*>(g.MapBufferRange(kGL_ELEMENT_ARRAY_BUFFER, 0, g_st.iboCapacity, mapFlags));
    } else g.BufferData(kGL_ELEMENT_ARRAY_BUFFER, g_st.iboCapacity, nullptr, kGL_STREAM_DRAW);
    g_st.ringVboCapacity[i] = g_st.vboCapacity;
    g_st.ringIboCapacity[i] = g_st.iboCapacity;
  }
  // Immutable buffers cannot be orphaned; fall back to mutable storage if mapping failed.
  if (g_st.persistent && (std::find(g_st.ringVboPtr.begin(), g_st.ringVboPtr.end(), nullptr) != g_st.ringVboPtr.end() ||
                          std::find(g_st.ringIboPtr.begin(), g_st.ringIboPtr.end(), nullptr) != g_st.ringIboPtr.end())) {
    for (size_t i = 0; i < g_st.vbos.size(); ++i) {
      g.BindBuffer(kGL_ARRAY_BUFFER, g_st.vbos[i]);
      if (g_st.ringVboPtr[i]) g.UnmapBuffer(kGL_ARRAY_BUFFER);
      g.BindBuffer(kGL_ELEMENT_ARRAY_BUFFER, g_st.ibos[i]);
      if (g_st.ringIboPtr[i]) g.UnmapBuffer(kGL_ELEMENT_ARRAY_BUFFER);
    }
    g.DeleteBuffers(3, g_st.vbos.data()); g.DeleteBuffers(3, g_st.ibos.data());
    g.GenBuffers(3, g_st.vbos.data()); g.GenBuffers(3, g_st.ibos.data());
    g_st.ringVboPtr.fill(nullptr); g_st.ringIboPtr.fill(nullptr);
    g_st.ringVboCapacity.fill(0); g_st.ringIboCapacity.fill(0);
    g_st.persistent = false;
  }

  g_st.ringPersistent = g_st.persistent;
  (void)ensure_static_dl_buffers();

  // 1x1 white fallback texture
  if (g.VertexAttribBinding) {
    for (GLuint loc = 0; loc < 16; ++loc) g.VertexAttribBinding(loc, 0);
  }
  const uint8_t white[4] = {255, 255, 255, 255};
  g.GenTextures(1, &g_st.whiteTex);
  g.BindTexture(kGL_TEXTURE_2D, g_st.whiteTex);
  g.TexImage2D(kGL_TEXTURE_2D, 0, kGL_RGBA8, 1, 1, 0, kGL_RGBA, kGL_UNSIGNED_BYTE, white);
  g.TexParameteri(kGL_TEXTURE_2D, kGL_TEXTURE_MIN_FILTER, kGL_NEAREST);
  g.TexParameteri(kGL_TEXTURE_2D, kGL_TEXTURE_MAG_FILTER, kGL_NEAREST);

  g_st.logFps = SDL_GetHintBoolean("AURORA_LOG_FPS", false);
  g_st.fpsStart = std::chrono::steady_clock::now();
  return true;
}

static void destroy_gl_resources() noexcept;

static void grow_threaded_rings() noexcept {
  auto& g = g_st.gl;
  constexpr size_t vMax = 64u * 1024u * 1024u, iMax = 16u * 1024u * 1024u;
  auto capacity = [](size_t current, size_t need, size_t cap) {
    while (current < need && current < cap) current = std::min(current * 2, cap);
    return current;
  };
  const size_t vCap = capacity(g_st.ringVboCapacity[0], g_st.growVboNeed, vMax);
  const size_t iCap = capacity(g_st.ringIboCapacity[0], g_st.growIboNeed, iMax);
  if (vCap == g_st.ringVboCapacity[0] && iCap == g_st.ringIboCapacity[0]) return;
  if (g.Finish) g.Finish();
  g.BindVertexArray(g_st.vao);
  for (size_t i = 0; i < g_st.vbos.size(); ++i) {
    if (g_st.ringFences[i]) { g.DeleteSync(g_st.ringFences[i]); g_st.ringFences[i] = nullptr; }
    g.BindBuffer(kGL_ARRAY_BUFFER, g_st.vbos[i]);
    if (g_st.ringVboPtr[i]) g.UnmapBuffer(kGL_ARRAY_BUFFER);
    g.BindBuffer(kGL_ELEMENT_ARRAY_BUFFER, g_st.ibos[i]);
    if (g_st.ringIboPtr[i]) g.UnmapBuffer(kGL_ELEMENT_ARRAY_BUFFER);
  }
  g.DeleteBuffers(3, g_st.vbos.data()); g.DeleteBuffers(3, g_st.ibos.data());
  g.GenBuffers(3, g_st.vbos.data()); g.GenBuffers(3, g_st.ibos.data());
  const bool explicitFlush = g.FlushMappedBufferRange != nullptr;
  const GLbitfield storageFlags = kGL_MAP_WRITE_BIT | kGL_MAP_PERSISTENT_BIT |
                                  (explicitFlush ? 0 : kGL_MAP_COHERENT_BIT);
  const GLbitfield mapFlags = storageFlags | (explicitFlush ? kGL_MAP_FLUSH_EXPLICIT_BIT : 0);
  for (size_t i = 0; i < g_st.vbos.size(); ++i) {
    g.BindBuffer(kGL_ARRAY_BUFFER, g_st.vbos[i]);
    g.BufferStorageEXT(kGL_ARRAY_BUFFER, vCap, nullptr, storageFlags);
    g_st.ringVboPtr[i] = static_cast<uint8_t*>(g.MapBufferRange(kGL_ARRAY_BUFFER, 0, vCap, mapFlags));
    g.BindBuffer(kGL_ELEMENT_ARRAY_BUFFER, g_st.ibos[i]);
    g.BufferStorageEXT(kGL_ELEMENT_ARRAY_BUFFER, iCap, nullptr, storageFlags);
    g_st.ringIboPtr[i] = static_cast<uint8_t*>(g.MapBufferRange(kGL_ELEMENT_ARRAY_BUFFER, 0, iCap, mapFlags));
  }
  if (std::find(g_st.ringVboPtr.begin(), g_st.ringVboPtr.end(), nullptr) != g_st.ringVboPtr.end() ||
      std::find(g_st.ringIboPtr.begin(), g_st.ringIboPtr.end(), nullptr) != g_st.ringIboPtr.end()) {
    for (size_t i = 0; i < g_st.vbos.size(); ++i) {
      g.BindBuffer(kGL_ARRAY_BUFFER, g_st.vbos[i]);
      if (g_st.ringVboPtr[i]) g.UnmapBuffer(kGL_ARRAY_BUFFER);
      g.BindBuffer(kGL_ELEMENT_ARRAY_BUFFER, g_st.ibos[i]);
      if (g_st.ringIboPtr[i]) g.UnmapBuffer(kGL_ELEMENT_ARRAY_BUFFER);
    }
    g.DeleteBuffers(3, g_st.vbos.data()); g.DeleteBuffers(3, g_st.ibos.data());
    g.GenBuffers(3, g_st.vbos.data()); g.GenBuffers(3, g_st.ibos.data());
    g_st.ringVboPtr.fill(nullptr); g_st.ringIboPtr.fill(nullptr);
    g_st.ringPersistent = false;
  }
  g_st.ringVboCapacity.fill(vCap); g_st.ringIboCapacity.fill(iCap);
  g_st.vboCapacity = vCap; g_st.iboCapacity = iCap;
  g_st.boundIbo = ~GLuint(0);
  Log.info("Direct GX threaded rings grown to {} / {} bytes (persistent={})", vCap, iCap, g_st.ringPersistent ? 1 : 0);
}

static void worker_thread_main() noexcept {
  const bool ok = init_gl_resources(g_st.window);
  if (!ok) destroy_gl_resources();
  {
    std::lock_guard<std::mutex> lock(g_st.queueMtx);
    g_st.workerInitOk = ok;
    g_st.workerInitDone = true;
    g_st.queueCv.notify_all();
  }
  if (!ok) return;
  for (;;) {
    int idx;
    {
      std::unique_lock<std::mutex> lock(g_st.queueMtx);
      g_st.queueCv.wait(lock, [] { return !g_st.submitQueue.empty(); });
      idx = g_st.submitQueue.front();
      g_st.submitQueue.pop_front();
    }
    if (idx == -1) break;
    if (idx == -2 || idx == -3) {
      if (idx == -3) grow_threaded_rings();
      else if (g_st.gl.Finish) g_st.gl.Finish();
      std::lock_guard<std::mutex> lock(g_st.queueMtx);
      g_st.gpuSyncDone = true;
      g_st.queueCv.notify_all();
      continue;
    }
    execute_frame_slot(g_st.frameSlots[idx]);
    {
      std::lock_guard<std::mutex> lock(g_st.queueMtx);
      g_st.frameSlots[idx].inFlight = false;
      g_st.queueCv.notify_all();
    }
  }
  destroy_gl_resources();
}

[[maybe_unused]] static void wait_slot_free(int slotIdx) noexcept {
  std::unique_lock<std::mutex> lock(g_st.queueMtx);
  g_st.queueCv.wait(lock, [slotIdx] { return !g_st.frameSlots[slotIdx].inFlight; });
}

[[maybe_unused]] static void wait_worker_idle() noexcept {
  std::unique_lock<std::mutex> lock(g_st.queueMtx);
  g_st.queueCv.wait(lock, [] {
    return g_st.submitQueue.empty() && !g_st.frameSlots[0].inFlight && !g_st.frameSlots[1].inFlight;
  });
}

static void wait_gpu_idle() noexcept {
  std::unique_lock<std::mutex> lock(g_st.queueMtx);
  g_st.queueCv.wait(lock, [] {
    return g_st.submitQueue.empty() && !g_st.frameSlots[0].inFlight && !g_st.frameSlots[1].inFlight;
  });
  g_st.gpuSyncDone = false;
  g_st.submitQueue.push_back(-2);
  g_st.queueCv.notify_all();
  g_st.queueCv.wait(lock, [] { return g_st.gpuSyncDone; });
}

[[maybe_unused]] static void submit_frame_slot(int slotIdx) noexcept {
  std::lock_guard<std::mutex> lock(g_st.queueMtx);
  g_st.frameSlots[slotIdx].inFlight = true;
  g_st.submitQueue.push_back(slotIdx);
  g_st.queueCv.notify_all();
}

bool initialize(SDL_Window* window) noexcept {
  if (!window) return false;
  if (g_st.initialized) return true;
  g_st.window = window;
  g_st.threaded = SDL_GetHintBoolean("AURORA_DIRECT_GX_THREADED", true);
  g_st.ctx = SDL_GL_CreateContext(window);
  if (!g_st.ctx) {
    Log.error("SDL_GL_CreateContext failed: {}", SDL_GetError());
    return false;
  }
  if (g_st.threaded) {
    SDL_GL_MakeCurrent(window, nullptr);
    int w = 960, h = 544;
    SDL_GetWindowSizeInPixels(window, &w, &h);
    g_st.prodWinW = static_cast<uint32_t>(std::max(w, 1));
    g_st.prodWinH = static_cast<uint32_t>(std::max(h, 1));
    g_st.workerInitDone = false;
    g_st.workerInitOk = false;
    g_st.workerThread = std::thread(worker_thread_main);
    {
      std::unique_lock<std::mutex> lock(g_st.queueMtx);
      g_st.queueCv.wait(lock, [] { return g_st.workerInitDone; });
    }
    if (!g_st.workerInitOk) {
      g_st.workerThread.join();
      SDL_GL_DestroyContext(g_st.ctx);
      g_st.ctx = nullptr;
      return false;
    }
    g_st.workerRunning = true;
    g_st.initialized = true;
    Log.info("Direct GX->GLES 3.2 threaded render worker active");
    return true;
  }
  if (!init_gl_resources(window)) {
    SDL_GL_DestroyContext(g_st.ctx);
    g_st.ctx = nullptr;
    return false;
  }
  g_st.initialized = true;
  return true;
}

void clear_dl_cache() {
  g_st.boundIbo = ~GLuint(0);
  auto& g = g_st.gl;
  if (g_st.staticDlVbo) {
    if (g_st.staticDlVboPtr) {
      g.BindBuffer(kGL_ARRAY_BUFFER, g_st.staticDlVbo);
      g.UnmapBuffer(kGL_ARRAY_BUFFER);
      g_st.staticDlVboPtr = nullptr;
    }
    g.DeleteBuffers(1, &g_st.staticDlVbo);
    g_st.staticDlVbo = 0;
  }
  if (g_st.staticDlIbo) {
    if (g_st.staticDlIboPtr) {
      g.BindBuffer(kGL_ELEMENT_ARRAY_BUFFER, g_st.staticDlIbo);
      g.UnmapBuffer(kGL_ELEMENT_ARRAY_BUFFER);
      g_st.staticDlIboPtr = nullptr;
    }
    g.DeleteBuffers(1, &g_st.staticDlIbo);
    g_st.staticDlIbo = 0;
  }
  g_st.dlCache.clear();
  g_st.dlCacheBytes = 0;
  g_st.staticDlVboPos = 0;
  g_st.staticDlIboPos = 0;
}

void flush_batch() noexcept;

static bool ensure_bloom_programs() noexcept {
  if (g_st.bloomPrograms[0]) return true;
  auto& g = g_st.gl;
  const char* vsSource = R"(#version 300 es
out vec2 v_uv;
void main() {
  vec2 p = vec2((gl_VertexID & 1) * 4 - 1, (gl_VertexID & 2) * 2 - 1);
  v_uv = p * 0.5 + 0.5;
  gl_Position = vec4(p, 0.0, 1.0);
})";
  const char* fragments[] = {
    R"(#version 300 es
precision highp float;
in vec2 v_uv; uniform sampler2D u_tex; uniform vec4 u_param; out vec4 fragColor;
void main() { vec3 c = texture(u_tex, v_uv).rgb;
  float l = clamp((c.r + c.g) * 0.25 + c.b * 0.5 - u_param.x, 0.0, 1.0);
  fragColor = vec4(c * l, 1.0); })",
    R"(#version 300 es
precision highp float;
in vec2 v_uv; uniform sampler2D u_tex; uniform vec4 u_param; out vec4 fragColor;
void main() {
  vec3 c = texture(u_tex, v_uv).rgb;
  for (int k = 0; k < 7; ++k) {
    float a = float(k) * 6.28318530718 / 7.0;
    c += texture(u_tex, v_uv + vec2(cos(a), sin(a)) * u_param.xy).rgb;
  }
  fragColor = vec4(clamp(c * u_param.z, 0.0, 1.0), 1.0);
})",
    R"(#version 300 es
precision highp float;
in vec2 v_uv; uniform sampler2D u_tex, u_texE; uniform vec4 u_param, u_color; out vec4 fragColor;
void main() { vec3 q = texture(u_tex, v_uv).rgb; vec3 e = texture(u_texE, v_uv).rgb;
  fragColor = vec4(mix(q, e, clamp(u_param.x, 0.0, 1.0)) * u_color.rgb, u_color.a); })",
    R"(#version 300 es
precision highp float;
in vec2 v_uv; uniform sampler2D u_tex; uniform vec4 u_color; out vec4 fragColor;
void main() { fragColor = vec4(texture(u_tex, v_uv).rrr * u_color.rgb, u_color.a); })"
  };
  GLuint vs = compile_shader(kGL_VERTEX_SHADER, vsSource);
  if (!vs) return false;
  bool ok = true;
  for (size_t i = 0; i < g_st.bloomPrograms.size(); ++i) {
    GLuint fs = compile_shader(kGL_FRAGMENT_SHADER, fragments[i]);
    if (!fs) { ok = false; break; }
    GLuint prog = g.CreateProgram();
    g.AttachShader(prog, vs); g.AttachShader(prog, fs); g.LinkProgram(prog);
    g.DeleteShader(fs);
    GLint linked = 0; g.GetProgramiv(prog, kGL_LINK_STATUS, &linked);
    if (!linked) {
      std::array<char, 1024> log{};
      g.GetProgramInfoLog(prog, static_cast<GLsizei>(log.size()), nullptr, log.data());
      Log.error("GLES bloom program link failed: {}", log.data());
      g.DeleteProgram(prog); ok = false; break;
    }
    g_st.bloomPrograms[i] = prog;
  }
  g.DeleteShader(vs);
  if (!ok) {
    for (auto& prog : g_st.bloomPrograms) { if (prog) g.DeleteProgram(prog); prog = 0; }
    return false;
  }
  g.GenVertexArrays(1, &g_st.bloomVao);
  return true;
}

static void draw_bloom_gl(const BloomParams& p) noexcept {
  auto& g = g_st.gl;
  reset_gl_state_cache();
  g.Disable(kGL_DEPTH_TEST); g.DepthMask(kGL_FALSE); g.Disable(kGL_CULL_FACE);
  g.Disable(kGL_SCISSOR_TEST); g.ColorMask(kGL_TRUE, kGL_TRUE, kGL_TRUE, kGL_TRUE);
  g.Disable(kGL_BLEND);
  const auto w = g_st.efb.width, h = g_st.efb.height;
  // The default framebuffer has no sampleable EFB texture.
  if (g_st.efb.fbo && (p.enabled || p.monoColor[3]) && ensure_bloom_programs()) {
    bool ready = true;
    if (p.monoColor[3]) ready = ensure_fbo(g_st.bloomMono, w, h, false);
    if (ready && p.enabled) {
      ready = ensure_fbo(g_st.bloomQ1, std::max(1u, w / 4), std::max(1u, h / 4), false) &&
              ensure_fbo(g_st.bloomQ2, std::max(1u, w / 4), std::max(1u, h / 4), false) &&
              ensure_fbo(g_st.bloomE, std::max(1u, w / 8), std::max(1u, h / 8), false);
    }
    if (ready) {
      g.BindVertexArray(g_st.bloomVao);
      auto target = [&](const FboTarget& f) {
        g.BindFramebuffer(kGL_FRAMEBUFFER, f.fbo);
        g.Viewport(0, 0, static_cast<GLsizei>(f.width), static_cast<GLsizei>(f.height));
      };
      auto texture = [&](int unit, GLuint tex) {
        g.ActiveTexture(kGL_TEXTURE0 + unit); g.BindTexture(kGL_TEXTURE_2D, tex);
      };
      auto program = [&](int i, GLuint tex, const float* param, const float* color) {
        GLuint prog = g_st.bloomPrograms[i]; g.UseProgram(prog);
        texture(0, tex); g.Uniform1i(g.GetUniformLocation(prog, "u_tex"), 0);
        if (param) g.Uniform4fv(g.GetUniformLocation(prog, "u_param"), 1, param);
        if (color) g.Uniform4fv(g.GetUniformLocation(prog, "u_color"), 1, color);
      };
      auto draw = [&]() { g.DrawArrays(kGL_TRIANGLES, 0, 3); };
      if (p.monoColor[3]) {
        g.BindFramebuffer(kGL_READ_FRAMEBUFFER, g_st.efb.fbo);
        g.BindFramebuffer(kGL_DRAW_FRAMEBUFFER, g_st.bloomMono.fbo);
        g.BlitFramebuffer(0, 0, w, h, 0, 0, w, h, kGL_COLOR_BUFFER_BIT, kGL_NEAREST);
        target(g_st.efb);
        float color[4]; for (int i = 0; i < 4; ++i) color[i] = p.monoColor[i] / 255.0f;
        program(3, g_st.bloomMono.colorTex, nullptr, color);
        g.Enable(kGL_BLEND); g.BlendEquation(kGL_FUNC_ADD);
        g.BlendFunc(kGL_SRC_ALPHA, kGL_ONE_MINUS_SRC_ALPHA); draw(); g.Disable(kGL_BLEND);
      }
      if (p.enabled) {
        float param[4] = {p.point / 255.0f, 0, 0, 0};
        target(g_st.bloomQ1); program(0, g_st.efb.colorTex, param, nullptr); draw();
        const float radius = p.blureSize * (448.0f / 480.0f) / 6400.0f;
        param[0] = radius * p.aspectInvScale; param[1] = radius; param[2] = p.blureRatio / 255.0f;
        target(g_st.bloomQ2); program(1, g_st.bloomQ1.colorTex, param, nullptr); draw();
        param[0] *= 2; param[1] *= 2;
        target(g_st.bloomE); program(1, g_st.bloomQ2.colorTex, param, nullptr); draw();
        target(g_st.efb);
        float color[4]; for (int i = 0; i < 4; ++i) color[i] = p.blendColor[i] / 255.0f;
        param[0] = (64.0f / 255.0f) * p.bloomMultiplier;
        program(2, g_st.bloomQ2.colorTex, param, color);
        texture(1, g_st.bloomE.colorTex);
        g.Uniform1i(g.GetUniformLocation(g_st.bloomPrograms[2], "u_texE"), 1);
        g.Enable(kGL_BLEND); g.BlendEquation(kGL_FUNC_ADD);
        g.BlendFunc(p.mode == 1 ? kGL_ONE_MINUS_DST_COLOR : kGL_ONE, kGL_SRC_ALPHA); draw();
      }
    }
  }
  g.BindFramebuffer(kGL_FRAMEBUFFER, g_st.efb.fbo);
  g.BindVertexArray(g_st.vao);
  g_st.boundProgram = 0;
  reset_gl_state_cache(); invalidate_texture_bindings();
}

void draw_bloom(const BloomParams& params) noexcept {
  if (!g_st.initialized || !g_st.frameReady) return;
  flush_batch();
  if (g_st.threaded) {
    if (g_st.prodFrameActive) {
      auto& slot = g_st.frameSlots[g_st.prodFrameIdx];
      cmd_write(slot, CmdOp::Bloom); cmd_write(slot, params);
    }
    return;
  }
  draw_bloom_gl(params);
}

static void destroy_gl_resources() noexcept {
  if (g_st.palProg) g_st.gl.DeleteProgram(g_st.palProg);
  if (g_st.palVao) g_st.gl.DeleteVertexArrays(1, &g_st.palVao);
  g_st.palProg = g_st.palVao = 0;
  auto& g = g_st.gl;
  for (auto& prog : g_st.bloomPrograms) { if (prog) g.DeleteProgram(prog); prog = 0; }
  if (g_st.bloomVao) g.DeleteVertexArrays(1, &g_st.bloomVao);
  g_st.bloomVao = 0;
  destroy_fbo(g_st.bloomQ1); destroy_fbo(g_st.bloomQ2);
  destroy_fbo(g_st.bloomE); destroy_fbo(g_st.bloomMono);
  if (g_st.diskCacheDirty) save_disk_cache();
  clear_dl_cache();
  if (g_st.staticDlVbo) { g.DeleteBuffers(1, &g_st.staticDlVbo); g_st.staticDlVbo = 0; }
  if (g_st.staticDlIbo) { g.DeleteBuffers(1, &g_st.staticDlIbo); g_st.staticDlIbo = 0; }
  for (auto& fence : g_st.ringFences) {
    if (fence && g.DeleteSync) g.DeleteSync(fence);
    fence = nullptr;
  }
  for (auto& [_, p] : g_st.programs) {
    if (p.program) g.DeleteProgram(p.program);
  }
  g_st.programs.clear();
  for (auto& [_, t] : g_st.textures) {
    if (t.glTex) g.DeleteTextures(1, &t.glTex);
  }
  g_st.textures.clear();
  for (auto& [_, t] : g_st.workerTextures) {
    if (t.glTex) g.DeleteTextures(1, &t.glTex);
  }
  g_st.workerTextures.clear();
  for (auto& [_, slot] : g_st.copyTargets) {
    for (auto& f : slot.variants) destroy_fbo(f);
  }
  g_st.copyTargets.clear();
  for (auto& [_, f] : g_st.offscreenPool) {
    destroy_fbo(f);
  }
  g_st.offscreenPool.clear();
  g_st.activeOffscreen = nullptr;
  destroy_fbo(g_st.efb);
  if (g_st.whiteTex) g.DeleteTextures(1, &g_st.whiteTex);
  if (g_st.persistent) {
    g.BindVertexArray(g_st.vao);
    for (size_t i = 0; i < g_st.vbos.size(); ++i) {
      g.BindBuffer(kGL_ARRAY_BUFFER, g_st.vbos[i]);
      if (g_st.ringVboPtr[i]) g.UnmapBuffer(kGL_ARRAY_BUFFER);
      g.BindBuffer(kGL_ELEMENT_ARRAY_BUFFER, g_st.ibos[i]);
      if (g_st.ringIboPtr[i]) g.UnmapBuffer(kGL_ELEMENT_ARRAY_BUFFER);
    }
  }
  if (g_st.stagingVbo) { g.DeleteBuffers(1, &g_st.stagingVbo); g_st.stagingVbo = 0; }
  if (g_st.stagingIbo) { g.DeleteBuffers(1, &g_st.stagingIbo); g_st.stagingIbo = 0; }
  if (g_st.ibos[0]) g.DeleteBuffers(static_cast<GLsizei>(g_st.ibos.size()), g_st.ibos.data());
  if (g_st.vbos[0]) g.DeleteBuffers(static_cast<GLsizei>(g_st.vbos.size()), g_st.vbos.data());
  if (g_st.vao) g.DeleteVertexArrays(1, &g_st.vao);
  SDL_GL_MakeCurrent(nullptr, nullptr);
}

static void reset_direct_state() noexcept {
  DirectState defaults;
#define RESET(field) g_st.field = std::move(defaults.field)
  RESET(gl); RESET(window); RESET(ctx); RESET(initialized); RESET(threaded);
  RESET(workerGxState);
  for (int i = 0; i < 2; ++i) g_st.frameSlots[i] = std::move(defaults.frameSlots[i]);
  RESET(submitQueue); RESET(gpuSyncDone); RESET(workerRunning); RESET(workerInitDone); RESET(workerInitOk);
  RESET(accProdWaitMs); RESET(accProdUnpMs); RESET(accWrkrMs); RESET(prodRingIdx);
  RESET(prodFrameActive); RESET(pendingEvictCopy); RESET(pendingInvalidateTex);
  RESET(prodNeedsFullSync); RESET(prodPendingUniMask); RESET(prodPendingVtxFmtMask); RESET(pendingClearDlCache);
  RESET(prodScreenshotPath); RESET(prodFrameIdx); RESET(nextTexHandle);
  RESET(prodTextures); RESET(prodTexIds); RESET(prodTexFrame); RESET(prodSlotTex); RESET(prodCopyTargets); RESET(workerTextures); RESET(workerTexBindings);
  RESET(prodInOffscreen); RESET(prodOffscreenW); RESET(prodOffscreenH); RESET(prodWinW); RESET(prodWinH);
  RESET(prodHasSavedVp); RESET(prodSavedVp); RESET(prodSavedSc); RESET(logFps); RESET(maxTextureSize);
  RESET(winWidth); RESET(winHeight); RESET(scale); RESET(scaleX); RESET(directFb); RESET(driverHash);
  RESET(diskCacheDirty); RESET(diskBinaries); RESET(efb); RESET(bloomQ1); RESET(bloomQ2);
  RESET(bloomE); RESET(bloomMono); RESET(bloomPrograms); RESET(bloomVao); RESET(offscreenPool); RESET(activeOffscreen);
  RESET(inOffscreen); RESET(hasSavedOffscreenVp); RESET(savedOffscreenVp); RESET(savedOffscreenSc);
  RESET(efbClearedThisFrame); RESET(vao); RESET(palVao); RESET(palProg); RESET(palSrc); RESET(palLut);
  RESET(palIsC4); RESET(palMaxIdx); RESET(boundIbo); RESET(vbos); RESET(ibos); RESET(stagingVbo);
  RESET(stagingIbo); RESET(curFrameUsedStaging); RESET(ringFences);
  RESET(ringVboPtr); RESET(ringIboPtr); RESET(persistent); RESET(ringPersistent); RESET(growVboNeed); RESET(growIboNeed); RESET(frameReady); RESET(ringUnsafe);
  RESET(ringVboCapacity); RESET(ringIboCapacity); RESET(ringIdx); RESET(whiteTex); RESET(vboCapacity);
  RESET(iboCapacity); RESET(vboOffset); RESET(iboOffset); RESET(boundTex); RESET(activeTexUnit);
  RESET(boundFbo); RESET(curColorMask); RESET(curDepthTest); RESET(curDepthFunc); RESET(curDepthMask);
  RESET(curBlendMode); RESET(curBlendSrc); RESET(curBlendDst); RESET(curCullMode); RESET(curVp);
  RESET(curScissor); RESET(curDepthRange); RESET(hasVp); RESET(hasDepthRange); RESET(hasScissor);
  RESET(curScissorEnabled); RESET(boundProgram); RESET(maxEnabledAttribs); RESET(lastOutputCount);
  RESET(lastOutputAttrs); RESET(slotTextures); RESET(lastProg); RESET(lastDrawFmt); RESET(lastAnyPostMtx);
  RESET(programs); RESET(textures); RESET(copyTargets); RESET(dlCache); RESET(dlCacheBytes);
  RESET(staticDlVbo); RESET(staticDlIbo); RESET(staticDlVboPtr); RESET(staticDlIboPtr);
  RESET(staticDlVboPos); RESET(staticDlIboPos); RESET(scratchVtx); RESET(scratchIdx); RESET(batchActive);
  RESET(batchFmt); RESET(batchOutStride); RESET(batchOutputCount); RESET(batchOutputAttrs); RESET(batchVtx);
  RESET(batchIdx); RESET(batchVtxCount); RESET(frameCount); RESET(drawCount); RESET(compileCount);
  RESET(compileFails); RESET(fpsStart); RESET(lastEndFrame); RESET(hasLastEndFrame); RESET(accGameMs);
  RESET(accBeginMs); RESET(accDrawMs); RESET(accUnpMs); RESET(accShdMs); RESET(accMapMs);
  RESET(accGlDrwMs); RESET(accCopyMs); RESET(accBlitMs); RESET(accSwapMs); RESET(accVtxCount);
  RESET(accVboBytes); RESET(accProgMiss); RESET(accTexMiss); RESET(accTexEvict); RESET(accTexInv);
  RESET(accVboOvfl); RESET(frameGameMs); RESET(frameBeginMs); RESET(frameDrawMs); RESET(frameCopyMs);
  RESET(frameProgMiss); RESET(frameTexMiss); RESET(frameTexInv); RESET(frameVboOvfl);
#undef RESET
}

void shutdown() noexcept {
  if (g_st.threaded && g_st.workerRunning) {
    {
      std::lock_guard<std::mutex> lock(g_st.queueMtx);
      g_st.submitQueue.push_back(-1);
      g_st.queueCv.notify_all();
    }
    if (g_st.workerThread.joinable()) g_st.workerThread.join();
    g_st.workerRunning = false;
  } else if (g_st.initialized) {
    flush_batch();
    destroy_gl_resources();
  }
  if (g_st.ctx) SDL_GL_DestroyContext(g_st.ctx);
  reset_direct_state();
}

void resize(uint32_t width, uint32_t height) noexcept {
  if (!g_st.initialized || width == 0 || height == 0) return;
  if (g_st.threaded) {
    g_st.prodWinW = width;
    g_st.prodWinH = height;
    if (g_st.prodFrameActive) {
      auto& slot = g_st.frameSlots[g_st.prodFrameIdx];
      cmd_write(slot, CmdOp::Resize);
      cmd_write(slot, CmdResizePayload{width, height});
    }
    return;
  }
  g_st.winWidth = width;
  g_st.winHeight = height;
  if (g_st.directFb) {
    g_st.efb.width = width;
    g_st.efb.height = height;
  } else {
    ensure_fbo(g_st.efb, scaled_width(width), scaled_height(height), true);
  }
}

void begin_frame() noexcept {
  auto& gx = exec_gx();
  if (!g_st.initialized) return;
  if (g_st.threaded) {
    ++g_st.prodTexFrame;
    const auto t0 = std::chrono::steady_clock::now();
    const double prodGameMs = g_st.hasLastEndFrame
        ? std::chrono::duration<double, std::milli>(t0 - g_st.lastEndFrame).count() : 0.0;
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(g_st.window, &w, &h);
    if (w > 0 && h > 0) {
      g_st.prodWinW = static_cast<uint32_t>(w);
      g_st.prodWinH = static_cast<uint32_t>(h);
    }
    const int idx = g_st.prodFrameIdx;
    wait_slot_free(idx);
    if (g_st.ringPersistent &&
        ((g_st.growVboNeed > g_st.ringVboCapacity[0] && g_st.ringVboCapacity[0] < 64u * 1024u * 1024u) ||
         (g_st.growIboNeed > g_st.ringIboCapacity[0] && g_st.ringIboCapacity[0] < 16u * 1024u * 1024u))) {
      std::unique_lock<std::mutex> lock(g_st.queueMtx);
      g_st.gpuSyncDone = false;
      g_st.submitQueue.push_back(-3);
      g_st.queueCv.notify_all();
      g_st.queueCv.wait(lock, [] { return g_st.gpuSyncDone; });
    }
    g_st.growVboNeed = g_st.growIboNeed = 0;
    if (g_st.pendingClearDlCache) {
      wait_gpu_idle();
      g_st.dlCache.clear();
      g_st.dlCacheBytes = 0;
      g_st.staticDlVboPos = 0;
      g_st.staticDlIboPos = 0;
      g_st.pendingClearDlCache = false;
    }
    const double prodWaitMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - t0).count();
    g_st.prodRingIdx = (g_st.prodRingIdx + 1u) % static_cast<uint32_t>(g_st.vbos.size());
    auto& slot = g_st.frameSlots[idx];
    slot.vboUsed = slot.iboUsed = 0;
    slot.staticDlVboFlushStart = g_st.staticDlVboPos; slot.staticDlVboFlushLen = 0;
    slot.staticDlIboFlushStart = g_st.staticDlIboPos; slot.staticDlIboFlushLen = 0;
    slot.cmds.clear();
    slot.tlutBytes.clear();
    slot.texUploads.clear();
    slot.stagingVbo.clear();
    slot.stagingIbo.clear();
    slot.ringIdx = g_st.prodRingIdx;
    slot.usedStaging = !g_st.ringPersistent;
    slot.prodGameMs = prodGameMs;
    slot.prodWaitMs = prodWaitMs;
    slot.prodUnpMs = 0.0;
    slot.hasStaticDlDraw = false;
    g_st.vboOffset = 0;
    g_st.iboOffset = 0;
    g_st.prodFrameActive = true;
    g_st.frameReady = true;
    g_st.prodNeedsFullSync = true;
    g_st.prodPendingUniMask = 0x3F;
    g_st.prodPendingVtxFmtMask = 0xFF;
    cmd_write(slot, CmdOp::BeginFrame);
    cmd_write(slot, CmdBeginFramePayload{g_st.prodWinW, g_st.prodWinH,
        {g_gxState.clearColor.x(), g_gxState.clearColor.y(), g_gxState.clearColor.z(), g_gxState.clearColor.w()},
        g_st.prodRingIdx, static_cast<uint8_t>(slot.usedStaging ? 1 : 0)});
    if (g_st.pendingInvalidateTex) cmd_write(slot, CmdOp::InvalidateTextures);
    if (g_st.prodTexFrame % 60 == 0) {
      for (auto it = g_st.prodTextures.begin(); it != g_st.prodTextures.end();) {
        auto& meta = it->second;
        if (uint32_t(g_st.prodTexFrame - meta.lastUsedFrame) > (meta.orphan ? 300u : 3600u)) {
          cmd_write(slot, CmdOp::EvictTex); cmd_write(slot, meta.handle);
          for (auto& entry : g_st.prodSlotTex)
            if (entry.valid && entry.handle == meta.handle) entry.valid = false;
          clear_tex_ids(it->first, meta);
          g_st.prodTextures.erase(it++);
        } else ++it;
      }
    }
    for (const auto dest : g_st.pendingEvictCopy) {
      cmd_write(slot, CmdOp::EvictCopyTex);
      cmd_write(slot, dest);
    }
    g_st.pendingInvalidateTex = false;
    g_st.pendingEvictCopy.clear();
    return;
  }
  reset_gl_state_cache();
  const auto t0 = std::chrono::steady_clock::now();
  g_st.frameGameMs = g_st.hasLastEndFrame
                         ? std::chrono::duration<double, std::milli>(t0 - g_st.lastEndFrame).count()
                         : 0.0;
  g_st.frameDrawMs = 0.0;
  g_st.frameCopyMs = 0.0;
  g_st.frameProgMiss = 0;
  g_st.frameTexMiss = 0;
  g_st.frameTexInv = 0;
  g_st.frameVboOvfl = 0;
  int w = 0, h = 0;
  SDL_GetWindowSizeInPixels(g_st.window, &w, &h);
  if (w > 0 && h > 0 && (static_cast<uint32_t>(w) != g_st.winWidth || static_cast<uint32_t>(h) != g_st.winHeight)) {
    resize(static_cast<uint32_t>(w), static_cast<uint32_t>(h));
  }
  g_st.ringIdx = (g_st.ringIdx + 1u) % static_cast<uint32_t>(g_st.vbos.size());
  g_st.frameReady = false;
  if (g_st.persistent && g_st.ringUnsafe[g_st.ringIdx]) return;
  g_st.vboOffset = 0;
  g_st.iboOffset = 0;
  // On a timeout or unsupported sync, orphan rather than overwrite in-flight data.
  auto& gl = g_st.gl;
  bool reusable = false;
  if (auto& fence = g_st.ringFences[g_st.ringIdx]; fence) {
    const GLenum result = gl.ClientWaitSync(fence, 0x00000001, 500000000ULL);
    reusable = result == 0x911A || result == 0x911C; // ALREADY_SIGNALED / CONDITION_SATISFIED
    if (g_st.persistent && !reusable) {
      // Never overwrite immutable storage still in use by the GPU.
      while (!reusable && result != 0x911D) {
        const GLenum waited = gl.ClientWaitSync(fence, 0x00000001, 500000000ULL);
        if (waited == 0x911D) break;
        reusable = waited == 0x911A || waited == 0x911C;
      }
      if (!reusable) {
        gl.DeleteSync(fence); fence = nullptr;
        g_st.ringUnsafe[g_st.ringIdx] = true;
        return;
      }
    }
    gl.DeleteSync(fence);
    fence = nullptr;
  }
  gl.BindVertexArray(g_st.vao);
  gl.BindBuffer(kGL_ARRAY_BUFFER, g_st.vbos[g_st.ringIdx]);
  if (!g_st.persistent && (!reusable || g_st.ringVboCapacity[g_st.ringIdx] < g_st.vboCapacity)) {
    gl.BufferData(kGL_ARRAY_BUFFER, static_cast<GLsizeiptr>(g_st.vboCapacity), nullptr, kGL_STREAM_DRAW);
    g_st.ringVboCapacity[g_st.ringIdx] = g_st.vboCapacity;
  }
  gl.BindBuffer(kGL_ELEMENT_ARRAY_BUFFER, g_st.ibos[g_st.ringIdx]);
  g_st.boundIbo = g_st.ibos[g_st.ringIdx];
  if (!g_st.persistent && (!reusable || g_st.ringIboCapacity[g_st.ringIdx] < g_st.iboCapacity)) {
    gl.BufferData(kGL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(g_st.iboCapacity), nullptr, kGL_STREAM_DRAW);
    g_st.ringIboCapacity[g_st.ringIdx] = g_st.iboCapacity;
  }
  g_st.frameReady = true;
  g_st.efbClearedThisFrame = false;
  auto& g = g_st.gl;
  g.BindFramebuffer(kGL_FRAMEBUFFER, g_st.efb.fbo);
  g.Disable(kGL_SCISSOR_TEST);
  g.ColorMask(kGL_TRUE, kGL_TRUE, kGL_TRUE, kGL_TRUE);
  g.DepthMask(kGL_TRUE);
  g.ClearColor(gx.clearColor.x(), gx.clearColor.y(), gx.clearColor.z(), gx.clearColor.w());
  g.ClearDepthf(1.0f);
  g.Clear(kGL_COLOR_BUFFER_BIT | kGL_DEPTH_BUFFER_BIT);
  g_st.efbClearedThisFrame = true;
  const auto t1 = std::chrono::steady_clock::now();
  g_st.frameBeginMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
}

void request_screenshot_ppm(const char* path) noexcept {
  if (g_st.threaded) { g_st.prodScreenshotPath = path ? path : ""; return; }
  screenshotPath = path ? path : "";
}

void end_frame() noexcept {
  if (!g_st.initialized) return;
  if (g_st.threaded) {
    if (!g_st.prodFrameActive) return;
    flush_batch();
    auto& slot = g_st.frameSlots[g_st.prodFrameIdx];
    slot.vboUsed = g_st.vboOffset;
    slot.iboUsed = g_st.iboOffset;
    if (slot.usedStaging && g_st.ringPersistent) {
      g_st.growVboNeed = slot.vboUsed + slot.stagingVbo.size();
      g_st.growIboNeed = slot.iboUsed + slot.stagingIbo.size();
    }
    if (g_st.staticDlVboPos > slot.staticDlVboFlushStart)
      slot.staticDlVboFlushLen = g_st.staticDlVboPos - slot.staticDlVboFlushStart;
    if (g_st.staticDlIboPos > slot.staticDlIboFlushStart)
      slot.staticDlIboFlushLen = g_st.staticDlIboPos - slot.staticDlIboFlushStart;
    if (!g_st.prodScreenshotPath.empty()) {
      cmd_write(slot, CmdOp::Screenshot);
      const auto len = static_cast<uint32_t>(g_st.prodScreenshotPath.size());
      cmd_write(slot, len);
      cmd_write_bytes(slot, g_st.prodScreenshotPath.data(), len);
      g_st.prodScreenshotPath.clear();
    }
    cmd_write(slot, CmdOp::EndFrame);
    if (slot.usedStaging && slot.cmds.size() >= 1 + sizeof(CmdBeginFramePayload)) {
      CmdBeginFramePayload payload;
      std::memcpy(&payload, slot.cmds.data() + 1, sizeof(payload));
      payload.usedStaging = 1;
      std::memcpy(slot.cmds.data() + 1, &payload, sizeof(payload));
    }
#if defined(__aarch64__)
    // Drain Cortex-A55 write-combining store buffers to system memory before Mali DMA reads persistent VBO/IBO.
    asm volatile("dsb sy" ::: "memory");
#endif
    submit_frame_slot(g_st.prodFrameIdx);
    g_st.prodFrameIdx ^= 1;
    g_st.prodFrameActive = false;
    g_st.frameReady = false;
    g_st.lastEndFrame = std::chrono::steady_clock::now();
    g_st.hasLastEndFrame = true;
    return;
  }
  flush_batch();
  if (!screenshotPath.empty()) {
    const auto w = g_st.efb.width, h = g_st.efb.height;
    std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4);
    g_st.gl.BindFramebuffer(kGL_READ_FRAMEBUFFER, g_st.efb.fbo);
    g_st.gl.ReadPixels(0, 0, w, h, kGL_RGBA, kGL_UNSIGNED_BYTE, rgba.data());
    std::ofstream out(screenshotPath, std::ios::binary);
    out << "P6\n" << w << ' ' << h << "\n255\n";
    for (uint32_t y = h; y > 0; --y)
      for (uint32_t x = 0; x < w; ++x)
        out.write(reinterpret_cast<const char*>(&rgba[(static_cast<size_t>(y - 1) * w + x) * 4]), 3);
    if (out) Log.info("Saved direct GLES screenshot: {}", screenshotPath);
    else Log.error("Failed to save direct GLES screenshot: {}", screenshotPath);
    screenshotPath.clear();
  }
  reset_gl_state_cache();
  const auto tBlit0 = std::chrono::steady_clock::now();
  auto& g = g_st.gl;
  g.Disable(kGL_SCISSOR_TEST);
  if (g_st.efb.fbo) {
    g.BindFramebuffer(kGL_READ_FRAMEBUFFER, g_st.efb.fbo);
    g.BindFramebuffer(kGL_DRAW_FRAMEBUFFER, 0);
    if (g.InvalidateFramebuffer) g.InvalidateFramebuffer(kGL_READ_FRAMEBUFFER, 1, &kGL_DEPTH_ATTACHMENT);
    g.BlitFramebuffer(0, 0, static_cast<GLint>(g_st.efb.width), static_cast<GLint>(g_st.efb.height),
                      0, 0, static_cast<GLint>(g_st.winWidth), static_cast<GLint>(g_st.winHeight),
                      kGL_COLOR_BUFFER_BIT, (g_st.efb.width != g_st.winWidth || g_st.efb.height != g_st.winHeight)
                                               ? kGL_LINEAR : kGL_NEAREST);
    if (g.InvalidateFramebuffer) g.InvalidateFramebuffer(kGL_READ_FRAMEBUFFER, 1, &kGL_COLOR_ATTACHMENT0);
  }
  g.BindFramebuffer(kGL_FRAMEBUFFER, 0);
  const auto tSwap0 = std::chrono::steady_clock::now();
  SDL_GL_SwapWindow(g_st.window);
  if (g_st.frameReady && g.FenceSync && g.ClientWaitSync && g.DeleteSync) {
    g_st.ringFences[g_st.ringIdx] = g.FenceSync(0x9117, 0); // SYNC_GPU_COMMANDS_COMPLETE
    if (g_st.persistent && !g_st.ringFences[g_st.ringIdx]) g_st.ringUnsafe[g_st.ringIdx] = true;
  }
  const auto tSwap1 = std::chrono::steady_clock::now();

  const double blitMs = std::chrono::duration<double, std::milli>(tSwap0 - tBlit0).count();
  const double swapMs = std::chrono::duration<double, std::milli>(tSwap1 - tSwap0).count();
  g_st.lastEndFrame = tSwap1;
  g_st.hasLastEndFrame = true;

  g_st.frameCount++;
  g_st.accGameMs += g_st.frameGameMs;
  g_st.accBeginMs += g_st.frameBeginMs;
  g_st.accDrawMs += g_st.frameDrawMs;
  g_st.accCopyMs += g_st.frameCopyMs;
  g_st.accBlitMs += blitMs;
  g_st.accSwapMs += swapMs;

  if (g_st.logFps) {
    const double totalMs = g_st.frameGameMs + g_st.frameBeginMs + g_st.frameDrawMs + g_st.frameCopyMs + blitMs + swapMs;
    if (totalMs >= 80.0 && g_st.frameCount > 3) {
      Log.info("GX-GLES HITCH {:.1f}ms: game={:.1f} begin={:.1f} draw={:.1f} copy={:.1f} blit={:.1f} swap={:.1f} "
               "progMiss={} texMiss={} texInv={} vboOvfl={}",
               totalMs, g_st.frameGameMs, g_st.frameBeginMs, g_st.frameDrawMs, g_st.frameCopyMs, blitMs, swapMs,
               g_st.frameProgMiss, g_st.frameTexMiss, g_st.frameTexInv, g_st.frameVboOvfl);
    }
    const double secs = std::chrono::duration<double>(tSwap1 - g_st.fpsStart).count();
    if (secs >= 5.0) {
      const double fc = g_st.frameCount ? static_cast<double>(g_st.frameCount) : 1.0;
      Log.info("GX-GLES FPS: {:.1f} ({}f/{:.1f}s {}x{}) draws/f={:.0f} vtx/f={:.0f} kb/f={:.0f} "
               "ms[game={:.1f} beg={:.1f} drw={:.1f}(unp={:.1f} shd={:.1f} map={:.1f} gl={:.1f}) "
               "cpy={:.1f} blt={:.1f} swp={:.1f}] miss[p={} t={} ov={}]",
               g_st.frameCount / secs, g_st.frameCount, secs, g_st.winWidth, g_st.winHeight,
               g_st.drawCount / fc, g_st.accVtxCount / fc, (g_st.accVboBytes / 1024.0) / fc,
               g_st.accGameMs / fc, g_st.accBeginMs / fc, g_st.accDrawMs / fc,
               g_st.accUnpMs / fc, g_st.accShdMs / fc, g_st.accMapMs / fc, g_st.accGlDrwMs / fc,
               g_st.accCopyMs / fc, g_st.accBlitMs / fc, g_st.accSwapMs / fc,
               g_st.accProgMiss, g_st.accTexMiss, g_st.accVboOvfl);
      std::fflush(nullptr);
      g_st.frameCount = 0;
      g_st.drawCount = 0;
      g_st.accVtxCount = 0;
      g_st.accVboBytes = 0;
      g_st.accGameMs = g_st.accBeginMs = g_st.accDrawMs = g_st.accUnpMs = g_st.accShdMs = g_st.accMapMs = g_st.accGlDrwMs =
          g_st.accCopyMs = g_st.accBlitMs = g_st.accSwapMs = 0.0;
      g_st.accProgMiss = g_st.accTexMiss = g_st.accTexEvict = g_st.accTexInv = g_st.accVboOvfl = 0;
      g_st.fpsStart = tSwap1;
    }
  }
}

static void begin_offscreen_gl(uint32_t width, uint32_t height) noexcept {
  auto& gx = exec_gx();
  if (width == 0 || height == 0) return;
  reset_gl_state_cache();
  const uint64_t poolKey = (uint64_t{width} << 32) | height;
  auto& offTarget = g_st.offscreenPool[poolKey];
  if (ensure_fbo(offTarget, width, height, true)) {
    g_st.activeOffscreen = &offTarget;
    if (!g_st.hasSavedOffscreenVp) {
      g_st.savedOffscreenVp = gx.renderViewport;
      g_st.savedOffscreenSc = gx.renderScissor;
      g_st.hasSavedOffscreenVp = true;
    }
    gx.renderViewport = {0.f, 0.f, float(width), float(height), 0.f, 1.f};
    gx.renderScissor = {0, 0, static_cast<int32_t>(width), static_cast<int32_t>(height)};
    g_st.inOffscreen = true;
    auto& g = g_st.gl;
    g.BindFramebuffer(kGL_FRAMEBUFFER, offTarget.fbo);
    g_st.boundFbo = offTarget.fbo;
    g.Disable(kGL_SCISSOR_TEST);
    g.ColorMask(kGL_TRUE, kGL_TRUE, kGL_TRUE, kGL_TRUE);
    g.DepthMask(kGL_TRUE);
    g.ClearColor(0.f, 0.f, 0.f, 0.f);
    g.ClearDepthf(1.0f);
    g.Clear(kGL_COLOR_BUFFER_BIT | kGL_DEPTH_BUFFER_BIT);
  }
}

void begin_offscreen(uint32_t width, uint32_t height) noexcept {
  if (!g_st.initialized || width == 0 || height == 0) return;
  if (g_st.threaded) {
    flush_batch();
    g_st.prodInOffscreen = true;
    g_st.prodOffscreenW = width;
    g_st.prodOffscreenH = height;
    if (!g_st.prodHasSavedVp) {
      g_st.prodSavedVp = g_gxState.renderViewport;
      g_st.prodSavedSc = g_gxState.renderScissor;
      g_st.prodHasSavedVp = true;
    }
    g_gxState.renderViewport = {0.f, 0.f, float(width), float(height), 0.f, 1.f};
    g_gxState.renderScissor = {0, 0, static_cast<int32_t>(width), static_cast<int32_t>(height)};
    if (g_st.prodFrameActive) {
      auto& slot = g_st.frameSlots[g_st.prodFrameIdx];
      cmd_write(slot, CmdOp::BeginOffscreen);
      cmd_write(slot, CmdOffscreenPayload{width, height});
    }
    return;
  }
  flush_batch();
  begin_offscreen_gl(width, height);
}

static void end_offscreen_gl() noexcept {
  auto& gx = exec_gx();
  reset_gl_state_cache();
  g_st.inOffscreen = false;
  g_st.activeOffscreen = nullptr;
  if (g_st.hasSavedOffscreenVp) {
    gx.renderViewport = g_st.savedOffscreenVp;
    gx.renderScissor = g_st.savedOffscreenSc;
    g_st.hasSavedOffscreenVp = false;
  }
  g_st.gl.BindFramebuffer(kGL_FRAMEBUFFER, g_st.efb.fbo);
  g_st.boundFbo = g_st.efb.fbo;
}

void end_offscreen() noexcept {
  if (!g_st.initialized) return;
  if (g_st.threaded) {
    flush_batch();
    g_st.prodInOffscreen = false;
    if (g_st.prodHasSavedVp) {
      g_gxState.renderViewport = g_st.prodSavedVp;
      g_gxState.renderScissor = g_st.prodSavedSc;
      g_st.prodHasSavedVp = false;
    }
    if (g_st.prodFrameActive) cmd_write(g_st.frameSlots[g_st.prodFrameIdx], CmdOp::EndOffscreen);
    return;
  }
  flush_batch();
  end_offscreen_gl();
}

static void copy_tex_gl(const void* dest, bool clear) noexcept {
  auto& gx = exec_gx();
  g_st.slotTextures = {};
  g_st.lastProg = nullptr;
  g_st.boundFbo = ~GLuint(0);
  g_st.curScissorEnabled = -1;
  if (clear) g_st.curColorMask = g_st.curDepthMask = -1;
  const auto t0 = std::chrono::steady_clock::now();
  const auto& srcTarget = active_target();
  auto& g = g_st.gl;
  if (gx.texCopyDstWidth > 0 && gx.texCopyDstHeight > 0 && !is_depth_format(gx.texCopyFmt)) {
    auto& slot = g_st.copyTargets[dest];
    const uint32_t dw = gx.texCopyDstWidth, dh = gx.texCopyDstHeight;
    size_t idx = slot.variants.size();
    for (size_t i = 0; i < slot.variants.size(); ++i) {
      if (slot.variants[i].width == dw && slot.variants[i].height == dh) { idx = i; break; }
    }
    if (idx == slot.variants.size()) {
      if (slot.variants.size() < 4) {
        slot.variants.emplace_back();
      } else {
        idx = 0;
      }
    }
    slot.activeIndex = idx;
    auto& dst = slot.variants[idx];
    if (ensure_fbo(dst, dw, dh, false)) {
      // Offscreen bloom copy rectangles are already in target pixels.
      const float sx = g_st.inOffscreen ? 1.0f : static_cast<float>(srcTarget.width) / std::max(1.0f, gx.logicalViewport.width);
      const float sy = g_st.inOffscreen ? 1.0f : static_cast<float>(srcTarget.height) / std::max(1.0f, gx.logicalViewport.height);
      const GLint x0 = std::clamp(static_cast<GLint>(std::round(gx.texCopySrc.x * sx)), 0, static_cast<GLint>(srcTarget.width));
      const GLint x1 = std::clamp(static_cast<GLint>(std::round((gx.texCopySrc.x + gx.texCopySrc.width) * sx)), 0, static_cast<GLint>(srcTarget.width));
      // OpenGL FBO Y=0 is bottom, GX Y=0 is top
      const GLint yTop = std::clamp(static_cast<GLint>(std::round(gx.texCopySrc.y * sy)), 0, static_cast<GLint>(srcTarget.height));
      const GLint yBot = std::clamp(static_cast<GLint>(std::round((gx.texCopySrc.y + gx.texCopySrc.height) * sy)), 0, static_cast<GLint>(srcTarget.height));
      const GLint glY0 = static_cast<GLint>(srcTarget.height) - yBot;
      const GLint glY1 = static_cast<GLint>(srcTarget.height) - yTop;
      g.Disable(kGL_SCISSOR_TEST);
      g.BindFramebuffer(kGL_READ_FRAMEBUFFER, srcTarget.fbo);
      g.BindFramebuffer(kGL_DRAW_FRAMEBUFFER, dst.fbo);
      if (g.InvalidateFramebuffer) g.InvalidateFramebuffer(kGL_DRAW_FRAMEBUFFER, 1, &kGL_COLOR_ATTACHMENT0);
      // GX texture row zero is the top row; texture uploads put that row at GL y=0.
      g.BlitFramebuffer(x0, glY0, x1, glY1, 0, static_cast<GLint>(dst.height), static_cast<GLint>(dst.width), 0,
                        kGL_COLOR_BUFFER_BIT, kGL_LINEAR);
      ++dst.copyVersion;
    }
  }
  g.BindFramebuffer(kGL_FRAMEBUFFER, srcTarget.fbo);
  g_st.boundFbo = srcTarget.fbo;
  if (clear) {
    g.Disable(kGL_SCISSOR_TEST);
    g.ColorMask(kGL_TRUE, kGL_TRUE, kGL_TRUE, kGL_TRUE);
    g.DepthMask(kGL_TRUE);
    g.ClearColor(gx.clearColor.x(), gx.clearColor.y(), gx.clearColor.z(), gx.clearColor.w());
    g.ClearDepthf(static_cast<float>(gx.clearDepth) / 16777215.0f);
    g.Clear(kGL_COLOR_BUFFER_BIT | kGL_DEPTH_BUFFER_BIT);
  }
  const auto t1 = std::chrono::steady_clock::now();
  g_st.frameCopyMs += std::chrono::duration<double, std::milli>(t1 - t0).count();
}

void copy_tex(const void* dest, bool clear) noexcept {
  if (!g_st.initialized) return;
  g_st.prodSlotTex = {};
  if (g_st.threaded) {
    flush_batch();
    if (g_gxState.texCopyDstWidth > 0 && g_gxState.texCopyDstHeight > 0 &&
        !is_depth_format(g_gxState.texCopyFmt) && g_st.prodCopyTargets.insert(dest).second)
      g_gxState.dirty |= DirtyTextures;
    if (g_st.prodFrameActive) {
      auto& slot = g_st.frameSlots[g_st.prodFrameIdx];
      cmd_write(slot, CmdOp::CopyTex);
      cmd_write(slot, CmdCopyTexPayload{dest, static_cast<uint8_t>(clear ? 1 : 0), g_gxState.texCopySrc,
          g_gxState.texCopyFmt, g_gxState.texCopyDstWidth, g_gxState.texCopyDstHeight,
          g_gxState.logicalViewport, g_gxState.clearColor, g_gxState.clearDepth});
    }
    return;
  }
  flush_batch();
  copy_tex_gl(dest, clear);
}

void evict_texture(uint32_t texObjId) noexcept {
  if (!g_st.initialized) return;
  if (g_st.threaded) {
    auto indexed = g_st.prodTexIds.find(texObjId);
    if (indexed == g_st.prodTexIds.end()) return;
    flush_batch();
    g_gxState.dirty |= DirtyTextures;
    for (const auto& key : indexed->second) {
      auto it = g_st.prodTextures.find(key);
      if (it == g_st.prodTextures.end()) continue;
      bool any = false;
      for (auto& id : it->second.ids) {
        if (id.valid && id.id == texObjId) id.valid = false;
        any |= id.valid;
      }
      it->second.orphan = !any;
    }
    g_st.prodTexIds.erase(indexed);
    for (auto& entry : g_st.prodSlotTex)
      if (entry.valid && entry.texObjId == texObjId) entry.valid = false;
    return;
  }
  g_st.prodSlotTex = {};
  flush_batch();
  g_st.slotTextures = {};
  g_st.lastProg = nullptr;
  invalidate_texture_bindings();
  g_st.accTexEvict++;
  for (auto it = g_st.textures.begin(); it != g_st.textures.end();) {
    if (it->second.texObjId == texObjId) {
      if (it->second.glTex) g_st.gl.DeleteTextures(1, &it->second.glTex);
      g_st.textures.erase(it++);
    } else {
      ++it;
    }
  }
}

static void evict_copy_texture_gl(const void* dest) noexcept {
  g_st.slotTextures = {};
  g_st.lastProg = nullptr;
  invalidate_texture_bindings();
  if (auto it = g_st.copyTargets.find(dest); it != g_st.copyTargets.end()) {
    for (auto& f : it->second.variants) destroy_fbo(f);
    g_st.copyTargets.erase(it);
  }
}

void evict_copy_texture(const void* dest) noexcept {
  if (!g_st.initialized) return;
  g_st.prodSlotTex = {};
  if (g_st.threaded) {
    flush_batch();
    g_gxState.dirty |= DirtyTextures;
    g_st.prodCopyTargets.erase(dest);
    if (g_st.prodFrameActive) {
      auto& slot = g_st.frameSlots[g_st.prodFrameIdx];
      cmd_write(slot, CmdOp::EvictCopyTex);
      cmd_write(slot, dest);
    } else {
      g_st.pendingEvictCopy.push_back(dest);
    }
    return;
  }
  flush_batch();
  evict_copy_texture_gl(dest);
}

void invalidate_textures() noexcept {
  if (!g_st.initialized) return;
  g_st.prodSlotTex = {};
  if (g_st.threaded) {
    flush_batch();
    g_gxState.dirty |= DirtyTextures;
    g_st.prodTextures.clear();
    g_st.prodTexIds.clear();
    if (g_st.prodFrameActive) cmd_write(g_st.frameSlots[g_st.prodFrameIdx], CmdOp::InvalidateTextures);
    else g_st.pendingInvalidateTex = true;
    return;
  }
  flush_batch();
  g_st.slotTextures = {};
  g_st.lastProg = nullptr;
  invalidate_texture_bindings();
  g_st.accTexInv++;
  g_st.frameTexInv++;
  for (auto& [_, t] : g_st.textures) {
    if (t.glTex) g_st.gl.DeleteTextures(1, &t.glTex);
  }
  g_st.textures.clear();
}

bool is_offscreen() noexcept {
  if (g_st.threaded) return g_st.prodInOffscreen;
  return g_st.initialized && g_st.inOffscreen;
}

void get_render_target_size(uint32_t& width, uint32_t& height) noexcept {
  if (g_st.threaded) {
    width = g_st.prodInOffscreen ? g_st.prodOffscreenW
        : (g_st.directFb ? g_st.prodWinW : scaled_width(g_st.prodWinW));
    height = g_st.prodInOffscreen ? g_st.prodOffscreenH
        : (g_st.directFb ? g_st.prodWinH : scaled_height(g_st.prodWinH));
    return;
  }
  const auto& tgt = active_target();
  width = tgt.width ? tgt.width : g_st.winWidth;
  height = tgt.height ? tgt.height : g_st.winHeight;
}

static bool reserve_ring(GLenum target, size_t bytes, size_t& offset, size_t& capacity,
                         size_t& slotCapacity, GLuint& buffer, uint8_t*& mapped) noexcept {
  if (offset + bytes <= slotCapacity && (!g_st.persistent || mapped)) return true;
  auto& g = g_st.gl;
  ++g_st.accVboOvfl; ++g_st.frameVboOvfl;
  if (target == kGL_ELEMENT_ARRAY_BUFFER) bind_ibo(buffer);
  capacity = std::max(capacity * 2, bytes);
  offset = 0;
  if (g_st.persistent) {
    if (mapped) g.UnmapBuffer(target);
    g.DeleteBuffers(1, &buffer); g.GenBuffers(1, &buffer); g.BindBuffer(target, buffer);
    if (target == kGL_ELEMENT_ARRAY_BUFFER) g_st.boundIbo = buffer;
    constexpr GLbitfield flags = kGL_MAP_WRITE_BIT | kGL_MAP_PERSISTENT_BIT | kGL_MAP_COHERENT_BIT;
    g.BufferStorageEXT(target, capacity, nullptr, flags);
    mapped = static_cast<uint8_t*>(g.MapBufferRange(target, 0, capacity, flags));
    slotCapacity = capacity;
    return mapped != nullptr;
  }
  g.BufferData(target, capacity, nullptr, kGL_STREAM_DRAW);
  slotCapacity = capacity;
  return true;
}

void flush_batch() noexcept {
  if (!g_st.batchActive) return;
  g_st.batchActive = false;
  const size_t vBytes = g_st.batchVtx.size();
  const size_t idxCount = g_st.batchIdx.size();
  const size_t iBytes = idxCount * sizeof(uint16_t);
  if (vBytes == 0 || idxCount == 0 || !g_st.initialized || !g_st.frameReady) {
    g_st.batchVtx.clear(); g_st.batchIdx.clear(); g_st.batchVtxCount = 0;
    return;
  }
  if (g_st.threaded) {
    auto& slot = g_st.frameSlots[g_st.prodFrameIdx];
    size_t vOff = 0, iOff = 0;
    if (prod_write_stream(slot, g_st.batchVtx.data(), vBytes, g_st.batchIdx.data(), iBytes, vOff, iOff)) {
      CmdDrawPayload d{};
      d.prim = GX_TRIANGLES; d.fmt = g_st.batchFmt; d.vtxCount = g_st.batchVtxCount;
      d.drawIndexCount = static_cast<uint32_t>(idxCount); d.drawArrays = 0; d.isStaticDl = 0;
      d.staging = static_cast<uint8_t>(slot.usedStaging);
      d.vOff = vOff; d.iOff = iOff; d.outStride = g_st.batchOutStride;
      d.outputCount = g_st.batchOutputCount;
      std::memcpy(d.attrs, g_st.batchOutputAttrs.data(), d.outputCount * sizeof(OutputAttr));
      cmd_write(slot, CmdOp::Draw); cmd_write(slot, d);
    }
    g_st.batchVtx.clear(); g_st.batchIdx.clear(); g_st.batchVtxCount = 0;
    return;
  }
  const bool doLog = g_st.logFps;
  const auto t0 = doLog ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
  auto& g = g_st.gl;
  const auto slot = g_st.ringIdx;
  if (!reserve_ring(kGL_ARRAY_BUFFER, vBytes, g_st.vboOffset, g_st.vboCapacity, g_st.ringVboCapacity[slot], g_st.vbos[slot], g_st.ringVboPtr[slot]) ||
      !reserve_ring(kGL_ELEMENT_ARRAY_BUFFER, iBytes, g_st.iboOffset, g_st.iboCapacity, g_st.ringIboCapacity[slot], g_st.ibos[slot], g_st.ringIboPtr[slot])) {
    g_st.batchVtx.clear(); g_st.batchIdx.clear(); g_st.batchVtxCount = 0;
    return;
  }
  const size_t vOff = g_st.vboOffset, iOff = g_st.iboOffset;
  g_st.accVboBytes += vBytes + iBytes;
  if (g_st.persistent) {
    std::memcpy(g_st.ringVboPtr[slot] + vOff, g_st.batchVtx.data(), vBytes);
    std::memcpy(g_st.ringIboPtr[slot] + iOff, g_st.batchIdx.data(), iBytes);
  } else {
    if (void* vp = g.MapBufferRange(kGL_ARRAY_BUFFER, vOff, vBytes, kGL_MAP_WRITE_BIT | kGL_MAP_UNSYNCHRONIZED_BIT)) {
      std::memcpy(vp, g_st.batchVtx.data(), vBytes); g.UnmapBuffer(kGL_ARRAY_BUFFER);
    } else g.BufferSubData(kGL_ARRAY_BUFFER, vOff, vBytes, g_st.batchVtx.data());
    bind_ibo(g_st.ibos[slot]);
    if (void* ip = g.MapBufferRange(kGL_ELEMENT_ARRAY_BUFFER, iOff, iBytes, kGL_MAP_WRITE_BIT | kGL_MAP_UNSYNCHRONIZED_BIT)) {
      std::memcpy(ip, g_st.batchIdx.data(), iBytes); g.UnmapBuffer(kGL_ELEMENT_ARRAY_BUFFER);
    } else g.BufferSubData(kGL_ELEMENT_ARRAY_BUFFER, iOff, iBytes, g_st.batchIdx.data());
  }
  const auto tAfterMap = doLog ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
  if (doLog) g_st.accMapMs += std::chrono::duration<double, std::milli>(tAfterMap - t0).count();

  const OutputAttr* drawAttrs = g_st.batchOutputAttrs.data();
  const int drawAttrCount = g_st.batchOutputCount;
  const size_t outStride = g_st.batchOutStride;
  const bool separateFormat = g.VertexAttribFormat && g.VertexAttribBinding && g.BindVertexBuffer;
  const bool formatChanged = g_st.lastOutputCount != drawAttrCount ||
      std::memcmp(g_st.lastOutputAttrs.data(), drawAttrs, drawAttrCount * sizeof(OutputAttr)) != 0;
  if (!separateFormat || formatChanged) {
    for (int loc = 0; loc < drawAttrCount; ++loc) {
      const auto& a = drawAttrs[loc];
      if (loc >= g_st.maxEnabledAttribs) g.EnableVertexAttribArray(static_cast<GLuint>(loc));
      if (separateFormat) {
        g.VertexAttribFormat(loc, a.comps, a.type, a.normalized, static_cast<GLuint>(a.offset));
      } else {
        g.VertexAttribPointer(loc, a.comps, a.type, a.normalized, static_cast<GLsizei>(outStride),
                              reinterpret_cast<const void*>(vOff + a.offset));
      }
    }
    for (int i = drawAttrCount; i < g_st.maxEnabledAttribs; ++i) g.DisableVertexAttribArray(i);
    g_st.maxEnabledAttribs = drawAttrCount;
    if (separateFormat) {
      g_st.lastOutputCount = drawAttrCount;
      std::memcpy(g_st.lastOutputAttrs.data(), drawAttrs, drawAttrCount * sizeof(OutputAttr));
    }
  }
  if (separateFormat) g.BindVertexBuffer(0, g_st.vbos[slot], static_cast<GLintptr>(vOff), static_cast<GLsizei>(outStride));
  bind_ibo(g_st.ibos[slot]);
  g.DrawElements(kGL_TRIANGLES, static_cast<GLsizei>(idxCount), kGL_UNSIGNED_SHORT, reinterpret_cast<const void*>(iOff));
  g_st.vboOffset = vOff + ((vBytes + 15u) & ~size_t(15u));
  g_st.iboOffset = iOff + ((iBytes + 15u) & ~size_t(15u));
  g_st.drawCount++;
  g_st.batchVtx.clear(); g_st.batchIdx.clear(); g_st.batchVtxCount = 0;
  if (doLog) {
    const auto tEnd = std::chrono::steady_clock::now();
    g_st.accGlDrwMs += std::chrono::duration<double, std::milli>(tEnd - tAfterMap).count();
    g_st.frameDrawMs += std::chrono::duration<double, std::milli>(tEnd - t0).count();
  }
}

static bool exec_prepare_draw_state(GXVtxFmt fmt, uint8_t dirty,
                                    const ResolvedTexBinding* workerTexBindings,
                                    const std::vector<uint8_t>* tlutBytes) noexcept {
  auto& gx = exec_gx();
  auto& g = g_st.gl;
  const auto& vfmt = gx.vtxFmts[fmt];
  const auto hasAttr = [&](GXAttr a) { return gx.vtxDesc[a] != GX_NONE; };
  const bool hasPnMtx = hasAttr(GX_VA_PNMTXIDX), hasNrm = hasAttr(GX_VA_NRM);
  const bool hasClr0 = hasAttr(GX_VA_CLR0), hasClr1 = hasAttr(GX_VA_CLR1);
  const uint8_t posComps = vfmt.attrs[GX_VA_POS].cnt == GX_POS_XY ? 2 : 3;
  std::array<bool, 8> hasTex{};
  std::array<uint8_t, 8> texComps{};
  for (int t = 0; t < 8; ++t) {
    const auto a = static_cast<GXAttr>(GX_VA_TEX0 + t);
    hasTex[t] = hasAttr(a);
    if (hasTex[t]) texComps[t] = vfmt.attrs[a].cnt == GX_TEX_S ? 1 : 2;
  }
  const bool cleanAll = dirty == 0 && fmt == g_st.lastDrawFmt && g_st.lastProg != nullptr;
  const bool cleanPipe = (dirty & DirtyPipeline) == 0 && fmt == g_st.lastDrawFmt && g_st.lastProg != nullptr;
  if (!cleanAll) {
  const uint8_t texGenCount = std::min<uint8_t>(gx.numTexGens, 8);
  bool anyPostMtx = g_st.lastAnyPostMtx;
  CachedProgram* prevProg = g_st.lastProg;
  CachedProgram* program = cleanPipe ? prevProg : nullptr;
  if (!program) {
  g_st.lastProg = nullptr;
  uint8_t keyBuf[2048];
  size_t keyLen = 0;
  const auto addKey = [&](const auto& value) {
    static_assert(std::is_trivially_copyable_v<std::decay_t<decltype(value)>>);
    std::memcpy(keyBuf + keyLen, &value, sizeof(value));
    keyLen += sizeof(value);
  };
  addKey(posComps); addKey(hasNrm); addKey(hasClr0); addKey(hasClr1); addKey(hasPnMtx);
  addKey(gx.numChans);
  for (int i = 0; i < 4; ++i) {
    const auto& c = gx.colorChannelConfig[i];
    addKey(c.lightingEnabled); addKey(c.matSrc); addKey(c.ambSrc); addKey(c.diffFn); addKey(c.attnFn);
    const auto mask = gx.colorChannelState[i].lightMask.to_ulong();
    addKey(mask);
  }
  for (int i = 0; i < 8; ++i) { addKey(hasTex[i]); addKey(texComps[i]); }
  addKey(texGenCount);
  anyPostMtx = false;
  for (uint8_t i = 0; i < texGenCount; ++i) {
    const auto& t = gx.tcgs[i];
    addKey(t.type); addKey(t.src); addKey(t.mtx); addKey(t.postMtx); addKey(t.normalize);
    anyPostMtx |= t.postMtx != GX_PTIDENTITY && t.postMtx >= GX_PTTEXMTX0 && t.postMtx <= GX_PTTEXMTX19;
  }
  const uint8_t nTev = std::clamp<uint8_t>(gx.numTevStages, 1, 16);
  addKey(nTev);
  for (uint8_t i = 0; i < nTev; ++i) {
    const auto& t = gx.tevStages[i];
    addKey(t.colorPass); addKey(t.alphaPass); addKey(t.colorOp); addKey(t.alphaOp);
    addKey(t.kcSel); addKey(t.kaSel); addKey(t.tevSwapRas); addKey(t.tevSwapTex);
    addKey(t.channelId); addKey(t.texMapId); addKey(t.texCoordId);
  }
  addKey(gx.tevSwapTable); addKey(gx.fog.type);
  const auto& alpha = gx.alphaCompare;
  const bool alphaEnabled = !(alpha.comp0 == GX_ALWAYS && alpha.comp1 == GX_ALWAYS &&
                              (alpha.op == GX_AOP_AND || alpha.op == GX_AOP_OR));
  addKey(alphaEnabled);
  if (alphaEnabled) { addKey(gx.alphaCompare.comp0); addKey(gx.alphaCompare.comp1); addKey(gx.alphaCompare.op); }
  const uint64_t key = XXH64(keyBuf, keyLen, 0);
  if (auto it = g_st.programs.find(key); it != g_st.programs.end()) {
    program = &it->second;
  } else {
    ::gx::vtx::VertexFormat gxFmt{};
    gxFmt.descriptors[static_cast<size_t>(::gx::vtx::Attribute::Position)] = ::gx::vtx::Descriptor::Direct;
    gxFmt.position = {::gx::vtx::ComponentType::F32, posComps, 0};
    if (hasNrm) { gxFmt.descriptors[static_cast<size_t>(::gx::vtx::Attribute::Normal)] = ::gx::vtx::Descriptor::Direct; gxFmt.normal = {::gx::vtx::ComponentType::F32, 3, 0}; }
    if (hasClr0) { gxFmt.descriptors[static_cast<size_t>(::gx::vtx::Attribute::Color0)] = ::gx::vtx::Descriptor::Direct; gxFmt.color0 = {::gx::vtx::ComponentType::RGBA8, 1, 0}; }
    if (hasClr1) { gxFmt.descriptors[static_cast<size_t>(::gx::vtx::Attribute::Color1)] = ::gx::vtx::Descriptor::Direct; gxFmt.color1 = {::gx::vtx::ComponentType::RGBA8, 1, 0}; }
    for (int i = 0; i < 8; ++i) if (hasTex[i]) {
      gxFmt.descriptors[static_cast<size_t>(::gx::vtx::Attribute::Tex0) + i] = ::gx::vtx::Descriptor::Direct;
      gxFmt.texcoords[i] = {::gx::vtx::ComponentType::F32, texComps[i], 0};
    }
    if (hasPnMtx) gxFmt.descriptors[static_cast<size_t>(::gx::vtx::Attribute::PositionMatrixIndex)] = ::gx::vtx::Descriptor::Direct;

  // 4. Build gx::vtx::XFState
  ::gx::vtx::XFState xf{};
  xf.skinningEnabled = hasPnMtx;
  xf.fragmentProjective = true;
  xf.usePerCoordPostMtx = true;
  xf.texgen.count = std::min<uint8_t>(gx.numTexGens, 8);
  for (uint8_t i = 0; i < xf.texgen.count; ++i) {
    const auto& tcg = gx.tcgs[i];
    auto& e = xf.texgen.entries[i];
    switch (tcg.src) {
    case GX_TG_POS: e.source = ::gx::vtx::TexGenSource::Position; break;
    case GX_TG_NRM: e.source = ::gx::vtx::TexGenSource::Normal; break;
    case GX_TG_COLOR0: e.source = ::gx::vtx::TexGenSource::Color0; break;
    case GX_TG_COLOR1: e.source = ::gx::vtx::TexGenSource::Color1; break;
    default:
      if (tcg.src >= GX_TG_TEX0 && tcg.src <= GX_TG_TEX7) {
        const int ti = tcg.src - GX_TG_TEX0;
        if (hasTex[ti]) {
          e.source = static_cast<::gx::vtx::TexGenSource>(static_cast<int>(::gx::vtx::TexGenSource::TexCoord0) + ti);
        } else {
          e.source = ::gx::vtx::TexGenSource::Position;
        }
      } else {
        e.source = ::gx::vtx::TexGenSource::Position;
      }
      break;
    }
    if (tcg.mtx == GX_IDENTITY) {
      e.matrix = ::gx::vtx::TexGenMatrix::Identity;
    } else if (tcg.type == GX_TG_MTX3x4) {
      e.matrix = ::gx::vtx::TexGenMatrix::MTX3x4;
    } else {
      e.matrix = ::gx::vtx::TexGenMatrix::MTX2x4;
    }
    xf.postMtxInfo[i].normalize = tcg.normalize;
    if (tcg.postMtx != GX_PTIDENTITY && tcg.postMtx >= GX_PTTEXMTX0 && tcg.postMtx <= GX_PTTEXMTX19) {
      anyPostMtx = true;
      xf.postMtxInfo[i].enabled = true;
      xf.postMtxInfo[i].index = static_cast<uint8_t>(tcg.postMtx - GX_PTTEXMTX0);
    }
  }
  xf.dualColor.enabled = anyPostMtx;

  xf.lighting.useUniforms = true;
  xf.lighting.useChannelMatSrc = true;
  xf.lighting.lightCount = 8;
  for (int i = 0; i < 4; ++i) {
    const auto& c = gx.colorChannelConfig[i];
    auto& dst = (i & 1) ? xf.lighting.color1 : xf.lighting.color0;
    const auto ambient = c.ambSrc == GX_SRC_VTX ? ::gx::vtx::AmbientSelect::Vertex : ::gx::vtx::AmbientSelect::Register;
    const auto diffuse = c.diffFn == GX_DF_NONE ? ::gx::vtx::DiffuseSelect::None :
                         c.diffFn == GX_DF_SIGN ? ::gx::vtx::DiffuseSelect::Sign : ::gx::vtx::DiffuseSelect::Clamp;
    const auto attenuation = c.attnFn == GX_AF_SPEC ? ::gx::vtx::AttenuationSelect::Spec :
                             c.attnFn == GX_AF_SPOT ? ::gx::vtx::AttenuationSelect::Spot : ::gx::vtx::AttenuationSelect::None;
    const auto mask = static_cast<uint8_t>(gx.colorChannelState[i].lightMask.to_ulong());
    if (i < 2) {
      dst.colorEnabled = c.lightingEnabled; dst.colorMaterialFromVertex = c.matSrc == GX_SRC_VTX;
      dst.colorAmbient = ambient; dst.colorLightMask = mask; dst.colorDiffuse = diffuse; dst.colorAttenuation = attenuation;
    } else {
      dst.alphaEnabled = c.lightingEnabled; dst.alphaMaterialFromVertex = c.matSrc == GX_SRC_VTX;
      dst.alphaAmbient = ambient; dst.alphaLightMask = mask; dst.alphaDiffuse = diffuse; dst.alphaAttenuation = attenuation;
    }
  }

  // 5. Build gx::TevState
  ::gx::TevState tev{};
  tev.texCoordCount = xf.texgen.count;
  for (uint8_t i = 0; i < xf.texgen.count; ++i) {
    const auto& tcg = gx.tcgs[i];
    if (tcg.mtx != GX_IDENTITY && tcg.type == GX_TG_MTX3x4)
      tev.texCoordProjMask |= static_cast<uint8_t>(1u << i);
  }
  tev.stages.resize(nTev);
  for (uint8_t i = 0; i < nTev; ++i) {
    const auto& src = gx.tevStages[i];
    auto& dst = tev.stages[i];
    dst.color.input = {map_color_arg(src.colorPass.a), map_color_arg(src.colorPass.b),
                       map_color_arg(src.colorPass.c), map_color_arg(src.colorPass.d)};
    dst.color.op = map_op(src.colorOp.op);
    dst.color.bias = map_bias(src.colorOp.bias);
    dst.color.scale = map_scale(src.colorOp.scale);
    dst.color.clamp = src.colorOp.clamp;
    dst.color.dest = map_reg(src.colorOp.outReg);

    dst.alpha.input = {map_alpha_arg(src.alphaPass.a), map_alpha_arg(src.alphaPass.b),
                       map_alpha_arg(src.alphaPass.c), map_alpha_arg(src.alphaPass.d)};
    dst.alpha.op = map_op(src.alphaOp.op);
    dst.alpha.bias = map_bias(src.alphaOp.bias);
    dst.alpha.scale = map_scale(src.alphaOp.scale);
    dst.alpha.clamp = src.alphaOp.clamp;
    dst.alpha.dest = map_reg(src.alphaOp.outReg);

    dst.konstColor = static_cast<uint8_t>(src.kcSel);
    dst.konstAlpha = static_cast<uint8_t>(src.kaSel);
    dst.rasSwap = static_cast<uint8_t>(src.tevSwapRas) & 3u;
    dst.texSwap = static_cast<uint8_t>(src.tevSwapTex) & 3u;
    dst.raster = map_raster(src.channelId);
    dst.texMap = (src.texMapId >= GX_TEXMAP0 && src.texMapId < GX_MAX_TEXMAP) ? static_cast<int>(src.texMapId) : -1;
    dst.texCoord = (src.texCoordId < GX_MAX_TEXCOORD) ? static_cast<uint8_t>(src.texCoordId) : 0;
  }
  for (int i = 0; i < 4; ++i) {
    const auto& sw = gx.tevSwapTable[i];
    tev.swaps[i] = {map_chan(sw.red), map_chan(sw.green), map_chan(sw.blue), map_chan(sw.alpha)};
  }
  tev.fog = map_fog(gx.fog.type);
  tev.fogOrthographic = (gx.fog.type & 0x08) != 0;
  tev.fogRange = false; // keep prototype fog simple first
  if (alphaEnabled) {
    tev.alphaCompare = {map_compare(gx.alphaCompare.comp0), map_compare(gx.alphaCompare.comp1)};
    tev.alphaLogic = map_alpha_op(gx.alphaCompare.op);
  }

  // 6. Get or compile GLES 3.2 program
  program = &get_or_compile_program(key, gxFmt, xf, tev);
  }
  }
  auto& prog = *program;
  if (prog.failed || prog.program == 0) return false;

  const bool sameProg = prevProg != nullptr && program == prevProg && g_st.boundProgram == prog.program;
  const bool needUniforms = !sameProg || (dirty & DirtyUniform) != 0;
  const bool needMatrices = needUniforms || (dirty & DirtyImmediates) != 0;
  const bool needTextures = !sameProg || (dirty & DirtyTextures) != 0;
  const bool needPipeState = !sameProg || (dirty & DirtyPipeline) != 0;

  const auto& tgt = active_target();
  if (g_st.boundFbo != tgt.fbo) { g.BindFramebuffer(kGL_FRAMEBUFFER, tgt.fbo); g_st.boundFbo = tgt.fbo; }
  if (g_st.boundProgram != prog.program) {
    g.UseProgram(prog.program);
    g_st.boundProgram = prog.program;
  }

  // 7. Upload uniforms
  if (needMatrices) {
  float glProj[16];
  build_gl_proj(glProj);
  if (hasPnMtx) {
    transpose_matrices(glProj, 4);
    if (prog.u_mvp >= 0 && prog.mvp.changed(glProj)) g.UniformMatrix4fv(prog.u_mvp, 1, kGL_FALSE, glProj);
    if (prog.u_posPalette >= 0) {
      std::array<float, 16 * 10> pal{};
      for (int i = 0; i < 10; ++i) mat3x4_to_mat4(gx.pnMtx[i].pos, pal.data() + i * 16);
      transpose_matrices(pal.data(), 4, 10);
      if (prog.posPalette.changed(pal.data())) g.UniformMatrix4fv(prog.u_posPalette, 10, kGL_FALSE, pal.data());
    }
    if (prog.u_nrmPalette >= 0) {
      std::array<float, 9 * 10> npal{};
      for (int i = 0; i < 10; ++i) mat3x4_to_mat3(gx.pnMtx[i].nrm, npal.data() + i * 9);
      transpose_matrices(npal.data(), 3, 10);
      if (prog.nrmPalette.changed(npal.data())) g.UniformMatrix3fv(prog.u_nrmPalette, 10, kGL_FALSE, npal.data());
    }
  } else {
    const uint32_t cur = std::min<uint32_t>(gx.currentPnMtx, 9);
    float mv[16], mvp[16];
    mat3x4_to_mat4(gx.pnMtx[cur].pos, mv);
    if (prog.u_modelView >= 0) {
      float mvT[16];
      std::memcpy(mvT, mv, sizeof(mvT));
      transpose_matrices(mvT, 4);
      if (prog.modelView.changed(mvT)) g.UniformMatrix4fv(prog.u_modelView, 1, kGL_FALSE, mvT);
    }
    mat4_mul(glProj, mv, mvp);
    transpose_matrices(mvp, 4);
    if (prog.u_mvp >= 0 && prog.mvp.changed(mvp)) g.UniformMatrix4fv(prog.u_mvp, 1, kGL_FALSE, mvp);
    if (prog.u_nrmMtx >= 0) {
      float nm[9];
      mat3x4_to_mat3(gx.pnMtx[cur].nrm, nm);
      transpose_matrices(nm, 3);
      if (prog.nrmMtx.changed(nm)) g.UniformMatrix3fv(prog.u_nrmMtx, 1, kGL_FALSE, nm);
    }
  }
  } // needMatrices

  if (needUniforms) {
  const auto fastRound255 = [](float v) noexcept -> GLint {
    const float s = v * 255.0f;
    return static_cast<GLint>(s >= 0.0f ? s + 0.5f : s - 0.5f);
  };
  if (prog.u_texRows >= 0 && texGenCount > 0) {
    std::array<float, 24 * 4> rows{};
    for (uint8_t i = 0; i < texGenCount; ++i) {
      const auto& tcg = gx.tcgs[i];
      if (tcg.mtx >= GX_TEXMTX0 && tcg.mtx <= GX_TEXMTX9) {
        const auto* mf = reinterpret_cast<const float*>(&gx.texMtxs[(tcg.mtx - GX_TEXMTX0) / 3]);
        for (int k = 0; k < 12; ++k) rows[i * 12 + k] = mf[k];
      } else if (static_cast<uint32_t>(tcg.mtx) >= GX_PNMTX0 && static_cast<uint32_t>(tcg.mtx) <= GX_PNMTX9) {
        const auto* mf = reinterpret_cast<const float*>(&gx.pnMtx[(static_cast<uint32_t>(tcg.mtx) - GX_PNMTX0) / 3].pos);
        for (int k = 0; k < 12; ++k) rows[i * 12 + k] = mf[k];
      } else {
        rows[(i * 3 + 0) * 4 + 0] = 1.f;
        rows[(i * 3 + 1) * 4 + 1] = 1.f;
        rows[(i * 3 + 2) * 4 + 2] = 1.f;
      }
    }
    if (prog.texRows.changed(rows.data())) g.Uniform4fv(prog.u_texRows, 24, rows.data());
  }

  if (prog.u_postMatrix >= 0 && anyPostMtx) {
    std::array<float, 64 * 4> pm{};
    for (int i = 0; i < 20 && i * 3 + 2 < 64; ++i) {
      const auto* mf = reinterpret_cast<const float*>(&gx.ptTexMtxs[i]);
      for (int k = 0; k < 12; ++k) pm[i * 12 + k] = mf[k];
    }
    if (prog.postMatrix.changed(pm.data())) g.Uniform4fv(prog.u_postMatrix, 64, pm.data());
  }

  if (prog.u_matColor >= 0) {
    const float mc[8] = {
        gx.colorChannelState[0].matColor.x(), gx.colorChannelState[0].matColor.y(),
        gx.colorChannelState[0].matColor.z(), gx.colorChannelState[2].matColor.w(),
        gx.colorChannelState[1].matColor.x(), gx.colorChannelState[1].matColor.y(),
        gx.colorChannelState[1].matColor.z(), gx.colorChannelState[3].matColor.w(),
    };
    if (prog.matColor.changed(mc)) g.Uniform4fv(prog.u_matColor, 2, mc);
  }
  if (prog.u_ambColor >= 0) {
    const auto& a = gx.colorChannelState;
    const float colors[8] = {a[0].ambColor.x(), a[0].ambColor.y(), a[0].ambColor.z(), a[2].ambColor.w(),
                             a[1].ambColor.x(), a[1].ambColor.y(), a[1].ambColor.z(), a[3].ambColor.w()};
    if (prog.ambColor.changed(colors)) g.Uniform4fv(prog.u_ambColor, 2, colors);
  }
  if (prog.u_lightPos >= 0 || prog.u_lightDir >= 0 || prog.u_lightColor >= 0 ||
      prog.u_lightCosAtt >= 0 || prog.u_lightDistAtt >= 0) {
    float pos[24], dir[24], color[32], cosAtt[24], distAtt[24];
    for (int i = 0; i < 8; ++i) {
      const auto& light = gx.lights[i];
      for (int j = 0; j < 3; ++j) {
        pos[i * 3 + j] = light.pos[j]; dir[i * 3 + j] = light.dir[j];
        cosAtt[i * 3 + j] = light.cosAtt[j]; distAtt[i * 3 + j] = light.distAtt[j];
      }
      for (int j = 0; j < 4; ++j) color[i * 4 + j] = light.color[j];
    }
    if (prog.u_lightPos >= 0 && prog.lightPos.changed(pos)) g.Uniform3fv(prog.u_lightPos, 8, pos);
    if (prog.u_lightDir >= 0 && prog.lightDir.changed(dir)) g.Uniform3fv(prog.u_lightDir, 8, dir);
    if (prog.u_lightColor >= 0 && prog.lightColor.changed(color)) g.Uniform4fv(prog.u_lightColor, 8, color);
    if (prog.u_lightCosAtt >= 0 && prog.lightCosAtt.changed(cosAtt)) g.Uniform3fv(prog.u_lightCosAtt, 8, cosAtt);
    if (prog.u_lightDistAtt >= 0 && prog.lightDistAtt.changed(distAtt)) g.Uniform3fv(prog.u_lightDistAtt, 8, distAtt);
  }
  if (prog.u_tevReg >= 0) {
    GLint regs[16];
    for (int i = 0; i < 4; ++i) {
      const auto& c = gx.colorRegs[i];
      regs[i * 4 + 0] = fastRound255(c.x());
      regs[i * 4 + 1] = fastRound255(c.y());
      regs[i * 4 + 2] = fastRound255(c.z());
      regs[i * 4 + 3] = fastRound255(c.w());
    }
    if (prog.tevReg.changed(regs)) g.Uniform4iv(prog.u_tevReg, 4, regs);
  }
  if (prog.u_konst >= 0) {
    GLint ks[16];
    for (int i = 0; i < 4; ++i) {
      const auto& c = gx.kcolors[i];
      ks[i * 4 + 0] = fastRound255(c.x());
      ks[i * 4 + 1] = fastRound255(c.y());
      ks[i * 4 + 2] = fastRound255(c.z());
      ks[i * 4 + 3] = fastRound255(c.w());
    }
    if (prog.konst.changed(ks)) g.Uniform4iv(prog.u_konst, 4, ks);
  }
  if (prog.u_fogParams >= 0 && map_fog(gx.fog.type) != ::gx::FogType::None) {
    const float fog[3] = {gx.fog.a, gx.fog.b, gx.fog.c};
    if (prog.fogParams.changed(fog)) g.Uniform3f(prog.u_fogParams, fog[0], fog[1], fog[2]);
  }
  if (prog.u_fogColor >= 0 && map_fog(gx.fog.type) != ::gx::FogType::None) {
    const auto& fc = gx.fog.color;
    const GLint color[3] = {fastRound255(fc.x()), fastRound255(fc.y()), fastRound255(fc.z())};
    if (prog.fogColor.changed(color)) g.Uniform3i(prog.u_fogColor, color[0], color[1], color[2]);
  }
  } // needUniforms
  if (prog.u_alphaRef >= 0 && (needUniforms || needPipeState)) {
    const GLint refs[2] = {static_cast<GLint>(gx.alphaCompare.ref0), static_cast<GLint>(gx.alphaCompare.ref1)};
    if (prog.alphaRef.changed(refs)) g.Uniform2i(prog.u_alphaRef, refs[0], refs[1]);
  }

  // Bind textures
  if (needTextures) {
    for (int i = 0; i < 8; ++i) {
      if (prog.u_tex[i] >= 0) {
        const GLuint tex = workerTexBindings
            ? resolve_texture_worker(static_cast<GXTexMapID>(i), workerTexBindings[i], *tlutBytes)
            : resolve_texture(static_cast<GXTexMapID>(i));
        bind_texture(i, tex);
      }
    }
  }

  if (g_st.boundProgram != prog.program) { g.UseProgram(prog.program); g_st.boundProgram = prog.program; }

  // 8. Apply fixed-function GLES state
  if (needUniforms || !g_st.hasVp || !g_st.hasScissor || g_st.curScissorEnabled != 1) {
  const auto& vp = gx.renderViewport;
  const GLint vpY = static_cast<GLint>(tgt.height) - static_cast<GLint>(std::round(vp.top + vp.height));
  const std::array<GLint, 4> viewport{static_cast<GLint>(std::round(vp.left)), vpY,
      std::max<GLsizei>(1, static_cast<GLsizei>(std::round(vp.width))),
      std::max<GLsizei>(1, static_cast<GLsizei>(std::round(vp.height)))};
  if (!g_st.hasVp || g_st.curVp != viewport) {
    g.Viewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    g_st.curVp = viewport; g_st.hasVp = true;
  }
  const std::array<GLfloat, 2> depthRange{std::clamp(vp.znear, 0.f, 1.f), std::clamp(vp.zfar, 0.f, 1.f)};
  if (!g_st.hasDepthRange || std::memcmp(g_st.curDepthRange.data(), depthRange.data(), sizeof(depthRange)) != 0) {
    g.DepthRangef(depthRange[0], depthRange[1]);
    g_st.curDepthRange = depthRange; g_st.hasDepthRange = true;
  }

  const auto& sc = gx.renderScissor;
  if (g_st.curScissorEnabled != 1) { g.Enable(kGL_SCISSOR_TEST); g_st.curScissorEnabled = 1; }
  const GLint scY = static_cast<GLint>(tgt.height) - (sc.y + sc.height);
  const std::array<GLint, 4> scissor{sc.x, scY, std::max<GLsizei>(0, sc.width), std::max<GLsizei>(0, sc.height)};
  if (!g_st.hasScissor || g_st.curScissor != scissor) {
    g.Scissor(scissor[0], scissor[1], scissor[2], scissor[3]);
    g_st.curScissor = scissor; g_st.hasScissor = true;
  }
  }

  if (needPipeState || g_st.curColorMask < 0 || g_st.curBlendMode < 0) {
  const int colorMask = (gx.colorUpdate ? 1 : 0) | (gx.alphaUpdate ? 2 : 0);
  if (g_st.curColorMask != colorMask) {
    g.ColorMask(colorMask & 1, colorMask & 1, colorMask & 1, (colorMask & 2) != 0);
    g_st.curColorMask = colorMask;
  }
  const int depthTest = gx.depthCompare ? 1 : 0;
  if (g_st.curDepthTest != depthTest) {
    if (depthTest) g.Enable(kGL_DEPTH_TEST); else g.Disable(kGL_DEPTH_TEST);
    g_st.curDepthTest = depthTest;
  }
  const int depthFunc = static_cast<int>(map_gl_compare(gx.depthFunc));
  if (depthTest && g_st.curDepthFunc != depthFunc) { g.DepthFunc(depthFunc); g_st.curDepthFunc = depthFunc; }
  const int depthMask = depthTest && gx.depthUpdate;
  if (g_st.curDepthMask != depthMask) { g.DepthMask(depthMask); g_st.curDepthMask = depthMask; }

  const int blendMode = static_cast<int>(gx.blendMode);
  if (g_st.curBlendMode != blendMode) {
    if (gx.blendMode == GX_BM_BLEND || gx.blendMode == GX_BM_SUBTRACT) {
      g.Enable(kGL_BLEND);
      g.BlendEquation(gx.blendMode == GX_BM_BLEND ? kGL_FUNC_ADD : kGL_FUNC_REVERSE_SUBTRACT);
    } else g.Disable(kGL_BLEND);
    g_st.curBlendMode = blendMode;
  }
  if (gx.blendMode == GX_BM_BLEND || gx.blendMode == GX_BM_SUBTRACT) {
    const int src = gx.blendMode == GX_BM_BLEND ? map_gl_blend_src(gx.blendFacSrc) : kGL_ONE;
    const int dst = gx.blendMode == GX_BM_BLEND ? map_gl_blend_dst(gx.blendFacDst) : kGL_ONE;
    if (src != g_st.curBlendSrc || dst != g_st.curBlendDst) {
      g.BlendFunc(src, dst); g_st.curBlendSrc = src; g_st.curBlendDst = dst;
    }
  }
  const int cull = static_cast<int>(gx.cullMode);
  if (g_st.curCullMode != cull) {
    g.FrontFace(kGL_CW);
    if (gx.cullMode == GX_CULL_NONE) g.Disable(kGL_CULL_FACE);
    else {
      g.Enable(kGL_CULL_FACE);
      g.CullFace(gx.cullMode == GX_CULL_FRONT ? kGL_FRONT :
                 gx.cullMode == GX_CULL_BACK ? kGL_BACK : kGL_FRONT_AND_BACK);
    }
    g_st.curCullMode = cull;
  }
  } // needPipeState
  g_st.lastProg = program;
  g_st.lastDrawFmt = fmt;
  g_st.lastAnyPostMtx = anyPostMtx;
  gx.dirty = 0;
  } // !cleanAll

  return true;
}

static void exec_draw_gl(GXPrimitive prim, GXVtxFmt fmt, uint32_t vtxCount, uint32_t drawIndexCount,
                         bool drawArrays, bool isStaticDl, bool staging, size_t vOff, size_t iOff, size_t outStride,
                         const OutputAttr* drawAttrs, int drawAttrCount, uint8_t dirty, uint32_t ringSlot) noexcept {
  auto& g = g_st.gl;
  (void)fmt; (void)dirty;
  const GLuint frameVbo = (staging && g_st.ringPersistent) ? g_st.stagingVbo : g_st.vbos[ringSlot];
  const GLuint drawVbo = isStaticDl ? g_st.staticDlVbo : frameVbo;
  const size_t drawVOff = vOff;
  const bool separateFormat = g.VertexAttribFormat && g.VertexAttribBinding && g.BindVertexBuffer;
  const bool formatChanged = g_st.lastOutputCount != drawAttrCount ||
      std::memcmp(g_st.lastOutputAttrs.data(), drawAttrs, drawAttrCount * sizeof(OutputAttr)) != 0;
  if (!separateFormat && (g_st.threaded || isStaticDl)) g.BindBuffer(kGL_ARRAY_BUFFER, drawVbo);
  if (!separateFormat || formatChanged) {
    for (int loc = 0; loc < drawAttrCount; ++loc) {
      const auto& a = drawAttrs[loc];
      if (loc >= g_st.maxEnabledAttribs) g.EnableVertexAttribArray(static_cast<GLuint>(loc));
      if (separateFormat) {
        g.VertexAttribFormat(loc, a.comps, a.type, a.normalized, static_cast<GLuint>(a.offset));
      } else {
        g.VertexAttribPointer(loc, a.comps, a.type, a.normalized, static_cast<GLsizei>(outStride),
                              reinterpret_cast<const void*>(drawVOff + a.offset));
      }
    }
    for (int i = drawAttrCount; i < g_st.maxEnabledAttribs; ++i) g.DisableVertexAttribArray(i);
    g_st.maxEnabledAttribs = drawAttrCount;
    if (separateFormat) {
      g_st.lastOutputCount = drawAttrCount;
      std::memcpy(g_st.lastOutputAttrs.data(), drawAttrs, drawAttrCount * sizeof(OutputAttr));
    }
  }
  if (separateFormat) g.BindVertexBuffer(0, drawVbo, static_cast<GLintptr>(drawVOff), static_cast<GLsizei>(outStride));

  if (isStaticDl) {
    bind_ibo(g_st.staticDlIbo);
    g.DrawElements(kGL_TRIANGLES, drawIndexCount, kGL_UNSIGNED_SHORT,
                   reinterpret_cast<const void*>(iOff));
    if (!separateFormat) g.BindBuffer(kGL_ARRAY_BUFFER, frameVbo);
  } else {
    const GLenum glMode = prim == GX_LINES ? kGL_LINES : prim == GX_LINESTRIP ? kGL_LINE_STRIP :
                          prim == GX_POINTS ? kGL_POINTS :
                          drawArrays && prim == GX_TRIANGLESTRIP ? 0x0005 :
                          drawArrays && prim == GX_TRIANGLEFAN ? 0x0006 : kGL_TRIANGLES;
    if (drawArrays) g.DrawArrays(glMode, 0, vtxCount);
    else { bind_ibo((staging && g_st.ringPersistent) ? g_st.stagingIbo : g_st.ibos[ringSlot]); g.DrawElements(glMode, static_cast<GLsizei>(drawIndexCount), kGL_UNSIGNED_SHORT,
                        reinterpret_cast<const void*>(iOff)); }
  }
}

static void draw_prim_core(GXPrimitive prim, GXVtxFmt fmt, uint16_t vtxCount, const uint8_t* vtxData, uint32_t vtxBytes,
                           const uint8_t* indices, uint32_t indexCount, const CachedDisplayList* staticDl) noexcept {
  if (!g_st.initialized || !g_st.frameReady) return;
  if (!staticDl && (vtxCount == 0 || !vtxData || vtxBytes == 0 || (indices && indexCount == 0))) return;
  const bool doLog = g_st.logFps;
  const auto drawT0 = doLog ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
  struct DrawTimer {
    std::chrono::steady_clock::time_point t0;
    bool enabled;
    ~DrawTimer() {
      if (enabled && !g_st.threaded) g_st.frameDrawMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    }
  } drawTimer{drawT0, doLog};

  const auto& vfmt = g_gxState.vtxFmts[fmt];

  // 1. Build unpacked direct VertexFormat for gx-gles
  const auto hasAttr = [&](GXAttr a) { return g_gxState.vtxDesc[a] != GX_NONE; };
  const bool hasPnMtx = hasAttr(GX_VA_PNMTXIDX);
  const bool hasPos = hasAttr(GX_VA_POS);
  const bool hasNrm = hasAttr(GX_VA_NRM);
  const bool hasClr0 = hasAttr(GX_VA_CLR0);
  const bool hasClr1 = hasAttr(GX_VA_CLR1);
  if (!hasPos) return;

  const uint8_t posComps = (vfmt.attrs[GX_VA_POS].cnt == GX_POS_XY) ? 2 : 3;
  std::array<bool, 8> hasTex{};
  std::array<uint8_t, 8> texComps{};
  for (int t = 0; t < 8; ++t) {
    const auto ga = static_cast<GXAttr>(GX_VA_TEX0 + t);
    hasTex[t] = hasAttr(ga);
    if (hasTex[t]) texComps[t] = (vfmt.attrs[ga].cnt == GX_TEX_S) ? 1 : 2;
  }

  // Match the direct attributes emitted by vtx_layout, with a four-byte aligned stride.
  std::array<OutputAttr, 16> outputAttrs{};
  std::array<size_t, 21> outOff{};
  size_t cursor = 0;
  int outputCount = 0;
  const auto addOutput = [&](::gx::vtx::Attribute attr, GLint comps, GLenum type, GLboolean normalized) {
    if (type == kGL_FLOAT || normalized) cursor = (cursor + 3u) & ~size_t(3u);
    outOff[static_cast<size_t>(attr)] = cursor;
    outputAttrs[outputCount++] = {comps, type, normalized, cursor};
    cursor += static_cast<size_t>(comps) * (type == kGL_FLOAT ? sizeof(float) : 1u);
  };
  addOutput(::gx::vtx::Attribute::Position, posComps, kGL_FLOAT, kGL_FALSE);
  if (hasNrm) addOutput(::gx::vtx::Attribute::Normal, 3, kGL_FLOAT, kGL_FALSE);
  if (hasClr0) addOutput(::gx::vtx::Attribute::Color0, 4, kGL_UNSIGNED_BYTE, kGL_TRUE);
  if (hasClr1) addOutput(::gx::vtx::Attribute::Color1, 4, kGL_UNSIGNED_BYTE, kGL_TRUE);
  for (int t = 0; t < 8; ++t) {
    if (hasTex[t]) addOutput(static_cast<::gx::vtx::Attribute>(static_cast<int>(::gx::vtx::Attribute::Tex0) + t),
                             texComps[t], kGL_FLOAT, kGL_FALSE);
  }
  if (hasPnMtx) addOutput(::gx::vtx::Attribute::PositionMatrixIndex, 1, kGL_UNSIGNED_BYTE, kGL_FALSE);
  const size_t outStride = staticDl ? staticDl->outStride : ((cursor + 3u) & ~size_t(3u));
  const bool isTriPrim = !staticDl && vtxCount <= 512u &&
                         (prim == GX_TRIANGLES || prim == GX_TRIANGLESTRIP ||
                          prim == GX_TRIANGLEFAN || prim == GX_QUADS);
  uint8_t prodDirty = g_st.threaded && g_st.prodNeedsFullSync ? DirtyAll : g_gxState.dirty;
  uint8_t sendUniMask = 0;
  if (g_st.threaded) {
    if (prodDirty & DirtyUniform) g_st.prodPendingUniMask = 0x3F;
    if (prodDirty & DirtyPipeline) g_st.prodPendingVtxFmtMask = 0xFF;
    sendUniMask = compute_needed_uni_mask(g_gxState) & g_st.prodPendingUniMask;
    const bool needFmtSync = static_cast<size_t>(fmt) < 8 && (g_st.prodPendingVtxFmtMask & (1u << fmt)) != 0;
    if (sendUniMask != 0) prodDirty |= DirtyUniform;
    if (needFmtSync) prodDirty |= DirtyPipeline;
  }
  if (g_st.batchActive) {
    const bool canAppend = isTriPrim && prodDirty == 0 && fmt == g_st.batchFmt &&
        outStride == g_st.batchOutStride && outputCount == g_st.batchOutputCount &&
        std::memcmp(outputAttrs.data(), g_st.batchOutputAttrs.data(), outputCount * sizeof(OutputAttr)) == 0 &&
        g_st.batchVtxCount + vtxCount <= 65535u &&
        g_st.batchVtx.size() + outStride * vtxCount <= 512u * 1024u;
    if (!canAppend) {
      flush_batch();
      if (doLog) drawTimer.t0 = std::chrono::steady_clock::now();
    }
  }
  auto& g = g_st.gl;
  const auto slot = g_st.threaded ? g_st.prodRingIdx : g_st.ringIdx;
  bool drawArrays = false;
  size_t drawIndexCount = staticDl ? static_cast<size_t>(staticDl->indexCount) : 0;
  size_t vBytes = 0, iBytes = 0, vOff = 0, iOff = 0;
  uint8_t* vertices = nullptr;
  uint8_t* directVboDst = nullptr;
  uint16_t* outIdx = nullptr;
  if (!staticDl) {
  enum : uint8_t { PnMtx, SkipTexMtx, Pos, Nrm, Clr, Tex };
  struct ActiveAttr {
    uint8_t kind, desc, compType, comps, compBytes, directAdv, extraSkip;
    bool le;
    float scale;
    const uint8_t* arrData;
    uint32_t arrStride;
    uint16_t outOffset;
  };
  // GX has up to nine matrix indices as well as twelve data attributes.
  ActiveAttr activeAttrs[21]{};
  size_t numActive = 0, inVertexStride = 0;
  for (int ai = GX_VA_PNMTXIDX; ai <= GX_VA_TEX7; ++ai) {
    const auto attr = static_cast<GXAttr>(ai);
    const auto desc = g_gxState.vtxDesc[attr];
    if (desc == GX_NONE) continue;
    auto& a = activeAttrs[numActive++];
    a.desc = static_cast<uint8_t>(desc);
    if (attr == GX_VA_PNMTXIDX || (attr >= GX_VA_TEX0MTXIDX && attr <= GX_VA_TEX7MTXIDX)) {
      a.kind = attr == GX_VA_PNMTXIDX ? PnMtx : SkipTexMtx;
      a.directAdv = 1;
      a.outOffset = static_cast<uint16_t>(outOff[static_cast<size_t>(::gx::vtx::Attribute::PositionMatrixIndex)]);
    } else {
      const auto& af = vfmt.attrs[attr];
      const auto& arr = g_gxState.arrays[attr];
      a.compType = static_cast<uint8_t>(af.type);
      a.compBytes = static_cast<uint8_t>(comp_byte_size(af.type));
      a.arrData = static_cast<const uint8_t*>(arr.data); a.arrStride = arr.stride;
      a.le = desc != GX_DIRECT && arr.le;
      uint8_t frac = af.frac;
      ::gx::vtx::Attribute output = ::gx::vtx::Attribute::Position;
      if (attr == GX_VA_POS) { a.kind = Pos; a.comps = posComps; }
      else if (attr == GX_VA_NRM) {
        a.kind = Nrm; a.comps = 3; output = ::gx::vtx::Attribute::Normal;
        frac = af.type == GX_S8 ? 6 : (af.type == GX_S16 ? 14 : 0);
      } else if (attr == GX_VA_CLR0 || attr == GX_VA_CLR1) {
        a.kind = Clr; a.comps = 4;
        output = attr == GX_VA_CLR0 ? ::gx::vtx::Attribute::Color0 : ::gx::vtx::Attribute::Color1;
      } else {
        a.kind = Tex; a.comps = texComps[attr - GX_VA_TEX0];
        output = static_cast<::gx::vtx::Attribute>(static_cast<int>(::gx::vtx::Attribute::Tex0) + attr - GX_VA_TEX0);
      }
      a.outOffset = static_cast<uint16_t>(outOff[static_cast<size_t>(output)]);
      a.scale = (a.kind == Clr || af.type == GX_F32) ? 1.0f : 1.0f / static_cast<float>(1u << frac);
      if (desc == GX_DIRECT) {
        a.directAdv = static_cast<uint8_t>(a.kind == Clr ? color_byte_size(af.type) :
            (a.kind == Nrm && af.cnt != GX_NRM_XYZ ? 9 : a.comps) * a.compBytes);
      } else {
        a.extraSkip = (a.kind == Nrm && af.cnt == GX_NRM_NBT3) ? (desc == GX_INDEX8 ? 2 : 4) : 0;
        a.directAdv = (desc == GX_INDEX8 ? 1 : 2) + a.extraSkip;
      }
    }
    inVertexStride += a.directAdv;
  }
  if (inVertexStride * vtxCount > vtxBytes) return;
  drawArrays = !isTriPrim && !indices && (prim == GX_TRIANGLES || prim == GX_TRIANGLESTRIP ||
      prim == GX_TRIANGLEFAN || prim == GX_LINES || prim == GX_LINESTRIP || prim == GX_POINTS);
  drawIndexCount = indices ? indexCount :
      (prim == GX_LINES || prim == GX_LINESTRIP) ? (vtxCount >= 2 ? vtxCount : 0) :
      (prim == GX_POINTS || prim == GX_TRIANGLES) ? vtxCount :
      (prim == GX_TRIANGLESTRIP || prim == GX_TRIANGLEFAN) ? (vtxCount >= 3 ? size_t(vtxCount - 2) * 3 : 0) :
      prim == GX_QUADS ? size_t(vtxCount / 4) * 6 : 0;
  if (!drawIndexCount) return;
  if (indices) for (size_t i = 0; i < drawIndexCount; ++i) {
    uint16_t idx; std::memcpy(&idx, indices + i * 2, 2);
    if (idx >= vtxCount) return;
  }
  vBytes = outStride * vtxCount; iBytes = drawArrays ? 0 : drawIndexCount * sizeof(uint16_t);
  if (!isTriPrim && !g_st.threaded) {
    if (!reserve_ring(kGL_ARRAY_BUFFER, vBytes, g_st.vboOffset, g_st.vboCapacity, g_st.ringVboCapacity[slot], g_st.vbos[slot], g_st.ringVboPtr[slot]) ||
        (!drawArrays && !reserve_ring(kGL_ELEMENT_ARRAY_BUFFER, iBytes, g_st.iboOffset, g_st.iboCapacity, g_st.ringIboCapacity[slot], g_st.ibos[slot], g_st.ringIboPtr[slot]))) return;
    vOff = g_st.vboOffset; iOff = g_st.iboOffset;
  }
  if (g_st.threaded && !isTriPrim) {
    const auto& frameSlot = g_st.frameSlots[g_st.prodFrameIdx];
    if (!frameSlot.usedStaging && g_st.ringPersistent && g_st.ringVboPtr[frameSlot.ringIdx] &&
        g_st.ringIboPtr[frameSlot.ringIdx] &&
        g_st.vboOffset <= g_st.ringVboCapacity[frameSlot.ringIdx] &&
        ((vBytes + 15u) & ~size_t(15u)) <= g_st.ringVboCapacity[frameSlot.ringIdx] - g_st.vboOffset &&
        g_st.iboOffset <= g_st.ringIboCapacity[frameSlot.ringIdx] &&
        ((iBytes + 15u) & ~size_t(15u)) <= g_st.ringIboCapacity[frameSlot.ringIdx] - g_st.iboOffset)
      directVboDst = g_st.ringVboPtr[frameSlot.ringIdx] + g_st.vboOffset;
  }
  if (!directVboDst) g_st.scratchVtx.resize(vBytes);
  if (!drawArrays) g_st.scratchIdx.resize(drawIndexCount);
  vertices = directVboDst ? directVboDst : g_st.scratchVtx.data();
  outIdx = drawArrays ? nullptr : g_st.scratchIdx.data();
  struct FastAttr { const ActiveAttr* attr = nullptr; size_t input = 0; };
  FastAttr pn, pos, nrm, clr0, clr1, tex0, tex1;
  bool fast = true;
  size_t inputOffset = 0;
  for (size_t n = 0; n < numActive; ++n) {
    const auto& a = activeAttrs[n];
    FastAttr* f = nullptr;
    const bool hasSrc = (a.desc == GX_DIRECT) || ((a.desc == GX_INDEX8 || a.desc == GX_INDEX16) && a.arrData != nullptr);
    if (a.kind == PnMtx && a.desc == GX_DIRECT) f = &pn;
    else if (a.kind == Pos && hasSrc && (a.comps == 2 || a.comps == 3) &&
             (a.compType == GX_F32 || a.compType == GX_S16)) f = &pos;
    else if (a.kind == Nrm && hasSrc && a.extraSkip == 0 &&
             vfmt.attrs[GX_VA_NRM].cnt == GX_NRM_XYZ &&
             (a.compType == GX_F32 || a.compType == GX_S16 || a.compType == GX_S8)) f = &nrm;
    else if (a.kind == Clr && hasSrc && a.compType == GX_RGBA8) {
      if (a.outOffset == outOff[static_cast<size_t>(::gx::vtx::Attribute::Color0)]) f = &clr0;
      else if (a.outOffset == outOff[static_cast<size_t>(::gx::vtx::Attribute::Color1)]) f = &clr1;
    } else if (a.kind == Tex && hasSrc && a.comps == 2 &&
               (a.compType == GX_F32 || a.compType == GX_S16)) {
      if (hasTex[0] && a.outOffset == outOff[static_cast<size_t>(::gx::vtx::Attribute::Tex0)]) f = &tex0;
      else if (hasTex[1] && a.outOffset == outOff[static_cast<size_t>(::gx::vtx::Attribute::Tex0) + 1]) f = &tex1;
    }
    if (!f) fast = false;
    else *f = {&a, inputOffset};
    inputOffset += a.directAdv;
  }
  if (fast && pos.attr) {
    const auto getSrc = [](const FastAttr& f, const uint8_t* input) -> const uint8_t* {
      const auto& a = *f.attr;
      if (a.desc == GX_DIRECT) return input + f.input;
      const size_t idx = a.desc == GX_INDEX8 ? input[f.input] : read_u16(input + f.input, false);
      return a.arrData + idx * a.arrStride;
    };
    const auto unpackFloat = [&](const FastAttr& f, const uint8_t* input, uint8_t* output) {
      const auto& a = *f.attr;
      const uint8_t* src = getSrc(f, input);
      if (a.compType == GX_F32 && a.le) std::memcpy(output + a.outOffset, src, a.comps * sizeof(float));
      else if (a.compType == GX_F32) {
        for (int c = 0; c < a.comps; ++c) {
          uint32_t bits; std::memcpy(&bits, src + c * 4, 4);
          bits = __builtin_bswap32(bits);
          std::memcpy(output + a.outOffset + c * 4, &bits, 4);
        }
      } else if (a.compType == GX_S16) {
        float vals[3];
        for (int c = 0; c < a.comps; ++c)
          vals[c] = static_cast<float>(static_cast<int16_t>(read_u16(src + c * 2, a.le))) * a.scale;
        std::memcpy(output + a.outOffset, vals, a.comps * sizeof(float));
      } else {
        float vals[3];
        for (int c = 0; c < a.comps; ++c)
          vals[c] = static_cast<float>(static_cast<int8_t>(src[c])) * a.scale;
        std::memcpy(output + a.outOffset, vals, a.comps * sizeof(float));
      }
    };
    for (uint32_t v = 0; v < vtxCount; ++v) {
      const uint8_t* input = vtxData + v * inVertexStride;
      uint8_t* output = vertices + v * outStride;
      if (pn.attr) output[pn.attr->outOffset] = input[pn.input] / 3;
      unpackFloat(pos, input, output);
      if (nrm.attr) unpackFloat(nrm, input, output);
      if (clr0.attr) std::memcpy(output + clr0.attr->outOffset, getSrc(clr0, input), 4);
      if (clr1.attr) std::memcpy(output + clr1.attr->outOffset, getSrc(clr1, input), 4);
      if (tex0.attr) unpackFloat(tex0, input, output);
      if (tex1.attr) unpackFloat(tex1, input, output);
    }
  } else {
  const uint8_t* ptr = vtxData;
  for (uint32_t v = 0; v < vtxCount; ++v) {
    uint8_t* dst = vertices + v * outStride;
    for (size_t n = 0; n < numActive; ++n) {
      const auto& a = activeAttrs[n];
      if (a.kind == PnMtx) { dst[a.outOffset] = *ptr++ / 3; continue; }
      if (a.kind == SkipTexMtx) { ++ptr; continue; }
      const uint8_t* src = ptr;
      if (a.desc != GX_DIRECT) {
        const uint32_t idx = a.desc == GX_INDEX8 ? *ptr : read_u16(ptr, false);
        src = a.arrData ? a.arrData + size_t(idx) * a.arrStride : nullptr;
      }
      ptr += a.directAdv;
      if (!src) { std::memset(dst + a.outOffset, 0, a.kind == Clr ? 4 : a.comps * sizeof(float)); continue; }
      const auto type = static_cast<GXCompType>(a.compType);
      if (a.kind == Clr) read_color_rgba8(src, type, a.le, dst + a.outOffset);
      else if (type == GX_F32 && a.le) std::memcpy(dst + a.outOffset, src, a.comps * sizeof(float));
      else {
        float vals[3]{};
        for (int c = 0; c < a.comps; ++c) vals[c] = read_comp(src + c * a.compBytes, type, a.scale, a.le);
        std::memcpy(dst + a.outOffset, vals, a.comps * sizeof(float));
      }
    }
  }
  }
  size_t k = 0;
  if (indices) std::memcpy(outIdx, indices, iBytes);
  else if (drawArrays) {}
  else if (prim == GX_TRIANGLES || prim == GX_LINES || prim == GX_LINESTRIP || prim == GX_POINTS)
    for (uint32_t i = 0; i < vtxCount; ++i) outIdx[k++] = i;
  else if (prim == GX_TRIANGLESTRIP) for (uint32_t i = 2; i < vtxCount; ++i) {
    outIdx[k++] = (i & 1) ? i - 1 : i - 2; outIdx[k++] = (i & 1) ? i - 2 : i - 1; outIdx[k++] = i;
  } else if (prim == GX_TRIANGLEFAN) for (uint32_t i = 2; i < vtxCount; ++i) {
    outIdx[k++] = 0; outIdx[k++] = i - 1; outIdx[k++] = i;
  } else if (prim == GX_QUADS) for (uint32_t i = 0; i + 3 < vtxCount; i += 4) {
    outIdx[k++] = i; outIdx[k++] = i + 1; outIdx[k++] = i + 2;
    outIdx[k++] = i; outIdx[k++] = i + 2; outIdx[k++] = i + 3;
  }
  } // !staticDl
  const auto tAfterUnp = doLog ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
  if (doLog && !g_st.threaded) g_st.accUnpMs += std::chrono::duration<double, std::milli>(tAfterUnp - drawTimer.t0).count();
  if (!g_st.threaded) g_st.accVtxCount += staticDl ? staticDl->vtxCount : vtxCount;

  const uint8_t dirty = g_st.threaded ? prodDirty : exec_gx().dirty;
  if (g_st.threaded) {
    if (dirty != 0) {
      emit_sync_state(g_st.frameSlots[g_st.prodFrameIdx], fmt, dirty, sendUniMask);
      g_gxState.dirty = 0;
      g_st.prodNeedsFullSync = false;
    }
  } else if (!exec_prepare_draw_state(fmt, dirty, nullptr, nullptr)) return;

  // 9. Stream VBO + IBO (or append to same-state triangle batch, or bind cached static DL VBO + IBO)
  const auto tAfterShd = doLog ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
  if (doLog && !g_st.threaded) g_st.accShdMs += std::chrono::duration<double, std::milli>(tAfterShd - tAfterUnp).count();
  if (isTriPrim) {
    if (!g_st.batchActive) {
      g_st.batchActive = true;
      g_st.batchFmt = fmt;
      g_st.batchOutStride = outStride;
      g_st.batchOutputCount = outputCount;
      g_st.batchOutputAttrs = outputAttrs;
      g_st.batchVtx.clear();
      g_st.batchIdx.clear();
      g_st.batchVtxCount = 0;
    }
    const size_t oldV = g_st.batchVtx.size();
    g_st.batchVtx.resize(oldV + vBytes);
    std::memcpy(g_st.batchVtx.data() + oldV, vertices, vBytes);
    const size_t oldI = g_st.batchIdx.size();
    g_st.batchIdx.resize(oldI + drawIndexCount);
    const uint16_t baseV = static_cast<uint16_t>(g_st.batchVtxCount);
    uint16_t* dstIdx = g_st.batchIdx.data() + oldI;
    if (baseV == 0) {
      std::memcpy(dstIdx, outIdx, drawIndexCount * sizeof(uint16_t));
    } else {
      for (size_t i = 0; i < drawIndexCount; ++i) dstIdx[i] = static_cast<uint16_t>(outIdx[i] + baseV);
    }
    g_st.batchVtxCount += vtxCount;
    if (doLog && g_st.threaded) g_st.frameSlots[g_st.prodFrameIdx].prodUnpMs +=
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - drawT0).count();
    return;
  }
  if (g_st.threaded) {
    auto& frameSlot = g_st.frameSlots[g_st.prodFrameIdx];
    CmdDrawPayload d{};
    d.prim = prim; d.fmt = fmt; d.vtxCount = vtxCount;
    d.drawIndexCount = static_cast<uint32_t>(drawIndexCount);
    d.drawArrays = static_cast<uint8_t>(drawArrays ? 1 : 0);
    d.isStaticDl = static_cast<uint8_t>(staticDl ? 1 : 0);
    d.outStride = outStride;
    const OutputAttr* drawAttrs = staticDl ? staticDl->outputAttrs.data() : outputAttrs.data();
    const int drawAttrCount = staticDl ? staticDl->outputCount : outputCount;
    d.outputCount = drawAttrCount;
    std::memcpy(d.attrs, drawAttrs, drawAttrCount * sizeof(OutputAttr));
    if (staticDl) {
      frameSlot.hasStaticDlDraw = true;
      d.vOff = staticDl->vboOff; d.iOff = staticDl->iboOff;
      d.drawIndexCount = static_cast<uint32_t>(staticDl->indexCount);
    } else if (directVboDst) {
      d.vOff = g_st.vboOffset;
      g_st.vboOffset += (vBytes + 15u) & ~size_t(15u);
      if (!drawArrays) {
        size_t ignoredVOff;
        if (!prod_write_stream(frameSlot, nullptr, 0, g_st.scratchIdx.data(), iBytes,
                               ignoredVOff, d.iOff)) return;
      }
    } else if (!prod_write_stream(frameSlot, g_st.scratchVtx.data(), vBytes,
                                  drawArrays ? nullptr : g_st.scratchIdx.data(), drawArrays ? 0 : iBytes,
                                  d.vOff, d.iOff)) return;
    d.staging = static_cast<uint8_t>(!staticDl && frameSlot.usedStaging);
    cmd_write(frameSlot, CmdOp::Draw); cmd_write(frameSlot, d);
    if (doLog) frameSlot.prodUnpMs +=
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - drawT0).count();
    return;
  }
  if (!staticDl) {
    g_st.accVboBytes += vBytes + iBytes;
    if (g_st.persistent) {
      std::memcpy(g_st.ringVboPtr[slot] + vOff, vertices, vBytes);
      if (!drawArrays) std::memcpy(g_st.ringIboPtr[slot] + iOff, outIdx, iBytes);
    } else {
      if (void* vp = g.MapBufferRange(kGL_ARRAY_BUFFER, vOff, vBytes, kGL_MAP_WRITE_BIT | kGL_MAP_UNSYNCHRONIZED_BIT)) {
        std::memcpy(vp, vertices, vBytes); g.UnmapBuffer(kGL_ARRAY_BUFFER);
      } else g.BufferSubData(kGL_ARRAY_BUFFER, vOff, vBytes, vertices);
      if (!drawArrays) {
        bind_ibo(g_st.ibos[slot]);
        if (void* ip = g.MapBufferRange(kGL_ELEMENT_ARRAY_BUFFER, iOff, iBytes, kGL_MAP_WRITE_BIT | kGL_MAP_UNSYNCHRONIZED_BIT)) {
          std::memcpy(ip, outIdx, iBytes); g.UnmapBuffer(kGL_ELEMENT_ARRAY_BUFFER);
        } else g.BufferSubData(kGL_ELEMENT_ARRAY_BUFFER, iOff, iBytes, outIdx);
      }
    }
  }
  const auto tAfterMap = doLog ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
  if (doLog) g_st.accMapMs += std::chrono::duration<double, std::milli>(tAfterMap - tAfterShd).count();

  const OutputAttr* drawAttrs = staticDl ? staticDl->outputAttrs.data() : outputAttrs.data();
  const int drawAttrCount = staticDl ? staticDl->outputCount : outputCount;
  exec_draw_gl(prim, fmt, vtxCount, static_cast<uint32_t>(drawIndexCount), drawArrays, staticDl != nullptr,
               false, staticDl ? staticDl->vboOff : vOff, staticDl ? staticDl->iboOff : iOff, outStride,
               drawAttrs, drawAttrCount, dirty, slot);
  if (!staticDl) {
    g_st.vboOffset = vOff + ((vBytes + 15u) & ~size_t(15u));
    g_st.iboOffset = iOff + ((iBytes + 15u) & ~size_t(15u));
  }
  if (doLog) g_st.accGlDrwMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tAfterMap).count();
  g_st.drawCount++;
}

void draw_prim(GXPrimitive prim, GXVtxFmt fmt, uint16_t vtxCount, const uint8_t* vtxData, uint32_t vtxBytes,
               const uint8_t* indices, uint32_t indexCount) noexcept {
  draw_prim_core(prim, fmt, vtxCount, vtxData, vtxBytes, indices, indexCount, nullptr);
}

static bool ensure_static_dl_buffers() noexcept {
  auto& g = g_st.gl;
  if (!g_st.staticDlVbo) {
    g.GenBuffers(1, &g_st.staticDlVbo);
    g.BindBuffer(kGL_ARRAY_BUFFER, g_st.staticDlVbo);
    g.GenBuffers(1, &g_st.staticDlIbo);
    g.BindBuffer(kGL_ELEMENT_ARRAY_BUFFER, g_st.staticDlIbo);
    g_st.boundIbo = g_st.staticDlIbo;
    if (g_st.persistent) {
      const bool explicitFlush = g_st.threaded && g.FlushMappedBufferRange;
      const GLbitfield storageFlags = kGL_MAP_WRITE_BIT | kGL_MAP_PERSISTENT_BIT |
                                      (explicitFlush ? 0 : kGL_MAP_COHERENT_BIT);
      const GLbitfield mapFlags = storageFlags | (explicitFlush ? kGL_MAP_FLUSH_EXPLICIT_BIT : 0);
      g.BufferStorageEXT(kGL_ARRAY_BUFFER, DirectState::kStaticDlVboCap, nullptr, storageFlags);
      g_st.staticDlVboPtr = static_cast<uint8_t*>(g.MapBufferRange(kGL_ARRAY_BUFFER, 0, DirectState::kStaticDlVboCap, mapFlags));
      g.BufferStorageEXT(kGL_ELEMENT_ARRAY_BUFFER, DirectState::kStaticDlIboCap, nullptr, storageFlags);
      g_st.staticDlIboPtr = static_cast<uint8_t*>(g.MapBufferRange(kGL_ELEMENT_ARRAY_BUFFER, 0, DirectState::kStaticDlIboCap, mapFlags));
      if (!g_st.staticDlVboPtr || !g_st.staticDlIboPtr) {
        clear_dl_cache();
        g.BindBuffer(kGL_ARRAY_BUFFER, g_st.vbos[g_st.ringIdx]);
        return false;
      }
    } else {
      g.BufferData(kGL_ARRAY_BUFFER, DirectState::kStaticDlVboCap, nullptr, kGL_STATIC_DRAW);
      g.BufferData(kGL_ELEMENT_ARRAY_BUFFER, DirectState::kStaticDlIboCap, nullptr, kGL_STATIC_DRAW);
    }
    g.BindBuffer(kGL_ARRAY_BUFFER, g_st.vbos[g_st.ringIdx]);
  }
  return true;
}

bool try_draw_display_list(const void* data, uint32_t nbytes) noexcept {
  if (!g_st.initialized || !g_st.frameReady || !data || nbytes < 4) return false;
  const auto* bytes = static_cast<const uint8_t*>(data);
  GXVtxFmt fmt = GX_VTXFMT0;
  if (bytes[0] == GX_AURORA) {
    if (nbytes < 10 || read_u16(bytes + 1, false) != GX_AURORA_DRAW_INDEXED) return false;
    if ((bytes[3] & 0xF8u) != 0x90u) return false;
    fmt = static_cast<GXVtxFmt>(bytes[3] & 7u);
  } else {
    const uint8_t op0 = bytes[0] & 0xF8u;
    if (op0 != 0x80u && op0 != 0x90u && op0 != 0x98u && op0 != 0xA0u) return false;
    fmt = static_cast<GXVtxFmt>(bytes[0] & 7u);
  }
  if (g_gxState.vtxDesc[GX_VA_POS] == GX_NONE) return false;

  const auto& vfmt = g_gxState.vtxFmts[fmt];
  uint8_t keyBuf[512];
  size_t keyLen = 0;
  bool keyOverflow = false;
  const auto appendKey = [&](const void* src, size_t len) {
    if (len > sizeof(keyBuf) - keyLen) { keyOverflow = true; return; }
    std::memcpy(keyBuf + keyLen, src, len);
    keyLen += len;
  };
  const auto addH = [&](const auto& v) { appendKey(&v, sizeof(v)); };
  const uintptr_t dataAddr = reinterpret_cast<uintptr_t>(data);
  addH(dataAddr); addH(nbytes); addH(fmt);
  const uint32_t headLen = std::min<uint32_t>(nbytes, 16u);
  appendKey(bytes, headLen);
  if (nbytes > 16u) appendKey(bytes + nbytes - 16u, 16u);
  for (int ai = GX_VA_PNMTXIDX; ai <= GX_VA_TEX7; ++ai) {
    const auto attr = static_cast<GXAttr>(ai);
    const auto desc = g_gxState.vtxDesc[attr];
    addH(desc);
    if (desc == GX_NONE) continue;
    if (attr >= GX_VA_POS) {
      addH(vfmt.attrs[attr]);
      if (desc != GX_DIRECT) {
        const auto& arr = g_gxState.arrays[attr];
        const uintptr_t arrAddr = reinterpret_cast<uintptr_t>(arr.data);
        addH(arrAddr); addH(arr.stride); addH(arr.le);
        if (attr == GX_VA_POS && arr.data) {
          appendKey(arr.data, std::min<uint32_t>(arr.stride ? arr.stride : 12u, 12u));
        }
      }
    }
  }
  if (keyOverflow) return false;
  const uint64_t dlKey = XXH64(keyBuf, keyLen, 0x444C4341u);
  if (auto it = g_st.dlCache.find(dlKey); it != g_st.dlCache.end()) {
    draw_prim_core(GX_TRIANGLES, fmt, 0, nullptr, 0, nullptr, 0, &it->second);
    return true;
  }

  if (g_st.threaded && (g_st.pendingClearDlCache || !g_st.staticDlVboPtr || !g_st.staticDlIboPtr)) return false;

  // Build layout & validate that the entire DL consists solely of triangle-family draws with the same fmt (+ 0x00 NOPs).
  const auto hasAttr = [&](GXAttr a) { return g_gxState.vtxDesc[a] != GX_NONE; };
  const bool hasPnMtx = hasAttr(GX_VA_PNMTXIDX);
  const bool hasNrm = hasAttr(GX_VA_NRM);
  const bool hasClr0 = hasAttr(GX_VA_CLR0);
  const bool hasClr1 = hasAttr(GX_VA_CLR1);
  const uint8_t posComps = (vfmt.attrs[GX_VA_POS].cnt == GX_POS_XY) ? 2 : 3;
  std::array<bool, 8> hasTex{};
  std::array<uint8_t, 8> texComps{};
  for (int t = 0; t < 8; ++t) {
    const auto ga = static_cast<GXAttr>(GX_VA_TEX0 + t);
    hasTex[t] = hasAttr(ga);
    if (hasTex[t]) texComps[t] = (vfmt.attrs[ga].cnt == GX_TEX_S) ? 1 : 2;
  }
  CachedDisplayList dl{};
  std::array<size_t, 21> outOff{};
  size_t cursor = 0;
  const auto addOut = [&](::gx::vtx::Attribute attr, GLint comps, GLenum type, GLboolean normalized) {
    if (type == kGL_FLOAT || normalized) cursor = (cursor + 3u) & ~size_t(3u);
    outOff[static_cast<size_t>(attr)] = cursor;
    dl.outputAttrs[dl.outputCount++] = {comps, type, normalized, cursor};
    cursor += static_cast<size_t>(comps) * (type == kGL_FLOAT ? sizeof(float) : 1u);
  };
  addOut(::gx::vtx::Attribute::Position, posComps, kGL_FLOAT, kGL_FALSE);
  if (hasNrm) addOut(::gx::vtx::Attribute::Normal, 3, kGL_FLOAT, kGL_FALSE);
  if (hasClr0) addOut(::gx::vtx::Attribute::Color0, 4, kGL_UNSIGNED_BYTE, kGL_TRUE);
  if (hasClr1) addOut(::gx::vtx::Attribute::Color1, 4, kGL_UNSIGNED_BYTE, kGL_TRUE);
  for (int t = 0; t < 8; ++t) {
    if (hasTex[t]) addOut(static_cast<::gx::vtx::Attribute>(static_cast<int>(::gx::vtx::Attribute::Tex0) + t),
                          texComps[t], kGL_FLOAT, kGL_FALSE);
  }
  if (hasPnMtx) addOut(::gx::vtx::Attribute::PositionMatrixIndex, 1, kGL_UNSIGNED_BYTE, kGL_FALSE);
  dl.outStride = (cursor + 3u) & ~size_t(3u);

  enum : uint8_t { PnMtx, SkipTexMtx, Pos, Nrm, Clr, Tex };
  struct ActiveAttr {
    uint8_t kind, desc, compType, comps, compBytes, directAdv, extraSkip;
    bool le;
    float scale;
    const uint8_t* arrData;
    uint32_t arrStride;
    uint16_t outOffset;
  };
  ActiveAttr activeAttrs[21]{};
  size_t numActive = 0, inVertexStride = 0;
  for (int ai = GX_VA_PNMTXIDX; ai <= GX_VA_TEX7; ++ai) {
    const auto attr = static_cast<GXAttr>(ai);
    const auto desc = g_gxState.vtxDesc[attr];
    if (desc == GX_NONE) continue;
    auto& a = activeAttrs[numActive++];
    a.desc = static_cast<uint8_t>(desc);
    if (attr == GX_VA_PNMTXIDX || (attr >= GX_VA_TEX0MTXIDX && attr <= GX_VA_TEX7MTXIDX)) {
      a.kind = attr == GX_VA_PNMTXIDX ? PnMtx : SkipTexMtx;
      a.directAdv = 1;
      a.outOffset = static_cast<uint16_t>(outOff[static_cast<size_t>(::gx::vtx::Attribute::PositionMatrixIndex)]);
    } else {
      const auto& af = vfmt.attrs[attr];
      const auto& arr = g_gxState.arrays[attr];
      a.compType = static_cast<uint8_t>(af.type);
      a.compBytes = static_cast<uint8_t>(comp_byte_size(af.type));
      a.arrData = static_cast<const uint8_t*>(arr.data); a.arrStride = arr.stride;
      a.le = desc != GX_DIRECT && arr.le;
      uint8_t frac = af.frac;
      ::gx::vtx::Attribute output = ::gx::vtx::Attribute::Position;
      if (attr == GX_VA_POS) { a.kind = Pos; a.comps = posComps; }
      else if (attr == GX_VA_NRM) {
        a.kind = Nrm; a.comps = 3; output = ::gx::vtx::Attribute::Normal;
        frac = af.type == GX_S8 ? 6 : (af.type == GX_S16 ? 14 : 0);
      } else if (attr == GX_VA_CLR0 || attr == GX_VA_CLR1) {
        a.kind = Clr; a.comps = 4;
        output = attr == GX_VA_CLR0 ? ::gx::vtx::Attribute::Color0 : ::gx::vtx::Attribute::Color1;
      } else {
        a.kind = Tex; a.comps = texComps[attr - GX_VA_TEX0];
        output = static_cast<::gx::vtx::Attribute>(static_cast<int>(::gx::vtx::Attribute::Tex0) + attr - GX_VA_TEX0);
      }
      a.outOffset = static_cast<uint16_t>(outOff[static_cast<size_t>(output)]);
      a.scale = (a.kind == Clr || af.type == GX_F32) ? 1.0f : 1.0f / static_cast<float>(1u << frac);
      if (desc == GX_DIRECT) {
        a.directAdv = static_cast<uint8_t>(a.kind == Clr ? color_byte_size(af.type) :
            (a.kind == Nrm && af.cnt != GX_NRM_XYZ ? 9 : a.comps) * a.compBytes);
      } else {
        a.extraSkip = (a.kind == Nrm && af.cnt == GX_NRM_NBT3) ? (desc == GX_INDEX8 ? 2 : 4) : 0;
        a.directAdv = (desc == GX_INDEX8 ? 1 : 2) + a.extraSkip;
      }
    }
    inVertexStride += a.directAdv;
  }
  if (inVertexStride == 0) return false;

  // Pass 1: validate opcodes and count total vertices & triangle indices
  uint32_t totalVtx = 0, totalIdx = 0;
  for (uint32_t off = 0; off < nbytes;) {
    const uint8_t b = bytes[off];
    if (b == 0x00u) { ++off; continue; }
    if (b == GX_AURORA) {
      if (off + 10u > nbytes || read_u16(bytes + off + 1u, false) != GX_AURORA_DRAW_INDEXED) return false;
      const uint8_t cmd = bytes[off + 3u];
      if ((cmd & 0xF8u) != 0x90u || (cmd & 7u) != static_cast<uint8_t>(fmt)) return false;
      const uint16_t vc = read_u16(bytes + off + 4u, false);
      const uint32_t ic = read_u32(bytes + off + 6u, false);
      const uint64_t idxBytes = static_cast<uint64_t>(ic) * 2u;
      const uint64_t primBytes = static_cast<uint64_t>(vc) * inVertexStride;
      if (off + 10u + idxBytes + primBytes > nbytes) return false;
      if (totalVtx + vc > 65535u) return false;
      totalVtx += vc;
      totalIdx += ic;
      off += static_cast<uint32_t>(10u + idxBytes + primBytes);
      continue;
    }
    const uint8_t op = b & 0xF8u;
    if ((b & 7u) != static_cast<uint8_t>(fmt) ||
        (op != 0x80u && op != 0x90u && op != 0x98u && op != 0xA0u)) return false;
    if (off + 3u > nbytes) return false;
    const uint16_t vc = read_u16(bytes + off + 1u, false);
    const uint32_t primBytes = static_cast<uint32_t>(vc) * static_cast<uint32_t>(inVertexStride);
    if (off + 3u + primBytes > nbytes) return false;
    if (totalVtx + vc > 65535u) return false;
    totalVtx += vc;
    if (op == 0x90u) totalIdx += (vc / 3u) * 3u;
    else if (op == 0x98u || op == 0xA0u) totalIdx += vc >= 3u ? (vc - 2u) * 3u : 0u;
    else if (op == 0x80u) totalIdx += (vc / 4u) * 6u;
    off += 3u + primBytes;
  }
  if (totalVtx == 0 || totalIdx == 0) return false;

  // Pass 2: unpack all vertices and emit merged GL_TRIANGLES index buffer
  const size_t vBytes = static_cast<size_t>(totalVtx) * dl.outStride;
  const size_t iBytes = static_cast<size_t>(totalIdx) * sizeof(uint16_t);
  g_st.scratchVtx.resize(vBytes);
  g_st.scratchIdx.resize(totalIdx);
  uint8_t* vDst = g_st.scratchVtx.data();
  uint16_t* iDst = g_st.scratchIdx.data();
  uint32_t baseVtx = 0, idxPos = 0;
  for (uint32_t off = 0; off < nbytes;) {
    const uint8_t b = bytes[off];
    if (b == 0x00u) { ++off; continue; }
    const bool isIndexed = (b == GX_AURORA);
    uint8_t op = b & 0xF8u;
    uint16_t vc = 0;
    uint32_t ic = 0;
    const uint8_t* idxSrc = nullptr;
    const uint8_t* ptr = nullptr;
    uint32_t nextOff = 0;
    if (isIndexed) {
      vc = read_u16(bytes + off + 4u, false);
      ic = read_u32(bytes + off + 6u, false);
      idxSrc = bytes + off + 10u;
      ptr = idxSrc + static_cast<size_t>(ic) * 2u;
      nextOff = off + 10u + ic * 2u + static_cast<uint32_t>(vc) * static_cast<uint32_t>(inVertexStride);
    } else {
      vc = read_u16(bytes + off + 1u, false);
      ptr = bytes + off + 3u;
      nextOff = off + 3u + static_cast<uint32_t>(vc) * static_cast<uint32_t>(inVertexStride);
    }
    for (uint32_t v = 0; v < vc; ++v) {
      uint8_t* dst = vDst + static_cast<size_t>(baseVtx + v) * dl.outStride;
      for (size_t n = 0; n < numActive; ++n) {
        const auto& a = activeAttrs[n];
        if (a.kind == PnMtx) { dst[a.outOffset] = *ptr++ / 3; continue; }
        if (a.kind == SkipTexMtx) { ++ptr; continue; }
        const uint8_t* src = ptr;
        if (a.desc != GX_DIRECT) {
          const uint32_t idx = a.desc == GX_INDEX8 ? *ptr : read_u16(ptr, false);
          src = a.arrData ? a.arrData + size_t(idx) * a.arrStride : nullptr;
        }
        ptr += a.directAdv;
        if (!src) { std::memset(dst + a.outOffset, 0, a.kind == Clr ? 4 : a.comps * sizeof(float)); continue; }
        const auto type = static_cast<GXCompType>(a.compType);
        if (a.kind == Clr) read_color_rgba8(src, type, a.le, dst + a.outOffset);
        else if (type == GX_F32 && a.le) std::memcpy(dst + a.outOffset, src, a.comps * sizeof(float));
        else {
          float vals[3]{};
          for (int c = 0; c < a.comps; ++c) vals[c] = read_comp(src + c * a.compBytes, type, a.scale, a.le);
          std::memcpy(dst + a.outOffset, vals, a.comps * sizeof(float));
        }
      }
    }
    if (isIndexed) {
      for (uint32_t i = 0; i < ic; ++i) {
        uint16_t idx; std::memcpy(&idx, idxSrc + i * 2u, 2);
        if (idx >= vc) return false;
        iDst[idxPos++] = static_cast<uint16_t>(baseVtx + idx);
      }
    } else if (op == 0x90u) {
      const uint32_t cnt = (vc / 3u) * 3u;
      for (uint32_t i = 0; i < cnt; ++i) iDst[idxPos++] = static_cast<uint16_t>(baseVtx + i);
    } else if (op == 0x98u) {
      for (uint32_t i = 2; i < vc; ++i) {
        iDst[idxPos++] = static_cast<uint16_t>(baseVtx + ((i & 1u) ? i - 1u : i - 2u));
        iDst[idxPos++] = static_cast<uint16_t>(baseVtx + ((i & 1u) ? i - 2u : i - 1u));
        iDst[idxPos++] = static_cast<uint16_t>(baseVtx + i);
      }
    } else if (op == 0xA0u) {
      for (uint32_t i = 2; i < vc; ++i) {
        iDst[idxPos++] = static_cast<uint16_t>(baseVtx);
        iDst[idxPos++] = static_cast<uint16_t>(baseVtx + i - 1u);
        iDst[idxPos++] = static_cast<uint16_t>(baseVtx + i);
      }
    } else if (op == 0x80u) {
      for (uint32_t i = 0; i + 3u < vc; i += 4u) {
        iDst[idxPos++] = static_cast<uint16_t>(baseVtx + i);
        iDst[idxPos++] = static_cast<uint16_t>(baseVtx + i + 1u);
        iDst[idxPos++] = static_cast<uint16_t>(baseVtx + i + 2u);
        iDst[idxPos++] = static_cast<uint16_t>(baseVtx + i);
        iDst[idxPos++] = static_cast<uint16_t>(baseVtx + i + 2u);
        iDst[idxPos++] = static_cast<uint16_t>(baseVtx + i + 3u);
      }
    }
    baseVtx += vc;
    off = nextOff;
  }

  const size_t vAligned = (vBytes + 15u) & ~size_t(15u);
  const size_t iAligned = (iBytes + 3u) & ~size_t(3u);
  if (vAligned > DirectState::kStaticDlVboCap || iAligned > DirectState::kStaticDlIboCap) return false;
  if (g_st.threaded) {
    if (!g_st.persistent || !g_st.staticDlVboPtr || !g_st.staticDlIboPtr) return false;
    if (g_st.dlCache.size() >= 2048 || g_st.staticDlVboPos + vAligned > DirectState::kStaticDlVboCap ||
        g_st.staticDlIboPos + iAligned > DirectState::kStaticDlIboCap) {
      // The current producer slot is not included in wait_gpu_idle().
      if (g_st.frameSlots[g_st.prodFrameIdx].hasStaticDlDraw) {
        g_st.pendingClearDlCache = true;
        return false;
      }
      flush_batch();
      wait_gpu_idle();
      g_st.dlCache.clear(); g_st.dlCacheBytes = 0;
      g_st.staticDlVboPos = 0; g_st.staticDlIboPos = 0;
      g_st.frameSlots[g_st.prodFrameIdx].staticDlVboFlushStart = 0;
      g_st.frameSlots[g_st.prodFrameIdx].staticDlIboFlushStart = 0;
      cmd_write(g_st.frameSlots[g_st.prodFrameIdx], CmdOp::ClearDlCache);
    }
    dl.vboOff = g_st.staticDlVboPos; dl.iboOff = g_st.staticDlIboPos;
    g_st.staticDlVboPos += vAligned; g_st.staticDlIboPos += iAligned;
    std::memcpy(g_st.staticDlVboPtr + dl.vboOff, vDst, vBytes);
    std::memcpy(g_st.staticDlIboPtr + dl.iboOff, iDst, iBytes);
    dl.vtxCount = totalVtx; dl.indexCount = static_cast<GLsizei>(idxPos); dl.bytes = vBytes + iBytes;
    g_st.dlCacheBytes += dl.bytes;
    auto [ins, _] = g_st.dlCache.emplace(dlKey, dl);
    draw_prim_core(GX_TRIANGLES, fmt, 0, nullptr, 0, nullptr, 0, &ins->second);
    return true;
  }
  auto& g = g_st.gl;
  if (g_st.dlCache.size() >= 2048 || g_st.staticDlVboPos + vAligned > DirectState::kStaticDlVboCap ||
      g_st.staticDlIboPos + iAligned > DirectState::kStaticDlIboCap) {
    clear_dl_cache();
  }
  if (!ensure_static_dl_buffers()) return false;
  dl.vboOff = g_st.staticDlVboPos;
  dl.iboOff = g_st.staticDlIboPos;
  g_st.staticDlVboPos += vAligned;
  g_st.staticDlIboPos += iAligned;
  if (g_st.staticDlVboPtr && g_st.staticDlIboPtr) {
    std::memcpy(g_st.staticDlVboPtr + dl.vboOff, vDst, vBytes);
    std::memcpy(g_st.staticDlIboPtr + dl.iboOff, iDst, iBytes);
  } else {
    g.BindBuffer(kGL_ARRAY_BUFFER, g_st.staticDlVbo);
    if (void* vp = g.MapBufferRange(kGL_ARRAY_BUFFER, static_cast<GLintptr>(dl.vboOff), static_cast<GLsizeiptr>(vBytes),
                                    kGL_MAP_WRITE_BIT | kGL_MAP_UNSYNCHRONIZED_BIT)) {
      std::memcpy(vp, vDst, vBytes);
      g.UnmapBuffer(kGL_ARRAY_BUFFER);
    } else {
      g.BufferSubData(kGL_ARRAY_BUFFER, static_cast<GLintptr>(dl.vboOff), static_cast<GLsizeiptr>(vBytes), vDst);
    }
    bind_ibo(g_st.staticDlIbo);
    if (void* ip = g.MapBufferRange(kGL_ELEMENT_ARRAY_BUFFER, static_cast<GLintptr>(dl.iboOff), static_cast<GLsizeiptr>(iBytes),
                                    kGL_MAP_WRITE_BIT | kGL_MAP_UNSYNCHRONIZED_BIT)) {
      std::memcpy(ip, iDst, iBytes);
      g.UnmapBuffer(kGL_ELEMENT_ARRAY_BUFFER);
    } else {
      g.BufferSubData(kGL_ELEMENT_ARRAY_BUFFER, static_cast<GLintptr>(dl.iboOff), static_cast<GLsizeiptr>(iBytes), iDst);
    }
    const auto slot = g_st.ringIdx;
    g.BindBuffer(kGL_ARRAY_BUFFER, g_st.vbos[slot]);
    bind_ibo(g_st.ibos[slot]);
  }

  dl.vtxCount = totalVtx;
  dl.indexCount = static_cast<GLsizei>(idxPos);
  dl.bytes = vBytes + iBytes;
  g_st.dlCacheBytes += dl.bytes;
  auto [ins, _] = g_st.dlCache.emplace(dlKey, dl);
  draw_prim_core(GX_TRIANGLES, fmt, 0, nullptr, 0, nullptr, 0, &ins->second);
  return true;
}

#endif // DUSK_GX_GLES_TEXTURES

} // namespace aurora::gx::gles_direct
