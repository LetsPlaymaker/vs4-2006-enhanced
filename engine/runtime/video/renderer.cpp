// SPDX-License-Identifier: GPL-3.0-or-later

#include "video/renderer.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "os/activity.h"
#include "os/display.h"
#include "os/notice.h"
#include "os/thread_stats.h"
#include "os/utf8.h"
#include "video/d3d.h"
#include "video/tev_config.h"

// SPIR-V, compiled from shaders/ at build time.
#include "blit_frag.h"
#include "present_frag.h"
#include "color_frag.h"
#include "copy_frag.h"
#include "fullscreen_vert.h"
#include "sample_frag.h"
#include "tev_frag.h"
#include "tev_frag_early.h"
#include "tev_frag_spec.h"
#include "tev_frag_spec_early.h"
#include "tev_vert.h"
#include "tev_vert_compact.h"

// The same shaders in the Metal Shading Language (see VS4E_METAL_SHADERS).
#ifdef VS4E_METAL_SHADERS
extern const unsigned char kTevVertMsl[];
extern const std::size_t kTevVertMsl_size;
extern const unsigned char kTevVertCompactMsl[];
extern const std::size_t kTevVertCompactMsl_size;
extern const unsigned char kTevFragMsl[];
extern const std::size_t kTevFragMsl_size;
extern const unsigned char kTevFragEarlyMsl[];
extern const std::size_t kTevFragEarlyMsl_size;
extern const unsigned char kFullscreenVertMsl[];
extern const std::size_t kFullscreenVertMsl_size;
extern const unsigned char kCopyFragMsl[];
extern const std::size_t kCopyFragMsl_size;
extern const unsigned char kColorFragMsl[];
extern const std::size_t kColorFragMsl_size;
extern const unsigned char kBlitFragMsl[];
extern const std::size_t kBlitFragMsl_size;
extern const unsigned char kPresentFragMsl[];
extern const std::size_t kPresentFragMsl_size;
extern const unsigned char kSampleFragMsl[];
extern const std::size_t kSampleFragMsl_size;
#define VS4E_MSL(name) name##Msl, name##Msl_size
#else
#define VS4E_MSL(name) nullptr, 0
#endif
#ifdef VS4E_HLSL_SHADERS
extern const unsigned char kTevVertHlsl[];
extern const std::size_t kTevVertHlsl_size;
extern const unsigned char kTevVertCompactHlsl[];
extern const std::size_t kTevVertCompactHlsl_size;
extern const unsigned char kTevFragHlsl[];
extern const std::size_t kTevFragHlsl_size;
extern const unsigned char kTevFragEarlyHlsl[];
extern const std::size_t kTevFragEarlyHlsl_size;
extern const unsigned char kFullscreenVertHlsl[];
extern const std::size_t kFullscreenVertHlsl_size;
extern const unsigned char kCopyFragHlsl[];
extern const std::size_t kCopyFragHlsl_size;
extern const unsigned char kColorFragHlsl[];
extern const std::size_t kColorFragHlsl_size;
extern const unsigned char kBlitFragHlsl[];
extern const std::size_t kBlitFragHlsl_size;
extern const unsigned char kPresentFragHlsl[];
extern const std::size_t kPresentFragHlsl_size;
extern const unsigned char kSampleFragHlsl[];
extern const std::size_t kSampleFragHlsl_size;
extern const unsigned char kTevFragSpecHlsl[];
extern const std::size_t kTevFragSpecHlsl_size;
extern const unsigned char kTevFragSpecEarlyHlsl[];
extern const std::size_t kTevFragSpecEarlyHlsl_size;
#define VS4E_HLSL(name) name##Hlsl, name##Hlsl_size
#else
#define VS4E_HLSL(name) nullptr, 0
#endif
#define VS4E_SHADER(name) ShaderCode{name, sizeof(name), VS4E_MSL(name), VS4E_HLSL(name)}

namespace video {

namespace {

constexpr SDL_GPUTextureFormat kColorFormat = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
constexpr SDL_GPUTextureFormat kDepthFormat = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;

// GX blend factors (see gx::PipelineKey) for the source and destination.
constexpr SDL_GPUBlendFactor kSrcFactor[8] = {
    SDL_GPU_BLENDFACTOR_ZERO,      SDL_GPU_BLENDFACTOR_ONE,       SDL_GPU_BLENDFACTOR_DST_COLOR,
    SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_COLOR, SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
    SDL_GPU_BLENDFACTOR_DST_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA};
constexpr SDL_GPUBlendFactor kDstFactor[8] = {
    SDL_GPU_BLENDFACTOR_ZERO,      SDL_GPU_BLENDFACTOR_ONE,       SDL_GPU_BLENDFACTOR_SRC_COLOR,
    SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR, SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
    SDL_GPU_BLENDFACTOR_DST_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA};

u32 field(u32 v, u32 shift, u32 count) { return (v >> shift) & ((1u << count) - 1); }

u64 now_ns() {
  return static_cast<u64>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

struct FullscreenUniforms {
  float rect[4];
  float z[4];
};

struct CopyUniforms {
  float pixel[4];
  u32 params[4];
  u32 filter[4];
};

}  // namespace

// ---- FrameQueue ------------------------------------------------------------------------------

void FrameQueue::submit(std::unique_ptr<gx::Frame> frame) {
  std::lock_guard lock(mutex_);
  frames_.push_back(std::move(frame));
  pending_.store(frames_.size(), std::memory_order_release);
  cv_.notify_all();
}

void FrameQueue::wait_for_room() {
  if (pending_.load(std::memory_order_acquire) < max_pending_) return;
  std::unique_lock lock(mutex_);
  if (frames_.size() < max_pending_) return;
  os::g_guest_wait.set("waiting for the renderer to take a frame");
  cv_.wait(lock, [this] { return frames_.size() < max_pending_; });
  os::g_guest_wait.set(nullptr);
}

std::unique_ptr<gx::Frame> FrameQueue::recycle() {
  std::lock_guard lock(mutex_);
  if (free_.empty()) return nullptr;
  auto frame = std::move(free_.back());
  free_.pop_back();
  return frame;
}

void FrameQueue::give_back(std::unique_ptr<gx::Frame> frame) {
  std::lock_guard lock(mutex_);
  if (free_.size() < 4) free_.push_back(std::move(frame));
}

std::unique_ptr<gx::Frame> FrameQueue::pop(int timeout_ms) {
  std::unique_lock lock(mutex_);
  if (!cv_.wait_for(lock, std::chrono::milliseconds(timeout_ms), [this] { return !frames_.empty(); })) return nullptr;
  auto frame = std::move(frames_.front());
  frames_.pop_front();
  pending_.store(frames_.size(), std::memory_order_release);
  cv_.notify_all();
  return frame;
}

// ---- Setup -----------------------------------------------------------------------------------

Renderer::Renderer() = default;

Renderer::~Renderer() {
  if (!device_) return;
  SDL_WaitForGPUIdle(device_);
  release_video();
  if (video_area_pipeline_) SDL_ReleaseGPUGraphicsPipeline(device_, video_area_pipeline_);
  stop_specialised_shaders();
  frame_fences_.clear();
  running_.clear();
  for (auto& [h, t] : textures_) SDL_ReleaseGPUTexture(device_, t.texture);
  for (PooledTexture& t : texture_pool_) SDL_ReleaseGPUTexture(device_, t.texture);
  for (auto& [k, p] : tev_pipelines_) SDL_ReleaseGPUGraphicsPipeline(device_, p);
  for (auto& [k, p] : clear_pipelines_) SDL_ReleaseGPUGraphicsPipeline(device_, p);
  for (auto& [k, s] : samplers_) SDL_ReleaseGPUSampler(device_, s);
  for (SDL_GPUGraphicsPipeline* p : {copy_pipeline_, present_pipeline_, present_area_pipeline_, capture_pipeline_, read_color_pipeline_,
                                     read_depth_pipeline_})
    if (p) SDL_ReleaseGPUGraphicsPipeline(device_, p);
  for (SDL_GPUShader* s : {tev_vs_, tev_vs_compact_, tev_fs_, tev_fs_early_, fullscreen_vs_, copy_fs_, color_fs_, blit_fs_, present_fs_, sample_fs_})
    if (s) SDL_ReleaseGPUShader(device_, s);
  for (SDL_GPUSampler* s : {linear_, nearest_})
    if (s) SDL_ReleaseGPUSampler(device_, s);
  for (SDL_GPUTexture* t : {efb_color_, efb_depth_, white_, read_color_, read_depth_})
    if (t) SDL_ReleaseGPUTexture(device_, t);
  if (vertex_buffer_) SDL_ReleaseGPUBuffer(device_, vertex_buffer_);
  if (index_buffer_) SDL_ReleaseGPUBuffer(device_, index_buffer_);
  if (rebind_buffer_) SDL_ReleaseGPUBuffer(device_, rebind_buffer_);
  if (transfer_) SDL_ReleaseGPUTransferBuffer(device_, transfer_);
  poll_reads(true);
  for (SDL_GPUTransferBuffer* b : read_buffers_) SDL_ReleaseGPUTransferBuffer(device_, b);
  if (window_) SDL_ReleaseWindowFromGPUDevice(device_, window_);
  SDL_DestroyGPUDevice(device_);
}

const char* Renderer::driver() const { return device_ ? SDL_GetGPUDeviceDriver(device_) : "none"; }

u64 Renderer::live_texture_bytes() const {
  u64 bytes = 0;
  for (const auto& [handle, t] : textures_) {
    for (u32 l = 0, w = t.width, h = t.height; l < std::max(t.levels, 1u); ++l) {
      bytes += u64{w} * h * 4;
      w = std::max(1u, w / 2);
      h = std::max(1u, h / 2);
    }
  }
  return bytes;
}

SDL_GPUShader* Renderer::shader(const ShaderCode& code, bool fragment, u32 samplers, u32 uniforms) {
  SDL_GPUShaderCreateInfo info{};
  if (msl_) {
    info.code = code.msl;
    info.code_size = code.msl_size;
    info.entrypoint = "main0";  // SPIRV-Cross's name for main
    info.format = SDL_GPU_SHADERFORMAT_MSL;
  } else if (dxbc_) {
    std::vector<u8> dxbc;
    std::string why;
    if (!code.hlsl || !compile_hlsl(std::string(reinterpret_cast<const char*>(code.hlsl), code.hlsl_size),
                                    fragment ? "ps_5_1" : "vs_5_1", {}, shader_cache_, &dxbc, &why)) {
      std::fprintf(stderr, "[video] shader for Direct3D: %s\n", why.c_str());
      return nullptr;
    }
    info.code = dxbc.data();
    info.code_size = dxbc.size();
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_DXBC;
    info.stage = fragment ? SDL_GPU_SHADERSTAGE_FRAGMENT : SDL_GPU_SHADERSTAGE_VERTEX;
    info.num_samplers = samplers;
    info.num_uniform_buffers = uniforms;
    return SDL_CreateGPUShader(device_, &info);
  } else {
    info.code = reinterpret_cast<const Uint8*>(code.spirv);
    info.code_size = code.spirv_size;
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_SPIRV;
  }
  info.stage = fragment ? SDL_GPU_SHADERSTAGE_FRAGMENT : SDL_GPU_SHADERSTAGE_VERTEX;
  info.num_samplers = samplers;
  info.num_uniform_buffers = uniforms;
  return SDL_CreateGPUShader(device_, &info);
}

bool Renderer::init(SDL_Window* window, u32 scale, std::string* error) {
  const char* debug_env = std::getenv("VS4E_GPU_DEBUG");
  const bool debug = debug_env && *debug_env && *debug_env != '0';
  // Vulkan (SPIR-V) or Direct3D 12 (DXBC, Windows), the one asked for first
  // and the other when it cannot be had; Metal (MSL) on macOS.
  auto create = [&](const char* name, bool spirv, bool dxbc, bool msl) {
    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, debug);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, spirv);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_DXBC_BOOLEAN, dxbc);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_MSL_BOOLEAN, msl);
    if (name) SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, name);
    SDL_GPUDevice* device = SDL_CreateGPUDeviceWithProperties(props);
    SDL_DestroyProperties(props);
    return device;
  };
  std::string why;
