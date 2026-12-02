//===-- LinxV5TileDimension.cpp - Tile shape values
//-------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "LinxV5TileDimension.h"
#include "LinxV5.h"
#include "LinxV5InstrInfo.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/CodeGen/MachineFrameInfo.h"
#include "llvm/CodeGen/MachineMemOperand.h"
#include "llvm/CodeGen/MachineRegisterInfo.h"
#include "llvm/CodeGen/PseudoSourceValue.h"
#include "llvm/IR/InlineAsm.h"
#include <deque>

using namespace llvm;
using namespace llvm::LinxV5;

// Only whole, non-escaping scalar spill slots are transparent. In particular,
// ordinary loads and arbitrary stack addresses are not treated as value copies.
static Optional<int> privateScalarSpill(const MachineInstr &MI) {
  if (MI.memoperands().size() != 1)
    return None;
  const MachineMemOperand &MMO = **MI.memoperands_begin();
  const auto *PSV =
      dyn_cast_or_null<FixedStackPseudoSourceValue>(MMO.getPseudoValue());
  if (!PSV || !MMO.isUnordered() || MMO.getOffset() != 0 || MMO.getSize() != 8)
    return None;
  int FI = PSV->getFrameIndex();
  const auto &MFI = MI.getMF()->getFrameInfo();
  if (!MFI.isSpillSlotObjectIndex(FI) || MFI.isAliasedObjectIndex(FI) ||
      MFI.getObjectSize(FI) != 8)
    return None;
  return FI;
}

namespace {
struct ScalarLocation {
  enum Kind : unsigned { Unknown, Reg, Spill, Constant } Type;
  unsigned Value = 0;

  static ScalarLocation reg(Register R) {
    if (R == R0)
      return {Constant, 0};
    return R ? ScalarLocation{Reg, R} : ScalarLocation{Unknown};
  }

  auto key() const { return std::make_pair(unsigned(Type), Value); }
};
} // namespace

// Transfer a scalar location to the point immediately before MI. An opaque
// definition supplies provenance for descriptor discovery, but cannot prove
// that a previously published dimension has the same value.
static Optional<ScalarLocation> getScalarSource(const MachineInstr &MI,
                                                ScalarLocation Loc,
                                                const TargetRegisterInfo &TRI) {
  if (Loc.Type == ScalarLocation::Spill) {
    if (!MI.mayStore())
      return None;
    auto FI = privateScalarSpill(MI);
    if (FI && static_cast<unsigned>(*FI) == Loc.Value) {
      if ((MI.getOpcode() == SD || MI.getOpcode() == SDI ||
           MI.getOpcode() == SDI_U) &&
          MI.getOperand(0).isReg() && !MI.getOperand(0).isUndef())
        return ScalarLocation::reg(MI.getOperand(0).getReg());
      return ScalarLocation{ScalarLocation::Unknown};
    }
    // A call or an ordinary IR memory access cannot name a private spill
    // slot. An unclassified machine store, including inline asm, can.
    bool IsTileAsm =
        MI.isInlineAsm() &&
        StringRef(MI.getOperand(InlineAsm::MIOp_AsmString).getSymbolName())
            .startswith("BSTART.");
    bool MayOverlap = MI.memoperands_empty() && !IsTileAsm && !MI.isCall();
    for (const MachineMemOperand *MMO : MI.memoperands()) {
      if (!MMO->isStore())
        continue;
      const auto *PSV = MMO->getPseudoValue();
      if (const auto *FS = dyn_cast_or_null<FixedStackPseudoSourceValue>(PSV))
        MayOverlap |= static_cast<unsigned>(FS->getFrameIndex()) == Loc.Value;
      else if (PSV)
        MayOverlap |= PSV->isStack();
    }
    if (MayOverlap)
      return ScalarLocation{ScalarLocation::Unknown};
    return None;
  }

  if (Loc.Type != ScalarLocation::Reg ||
      !MI.modifiesRegister(Register(Loc.Value), &TRI))
    return None;
  if (MI.isCopy() || (MI.getOpcode() == ORI && MI.getOperand(2).isImm() &&
                      MI.getOperand(2).getImm() == 0)) {
    if (!MI.getOperand(1).isUndef())
      return ScalarLocation::reg(MI.getOperand(1).getReg());
  } else if (MI.getOpcode() == ADDI && MI.getOperand(1).getReg() == R0 &&
             isUInt<16>(MI.getOperand(2).getImm())) {
    return ScalarLocation{ScalarLocation::Constant,
                          static_cast<unsigned>(MI.getOperand(2).getImm())};
  } else if (MI.getOpcode() == LD || MI.getOpcode() == LDI ||
             MI.getOpcode() == LDI_U) {
    if (auto FI = privateScalarSpill(MI))
      return ScalarLocation{ScalarLocation::Spill, static_cast<unsigned>(*FI)};
  }
  return ScalarLocation{ScalarLocation::Unknown};
}

