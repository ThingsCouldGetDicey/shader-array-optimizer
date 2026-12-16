#pragma once
#include "promote.hpp"
#include "small_array.hpp"
#include "uniform_copy.hpp"
#include <algorithm>
#include <array>
#include <spirv-tools/libspirv.hpp>
#include <spirv-tools/optimizer.hpp>
namespace shader_optimizer {
using uniform_copy::W;
struct Report {
  uniform_copy::Report u{};
  small_array::Result s{};
  mutable_array::Report m{};
};
inline bool apply_uniform(W &current, uniform_copy::Report &u,
                          spvtools::SpirvTools &tools) {
  for (unsigned i = 0; i < 64; ++i) {
    W next;
    uniform_copy::Report r;
    if (!uniform_copy::optimize(current.data(), current.size(), next, r))
      break;
    if (!tools.Validate(next))
      return false;
    current = std::move(next);
    u.loops += r.loops;
    u.arrays += r.arrays;
    u.cells += r.cells;
    u.reads += r.reads;
  }
  return true;
}
inline bool apply_immutable(W &current, small_array::Result &s,
                            spvtools::SpirvTools &tools) {
  W next;
  if (!small_array::run(current.data(), current.size(), next, s))
    return true;
  if (!tools.Validate(next))
    return false;
  current = std::move(next);
  return true;
}
inline bool apply_mutable(W &current, mutable_array::Report &m,
                          spvtools::SpirvTools &tools, spv_target_env env) {
  for (unsigned i = 0; i < 64; ++i) {
    uniform_copy::Module parsed;
    if (!parsed.parse(current.data(), current.size()))
      return false;
    W next;
    if (!mutable_array::one(parsed, next, m))
      break;
    if (!tools.Validate(next))
      return false;
    current = std::move(next);
  }
  if (!m.arrays)
    return true;
  spvtools::Optimizer opt(env);
  opt.RegisterPass(spvtools::CreateSSARewritePass());
  opt.RegisterPass(spvtools::CreateAggressiveDCEPass(true));
  W next;
  if (!opt.Run(current.data(), current.size(), &next) || !tools.Validate(next))
    return false;
  current = std::move(next);
  return true;
}
inline bool transform(const W &original, W &current, Report &report,
                      bool use_uniform, bool use_immutable, bool use_mutable) {
  spvtools::SpirvTools tools(SPV_ENV_VULKAN_1_3);
  if (!tools.Validate(original))
    return false;
  current = original;
  if (use_uniform && !apply_uniform(current, report.u, tools))
    return false;
  if (use_immutable && !apply_immutable(current, report.s, tools))
    return false;
  if (use_mutable &&
      !apply_mutable(current, report.m, tools, SPV_ENV_VULKAN_1_3))
    return false;
  return tools.Validate(current);
}
// Static screening only: no architecture-independent GPU latency claim.
struct Cost {
  bool valid = false;
  size_t words = 0;
  size_t instructions = 0;
  size_t loops = 0;
  size_t loads = 0;
  size_t stores = 0;
  size_t accesses = 0;
  size_t local_arrays = 0;
};
inline Cost cost(const W &words) {
  Cost c;
  c.words = words.size();
  uniform_copy::Module m;
  if (!m.parse(words.data(), words.size()))
    return c;
  c.valid = true;
  for (const auto &x : m.v) {
    if (x.fn)
      ++c.instructions;
    switch (x.op) {
    case spv::OpLoopMerge:
      ++c.loops;
      break;
    case spv::OpLoad:
      ++c.loads;
      break;
    case spv::OpStore:
      ++c.stores;
      break;
    case spv::OpAccessChain:
    case spv::OpInBoundsAccessChain:
      ++c.accesses;
      break;
    case spv::OpVariable: {
      if (x.a.size() < 3 || x.a[2] != spv::StorageClassFunction)
        break;
      auto p = m.get(x.type);
      auto a = p && p->a.size() == 3 ? m.get(p->a[2]) : nullptr;
      if (a && a->op == spv::OpTypeArray)
        ++c.local_arrays;
      break;
    }
    default:
      break;
    }
  }
  return c;
}
inline bool dominates(const Cost &a, const Cost &b) {
  return a.valid && b.valid && a.words <= b.words &&
         a.instructions <= b.instructions && a.loops <= b.loops &&
         a.loads <= b.loads && a.stores <= b.stores &&
         a.accesses <= b.accesses && a.local_arrays <= b.local_arrays &&
         (a.words < b.words || a.instructions < b.instructions ||
          a.loops < b.loops || a.loads < b.loads || a.stores < b.stores ||
          a.accesses < b.accesses || a.local_arrays < b.local_arrays);
}
// The caller has validated original for env. Each pass validates every
// changed intermediate. A prefix is usable only after its pass succeeds.
// Visit in mask order so ties and the first report for each module are stable.
template <class Visitor>
inline void visit_variants(const W &original, const Cost &baseline,
                           spvtools::SpirvTools &validator, spv_target_env env,
                           Visitor visit) {
  struct Prefix {
    W words;
    Report report{};
  };
  std::array<Prefix, 8> states{};
  for (unsigned mask = 1; mask < states.size(); ++mask) {
    if ((mask & 1) && !baseline.loops)
      continue;
    const unsigned pass = mask >= 4 ? 4 : mask >= 2 ? 2 : 1;
    const unsigned parent = mask ^ pass;
    // An empty slot represents a failed or duplicate prefix. An identical
    // earlier module already covers every suffix at a smaller mask.
    if (parent && states[parent].words.empty())
      continue;
    auto &entry = states[mask];
    entry.report = states[parent].report;
    W next = parent ? states[parent].words : original;
    bool ok = false;
    switch (pass) {
    case 1:
      ok = apply_uniform(next, entry.report.u, validator);
      break;
    case 2:
      ok = apply_immutable(next, entry.report.s, validator);
      break;
    case 4:
      ok = apply_mutable(next, entry.report.m, validator, env);
      break;
    }
    if (!ok || next == original ||
        std::any_of(states.begin() + 1, states.begin() + mask,
                    [&](const Prefix &prev) { return next == prev.words; }))
      continue;
    entry.words = std::move(next);
    visit(entry.words, mask, entry.report);
  }
}
// Game-independent candidate discovery; offline research API, not a deployment
// guarantee.
inline bool select(const W &original, W &out, Report &report) {
  spvtools::SpirvTools validator(SPV_ENV_VULKAN_1_3);
  if (!validator.Validate(original))
    return false;
  out = original;
  report = {};
  const auto baseline = cost(original);
  if (!baseline.valid || !baseline.local_arrays)
    return true;
  auto best = baseline;
  visit_variants(original, baseline, validator, SPV_ENV_VULKAN_1_3,
                 [&](const W &candidate, unsigned, const Report &r) {
                   auto consider = [&](const W &v) {
                     auto c = cost(v);
                     if (dominates(c, baseline) && dominates(c, best)) {
                       out = v;
                       best = c;
                       report = r;
                     }
                   };
                   consider(candidate);
                   spvtools::Optimizer opt(SPV_ENV_VULKAN_1_3);
                   opt.RegisterPass(spvtools::CreateAggressiveDCEPass(true));
                   opt.RegisterPass(
                       spvtools::CreateLocalRedundancyEliminationPass());
                   opt.RegisterPass(spvtools::CreateSimplificationPass());
                   W clean;
                   if (opt.Run(candidate.data(), candidate.size(), &clean) &&
                       validator.Validate(clean))
                     consider(clean);
                 });
  return true;
}
} // namespace shader_optimizer