#ifdef VS4E_HLSL_SHADERS
  for (int attempt = 0; attempt < 2 && !device_; ++attempt) {
    const bool d3d = (api_ == GraphicsApi::Direct3D12) == (attempt == 0);
    device_ = d3d ? create("direct3d12", false, true, false) : create("vulkan", true, false, false);
    if (!device_) why += std::string(why.empty() ? "" : "; ") + (d3d ? "Direct3D 12: " : "Vulkan: ") + SDL_GetError();
  }
#else
  bool msl = false;
#ifdef VS4E_METAL_SHADERS
  msl = true;
#endif
  device_ = create(nullptr, true, false, msl);
  if (!device_) why = SDL_GetError();
#endif
  if (!device_) {
    *error = "could not create a GPU device (Vulkan, Direct3D 12 or Metal is required): " + why;
    return false;
  }
  msl_ = SDL_GetGPUShaderFormats(device_) == SDL_GPU_SHADERFORMAT_MSL ||
         !(SDL_GetGPUShaderFormats(device_) & (SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXBC));
  dxbc_ = std::string(SDL_GetGPUDeviceDriver(device_)) == "direct3d12";
  if (dxbc_) {
    SDL_GPUBufferCreateInfo info{SDL_GPU_BUFFERUSAGE_VERTEX, 256, 0};
    rebind_buffer_ = SDL_CreateGPUBuffer(device_, &info);
  }
  free_memory_ = os::free_graphics_memory();
  if (window) {
    if (!SDL_ClaimWindowForGPUDevice(device_, window)) {
      *error = std::string("could not use the window for rendering: ") + SDL_GetError();
      return false;
    }
    window_ = window;
    SDL_SetGPUSwapchainParameters(device_, window_, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_VSYNC);
  }
  set_scale(scale);
  if (!resize_efb(gx::kEfbWidth)) {
    *error = std::string("could not create the EFB: ") + SDL_GetError();
    return false;
  }
  SDL_GPUTextureCreateInfo t{};
  t.type = SDL_GPU_TEXTURETYPE_2D;
  t.format = kColorFormat;
  t.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
  t.width = t.height = 1;
  t.layer_count_or_depth = 1;
  t.num_levels = 1;
  white_ = SDL_CreateGPUTexture(device_, &t);
  if (!white_) {
    *error = std::string("could not create a texture: ") + SDL_GetError();
    return false;
  }

  tev_vs_ = shader(VS4E_SHADER(kTevVert), false, 0, 0);
  tev_vs_compact_ = shader(VS4E_SHADER(kTevVertCompact), false, 0, 0);
  tev_fs_ = shader(VS4E_SHADER(kTevFrag), true, 8, 2);
  tev_fs_early_ = shader(VS4E_SHADER(kTevFragEarly), true, 8, 2);
  fullscreen_vs_ = shader(VS4E_SHADER(kFullscreenVert), false, 0, 1);
  copy_fs_ = shader(VS4E_SHADER(kCopyFrag), true, 1, 1);
  color_fs_ = shader(VS4E_SHADER(kColorFrag), true, 0, 1);
  blit_fs_ = shader(VS4E_SHADER(kBlitFrag), true, 1, 0);
  sample_fs_ = shader(VS4E_SHADER(kSampleFrag), true, 1, 0);
  present_fs_ = shader(VS4E_SHADER(kPresentFrag), true, 1, 1);
  if (!tev_vs_ || !tev_vs_compact_ || !tev_fs_ || !tev_fs_early_ || !fullscreen_vs_ || !copy_fs_ || !color_fs_ || !blit_fs_ || !sample_fs_ ||
      !present_fs_) {
    *error = std::string("could not create shaders: ") + SDL_GetError();
    return false;
  }

  SDL_GPUSamplerCreateInfo s{};
  s.min_filter = s.mag_filter = SDL_GPU_FILTER_LINEAR;
  s.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
  s.address_mode_u = s.address_mode_v = s.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  linear_ = SDL_CreateGPUSampler(device_, &s);
  s.min_filter = s.mag_filter = SDL_GPU_FILTER_NEAREST;
  nearest_ = SDL_CreateGPUSampler(device_, &s);

  // Fullscreen pipelines (copies into RGBA8 textures, presenting).
  auto fullscreen_pipeline = [&](SDL_GPUShader* fs, SDL_GPUTextureFormat format) {
    SDL_GPUColorTargetDescription target{};
    target.format = format;
    SDL_GPUGraphicsPipelineCreateInfo p{};
    p.vertex_shader = fullscreen_vs_;
    p.fragment_shader = fs;
    p.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    p.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    p.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    p.target_info.color_target_descriptions = &target;
    p.target_info.num_color_targets = 1;
    return SDL_CreateGPUGraphicsPipeline(device_, &p);
  };
  copy_pipeline_ = fullscreen_pipeline(copy_fs_, kColorFormat);
  capture_pipeline_ = fullscreen_pipeline(blit_fs_, kColorFormat);
  video_area_pipeline_ = fullscreen_pipeline(present_fs_, kColorFormat);
  if (window_) {
    present_pipeline_ = fullscreen_pipeline(blit_fs_, SDL_GetGPUSwapchainTextureFormat(device_, window_));
    present_area_pipeline_ = fullscreen_pipeline(present_fs_, SDL_GetGPUSwapchainTextureFormat(device_, window_));
  }
  read_color_pipeline_ = fullscreen_pipeline(sample_fs_, kColorFormat);
  read_depth_pipeline_ = fullscreen_pipeline(sample_fs_, SDL_GPU_TEXTUREFORMAT_R32_FLOAT);
  if (!copy_pipeline_ || !capture_pipeline_ || (window_ && (!present_pipeline_ || !present_area_pipeline_)) || !read_color_pipeline_ ||
      !read_depth_pipeline_) {
    *error = std::string("could not create pipelines: ") + SDL_GetError();
    return false;
  }

  // The white texture: upload one pixel.
  SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
  SDL_GPUTransferBufferCreateInfo tb{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, 4, 0};
  SDL_GPUTransferBuffer* one = SDL_CreateGPUTransferBuffer(device_, &tb);
  std::memset(SDL_MapGPUTransferBuffer(device_, one, false), 0xFF, 4);
  SDL_UnmapGPUTransferBuffer(device_, one);
  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
  SDL_GPUTextureTransferInfo src{one, 0, 1, 1};
  SDL_GPUTextureRegion dst{};
  dst.texture = white_;
  dst.w = dst.h = dst.d = 1;
  SDL_UploadToGPUTexture(copy, &src, &dst, false);
  SDL_EndGPUCopyPass(copy);
  SDL_SubmitGPUCommandBuffer(cmd);
  SDL_ReleaseGPUTransferBuffer(device_, one);
  return true;
}

void Renderer::set_scale(u32 scale) { requested_scale_ = std::clamp(scale, 1u, kMaxScale); }

void Renderer::set_anisotropy(u32 anisotropy) { anisotropy_ = std::clamp(anisotropy, 1u, 16u); }

void Renderer::set_vsync(bool vsync) {
  if (!window_) return;
  SDL_GPUPresentMode mode = SDL_GPU_PRESENTMODE_VSYNC;
  if (!vsync) {
    mode = SDL_WindowSupportsGPUPresentMode(device_, window_, SDL_GPU_PRESENTMODE_MAILBOX) ? SDL_GPU_PRESENTMODE_MAILBOX
           : SDL_WindowSupportsGPUPresentMode(device_, window_, SDL_GPU_PRESENTMODE_IMMEDIATE)
               ? SDL_GPU_PRESENTMODE_IMMEDIATE
               : SDL_GPU_PRESENTMODE_VSYNC;
  }
  SDL_SetGPUSwapchainParameters(device_, window_, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode);
}

u32 Renderer::window_format() const {
  return window_ ? static_cast<u32>(SDL_GetGPUSwapchainTextureFormat(device_, window_)) : SDL_GPU_TEXTUREFORMAT_INVALID;
}

