// Experimental scalar promotion of fully initialized two-cell private arrays.
// Dynamic stores become conditional updates, dynamic loads become selects.
// Run SPIRV-Tools SSA promotion afterwards; do not activate unqualified
// results.
#pragma once
#include "uniform_copy.hpp"
namespace mutable_array {
using namespace uniform_copy;
struct Report {
  U arrays = 0, reads = 0, writes = 0;
};
struct Access {
  size_t pos;
  U cell, index;
  bool dynamic, write;
};
inline bool one(const Module &m, W &out, Report &r) {
  const auto &v = m.v;
  for (const auto &var : v) {
    if (var.op != spv::OpVariable || var.a.size() != 3 ||
        var.a[2] != spv::StorageClassFunction)
      continue;
    const auto pt = m.get(var.type);
    const auto at = pt && pt->op == spv::OpTypePointer && pt->a.size() == 3
                        ? m.get(pt->a[2])
                        : nullptr;
    U length;
    if (!at || at->op != spv::OpTypeArray || at->a.size() != 3 ||
        !m.constant(at->a[2], length) || length != 2)
      continue;
    U scalar = at->a[1];
    if (!m.is_float(scalar) && !m.is_uint(scalar))
      continue;
    U ptrtype = 0, booltype = 0, zero = 0, index_type = 0;
    std::vector<Access> accesses;
    std::unordered_set<size_t> removed;
    bool ok = true;
    auto vu = m.uses.find(var.id);
    if (vu == m.uses.end())
      continue;
    for (size_t pos : vu->second) {
      const auto &p = v[pos];
      if (p.op == spv::OpName && p.a[0] == var.id) {
        removed.insert(pos);
        continue;
      }
      if ((p.op != spv::OpAccessChain && p.op != spv::OpInBoundsAccessChain) ||
          p.a.size() != 4 || p.a[2] != var.id || p.fn != var.fn) {
        ok = false;
        break;
      }
      const auto t = m.get(p.type);
      const auto ix = m.get(p.a[3]);
      if (!t || t->op != spv::OpTypePointer || t->a.size() != 3 ||
          t->a[1] != spv::StorageClassFunction || t->a[2] != scalar || !ix) {
        ok = false;
        break;
      }
      if (ptrtype && ptrtype != p.type) {
        ok = false;
        break;
      }
      ptrtype = p.type;
      U cell = 0;
      const auto it = m.get(ix->type);
      if (!it || it->op != spv::OpTypeInt || it->a.size() != 3 ||
          it->a[1] != 32) {
        ok = false;
        break;
      }
      bool dynamic = ix->op != spv::OpConstant || ix->a.size() != 3;
      if (!dynamic)
        cell = ix->a[2];
      else {
        if (!m.is_uint(ix->type) || (index_type && index_type != ix->type)) {
          ok = false;
          break;
        }
        index_type = ix->type;
      }
      if (!dynamic && cell >= 2) {
        ok = false;
        break;
      }
      auto pu = m.uses.find(p.id);
      if (pu == m.uses.end()) {
        ok = false;
        break;
      }
      for (size_t u : pu->second) {
        const auto &a = v[u];
        if (a.op == spv::OpName && a.a[0] == p.id) {
          removed.insert(u);
          continue;
        }
        if (a.fn != var.fn || !a.block) {
          ok = false;
          break;
        }
        if (a.op == spv::OpLoad && a.a.size() == 3 && a.a[2] == p.id &&
            a.type == scalar)
          accesses.push_back({u, cell, p.a[3], dynamic, false});
        else if (a.op == spv::OpStore && a.a.size() == 2 && a.a[0] == p.id)
          accesses.push_back({u, cell, p.a[3], dynamic, true});
        else {
          ok = false;
          break;
        }
      }
      if (!ok)
        break;
      removed.insert(pos);
    }
    if (!ok || !ptrtype || accesses.empty())
      continue;
    for (const auto &x : v) {
      if (x.op == spv::OpTypeBool)
        booltype = x.id;
      if (x.op == spv::OpConstant && x.type == index_type && x.a.size() == 3 &&
          x.a[2] == 0)
        zero = x.id;
      if (x.op == spv::OpGroupDecorate || x.op == spv::OpGroupMemberDecorate) {
        ok = false;
        break;
      }
    }
    if (!ok || !booltype || !zero)
      continue;
    // Every potentially eager scalar read must have a dominating
    // initialization. This also rejects uninitialized arrays, cross-function
    // uses and pointer escapes.
    std::vector<size_t> init[2];
    for (auto a : accesses)
      if (!a.dynamic && a.write)
        init[a.cell].push_back(a.pos);
    auto initialized = [&](U cell, size_t pos) {
      for (size_t i : init[cell]) {
        if (v[i].block == v[pos].block) {
          if (i < pos)
            return true;
        } else if (m.dominated(var.fn, v[i].block, v[pos].block))
          return true;
      }
      return false;
    };
    for (auto a : accesses) {
      if (a.dynamic) {
        if (!initialized(0, a.pos) || !initialized(1, a.pos)) {
          ok = false;
          break;
        }
      } else if (!a.write && !initialized(a.cell, a.pos)) {
        ok = false;
        break;
      }
    }
    if (!ok)
      continue;
    // At least one dynamic access: ordinary scalar replacement handles
    // all-constant arrays.
    if (std::none_of(accesses.begin(), accesses.end(),
                     [](const Access &a) { return a.dynamic; }))
      continue;
    U next = m.header[3], cells[2] = {next++, next++};
    std::map<size_t, W> replacement;
    emit(replacement[m.defs.at(var.id)], spv::OpVariable,
         {ptrtype, cells[0], spv::StorageClassFunction});
    emit(replacement[m.defs.at(var.id)], spv::OpVariable,
         {ptrtype, cells[1], spv::StorageClassFunction});
    for (auto a : accesses) {
      const auto &x = v[a.pos];
      W w;
      if (!a.dynamic) {
        if (a.write)
          emit(w, spv::OpStore, {cells[a.cell], x.a[1]});
        else
          emit(w, spv::OpLoad, {scalar, x.id, cells[a.cell]});
      } else {
        U cond = next++, old0 = next++, old1 = next++;
        emit(w, spv::OpIEqual, {booltype, cond, a.index, zero});
        emit(w, spv::OpLoad, {scalar, old0, cells[0]});
        emit(w, spv::OpLoad, {scalar, old1, cells[1]});
        if (a.write) {
          U new0 = next++, new1 = next++;
          emit(w, spv::OpSelect, {scalar, new0, cond, x.a[1], old0});
          emit(w, spv::OpSelect, {scalar, new1, cond, old1, x.a[1]});
          emit(w, spv::OpStore, {cells[0], new0});
          emit(w, spv::OpStore, {cells[1], new1});
        } else
          emit(w, spv::OpSelect, {scalar, x.id, cond, old0, old1});
      }
      replacement[a.pos] = std::move(w);
    }
    out = m.header;
    out[3] = next;
    for (size_t i = 0; i < v.size(); i++) {
      if (removed.count(i))
        continue;
      auto it = replacement.find(i);
      if (it != replacement.end()) {
        out.insert(out.end(), it->second.begin(), it->second.end());
        continue;
      }
      const auto &x = v[i];
      out.push_back((U(x.a.size() + 1) << 16) | x.op);
      out.insert(out.end(), x.a.begin(), x.a.end());
    }
    r.arrays++;
    for (auto a : accesses) {
      if (a.write)
        r.writes++;
      else
        r.reads++;
    }
    return true;
  }
  return false;
}
} // namespace mutable_array
