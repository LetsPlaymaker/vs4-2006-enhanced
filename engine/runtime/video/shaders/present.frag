// SPDX-License-Identifier: GPL-3.0-or-later
//
// Presents the XFB, scaled down by averaging: each window pixel is the mean
// of the source over its footprint (up to 4x4 bilinear taps per axis pair),
// so a picture drawn at a higher internal resolution than the window's
// (supersampling) is smoothed instead of skipping pixels. Scaled up, it is
// the one bilinear sample blit.frag takes.
#version 450

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

layout(set = 2, binding = 0) uniform sampler2D source;

layout(std140, set = 3, binding = 0) uniform PresentBlock {
  vec4 scale;  // xy: one source texel in uv; zw: source texels per window pixel
};

void main() {
  const vec2 ratio = max(scale.zw, vec2(1.0));
  const ivec2 taps = clamp(ivec2(ceil(ratio - 0.01)), ivec2(1), ivec2(4));
  const vec2 footprint = ratio * scale.xy;
  const vec2 step = footprint / vec2(taps);
  const vec2 start = v_uv - 0.5 * footprint + 0.5 * step;
  vec3 sum = vec3(0.0);
  for (int y = 0; y < taps.y; ++y)
    for (int x = 0; x < taps.x; ++x) sum += texture(source, start + step * vec2(x, y)).rgb;
  out_color = vec4(sum / float(taps.x * taps.y), 1.0);
}