bool Renderer::resize_efb(u32 width) {
  // The EFB is (re)created at the internal resolution and the frame's width;
  // its contents are lost (the next frame draws them again).
  const u32 wanted = requested_scale_;
  u32 scale = std::min(wanted, max_scale_);
  // No larger than half the graphics memory that was free at the start
  // allows: per pixel of the EFB its colour and depth (8 bytes) and the
  // game's copies of it (Virtua Striker 4: two XFBs, two at half size and a
  // small one, about 10 bytes), rounded up to 20.
  constexpr u64 kBytesPerPixel = 20;
  while (scale > 1 && free_memory_ &&
         u64{width} * scale * gx::kEfbHeight * scale * kBytesPerPixel > free_memory_ / 2)
    --scale;
  if (efb_color_ && efb_depth_ && width == efb_logical_width_ && scale == scale_) return true;
  end_pass();
  efb_logical_width_ = width;
  efb_initialised_ = false;
  // Out of graphics memory at this resolution: the next smaller one, and
  // that stays the limit (the player is told once).
  for (u32 s = scale; s >= 1; --s) {
    if (efb_color_) SDL_ReleaseGPUTexture(device_, efb_color_);
    if (efb_depth_) SDL_ReleaseGPUTexture(device_, efb_depth_);
    scale_ = s;
    efb_width_ = width * s;
    efb_height_ = gx::kEfbHeight * s;
    SDL_GPUTextureCreateInfo t{};
    t.type = SDL_GPU_TEXTURETYPE_2D;
    t.format = kColorFormat;
    t.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    t.width = efb_width_;
    t.height = efb_height_;
    t.layer_count_or_depth = 1;
    t.num_levels = 1;
    efb_color_ = SDL_CreateGPUTexture(device_, &t);
    t.format = kDepthFormat;
    t.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    efb_depth_ = SDL_CreateGPUTexture(device_, &t);
    if (efb_color_ && efb_depth_) break;
    std::fprintf(stderr, "[video] no EFB at %ux internal resolution: %s\n", s, SDL_GetError());
    if (s == 1) return false;
    max_scale_ = s - 1;
  }
  // Once for each resolution asked for.
  if (scale_ < wanted && wanted != told_scale_) {
    told_scale_ = wanted;
    std::fprintf(stderr, "[video] %ux internal resolution asked for, %ux drawn (free graphics memory %llu MB)\n", wanted,
                 scale_, static_cast<unsigned long long>(free_memory_ >> 20));
    os::notify_player("The graphics card has too little free memory for " + std::to_string(wanted) +
                      "\xC3\x97 internal resolution: the game is drawn at " + std::to_string(scale_) + "\xC3\x97.");
  }
  return true;
}

// ---- Pipelines and samplers ------------------------------------------------------------------

SDL_GPUGraphicsPipeline* Renderer::tev_pipeline(gx::PipelineKey key) {
  if (auto it = tev_pipelines_.find(key.bits); it != tev_pipelines_.end()) return it->second;
  const u32 k = key.bits;
  SDL_GPUGraphicsPipeline* pipeline = make_tev_pipeline(k, field(k, 22, 1) ? tev_fs_early_ : tev_fs_);
  if (!pipeline) std::fprintf(stderr, "[video] pipeline %08X: %s\n", k, SDL_GetError());
  tev_pipelines_.emplace(key.bits, pipeline);
  if (pipeline && !pipeline_list_.empty()) {
    // Rare (a few dozen keys per game): remembered at once, so that a crash
    // or a closed console loses none.
    if (std::FILE* f = os::fopen_utf8(pipeline_list_, "ab")) {
      std::fprintf(f, "%08X\n", k);
      std::fclose(f);
    }
  }
  return pipeline;
}

SDL_GPUGraphicsPipeline* Renderer::make_tev_pipeline(u32 k, SDL_GPUShader* fs) const {

  // Whole vertices or compact ones, with the first two texture coordinates
  // (gx::PipelineKey::kWideVertices).
  const bool wide = k & gx::PipelineKey::kWideVertices;
  SDL_GPUVertexBufferDescription vb{0, gx::PipelineKey{k}.vertex_size(), SDL_GPU_VERTEXINPUTRATE_VERTEX, 0};
  SDL_GPUVertexAttribute attrs[11];
  attrs[0] = {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(gx::Vertex, pos)};
  attrs[1] = {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, offsetof(gx::Vertex, color)};
  attrs[2] = {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, offsetof(gx::Vertex, color) + 4};
  for (u32 i = 0; i < (wide ? 8u : 2u); ++i)
    attrs[3 + i] = {3 + i, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, static_cast<u32>(offsetof(gx::Vertex, tex) + 12 * i)};

  SDL_GPUColorTargetDescription target{};
  target.format = kColorFormat;
  SDL_GPUColorTargetBlendState& b = target.blend_state;
  b.enable_blend = field(k, 0, 1);
  b.src_color_blendfactor = kSrcFactor[field(k, 1, 3)];
  b.dst_color_blendfactor = kDstFactor[field(k, 4, 3)];
  b.src_alpha_blendfactor = kSrcFactor[field(k, 7, 3)];
  b.dst_alpha_blendfactor = kDstFactor[field(k, 10, 3)];
  b.color_blend_op = field(k, 13, 1) ? SDL_GPU_BLENDOP_REVERSE_SUBTRACT : SDL_GPU_BLENDOP_ADD;
  b.alpha_blend_op = field(k, 14, 1) ? SDL_GPU_BLENDOP_REVERSE_SUBTRACT : SDL_GPU_BLENDOP_ADD;
  b.enable_color_write_mask = true;
  b.color_write_mask = (field(k, 15, 1) ? (SDL_GPU_COLORCOMPONENT_R | SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B) : 0) |
                       (field(k, 16, 1) ? SDL_GPU_COLORCOMPONENT_A : 0);

  SDL_GPUGraphicsPipelineCreateInfo p{};
  p.vertex_shader = wide ? tev_vs_ : tev_vs_compact_;
  p.fragment_shader = fs;
  p.vertex_input_state = {&vb, 1, attrs, wide ? 11u : 5u};
  p.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
  p.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
  p.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;  // culled on the CPU
  p.rasterizer_state.enable_depth_clip = true;
  p.depth_stencil_state.enable_depth_test = field(k, 17, 1);
  p.depth_stencil_state.compare_op = static_cast<SDL_GPUCompareOp>(SDL_GPU_COMPAREOP_NEVER + field(k, 18, 3));
  p.depth_stencil_state.enable_depth_write = field(k, 17, 1) && field(k, 21, 1);
  if (k & gx::PipelineKey::kDstAlphaPass) {
    // The constant alpha alone, for the pixels the colour pass drew: no
    // blending, and the depth that pass wrote is matched rather than tested
    // again (the same test would now fail where it passed).
    b.enable_blend = false;
    b.color_write_mask = SDL_GPU_COLORCOMPONENT_A;
    if (p.depth_stencil_state.enable_depth_write) p.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_EQUAL;
    p.depth_stencil_state.enable_depth_write = false;
  }
  p.target_info.color_target_descriptions = &target;
  p.target_info.num_color_targets = 1;
  p.target_info.depth_stencil_format = kDepthFormat;
  p.target_info.has_depth_stencil_target = true;
  return SDL_CreateGPUGraphicsPipeline(device_, &p);
}

u32 Renderer::prebuild_pipelines(const std::string& shipped, const std::string& remembered) {
  std::vector<u32> keys;
  for (const std::string* path : {&shipped, &remembered}) {
    if (path->empty()) continue;
    std::FILE* f = os::fopen_utf8(*path, "rb");
    if (!f) continue;
    char line[64];
    while (std::fgets(line, sizeof line, f)) {
      char* end = nullptr;
      const unsigned long k = std::strtoul(line, &end, 16);
      if (end == line || k >= (1ul << 26)) continue;  // comments, blank lines, nonsense
      keys.push_back(static_cast<u32>(k));
    }
    std::fclose(f);
  }
  std::sort(keys.begin(), keys.end());
  keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
  u32 made = 0;
  for (u32 k : keys) {
    if (tev_pipelines_.count(k)) continue;
    if (tev_pipeline({k})) ++made;
  }
  // Set after the build, so that keys read from the lists aren't appended
  // again; the remembered list is rewritten here without duplicates.
  pipeline_list_ = remembered;
  if (!remembered.empty()) {
    std::vector<u32> all;
    for (const auto& [k, p] : tev_pipelines_)
      if (p) all.push_back(k);
    std::sort(all.begin(), all.end());
    std::string text = "# TEV pipeline keys this PC has needed, made at start-up (safe to delete)\n";
    char buf[16];
    for (u32 k : all) {
      std::snprintf(buf, sizeof buf, "%08X\n", k);
      text += buf;
    }
    if (std::FILE* f = os::fopen_utf8(remembered, "wb")) {
      std::fwrite(text.data(), 1, text.size(), f);
      std::fclose(f);
    }
  }
  return made;
}

// ---- Specialised TEV shaders (video/tev_config.h) ---------------------------------------------

struct Renderer::SpecJob {
  u32 spec, pipeline_key;
  TevConfig config;
  bool early;
};

void Renderer::start_specialised_shaders(const std::string& list) {
  const char* off = std::getenv("VS4E_NO_SPEC");
  if (msl_ || (off && *off && *off != '0') || spec_on_) return;
  spec_on_ = true;
  // The configurations the game is known to use, first (in the background).
  u32 listed = 0;
  if (std::FILE* f = list.empty() ? nullptr : os::fopen_utf8(list, "rb")) {
    std::string line;
    for (int ch; (ch = std::fgetc(f)) != EOF;) {
      if (ch != '\n') {
        line += static_cast<char>(ch);
        continue;
      }
      u32 key = 0;
      TevConfig c;
      if (!line.empty() && line[0] != '#' && parse_tev_config_line(line, &key, &c)) {
        ask_spec(spec_index(c, field(key, 22, 1)), key);
        ++listed;
      }
      line.clear();
    }
    std::fclose(f);
  }
  if (listed) std::fprintf(stderr, "[video] specialised TEV shaders: %u listed, made in the background\n", listed);
  spec_thread_ = std::thread([this] { spec_loop(); });
}

u32 Renderer::spec_index(const TevConfig& c, bool early) {
  const u64 h = c.hash() ^ (early ? 1 : 0);
  auto [from, to] = spec_lookup_.equal_range(h);
  for (auto it = from; it != to; ++it)
    if (spec_entries_[it->second].early == early && spec_entries_[it->second].config == c) return it->second;
  const u32 index = static_cast<u32>(spec_entries_.size());
  spec_entries_.push_back({c, early});
  spec_lookup_.emplace(h, index);
  return index;
}

void Renderer::ask_spec(u32 spec, u32 pipeline_key) {
  const u64 key = (u64{spec} << 32) | pipeline_key;
  if (!spec_asked_.insert(key).second) return;
  auto job = std::make_unique<SpecJob>();
  job->spec = spec;
  job->pipeline_key = pipeline_key;
  job->config = spec_entries_[spec].config;
  job->early = spec_entries_[spec].early;
  {
    std::lock_guard lock(spec_mutex_);
    spec_queue_.push_back(std::move(job));
  }
  spec_cv_.notify_one();
}

