// SPDX-License-Identifier: GPL-3.0-or-later
//
// Primitive assembly and the widescreen fix-ups were part of the front end
// (gx/frontend.cpp) and moved here unchanged. Based on Dolphin's VideoCommon
// and software renderer (Copyright Dolphin Emulator Project,
// GPL-2.0-or-later).

#include "gx/vertex_stage.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>

#include "os/thread_stats.h"

namespace gx {

// ---- Hand-over ---------------------------------------------------------------------------------

void VertexStage::start_thread() {
  if (thread_.joinable()) return;
  thread_ = std::thread([this] {
    os::name_this_thread("gx vertices");
    loop();
  });
}

void VertexStage::stop() {
  if (!thread_.joinable()) return;
  flush();
  {
    std::lock_guard lock(mutex_);
    stop_ = true;
  }
  work_cv_.notify_all();
  thread_.join();
}

void VertexStage::submit(std::unique_ptr<Frame> f) {
  xf_run_ = kNoRun;
  put8(kSubmit);
  putp(f.release());
  ++frames_recorded_;
  flush();
}

void VertexStage::flush() {
  xf_run_ = kNoRun;
  if (batch_.empty()) return;
  if (!thread_.joinable()) {
    run(batch_);
    batch_.clear();
    return;
  }
  Batch next;
  {
    std::lock_guard lock(mutex_);
    queue_.push_back(std::move(batch_));
    if (!spare_.empty()) {
      next = std::move(spare_.back());
      spare_.pop_back();
    }
  }
  work_cv_.notify_one();
  next.clear();
  batch_ = std::move(next);
}

void VertexStage::wait_idle() {
  flush();
  if (!thread_.joinable()) return;
  std::unique_lock lock(mutex_);
  done_cv_.wait(lock, [this] { return queue_.empty() && !busy_; });
}

void VertexStage::wait_for_frames_below(u32 frames) {
  if (!thread_.joinable()) return;
  if (frames_recorded_ - frames_done_.load(std::memory_order_acquire) < frames) return;
  std::unique_lock lock(mutex_);
  done_cv_.wait(lock, [&] { return frames_recorded_ - frames_done_.load(std::memory_order_acquire) < frames; });
}

void VertexStage::loop() {
  std::unique_lock lock(mutex_);
  for (;;) {
    work_cv_.wait(lock, [this] { return stop_ || !queue_.empty(); });
    if (queue_.empty()) return;  // stopping, all done
    Batch batch = std::move(queue_.front());
    queue_.pop_front();
    busy_ = true;
    lock.unlock();
    run(batch);
    lock.lock();
    busy_ = false;
    if (spare_.size() < 4) spare_.push_back(std::move(batch));
    done_cv_.notify_all();
  }
}

void VertexStage::run(const Batch& batch) {
  const auto start = std::chrono::steady_clock::now();
  const u8* p = batch.data();
  const u8* end = p + batch.size();
  auto get = [&](auto& out) {
    std::memcpy(&out, p, sizeof out);
    p += sizeof out;
  };
  while (p < end) {
    const u8 type = *p++;
    switch (type) {
      case kXf: {
        u16 address = 0, n = 0;
        get(address);
        get(n);
        for (u32 i = 0; i < n; ++i) {
          u32 v;
          get(v);
          xf_.write(static_cast<u16>(address + i), v);
        }
        break;
      }
      case kDraw: {
        DrawHeader h;
        u32 bytes = 0;
        get(h);
        get(bytes);
        draw(h, p);
        p += bytes;
        break;
      }
      case kCommand: {
        Frame* f = nullptr;
        u8 t = 0;
        u32 index = 0;
        get(f);
        get(t);
        get(index);
        f->commands.push_back({static_cast<Command::Type>(t), index});
        break;
      }
      case kSubmit: {
        Frame* f = nullptr;
        get(f);
        // A new frame starts after this one: the 2D run starts afresh (the
        // front end's frame() did this before).
        run_.active = false;
        std::unique_ptr<Frame> frame(f);
        if (frame->xfb)
          frame->finished_ns = static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                    std::chrono::steady_clock::now().time_since_epoch())
                                                    .count());
        if (output_) output_->submit(std::move(frame));
        frames_done_.fetch_add(1, std::memory_order_release);
        if (thread_.joinable()) {
          std::lock_guard lock(mutex_);
          done_cv_.notify_all();
        }
        break;
      }
      default: p = end; break;  // (cannot happen)
    }
  }
  const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count();
  transform_ns_.store(transform_ns_.load(std::memory_order_relaxed) + static_cast<u64>(ns), std::memory_order_relaxed);
}

