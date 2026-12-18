// SPDX-License-Identifier: GPL-3.0-or-later
//
// The renderer: draws gx::Frames with SDL3's GPU API (Vulkan, or Metal on
// macOS) and shows their external framebuffer in a window.
//
//   * The EFB is a colour + depth render target (640x528, times the
//     internal resolution scale; wider for widescreen, see gx/frame.h).
//   * Draws use one pipeline per blend/depth combination, all with the TEV
//     ubershader (shaders/tev.frag).
//   * EFB copies render into textures the frame's draws can then sample;
//     copies to the XFB are what gets presented.
//
// Rendering happens on the thread that owns the window (the main thread).
// Frames are produced on the guest thread and handed over by FrameQueue.
#pragma once

#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "gx/frame.h"
#include "video/tev_config.h"

struct SDL_Window;
struct SDL_GPUDevice;
struct SDL_GPUTexture;
struct SDL_GPUSampler;
struct SDL_GPUShader;
struct SDL_GPUBuffer;
struct SDL_GPUTransferBuffer;
struct SDL_GPUGraphicsPipeline;
struct SDL_GPUCommandBuffer;
struct SDL_GPURenderPass;
struct SDL_GPUFence;

namespace video {

using namespace gekko;


// An RGBA8 image (screenshots).
struct Image {
  u32 width = 0, height = 0;
  std::vector<u8> rgba;
};

// The EFB itself at one point in a frame (--efb-dump): just before its copy
// to the XFB, or at the end of a frame without one. At native resolution,
// without the widescreen sides; `color` has alpha 255, `alpha` and `depth`
// are grey (depth's top 8 of 24 bits). For telling whether a picture is
// missing from the EFB or only from what is shown.
struct EfbDump {
  Image color, alpha, depth;
  bool before_xfb_copy = false;  // false: taken at the end of the frame
};

// Hands frames from the guest thread to the render thread. wait_for_room()
// blocks while the renderer is `max_pending` frames behind, which paces the
// game.
class FrameQueue final : public gx::FrameOutput {
 public:
  explicit FrameQueue(std::size_t max_pending = 2) : max_pending_(max_pending) {}
  void submit(std::unique_ptr<gx::Frame> frame) override;
  void wait_for_room() override;
  bool has_room() const override { return pending_.load(std::memory_order_acquire) < max_pending_; }
  std::unique_ptr<gx::Frame> recycle() override;
  // Waits up to `timeout_ms` for a frame; returns nullptr if none came.
  std::unique_ptr<gx::Frame> pop(int timeout_ms);
  // Hands a rendered frame back for reuse.
  void give_back(std::unique_ptr<gx::Frame> frame);

 private:
  std::mutex mutex_;
  std::condition_variable cv_;
  std::deque<std::unique_ptr<gx::Frame>> frames_;
  std::vector<std::unique_ptr<gx::Frame>> free_;
  std::size_t max_pending_;
  // frames_.size(), readable without the lock: only the guest thread adds
  // frames, so what it reads is never fewer than there are.
  std::atomic<std::size_t> pending_{0};
};

// Something drawn over the presented picture (the menu).
class Overlay {
 public:
  virtual ~Overlay() = default;
  // Before the window's render pass (uploads).
  virtual void prepare(SDL_GPUCommandBuffer* cmd) = 0;
  // In the window's render pass, over the whole window.
  virtual void draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass) = 0;
};

// A shader as SPIR-V (Vulkan) and, if built with it, the Metal Shading Language.
struct ShaderCode {
  const u32* spirv;
  std::size_t spirv_size;
  const unsigned char* msl;
  std::size_t msl_size;
  const unsigned char* hlsl;  // Direct3D 12 (compiled when the game starts: video/d3d.h)
  std::size_t hlsl_size;
};

// The graphics interface the renderer asks SDL for first; the other is
// tried when it cannot be had (no driver for it). Direct3D 12 only on
// Windows, Metal (macOS) always.
enum class GraphicsApi { Vulkan, Direct3D12 };

class Renderer {
 public:
  Renderer();
  ~Renderer();
  Renderer(const Renderer&) = delete;
  Renderer& operator=(const Renderer&) = delete;

