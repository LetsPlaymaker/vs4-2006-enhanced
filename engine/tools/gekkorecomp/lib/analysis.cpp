// SPDX-License-Identifier: GPL-3.0-or-later

#include "analysis.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <deque>
#include <string_view>
#include <unordered_set>

namespace recomp {

using gekko::Op;
namespace f = gekko::fields;

const char* access_kind_name(AccessKind k) {
  switch (k) {
    case AccessKind::Ram: return "Ram";
    case AccessKind::Mmio: return "Mmio";
    case AccessKind::GatherPipe: return "GatherPipe";
    case AccessKind::Checked: return "Checked";
  }
  return "Checked";
}

AccessKind classify_address(u32 ea) {
  if ((ea >> 16) == 0xCC00) return (ea & 0xFFFFF000) == 0xCC008000 ? AccessKind::GatherPipe : AccessKind::Mmio;
  if ((ea >> 24) == 0xC8) return AccessKind::Mmio;  // the CPU's window onto the EFB
  // MEM1 (up to the 64 MiB Dolphin allows), both views, and the locked cache.
  if ((ea >= 0x80000000 && ea < 0x84000000) || (ea >= 0xC0000000 && ea < 0xC4000000) ||
      (ea >= 0xE0000000 && ea < 0xE0004000))
    return AccessKind::Ram;
  return AccessKind::Checked;
}

std::string sanitize_identifier(const std::string& name, u32 address) {
  static const std::unordered_set<std::string> kReserved = {
      "alignas", "alignof", "and", "and_eq", "asm", "auto", "bitand", "bitor", "bool", "break",
      "case", "catch", "char", "class", "compl", "concept", "const", "consteval", "constexpr",
      "constinit", "const_cast", "continue", "co_await", "co_return", "co_yield", "decltype",
      "default", "delete", "do", "double", "dynamic_cast", "else", "enum", "explicit", "export",
      "extern", "false", "float", "for", "friend", "goto", "if", "inline", "int", "long",
      "mutable", "namespace", "new", "noexcept", "not", "not_eq", "nullptr", "operator", "or",
      "or_eq", "private", "protected", "public", "register", "reinterpret_cast", "requires",
      "return", "short", "signed", "sizeof", "static", "static_assert", "static_cast", "struct",
      "switch", "template", "this", "thread_local", "throw", "true", "try", "typedef", "typeid",
      "typename", "union", "unsigned", "using", "virtual", "void", "volatile", "wchar_t",
      "while", "xor", "xor_eq", "main", "ctx", "base", "ppc", "guest"};
  char fallback[32];
  std::snprintf(fallback, sizeof(fallback), "fn_%08X", address);
  if (name.empty()) return fallback;

  std::string out;
  out.reserve(name.size());
  for (char ch : name) {
    const unsigned char u = static_cast<unsigned char>(ch);
    out += (std::isalnum(u) || ch == '_') ? ch : '_';
  }
  if (std::isdigit(static_cast<unsigned char>(out[0]))) out = "_" + out;
  // Identifiers with a double underscore or a leading underscore + capital are
  // reserved to the implementation; avoid clashing with anything real.
  const bool reserved = kReserved.count(out) || out.find("__") != std::string::npos ||
                        (out.size() > 1 && out[0] == '_' && std::isupper(static_cast<unsigned char>(out[1])));
  if (reserved) {
    char suffix[16];
    std::snprintf(suffix, sizeof(suffix), "_%08X", address);
    // Collapse double underscores so the result is not itself reserved.
    std::string collapsed;
    for (char ch : out) {
      if (ch == '_' && !collapsed.empty() && collapsed.back() == '_') continue;
      collapsed += ch;
    }
    if (!collapsed.empty() && collapsed[0] == '_') collapsed = "f" + collapsed;
    out = collapsed + suffix;
  }
  return out;
}

// ---- Program --------------------------------------------------------------------------------

bool Program::build(const Dol& dol, const SymbolFile* symbols, const Config& config,
                    std::string* error) {
  dol_ = &dol;
  config_ = &config;
  functions_.clear();
  by_entry_.clear();
  object_sizes_.clear();
  warnings_.clear();

  std::map<u32, Function> fns;
  if (symbols) {
    for (const Symbol& s : symbols->symbols) {
      if (s.type == Symbol::Type::Object && s.size) object_sizes_[s.address] = *s.size;
      if (s.type != Symbol::Type::Function) continue;
      if (!s.size || *s.size == 0) continue;
      if (!dol.is_text(s.address)) {
        warnings_.push_back("function " + s.name + " is not in a text section; skipped");
        continue;
      }
      fns[s.address] = Function{s.address, s.address + *s.size, s.name, {}};
    }
  }
  for (const FunctionOverride& o : config.functions) {
    Function& fn = fns[o.address];
    fn.start = o.address;
    fn.end = o.address + o.size;
    if (!o.name.empty()) fn.symbol = o.name;
  }
  if (fns.empty()) {
    if (error) *error = "no functions: provide a symbols file or [[function]] entries";
    return false;
  }

  std::set<std::string> used_names;
  for (auto& [addr, fn] : fns) {
    if ((fn.start & 3) || (fn.end & 3) || fn.end <= fn.start) {
      warnings_.push_back("function " + fn.symbol + " has a bad range; skipped");
      continue;
    }
    // Trim to the text section it starts in.
    const DolSection* sec = dol.section_at(fn.start, 4);
    if (!sec || !sec->text) {
      warnings_.push_back("function " + fn.symbol + " is not in a text section; skipped");
      continue;
    }
    if (fn.end > sec->address + sec->size) fn.end = sec->address + sec->size;
    // Resolve overlaps with the previous function by truncating it.
    if (!functions_.empty() && functions_.back().end > fn.start) {
      warnings_.push_back("function " + functions_.back().cpp_name + " overlaps " + fn.symbol +
                          "; truncated");
      functions_.back().end = fn.start;
    }
    std::string name = sanitize_identifier(fn.symbol, fn.start);
    if (!used_names.insert(name).second) {
      char suffix[16];
      std::snprintf(suffix, sizeof(suffix), "_%08X", fn.start);
      name += suffix;
      used_names.insert(name);
    }
    fn.cpp_name = name;
    functions_.push_back(fn);
  }
  for (std::size_t i = 0; i < functions_.size(); ++i) by_entry_[functions_[i].start] = i;
  add_secondary_entries(symbols, &used_names);
  return true;
}

// Calls and branches from one function into the middle of another (the SDK's
// _savegpr_N / _restgpr_N entry points into __save_gpr / __restore_gpr, and
// tail branches into shared code) would otherwise leave recompiled code for
// the interpreter. Each such target gets its own function: a copy of the code
// from there to the end of the function it is in.
void Program::add_secondary_entries(const SymbolFile* symbols, std::set<std::string>* used_names) {
  std::map<u32, std::string> labels;
  if (symbols)
    for (const Symbol& s : symbols->symbols)
      if (s.type == Symbol::Type::Label) labels.emplace(s.address, s.name);

  auto containing = [&](u32 addr) -> const Function* {
    auto it = by_entry_.upper_bound(addr);
    if (it == by_entry_.begin()) return nullptr;
    const Function& fn = functions_[std::prev(it)->second];
    return addr > fn.start && addr < fn.end ? &fn : nullptr;
  };

  std::map<u32, u32> entries;  // entry -> end
  for (const Function& fn : functions_) {
    for (u32 pc = fn.start; pc < fn.end; pc += 4) {
      const u32 raw = instruction(pc);
      const Op op = gekko::decode(raw);
      if (op != Op::b && op != Op::bc) continue;
      const s32 disp = op == Op::b ? f::li::get(raw) : f::bd::get(raw);
      const u32 target = (f::aa::get(raw) ? 0 : pc) + static_cast<u32>(disp);
      if (target >= fn.start && target < fn.end) continue;  // a local branch
      if (by_entry_.count(target) || (target & 3)) continue;
      if (const Function* other = containing(target)) entries.emplace(target, other->end);
    }
  }

  for (const auto& [start, end] : entries) {
    Function fn;
    fn.start = start;
    fn.end = end;
    if (const auto it = labels.find(start); it != labels.end()) fn.symbol = it->second;
    std::string name = sanitize_identifier(fn.symbol, start);
    if (!used_names->insert(name).second) {
      char suffix[16];
      std::snprintf(suffix, sizeof(suffix), "_%08X", start);
      name += suffix;
      used_names->insert(name);
    }
    fn.cpp_name = name;
    functions_.push_back(fn);
  }
  for (std::size_t i = 0; i < functions_.size(); ++i) by_entry_[functions_[i].start] = i;
}

const Function* Program::function_at(u32 entry) const {
  const auto it = by_entry_.find(entry);
  return it == by_entry_.end() ? nullptr : &functions_[it->second];
}

u32 Program::instruction(u32 addr) const {
  if (const auto it = config_->patches.find(addr); it != config_->patches.end()) return it->second;
  u32 v = 0;
  dol_->read_u32(addr, &v);
  return v;
}

std::optional<u32> Program::object_size(u32 addr) const {
  const auto it = object_sizes_.find(addr);
  if (it == object_sizes_.end()) return std::nullopt;
  return it->second;
}

// ---- Function analysis --------------------------------------------------------------------

namespace {

constexpr u32 kVolatileGprs = 0x00001FF9;  // r0, r3-r12

struct RegState {
  std::array<u32, 32> value{};
  u32 known = 0;  // bit n: r<n> holds a known constant