void Renderer::spec_loop() {
  os::name_this_thread("shaders");
  // Below the game's threads: on a PC with few cores the first start makes
  // hundreds of pipelines (the driver keeps them on disk for the next ones).
  SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
  bool hurried = false;
  const auto start = std::chrono::steady_clock::now();
  u32 made = 0;
  bool reported = false;
  for (;;) {
    if (const bool hurry = spec_hurry_.load(std::memory_order_relaxed); hurry != hurried) {
      hurried = hurry;
      SDL_SetCurrentThreadPriority(hurry ? SDL_THREAD_PRIORITY_NORMAL : SDL_THREAD_PRIORITY_LOW);
    }
    std::unique_ptr<SpecJob> job;
    {
      std::unique_lock lock(spec_mutex_);
      spec_working_ = false;
      if (spec_queue_.empty() && !reported && made) {
        reported = true;
        std::fprintf(stderr, "[video] specialised TEV shaders: the first %u pipelines made (%.1f s)\n", made,
                     std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
      }
      spec_cv_.wait(lock, [this] { return spec_stop_ || !spec_queue_.empty(); });
      if (spec_stop_) return;
      job = std::move(spec_queue_.front());
      spec_queue_.pop_front();
      spec_working_ = true;
    }
    SDL_GPUShader*& fs = spec_shaders_[job->spec];
#ifdef VS4E_HLSL_SHADERS
    if (!fs && dxbc_) {
      // Direct3D: the HLSL with the constants as SPIRV-Cross's macros,
      // compiled (~50 ms) or from the cache.
      std::vector<std::pair<std::string, std::string>> defines;
      char value[16];
      for (std::size_t i = 0; i < TevConfig::kWords; ++i) {
        std::snprintf(value, sizeof value, "0x%Xu", job->config.words[i]);
        defines.emplace_back("SPIRV_CROSS_CONSTANT_ID_" + std::to_string(i), value);
      }
      const std::string source = job->early ? std::string(reinterpret_cast<const char*>(kTevFragSpecEarlyHlsl), kTevFragSpecEarlyHlsl_size)
                                            : std::string(reinterpret_cast<const char*>(kTevFragSpecHlsl), kTevFragSpecHlsl_size);
      std::vector<u8> dxbc;
      std::string why;
      if (compile_hlsl(source, "ps_5_1", defines, shader_cache_, &dxbc, &why)) {
        SDL_GPUShaderCreateInfo info{};
        info.code = dxbc.data();
        info.code_size = dxbc.size();
        info.entrypoint = "main";
        info.format = SDL_GPU_SHADERFORMAT_DXBC;
        info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
        info.num_samplers = 8;
        info.num_uniform_buffers = 2;
        fs = SDL_CreateGPUShader(device_, &info);
      } else {
        std::fprintf(stderr, "[video] specialised shader %u for Direct3D: %s\n", job->spec, why.c_str());
      }
    }
#endif
    if (!fs && !dxbc_) {
      const std::vector<u32> code = job->early
                                        ? specialise_tev_spirv(kTevFragSpecEarly, sizeof(kTevFragSpecEarly) / 4, job->config)
                                        : specialise_tev_spirv(kTevFragSpec, sizeof(kTevFragSpec) / 4, job->config);
      if (!code.empty()) {
        SDL_GPUShaderCreateInfo info{};
        info.code = reinterpret_cast<const Uint8*>(code.data());
        info.code_size = code.size() * 4;
        info.entrypoint = "main";
        info.format = SDL_GPU_SHADERFORMAT_SPIRV;
        info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
        info.num_samplers = 8;
        info.num_uniform_buffers = 2;
        fs = SDL_CreateGPUShader(device_, &info);
      }
    }
    SDL_GPUGraphicsPipeline* pipeline = fs ? make_tev_pipeline(job->pipeline_key, fs) : nullptr;
    if (!pipeline) std::fprintf(stderr, "[video] specialised pipeline %u/%08X failed: %s\n", job->spec, job->pipeline_key, SDL_GetError());
    ++made;
    std::lock_guard lock(spec_mutex_);
    spec_made_.emplace_back((u64{job->spec} << 32) | job->pipeline_key, pipeline);
    spec_working_ = false;
  }
}

u32 Renderer::specialised_pending() {
  std::lock_guard lock(spec_mutex_);
  return static_cast<u32>(spec_queue_.size()) + (spec_working_ ? 1 : 0);
}

void Renderer::stop_specialised_shaders() {
  if (!spec_thread_.joinable()) return;
  {
    std::lock_guard lock(spec_mutex_);
    spec_stop_ = true;
  }
  spec_cv_.notify_all();
  spec_thread_.join();
  for (auto& [key, p] : spec_made_) spec_pipelines_[key] = p;
  spec_made_.clear();
  for (auto& [key, p] : spec_pipelines_)
    if (p) SDL_ReleaseGPUGraphicsPipeline(device_, p);
  spec_pipelines_.clear();
  for (auto& [spec, sh] : spec_shaders_)
    if (sh) SDL_ReleaseGPUShader(device_, sh);
  spec_shaders_.clear();
}

SDL_GPUGraphicsPipeline* Renderer::specialised_pipeline(const gx::Frame& f, const gx::DrawState& s) {
  const bool collect = !tev_collect_path_.empty();
  if (!spec_on_ && !collect) return nullptr;
  if (s.uniforms >= frame_spec_.size()) frame_spec_.resize(f.uniforms.size(), {-2, -2});
  const u32 k = s.pipeline.bits;
  const bool early = field(k, 22, 1);
  int& spec = frame_spec_[s.uniforms][early ? 1 : 0];
  if (spec == -2) {
    const TevConfig config = tev_config(f.uniforms[s.uniforms]);
    spec = spec_on_ ? static_cast<int>(spec_index(config, early)) : -1;
    if (collect) {
      std::string line = tev_config_line(k, config);
      if (tev_collected_.insert(line).second) {
        if (std::FILE* file = os::fopen_utf8(tev_collect_path_, "ab")) {
          std::fprintf(file, "%s\n", line.c_str());
          std::fclose(file);
        }
      }
    }
  }
  if (spec < 0) return nullptr;
  const u64 key = (u64{static_cast<u32>(spec)} << 32) | k;
  if (auto it = spec_pipelines_.find(key); it != spec_pipelines_.end()) return it->second;
  ask_spec(static_cast<u32>(spec), k);
  return nullptr;
}

SDL_GPUGraphicsPipeline* Renderer::clear_pipeline(bool color, bool alpha, bool depth) {
  const u32 key = u32{color} | (u32{alpha} << 1) | (u32{depth} << 2);
  if (auto it = clear_pipelines_.find(key); it != clear_pipelines_.end()) return it->second;
  SDL_GPUColorTargetDescription target{};
  target.format = kColorFormat;
  target.blend_state.enable_color_write_mask = true;
  target.blend_state.color_write_mask =
      (color ? (SDL_GPU_COLORCOMPONENT_R | SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B) : 0) |
      (alpha ? SDL_GPU_COLORCOMPONENT_A : 0);
  SDL_GPUGraphicsPipelineCreateInfo p{};
  p.vertex_shader = fullscreen_vs_;
  p.fragment_shader = color_fs_;
  p.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
  p.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
  p.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
  p.depth_stencil_state.enable_depth_test = depth;
  p.depth_stencil_state.enable_depth_write = depth;
  p.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_ALWAYS;
  p.target_info.color_target_descriptions = &target;
  p.target_info.num_color_targets = 1;
  p.target_info.depth_stencil_format = kDepthFormat;
  p.target_info.has_depth_stencil_target = true;
  SDL_GPUGraphicsPipeline* pipeline = SDL_CreateGPUGraphicsPipeline(device_, &p);
  clear_pipelines_.emplace(key, pipeline);
  return pipeline;
}

SDL_GPUSampler* Renderer::sampler(u32 mode0, u32 mode1, bool native_lod) {
  // Mip levels chosen as at the game's resolution: the internal resolution's
  // finer pixels would choose them log2(scale) levels lower.
  const u32 mip = field(mode0, 5, 2);
  const u32 lod_scale = native_lod && mip != 0 ? scale_ : 1;
  // Anisotropic filtering (the player's setting) for the game's linear,
  // mipmapped textures: the pitch, the advertising boards seen at an angle.
  const u32 aniso = mip != 0 && field(mode0, 7, 1) ? anisotropy_ : 1;
  const u64 key = (u64{mode0 & 0x1FFFFF} << 16) | (mode1 & 0xFFFF) | (u64{lod_scale} << 40) | (u64{aniso} << 48);
  if (auto it = samplers_.find(key); it != samplers_.end()) return it->second;
  auto wrap = [](u32 w) {
    return w == 0 ? SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE
                  : w == 2 ? SDL_GPU_SAMPLERADDRESSMODE_MIRRORED_REPEAT : SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
  };
  SDL_GPUSamplerCreateInfo s{};
  s.address_mode_u = wrap(field(mode0, 0, 2));
  s.address_mode_v = wrap(field(mode0, 2, 2));
  s.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  s.mag_filter = field(mode0, 4, 1) ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
  s.min_filter = field(mode0, 7, 1) ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
  s.mipmap_mode = mip == 2 ? SDL_GPU_SAMPLERMIPMAPMODE_LINEAR : SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
  s.mip_lod_bias = static_cast<float>(static_cast<s8>(field(mode0, 9, 8))) / 32.0f + std::log2(static_cast<float>(lod_scale));
  if (mip == 0) {
    s.min_lod = s.max_lod = 0.0f;
  } else {
    s.min_lod = static_cast<float>(field(mode1, 0, 8)) / 16.0f;
    s.max_lod = static_cast<float>(field(mode1, 8, 8)) / 16.0f;
  }
  if (aniso > 1) {
    s.enable_anisotropy = true;
    s.max_anisotropy = static_cast<float>(aniso);
  }
  SDL_GPUSampler* sampler = SDL_CreateGPUSampler(device_, &s);
  samplers_.emplace(key, sampler);
  return sampler;
}

// ---- Rendering -------------------------------------------------------------------------------

bool Renderer::grow_buffer(SDL_GPUBuffer*& buffer, u32& capacity, u32 needed, u32 usage) {
  if (needed <= capacity && buffer) return true;
  if (buffer) SDL_ReleaseGPUBuffer(device_, buffer);
  const u32 size = std::max(needed, capacity * 2);
  SDL_GPUBufferCreateInfo info{usage, size, 0};
  buffer = SDL_CreateGPUBuffer(device_, &info);
  capacity = buffer ? size : 0;  // tried again with the next frame
  return buffer != nullptr;
}

bool Renderer::upload(SDL_GPUCommandBuffer* cmd, const gx::Frame& f) {
  // VS4E_TEXTURE_DUMP=<dir>: each decoded texture's first level, as the GPU
  // gets it (for finding a picture that goes missing).
  static const char* texture_dump = std::getenv("VS4E_TEXTURE_DUMP");
  if (texture_dump) {
    for (const gx::TextureUpload& up : f.uploads) {
      Image img{up.width, up.height, {}};
      const u8* src = f.texels.data() + up.offset;
      img.rgba.assign(src, src + std::size_t{up.width} * up.height * 4);
      write_png(std::string(texture_dump) + "/tex_" + std::to_string(up.handle) + "_" + std::to_string(up.width) + "x" +
                    std::to_string(up.height) + ".png",
                img);
    }
  }
  const u32 vbytes = static_cast<u32>(f.vertices.size());
  const u32 ibytes = static_cast<u32>(f.indices.size() * sizeof(u32));
  const u32 tbytes = static_cast<u32>(f.texels.size());
  const u32 cbytes = static_cast<u32>(carried_texels_.size());
  // Direct3D 12 copies a texture from a buffer directly only from an offset
  // that is a multiple of 512, with rows a multiple of 256 bytes apart,
  // unless the device can do without (D3D12 Options13, which SDL cannot ask
  // older Windows for); else SDL goes a slower way. There each level is
  // laid out so after the indices.
  struct Level {
    const u8* src;
    u32 at, w, h, pitch;  // pitch in bytes
  };
  const bool align = dxbc_;
  std::vector<Level> levels;
  u32 abytes = 0;
  if (align) {
    u32 at = vbytes + ibytes;
    const auto lay_out = [&](const gx::TextureUpload& up, const u8* texels) {
      const u8* src = texels + up.offset;
      for (u32 l = 0, w = up.width, h = up.height; l < up.levels; ++l) {
        at = (at + 511) & ~511u;
        const u32 pitch = (w * 4 + 255) & ~255u;
        levels.push_back({src, at, w, h, pitch});
        at += pitch * h;
        src += std::size_t{w} * h * 4;
        w = std::max(1u, w / 2);
        h = std::max(1u, h / 2);
      }
    };
    for (const gx::TextureUpload& up : carried_uploads_) lay_out(up, carried_texels_.data());
    for (const gx::TextureUpload& up : f.uploads) lay_out(up, f.texels.data());
    abytes = at - (vbytes + ibytes);
  }
  const u32 total = vbytes + ibytes + (align ? abytes : tbytes + cbytes);
  if (total == 0) return true;

  if (total > transfer_capacity_) {
    if (transfer_) SDL_ReleaseGPUTransferBuffer(device_, transfer_);
  poll_reads(true);
    const u32 size = std::max(total, transfer_capacity_ * 2);
    SDL_GPUTransferBufferCreateInfo info{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, size, 0};
    transfer_ = SDL_CreateGPUTransferBuffer(device_, &info);
    transfer_capacity_ = transfer_ ? size : 0;  // tried again with the next frame
    if (!transfer_) return false;
  }
  if (vbytes && !grow_buffer(vertex_buffer_, vertex_capacity_, vbytes, SDL_GPU_BUFFERUSAGE_VERTEX)) return false;
  if (ibytes && !grow_buffer(index_buffer_, index_capacity_, ibytes, SDL_GPU_BUFFERUSAGE_INDEX)) return false;

  auto* dst = static_cast<u8*>(SDL_MapGPUTransferBuffer(device_, transfer_, true));
  if (!dst) return false;
  std::memcpy(dst, f.vertices.data(), vbytes);
  std::memcpy(dst + vbytes, f.indices.data(), ibytes);
  if (align) {
    for (const Level& lv : levels)
      for (u32 y = 0; y < lv.h; ++y) std::memcpy(dst + lv.at + y * lv.pitch, lv.src + std::size_t{y} * lv.w * 4, lv.w * 4);
  } else {
    std::memcpy(dst + vbytes + ibytes, f.texels.data(), tbytes);
    if (cbytes) std::memcpy(dst + vbytes + ibytes + tbytes, carried_texels_.data(), cbytes);
  }
  SDL_UnmapGPUTransferBuffer(device_, transfer_);

  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
  if (vbytes) {
    SDL_GPUTransferBufferLocation src{transfer_, 0};
    SDL_GPUBufferRegion region{vertex_buffer_, 0, vbytes};
    SDL_UploadToGPUBuffer(copy, &src, &region, true);
  }
  if (ibytes) {
    SDL_GPUTransferBufferLocation src{transfer_, vbytes};
    SDL_GPUBufferRegion region{index_buffer_, 0, ibytes};
    SDL_UploadToGPUBuffer(copy, &src, &region, true);
  }
  // Textures carried from frames that could not be drawn first (their
  // texels follow this frame's), then this frame's.
  std::size_t next_level = 0;
  const auto make_texture = [&](const gx::TextureUpload& up, u32 texels_at) {
    SDL_GPUTexture* tex = pooled_texture(up.width, up.height, up.levels);
    const bool reused = tex != nullptr;
    if (!tex) {
      SDL_GPUTextureCreateInfo t{};
      t.type = SDL_GPU_TEXTURETYPE_2D;
      t.format = kColorFormat;
      t.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
      t.width = up.width;
      t.height = up.height;
      t.layer_count_or_depth = 1;
      t.num_levels = up.levels;
      tex = SDL_CreateGPUTexture(device_, &t);
    }
    if (!tex) {
      if (align) next_level += up.levels;
      return;
    }
    u32 offset = texels_at + static_cast<u32>(up.offset);
    for (u32 l = 0, w = up.width, h = up.height; l < up.levels; ++l) {
      SDL_GPUTextureTransferInfo src{transfer_, offset, w, h};
      if (align) {  // laid out above, in this order
        const Level& lv = levels[next_level++];
        src.offset = lv.at;
        src.pixels_per_row = lv.pitch / 4;
      }
      SDL_GPUTextureRegion region{};
      region.texture = tex;
      region.mip_level = l;
      region.w = w;
      region.h = h;
      region.d = 1;
      // A reused texture gets new memory if the GPU might still be reading
      // it (cycle, with the first level only: cycling replaces all of them).
      SDL_UploadToGPUTexture(copy, &src, &region, reused && l == 0);
      offset += w * h * 4;
      w = std::max(1u, w / 2);
      h = std::max(1u, h / 2);
    }
    textures_[up.handle] = {tex, up.width, up.height, up.levels, true};
  };
  for (const gx::TextureUpload& up : carried_uploads_) make_texture(up, vbytes + ibytes + tbytes);
  for (const gx::TextureUpload& up : f.uploads) make_texture(up, vbytes + ibytes);
  carried_uploads_.clear();
  carried_texels_.clear();
  SDL_EndGPUCopyPass(copy);
  return true;
}

void Renderer::begin_efb(SDL_GPUCommandBuffer* cmd) {
  if (pass_ && pass_is_efb_) return;
  end_pass();
  SDL_GPUColorTargetInfo color{};
  color.texture = efb_color_;
  color.load_op = efb_initialised_ ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR;
  color.clear_color = {0, 0, 0, 1};
  color.store_op = SDL_GPU_STOREOP_STORE;
  SDL_GPUDepthStencilTargetInfo depth{};
  depth.texture = efb_depth_;
  depth.load_op = efb_initialised_ ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR;
  depth.clear_depth = 1.0f;
  depth.store_op = SDL_GPU_STOREOP_STORE;
  depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
  depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
  efb_initialised_ = true;
  pass_ = SDL_BeginGPURenderPass(cmd, &color, 1, &depth);
  pass_is_efb_ = true;
  bound_pipeline_ = nullptr;
  bound_vertex_size_ = 0;
  pushed_uniforms_ = ~0u;
  scissor_valid_ = false;
  samplers_bound_ = false;
  SDL_GPUViewport vp{0, 0, static_cast<float>(efb_width_), static_cast<float>(efb_height_), 0.0f, 1.0f};
  SDL_SetGPUViewport(pass_, &vp);
  if (vertex_buffer_) {
    SDL_GPUBufferBinding vb{vertex_buffer_, 0};
    SDL_BindGPUVertexBuffers(pass_, 0, &vb, 1);
  }
  if (index_buffer_) {
    SDL_GPUBufferBinding ib{index_buffer_, 0};
    SDL_BindGPUIndexBuffer(pass_, &ib, SDL_GPU_INDEXELEMENTSIZE_32BIT);
  }
  const float host[4] = {static_cast<float>(scale_), static_cast<float>((efb_logical_width_ - gx::kEfbWidth) / 2), 0, 0};
  SDL_PushGPUFragmentUniformData(cmd, 1, host, sizeof(host));
  colour_pass_ = false;
}

void Renderer::set_scissor(int x, int y, int w, int h) {
  if (scissor_valid_ && x == scissor_[0] && y == scissor_[1] && w == scissor_[2] && h == scissor_[3]) return;
  const SDL_Rect scissor{x, y, w, h};
  SDL_SetGPUScissor(pass_, &scissor);
  scissor_[0] = x;
  scissor_[1] = y;
  scissor_[2] = w;
  scissor_[3] = h;
  scissor_valid_ = true;
}

void Renderer::end_pass() {
  if (pass_) SDL_EndGPURenderPass(pass_);
  pass_ = nullptr;
  pass_is_efb_ = false;
}

void Renderer::draw(const gx::Frame& f, const gx::DrawCmd& d) {
  const gx::DrawState& s = f.states[d.state];
  SDL_GPUGraphicsPipeline* pipeline = tev_pipeline(s.pipeline);
  if (!pipeline) {
    ++frame_counts_.no_pipeline;
    return;
  }
  ++spec_stats_.draws;
  if (SDL_GPUGraphicsPipeline* spec = specialised_pipeline(f, s)) {
    pipeline = spec;
    ++spec_stats_.specialised;
  }
  ++frame_counts_.draws;
  frame_counts_.indices += d.index_count;
  if (pipeline != bound_pipeline_) {
    SDL_BindGPUGraphicsPipeline(pass_, pipeline);
    bound_pipeline_ = pipeline;
  }
  if (rebind_buffer_ && vertex_buffer_ && s.pipeline.vertex_size() != bound_vertex_size_) {
    const SDL_GPUBufferBinding other{rebind_buffer_, 0}, vb{vertex_buffer_, 0};
    SDL_BindGPUVertexBuffers(pass_, 0, &other, 1);
    SDL_BindGPUVertexBuffers(pass_, 0, &vb, 1);
    bound_vertex_size_ = s.pipeline.vertex_size();
  }
  set_scissor(s.scissor[0] * static_cast<int>(scale_), s.scissor[1] * static_cast<int>(scale_),
              s.scissor[2] * static_cast<int>(scale_), s.scissor[3] * static_cast<int>(scale_));

  SDL_GPUTextureSamplerBinding bindings[8];
  for (u32 i = 0; i < 8; ++i) {
    const gx::TextureBinding& t = s.textures[i];
    auto it = t.texture ? textures_.find(t.texture) : textures_.end();
    bindings[i].texture = it != textures_.end() && it->second.texture ? it->second.texture : white_;
    if (t.texture && bindings[i].texture == white_) ++frame_counts_.missing_textures;
    bindings[i].sampler = sampler(t.mode0, t.mode1, t.native_lod);
    if (!bindings[i].sampler) bindings[i].sampler = linear_;
  }
  if (!samplers_bound_) {
    SDL_BindGPUFragmentSamplers(pass_, 0, bindings, 8);
    samplers_bound_ = true;
  } else {
    // Runs of the slots this draw reads (texture 0: the TEV does not read it).
    for (u32 i = 0; i < 8;) {
      if (!s.textures[i].texture) {
        ++i;
        continue;
      }
      u32 end = i + 1;
      while (end < 8 && s.textures[end].texture) ++end;
      SDL_BindGPUFragmentSamplers(pass_, i, bindings + i, end - i);
      i = end;
    }
  }
  if (s.uniforms != pushed_uniforms_) {
    SDL_PushGPUFragmentUniformData(cmd_, 0, &f.uniforms[s.uniforms],
                                   sizeof(gx::PixelUniforms));
    pushed_uniforms_ = s.uniforms;
  }
  if (!(s.pipeline.bits & gx::PipelineKey::kDstAlphaTwoPass)) {
    set_colour_pass(false);
    SDL_DrawGPUIndexedPrimitives(pass_, d.index_count, 1, d.first_index, static_cast<Sint32>(d.base_vertex), 0);
    return;
  }
  // Destination alpha with blending (gx::PipelineKey): the colour, blended
  // with the TEV's alpha, then the constant alpha.
  set_colour_pass(true);
  SDL_DrawGPUIndexedPrimitives(pass_, d.index_count, 1, d.first_index, static_cast<Sint32>(d.base_vertex), 0);
  SDL_GPUGraphicsPipeline* alpha_pass = tev_pipeline({s.pipeline.bits | gx::PipelineKey::kDstAlphaPass});
  if (!alpha_pass) return;
  SDL_BindGPUGraphicsPipeline(pass_, alpha_pass);
  bound_pipeline_ = alpha_pass;
  set_colour_pass(false);
  SDL_DrawGPUIndexedPrimitives(pass_, d.index_count, 1, d.first_index, static_cast<Sint32>(d.base_vertex), 0);
}

void Renderer::set_colour_pass(bool on) {
  if (on == colour_pass_) return;
  const float host[4] = {static_cast<float>(scale_), static_cast<float>((efb_logical_width_ - gx::kEfbWidth) / 2),
                         on ? 1.0f : 0.0f, 0};
  SDL_PushGPUFragmentUniformData(cmd_, 1, host, sizeof(host));
  colour_pass_ = on;
}

void Renderer::clear(const gx::ClearCmd& c) {
  SDL_GPUGraphicsPipeline* pipeline = clear_pipeline(c.color, c.alpha, c.depth);
  if (!pipeline) return;
  SDL_BindGPUGraphicsPipeline(pass_, pipeline);
  bound_pipeline_ = pipeline;
  set_scissor(static_cast<int>(c.x * scale_), static_cast<int>(c.y * scale_), static_cast<int>(c.width * scale_),
              static_cast<int>(c.height * scale_));
  SDL_GPUCommandBuffer* cmd = cmd_;
  const FullscreenUniforms vs{{0, 0, 1, 1}, {c.z, 0, 0, 0}};
  SDL_PushGPUVertexUniformData(cmd, 0, &vs, sizeof(vs));
  const float color[4] = {static_cast<float>(c.rgba & 0xFF) / 255.0f, static_cast<float>((c.rgba >> 8) & 0xFF) / 255.0f,
                          static_cast<float>((c.rgba >> 16) & 0xFF) / 255.0f, static_cast<float>(c.rgba >> 24) / 255.0f};
  SDL_PushGPUFragmentUniformData(cmd, 0, color, sizeof(color));
  pushed_uniforms_ = ~0u;
  SDL_DrawGPUPrimitives(pass_, 3, 1, 0, 0);
}

void Renderer::copy(SDL_GPUCommandBuffer* cmd, const gx::CopyCmd& c) {
  end_pass();
  const u32 w = c.width * scale_, h = c.height * scale_;
  Texture& dst = textures_[c.dest];
  if (!dst.texture || dst.width != w || dst.height != h) {
    if (dst.texture) SDL_ReleaseGPUTexture(device_, dst.texture);
    SDL_GPUTextureCreateInfo t{};
    t.type = SDL_GPU_TEXTURETYPE_2D;
    t.format = kColorFormat;
    t.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    t.width = w;
    t.height = h;
    t.layer_count_or_depth = 1;
    t.num_levels = 1;
    dst = {SDL_CreateGPUTexture(device_, &t), w, h};
    if (!dst.texture) {  // out of GPU memory: draws that read the copy get white
      textures_.erase(c.dest);
      return;
    }
  }

  SDL_GPUColorTargetInfo target{};
  target.texture = dst.texture;
  target.load_op = SDL_GPU_LOADOP_DONT_CARE;
  target.store_op = SDL_GPU_STOREOP_STORE;
  SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &target, 1, nullptr);
  SDL_BindGPUGraphicsPipeline(pass, copy_pipeline_);
  SDL_GPUTextureSamplerBinding src{c.depth ? efb_depth_ : efb_color_, c.depth ? nearest_ : linear_};
  SDL_BindGPUFragmentSamplers(pass, 0, &src, 1);

  const float ew = static_cast<float>(efb_logical_width_), eh = gx::kEfbHeight;
  const FullscreenUniforms vs{{c.src_x / ew, c.src_y / eh, (c.src_x + c.src_width) / ew, (c.src_y + c.src_height) / eh},
                              {0, 0, 0, 0}};
  SDL_PushGPUVertexUniformData(cmd, 0, &vs, sizeof(vs));
  CopyUniforms fs{};
  fs.pixel[0] = 1.0f / static_cast<float>(efb_height_);
  fs.pixel[1] = c.clamp_top ? (c.src_y + 0.5f) / eh : 0.0f;
  fs.pixel[2] = c.clamp_bottom ? (c.src_y + c.src_height - 0.5f) / eh : 1.0f;
  fs.pixel[3] = 1.0f / c.gamma;
  fs.params[0] = static_cast<u32>(c.format);
  fs.params[1] = (c.depth ? 1u : 0u) | (c.intensity ? 2u : 0u) | (c.efb_has_alpha ? 4u : 0u) | (c.gamma != 1.0f ? 8u : 0u);
  fs.filter[0] = c.filter[0];
  fs.filter[1] = c.filter[1];
  fs.filter[2] = c.filter[2];
  SDL_PushGPUFragmentUniformData(cmd, 0, &fs, sizeof(fs));
  SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
  SDL_EndGPURenderPass(pass);
}