  static constexpr u32 kMaxScale = 8;

  // `window` may be null: frames are then rendered off screen (for
  // screenshots). `scale` is the internal resolution (1 = native).
  // Before init: the interface to ask for first, and where compiled
  // Direct3D shaders are kept (UTF-8).
  void set_graphics_api(GraphicsApi api) { api_ = api; }
  void set_shader_cache(const std::string& dir) { shader_cache_ = dir; }
  bool init(SDL_Window* window, u32 scale, std::string* error);

  // How the graphics card keeps up, since the start: frames rendered, and
  // those at whose submission the two frames before were both still running
  // on the GPU (it is a frame or more behind).
  struct GpuLoad {
    u64 frames = 0, behind = 0;
  };
  GpuLoad gpu_load() const { return gpu_load_; }

  // Changes the internal resolution from the next frame on.
  void set_scale(u32 scale);
  u32 scale() const { return scale_; }
  // Anisotropic filtering for the game's mipmapped textures (1: off, up to 16).
  void set_anisotropy(u32 anisotropy);
  // A window smaller than the picture (a higher internal resolution, for
  // supersampling) averages its pixels instead of sampling them bilinearly.
  void set_area_filter(bool on) { area_filter_ = on; }
  // Waits for the display's refresh to present (else presents at once,
  // tearing if need be).
  void set_vsync(bool vsync);
  // Drawn over every presented frame (nullptr: nothing).
  void set_overlay(Overlay* overlay) { overlay_ = overlay; }

  // Presents the last frame (with the overlay): again, for when the game has
  // shown nothing new for a while, or for the first time after a render()
  // that didn't. With `at_ns` (steady clock), it gets the window's next image,
  // then waits until then to present it; it returns how long it waited (ns).
  u64 redraw(u64 at_ns = 0);

  SDL_GPUDevice* device() const { return device_; }
  u32 window_format() const;  // the window's SDL_GPUTextureFormat

  // Renders a frame and presents its XFB (unless `present` is false: then
  // redraw() presents it). If `capture` is given and the frame has an XFB, it
  // receives the XFB image (at the internal resolution).
  // With `efb`, it also receives the EFB (see EfbDump).
  void render(const gx::Frame& frame, Image* capture = nullptr, bool present = true, EfbDump* efb = nullptr);

  // A video of what is shown (the replays' videos): from now on each frame's
  // XFB is also drawn into a width x height picture (fitted, with black
  // bars; averaged with the area filter) and read back without waiting for
  // the GPU. 0 x 0: none (the pictures not taken yet are dropped).
  void set_video_capture(u32 width, u32 height);
  // The oldest picture read back (RGBA, top row first), with its frame's
  // number; false: none ready. `wait`: waits for the GPU for one.
  bool take_video_frame(Image* image, u64* number, bool wait = false);

  const char* driver() const;

  // Pipelines made ahead: the TEV pipeline keys listed in `shipped` (one hex
  // key per line, measured in play and installed with the game) and in
  // `remembered` (the keys this PC has needed; every key made later is
  // appended there) are built now, at start-up. Made on first use instead,
  // a pipeline can stall a frame by 100 ms and more (the driver compiles the
  // ubershader for that blend and depth state). Returns how many were made.
  u32 prebuild_pipelines(const std::string& shipped, const std::string& remembered);

  // Specialised TEV shaders (video/tev_config.h): their pipelines are made
  // on a thread of their own from now on, first those of the configurations
  // listed in `list` (games/<game>/tev_configs.txt, installed with the game);
  // until a draw's is ready it is drawn with the ubershader.
  // VS4E_NO_SPEC=1: the ubershader only. Not on Metal.
  void start_specialised_shaders(const std::string& list);
  // The specialised pipelines asked for and not made yet.
  u32 specialised_pending();
  // While the player waits for them (at start-up): made at normal priority,
  // not below the game's threads.
  void hurry_specialised_shaders(bool on) { spec_hurry_.store(on, std::memory_order_relaxed); }
  // Collecting the configurations for them (VS4E_COLLECT_TEV): each new
  // "pipeline-key config" line of a draw goes to `path`.
  void collect_tev_configs(const std::string& path) { tev_collect_path_ = path; }
  struct SpecStats {
    u64 draws = 0, specialised = 0;  // draws, and of them with a specialised shader
    u32 ready = 0;                   // pipelines made
  };
  SpecStats spec_stats() const { return spec_stats_; }
  u32 live_textures() const { return static_cast<u32>(textures_.size()); }
  u32 live_pipelines() const { return static_cast<u32>(tev_pipelines_.size() + clear_pipelines_.size()); }
  u64 live_texture_bytes() const;

