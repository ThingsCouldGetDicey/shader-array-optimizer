#include "compiler_api.h"
#include "optimizer.hpp"
#include <cstdlib>
#include <cstring>
extern "C" int shader_opt_candidate_v1(const uint32_t *input, size_t word_count,
                                       uint32_t **output,
                                       size_t *output_count) {
  if (!output || !output_count)
    return -1;
  *output = nullptr;
  *output_count = 0;
  if (!input || word_count < 5 || word_count > 4u * 1024u * 1024u)
    return -1;
  try {
    shader_optimizer::W original(input, input + word_count), candidate;
    shader_optimizer::Report report;
    if (!shader_optimizer::select(original, candidate, report) ||
        candidate == original)
      return 0;
    auto *p = static_cast<uint32_t *>(
        std::malloc(candidate.size() * sizeof(uint32_t)));
    if (!p)
      return 0;
    std::memcpy(p, candidate.data(), candidate.size() * sizeof(uint32_t));
    *output = p;
    *output_count = candidate.size();
    return 1;
  } catch (...) {
    return 0;
  }
}
extern "C" void shader_opt_free_v1(uint32_t *output) { std::free(output); }