void Renderer::present(SDL_GPUCommandBuffer* cmd, const Texture* xfb, float aspect) {
  SDL_GPUTexture* swapchain = nullptr;
  Uint32 sw = 0, sh = 0;
  os::g_main_activity.set("waiting for the window's next image");
  const bool acquired = SDL_WaitAndAcquireGPUSwapchainTexture(cmd, window_, &swapchain, &sw, &sh);
  os::g_main_activity.set("drawing a frame");
  if (!acquired || !swapchain) return;
  if (overlay_) overlay_->prepare(cmd);
  SDL_GPUColorTargetInfo target{};
  target.texture = swapchain;
  target.load_op = SDL_GPU_LOADOP_CLEAR;
  target.clear_color = {0, 0, 0, 1};
  target.store_op = SDL_GPU_STOREOP_STORE;
  SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &target, 1, nullptr);
  if (xfb) {
    // Letterbox to the XFB's aspect ratio.
    float w = static_cast<float>(sw), h = static_cast<float>(sh);
    if (w > h * aspect) w = h * aspect;
    else h = w / aspect;
    SDL_GPUViewport vp{(static_cast<float>(sw) - w) / 2, (static_cast<float>(sh) - h) / 2, w, h, 0, 1};
    SDL_SetGPUViewport(pass, &vp);
    // Smaller than the XFB (a higher internal resolution than the window's):
    // averaged, with the area filter.
    const bool area = area_filter_ && (static_cast<float>(xfb->width) > w * 1.01f || static_cast<float>(xfb->height) > h * 1.01f);
    SDL_BindGPUGraphicsPipeline(pass, area ? present_area_pipeline_ : present_pipeline_);
    SDL_GPUTextureSamplerBinding src{xfb->texture, linear_};
    SDL_BindGPUFragmentSamplers(pass, 0, &src, 1);
    if (area) {
      const float scale[4] = {1.0f / static_cast<float>(xfb->width), 1.0f / static_cast<float>(xfb->height),
                              static_cast<float>(xfb->width) / w, static_cast<float>(xfb->height) / h};
      SDL_PushGPUFragmentUniformData(cmd, 0, scale, sizeof(scale));
    }
    const FullscreenUniforms vs{{0, 0, 1, 1}, {0, 0, 0, 0}};
    SDL_PushGPUVertexUniformData(cmd, 0, &vs, sizeof(vs));
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_GPUViewport all{0, 0, static_cast<float>(sw), static_cast<float>(sh), 0, 1};
    SDL_SetGPUViewport(pass, &all);
  }
  if (overlay_) overlay_->draw(cmd, pass);
  SDL_EndGPURenderPass(pass);
}