 private:
  // What became of the current frame's draws (logged for VS4E_GX_DUMP's frame).
  struct FrameCounts {
    u32 draws = 0, indices = 0, no_pipeline = 0, missing_textures = 0;
  };
  FrameCounts frame_counts_;

  struct Texture {
    SDL_GPUTexture* texture = nullptr;
    u32 width = 0, height = 0;  // host size (EFB copies: scaled)
    u32 levels = 1;
    bool uploaded = false;  // a decoded texture (not an EFB copy target)
  };

  SDL_GPUGraphicsPipeline* tev_pipeline(gx::PipelineKey key);
  // A TEV pipeline for key `k` with fragment shader `fs` (any thread).
  SDL_GPUGraphicsPipeline* make_tev_pipeline(u32 k, SDL_GPUShader* fs) const;
  // The specialised pipeline for draw state `s` of frame `f`, or null (not
  // made yet: asked for).
  SDL_GPUGraphicsPipeline* specialised_pipeline(const gx::Frame& f, const gx::DrawState& s);
  // The spec index of configuration `c` (early depth variant or not), a new
  // one if it has none yet.
  u32 spec_index(const TevConfig& c, bool early);
  void ask_spec(u32 spec, u32 pipeline_key);
  void spec_loop();
  void stop_specialised_shaders();
  SDL_GPUGraphicsPipeline* clear_pipeline(bool color, bool alpha, bool depth);
  SDL_GPUSampler* sampler(u32 mode0, u32 mode1, bool native_lod);
  SDL_GPUShader* shader(const ShaderCode& code, bool fragment, u32 samplers, u32 uniforms);
  bool resize_efb(u32 width);
  bool upload(SDL_GPUCommandBuffer* cmd, const gx::Frame& frame);
  void begin_efb(SDL_GPUCommandBuffer* cmd);
  void end_pass();
  // Sets the EFB pass's scissor, unless it is set so already.
  void set_scissor(int x, int y, int w, int h);
  void draw(const gx::Frame& frame, const gx::DrawCmd& d);
  void clear(const gx::ClearCmd& c);
  void copy(SDL_GPUCommandBuffer* cmd, const gx::CopyCmd& c);
  void present(SDL_GPUCommandBuffer* cmd, const Texture* xfb, float aspect);
  void capture(SDL_GPUCommandBuffer* cmd, const Texture& xfb);
  void finish_capture(Image* image);
  // EFB peeks follow the design of Dolphin's FramebufferManager and
  // EFBInterface: depth is scaled by 2^24 and clamped to 24 bits.
  void read_efb(SDL_GPUCommandBuffer* cmd, std::shared_ptr<gx::EfbReadback> request);
  u32 failed_frames_ = 0;  // frames in a row that could not be drawn
  void poll_reads(bool wait_all);
  bool grow_buffer(SDL_GPUBuffer*& buffer, u32& capacity, u32 needed, u32 usage);
  void abandon(const gx::Frame& f, const char* why);
  // New textures of frames that could not be drawn, made with the next one
  // that can (offsets into carried_texels_).
  std::vector<gx::TextureUpload> carried_uploads_;
  std::vector<u8> carried_texels_;

