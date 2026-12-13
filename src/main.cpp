// Standalone offline review tool. Never installs a shader or modifies input.
#include "optimizer.hpp"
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
    std::cerr
        << "usage: shader-array-opt "
           "uniform|immutable|mutable|uniform-immutable|all|auto input.spv "
           "new-output.spv\n";
    return 2;
  }
  std::string mode = argv[1];
  bool use_uniform =
      mode == "uniform" || mode == "uniform-immutable" || mode == "all";
  bool use_immutable =
      mode == "immutable" || mode == "uniform-immutable" || mode == "all";
  bool use_mutable = mode == "mutable" || mode == "all";
  if (mode != "auto" && !use_uniform && !use_immutable && !use_mutable)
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
  W current;
  shader_optimizer::Report report;
  if (!(mode == "auto" ? shader_optimizer::select(original, current, report)
                       : shader_optimizer::transform(original, current, report,
                                                     use_uniform, use_immutable,
                                                     use_mutable)))
    return 4;
  const auto &u = report.u;
  const auto &s = report.s;
  const auto &m = report.m;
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
