// SPDX-License-Identifier: GPL-3.0-or-later
//
// Vertex loader: turns the vertices of a GX primitive (in the format the
// CP vertex descriptor and attribute table describe) into InputVertex,
// resolving indexed attributes through the CP arrays in guest memory.
//
// load() runs for every vertex the game draws (over 80,000 a frame on the
// busiest courses), so it is defined here, for the draw loop to inline, and
// everything that is the same for a whole draw is worked out once, by
// setup() and begin().
//
// Based on Dolphin's VertexLoader*.cpp and the software renderer's
// SWVertexLoader.cpp (Copyright Dolphin Emulator Project,
// GPL-2.0-or-later).
#pragma once

#include <array>
#include <bit>
#include <cstring>
#include <type_traits>

#include "gx/regs.h"

// For the per-vertex functions: compilers judge them too big to inline into
// the draw loop on their own.
#if defined(_MSC_VER) && !defined(__clang__)
#define GX_INLINE __forceinline
#else
#define GX_INLINE inline __attribute__((always_inline))
#endif

namespace gx {

// Whether two objects hold the same bytes (as memcmp), compared here as
// 32-bit words (the compiler vectorises it) instead of by the C library's
// memcmp, which the draw path called for every draw. No padding in T.
template <class T>
inline bool same_words(const T& a, const T& b) {
  static_assert(sizeof(T) % 4 == 0 && std::is_trivially_copyable_v<T>);
  const unsigned char* pa = reinterpret_cast<const unsigned char*>(&a);
  const unsigned char* pb = reinterpret_cast<const unsigned char*>(&b);
  u32 diff = 0;
  for (std::size_t i = 0; i < sizeof(T); i += 4) {
    u32 x, y;
    std::memcpy(&x, pa + i, 4);
    std::memcpy(&y, pb + i, 4);
    diff |= x ^ y;
  }
  return diff == 0;
}

struct InputVertex {
  u8 posmtx;                  // position/normal matrix row (position matrices are 4 floats per row)
  u8 texmtx[8];               // texture matrix rows
  float pos[3];
  float normal[3][3];         // normal, tangent, binormal
  std::array<u8, 4> color[2];  // lighting channel inputs, RGBA
  float tex[8][2];
  bool skip;                  // indexed position with the "skip" index (all ones)
};

class VertexLoader {
 public:
  // Reads guest memory: returns a pointer to `size` bytes at physical
  // address `addr`, or nullptr.
  using MemoryReader = const u8* (*)(void* context, u32 addr, u32 size);

  // Configures the loader for vertex attribute table `vat` from the CP
  // registers (indexed by CP register address). Indexed attributes are read
  // from `ram` (guest MEM1, `ram_size` bytes). Cheap when nothing changed.
  // `serial` (not 0) counts the writes to `cp`: unchanged with the same
  // table and memory, nothing is compared.
  void setup(const u32* cp, u8 vat, const u8* ram, u32 ram_size, u64 serial = 0);

  // Bytes per vertex in the command stream.
  u32 size() const { return size_; }

  // Starts a draw: `matrix_index_a/b` are the XF matrix index registers,
  // used when the vertices have no matrix indices. `v` is the vertex the
  // draw's load() calls fill.
  void begin(u32 matrix_index_a, u32 matrix_index_b, InputVertex& v) const;

  // Decodes one vertex from `src` (after begin()). Attributes the vertex
  // lacks keep their previous values in `v` (normals), or get defaults
  // (colours: white; texture coordinates: 0).
  GX_INLINE void load(const u8* src, InputVertex& v) const { load_impl<false>(src, v, nullptr); }
  // load(), and the same values written at `out` in the packed form
  // (VertexStage::unpack()), straight from the registers: packing them from
  // `v` afterwards read each value back right after its store, wider than it
  // was stored (a store-forwarding stall per value). Returns the end of what
  // it wrote.
  GX_INLINE u8* load_packed(const u8* src, InputVertex& v, u8* out) const { return load_impl<true>(src, v, out); }

  bool has_normal() const { return normal_.type != 0; }

  // The parts of an InputVertex that load() writes in this format (the rest
  // keep what begin() or an earlier draw left): for handing loaded vertices
  // on in a compact form (gx/vertex_stage.h).
  struct Layout {
    bool matrices = false;  // posmtx and texmtx
    u8 normals = 0;         // vectors: 0, 1 (normal) or 3 (normal, tangent, binormal)
    bool colors = false;    // both colours
    u8 tex_mask = 0;        // texture coordinates present (bit per coordinate)
  };
  Layout layout() const {
    Layout l;
    l.matrices = matrix_flags_ != 0;
    l.normals = normal_.type == NOT_PRESENT ? 0 : normal_.count == 9 ? 3 : 1;
    l.colors = colors_present_;
    for (u32 s = 0; s < num_tex_slots_; ++s) l.tex_mask = static_cast<u8>(l.tex_mask | (1u << tex_slots_[s]));
    return l;
  }