u64 Renderer::redraw(u64 at_ns) {
  if (!window_) return 0;
  SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
  if (!cmd) return 0;
  const auto xfb = last_xfb_ ? textures_.find(last_xfb_) : textures_.end();
  present(cmd, xfb != textures_.end() && xfb->second.texture ? &xfb->second : nullptr, last_aspect_);
  // The window's image is ours by now (getting it may have waited for the
  // display): only the submit, which presents it, waits for `at_ns`.
  u64 waited = 0;
  if (const u64 now = now_ns(); at_ns > now) {
    os::g_main_activity.set("waiting to present at the game's retrace");
    waited = at_ns - now;
    SDL_DelayPrecise(waited);
    os::g_main_activity.set("drawing a frame");
  }
  SDL_SubmitGPUCommandBuffer(cmd);
  return waited;
}

void Renderer::capture(SDL_GPUCommandBuffer* cmd, const Texture& xfb) {
  // Copy the XFB (alpha forced to 1) into a download buffer; finish_capture()
  // reads it once the command buffer has run.
  SDL_GPUTextureCreateInfo t{};
  t.type = SDL_GPU_TEXTURETYPE_2D;
  t.format = kColorFormat;
  t.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
  t.width = xfb.width;
  t.height = xfb.height;
  t.layer_count_or_depth = 1;
  t.num_levels = 1;
  SDL_GPUTexture* opaque = SDL_CreateGPUTexture(device_, &t);
  SDL_GPUTransferBufferCreateInfo info{SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, xfb.width * xfb.height * 4, 0};
  SDL_GPUTransferBuffer* download = SDL_CreateGPUTransferBuffer(device_, &info);
  if (!opaque || !download) {
    if (opaque) SDL_ReleaseGPUTexture(device_, opaque);
    if (download) SDL_ReleaseGPUTransferBuffer(device_, download);
    return;
  }

  SDL_GPUColorTargetInfo target{};
  target.texture = opaque;
  target.load_op = SDL_GPU_LOADOP_DONT_CARE;
  target.store_op = SDL_GPU_STOREOP_STORE;
  SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &target, 1, nullptr);
  SDL_BindGPUGraphicsPipeline(pass, capture_pipeline_);
  SDL_GPUTextureSamplerBinding src{xfb.texture, nearest_};
  SDL_BindGPUFragmentSamplers(pass, 0, &src, 1);
  const FullscreenUniforms vs{{0, 0, 1, 1}, {0, 0, 0, 0}};
  SDL_PushGPUVertexUniformData(cmd, 0, &vs, sizeof(vs));
  SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
  SDL_EndGPURenderPass(pass);

  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
  SDL_GPUTextureRegion region{};
  region.texture = opaque;
  region.w = xfb.width;
  region.h = xfb.height;
  region.d = 1;
  SDL_GPUTextureTransferInfo dst{download, 0, xfb.width, xfb.height};
  SDL_DownloadFromGPUTexture(copy, &region, &dst);
  SDL_EndGPUCopyPass(copy);
  SDL_ReleaseGPUTexture(device_, opaque);  // freed once the command buffer is done with it
  capture_ = {download, xfb.width, xfb.height};
}

