// SPDX-License-Identifier: GPL-3.0-or-later
//
// The second half of the GX front end's draw work, on a thread of its own:
// the vertex transform (gx/transform.h), primitive assembly and culling,
// the widescreen fix-ups of 2D draws, and the frame's draw list. The front
// end (gx/frontend.h) keeps everything that reads guest memory or decides
// the draw state: it parses the command stream, binds textures, loads each
// draw's vertices (vertex_loader.h) and hands them over in a compact form,
// together with the XF writes in their order (this stage keeps its own copy
// of the XF memory). The game waits only for the front end (draw done,
// tokens): nothing here reads guest memory any more.
//
// Work is handed over in batches (a byte stream of records). Without the
// thread (split off), the same records are worked through at once, on the
// front end's thread: the two give the same frames.
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "gx/frame.h"
#include "gx/transform.h"
#include "gx/vertex_loader.h"

namespace gx {

// Maps GX clip space to host clip space for a draw's viewport and scissor
// offset: x/y in EFB pixels become host NDC (+y up), z becomes the EFB depth
// (0..1). Linear in the clip coordinates, so the host still clips (and
// interpolates) correctly. With widescreen, the host's NDC span the wide EFB
// (x0 includes the added side).
struct DrawViewport {
  float wd, ht, zrange, farz, x0, y0;
  float efb_width;
  void apply(const float* clip, float* out) const {
    const float w = clip[3];
    out[0] = (clip[0] * wd + x0 * w) * (2.0f / efb_width) - w;
    out[1] = w - (clip[1] * ht + y0 * w) * (2.0f / kEfbHeight);
    out[2] = (clip[2] * zrange + farz * w) * (1.0f / 16777216.0f);
    out[3] = w;
  }
};

class VertexStage {
 public:
  using Batch = std::vector<u8, DefaultInitAllocator<u8>>;

  // A draw as the front end hands it over; `count` packed vertices follow
  // (VertexLoader::load_packed()). Small (72 bytes): copied inline, not by
  // the C library.
  struct DrawHeader {
    Frame* frame;
    u32 state;  // index into frame->states
    u16 count;
    u8 primitive;
    bool carry_textures : 1;  // widen_overlay(): no texture map clamped in s
    bool wide : 1;            // whole vertices (the state's PipelineKey::kWideVertices; the frame's
                              // states are not read here: the front end adds to them meanwhile)
    u32 cull;             // GENMODE's cull mode
    u32 line_point;       // BP_LINE_POINT_WIDTH
    u32 side;             // widescreen side of this frame
    DrawViewport vp;
    VertexLoader::Layout layout;
    // The matrix rows begin() gives every vertex when the format has no
    // matrix indices (!layout.matrices). The rest of what load() doesn't
    // write is known here: absent texture coordinates 0, absent colours
    // white (begin()), absent normals the last ones loaded, which this
    // stage's vertex keeps as the front end's does (start()).
    u8 posmtx;
    u8 texmtx[8];
  };
  static_assert(sizeof(DrawHeader) <= 72);

  // Results of the last draw, for VS4E_GX_DUMP (after wait_idle()).
  struct LastDraw {
    u32 base = 0, first = 0, added = 0;     // base: DrawCmd::base_vertex (indices count from it)
    std::vector<std::array<float, 4>> clip;  // the first few vertices' GX clip positions
    std::vector<Vertex> vertices;           // the draw's vertices, whole
    std::vector<u32> indices;               // the first few indices added
  };

  explicit VertexStage(std::atomic<u64>& transform_ns) : transform_ns_(transform_ns) {}
  ~VertexStage() { stop(); }

  void set_output(FrameOutput* output) { output_ = output; }
  // On its own thread from now on (before any work; off: at once, inline).
  void start_thread();
  void stop();
  bool threaded() const { return thread_.joinable(); }

  // ---- Recording (the front end's thread) ----
  // `n` XF words written from `address` on: appended to the current run of
  // writes when they continue it, in one go.
  void xf_write(u16 address, const u32* values, u32 n) {
    while (n) {
      if (xf_run_ == kNoRun || xf_run_next_ != address || xf_run_n_ == 0xFFFF) {
        xf_run_ = batch_.size();
        xf_run_n_ = 0;
        put8(kXf);
        put16(address);
        put16(0);
      }
      const u32 k = std::min<u32>(n, 0xFFFFu - xf_run_n_);
      putn(values, 4 * std::size_t{k});
      xf_run_n_ = static_cast<u16>(xf_run_n_ + k);
      xf_run_next_ = static_cast<u16>(address + k);
      std::memcpy(batch_.data() + xf_run_ + 3, &xf_run_n_, 2);
      address = static_cast<u16>(address + k);
      values += k;
      n -= k;
    }
  }
  // Room for a draw's header and vertices; returns where the vertices go
  // (end_draw() with the bytes written).
  u8* begin_draw(const DrawHeader& h, std::size_t max_vertex_bytes) {
    xf_run_ = kNoRun;
    draw_at_ = batch_.size();
    batch_.resize(draw_at_ + 1 + sizeof(DrawHeader) + 4 + max_vertex_bytes);
    batch_[draw_at_] = kDraw;
    std::memcpy(batch_.data() + draw_at_ + 1, &h, sizeof h);
    return batch_.data() + draw_at_ + 1 + sizeof h + 4;
  }
  void end_draw(u32 vertex_bytes) {
    std::memcpy(batch_.data() + draw_at_ + 1 + sizeof(DrawHeader), &vertex_bytes, 4);
    batch_.resize(draw_at_ + 1 + sizeof(DrawHeader) + 4 + vertex_bytes);
  }
  void command(Frame& f, Command c) {
    xf_run_ = kNoRun;
    put8(kCommand);
    putp(&f);
    put8(static_cast<u8>(c.type));
    put32(c.index);
  }
  // The frame is complete: to the output once all before it is done.
  void submit(std::unique_ptr<Frame> f);