 private:
  enum : u32 { NOT_PRESENT = 0, DIRECT = 1, INDEX8 = 2, INDEX16 = 3 };
  // Array numbers (CP_ARRAY_BASE + n).
  enum : u32 { ARRAY_POSITION = 0, ARRAY_NORMAL = 1, ARRAY_COLOR0 = 2, ARRAY_TEX0 = 4 };
  static constexpr u32 kComponentSize[8] = {1, 1, 2, 2, 4, 4, 4, 4};  // u8, s8, u16, s16, f32 (5-7 act as f32)
  static constexpr u32 kColorSize[8] = {2, 3, 4, 2, 3, 4, 4, 4};      // 565, 888, 888x, 4444, 6666, 8888

  struct Attr {
    u32 type = 0;     // 0 not present, 1 direct, 2 index8, 3 index16
    u32 format = 0;   // component or colour format
    u32 count = 0;    // components
    float scale = 1;  // dequantisation for integer formats
  };

  static u16 be16(const u8* p) { return static_cast<u16>((p[0] << 8) | p[1]); }
  static u32 be32(const u8* p) { return (u32{p[0]} << 24) | (u32{p[1]} << 16) | (u32{p[2]} << 8) | p[3]; }
  GX_INLINE static float component(const u8* p, u32 format, float scale) {
    switch (format) {
      case 0: return p[0] * scale;
      case 1: return static_cast<s8>(p[0]) * scale;
      case 2: return be16(p) * scale;
      case 3: return static_cast<s16>(be16(p)) * scale;
      default: return std::bit_cast<float>(be32(p));
    }
  }
  static u32 index_size(u32 type) { return type == INDEX8 ? 1 : type == INDEX16 ? 2 : 0; }
  GX_INLINE static std::array<u8, 4> read_color(const u8* p, u32 format);

  // Returns the attribute's data: in the stream (direct) or in the array
  // (indexed). Advances `src` past what the stream holds.
  GX_INLINE const u8* fetch(const Attr& a, u32 array, const u8*& src, u32 bytes) const {
    if (a.type == DIRECT) {
      const u8* p = src;
      src += bytes;
      return p;
    }
    if (a.type == NOT_PRESENT) return nullptr;  // (a format without a position)
    const u32 index = a.type == INDEX8 ? *src : be16(src);
    src += index_size(a.type);
    const u32 addr = (array_base_[array] + index * array_stride_[array]) & 0x1FFFFFFF;
    return u64{addr} + bytes <= ram_size_ ? ram_ + addr : nullptr;
  }
  // Stores a float at `out` (4 bytes, as unpacked).
  GX_INLINE static void put(u8* out, float f) { std::memcpy(out, &f, 4); }
  template <bool kPack>
  GX_INLINE static void read_vec(const u8* p, u32 format, float scale, float* dst, u8* out) {
    const u32 step = kComponentSize[format];
    for (u32 k = 0; k < 3; ++k) {
      const float f = component(p + k * step, format, scale);
      dst[k] = f;
      if constexpr (kPack) put(out + 4 * k, f);
    }
  }
  template <bool kPack>
  GX_INLINE u8* load_impl(const u8* src, InputVertex& v, u8* out) const;
  template <bool kPack>
  GX_INLINE u8* load_normals(const u8*& src, InputVertex& v, u8* out) const;
  template <bool kPack>
  GX_INLINE u8* load_fast(const u8* src, InputVertex& v, u8* out) const;
  template <bool kPack>
  GX_INLINE u8* load_colors(const u8*& src, InputVertex& v, u8* out) const;

  // The CP words and memory the setup came from: setup() is skipped while
  // they stay the same (most draws).
  std::array<u32, 5 + 32> key_ = {};
  const u8* key_ram_ = nullptr;
  u32 key_ram_size_ = 0;
  bool keyed_ = false;
  u64 key_serial_ = 0;
  u8 key_vat_ = 0xFF;