void Renderer::set_video_capture(u32 width, u32 height) {
  if (width == video_width_ && height == video_height_) return;
  release_video();
  video_width_ = width;
  video_height_ = height;
  if (!width || !height) return;
  SDL_GPUTextureCreateInfo t{};
  t.type = SDL_GPU_TEXTURETYPE_2D;
  t.format = kColorFormat;
  t.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
  t.width = width;
  t.height = height;
  t.layer_count_or_depth = 1;
  t.num_levels = 1;
  video_target_ = SDL_CreateGPUTexture(device_, &t);
  if (!video_target_ || !video_area_pipeline_) {
    std::fprintf(stderr, "[video] no video capture: %s\n", SDL_GetError());
    release_video();
  }
}

void Renderer::release_video() {
  for (VideoRead& v : video_reads_) {
    if (v.fence) SDL_WaitForGPUFences(device_, true, std::array{v.fence.get()}.data(), 1);
    SDL_ReleaseGPUTransferBuffer(device_, v.transfer);
  }
  video_reads_.clear();
  for (SDL_GPUTransferBuffer* b : video_buffers_) SDL_ReleaseGPUTransferBuffer(device_, b);
  video_buffers_.clear();
  if (video_target_) SDL_ReleaseGPUTexture(device_, video_target_);
  video_target_ = nullptr;
  video_width_ = video_height_ = 0;
}

void Renderer::capture_video(SDL_GPUCommandBuffer* cmd, const Texture& xfb, float aspect, u64 number) {
  // At most a few pictures in flight: more and the GPU (or whoever takes
  // them) is behind, and this one is left out.
  constexpr std::size_t kMaxInFlight = 6;
  if (!video_target_ || video_reads_.size() >= kMaxInFlight) return;
  SDL_GPUTransferBuffer* transfer = nullptr;
  if (!video_buffers_.empty()) {
    transfer = video_buffers_.back();
    video_buffers_.pop_back();
  } else {
    SDL_GPUTransferBufferCreateInfo info{SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, video_width_ * video_height_ * 4, 0};
    transfer = SDL_CreateGPUTransferBuffer(device_, &info);
    if (!transfer) return;
  }
  SDL_GPUColorTargetInfo target{};
  target.texture = video_target_;
  target.load_op = SDL_GPU_LOADOP_CLEAR;
  target.clear_color = {0, 0, 0, 1};
  target.store_op = SDL_GPU_STOREOP_STORE;
  SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &target, 1, nullptr);
  // Fitted to the XFB's aspect ratio, as present() does the window's.
  const float sw = static_cast<float>(video_width_), sh = static_cast<float>(video_height_);
  float w = sw, h = sh;
  if (w > h * aspect) w = h * aspect;
  else h = w / aspect;
  SDL_GPUViewport vp{(sw - w) / 2, (sh - h) / 2, w, h, 0, 1};
  SDL_SetGPUViewport(pass, &vp);
  SDL_BindGPUGraphicsPipeline(pass, video_area_pipeline_);
  SDL_GPUTextureSamplerBinding src{xfb.texture, linear_};
  SDL_BindGPUFragmentSamplers(pass, 0, &src, 1);
  const float scale[4] = {1.0f / static_cast<float>(xfb.width), 1.0f / static_cast<float>(xfb.height),
                          std::max(1.0f, static_cast<float>(xfb.width) / w), std::max(1.0f, static_cast<float>(xfb.height) / h)};
  SDL_PushGPUFragmentUniformData(cmd, 0, scale, sizeof(scale));
  const FullscreenUniforms vs{{0, 0, 1, 1}, {0, 0, 0, 0}};
  SDL_PushGPUVertexUniformData(cmd, 0, &vs, sizeof(vs));
  SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
  SDL_EndGPURenderPass(pass);

  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
  SDL_GPUTextureRegion region{};
  region.texture = video_target_;
  region.w = video_width_;
  region.h = video_height_;
  region.d = 1;
  SDL_GPUTextureTransferInfo dst{transfer, 0, video_width_, video_height_};
  SDL_DownloadFromGPUTexture(copy, &region, &dst);
  SDL_EndGPUCopyPass(copy);
  video_reads_.push_back({transfer, nullptr, number});
}

bool Renderer::take_video_frame(Image* image, u64* number, bool wait) {
  if (video_reads_.empty()) return false;
  VideoRead& v = video_reads_.front();
  if (!v.fence) return false;  // not submitted yet
  SDL_GPUFence* fence = v.fence.get();
  if (wait) SDL_WaitForGPUFences(device_, true, &fence, 1);
  else if (!SDL_QueryGPUFence(device_, fence)) return false;
  image->width = video_width_;
  image->height = video_height_;
  image->rgba.resize(std::size_t{video_width_} * video_height_ * 4);
  if (const void* p = SDL_MapGPUTransferBuffer(device_, v.transfer, false)) {
    std::memcpy(image->rgba.data(), p, image->rgba.size());
    SDL_UnmapGPUTransferBuffer(device_, v.transfer);
  }
  *number = v.number;
  video_buffers_.push_back(v.transfer);
  video_reads_.pop_front();
  return true;
}

void Renderer::finish_capture(Image* image) {
  if (!capture_.transfer) return;
  image->width = capture_.width;
  image->height = capture_.height;
  image->rgba.resize(std::size_t{capture_.width} * capture_.height * 4);
  if (const void* p = SDL_MapGPUTransferBuffer(device_, capture_.transfer, false)) {
    std::memcpy(image->rgba.data(), p, image->rgba.size());
    SDL_UnmapGPUTransferBuffer(device_, capture_.transfer);
  }
  SDL_ReleaseGPUTransferBuffer(device_, capture_.transfer);
  capture_ = {};
}

void Renderer::read_efb(SDL_GPUCommandBuffer* cmd, std::shared_ptr<gx::EfbReadback> request) {
  // Sample the EFB at native resolution into a colour target (depth goes to
  // .r of an R32F target), then download it. The request completes once the
  // command buffer has run (poll_reads()).
  const u32 w = gx::kEfbWidth, h = gx::kEfbHeight;
  SDL_GPUTexture*& target = request->depth ? read_depth_ : read_color_;
  if (!target) {
    SDL_GPUTextureCreateInfo t{};
    t.type = SDL_GPU_TEXTURETYPE_2D;
    t.format = request->depth ? SDL_GPU_TEXTUREFORMAT_R32_FLOAT : kColorFormat;
    t.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    t.width = w;
    t.height = h;
    t.layer_count_or_depth = 1;
    t.num_levels = 1;
    target = SDL_CreateGPUTexture(device_, &t);
  }
  // Download buffers are kept for the next readbacks: creating one each time
  // (once a frame on some courses) sometimes stalled the driver for 4-40 ms.
  SDL_GPUTransferBuffer* transfer = nullptr;
  if (!read_buffers_.empty()) {
    transfer = read_buffers_.back();
    read_buffers_.pop_back();
  } else {
    SDL_GPUTransferBufferCreateInfo info{SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, w * h * 4, 0};
    transfer = SDL_CreateGPUTransferBuffer(device_, &info);
  }
  if (!target || !transfer) {
    if (transfer) read_buffers_.push_back(transfer);
    request->complete();  // with no pixels: peeks read zero
    return;
  }

  end_pass();
  SDL_GPUColorTargetInfo color{};
  color.texture = target;
  color.load_op = SDL_GPU_LOADOP_DONT_CARE;
  color.store_op = SDL_GPU_STOREOP_STORE;
  SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &color, 1, nullptr);
  SDL_BindGPUGraphicsPipeline(pass, request->depth ? read_depth_pipeline_ : read_color_pipeline_);
  SDL_GPUTextureSamplerBinding src{request->depth ? efb_depth_ : efb_color_, nearest_};
  SDL_BindGPUFragmentSamplers(pass, 0, &src, 1);
  // The game's part of a wide EFB.
  const float ew = static_cast<float>(efb_logical_width_), side = (ew - static_cast<float>(w)) / 2;
  const FullscreenUniforms vs{{side / ew, 0, (side + static_cast<float>(w)) / ew, 1}, {0, 0, 0, 0}};
  SDL_PushGPUVertexUniformData(cmd, 0, &vs, sizeof(vs));
  SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
  SDL_EndGPURenderPass(pass);

  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
  SDL_GPUTextureRegion region{};
  region.texture = target;
  region.w = w;
  region.h = h;
  region.d = 1;
  SDL_GPUTextureTransferInfo dst{transfer, 0, w, h};
  SDL_DownloadFromGPUTexture(copy, &region, &dst);
  SDL_EndGPUCopyPass(copy);
  unfenced_reads_.push_back({std::move(request), transfer, nullptr});
}