unsigned TileDimensionValueAnalysis::getNode(MachineBasicBlock &MBB,
                                             MachineBasicBlock::iterator Before,
                                             unsigned Location, bool Stack) {
  Key K{&MBB, Before == MBB.end() ? nullptr : &*Before, Location, Stack};
  auto Existing = Indices.find(K);
  if (Existing != Indices.end())
    return Existing->second;
  if (Nodes.size() >= 65536) {
    if (!BudgetExceeded) {
      BudgetExceeded = Nodes.size();
      Nodes.emplace_back();
      Nodes.back().State = Node::Unknown;
    }
    return *BudgetExceeded;
  }
  unsigned Index = Nodes.size();
  Indices.try_emplace(K, Index);
  Nodes.emplace_back();
  Pending.push_back(K);
  return Index;
}

void TileDimensionValueAnalysis::expandNode(unsigned Index, const Key &K) {
  MachineBasicBlock &MBB = *std::get<0>(K);
  auto *Instruction = std::get<1>(K);
  auto Before = Instruction ? Instruction->getIterator() : MBB.end();
  unsigned Location = std::get<2>(K);
  bool Stack = std::get<3>(K);
  auto Unknown = [&]() { Nodes[Index].State = Node::Unknown; };
  auto Known = [&](TileDimensionValue V) {
    Nodes[Index].State = Node::Known;
    Nodes[Index].Value = V;
  };
  auto Depend = [&](MachineBasicBlock &B, MachineBasicBlock::iterator I,
                    unsigned L, bool S) {
    unsigned D = getNode(B, I, L, S);
    Nodes[Index].Dependencies.push_back(D);
    Nodes[D].Users.push_back(Index);
  };
  Register Reg(Location);
  if (!Stack && Reg == R0) {
    Known({Register(), nullptr, 0u});
    return;
  }
  const TargetRegisterInfo *TRI = MF.getSubtarget().getRegisterInfo();
  if (!Stack && Reg.isVirtual() && MF.getRegInfo().isSSA()) {
    MachineInstr *Def = MF.getRegInfo().getVRegDef(Reg);
    if (!Def) {
      Unknown();
      return;
    }
    auto After = std::next(Def->getIterator());
    if (&MBB != Def->getParent() || Before != After) {
      Depend(*Def->getParent(), After, Location, false);
      return;
    }
  }
  ScalarLocation Loc{Stack ? ScalarLocation::Spill : ScalarLocation::Reg,
                     Location};
  for (MachineInstr &MI : reverse(make_range(MBB.begin(), Before))) {
    auto Source = getScalarSource(MI, Loc, *TRI);
    if (!Source)
      continue;
    switch (Source->Type) {
    case ScalarLocation::Reg:
    case ScalarLocation::Spill:
      Depend(MBB, MI.getIterator(), Source->Value,
             Source->Type == ScalarLocation::Spill);
      break;
    case ScalarLocation::Constant:
      Known({Register(), nullptr, Source->Value});
      break;
    case ScalarLocation::Unknown:
      if (!Stack && !MI.isCall() && !MI.isImplicitDef() && !MI.isCopy() &&
          MI.definesRegister(Reg, TRI))
        Known({Reg, &MI, None});
      else
        Unknown();
      break;
    }
    return;
  }
  if (MBB.pred_empty()) {
    if (Stack)
      Unknown();
    else
      Known({Reg, nullptr, None});
    return;
  }
  if (!Stack && MBB.pred_size() > 1)
    Nodes[Index].MergedValue = TileDimensionValue{Reg, nullptr, None, &MBB};
  for (MachineBasicBlock *Pred : MBB.predecessors())
    Depend(*Pred, Pred->end(), Location, Stack);
}

