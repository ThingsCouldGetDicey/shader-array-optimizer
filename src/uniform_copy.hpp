// Experimental conservative SPIR-V uniform array copy propagation.
// No shader hashes, game names or fixed array sizes.
#pragma once
#include <GLSL.std.450.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <spirv-tools/libspirv.h>
#include <spirv.hpp>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>
namespace uniform_copy {
using U = uint32_t;
using W = std::vector<U>;
struct Inst {
  U op;
  W a;
  U id = 0;
  U type = 0;
  U block = 0;
  U fn = 0;
};
struct Module {
  W header;
  std::vector<Inst> v;
  std::unordered_map<U, size_t> defs;
  std::unordered_map<U, std::vector<size_t>> uses;
  std::map<U, U> constants;
  std::unordered_map<U, std::vector<U>> edges;
  std::unordered_map<U, U> entry;
  // Khronos grammar-backed instruction/operand decoding. No literal-as-ID
  // guesses.
  struct ParseState {
    Module *m;
    U block = 0, fn = 0;
  };
  static spv_result_t parse_instruction(void *opaque,
                                        const spv_parsed_instruction_t *p) {
    auto &s = *static_cast<ParseState *>(opaque);
    auto &m = *s.m;
    Inst x{p->opcode, W(p->words + 1, p->words + p->num_words), p->result_id,
           p->type_id};
    if (x.id) {
      if (x.id >= m.header[3] || m.defs.count(x.id))
        return SPV_ERROR_INVALID_ID;
      m.defs[x.id] = m.v.size();
    }
    if (x.op == spv::OpFunction) {
      s.fn = x.id;
      s.block = 0;
    }
    if (x.op == spv::OpLabel) {
      s.block = x.id;
      if (!m.entry.count(s.fn))
        m.entry[s.fn] = s.block;
    }
    x.fn = s.fn;
    x.block = s.block;
    if (x.op == spv::OpBranch)
      m.edges[x.block].push_back(x.a[0]);
    if (x.op == spv::OpBranchConditional) {
      m.edges[x.block].push_back(x.a[1]);
      m.edges[x.block].push_back(x.a[2]);
    }
    if (x.op == spv::OpSwitch) {
      // Exact target operands, including selectors with 64-bit case literals.
      for (U i = 1; i < p->num_operands; i++)
        if (p->operands[i].type == SPV_OPERAND_TYPE_ID)
          m.edges[x.block].push_back(p->words[p->operands[i].offset]);
    }
    for (U i = 0; i < p->num_operands; i++) {
      const auto &o = p->operands[i];
      switch (o.type) {
      case SPV_OPERAND_TYPE_ID:
      case SPV_OPERAND_TYPE_TYPE_ID:
      case SPV_OPERAND_TYPE_MEMORY_SEMANTICS_ID:
      case SPV_OPERAND_TYPE_SCOPE_ID:
        if (o.num_words != 1)
          return SPV_ERROR_INVALID_BINARY;
        m.uses[p->words[o.offset]].push_back(m.v.size());
        break;
      default:
        break;
      }
    }
    if (x.op == spv::OpFunctionEnd) {
      s.fn = 0;
      s.block = 0;
    }
    m.v.push_back(std::move(x));
    return SPV_SUCCESS;
  }
  bool parse(const U *p, size_t n) {
    if (n < 5 || p[0] != 0x07230203 || p[3] > 1000000)
      return false;
    header.assign(p, p + 5);
    auto c = spvContextCreate(SPV_ENV_VULKAN_1_3);
    if (!c)
      return false;
    ParseState s{this};
    spv_diagnostic diag = nullptr;
    auto r = spvBinaryParse(c, &s, p, n, nullptr, parse_instruction, &diag);
    spvDiagnosticDestroy(diag);
    spvContextDestroy(c);
    if (r != SPV_SUCCESS)
      return false;
    for (const auto &x : v)
      if (x.op == spv::OpConstant && x.a.size() == 3 && is_uint(x.type))
        constants[x.a[2]] = x.id;
    return true;
  }
  const Inst *get(U id) const {
    auto i = defs.find(id);
    return i == defs.end() ? nullptr : &v[i->second];
  }
  bool is_uint(U t) const {
    auto x = get(t);
    return x && x->op == spv::OpTypeInt && x->a.size() == 3 && x->a[1] == 32 &&
           x->a[2] == 0;
  }
  bool is_float(U t) const {
    auto x = get(t);
    return x && x->op == spv::OpTypeFloat && x->a.size() == 2 && x->a[1] == 32;
  }
  bool constant(U id, U &value) const {
    auto x = get(id);
    if (!x || x->op != spv::OpConstant || x->a.size() != 3 || !is_uint(x->type))
      return false;
    value = x->a[2];
    return true;
  }
  bool eval(U id, U induction, U j, U &value, unsigned depth = 0) const {
    if (depth > 24)
      return false;
    if (id == induction) {
      value = j;
      return true;
    }
    if (constant(id, value))
      return true;
    auto x = get(id);
    if (!x || x->a.size() != 4 || !is_uint(x->type))
      return false;
    U a, b;
    if (!eval(x->a[2], induction, j, a, depth + 1) ||
        !eval(x->a[3], induction, j, b, depth + 1))
      return false;
    switch (x->op) {
    case spv::OpIAdd:
      value = a + b;
      return true;
    case spv::OpIMul:
      value = a * b;
      return true;
    case spv::OpShiftLeftLogical:
      if (b >= 32)
        return false;
      value = a << b;
      return true;
    default:
      return false;
    }
  }
  bool upper(U id, U &max, unsigned depth = 0) const {
    if (depth > 16)
      return false;
    if (constant(id, max))
      return true;
    auto x = get(id);
    if (!x || !is_uint(x->type))
      return false;
    if (x->op == spv::OpSelect && x->a.size() == 5) {
      U l, r;
      if (!upper(x->a[3], l, depth + 1) || !upper(x->a[4], r, depth + 1))
        return false;
      max = std::max(l, r);
      return true;
    }
    if (x->a.size() != 4)
      return false;
    U a, b;
    if (x->op == spv::OpUMod && constant(x->a[3], b) && b) {
      max = b - 1;
      return true;
    }
    if (x->op == spv::OpBitwiseAnd && constant(x->a[3], b)) {
      max = b;
      return true;
    }
    if (!upper(x->a[2], a, depth + 1) || !upper(x->a[3], b, depth + 1))
      return false;
    uint64_t z;
    if (x->op == spv::OpIAdd)
      z = uint64_t(a) + b;
    else if (x->op == spv::OpIMul)
      z = uint64_t(a) * b;
    else if (x->op == spv::OpShiftLeftLogical && b < 32)
      z = uint64_t(a) << b;
    else
      return false;
    if (z > UINT32_MAX)
      return false;
    max = U(z);
    return true;
  }
  // For a 32-bit index i = factor * base + offset, factor a power of
  // two >=4, the quotient is base masked to 32-log2(factor) bits.
  // This is exact modulo 2^32, even when the original multiplication wraps.
  bool affine_packed(U id, U &base, U &factor, U &offset) const {
    auto x = get(id);
    if (!x)
      return false;
    const Inst *y = x;
    offset = 0;
    if (x->op == spv::OpIAdd && x->a.size() == 4) {
      if (constant(x->a[2], offset))
        y = get(x->a[3]);
      else if (constant(x->a[3], offset))
        y = get(x->a[2]);
      else
        return false;
    }
    if (!y || !is_uint(y->type) || y->a.size() != 4)
      return false;
    U v;
    if (y->op == spv::OpIMul) {
      if (constant(y->a[2], v))
        base = y->a[3];
      else if (constant(y->a[3], v))
        base = y->a[2];
      else
        return false;
      factor = v;
    } else if (y->op == spv::OpShiftLeftLogical && constant(y->a[3], v) &&
               v < 32) {
      factor = U(1) << v;
      base = y->a[2];
    } else
      return false;
    return factor >= 4 && !(factor & (factor - 1)) && offset < factor;
  }
  bool packed_index(U id, U &row, U &chan) const {
    auto x = get(id);
    if (!x || x->op != spv::OpIAdd || x->a.size() != 4)
      return false;
    U k;
    if (!constant(x->a[3], k) || k >= 4)
      return false;
    auto y = get(x->a[2]);
    U mul;
    if (!y || y->a.size() != 4 || !constant(y->a[3], mul))
      return false;
    if (!((y->op == spv::OpIMul && mul == 4) ||
          (y->op == spv::OpShiftLeftLogical && mul == 2)))
      return false;
    row = y->a[2];
    chan = k;
    return true;
  }
  bool dominated(U fn, U dom, U target) const {
    auto e = entry.find(fn);
    if (e == entry.end() || !target || !dom)
      return false;
    // Reachability without dom; reject if any reachable switch is present.
    std::vector<U> stack{e->second};
    std::unordered_set<U> seen;
    while (!stack.empty()) {
      U b = stack.back();
      stack.pop_back();
      if (!b || (b == target && b != dom))
        return false;
      if (b == dom || !seen.insert(b).second)
        continue;
      auto it = edges.find(b);
      if (it != edges.end())
        for (U z : it->second)
          stack.push_back(z);
    }
    // Also require target reachable from dom.
    stack = {dom};
    seen.clear();
    while (!stack.empty()) {
      U b = stack.back();
      stack.pop_back();
      if (b == target)
        return true;
      if (!b || !seen.insert(b).second)
        continue;
      auto it = edges.find(b);
      if (it != edges.end())
        for (U z : it->second)
          stack.push_back(z);
    }
    return false;
  }
};
// This is an intentionally restricted instruction subset, not a full
// side-effect analysis. Unknown opcodes and unknown extended instructions fail
// closed.
inline bool supported_effects(const Module &m) {
  for (const auto &x : m.v) {
    switch (x.op) {
    case spv::OpAccessChain:
    case spv::OpInBoundsAccessChain:
    case spv::OpBitcast:
    case spv::OpBitwiseAnd:
    case spv::OpBitwiseOr:
    case spv::OpBitwiseXor:
    case spv::OpNot:
    case spv::OpBranch:
    case spv::OpBranchConditional:
    case spv::OpSwitch:
    case spv::OpCapability:
    case spv::OpCompositeConstruct:
    case spv::OpCompositeExtract:
    case spv::OpCompositeInsert:
    case spv::OpConstant:
    case spv::OpConstantComposite:
    case spv::OpConstantNull:
    case spv::OpConstantFalse:
    case spv::OpConstantTrue:
    case spv::OpConvertFToS:
    case spv::OpConvertFToU:
    case spv::OpConvertSToF:
    case spv::OpConvertUToF:
    case spv::OpFConvert:
    case spv::OpSConvert:
    case spv::OpUConvert:
    case spv::OpDecorate:
    case spv::OpDemoteToHelperInvocation:
    case spv::OpDot:
    case spv::OpEntryPoint:
    case spv::OpExecutionMode:
    case spv::OpExtInstImport:
    case spv::OpExtension:
    case spv::OpFAdd:
    case spv::OpFDiv:
    case spv::OpFMul:
    case spv::OpFNegate:
    case spv::OpFOrdEqual:
    case spv::OpFOrdNotEqual:
    case spv::OpFOrdGreaterThan:
    case spv::OpFOrdGreaterThanEqual:
    case spv::OpFOrdLessThan:
    case spv::OpFOrdLessThanEqual:
    case spv::OpFUnordEqual:
    case spv::OpFUnordGreaterThan:
    case spv::OpFUnordGreaterThanEqual:
    case spv::OpFUnordLessThan:
    case spv::OpFUnordLessThanEqual:
    case spv::OpFUnordNotEqual:
    case spv::OpFSub:
    case spv::OpFunction:
    case spv::OpFunctionCall:
    case spv::OpFunctionEnd:
    case spv::OpFunctionParameter:
    case spv::OpIAdd:
    case spv::OpIEqual:
    case spv::OpIMul:
    case spv::OpINotEqual:
    case spv::OpISub:
    case spv::OpImageFetch:
    case spv::OpImageSampleExplicitLod:
    case spv::OpImageSampleImplicitLod:
    case spv::OpLabel:
    case spv::OpLoad:
    case spv::OpLogicalAnd:
    case spv::OpLogicalOr:
    case spv::OpLogicalNot:
    case spv::OpLogicalEqual:
    case spv::OpLogicalNotEqual:
    case spv::OpLoopMerge:
    case spv::OpMemberDecorate:
    case spv::OpMemoryModel:
    case spv::OpName:
    case spv::OpMemberName:
    case spv::OpPhi:
    case spv::OpRawAccessChainNV:
    case spv::OpReturn:
    case spv::OpReturnValue:
    case spv::OpSDiv:
    case spv::OpUDiv:
    case spv::OpUMod:
    case spv::OpSMod:
    case spv::OpSRem:
    case spv::OpSGreaterThan:
    case spv::OpSGreaterThanEqual:
    case spv::OpSLessThan:
    case spv::OpSLessThanEqual:
    case spv::OpSampledImage:
    case spv::OpSelect:
    case spv::OpSelectionMerge:
    case spv::OpShiftLeftLogical:
    case spv::OpShiftRightArithmetic:
    case spv::OpShiftRightLogical:
    case spv::OpSource:
    case spv::OpSourceContinued:
    case spv::OpSourceExtension:
    case spv::OpStore:
    case spv::OpString:
    case spv::OpTypeArray:
    case spv::OpTypeBool:
    case spv::OpTypeFloat:
    case spv::OpTypeFunction:
    case spv::OpTypeImage:
    case spv::OpTypeInt:
    case spv::OpTypePointer:
    case spv::OpTypeRuntimeArray:
    case spv::OpTypeSampledImage:
    case spv::OpTypeSampler:
    case spv::OpTypeStruct:
    case spv::OpTypeVector:
    case spv::OpTypeVoid:
    case spv::OpUGreaterThan:
    case spv::OpUGreaterThanEqual:
    case spv::OpULessThan:
    case spv::OpULessThanEqual:
    case spv::OpUndef:
    case spv::OpUnreachable:
    case spv::OpVariable:
    case spv::OpVectorExtractDynamic:
    case spv::OpVectorInsertDynamic:
    case spv::OpVectorShuffle:
    case spv::OpCopyObject:
    case spv::OpNop:
    case spv::OpLine:
    case spv::OpNoLine:
    case spv::OpModuleProcessed:
    case spv::OpKill:
    case spv::OpTerminateInvocation:
      break;
    case spv::OpExtInst: {
      if (x.a.size() < 4)
        return false;
      auto set = m.get(x.a[2]);
      const char name[] = "GLSL.std.450";
      if (!set || set->op != spv::OpExtInstImport ||
          set->a.size() * 4 < sizeof(name) + 4 ||
          std::memcmp(set->a.data() + 1, name, sizeof(name)) != 0)
        return false;
      switch (x.a[3]) {
      case GLSLstd450Round:
      case GLSLstd450RoundEven:
      case GLSLstd450Trunc:
      case GLSLstd450FAbs:
      case GLSLstd450SAbs:
      case GLSLstd450FSign:
      case GLSLstd450SSign:
      case GLSLstd450Floor:
      case GLSLstd450Ceil:
      case GLSLstd450Fract:
      case GLSLstd450Radians:
      case GLSLstd450Degrees:
      case GLSLstd450Sin:
      case GLSLstd450Cos:
      case GLSLstd450Tan:
      case GLSLstd450Asin:
      case GLSLstd450Acos:
      case GLSLstd450Atan:
      case GLSLstd450Sinh:
      case GLSLstd450Cosh:
      case GLSLstd450Tanh:
      case GLSLstd450Asinh:
      case GLSLstd450Acosh:
      case GLSLstd450Atanh:
      case GLSLstd450Atan2:
      case GLSLstd450Pow:
      case GLSLstd450Exp:
      case GLSLstd450Log:
      case GLSLstd450Exp2:
      case GLSLstd450Log2:
      case GLSLstd450Sqrt:
      case GLSLstd450InverseSqrt:
      case GLSLstd450FMin:
      case GLSLstd450UMin:
      case GLSLstd450SMin:
      case GLSLstd450FMax:
      case GLSLstd450UMax:
      case GLSLstd450SMax:
      case GLSLstd450FClamp:
      case GLSLstd450UClamp:
      case GLSLstd450SClamp:
      case GLSLstd450FMix:
      case GLSLstd450IMix:
      case GLSLstd450Step:
      case GLSLstd450SmoothStep:
      case GLSLstd450Fma:
      case GLSLstd450Length:
      case GLSLstd450Distance:
      case GLSLstd450Cross:
      case GLSLstd450Normalize:
      case GLSLstd450FaceForward:
      case GLSLstd450Reflect:
      case GLSLstd450Refract:
      case GLSLstd450FindILsb:
      case GLSLstd450FindSMsb:
      case GLSLstd450FindUMsb:
      case GLSLstd450NMin:
      case GLSLstd450NMax:
      case GLSLstd450NClamp:
      case GLSLstd450PackSnorm4x8:
      case GLSLstd450PackUnorm4x8:
      case GLSLstd450PackSnorm2x16:
      case GLSLstd450PackUnorm2x16:
      case GLSLstd450PackHalf2x16:
      case GLSLstd450UnpackSnorm2x16:
      case GLSLstd450UnpackUnorm2x16:
      case GLSLstd450UnpackHalf2x16:
      case GLSLstd450UnpackSnorm4x8:
      case GLSLstd450UnpackUnorm4x8:
        break;
      default:
        return false;
      }
      // No pointers passed to extended operations.
      for (size_t i = 4; i < x.a.size(); i++) {
        auto a = m.get(x.a[i]);
        auto t = a ? m.get(a->type) : nullptr;
        if (!t || t->op == spv::OpTypePointer)
          return false;
      }
      break;
    }
    default:
      return false;
    }
    if (x.op == spv::OpStore) {
      if (x.a.size() != 2)
        return false;
      auto p = m.get(x.a[0]);
      auto t = p ? m.get(p->type) : nullptr;
      if (!t || t->op != spv::OpTypePointer || t->a.size() != 3 ||
          (t->a[1] != spv::StorageClassFunction &&
           t->a[1] != spv::StorageClassOutput))
        return false;
    }
    if (x.op == spv::OpLoad && x.a.size() != 3 &&
        !(x.a.size() == 5 && x.a[3] == spv::MemoryAccessAlignedMask))
      return false;
    if (x.op == spv::OpCapability) {
      if (x.a.size() != 1)
        return false;
      switch (x.a[0]) {
      case spv::CapabilityShader:
      case spv::CapabilityRuntimeDescriptorArray:
      case spv::CapabilityVulkanMemoryModel:
      case spv::CapabilityPhysicalStorageBufferAddresses:
      case spv::CapabilityDemoteToHelperInvocation:
      case spv::CapabilityRawAccessChainsNV:
        break;
      default:
        return false;
      }
    }
    if (x.op == spv::OpEntryPoint &&
        (x.a.size() < 3 || (x.a[0] != spv::ExecutionModelFragment &&
                            x.a[0] != spv::ExecutionModelVertex &&
                            x.a[0] != spv::ExecutionModelGLCompute)))
      return false;
  }
  return true;
}
struct Cell {
  U ub, vecptr, vec, field, row, chan;
  bool operator==(const Cell &b) const {
    return ub == b.ub && vecptr == b.vecptr && vec == b.vec &&
           field == b.field && row == b.row && chan == b.chan;
  }
};
struct Array {
  U n = 0, scalar = 0;
  std::map<U, Cell> cells;
};
struct Read {
  size_t ptr, load;
  U arr, idx;
};
struct Report {
  U loops = 0, arrays = 0, cells = 0, reads = 0;
};
inline void emit(W &out, U op, std::initializer_list<U> a) {
  out.push_back((U(a.size() + 1) << 16) | op);
  out.insert(out.end(), a.begin(), a.end());
}
inline bool transform_one(const Module &m, size_t lm, W &out, Report &rep) {
  const auto &v = m.v;
  const auto &loop = v[lm];
  if (loop.a.size() != 3 || lm < 3)
    return false;
  U merge = loop.a[0], cont = loop.a[1], head = loop.block;
  auto hi = m.defs.find(head), mi = m.defs.find(merge), ci = m.defs.find(cont);
  if (hi == m.defs.end() || mi == m.defs.end() || ci == m.defs.end())
    return false;
  size_t start = hi->second, end = mi->second;
  if (start < 1 || start + 2 >= lm || ci->second != lm + 2 || end != lm + 4 ||
      end >= v.size() || v[end].fn != loop.fn)
    return false;
  if (v[start - 1].op != spv::OpBranch || v[start - 1].a != W{head} ||
      v[lm + 1].op != spv::OpBranch || v[lm + 1].a != W{cont} ||
      v[lm + 3].op != spv::OpBranchConditional)
    return false;
  for (size_t k = end + 1; k < v.size(); k++) {
    if (v[k].op == spv::OpLine || v[k].op == spv::OpNoLine)
      continue;
    if (v[k].op == spv::OpPhi)
      return false;
    break;
  }
  const auto &phi = v[start + 1];
  if (phi.op != spv::OpPhi || phi.a.size() != 6 || !m.is_uint(phi.type) ||
      phi.a[3] != v[start - 1].block || phi.a[5] != cont)
    return false;
  U zero, one, n;
  if (!m.constant(phi.a[2], zero) || zero != 0)
    return false;
  auto inc = m.get(phi.a[4]);
  if (!inc || inc->op != spv::OpIAdd || inc->a.size() != 4 ||
      inc->a[2] != phi.id || !m.constant(inc->a[3], one) || one != 1)
    return false;
  const auto &check = v[lm - 1];
  if (check.op != spv::OpIEqual || check.a.size() != 4 ||
      check.a[2] != inc->id || !m.constant(check.a[3], n) || n < 1 || n > 64 ||
      v[lm + 3].a != W{check.id, merge, head})
    return false;
  // No extra predecessors, loop side effects or externally used loop IDs.
  for (auto &e : m.edges)
    for (U b : e.second)
      if ((b == head && e.first != v[start - 1].block && e.first != cont) ||
          (b == cont && e.first != head) || (b == merge && e.first != cont))
        return false;
  std::unordered_set<U> stores;
  std::map<U, Array> arrays;
  for (size_t k = start; k < end; k++) {
    const auto &x = v[k];
    switch (x.op) {
    case spv::OpLabel:
    case spv::OpPhi:
    case spv::OpIAdd:
    case spv::OpIMul:
    case spv::OpShiftLeftLogical:
    case spv::OpAccessChain:
    case spv::OpLoad:
    case spv::OpCompositeExtract:
    case spv::OpIEqual:
    case spv::OpLoopMerge:
    case spv::OpBranch:
    case spv::OpBranchConditional:
      break;
    case spv::OpStore:
      if (x.a.size() != 2)
        return false;
      break;
    default:
      return false;
    }
    if (x.id) {
      auto u = m.uses.find(x.id);
      if (u != m.uses.end())
        for (size_t pos : u->second)
          if (pos < start || pos >= end) {
            if (pos == start - 1 && x.id == head)
              continue;
            return false;
          }
    }
    if (x.op == spv::OpLoad && x.a.size() != 3)
      return false;
    if (x.op != spv::OpStore)
      continue;
    auto ptr = m.get(x.a[0]), extract = m.get(x.a[1]);
    if (!ptr || ptr->op != spv::OpAccessChain || ptr->a.size() != 4 ||
        !extract || extract->op != spv::OpCompositeExtract ||
        extract->a.size() != 4 || !m.is_float(extract->type))
      return false;
    U arr = ptr->a[2];
    auto var = m.get(arr);
    if (!var || var->op != spv::OpVariable || var->a.size() != 3 ||
        var->a[2] != spv::StorageClassFunction || var->fn != loop.fn)
      return false;
    auto pt = m.get(var->type);
    if (!pt || pt->op != spv::OpTypePointer || pt->a.size() != 3 ||
        pt->a[1] != spv::StorageClassFunction)
      return false;
    auto at = m.get(pt->a[2]);
    U len;
    if (!at || at->op != spv::OpTypeArray || at->a.size() != 3 ||
        at->a[1] != extract->type || !m.constant(at->a[2], len) || !len ||
        len > 4096)
      return false;
    auto src = m.get(extract->a[2]);
    if (!src || src->op != spv::OpLoad || src->a.size() != 3)
      return false;
    auto vp = m.get(src->type);
    if (!vp || vp->op != spv::OpTypeVector || vp->a.size() != 3 ||
        vp->a[1] != extract->type || vp->a[2] != 4 || extract->a[3] >= 4)
      return false;
    auto ac = m.get(src->a[2]);
    if (!ac || ac->op != spv::OpAccessChain || ac->a.size() != 5)
      return false;
    if (m.defs.at(src->id) < start || m.defs.at(src->id) >= end ||
        m.defs.at(ac->id) < start || m.defs.at(ac->id) >= end)
      return false;
    auto ub = m.get(ac->a[2]);
    auto upt = ub ? m.get(ub->type) : nullptr;
    auto vpt = m.get(ac->type);
    U field;
    if (!ub || ub->op != spv::OpVariable || ub->a.size() != 3 ||
        ub->a[2] != spv::StorageClassUniform || !upt ||
        upt->op != spv::OpTypePointer || upt->a.size() != 3 ||
        upt->a[1] != spv::StorageClassUniform || !vpt ||
        vpt->op != spv::OpTypePointer || vpt->a.size() != 3 ||
        vpt->a[1] != spv::StorageClassUniform || vpt->a[2] != src->type ||
        !m.constant(ac->a[3], field))
      return false;
    auto st = m.get(upt->a[2]);
    if (!st || st->op != spv::OpTypeStruct || field + 1 >= st->a.size())
      return false;
    auto ua = m.get(st->a[field + 1]);
    U ulen;
    if (!ua || ua->op != spv::OpTypeArray || ua->a.size() != 3 ||
        ua->a[1] != src->type || !m.constant(ua->a[2], ulen))
      return false;
    bool block = false;
    for (const auto &d : v) {
      if (d.op == spv::OpDecorate && d.a.size() >= 2 && d.a[0] == st->id &&
          d.a[1] == spv::DecorationBlock)
        block = true;
      if ((d.op == spv::OpDecorate && d.a.size() >= 2 &&
           (d.a[0] == ub->id || d.a[0] == st->id || d.a[0] == ua->id) &&
           (d.a[1] == spv::DecorationVolatile ||
            d.a[1] == spv::DecorationCoherent ||
            d.a[1] == spv::DecorationBufferBlock)) ||
          (d.op == spv::OpMemberDecorate && d.a.size() >= 3 &&
           d.a[0] == st->id &&
           (d.a[2] == spv::DecorationVolatile ||
            d.a[2] == spv::DecorationCoherent)))
        return false;
    }
    if (!block)
      return false;
    auto &a = arrays[arr];
    a.n = len;
    a.scalar = extract->type;
    for (U j = 0; j < n; j++) {
      U dest, row;
      if (!m.eval(ptr->a[3], phi.id, j, dest) ||
          !m.eval(ac->a[4], phi.id, j, row) || dest >= len || row >= ulen ||
          a.cells.count(dest))
        return false;
      a.cells[dest] = {ub->id,   ac->type, src->type,
                       ac->a[3], row,      extract->a[3]};
    }
    stores.insert(ptr->id);
  }
  if (arrays.empty() || stores.empty())
    return false;
  // Reject even unused local pointers in the initialization region unless
  // they are one of the proved stores (including partially initialized arrays).
  for (size_t k = start; k < end; k++)
    if (v[k].op == spv::OpAccessChain) {
      auto pt = m.get(v[k].type);
      if (!pt || pt->op != spv::OpTypePointer || pt->a.size() != 3)
        return false;
      if (pt->a[1] == spv::StorageClassFunction && !stores.count(v[k].id))
        return false;
      if (pt->a[1] != spv::StorageClassFunction &&
          pt->a[1] != spv::StorageClassUniform)
        return false;
    }
  std::vector<Read> reads;
  std::map<U, bool> packed;
  std::unordered_set<size_t> remove;
  for (auto &kv : arrays) {
    U arr = kv.first;
    auto &a = kv.second;
    if (a.cells.size() != a.n)
      return false;
    const auto c = a.cells.at(0);
    bool scalar = true, pack = true;
    for (U i = 0; i < a.n; i++) {
      auto sc = c, pc = c;
      sc.row += i;
      pc.row += i / 4;
      pc.chan = i % 4;
      scalar &= a.cells.at(i) == sc;
      pack &= a.cells.at(i) == pc;
    }
    if (!scalar && !pack)
      return false;
    packed[arr] = !scalar;
    remove.insert(m.defs.at(arr));
    auto u = m.uses.find(arr);
    if (u == m.uses.end())
      return false;
    for (size_t pos : u->second) {
      const auto &p = v[pos];
      if ((p.op != spv::OpAccessChain && p.op != spv::OpInBoundsAccessChain) ||
          p.a.size() != 4 || p.a[2] != arr)
        return false;
      if (pos >= start && pos < end) {
        if (!stores.count(p.id))
          return false;
        continue;
      }
      if (pos < end || p.fn != loop.fn || !m.dominated(loop.fn, merge, p.block))
        return false;
      auto pu = m.uses.find(p.id);
      if (pu == m.uses.end() || pu->second.size() != 1)
        return false;
      size_t li = pu->second[0];
      const auto &l = v[li];
      auto ix = m.get(p.a[3]);
      if (l.op != spv::OpLoad || l.a.size() != 3 || l.a[2] != p.id ||
          l.type != a.scalar || l.fn != loop.fn ||
          !m.dominated(loop.fn, merge, l.block) || !ix || ix->type != phi.type)
        return false;
      reads.push_back({pos, li, arr, p.a[3]});
      remove.insert(pos);
    }
  }
  if (reads.empty())
    return false;
  // UBO reads may only be delayed across code with no observable writes to
  // aliased device memory, synchronization, volatile accesses or unknown memory
  // operations.
  for (const auto &x : v) {
    if (x.op == spv::OpGroupDecorate || x.op == spv::OpGroupMemberDecorate ||
        x.op == spv::OpMemoryBarrier || x.op == spv::OpControlBarrier ||
        x.op == spv::OpCopyMemory || x.op == spv::OpCopyMemorySized ||
        x.op == spv::OpImageWrite ||
        (x.op >= spv::OpAtomicLoad && x.op <= spv::OpAtomicXor) ||
        x.op == spv::OpAtomicFlagTestAndSet || x.op == spv::OpAtomicFlagClear ||
        x.op == spv::OpAtomicFAddEXT || x.op == spv::OpAtomicFMinEXT ||
        x.op == spv::OpAtomicFMaxEXT)
      return false;
    if ((x.op == spv::OpLoad && x.a.size() != 3 &&
         !(x.a.size() == 5 && x.a[3] == spv::MemoryAccessAlignedMask)) ||
        (x.op == spv::OpStore && x.a.size() != 2))
      return false;
    if ((x.op == spv::OpDecorate && x.a.size() >= 2 &&
         (x.a[1] == spv::DecorationVolatile ||
          x.a[1] == spv::DecorationCoherent)) ||
        (x.op == spv::OpMemberDecorate && x.a.size() >= 3 &&
         (x.a[2] == spv::DecorationVolatile ||
          x.a[2] == spv::DecorationCoherent)))
      return false;
    if (x.op == spv::OpStore) {
      auto ptr = m.get(x.a[0]);
      auto pt = ptr ? m.get(ptr->type) : nullptr;
      if (!pt || pt->op != spv::OpTypePointer || pt->a.size() != 3 ||
          (pt->a[1] != spv::StorageClassFunction &&
           pt->a[1] != spv::StorageClassOutput))
        return false;
    }
  }
  // Only defined original local indices are semantically constrained. Clamp
  // unknown indices to the original array extent before remapping, so no new
  // out-of-bounds uniform reads.
  U next = m.header[3];
  W globals;
  auto constants = m.constants;
  U booltype = 0;
  for (auto &x : v)
    if (x.op == spv::OpTypeBool)
      booltype = x.id;
  if (!booltype)
    return false;
  auto cn = [&](U x) {
    auto it = constants.find(x);
    if (it != constants.end())
      return it->second;
    U id = next++;
    emit(globals, spv::OpConstant, {phi.type, id, x});
    constants[x] = id;
    return id;
  };
  std::map<size_t, W> changes;
  std::sort(reads.begin(), reads.end(),
            [](const Read &a, const Read &b) { return a.load < b.load; });
  std::map<std::tuple<U, U, U>, U> safe_indices;
  std::map<std::tuple<U, U, U, U, U>, U> vector_cache;
  std::map<std::tuple<U, U, U, U>, U> affine_base_cache;
  std::map<std::tuple<U, U, U>, U> affine_row_cache;
  for (auto &r : reads) {
    auto &a = arrays.at(r.arr);
    auto c = a.cells.at(0);
    W w;
    U idx = r.idx, known, upper, block = v[r.load].block;
    U affine_base = 0, factor = 0, offset = 0;
    bool affine = packed[r.arr] &&
                  m.affine_packed(idx, affine_base, factor, offset) &&
                  factor <= a.n && a.n % factor == 0;
    bool bounded = m.upper(idx, upper) && upper < a.n;
    if (m.constant(idx, known)) {
      if (known >= a.n)
        return false;
      bounded = true;
    }
    if (!bounded && !affine) {
      auto key = std::make_tuple(block, idx, a.n);
      auto it = safe_indices.find(key);
      if (it != safe_indices.end())
        idx = it->second;
      else {
        U ok = next++, safe = next++;
        emit(w, spv::OpULessThan, {booltype, ok, idx, cn(a.n)});
        emit(w, spv::OpSelect, {phi.type, safe, ok, idx, cn(0)});
        safe_indices[key] = safe;
        idx = safe;
      }
    }
    U row = idx, chan = cn(c.chan), lane = c.chan;
    bool const_lane = true;
    if (packed[r.arr]) {
      U q, k;
      if (affine) {
        auto key = std::make_tuple(block, affine_base, factor, a.n);
        U scaled;
        auto it = affine_base_cache.find(key);
        if (it != affine_base_cache.end())
          scaled = it->second;
        else {
          U safe = affine_base, base_upper;
          if (!m.upper(affine_base, base_upper) || base_upper >= a.n / factor) {
            U masked = next++, ok = next++;
            safe = next++;
            // The original out-of-bounds local access has undefined results.
            // For that case choose a valid group; never read outside the UBO.
            emit(w, spv::OpBitwiseAnd,
                 {phi.type, masked, affine_base, cn(UINT32_MAX / factor)});
            emit(w, spv::OpULessThan, {booltype, ok, masked, cn(a.n / factor)});
            emit(w, spv::OpSelect, {phi.type, safe, ok, masked, cn(0)});
          }
          scaled = safe;
          if (factor != 4) {
            scaled = next++;
            emit(w, spv::OpIMul, {phi.type, scaled, safe, cn(factor / 4)});
          }
          affine_base_cache[key] = scaled;
        }
        auto rk = std::make_tuple(block, scaled, offset / 4);
        auto ri = affine_row_cache.find(rk);
        if (ri != affine_row_cache.end())
          row = ri->second;
        else {
          row = scaled;
          if (offset >= 4) {
            row = next++;
            emit(w, spv::OpIAdd, {phi.type, row, scaled, cn(offset / 4)});
          }
          affine_row_cache[rk] = row;
        }
        lane = offset % 4;
        chan = cn(lane);
      } else if (bounded && m.packed_index(r.idx, q, k)) {
        row = q;
        lane = k;
        chan = cn(k);
      } else if (m.constant(r.idx, k)) {
        row = cn(k / 4);
        lane = k % 4;
        chan = cn(lane);
      } else {
        row = next++;
        chan = next++;
        emit(w, spv::OpShiftRightLogical, {phi.type, row, idx, cn(2)});
        emit(w, spv::OpBitwiseAnd, {phi.type, chan, idx, cn(3)});
        const_lane = false;
      }
    }
    auto key = std::make_tuple(block, c.ub, c.field, c.row, row);
    U vec;
    auto it = vector_cache.find(key);
    if (it != vector_cache.end())
      vec = it->second;
    else {
      U index = row, p = next++;
      if (c.row) {
        index = next++;
        emit(w, spv::OpIAdd, {phi.type, index, row, cn(c.row)});
      }
      vec = next++;
      emit(w, spv::OpAccessChain, {c.vecptr, p, c.ub, c.field, index});
      emit(w, spv::OpLoad, {c.vec, vec, p});
      vector_cache[key] = vec;
    }
    if (const_lane)
      emit(w, spv::OpCompositeExtract, {a.scalar, v[r.load].id, vec, lane});
    else
      emit(w, spv::OpVectorExtractDynamic, {a.scalar, v[r.load].id, vec, chan});
    changes[r.load] = std::move(w);
  }
  out = m.header;
  out[3] = next;
  bool inserted = false;
  for (size_t k = 0; k < v.size(); k++) {
    const auto &x = v[k];
    if (!inserted && x.op == spv::OpFunction) {
      out.insert(out.end(), globals.begin(), globals.end());
      inserted = true;
    }
    if (k == start - 1) {
      emit(out, spv::OpBranch, {merge});
      continue;
    }
    if ((k >= start && k < end) || remove.count(k))
      continue;
    auto ch = changes.find(k);
    if (ch != changes.end()) {
      out.insert(out.end(), ch->second.begin(), ch->second.end());
      continue;
    }
    out.push_back((U(x.a.size() + 1) << 16) | x.op);
    out.insert(out.end(), x.a.begin(), x.a.end());
  }
  if (!inserted)
    return false;
  rep.loops++;
  rep.arrays += U(arrays.size());
  rep.reads += U(reads.size());
  for (auto &a : arrays)
    rep.cells += a.second.n;
  return true;
}
inline bool optimize(const U *p, size_t n, W &out, Report &report) {
  // Cheap prefilter: the expensive IR construction is only needed for loops.
  if (n < 5 || n > 4 * 1024 * 1024)
    return false;
  bool loop = false;
  for (size_t i = 5; i < n;) {
    U wc = p[i] >> 16;
    if (!wc || wc > n - i)
      return false;
    if ((p[i] & 65535) == spv::OpLoopMerge)
      loop = true;
    i += wc;
  }
  if (!loop)
    return false;
  Module m;
  if (!m.parse(p, n) || !supported_effects(m))
    return false;
  for (size_t i = 0; i < m.v.size(); i++)
    if (m.v[i].op == spv::OpLoopMerge && transform_one(m, i, out, report))
      return true;
  return false;
}
} // namespace uniform_copy