void Renderer::poll_reads(bool wait_all) {
  for (auto it = pending_reads_.begin(); it != pending_reads_.end();) {
    SDL_GPUFence* fence = it->fence.get();
    if (!wait_all && !SDL_QueryGPUFence(device_, fence)) {
      ++it;
      continue;
    }
    if (wait_all) {
      os::g_main_activity.set("waiting for the GPU (readbacks)");
      SDL_WaitForGPUFences(device_, true, &fence, 1);
      os::g_main_activity.set("drawing a frame");
    }
    gx::EfbReadback& r = *it->request;
    // Written once (not cleared first): a readback is 1.3 MB, and some
    // scenes read back several a frame.
    if (r.pixels.empty()) r.pixels = gx::EfbReadback::take_pixels();
    r.pixels.resize(std::size_t{gx::kEfbWidth} * gx::kEfbHeight);
    if (const void* p = SDL_MapGPUTransferBuffer(device_, it->transfer, false)) {
      std::memcpy(r.pixels.data(), p, r.pixels.size() * 4);  // depths: floats (EfbReadback::value())
      SDL_UnmapGPUTransferBuffer(device_, it->transfer);
    } else {
      std::fill(r.pixels.begin(), r.pixels.end(), 0u);
    }
    if (read_buffers_.size() < 4) read_buffers_.push_back(it->transfer);
    else SDL_ReleaseGPUTransferBuffer(device_, it->transfer);
    r.complete();
    it = pending_reads_.erase(it);
  }
}

// A frame that cannot be drawn (the GPU is out of memory, or lost after a
// driver crash or update): its readbacks are answered with nothing, so a
// game waiting for one goes on, and its textures are still freed. After two
// seconds of these, the player is told.
void Renderer::abandon(const gx::Frame& f, const char* why) {
  for (const auto& r : f.readbacks) r->complete();
  // The front end has handed out the new textures' handles: they are made
  // with the next frame that can be drawn (up to a limit), not left white.
  constexpr std::size_t kMaxCarried = std::size_t{256} << 20;
  for (const gx::TextureUpload& up : f.uploads) {
    std::size_t bytes = 0;
    for (u32 l = 0, w = up.width, h = up.height; l < up.levels; ++l, w = std::max(1u, w / 2), h = std::max(1u, h / 2))
      bytes += std::size_t{w} * h * 4;
    if (carried_texels_.size() + bytes > kMaxCarried || up.offset + bytes > f.texels.size()) break;
    gx::TextureUpload carried = up;
    carried.offset = carried_texels_.size();
    carried_texels_.insert(carried_texels_.end(), f.texels.begin() + static_cast<std::ptrdiff_t>(up.offset),
                           f.texels.begin() + static_cast<std::ptrdiff_t>(up.offset + bytes));
    carried_uploads_.push_back(carried);
  }
  for (u32 h : f.releases) {
    if (auto it = textures_.find(h); it != textures_.end()) {
      release_texture(it->second);
      textures_.erase(it);
    }
    std::erase_if(carried_uploads_, [h](const gx::TextureUpload& up) { return up.handle == h; });
  }
  if (++failed_frames_ == 1) std::fprintf(stderr, "[video] %s: %s\n", why, SDL_GetError());
  if (failed_frames_ == 120)
    os::notify_player("The game's picture cannot be drawn (the graphics driver may have crashed or been updated). "
                      "Restart VS4 v.2006 Enhanced; lowering the internal resolution may help.");
}

namespace {

// Fills `dump` from the two readbacks (see EfbDump).
void fill_efb_dump(EfbDump* dump, const gx::EfbReadback& color, const gx::EfbReadback& depth) {
  const u32 w = gx::kEfbWidth, h = gx::kEfbHeight;
  for (Image* img : {&dump->color, &dump->alpha, &dump->depth}) {
    img->width = w;
    img->height = h;
    img->rgba.assign(std::size_t{w} * h * 4, 0);
  }
  for (std::size_t i = 0; i < std::size_t{w} * h; ++i) {
    const u32 c = i < color.pixels.size() ? color.pixels[i] : 0;
    const u8 a = static_cast<u8>(c >> 24);
    const u8 z = static_cast<u8>((i < depth.pixels.size() ? depth.value(i) : 0) >> 16);
    u8* pc = &dump->color.rgba[i * 4];
    pc[0] = static_cast<u8>(c), pc[1] = static_cast<u8>(c >> 8), pc[2] = static_cast<u8>(c >> 16), pc[3] = 255;
    u8* pa = &dump->alpha.rgba[i * 4];
    pa[0] = pa[1] = pa[2] = a, pa[3] = 255;
    u8* pz = &dump->depth.rgba[i * 4];
    pz[0] = pz[1] = pz[2] = z, pz[3] = 255;
  }
}

}  // namespace

void Renderer::render(const gx::Frame& f, Image* capture_image, bool present_xfb, EfbDump* efb_dump) {
  if (!resize_efb(f.efb_width)) return abandon(f, "could not resize the EFB");
  SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
  if (!cmd) return abandon(f, "could not start a frame");
  if (!upload(cmd, f)) {
    SDL_CancelGPUCommandBuffer(cmd);
    return abandon(f, "upload failed");
  }
  failed_frames_ = 0;
  cmd_ = cmd;
  frame_spec_.clear();
  if (spec_on_) {
    std::lock_guard lock(spec_mutex_);
    for (auto& [key, p] : spec_made_) spec_pipelines_[key] = p;
    spec_stats_.ready += static_cast<u32>(spec_made_.size());
    spec_made_.clear();
  }

  std::shared_ptr<gx::EfbReadback> dump_color, dump_depth;
  auto take_efb_dump = [&] {
    dump_color = std::make_shared<gx::EfbReadback>(false, true);
    dump_depth = std::make_shared<gx::EfbReadback>(true, true);
    read_efb(cmd, dump_color);
    read_efb(cmd, dump_depth);
  };

  for (const gx::Command& c : f.commands) {
    switch (c.type) {
      case gx::Command::Type::Draw:
        begin_efb(cmd);
        draw(f, f.draws[c.index]);
        break;
      case gx::Command::Type::Clear:
        begin_efb(cmd);
        clear(f.clears[c.index]);
        break;
      case gx::Command::Type::Copy:
        if (efb_dump && !dump_color && f.xfb && f.copies[c.index].dest == f.xfb && !f.copies[c.index].depth) {
          take_efb_dump();
          efb_dump->before_xfb_copy = true;
        }
        copy(cmd, f.copies[c.index]);
        break;
      case gx::Command::Type::Readback:
        read_efb(cmd, f.readbacks[c.index]);
        break;
    }
  }
  if (efb_dump && !dump_color) take_efb_dump();
  end_pass();
  if (f.dump) {
    std::fprintf(stderr,
                 "[video] frame %llu: %u draws run (%u indices), %u dropped (no pipeline), %u texture bindings "
                 "without their texture (white), %zu clears, %zu copies, %zu uploads, EFB %ux%u scale %u\n",
                 static_cast<unsigned long long>(f.number), frame_counts_.draws, frame_counts_.indices,
                 frame_counts_.no_pipeline, frame_counts_.missing_textures, f.clears.size(), f.copies.size(),
                 f.uploads.size(), efb_logical_width_, gx::kEfbHeight, scale_);
  }
  frame_counts_ = {};

  const auto xfb = f.xfb ? textures_.find(f.xfb) : textures_.end();
  if (xfb != textures_.end() && xfb->second.texture) {
    if (window_ && present_xfb) present(cmd, &xfb->second, f.xfb_aspect);
    if (capture_image) capture(cmd, xfb->second);
    if (video_width_) capture_video(cmd, xfb->second, f.xfb_aspect, f.number);
    last_xfb_ = f.xfb;
    last_aspect_ = f.xfb_aspect;
  }

  // Submit, with a fence: for the downloads recorded, for gpu_load(), and
  // without a window to keep the frames queued for the GPU from piling up
  // (at high internal resolutions each one's descriptor sets and uniform
  // buffers until an allocation in the driver fails). Wait for it if the
  // guest thread is waiting for a readback, or for a screenshot.
  if (SDL_GPUFence* raw = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd)) {
    std::shared_ptr<SDL_GPUFence> fence(raw, [device = device_](SDL_GPUFence* p) { SDL_ReleaseGPUFence(device, p); });
    while (!running_.empty() && SDL_QueryGPUFence(device_, running_.front().get())) running_.pop_front();
    ++gpu_load_.frames;
    if (running_.size() >= 2) ++gpu_load_.behind;
    running_.push_back(fence);
    for (VideoRead& v : video_reads_)
      if (!v.fence) v.fence = fence;
    bool urgent = capture_.transfer != nullptr;
    for (PendingRead& r : unfenced_reads_) {
      urgent = urgent || r.request->urgent;
      r.fence = fence;
      pending_reads_.push_back(std::move(r));
    }
    unfenced_reads_.clear();
    if (urgent) {
      os::g_main_activity.set("waiting for the GPU (a readback)");
      SDL_WaitForGPUFences(device_, true, &raw, 1);
      os::g_main_activity.set("drawing a frame");
    }
    if (capture_image) finish_capture(capture_image);
    if (!window_) {
      constexpr std::size_t kFramesInFlight = 2;
      frame_fences_.push_back(fence);
      while (frame_fences_.size() > kFramesInFlight) {
        SDL_GPUFence* oldest = frame_fences_.front().get();
        os::g_main_activity.set("waiting for the GPU");
        SDL_WaitForGPUFences(device_, true, &oldest, 1);
        os::g_main_activity.set("drawing a frame");
        frame_fences_.pop_front();
      }
    }
  }
  poll_reads(false);
  if (dump_color) {
    if (!dump_color->ready() || !dump_depth->ready()) poll_reads(true);
    fill_efb_dump(efb_dump, *dump_color, *dump_depth);
  }

  for (u32 h : f.releases) {
    if (auto it = textures_.find(h); it != textures_.end()) {
      release_texture(it->second);
      textures_.erase(it);
    }
  }
  ++frames_rendered_;
}

SDL_GPUTexture* Renderer::pooled_texture(u32 width, u32 height, u32 levels) {
  // Released a few frames ago at least, so that the GPU is done with it.
  for (auto it = texture_pool_.begin(); it != texture_pool_.end(); ++it) {
    if (it->width == width && it->height == height && it->levels == levels && it->released + 4 <= frames_rendered_) {
      SDL_GPUTexture* t = it->texture;
      texture_pool_bytes_ -= it->bytes;
      texture_pool_.erase(it);
      return t;
    }
  }
  return nullptr;
}

void Renderer::release_texture(const Texture& t) {
  if (!t.texture) return;
  if (!t.uploaded) {
    SDL_ReleaseGPUTexture(device_, t.texture);
    return;
  }
  const u64 bytes = u64{t.width} * t.height * 4 * 4 / 3;  // with its mipmaps
  texture_pool_.push_back({t.texture, t.width, t.height, t.levels, frames_rendered_, bytes});
  texture_pool_bytes_ += bytes;
  constexpr u64 kPoolBytes = 256ull << 20;
  while (texture_pool_bytes_ > kPoolBytes && !texture_pool_.empty()) {
    SDL_ReleaseGPUTexture(device_, texture_pool_.front().texture);
    texture_pool_bytes_ -= texture_pool_.front().bytes;
    texture_pool_.pop_front();
  }
}

}  // namespace video