  bool is_known(u32 r) const { return (known >> r) & 1; }
  void set(u32 r, u32 v) {
    value[r] = v;
    known |= 1u << r;
  }
  void clobber(u32 mask) { known &= ~mask; }

  // Meet: keep only constants both states agree on. Returns true if changed.
  bool meet(const RegState& o) {
    u32 agree = known & o.known;
    for (u32 r = 0; r < 32; ++r)
      if ((agree >> r & 1) && value[r] != o.value[r]) agree &= ~(1u << r);
    const bool changed = agree != known;
    known = agree;
    return changed;
  }
};

bool is_call(Op op, u32 raw) {
  switch (op) {
    case Op::b:
    case Op::bc:
    case Op::bclr:
    case Op::bcctr: return f::lk::get(raw) != 0;
    default: return false;
  }
}

bool is_branch(Op op) {
  return op == Op::b || op == Op::bc || op == Op::bclr || op == Op::bcctr || op == Op::rfi;
}

bool branch_always(u32 bo) { return (bo & 0x14) == 0x14; }

void transfer(RegState& s, u32 raw, Op op) {
  const u32 rd = f::rD::get(raw), ra = f::rA::get(raw), rb = f::rB::get(raw);
  switch (op) {
    case Op::addi:
    case Op::addis: {
      const u32 imm = op == Op::addi ? static_cast<u32>(f::simm::get(raw))
                                     : static_cast<u32>(f::simm::get(raw)) << 16;
      if (ra == 0) s.set(rd, imm);
      else if (s.is_known(ra)) s.set(rd, s.value[ra] + imm);
      else s.clobber(1u << rd);
      return;
    }
    case Op::ori:
    case Op::oris:
    case Op::xori:
    case Op::xoris: {
      const u32 rs = rd;  // rS field
      u32 imm = f::uimm::get(raw);
      if (op == Op::oris || op == Op::xoris) imm <<= 16;
      if (s.is_known(rs)) {
        const bool is_or = op == Op::ori || op == Op::oris;
        s.set(ra, is_or ? (s.value[rs] | imm) : (s.value[rs] ^ imm));
      } else {
        s.clobber(1u << ra);
      }
      return;
    }
    case Op::or_: {
      const u32 rs = rd;
      if (s.is_known(rs) && s.is_known(rb)) s.set(ra, s.value[rs] | s.value[rb]);
      else s.clobber(1u << ra);
      return;
    }
    case Op::rlwinm: {
      const u32 rs = rd;
      if (s.is_known(rs)) {
        const u32 sh = f::sh::get(raw), mb = f::mb::get(raw), me = f::me::get(raw);
        const u32 begin = 0xFFFFFFFFu >> mb, end = 0x7FFFFFFFu >> me;
        u32 mask = begin ^ end;
        if (me < mb) mask = ~mask;
        const u32 v = s.value[rs];
        s.set(ra, ((v << sh) | (sh ? v >> (32 - sh) : 0)) & mask);
      } else {
        s.clobber(1u << ra);
      }
      return;
    }
    default:
      break;
  }
  if (is_call(op, raw)) {
    s.clobber(kVolatileGprs);
    return;
  }
  s.clobber(gekko::gpr_writes(raw, op));
}

bool is_stack_or_sda(u32 r) { return r == 1 || r == 2 || r == 13; }

AccessKind classify_access(const RegState& s, u32 raw, Op op) {
  const gekko::OpInfo& info = gekko::op_info(op);
  const bool update = (info.flags & gekko::F_UPD) != 0;
  const u32 ra = f::rA::get(raw), rb = f::rB::get(raw);

  // Base part: rA, or literal 0 when rA == 0 in a non-update form.
  const bool base_zero = ra == 0 && !update;
  const bool base_known = base_zero || s.is_known(ra);
  const u32 base_value = base_zero ? 0 : s.value[ra];

  switch (info.sig) {
    case gekko::Sig::D_LOAD:
    case gekko::Sig::D_STORE:
    case gekko::Sig::D_FLOAD:
    case gekko::Sig::D_FSTORE:
    case gekko::Sig::PSQ_D:
    case gekko::Sig::X_LSWI:
    case gekko::Sig::X_STSWI: {
      s32 disp = 0;
      if (info.sig == gekko::Sig::PSQ_D) disp = f::psq_d::get(raw);
      else if (info.sig != gekko::Sig::X_LSWI && info.sig != gekko::Sig::X_STSWI) disp = f::d::get(raw);
      if (base_known) return classify_address(base_value + static_cast<u32>(disp));
      if (is_stack_or_sda(ra)) return AccessKind::Ram;
      return AccessKind::Checked;
    }
    default: {
      // Indexed forms: EA = (rA|0) + rB.
      if (base_known && s.is_known(rb)) return classify_address(base_value + s.value[rb]);
      if ((!base_zero && is_stack_or_sda(ra)) || is_stack_or_sda(rb)) return AccessKind::Ram;
      // A known RAM address plus an unknown index (array or jump-table access)
      // stays in RAM: reaching the I/O page would need an index near 0x4C000000.
      if ((!base_zero && base_known && classify_address(base_value) == AccessKind::Ram) ||
          (s.is_known(rb) && classify_address(s.value[rb]) == AccessKind::Ram))
        return AccessKind::Ram;
      return AccessKind::Checked;
    }
  }
}

struct Block {
  u32 start = 0;
  u32 end = 0;  // exclusive
  std::vector<u32> successors;
  RegState in;
  bool reached = false;
};

// ---- Lanes that hold single-precision values -----------------------------------
//
// A lane of a floating-point register "holds a single" when its double is
// exactly a single-precision value (or a NaN): what a single load, a single
// or paired-single operation (the runtime rounds their results with
// force_single), or a quantized load leaves there. For an operation whose
// operands all hold singles, the Gekko's single-precision arithmetic equals
// the host's: frC's rounding to 25 bits changes nothing, and a single
// rounding of the exact result is what the runtime's double computation with
// its tie correction gives. The runtime's "_k" forms compute so and take the
// full path for any result that is not a normal finite number (NaN,
// infinity, a denormal or zero: where NI's flush and NaN propagation decide).
//
// Known only within a function, from its instructions: unknown at its entry,
// after any call, system call or hook, and where a register is written by
// anything not listed (a double operation, lfd, fctiw...). Interrupts at the
// back-edges' safe points restore every register as it was.
struct FpLanes {
  u32 s0 = 0, s1 = 0;  // bit n: ps0 / ps1 of fN holds a single

