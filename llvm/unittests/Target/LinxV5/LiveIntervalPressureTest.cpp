//===-- LiveIntervalPressureTest.cpp - Pressure tests ---------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "LinxV5LiveIntervalPressure.h"
#include "llvm/CodeGen/MachineInstrBuilder.h"
#include "llvm/CodeGen/MachineModuleInfo.h"
#include "llvm/CodeGen/TargetInstrInfo.h"
#include "llvm/IR/Module.h"
#include "llvm/MC/TargetRegistry.h"
#include "llvm/Support/TargetSelect.h"
#include "llvm/Target/TargetMachine.h"
#include "gtest/gtest.h"
#include <memory>
#include <random>

using namespace llvm;

namespace {
class LiveIntervalPressureTest : public testing::Test {
protected:
  LLVMContext Context;
  std::unique_ptr<LLVMTargetMachine> TM;
  std::unique_ptr<Module> M;
  std::unique_ptr<MachineModuleInfo> MMI;
  std::unique_ptr<MachineFunction> MF;
  SlotIndexes Indexes;
  SmallVector<SlotIndex, 128> Slots;
  VNInfo::Allocator Allocator;

  void SetUp() override {
    LLVMInitializeLinxV5TargetInfo();
    LLVMInitializeLinxV5Target();
    LLVMInitializeLinxV5TargetMC();
    std::string Error;
    const Target *T =
        TargetRegistry::lookupTarget("linx64v5-unknown-linux-musl", Error);
    ASSERT_NE(T, nullptr) << Error;
    TM.reset(static_cast<LLVMTargetMachine *>(T->createTargetMachine(
        "linx64v5-unknown-linux-musl", "", "", TargetOptions(), None, None,
        CodeGenOpt::Default)));
    M = std::make_unique<Module>("pressure", Context);
    M->setDataLayout(TM->createDataLayout());
    Function *F =
        Function::Create(FunctionType::get(Type::getVoidTy(Context), false),
                         GlobalValue::ExternalLinkage, "pressure", M.get());
    MMI = std::make_unique<MachineModuleInfo>(TM.get());
    MF = std::make_unique<MachineFunction>(*F, *TM, *TM->getSubtargetImpl(*F),
                                           0, *MMI);
    auto *MBB = MF->CreateMachineBasicBlock();
    MF->push_back(MBB);
    const TargetInstrInfo *TII = MF->getSubtarget().getInstrInfo();
    SmallVector<MachineInstr *, 32> Instructions;
    for (unsigned I = 0; I != 32; ++I)
      Instructions.push_back(
          BuildMI(*MBB, MBB->end(), DebugLoc(), TII->get(TargetOpcode::KILL)));
    Indexes.runOnMachineFunction(*MF);
    for (MachineInstr *MI : Instructions) {
      SlotIndex Base = Indexes.getInstructionIndex(*MI);
      Slots.push_back(Base);
      Slots.push_back(Base.getRegSlot(true));
      Slots.push_back(Base.getRegSlot());
      Slots.push_back(Base.getDeadSlot());
    }
  }

  void add(LiveInterval &LI, unsigned Begin, unsigned End) {
    auto *Value = LI.getNextValue(Slots[Begin], Allocator);
    LI.addSegment(LiveRange::Segment(Slots[Begin], Slots[End], Value));
  }

  // Deliberately retain the original whole-window, per-SlotIndex scan.
  bool oldCheck(const LiveInterval &Target,
                const DenseSet<LiveInterval *> &Assigned, unsigned Limit) {
    unsigned MaxPressure = 0;
    for (SlotIndex I = Target.beginIndex(); I != Target.endIndex();
         I = I.getNextSlot()) {
      unsigned Pressure = llvm::count_if(
          Assigned, [&](const LiveInterval *LI) { return LI->liveAt(I); });
      MaxPressure = std::max(MaxPressure, Pressure);
    }
    return MaxPressure >= Limit;
  }