  u32 size_ = 0;
  u32 matrix_flags_ = 0;  // VCD bits 0-8: position and texture matrix indices present
  bool normal_index3_ = false;
  Attr pos_, normal_, color_[2], tex_[8];
  u32 pos_bytes_ = 0;
  u32 tex_slots_[8] = {};  // the texture coordinates present, in order
  u32 num_tex_slots_ = 0;
  bool colors_present_ = false;
  // GP 2's usual layout (81% of the vertices in its busiest courses), which
  // load_fast() decodes with no format switches: no matrix indices or
  // normals, a float xyz position, an RGBA8 colour 0 or none, and a float st
  // texture coordinate 0 or none.
  bool fast_ = false;
  u32 array_base_[16] = {}, array_stride_[16] = {};
  const u8* ram_ = nullptr;
  u32 ram_size_ = 0;
  // From begin(): the matrix rows for vertices without matrix indices.
  mutable u8 default_posmtx_ = 0;
  mutable u8 default_texmtx_[8] = {};
};

template <bool kPack>
GX_INLINE u8* VertexLoader::load_fast(const u8* src, InputVertex& v, u8* out) const {
  constexpr std::array<u8, 4> kWhite{0xFF, 0xFF, 0xFF, 0xFF};
  bool skip = false;
  if (pos_.type == INDEX8 && *src == 0xFF) skip = true;
  if (pos_.type == INDEX16 && be16(src) == 0xFFFF) skip = true;
  if (const u8* p = fetch(pos_, ARRAY_POSITION, src, 12)) {
    for (u32 k = 0; k < 3; ++k) {
      const float f = std::bit_cast<float>(be32(p + 4 * k));
      v.pos[k] = f;
      if constexpr (kPack) put(out + 1 + 4 * k, f);
    }
  } else {
    skip = true;  // the position keeps its last value
    if constexpr (kPack) std::memcpy(out + 1, v.pos, 12);
  }
  v.skip = skip;
  if constexpr (kPack) {
    out[0] = skip;
    out += 13;
  }
  if (color_[0].type != NOT_PRESENT) {
    const u8* p = fetch(color_[0], ARRAY_COLOR0, src, 4);
    const std::array<u8, 4> c = p ? std::array<u8, 4>{p[0], p[1], p[2], p[3]} : kWhite;
    v.color[0] = c;
    v.color[1] = kWhite;
    if constexpr (kPack) {
      std::memcpy(out, c.data(), 4);
      std::memcpy(out + 4, kWhite.data(), 4);
      out += 8;
    }
  }
  if (num_tex_slots_) {
    float t[2] = {0.0f, 0.0f};
    if (const u8* p = fetch(tex_[0], ARRAY_TEX0, src, 8)) {
      t[0] = std::bit_cast<float>(be32(p));
      t[1] = std::bit_cast<float>(be32(p + 4));
    }
    v.tex[0][0] = t[0];
    v.tex[0][1] = t[1];
    if constexpr (kPack) {
      put(out, t[0]);
      put(out + 4, t[1]);
      out += 8;
    }
  }
  return out;
}

template <bool kPack>
GX_INLINE u8* VertexLoader::load_impl(const u8* src, InputVertex& v, u8* out) const {
  if (fast_) return load_fast<kPack>(src, v, out);
  // Matrix indices: from the vertex if present, else the XF registers (set
  // by begin()).
  if (matrix_flags_) {
    const u8 pm = static_cast<u8>((matrix_flags_ & 1) ? (*src++ & 0x3F) : default_posmtx_);
    v.posmtx = pm;
    if constexpr (kPack) out[0] = pm;
    for (u32 i = 0; i < 8; ++i) {
      const u8 tm = static_cast<u8>((matrix_flags_ & (2u << i)) ? (*src++ & 0x3F) : default_texmtx_[i]);
      v.texmtx[i] = tm;
      if constexpr (kPack) out[1 + i] = tm;
    }
    if constexpr (kPack) out += 9;
  }

  // Position. An index of all ones means "skip this vertex".
  bool skip = false;
  if (pos_.type == INDEX8 && *src == 0xFF) skip = true;
  if (pos_.type == INDEX16 && be16(src) == 0xFFFF) skip = true;
  if (const u8* p = fetch(pos_, ARRAY_POSITION, src, pos_bytes_)) {
    const u32 step = kComponentSize[pos_.format];
    const float x = component(p, pos_.format, pos_.scale);
    const float y = component(p + step, pos_.format, pos_.scale);
    const float z = pos_.count == 3 ? component(p + 2 * step, pos_.format, pos_.scale) : 0.0f;
    v.pos[0] = x;
    v.pos[1] = y;
    v.pos[2] = z;
    if constexpr (kPack) {
      put(out + 1, x);
      put(out + 5, y);
      put(out + 9, z);
    }
  } else {
    skip = true;  // the position keeps its last value
    if constexpr (kPack) std::memcpy(out + 1, v.pos, 12);
  }
  v.skip = skip;
  if constexpr (kPack) {
    out[0] = skip;
    out += 13;
  }

  if (normal_.type != NOT_PRESENT) out = load_normals<kPack>(src, v, out);
  if (colors_present_) out = load_colors<kPack>(src, v, out);

  // Texture coordinates (begin() zeroed the ones the vertices lack).
  for (u32 s = 0; s < num_tex_slots_; ++s) {
    const u32 i = tex_slots_[s];
    const Attr& t = tex_[i];
    const u32 step = kComponentSize[t.format];
    float c[2] = {0.0f, 0.0f};
    if (const u8* p = fetch(t, ARRAY_TEX0 + i, src, t.count * step)) {
      c[0] = component(p, t.format, t.scale);
      if (t.count == 2) c[1] = component(p + step, t.format, t.scale);
    }
    v.tex[i][0] = c[0];
    v.tex[i][1] = c[1];
    if constexpr (kPack) {
      put(out, c[0]);
      put(out + 4, c[1]);
      out += 8;
    }
  }
  return out;
}

GX_INLINE std::array<u8, 4> VertexLoader::read_color(const u8* p, u32 format) {
  auto expand4 = [](u32 v) { return static_cast<u8>(v * 17); };
  auto expand5 = [](u32 v) { return static_cast<u8>((v << 3) | (v >> 2)); };
  auto expand6 = [](u32 v) { return static_cast<u8>((v << 2) | (v >> 4)); };
  switch (format) {
    case 0: {  // RGB565
      const u32 v = be16(p);
      return {expand5(v >> 11), expand6((v >> 5) & 0x3F), expand5(v & 0x1F), 0xFF};
    }
    case 1:  // RGB888
    case 2:  // RGB888x
      return {p[0], p[1], p[2], 0xFF};
    case 3:  // RGBA4444
      return {expand4(p[0] >> 4), expand4(p[0] & 0xF), expand4(p[1] >> 4), expand4(p[1] & 0xF)};
    case 4: {  // RGBA6666
      const u32 v = (u32{p[0]} << 16) | (u32{p[1]} << 8) | p[2];
      return {expand6(v >> 18), expand6((v >> 12) & 0x3F), expand6((v >> 6) & 0x3F), expand6(v & 0x3F)};
    }
    default:  // RGBA8888
      return {p[0], p[1], p[2], p[3]};
  }
}

// Inline in the draw loop (the per-vector helper was a call per normal).
template <bool kPack>
GX_INLINE u8* VertexLoader::load_normals(const u8*& src, InputVertex& v, u8* out) const {
  // Normal (and tangent/binormal). Absent normals keep the last values loaded.
  const u32 format = normal_.format;
  const float scale = normal_.scale;
  const u32 step = kComponentSize[format];
  const u32 vectors = normal_.count == 9 ? 3 : 1;
  if (normal_index3_ && normal_.type != DIRECT) {
    for (u32 k = 0; k < 3; ++k) {
      // Each index selects a whole NBT entry; take its k-th vector.
      if (const u8* p = fetch(normal_, ARRAY_NORMAL, src, 9 * step)) {
        read_vec<kPack>(p + 3 * k * step, format, scale, v.normal[k], out + 12 * k);
      } else if constexpr (kPack) {
        std::memcpy(out + 12 * k, v.normal[k], 12);
      }
    }
  } else if (const u8* p = fetch(normal_, ARRAY_NORMAL, src, normal_.count * step)) {
    read_vec<kPack>(p, format, scale, v.normal[0], out);
    if (vectors == 3) {
      read_vec<kPack>(p + 3 * step, format, scale, v.normal[1], out + 12);
      read_vec<kPack>(p + 6 * step, format, scale, v.normal[2], out + 24);
    }
  } else if constexpr (kPack) {
    std::memcpy(out, v.normal, 12 * vectors);
  }
  if constexpr (kPack) out += 12 * vectors;
  return out;
}

template <bool kPack>
GX_INLINE u8* VertexLoader::load_colors(const u8*& src, InputVertex& v, u8* out) const {
  // Colour 0 feeds channel 0 and colour 1 channel 1 when both are present; a
  // lone colour 1 feeds channel 0. Missing colours are white.
  constexpr std::array<u8, 4> kWhite{0xFF, 0xFF, 0xFF, 0xFF};
  std::array<u8, 4> colors[2] = {kWhite, kWhite};
  bool present[2] = {false, false};
  for (u32 i = 0; i < 2; ++i) {
    if (color_[i].type == NOT_PRESENT) continue;
    if (const u8* p = fetch(color_[i], ARRAY_COLOR0 + i, src, kColorSize[color_[i].format])) {
      colors[i] = read_color(p, color_[i].format);
      present[i] = true;
    }
  }
  std::array<u8, 4> c0, c1;
  if (present[0]) {
    c0 = colors[0];
    c1 = present[1] ? colors[1] : kWhite;
  } else {
    c0 = present[1] ? colors[1] : kWhite;
    c1 = kWhite;
  }
  v.color[0] = c0;
  v.color[1] = c1;
  if constexpr (kPack) {
    std::memcpy(out, c0.data(), 4);
    std::memcpy(out + 4, c1.data(), 4);
    out += 8;
  }
  return out;
}

}  // namespace gx