  // Hands what was recorded to the thread (or works it through now).
  void flush();
  // Whether enough is recorded to be worth handing over.
  bool batch_full() const { return batch_.size() >= kBatchBytes; }
  // Flushes and waits until all is done.
  void wait_idle();
  // Waits while more than `frames` frames are handed over but not yet
  // submitted (pacing: the renderer's queue sees them only once submitted).
  void wait_for_frames_below(u32 frames);

  // The stage's XF memory (only while idle: after wait_idle()).
  XfUnit& xf() { return xf_; }
  // The stage's vertex, which keeps absent normals across draws (only while
  // idle; a save state's vertex is set here when loaded).
  InputVertex& input() { return input_; }
  const LastDraw& last_draw() const { return last_; }
  void set_keep_last(bool on) { keep_last_ = on; }

  // The packed form of a vertex (VertexLoader::load_packed() writes it): the
  // parts that `l` says load() writes, in this order.
  static std::size_t max_packed_size(const VertexLoader::Layout& l) {
    return 1 + 12 + (l.matrices ? 9 : 0) + 12u * l.normals + (l.colors ? 8 : 0) +
           8u * static_cast<u32>(std::popcount(static_cast<u32>(l.tex_mask)));
  }
  GX_INLINE static const u8* unpack(const VertexLoader::Layout& l, const u8* in, InputVertex& v) {
    if (l.matrices) {
      v.posmtx = in[0];
      std::memcpy(v.texmtx, in + 1, 8);
      in += 9;
    }
    v.skip = in[0] != 0;
    std::memcpy(v.pos, in + 1, 12);
    in += 13;
    if (l.normals) {
      std::memcpy(v.normal, in, 12u * l.normals);
      in += 12u * l.normals;
    }
    if (l.colors) {
      std::memcpy(v.color, in, 8);
      in += 8;
    }
    for (u32 m = l.tex_mask; m; m &= m - 1) {
      std::memcpy(v.tex[std::countr_zero(m)], in, 8);
      in += 8;
    }
    return in;
  }

 private:
  enum : u8 { kXf = 1, kDraw = 2, kCommand = 3, kSubmit = 4 };
  static constexpr std::size_t kBatchBytes = 64 << 10;
  static constexpr std::size_t kNoRun = ~std::size_t{0};

  // What VertexLoader::begin() does to the vertex, from the header.
  void start(const DrawHeader& h);

  void put8(u8 v) { batch_.push_back(v); }
  void put16(u16 v) { putn(&v, 2); }
  void put32(u32 v) { putn(&v, 4); }
  void putp(const void* p) { putn(&p, sizeof p); }
  void putn(const void* p, std::size_t n) {
    const std::size_t at = batch_.size();
    batch_.resize(at + n);
    std::memcpy(batch_.data() + at, p, n);
  }

  // ---- Working (the stage's thread) ----
  void run(const Batch& batch);
  void loop();
  void draw(const DrawHeader& h, const u8* vertices);
  void assemble(Frame& f, u8 primitive, u32 base, u16 count, const DrawViewport& vp, u32 cull, u32 line_point);
  bool widen_2d(Frame& f, std::size_t at, u32 size, u32 side);
  void extend_edges(Frame& f, u32 first_vertex, u32 side);
  void widen_overlay(u32 first_vertex, u32 side, bool carry_textures);

  std::atomic<u64>& transform_ns_;
  FrameOutput* output_ = nullptr;

  // Recording
  Batch batch_;
  std::size_t xf_run_ = kNoRun, draw_at_ = 0;
  u16 xf_run_next_ = 0, xf_run_n_ = 0;
  u32 frames_recorded_ = 0;  // submits handed over (front end's count)

  // Hand-over
  std::mutex mutex_;
  std::condition_variable work_cv_, done_cv_;
  std::deque<Batch> queue_;
  std::vector<Batch> spare_;  // emptied batches, for reuse
  bool busy_ = false, stop_ = false;
  std::atomic<u32> frames_done_{0};  // submits worked through
  std::thread thread_;

  // Working state
  XfUnit xf_;
  InputVertex input_{};
  TransformedVertex t_{};
  std::vector<std::array<float, 4>, UninitAllocator<std::array<float, 4>>> clip_;
  std::vector<u8> skip_;
  std::vector<u32> scratch_;
  std::vector<Vertex, UninitAllocator<Vertex>> verts_;  // the draw's vertices, whole (see draw())
  // The latest run of 2D draws that may make up a full-width background, in
  // game pixels (see widen_2d()), where its vertices start in the frame
  // (bytes) and their size.
  struct Run {
    bool active = false;
    std::size_t first = 0;
    u32 size = 0;
    float left = 0, right = 0, top = 0, bottom = 0;
  } run_;
  u32 timed_ = 0;
  bool keep_last_ = false;
  LastDraw last_;
};

}  // namespace gx