  bool meet(const FpLanes& o) {
    const u32 n0 = s0 & o.s0, n1 = s1 & o.s1;
    const bool changed = n0 != s0 || n1 != s1;
    s0 = n0;
    s1 = n1;
    return changed;
  }
};

bool lane(u32 lanes, u32 r) { return (lanes >> r) & 1; }
void put(u32& lanes, u32 r, bool single) { lanes = (lanes & ~(1u << r)) | (u32{single} << r); }

bool writes_fpr(Op op) {
  for (const gekko::FieldDesc& fd : gekko::sig_fields(gekko::op_info(op).sig))
    if (fd.kind == gekko::FieldKind::Fpr && std::string_view(fd.name) == "frD") return !gekko::is_store(op);
  return false;
}

void transfer_lanes(FpLanes& s, u32 raw, Op op, bool hooked) {
  if (hooked || is_call(op, raw) || op == Op::sc || op == Op::rfi) {
    s = {};
    return;
  }
  const u32 d = f::frD::get(raw), a = f::frA::get(raw), b = f::frB::get(raw), c = f::frC::get(raw);
  const FpLanes old = s;
  switch (op) {
    case Op::lfs: case Op::lfsu: case Op::lfsx: case Op::lfsux:
    case Op::psq_l: case Op::psq_lu: case Op::psq_lx: case Op::psq_lux:
    case Op::fadds: case Op::fsubs: case Op::fmuls: case Op::fdivs: case Op::frsp:
    case Op::fmadds: case Op::fmsubs: case Op::fnmadds: case Op::fnmsubs:
    case Op::ps_add: case Op::ps_sub: case Op::ps_mul: case Op::ps_div:
    case Op::ps_madd: case Op::ps_msub: case Op::ps_nmadd: case Op::ps_nmsub:
    case Op::ps_muls0: case Op::ps_muls1: case Op::ps_madds0: case Op::ps_madds1:
    case Op::ps_sum0: case Op::ps_sum1: case Op::ps_rsqrte:
      put(s.s0, d, true);
      put(s.s1, d, true);
      return;
    case Op::fmr: case Op::fneg: case Op::fabs_: case Op::fnabs:  // ps0 only
      put(s.s0, d, lane(old.s0, b));
      return;
    case Op::fsel:
      put(s.s0, d, lane(old.s0, c) && lane(old.s0, b));
      return;
    case Op::ps_mr: case Op::ps_neg: case Op::ps_abs: case Op::ps_nabs:
      put(s.s0, d, lane(old.s0, b));
      put(s.s1, d, lane(old.s1, b));
      return;
    case Op::ps_sel:
      put(s.s0, d, lane(old.s0, c) && lane(old.s0, b));
      put(s.s1, d, lane(old.s1, c) && lane(old.s1, b));
      return;
    case Op::ps_merge00: put(s.s0, d, lane(old.s0, a)); put(s.s1, d, lane(old.s0, b)); return;
    case Op::ps_merge01: put(s.s0, d, lane(old.s0, a)); put(s.s1, d, lane(old.s1, b)); return;
    case Op::ps_merge10: put(s.s0, d, lane(old.s1, a)); put(s.s1, d, lane(old.s0, b)); return;
    case Op::ps_merge11: put(s.s0, d, lane(old.s1, a)); put(s.s1, d, lane(old.s1, b)); return;
    default:
      if (writes_fpr(op)) {
        put(s.s0, d, false);
        put(s.s1, d, false);
      }
      return;
  }
}

// Whether every operand lane `op` reads holds a single (and it has a "_k" form).
bool single_operands(const FpLanes& s, u32 raw, Op op) {
  const u32 a = f::frA::get(raw), b = f::frB::get(raw), c = f::frC::get(raw), st = f::frS::get(raw);
  auto both = [&](u32 r) { return lane(s.s0, r) && lane(s.s1, r); };
  switch (op) {
    case Op::stfs: case Op::stfsu: case Op::stfsx: case Op::stfsux: return lane(s.s0, st);
    case Op::psq_st: case Op::psq_stu: case Op::psq_stx: case Op::psq_stux: return both(st);
    case Op::fadds: case Op::fsubs: case Op::fdivs: return lane(s.s0, a) && lane(s.s0, b);
    case Op::fmuls: return lane(s.s0, a) && lane(s.s0, c);
    case Op::fmadds: case Op::fmsubs: case Op::fnmadds: case Op::fnmsubs:
      return lane(s.s0, a) && lane(s.s0, c) && lane(s.s0, b);
    case Op::ps_add: case Op::ps_sub: case Op::ps_div: return both(a) && both(b);
    case Op::ps_mul: return both(a) && both(c);
    case Op::ps_madd: case Op::ps_msub: case Op::ps_nmadd: case Op::ps_nmsub: return both(a) && both(c) && both(b);
    case Op::ps_muls0: return both(a) && lane(s.s0, c);
    case Op::ps_muls1: return both(a) && lane(s.s1, c);
    case Op::ps_madds0: return both(a) && both(b) && lane(s.s0, c);
    case Op::ps_madds1: return both(a) && both(b) && lane(s.s1, c);
    case Op::ps_sum0: return lane(s.s0, a) && lane(s.s1, b) && lane(s.s1, c);
    case Op::ps_sum1: return lane(s.s0, a) && lane(s.s1, b) && lane(s.s0, c);
    default: return false;
  }
}

}  // namespace

FunctionAnalysis Program::analyze(const Function& fn) const {
  FunctionAnalysis a;
  a.function = &fn;
  const u32 count = (fn.end - fn.start) / 4;
  a.code.resize(count);
  a.ops.resize(count);
  for (u32 i = 0; i < count; ++i) {
    a.code[i] = instruction(fn.start + 4 * i);
    a.ops[i] = gekko::decode(a.code[i]);
  }
  auto inside = [&](u32 addr) { return addr >= fn.start && addr < fn.end; };
  auto branch_target = [&](u32 pc, u32 raw, Op op) -> u32 {
    const u32 abs = f::aa::get(raw);
    const s32 disp = op == Op::b ? f::li::get(raw) : f::bd::get(raw);
    return (abs ? 0 : pc) + static_cast<u32>(disp);
  };

  RegState entry;
  if (config_->sda_base) entry.set(13, *config_->sda_base);
  if (config_->sda2_base) entry.set(2, *config_->sda2_base);

  // Manual jump tables from the config.
  for (const JumpTableOverride& j : config_->jump_tables) {
    if (!inside(j.bctr)) continue;
    JumpTable t;
    t.table = j.table;
    for (u32 i = 0; i < j.count; ++i) {
      u32 target = 0;
      if (dol_->read_u32(j.table + 4 * i, &target)) t.targets.push_back(target);
    }
    a.jump_tables[j.bctr] = t;
  }

  // Iterate: block construction + dataflow + jump table discovery, until no
  // new jump tables appear (each new table adds labels and edges).
  std::map<u32, Block> blocks;
  for (int round = 0; round < 8; ++round) {
    // Labels: direct branch targets inside the function and jump table targets.
    a.labels.clear();
    for (u32 i = 0; i < count; ++i) {
      const u32 pc = fn.start + 4 * i;
      const Op op = a.ops[i];
      if ((op == Op::b || op == Op::bc) && !(op == Op::b && f::lk::get(a.code[i]))) {
        const u32 t = branch_target(pc, a.code[i], op);
        if (inside(t) && !f::lk::get(a.code[i])) a.labels.insert(t);
      }
    }
    for (const auto& [pc, jt] : a.jump_tables)
      for (u32 t : jt.targets)
        if (inside(t)) a.labels.insert(t);

    // Blocks.
    std::set<u32> leaders = {fn.start};
    for (u32 l : a.labels) leaders.insert(l);
    for (u32 i = 0; i < count; ++i) {
      const Op op = a.ops[i];
      if ((is_branch(op) || op == Op::sc) && i + 1 < count) leaders.insert(fn.start + 4 * (i + 1));
    }
    blocks.clear();
    for (auto it = leaders.begin(); it != leaders.end(); ++it) {
      Block b;
      b.start = *it;
      auto next = std::next(it);
      b.end = next == leaders.end() ? fn.end : *next;
      blocks[b.start] = b;
    }
    for (auto& [start, b] : blocks) {
      const u32 last = b.end - 4;
      const u32 raw = a.word(last);
      const Op op = a.op(last);
      const bool lk = is_branch(op) && op != Op::rfi && f::lk::get(raw);
      auto add = [&](u32 t) {
        if (inside(t)) b.successors.push_back(t);
      };
      switch (op) {
        case Op::b:
          if (lk) add(b.end);
          else add(branch_target(last, raw, op));
          break;
        case Op::bc:
          if (lk) {
            add(b.end);
          } else {
            add(branch_target(last, raw, op));
            if (!branch_always(f::bo::get(raw))) add(b.end);
          }
          break;
        case Op::bclr:
          if (lk || !branch_always(f::bo::get(raw))) add(b.end);
          break;
        case Op::bcctr:
          if (lk) {
            add(b.end);
          } else {
            if (const auto jt = a.jump_tables.find(last); jt != a.jump_tables.end())
              for (u32 t : jt->second.targets) add(t);
            if (!branch_always(f::bo::get(raw))) add(b.end);
          }
          break;
        case Op::rfi:
          break;
        default:
          add(b.end);
          break;
      }
    }

    // Dataflow to a fixpoint.
    std::deque<u32> work = {fn.start};
    blocks[fn.start].in = entry;
    blocks[fn.start].reached = true;
    while (!work.empty()) {
      Block& b = blocks[work.front()];
      work.pop_front();
      RegState s = b.in;
      for (u32 pc = b.start; pc < b.end; pc += 4) transfer(s, a.word(pc), a.op(pc));
      for (u32 succ : b.successors) {
        Block& sb = blocks[succ];
        if (!sb.reached) {
          sb.reached = true;
          sb.in = s;
          work.push_back(succ);
        } else if (sb.in.meet(s)) {
          work.push_back(succ);
        }
      }
    }
    // Blocks not reached from the entry (only reachable through code we could
    // not resolve) get the conservative entry state.
    for (auto& [start, b] : blocks)
      if (!b.reached) b.in = entry;

    // Jump table discovery for unresolved bctr.
    bool found_new = false;
    for (auto& [start, b] : blocks) {
      const u32 last = b.end - 4;
      const u32 raw = a.word(last);
      if (a.op(last) != Op::bcctr || f::lk::get(raw) || a.jump_tables.count(last)) continue;

      // Replay the block to get the state before each instruction.
      std::vector<RegState> before;
      RegState s = b.in;
      for (u32 pc = b.start; pc < b.end; pc += 4) {
        before.push_back(s);
        transfer(s, a.word(pc), a.op(pc));
      }
      // mtctr rX ... lwzx rX, rA, rB with rA a known table address.
      std::optional<u32> ctr_reg;
      u32 mtctr_pc = 0;
      for (u32 pc = last; pc > b.start;) {
        pc -= 4;
        if (a.op(pc) == Op::mtspr && f::spr::get(a.word(pc)) == 9) {
          ctr_reg = f::rS::get(a.word(pc));
          mtctr_pc = pc;
          break;
        }
      }
      if (!ctr_reg) continue;
      for (u32 pc = mtctr_pc; pc > b.start;) {
        pc -= 4;
        const u32 w = a.word(pc);
        if (!(gekko::gpr_writes(w, a.op(pc)) & (1u << *ctr_reg))) continue;
        if (a.op(pc) == Op::lwzx && f::rD::get(w) == *ctr_reg) {
          const RegState& st = before[(pc - b.start) / 4];
          const u32 ra = f::rA::get(w), rb = f::rB::get(w);
          std::optional<u32> table;
          if (ra != 0 && st.is_known(ra)) table = st.value[ra];
          else if (st.is_known(rb)) table = st.value[rb];
          if (table) {
            JumpTable jt;
            jt.table = *table;
            const auto size = object_size(*table);
            const u32 max_entries = size ? *size / 4 : 1024;
            for (u32 i = 0; i < max_entries; ++i) {
              u32 target = 0;
              if (!dol_->read_u32(*table + 4 * i, &target)) break;
              if (!size && (!inside(target) || (target & 3))) break;
              jt.targets.push_back(target);
            }
            if (!jt.targets.empty()) {
              a.jump_tables[last] = jt;
              found_new = true;
            }
          }
        }
        break;
      }
    }
    if (!found_new) break;
  }

  // Classify every memory access using the state before it.
  for (auto& [start, b] : blocks) {
    RegState s = b.in;
    for (u32 pc = b.start; pc < b.end; pc += 4) {
      const u32 raw = a.word(pc);
      const Op op = a.op(pc);
      if (gekko::op_info(op).cc == gekko::CallConv::MEM) a.accesses[pc] = classify_access(s, raw, op);
      transfer(s, raw, op);
    }
  }

  // The lanes holding singles, to a fixpoint over the same blocks (unknown at
  // the entry and in blocks not reached from it).
  if (config_->single_operands) {
    auto hooked = [&](u32 pc) { return config_->hooks.count(pc) != 0; };
    std::map<u32, FpLanes> lanes_in;
    std::set<u32> reached = {fn.start};
    lanes_in[fn.start] = {};
    std::deque<u32> work = {fn.start};
    while (!work.empty()) {
      const Block& b = blocks[work.front()];
      FpLanes s = lanes_in[work.front()];
      work.pop_front();
      for (u32 pc = b.start; pc < b.end; pc += 4) transfer_lanes(s, a.word(pc), a.op(pc), hooked(pc));
      for (u32 succ : b.successors) {
        if (reached.insert(succ).second) {
          lanes_in[succ] = s;
          work.push_back(succ);
        } else if (lanes_in[succ].meet(s)) {
          work.push_back(succ);
        }
      }
    }
    for (auto& [start, b] : blocks) {
      FpLanes s = reached.count(start) ? lanes_in[start] : FpLanes{};
      for (u32 pc = b.start; pc < b.end; pc += 4) {
        const u32 raw = a.word(pc);
        const Op op = a.op(pc);
        if (!hooked(pc) && single_operands(s, raw, op)) a.single_operands.insert(pc);
        transfer_lanes(s, raw, op, hooked(pc));
      }
    }
  }

  // Report bctr that stayed unresolved.
  for (u32 i = 0; i < count; ++i) {
    const u32 pc = fn.start + 4 * i;
    if (a.ops[i] == Op::bcctr && !f::lk::get(a.code[i]) && !a.jump_tables.count(pc)) {
      char buf[96];
      std::snprintf(buf, sizeof(buf), "unresolved bctr at %08X (dispatched at runtime)", pc);
      a.warnings.push_back(buf);
    }
    if (a.ops[i] == Op::Invalid) {
      char buf[96];
      std::snprintf(buf, sizeof(buf), "invalid instruction %08X at %08X", a.code[i], pc);
      a.warnings.push_back(buf);
    }
  }
  return a;
}

}  // namespace recomp