void TileDimensionValueAnalysis::solve() {
  while (!Pending.empty()) {
    Key K = Pending.pop_back_val();
    expandNode(Indices.find(K)->second, K);
  }
  std::deque<unsigned> Work;
  SmallVector<bool, 32> Queued(Nodes.size(), true);
  for (unsigned I = 0; I != Nodes.size(); ++I)
    Work.push_back(I);
  while (!Work.empty()) {
    unsigned I = Work.front();
    Work.pop_front();
    Queued[I] = false;
    Node &N = Nodes[I];
    if (N.State == Node::Unknown || N.Dependencies.empty())
      continue;
    auto State = Node::Bottom;
    TileDimensionValue Value;
    bool Different = false;
    for (unsigned D : N.Dependencies) {
      const Node &Input = Nodes[D];
      if (Input.State == Node::Unknown) {
        State = Node::Unknown;
        break;
      }
      if (Input.State == Node::Known) {
        Different |= State == Node::Known && Input.Value != Value;
        State = Node::Known;
        Value = Input.Value;
      }
    }
    if (State != Node::Unknown &&
        (Different || (N.MergedValue && N.State == Node::Known &&
                       N.Value == *N.MergedValue))) {
      // A register merge is a scalar PHI value, not an unknown clobber.
      // Its identity is the block entry, independent of later spill/reloads.
      // Once widened to a PHI, retain it to make cyclic equations monotone.
      // Memory merges cannot invent a value when stores disagree.
      if (N.MergedValue)
        Value = *N.MergedValue;
      else
        State = Node::Unknown;
    }
    if (State == N.State && (State != Node::Known || Value == N.Value))
      continue;
    N.State = State;
    N.Value = Value;
    for (unsigned U : N.Users)
      if (!Queued[U]) {
        Work.push_back(U);
        Queued[U] = true;
      }
  }
}

Optional<TileDimensionValue> TileDimensionValueAnalysis::resolve(
    MachineBasicBlock &MBB, MachineBasicBlock::iterator Before, Register Reg) {
  unsigned I = getNode(MBB, Before, Reg, false);
  solve();
  return Nodes[I].State == Node::Known
             ? Optional<TileDimensionValue>(Nodes[I].Value)
             : None;
}

