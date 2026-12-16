#ifndef SHADER_OPTIMIZER_COMPILER_API_H
#define SHADER_OPTIMIZER_COMPILER_API_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Offline research ABI. Returns 1 with owned candidate, 0 to retain original,
 * or -1 for invalid arguments. Never mutates or frees input. Not a semantic
 * qualification or permission to activate an untested shader.
 * Release every successful output with shader_opt_free_v1; never free it
 * through a caller's allocator. A null output may also be released. */
int shader_opt_candidate_v1(const uint32_t *input, size_t word_count,
                            uint32_t **output, size_t *output_count);
void shader_opt_free_v1(uint32_t *output);
#ifdef __cplusplus
}
#endif
#endif