  void compare(const LiveInterval &Target,
               const DenseSet<LiveInterval *> &Assigned) {
    SmallVector<SlotIndex, 64> Endpoints;
    for (const auto *LI : Assigned)
      for (const auto &S : *LI) {
        Endpoints.push_back(S.start);
        Endpoints.push_back(S.end);
      }
    LinxV5::LiveIntervalPressureIndex Precomputed(Endpoints);
    LinxV5::LiveIntervalPressureIndex Growing;
    DenseSet<LiveInterval *> Added;
    auto Check = [&] {
      for (unsigned Limit = 0; Limit <= Assigned.size() + 1; ++Limit) {
        const bool Expected = oldCheck(Target, Added, Limit);
        EXPECT_EQ(Expected, Precomputed.hasPressure(Target, Limit))
            << "precomputed limit " << Limit;
        EXPECT_EQ(Expected, Growing.hasPressure(Target, Limit))
            << "growing limit " << Limit;
      }
    };
    Check();
    for (const auto *LI : Assigned) {
      Precomputed.add(*LI);
      Growing.add(*LI);
      Added.insert(const_cast<LiveInterval *>(LI));
      Check();
    }
  }
};

TEST_F(LiveIntervalPressureTest, HalfOpenAndClippedSegments) {
  LiveInterval Target(1, 0), A(2, 0), B(3, 0), Outside(4, 0), Empty(5, 0);
  add(Target, 16, 48);
  add(A, 0, 32);
  add(B, 32, 64);
  add(Outside, 0, 16);
  add(Outside, 48, 64);
  DenseSet<LiveInterval *> Assigned{&A, &B, &Outside, &Empty};
  EXPECT_TRUE(oldCheck(Target, Assigned, 1));
  EXPECT_FALSE(oldCheck(Target, Assigned, 2));
  compare(Target, Assigned);
  compare(Target, {});
}

TEST_F(LiveIntervalPressureTest, PressureInsideTargetHoleStillCounts) {
  LiveInterval Target(1, 0), A(2, 0), B(3, 0);
  add(Target, 8, 16);
  add(Target, 48, 56);
  add(A, 24, 36);
  add(B, 28, 40);
  DenseSet<LiveInterval *> Assigned{&A, &B};
  EXPECT_TRUE(oldCheck(Target, Assigned, 2));
  EXPECT_FALSE(oldCheck(Target, Assigned, 3));
  compare(Target, Assigned);
}

TEST_F(LiveIntervalPressureTest, SubslotsAndSimultaneousEndpoints) {
  LiveInterval Target(1, 0), A(2, 0), B(3, 0), C(4, 0);
  add(Target, 3, 15);
  add(A, 2, 5);
  add(A, 9, 13);
  add(B, 5, 9);
  add(C, 5, 6);
  DenseSet<LiveInterval *> Assigned{&A, &B, &C};
  EXPECT_TRUE(oldCheck(Target, Assigned, 2));
  EXPECT_FALSE(oldCheck(Target, Assigned, 3));
  compare(Target, Assigned);
}

TEST_F(LiveIntervalPressureTest, OwnsSegmentsAfterIntervalRemoval) {
  LiveInterval Target(1, 0);
  add(Target, 9, 27);
  LinxV5::LiveIntervalPressureIndex Pressure;
  {
    LiveInterval Assigned(2, 0);
    add(Assigned, 4, 32);
    Pressure.add(Assigned);
    Assigned.clear();
  }
  EXPECT_TRUE(Pressure.hasPressure(Target, 1));
  EXPECT_FALSE(Pressure.hasPressure(Target, 2));
  LiveInterval Other(3, 0);
  add(Other, 10, 12);
  Pressure.add(Other);
  EXPECT_TRUE(Pressure.hasPressure(Target, 2));
}

TEST_F(LiveIntervalPressureTest, RegisterCapacityAndOutsideWindows) {
  LiveInterval Target(1, 0), Before(2, 0), After(3, 0);
  add(Target, 24, 64);
  add(Before, 1, 4);
  add(After, 100, 110);
  SmallVector<std::unique_ptr<LiveInterval>, 40> Intervals;
  DenseSet<LiveInterval *> Assigned;
  for (unsigned I = 0; I != 40; ++I) {
    Intervals.push_back(std::make_unique<LiveInterval>(I + 4, 0));
    add(*Intervals.back(), 16 + I % 4, 80 - I % 4);
    Assigned.insert(Intervals.back().get());
  }
  compare(Target, Assigned);
  compare(Before, Assigned);
  compare(After, Assigned);
}

TEST_F(LiveIntervalPressureTest, RandomizedAgainstOriginalSlotScan) {
  std::mt19937 Random(0x59);
  for (unsigned Trial = 0; Trial != 2000; ++Trial) {
    SCOPED_TRACE(Trial);
    LiveInterval Target(1, 0);
    unsigned Begin = Random() % 64;
    unsigned End = Begin + 1 + Random() % (127 - Begin);
    if (End - Begin >= 3 && Random() % 2) {
      add(Target, Begin, Begin + 1);
      add(Target, End - 1, End);
    } else {
      add(Target, Begin, End);
    }
    SmallVector<std::unique_ptr<LiveInterval>, 16> Intervals;
    DenseSet<LiveInterval *> Assigned;
    unsigned Count = Random() % 16;
    for (unsigned I = 0; I != Count; ++I) {
      Intervals.push_back(std::make_unique<LiveInterval>(I + 2, 0));
      LiveInterval &LI = *Intervals.back();
      for (unsigned S = Random() % 8; S < 127;) {
        unsigned E = std::min(127u, S + 1 + unsigned(Random() % 16));
        add(LI, S, E);
        S = E + 1 + Random() % 16;
      }
      Assigned.insert(&LI);
    }
    compare(Target, Assigned);
  }
}
} // namespace