// ---- Draws ---------------------------------------------------------------------------------------

void VertexStage::start(const DrawHeader& h) {
  const VertexLoader::Layout& l = h.layout;
  if (!l.matrices) {
    input_.posmtx = h.posmtx;
    std::memcpy(input_.texmtx, h.texmtx, 8);
  }
  for (u32 i = 0; i < 8; ++i)
    if (!(l.tex_mask >> i & 1)) input_.tex[i][0] = input_.tex[i][1] = 0.0f;
  if (!l.colors) input_.color[0] = input_.color[1] = std::array<u8, 4>{0xFF, 0xFF, 0xFF, 0xFF};
}

void VertexStage::draw(const DrawHeader& h, const u8* in) {
  Frame& f = *h.frame;
  const u32 count = h.count;
  // Made whole here (the widescreen steps below may add vertices), then
  // copied into the frame in the draw's vertex size.
  verts_.resize(count);
  clip_.resize(count);
  skip_.resize(count);
  // Whole vertices or compact ones (the first two texture coordinates; the
  // others are not kept, so not copied either, except for VS4E_GX_DUMP).
  const u32 size = h.wide ? static_cast<u32>(sizeof(Vertex)) : kCompactVertexSize;
  const bool all_tex = size == sizeof(Vertex) || keep_last_;
  TransformedVertex t{};  // an emboss generator may read a later, not yet written coordinate
  xf_.prepare();
  start(h);
  xf_.begin(t);
  for (u32 i = 0; i < count; ++i) {
    in = unpack(h.layout, in, input_);
    xf_.transform(input_, t);
    Vertex& v = verts_[i];
    h.vp.apply(t.clip, v.pos);
    v.color[0] = t.color[0];
    v.color[1] = t.color[1];
    if (all_tex) std::memcpy(v.tex, t.tex, sizeof(v.tex));
    else std::memcpy(v.tex, t.tex, 2 * sizeof(v.tex[0]));
    std::memcpy(clip_[i].data(), t.clip, sizeof(t.clip));
    skip_[i] = input_.skip;
  }

  // Where the vertices will go: at a multiple of their size.
  const std::size_t at = (f.vertices.size() + size - 1) / size * size;

  const u32 first = static_cast<u32>(f.indices.size());
  assemble(f, h.primitive, 0, h.count, h.vp, h.cull, h.line_point);
  if (h.side && f.indices.size() > first) {
    if (xf_.perspective()) {
      run_.active = false;
      widen_overlay(0, h.side, h.carry_textures);
    } else if (!widen_2d(f, at, size, h.side)) {
      extend_edges(f, 0, h.side);
    }
  }
  const u32 added = static_cast<u32>(f.indices.size()) - first;
  const u32 base = static_cast<u32>(at / size);

  if (keep_last_) {
    last_.base = base, last_.first = first, last_.added = added;
    last_.clip.assign(clip_.begin(), clip_.begin() + std::min<u32>(count, 4));
    last_.vertices.assign(verts_.begin(), verts_.end());
    last_.indices.assign(f.indices.begin() + first, f.indices.begin() + first + std::min<u32>(added, 6));
  }
  if (added == 0) return;  // nothing refers to them: not kept

  const std::size_t n = verts_.size(), gap = f.vertices.size();
  f.vertices.resize(at + n * size);
  std::memset(f.vertices.data() + gap, 0, at - gap);  // between sizes: not left undefined
  u8* out = f.vertices.data() + at;
  if (size == sizeof(Vertex)) {
    std::memcpy(out, verts_.data(), n * sizeof(Vertex));
  } else {
    for (std::size_t i = 0; i < n; ++i, out += kCompactVertexSize) std::memcpy(out, &verts_[i], kCompactVertexSize);
  }

  // Extend the previous draw if nothing else happened in between (its
  // vertices end where these start: the same state, so the same size).
  if (!f.commands.empty() && f.commands.back().type == Command::Type::Draw) {
    DrawCmd& last = f.draws[f.commands.back().index];
    if (last.state == h.state && last.first_index + last.index_count == first) {
      const u32 shift = base - last.base_vertex;
      for (u32 i = first; i < first + added; ++i) f.indices[i] += shift;
      last.index_count += added;
      return;
    }
  }
  f.draws.push_back({h.state, first, added, base});
  f.commands.push_back({Command::Type::Draw, static_cast<u32>(f.draws.size() - 1)});
}

