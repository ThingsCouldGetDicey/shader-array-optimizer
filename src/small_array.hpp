// Offline experiment: replace fully initialized, immutable, block-local
// small scalar arrays with SSA selects. No changes to floating-point
// operations.
#pragma once
#include "uniform_copy.hpp"
namespace small_array {
using namespace uniform_copy;
struct Result {
  U arrays = 0, cells = 0, loads = 0;
};
inline bool tree(const Module &m, U index, const W &values, U block, U type,
                 U &next, W &code, U &r, unsigned depth = 0) {
  if (depth > 8)
    return false;
  U n;
  if (m.constant(index, n)) {
    if (n >= values.size())
      return false;
    r = values[n];
    return true;
  }
  auto x = m.get(index);
  if (!x || x->op != spv::OpSelect || x->a.size() != 5 || !m.is_uint(x->type) ||
      x->block != block)
    return false;
  auto cond = m.get(x->a[2]);
  auto ct = cond ? m.get(cond->type) : nullptr;
  if (!ct || ct->op != spv::OpTypeBool)
    return false;
  U a, b;
  if (!tree(m, x->a[3], values, block, type, next, code, a, depth + 1) ||
      !tree(m, x->a[4], values, block, type, next, code, b, depth + 1))
    return false;
  if (a == b) {
    r = a;
    return true;
  }
  r = next++;
  emit(code, spv::OpSelect, {type, r, x->a[2], a, b});
  return true;
}
inline bool one(const Module &m, W &out, Result &report) {
  const auto &v = m.v;
  for (size_t vi = 0; vi < v.size(); vi++) {
    const auto &var = v[vi];
    if (var.op != spv::OpVariable || var.a.size() != 3 ||
        var.a[2] != spv::StorageClassFunction)
      continue;
    const auto pt = m.get(var.type);
    const auto at = pt && pt->op == spv::OpTypePointer && pt->a.size() == 3
                        ? m.get(pt->a[2])
                        : nullptr;
    U len;
    if (!at || at->op != spv::OpTypeArray || at->a.size() != 3 ||
        !m.constant(at->a[2], len) || len < 2 || len > 4)
      continue;
    U scalar = at->a[1];
    if (!m.is_float(scalar) && !m.is_uint(scalar))
      continue;
    // Refuse decoration groups; any unknown use of the array or pointers
    // rejects.
    bool groups = false;
    for (const auto &x : v)
      if (x.op == spv::OpGroupDecorate || x.op == spv::OpGroupMemberDecorate)
        groups = true;
    if (groups)
      continue;
    auto u = m.uses.find(var.id);
    if (u == m.uses.end())
      continue;
    W values(len, 0);
    std::vector<size_t> positions(len, 0);
    std::unordered_set<size_t> removed{vi};
    struct Read {
      size_t load;
      U idx;
    };
    std::vector<Read> reads;
    U block = 0;
    bool ok = true;
    for (size_t pi : u->second) {
      const auto &p = v[pi];
      if ((p.op != spv::OpAccessChain && p.op != spv::OpInBoundsAccessChain) ||
          p.a.size() != 4 || p.a[2] != var.id || p.fn != var.fn || !p.block) {
        ok = false;
        break;
      }
      auto pp = m.get(p.type);
      if (!pp || pp->op != spv::OpTypePointer || pp->a.size() != 3 ||
          pp->a[1] != spv::StorageClassFunction || pp->a[2] != scalar) {
        ok = false;
        break;
      }
      if (!block)
        block = p.block;
      if (p.block != block) {
        ok = false;
        break;
      }
      auto pu = m.uses.find(p.id);
      if (pu == m.uses.end() || pu->second.size() != 1) {
        ok = false;
        break;
      }
      size_t pos = pu->second[0];
      const auto &x = v[pos];
      if (x.block != block || pos <= pi) {
        ok = false;
        break;
      }
      U idx = p.a[3], c;
      auto id = m.get(idx);
      if (!id || !m.is_uint(id->type)) {
        ok = false;
        break;
      }
      if (x.op == spv::OpStore && x.a.size() == 2 && x.a[0] == p.id) {
        auto value = m.get(x.a[1]);
        if (!value || value->type != scalar || !m.constant(idx, c) ||
            c >= len || values[c]) {
          ok = false;
          break;
        }
        values[c] = x.a[1];
        positions[c] = pos;
        removed.insert(pos);
      } else if (x.op == spv::OpLoad && x.a.size() == 3 && x.a[2] == p.id &&
                 x.type == scalar) {
        reads.push_back({pos, idx});
      } else {
        ok = false;
        break;
      }
      removed.insert(pi);
    }
    if (!ok || reads.empty() ||
        std::find(values.begin(), values.end(), 0) != values.end())
      continue;
    size_t last = *std::max_element(positions.begin(), positions.end());
    U next = m.header[3];
    std::map<size_t, W> replace;
    for (auto r : reads) {
      if (r.load <= last) {
        ok = false;
        break;
      }
      W code;
      U value;
      if (!tree(m, r.idx, values, block, scalar, next, code, value)) {
        ok = false;
        break;
      }
      // Preserve load's SSA ID and any consumer decorations, with a pure copy.
      emit(code, spv::OpCopyObject, {scalar, v[r.load].id, value});
      replace[r.load] = std::move(code);
    }
    if (!ok)
      continue;
    out = m.header;
    out[3] = next;
    for (size_t i = 0; i < v.size(); i++) {
      if (removed.count(i))
        continue;
      auto it = replace.find(i);
      if (it != replace.end()) {
        out.insert(out.end(), it->second.begin(), it->second.end());
        continue;
      }
      const auto &x = v[i];
      out.push_back((U(x.a.size() + 1) << 16) | x.op);
      out.insert(out.end(), x.a.begin(), x.a.end());
    }
    report.arrays++;
    report.cells += len;
    report.loads += U(reads.size());
    return true;
  }
  return false;
}
inline bool run(const U *words, size_t count, W &out, Result &r) {
  if (count < 5 || count > 4 * 1024 * 1024)
    return false;
  W current(words, words + count);
  bool any = false;
  // Every successful iteration removes one function variable; bounded offline
  // search.
  for (unsigned i = 0; i < 64; i++) {
    Module m;
    if (!m.parse(current.data(), current.size()))
      return false;
    W next;
    if (!one(m, next, r))
      break;
    current = std::move(next);
    any = true;
  }
  if (any)
    out = std::move(current);
  return any;
}
} // namespace small_array
