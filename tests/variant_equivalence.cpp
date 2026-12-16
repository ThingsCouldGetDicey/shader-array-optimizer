#include "optimizer.hpp"
#include <fstream>
#include <iostream>
#include <string_view>
#include <tuple>

namespace {
using namespace shader_optimizer;
auto counters(const Report &r) {
  return std::make_tuple(r.u.loops, r.u.arrays, r.u.cells, r.u.reads,
                         r.s.arrays, r.s.cells, r.s.loads, r.m.arrays,
                         r.m.reads, r.m.writes);
}

bool check(const W &original, bool require_all) {
  constexpr auto env = SPV_ENV_VULKAN_1_3;
  spvtools::SpirvTools validator(env);
  if (!validator.Validate(original))
    return false;
  const auto baseline = cost(original);
  if (!baseline.valid)
    return false;
  // The explicit path starts over from the original for each mask.
  std::vector<W> expected;
  std::vector<unsigned> masks;
  std::vector<Report> reports;
  for (unsigned mask = 1; mask < 8; ++mask) {
    if ((mask & 1) && !baseline.loops)
      continue;
    W words;
    Report r{};
    if (!transform(original, words, r, mask & 1, mask & 2, mask & 4) ||
        words == original ||
        std::find(expected.begin(), expected.end(), words) != expected.end())
      continue;
    expected.push_back(std::move(words));
    masks.push_back(mask);
    reports.push_back(r);
  }
  size_t index = 0;
  bool match = true;
  visit_variants(original, baseline, validator, env,
                 [&](const W &words, unsigned mask, const Report &r) {
                   if (index >= expected.size() || words != expected[index] ||
                       mask != masks[index] ||
                       counters(r) != counters(reports[index]))
                     match = false;
                   ++index;
                 });
  return match && index == expected.size() && (!require_all || index == 7);
}
} // namespace
int main(int argc, char **argv) {
  const bool require_all =
      argc == 3 && std::string_view(argv[2]) == "--require-all";
  if (argc != 2 && !require_all)
    return 2;
  std::ifstream input(argv[1], std::ios::binary | std::ios::ate);
  const auto size = input.tellg();
  if (size < 20 || size % 4 || size > 16 * 1024 * 1024)
    return 2;
  W original(static_cast<size_t>(size) / 4);
  input.seekg(0);
  if (!input.read(reinterpret_cast<char *>(original.data()), size) ||
      !check(original, require_all)) {
    std::cerr << "Variant mismatch for " << argv[1] << "\n";
    return 1;
  }
}