// Widescreen, for 2D (orthographic) draws: 2D that spans the game's whole
// width (a background, a fade) is stretched over the wide EFB, unless it
// already covers it. Backgrounds are often drawn as a row of tiles, one draw
// each, so a run of draws of the same height, each starting where the last
// one ended, counts as one. Returns true if it stretched.
bool VertexStage::widen_2d(Frame& f, std::size_t at, u32 size, u32 side_px) {
  const u32 efb_width = kEfbWidth + 2 * side_px;
  // Orthographic, so w is 1 and x/y are NDC.
  float x0 = std::numeric_limits<float>::max(), x1 = std::numeric_limits<float>::lowest();
  float y0 = x0, y1 = x1;
  for (const Vertex& v : verts_) {
    const float* p = v.pos;
    x0 = std::min(x0, p[0]), x1 = std::max(x1, p[0]);
    y0 = std::min(y0, p[1]), y1 = std::max(y1, p[1]);
  }
  // In game pixels.
  const float half_width = static_cast<float>(efb_width) * 0.5f, side = static_cast<float>(side_px);
  const float left = (x0 + 1.0f) * half_width - side, right = (x1 + 1.0f) * half_width - side;
  const float top = (1.0f - y1) * (kEfbHeight * 0.5f), bottom = (1.0f - y0) * (kEfbHeight * 0.5f);

  Run& run = run_;
  if (run.active && run.size == size && std::abs(left - run.right) <= 1.0f && std::abs(top - run.top) <= 1.0f &&
      std::abs(bottom - run.bottom) <= 1.0f) {
    run.right = std::max(run.right, right);
  } else {
    run = {true, at, size, left, right, top, bottom};
  }
  const float width = static_cast<float>(kEfbWidth);
  const bool spans = run.left <= 1.0f && run.right >= width - 1.0f;
  const bool covers_wide = run.left <= -side && run.right >= width + side;
  if (!spans || covers_wide) return false;
  // Mapping the game's 640 pixels onto the whole wide EFB scales NDC x.
  // (Edges extended on the run's first draws end up off the sides.)
  const float scale = static_cast<float>(efb_width) / width;
  // The run's earlier draws, already in the frame, and this one.
  for (std::size_t i = run.first; i + size <= f.vertices.size(); i += size) {
    float x;
    std::memcpy(&x, f.vertices.data() + i, 4);
    x *= scale;
    std::memcpy(f.vertices.data() + i, &x, 4);
  }
  for (Vertex& v : verts_) v.pos[0] *= scale;
  run.active = false;
  return true;
}