  SDL_Window* window_ = nullptr;
  SDL_GPUDevice* device_ = nullptr;
  bool msl_ = false;  // the device takes MSL, not SPIR-V (Metal)
  bool dxbc_ = false;  // the device takes DXBC (Direct3D 12)
  GraphicsApi api_ = GraphicsApi::Vulkan;
  std::string shader_cache_;
  Overlay* overlay_ = nullptr;
  u32 last_xfb_ = 0;  // texture handle of the last frame presented
  float last_aspect_ = 4.0f / 3.0f;
  u32 scale_ = 1, requested_scale_ = 1;
  u32 max_scale_ = kMaxScale;  // lowered when the graphics memory runs out (resize_efb)
  u64 free_memory_ = 0;        // graphics memory free at the start (0: unknown)
  u32 told_scale_ = 0;         // the resolution the player was last told could not be drawn
  u32 anisotropy_ = 1;
  bool area_filter_ = false;
  u32 efb_logical_width_ = 0;         // in EFB pixels (640, or wider)
  u32 efb_width_ = 0, efb_height_ = 0;  // in host pixels
  SDL_GPUTexture* efb_color_ = nullptr;
  SDL_GPUTexture* efb_depth_ = nullptr;
  bool efb_initialised_ = false;
  SDL_GPUTexture* white_ = nullptr;  // bound where no texture is

  SDL_GPUShader* tev_vs_ = nullptr;
  SDL_GPUShader* tev_vs_compact_ = nullptr;  // for compact vertices (gx::kCompactVertexSize)
  SDL_GPUShader* tev_fs_ = nullptr;
  SDL_GPUShader* tev_fs_early_ = nullptr;
  SDL_GPUShader* fullscreen_vs_ = nullptr;
  SDL_GPUShader* copy_fs_ = nullptr;
  SDL_GPUShader* color_fs_ = nullptr;
  SDL_GPUShader* blit_fs_ = nullptr;
  SDL_GPUShader* present_fs_ = nullptr;
  SDL_GPUShader* sample_fs_ = nullptr;
  SDL_GPUGraphicsPipeline* read_color_pipeline_ = nullptr;
  SDL_GPUGraphicsPipeline* read_depth_pipeline_ = nullptr;
  SDL_GPUTexture* read_color_ = nullptr;  // EFB read back at native resolution
  SDL_GPUTexture* read_depth_ = nullptr;

  // EFB readbacks recorded in this frame, and ones submitted but not yet read.
  struct PendingRead {
    std::shared_ptr<gx::EfbReadback> request;
    SDL_GPUTransferBuffer* transfer;
    std::shared_ptr<SDL_GPUFence> fence;
  };
  std::vector<PendingRead> unfenced_reads_, pending_reads_;
  std::vector<SDL_GPUTransferBuffer*> read_buffers_;  // download buffers for the next readbacks
  // Without a window nothing waits for the GPU (no swapchain): the last
  // frames' fences, so that at most kFramesInFlight are queued.
  std::deque<std::shared_ptr<SDL_GPUFence>> frame_fences_;
  // The frames still running on the GPU, for gpu_load().
  std::deque<std::shared_ptr<SDL_GPUFence>> running_;
  GpuLoad gpu_load_;
  struct Capture {
    SDL_GPUTransferBuffer* transfer = nullptr;
    u32 width = 0, height = 0;
  } capture_;
  // The video's pictures (set_video_capture): drawn into video_target_, each
  // downloaded into a buffer of its own, ready once its frame's fence is.
  struct VideoRead {
    SDL_GPUTransferBuffer* transfer = nullptr;
    std::shared_ptr<SDL_GPUFence> fence;
    u64 number = 0;
  };
  u32 video_width_ = 0, video_height_ = 0;
  SDL_GPUTexture* video_target_ = nullptr;
  SDL_GPUGraphicsPipeline* video_area_pipeline_ = nullptr;
  std::deque<VideoRead> video_reads_;
  std::vector<SDL_GPUTransferBuffer*> video_buffers_;  // for the next pictures
  void capture_video(SDL_GPUCommandBuffer* cmd, const Texture& xfb, float aspect, u64 number);
  void release_video();
  SDL_GPUGraphicsPipeline* copy_pipeline_ = nullptr;
  SDL_GPUGraphicsPipeline* present_pipeline_ = nullptr;
  SDL_GPUGraphicsPipeline* present_area_pipeline_ = nullptr;
  SDL_GPUGraphicsPipeline* capture_pipeline_ = nullptr;
  SDL_GPUSampler* linear_ = nullptr;
  SDL_GPUSampler* nearest_ = nullptr;
  std::unordered_map<u32, SDL_GPUGraphicsPipeline*> tev_pipelines_;
  std::unordered_map<u32, SDL_GPUGraphicsPipeline*> clear_pipelines_;
  std::string pipeline_list_;  // where new TEV pipeline keys are remembered (UTF-8)
  // Specialised TEV shaders: lookup by configuration (hash -> spec indices),
  // per frame the spec of each uniforms entry (early, late; -2 not looked
  // up), the pipelines made ((spec << 32) | key), asked for, and the worker.
  bool spec_on_ = false;
  std::unordered_multimap<u64, u32> spec_lookup_;
  std::vector<TevSpecEntry> spec_entries_;  // per spec index (the render thread's)
  std::vector<std::array<int, 2>> frame_spec_;
  std::unordered_map<u64, SDL_GPUGraphicsPipeline*> spec_pipelines_;
  std::unordered_set<u64> spec_asked_;
  std::unordered_map<u32, SDL_GPUShader*> spec_shaders_;  // per spec index (the worker's)
  std::thread spec_thread_;
  std::mutex spec_mutex_;
  std::condition_variable spec_cv_;
  struct SpecJob;
  std::deque<std::unique_ptr<SpecJob>> spec_queue_;
  std::vector<std::pair<u64, SDL_GPUGraphicsPipeline*>> spec_made_;
  bool spec_stop_ = false;
  bool spec_working_ = false;  // a job taken from the queue, not made yet (under spec_mutex_)
  std::atomic<bool> spec_hurry_{false};
  SpecStats spec_stats_;
  std::string tev_collect_path_;
  std::unordered_set<std::string> tev_collected_;
  std::unordered_map<u64, SDL_GPUSampler*> samplers_;
  std::unordered_map<u32, Texture> textures_;
  // Released decoded textures, kept for reuse by later textures of the same
  // size: creating one costs a command buffer submission in SDL's Vulkan
  // backend (about 75 us), and a course start creates dozens.
  struct PooledTexture {
    SDL_GPUTexture* texture;
    u32 width, height, levels;
    u64 released;  // frame
    u64 bytes;
  };
  std::deque<PooledTexture> texture_pool_;
  u64 texture_pool_bytes_ = 0;
  u64 frames_rendered_ = 0;
  SDL_GPUTexture* pooled_texture(u32 width, u32 height, u32 levels);
  void release_texture(const Texture& t);

