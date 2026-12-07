//===-- LinxV5LiveIntervalPressure.h - Pressure index ----------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_LIB_TARGET_LINXV5_LINXV5LIVEINTERVALPRESSURE_H
#define LLVM_LIB_TARGET_LINXV5_LINXV5LIVEINTERVALPRESSURE_H

#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/CodeGen/LiveInterval.h"
#include <vector>

namespace llvm {
namespace LinxV5 {

// An index owns segment endpoints, not LiveInterval pointers: register renaming
// may destroy and recompute the interval after a successful assignment. During
// ColoringInChain assignment, assigned intervals are only added; instructions
// and their SlotIndexes do not change.
class LiveIntervalPressureIndex {
  struct Node {
    unsigned Maximum = 0;
    unsigned Added = 0;
  };
  SmallVector<SlotIndex, 64> Coordinates;
  SmallVector<std::pair<SlotIndex, SlotIndex>, 64> Segments;
  std::vector<Node> Tree;

  void normalizeCoordinates() {
    llvm::sort(Coordinates);
    Coordinates.erase(std::unique(Coordinates.begin(), Coordinates.end()),
                      Coordinates.end());
  }

  void addRange(size_t N, size_t L, size_t R, size_t Begin, size_t End) {
    if (Begin >= R || End <= L)
      return;
    if (Begin <= L && R <= End) {
      ++Tree[N].Maximum;
      ++Tree[N].Added;
      return;
    }
    size_t Mid = L + (R - L) / 2;
    addRange(2 * N, L, Mid, Begin, End);
    addRange(2 * N + 1, Mid, R, Begin, End);
    Tree[N].Maximum =
        Tree[N].Added + std::max(Tree[2 * N].Maximum, Tree[2 * N + 1].Maximum);
  }

  bool reaches(size_t N, size_t L, size_t R, size_t Begin, size_t End,
               unsigned Limit) const {
    if (Begin >= R || End <= L || Tree[N].Maximum < Limit)
      return false;
    if ((Begin <= L && R <= End) || Tree[N].Added >= Limit)
      return true;
    size_t Mid = L + (R - L) / 2;
    Limit -= Tree[N].Added;
    return reaches(2 * N, L, Mid, Begin, End, Limit) ||
           reaches(2 * N + 1, Mid, R, Begin, End, Limit);
  }

  void insertSegment(SlotIndex Begin, SlotIndex End) {
    size_t L = llvm::lower_bound(Coordinates, Begin) - Coordinates.begin();
    size_t R = llvm::lower_bound(Coordinates, End) - Coordinates.begin();
    addRange(1, 0, Coordinates.size() - 1, L, R);
  }

public:
  // Reserve all candidate endpoints before assignments start. Compression is
  // independent of numeric gaps between SlotIndexes and of interval holes.
  explicit LiveIntervalPressureIndex(ArrayRef<SlotIndex> Endpoints = {}) {
    Coordinates.append(Endpoints.begin(), Endpoints.end());
    normalizeCoordinates();
    Tree.resize(4 * Coordinates.size());
  }

  void add(const LiveInterval &LI) {
    bool Rebuild = false;
    for (const auto &S : LI) {
      Rebuild |=
          !std::binary_search(Coordinates.begin(), Coordinates.end(), S.start);
      Rebuild |=
          !std::binary_search(Coordinates.begin(), Coordinates.end(), S.end);
    }
    size_t OldSize = Segments.size();
    for (const auto &S : LI)
      Segments.emplace_back(S.start, S.end);
    if (Rebuild) {
      // Recomputed intervals can introduce endpoints not in the initial set.
      // Rebuild from owned segments instead of using stale interval pointers.
      for (size_t I = OldSize; I != Segments.size(); ++I) {
        Coordinates.push_back(Segments[I].first);
        Coordinates.push_back(Segments[I].second);
      }
      normalizeCoordinates();
      Tree.assign(4 * Coordinates.size(), Node());
      for (const auto &S : Segments)
        insertSegment(S.first, S.second);
      return;
    }
    for (size_t I = OldSize; I != Segments.size(); ++I)
      insertSegment(Segments[I].first, Segments[I].second);
  }

  // Match the original whole bounding window, including holes in TargetLI.
  // A query may begin/end inside a compressed span. Any intersecting span
  // counts, with all segments retaining half-open [start, end) semantics.
  bool hasPressure(const LiveInterval &TargetLI, unsigned Limit) const {
    if (Limit == 0)
      return true;
    if (Coordinates.size() < 2)
      return false;
    auto Begin = llvm::upper_bound(Coordinates, TargetLI.beginIndex());
    size_t L =
        Begin == Coordinates.begin() ? 0 : Begin - Coordinates.begin() - 1;
    size_t R = llvm::lower_bound(Coordinates, TargetLI.endIndex()) -
               Coordinates.begin();
    return reaches(1, 0, Coordinates.size() - 1, L, R, Limit);
  }
};

} // namespace LinxV5
} // namespace llvm

#endif