// Widescreen, for other 2D draws: they keep their place, but one that
// reaches the game's left or right screen edge (a banner running off the
// side) is continued to the wide EFB's edge with its edge's texels, so that
// it does not end short of it. Each pair of neighbouring vertices on the
// edge gets a quad out to the wide edge, their attributes copied.
void VertexStage::extend_edges(Frame& f, u32 first_vertex, u32 side_px) {
  const u32 end = static_cast<u32>(verts_.size());
  const float half_width = static_cast<float>(kEfbWidth + 2 * side_px) * 0.5f, side = static_cast<float>(side_px);
  const float width = static_cast<float>(kEfbWidth);
  auto game_x = [&](const Vertex& v) { return (v.pos[0] + 1.0f) * half_width - side; };  // w is 1
  float lo = std::numeric_limits<float>::max(), hi = std::numeric_limits<float>::lowest();
  for (u32 i = first_vertex; i < end; ++i) {
    lo = std::min(lo, game_x(verts_[i]));
    hi = std::max(hi, game_x(verts_[i]));
  }
  auto extend = [&](float edge, float out_ndc) {
    std::vector<u32>& on_edge = scratch_;
    on_edge.clear();
    for (u32 i = first_vertex; i < end; ++i)
      if (std::abs(game_x(verts_[i]) - edge) < 1.0f) on_edge.push_back(i);
    if (on_edge.size() < 2) return;
    std::sort(on_edge.begin(), on_edge.end(), [&](u32 a, u32 b) { return verts_[a].pos[1] < verts_[b].pos[1]; });
    for (std::size_t k = 0; k + 1 < on_edge.size(); ++k) {
      const Vertex a = verts_[on_edge[k]], b = verts_[on_edge[k + 1]];
      if (b.pos[1] - a.pos[1] < 1e-4f) continue;
      Vertex a_out = a, b_out = b;
      a_out.pos[0] = b_out.pos[0] = out_ndc;
      const u32 q = static_cast<u32>(verts_.size());
      verts_.insert(verts_.end(), {a_out, a, b_out, b});
      f.indices.insert(f.indices.end(), {q, q + 1, q + 2, q + 1, q + 3, q + 2});
    }
  };
  if (lo <= 0.5f && lo > -side) extend(lo, -1.0f);
  if (hi >= width - 0.5f && hi < width + side) extend(hi, 1.0f);
}

// Widescreen, for 3D (perspective) draws: a full-screen overlay drawn with
// the 3D projection (a flat draw facing the camera, so every vertex has the
// same w) that spans exactly the game's width, such as GP 2's rain and the
// fade at the end of its attract mode's demo race, is widened to the wide EFB
// as 2D is. (Large particles near the camera also face it, but don't end at
// the game's screen edges.) If its textures repeat, its texture coordinates
// carry on across the added sides, so the pattern keeps its size; otherwise
// it is stretched.
void VertexStage::widen_overlay(u32 first_vertex, u32 side_px, bool carry_textures) {
  const u32 end = static_cast<u32>(verts_.size());
  const u32 efb_width = kEfbWidth + 2 * side_px;
  const float w = verts_[first_vertex].pos[3];
  if (!(w > 0.0f)) return;
  float lo = std::numeric_limits<float>::max(), hi = std::numeric_limits<float>::lowest();
  for (u32 i = first_vertex; i < end; ++i) {
    const float* p = verts_[i].pos;
    if (std::abs(p[3] - w) > w * 1e-5f) return;
    lo = std::min(lo, p[0] / w), hi = std::max(hi, p[0] / w);
  }
  // In game pixels.
  const float half_width = static_cast<float>(efb_width) * 0.5f, side = static_cast<float>(side_px);
  const float width = static_cast<float>(kEfbWidth);
  const float left = (lo + 1.0f) * half_width - side, right = (hi + 1.0f) * half_width - side;
  if (std::abs(left) > 1.0f || std::abs(right - width) > 1.0f) return;
  const float scale = static_cast<float>(efb_width) / width;

  // Flat at one depth, the draw's texture coordinates are affine in its NDC
  // x and y: each one's slope in x, from the three vertices that span the
  // largest triangle, and checked against the others.
  bool carry = carry_textures;
  const u32 texgens = std::min(xf_.num_texgens(), 8u);  // the register holds up to 15
  float slope[8][3] = {};
  if (carry && texgens > 0) {
    auto ndc = [&](u32 i, u32 axis) { return verts_[i].pos[axis] / w; };
    u32 a = first_vertex, b = first_vertex, c = first_vertex;
    float best = 0.0f;
    for (u32 i = first_vertex; i < end; ++i) {
      const float dx = ndc(i, 0) - ndc(a, 0), dy = ndc(i, 1) - ndc(a, 1), d = dx * dx + dy * dy;
      if (d > best) best = d, b = i;
    }
    best = 0.0f;
    const float bx = ndc(b, 0) - ndc(a, 0), by = ndc(b, 1) - ndc(a, 1);
    for (u32 i = first_vertex; i < end; ++i) {
      const float d = std::abs(bx * (ndc(i, 1) - ndc(a, 1)) - by * (ndc(i, 0) - ndc(a, 0)));
      if (d > best) best = d, c = i;
    }
    const float cx = ndc(c, 0) - ndc(a, 0), cy = ndc(c, 1) - ndc(a, 1);
    const float det = bx * cy - cx * by;
    if (std::abs(det) < 1e-6f) {
      carry = false;
    } else {
      for (u32 t = 0; t < texgens && carry; ++t) {
        for (u32 k = 0; k < 3 && carry; ++k) {
          const float a0 = verts_[a].tex[t][k];
          const float vb = verts_[b].tex[t][k] - a0, vc = verts_[c].tex[t][k] - a0;
          const float sx = (vb * cy - vc * by) / det, sy = (bx * vc - cx * vb) / det;
          for (u32 i = first_vertex; i < end && carry; ++i) {
            const float expected = a0 + sx * (ndc(i, 0) - ndc(a, 0)) + sy * (ndc(i, 1) - ndc(a, 1));
            if (std::abs(verts_[i].tex[t][k] - expected) > 1e-3f * (1.0f + std::abs(expected))) carry = false;
          }
          slope[t][k] = sx;
        }
      }
    }
  }
  for (u32 i = first_vertex; i < end; ++i) {
    Vertex& v = verts_[i];
    if (carry) {
      const float dx = v.pos[0] / w * (scale - 1.0f);
      for (u32 t = 0; t < texgens; ++t)
        for (u32 k = 0; k < 3; ++k) v.tex[t][k] += slope[t][k] * dx;
    }
    v.pos[0] *= scale;
  }
}