  SDL_GPUBuffer* vertex_buffer_ = nullptr;
  SDL_GPUBuffer* index_buffer_ = nullptr;
  u32 vertex_capacity_ = 0, index_capacity_ = 0;
  SDL_GPUTransferBuffer* transfer_ = nullptr;
  u32 transfer_capacity_ = 0;

  // Per-frame render state
  SDL_GPUCommandBuffer* cmd_ = nullptr;
  SDL_GPURenderPass* pass_ = nullptr;
  bool pass_is_efb_ = false;
  SDL_GPUGraphicsPipeline* bound_pipeline_ = nullptr;
  // Direct3D 12: SDL sets a vertex buffer's stride (from the bound
  // pipeline) only when the buffer is bound anew, not when a pipeline with
  // another vertex size is bound: the size the vertex buffer was last bound
  // for, and a buffer bound in between to make SDL bind it again.
  u32 bound_vertex_size_ = 0;
  SDL_GPUBuffer* rebind_buffer_ = nullptr;
  u32 pushed_uniforms_ = ~0u;
  // The scissor set in the EFB pass (a new pass starts with its own): set
  // again only when it changes (~2 times a frame for ~1,000 draws; under
  // Proton each set is a call through Wine's Vulkan layer).
  int scissor_[4] = {};
  bool scissor_valid_ = false;
  // The pass has all 8 texture slots bound (its first draw binds them all).
  // Later draws bind only the slots their TEV reads: a slot it does not read
  // keeps the texture bound before, so a change of which slots are used
  // does not change the descriptor set (a new one, its writes and binds).
  bool samplers_bound_ = false;
  // host.z of the TEV shader: the colour pass of a draw with destination
  // alpha (gx::PipelineKey), which outputs the TEV's alpha.
  bool colour_pass_ = false;
  void set_colour_pass(bool on);
};

// Writes an RGBA8 image as a PNG file.
bool write_png(const std::string& path, const Image& image);

}  // namespace video
