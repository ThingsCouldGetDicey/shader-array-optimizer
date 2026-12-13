// Standalone offline review tool. Never installs a shader or modifies input.
#include "promote.hpp"
#include "small_array.hpp"
#include "uniform_copy.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <spirv-tools/libspirv.hpp>
#include <spirv-tools/optimizer.hpp>
#include <string>
namespace fs = std::filesystem;
using uniform_copy::W;
int main(int argc, char **argv) {
  if (argc != 4) {
    std::cerr << "usage: shader-array-opt "
                 "uniform|immutable|mutable|uniform-immutable|all input.spv "
                 "new-output.spv\n";
    return 2;
  }
  std::string mode = argv[1];
  bool use_uniform =
      mode == "uniform" || mode == "uniform-immutable" || mode == "all";
  bool use_immutable =
      mode == "immutable" || mode == "uniform-immutable" || mode == "all";
  bool use_mutable = mode == "mutable" || mode == "all";
  if (!use_uniform && !use_immutable && !use_mutable)
    return 2;
  const fs::path input = argv[2], output = argv[3];
  std::error_code ec;
  if (fs::symlink_status(output, ec).type() != fs::file_type::not_found) {
    std::cerr << "Output must not already exist.\n";
    return 2;
  }
  std::ifstream f(input, std::ios::binary | std::ios::ate);
  auto n = f.tellg();
  if (n < 20 || n % 4 || n > 16 * 1024 * 1024)
    return 3;
  W original(size_t(n) / 4);
  f.seekg(0);
  f.read(reinterpret_cast<char *>(original.data()), n);
  spvtools::SpirvTools tools(SPV_ENV_VULKAN_1_3);
  tools.SetMessageConsumer([](spv_message_level_t, const char *,
                              const spv_position_t &pos, const char *msg) {
    std::cerr << "SPIR-V " << pos.index << ": " << msg << "\n";
  });
  if (!f || !tools.Validate(original))
    return 3;
  W current = original;
  uniform_copy::Report u;
  small_array::Result s;
  mutable_array::Report m;
  if (use_uniform)
    for (unsigned i = 0; i < 64; i++) {
      W next;
      uniform_copy::Report r;
      if (!uniform_copy::optimize(current.data(), current.size(), next, r))
        break;
      if (!tools.Validate(next))
        return 4;
      current = std::move(next);
      u.loops += r.loops;
      u.arrays += r.arrays;
      u.cells += r.cells;
      u.reads += r.reads;
    }
  if (use_immutable) {
    W next;
    if (small_array::run(current.data(), current.size(), next, s)) {
      if (!tools.Validate(next))
        return 4;
      current = std::move(next);
    }
  }
  if (use_mutable) {
    for (unsigned i = 0; i < 64; i++) {
      uniform_copy::Module module;
      if (!module.parse(current.data(), current.size()))
        return 4;
      W next;
      if (!mutable_array::one(module, next, m))
        break;
      if (!tools.Validate(next))
        return 4;
      current = std::move(next);
    }
    if (m.arrays) {
      spvtools::Optimizer opt(SPV_ENV_VULKAN_1_3);
      opt.RegisterPass(spvtools::CreateSSARewritePass());
      opt.RegisterPass(spvtools::CreateAggressiveDCEPass());
      W next;
      if (!opt.Run(current.data(), current.size(), &next) ||
          !tools.Validate(next))
        return 4;
      current = std::move(next);
    }
  }
  if (!tools.Validate(current))
    return 4;
  // A new file only. This experimental CLI is intended for trusted local input.
  // Keep source bytes intact even when no transformation is eligible.
  std::ofstream out(output, std::ios::binary);
  if (!out)
    return 5;
  out.write(reinterpret_cast<const char *>(current.data()), current.size() * 4);
  out.close();
  if (!out)
    return 5;
  std::cout << "{\"uniform_loops\":" << u.loops
            << ",\"uniform_cells\":" << u.cells
            << ",\"uniform_reads\":" << u.reads
            << ",\"immutable_arrays\":" << s.arrays
            << ",\"mutable_arrays\":" << m.arrays
            << ",\"changed\":" << (current == original ? "false" : "true")
            << "}\n";
  return 0;
}