void VertexStage::assemble(Frame& f, u8 primitive, u32 base, u16 count, const DrawViewport& vp, u32 cull, u32 lp) {
  const bool flip = vp.ht > 0;  // a positive viewport height mirrors y, and with it the winding

  // Triangles write their indices straight into room made for all of them
  // (a vector insert per triangle was a measurable part of a draw).
  u32 max_triangles = 0;
  switch (primitive) {
    case 0:
    case 1: max_triangles = count / 4 * 2; break;
    case 2: max_triangles = count / 3; break;
    case 3:
    case 4: max_triangles = count >= 3 ? count - 2u : 0u; break;
    default: break;
  }
  const std::size_t first_index = f.indices.size();
  f.indices.resize(first_index + std::size_t{max_triangles} * 3);
  u32* out = f.indices.data() + first_index;

  auto tri = [&](u32 a, u32 b, u32 c) {
    if (skip_[a] || skip_[b] || skip_[c]) return;
    if (cull != 0) {
      if (cull == 3) return;
      const float* p0 = clip_[a].data();
      const float* p1 = clip_[b].data();
      const float* p2 = clip_[c].data();
      // Homogeneous orientation test (Dolphin's Clipper::IsBackface; Dolphin's
      // Clipper.cpp has portions by Markus Trenkwalder, BSD-3-Clause, see
      // THIRD-PARTY-NOTICES.md). Note the sense: GX "cull back" removes the
      // triangles this calls front facing (see Dolphin's
      // Clipper::ProcessTriangle).
      const float nz = (p0[0] * p2[3] - p2[0] * p0[3]) * p1[1] + (p2[0] * p0[1] - p0[0] * p2[1]) * p1[3] +
                       (p2[1] * p0[3] - p0[1] * p2[3]) * p1[0];
      const bool back = (nz <= 0.0f) != flip;
      if ((cull == 1 && !back) || (cull == 2 && back)) return;
    }
    out[0] = base + a, out[1] = base + b, out[2] = base + c;
    out += 3;
  };

  // Lines and points become quads of the configured width (in 1/6 pixels).
  auto quad_from = [&](u32 src, float dx, float dy, u32 pair_src, float pdx, float pdy) {
    // Appends 4 vertices: src +/- (dx, dy) and pair_src +/- (pdx, pdy) (NDC offsets, scaled by w).
    const u32 q = static_cast<u32>(verts_.size());
    const Vertex a = verts_[base + src], b = verts_[base + pair_src];
    Vertex v[4] = {a, a, b, b};
    v[0].pos[0] -= dx * a.pos[3], v[0].pos[1] -= dy * a.pos[3];
    v[1].pos[0] += dx * a.pos[3], v[1].pos[1] += dy * a.pos[3];
    v[2].pos[0] -= pdx * b.pos[3], v[2].pos[1] -= pdy * b.pos[3];
    v[3].pos[0] += pdx * b.pos[3], v[3].pos[1] += pdy * b.pos[3];
    verts_.insert(verts_.end(), v, v + 4);
    f.indices.insert(f.indices.end(), {q, q + 1, q + 2, q + 1, q + 3, q + 2});
  };
  auto line = [&](u32 a, u32 b) {
    if (skip_[a] || skip_[b]) return;
    const float width = static_cast<float>(bits(lp, 0, 8)) / 6.0f;
    const Vertex& va = verts_[base + a];
    const Vertex& vb = verts_[base + b];
    const float ax = va.pos[0] / va.pos[3], ay = va.pos[1] / va.pos[3];
    const float bx = vb.pos[0] / vb.pos[3], by = vb.pos[1] / vb.pos[3];
    // Expand perpendicular to the major axis (in pixels), half the width each side.
    const float px = std::abs(bx - ax) * vp.efb_width, py = std::abs(by - ay) * kEfbHeight;
    const float dx = py > px ? width / vp.efb_width : 0.0f;
    const float dy = py > px ? 0.0f : width / kEfbHeight;
    quad_from(a, dx, dy, b, dx, dy);
  };
  auto point = [&](u32 a) {
    if (skip_[a]) return;
    const float size = static_cast<float>(bits(lp, 8, 8)) / 6.0f;
    const float dx = size / vp.efb_width, dy = size / kEfbHeight;
    // Top edge (a - dy) and bottom edge (a + dy), each spanning -dx..+dx.
    const u32 q = static_cast<u32>(verts_.size());
    const Vertex v = verts_[base + a];
    Vertex c[4] = {v, v, v, v};
    const float w = v.pos[3];
    c[0].pos[0] -= dx * w, c[0].pos[1] += dy * w;
    c[1].pos[0] += dx * w, c[1].pos[1] += dy * w;
    c[2].pos[0] -= dx * w, c[2].pos[1] -= dy * w;
    c[3].pos[0] += dx * w, c[3].pos[1] -= dy * w;
    verts_.insert(verts_.end(), c, c + 4);
    f.indices.insert(f.indices.end(), {q, q + 1, q + 2, q + 1, q + 3, q + 2});
  };

  switch (primitive) {
    case 0:  // quads
    case 1:  // quads (2)
      for (u32 i = 0; i + 4 <= count; i += 4) {
        tri(i, i + 1, i + 2);
        tri(i, i + 2, i + 3);
      }
      break;
    case 2:  // triangles
      for (u32 i = 0; i + 3 <= count; i += 3) tri(i, i + 1, i + 2);
      break;
    case 3:  // triangle strip
      for (u32 i = 0; i + 3 <= count; ++i) {
        if (i & 1) tri(i, i + 2, i + 1);
        else tri(i, i + 1, i + 2);
      }
      break;
    case 4:  // triangle fan
      for (u32 i = 1; i + 2 <= count; ++i) tri(0, i, i + 1);
      break;
    case 5:  // lines
      for (u32 i = 0; i + 2 <= count; i += 2) line(i, i + 1);
      break;
    case 6:  // line strip
      for (u32 i = 0; i + 2 <= count; ++i) line(i, i + 1);
      break;
    case 7:  // points
      for (u32 i = 0; i < count; ++i) point(i);
      break;
    default: break;
  }
  if (max_triangles) f.indices.resize(static_cast<std::size_t>(out - f.indices.data()));
}

}  // namespace gx