bool LinxV5::proveTileCopyDimension(
    MachineInstr &Copy, Register Tile, Register Candidate, Optional<int> Spill,
    function_ref<Register(MachineInstr &)> GetPublishedDimension,
    const MachineInstr *LocalQueuePublication,
    function_ref<bool(const MachineInstr &)> IsQueueCopy) {
  MachineBasicBlock &Block = *Copy.getParent();
  const auto &TRI = *Block.getParent()->getSubtarget().getRegisterInfo();
  ScalarLocation Initial = Spill ? ScalarLocation{ScalarLocation::Spill,
                                                  static_cast<unsigned>(*Spill)}
                                 : ScalarLocation::reg(Candidate);
  struct State {
    MachineBasicBlock *Block;
    MachineBasicBlock::iterator Before;
    Register Tile;
    ScalarLocation Candidate;
    ScalarLocation Published{ScalarLocation::Unknown};
  };
  using LocationKey = std::pair<unsigned, unsigned>;
  using Key =
      std::tuple<MachineBasicBlock *, unsigned, LocationKey, LocationKey>;
  DenseSet<Key> VisitedEnds;
  // Walk the candidate and the Tile together on every predecessor edge.
  // At the publication, walk the two scalar locations together until they
  // denote the same register, slot or constant at the same program point.
  // This never compares identities across different loop iterations.
  SmallVector<State, 16> Work{{&Block, Copy.getIterator(), Tile, Initial}};
  bool ReachedPublication = false;
  // Count scanned instructions as well as CFG states. Exhaustion leaves the
  // candidate unproved, including on unusually large or irreducible graphs.
  unsigned Budget = 262144;
  while (!Work.empty()) {
    if (!Budget--)
      return false;
    State Path = Work.pop_back_val();
    const bool IsInitial =
        Path.Block == &Block && Path.Before == Copy.getIterator();
    bool TrackTile = !IsInitial || !IsQueueCopy;
    auto Equal = [&]() {
      return !Path.Tile && Path.Candidate.Type != ScalarLocation::Unknown &&
             Path.Candidate.key() == Path.Published.key();
    };
    bool Done = false;
    for (MachineInstr &MI :
         reverse(make_range(Path.Block->begin(), Path.Before))) {
      if (!Budget--)
        return false;
      if (&MI == &Copy)
        continue;
      if (Path.Tile && ((IsInitial && LocalQueuePublication == &MI) ||
                        (TrackTile && MI.modifiesRegister(Path.Tile, &TRI) &&
                         (!IsQueueCopy || !IsQueueCopy(MI))))) {
        if (MI.isImplicitDef() || (MI.isCopy() && MI.getOperand(1).isUndef())) {
          Done = true;
          break; // Undef Tile input imposes no shape constraint.
        }
        if (MI.isCopy()) {
          Path.Tile = MI.getOperand(1).getReg();
        } else if (MI.getOpcode() == PseudoV5GMOV ||
                   MI.getOpcode() == PseudoV5SharedL2S) {
          Path.Tile = MI.getOperand(5).getReg();
        } else if (MI.getOpcode() == PseudoV5SharedS2L) {
          Path.Tile = MI.getOperand(3).getReg();
        } else {
          Register R = GetPublishedDimension(MI);
          if (!R)
            return false;
          ReachedPublication = true;
          Path.Tile = Register();
          if (auto Source = getScalarSource(MI, Path.Candidate, TRI))
            Path.Candidate = *Source;
          Path.Published = ScalarLocation::reg(R);
          // The publishing instruction reads its dimension before any defs.
          if (Equal()) {
            Done = true;
            break;
          }
          if (Path.Candidate.Type == ScalarLocation::Unknown)
            return false;
          continue;
        }
        TrackTile = true;
      }
      if (auto Source = getScalarSource(MI, Path.Candidate, TRI))
        Path.Candidate = *Source;
      if (!Path.Tile) {
        if (auto Source = getScalarSource(MI, Path.Published, TRI))
          Path.Published = *Source;
        if (Equal()) {
          Done = true;
          break;
        }
        if (Path.Candidate.Type == ScalarLocation::Unknown ||
            Path.Published.Type == ScalarLocation::Unknown)
          return false;
      }
    }
    if (Done)
      continue;
    if (IsInitial && LocalQueuePublication && !TrackTile)
      return false;
    if (Path.Block->pred_empty() || Path.Block == &Block.getParent()->front())
      return false;
    for (MachineBasicBlock *Pred : Path.Block->predecessors())
      if (VisitedEnds
              .insert(
                  {Pred, Path.Tile, Path.Candidate.key(), Path.Published.key()})
              .second)
        Work.push_back(
            {Pred, Pred->end(), Path.Tile, Path.Candidate, Path.Published});
  }
  return ReachedPublication;
}
