// SPDX-License-Identifier: GPL-3.0-or-later

#include "ppc/ops.h"

namespace ppc {

void reset_context(Context& ctx) {
  std::memset(&ctx, 0, sizeof(ctx));
  ctx.spr[spr::PVR] = GEKKO_PVR;
  // What the IPL leaves behind: paired singles, quantized load/store and the
  // write-gather pipe enabled; translation and FP enabled in the MSR.
  ctx.spr[spr::HID2] = HID2_LSQE | HID2_WPE | HID2_PSE;
  ctx.spr[spr::WPAR] = GATHER_PIPE_BASE & 0x1FFFFFFF;
  ctx.msr = 0x00002032;  // FP | IR | DR
}

void to_saved(const Context& c, SavedContext& s) {
  std::memset(&s, 0, sizeof(s));
  std::memcpy(s.gpr, c.gpr, sizeof(s.gpr));
  std::memcpy(s.fpr, c.fpr, sizeof(s.fpr));
  s.cr = get_cr(c);
  s.lr = c.lr;
  s.ctr = c.ctr;
  s.xer_so = c.xer_so;
  s.xer_ov = c.xer_ov;
  s.xer_ca = c.xer_ca;
  s.xer_bc = c.xer_bc;
  s.fpscr = get_fpscr(c);
  s.msr = c.msr;
  s.pc = c.pc;
  s.reserve_addr = c.reserve_addr;
  s.reserve = c.reserve;
  s.exception_return = c.exception_return;
  std::memcpy(s.sr, c.sr, sizeof(s.sr));
  std::memcpy(s.spr, c.spr, sizeof(s.spr));
}

void from_saved(Context& c, const SavedContext& s) {
  std::memcpy(c.gpr, s.gpr, sizeof(c.gpr));
  std::memcpy(c.fpr, s.fpr, sizeof(c.fpr));
  set_cr(c, s.cr);
  c.lr = s.lr;
  c.ctr = s.ctr;
  c.xer_so = s.xer_so;
  c.xer_ov = s.xer_ov;
  c.xer_ca = s.xer_ca;
  c.xer_bc = s.xer_bc;
  set_fpscr(c, s.fpscr);
  c.msr = s.msr;
  c.pc = s.pc;
  c.reserve_addr = s.reserve_addr;
  c.reserve = s.reserve;
  c.exception_return = s.exception_return;
  std::memcpy(c.sr, s.sr, sizeof(c.sr));
  std::memcpy(c.spr, s.spr, sizeof(c.spr));
}

namespace op {

// Locked cache <-> memory DMA, triggered by setting DMA_L[T]. Completes
// instantly (as in Dolphin).
void locked_cache_dma(Context& c, u8* base) {
  const u32 dmau = c.spr[spr::DMAU];
  const u32 dmal = c.spr[spr::DMAL];
  const u32 mem_addr = (dmau & ~31u) & 0x1FFFFFFF;  // physical
  const u32 lc_addr = (dmal & ~31u) & (LOCKED_CACHE_SIZE - 1);
  u32 lines = ((dmau & 31) << 2) | ((dmal >> 2) & 3);
  if (lines == 0) lines = 128;
  const u32 bytes = lines * 32;

  u8* ram = base + (MEM1_CACHED | mem_addr);
  u8* lc = base + LOCKED_CACHE_BASE + lc_addr;
  const u32 lc_room = LOCKED_CACHE_SIZE - lc_addr;
  const u32 n = bytes < lc_room ? bytes : lc_room;
  if (dmal & 0x10)
    std::memcpy(lc, ram, n);  // load: memory -> locked cache
  else
    std::memcpy(ram, lc, n);  // store: locked cache -> memory
  c.spr[spr::DMAL] &= ~2u;    // clear T
}

}  // namespace op
}  // namespace ppc
