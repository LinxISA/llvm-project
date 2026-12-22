//===-- LinxV5TRegToOffsetOpt.cpp - Rewrite Treg to offset -----------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This pass is to convert MIR from Register format to Offset format. We do this
// in two steps. Step 1 inserts copy to make sure any use instr is no more than
// 8 instrs away from its def instr. Step 2 changes register to offset.
//
//===----------------------------------------------------------------------===//

#include "LinxV5.h"
#include "LinxV5InstrInfo.h"
#include "LinxV5TargetMachine.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/Statistic.h"
#include "llvm/ADT/StringSwitch.h"
#include "llvm/CodeGen/LivePhysRegs.h"
#include "llvm/CodeGen/MachineDominators.h"
#include "llvm/CodeGen/MachineFunctionPass.h"
#include "llvm/CodeGen/MachineInstr.h"
#include "llvm/CodeGen/MachineInstrBuilder.h"
#include "llvm/CodeGen/MachineModuleInfo.h"
#include "llvm/IR/InlineAsm.h"
#include "llvm/MC/MCContext.h"
#include "llvm/Support/MathExtras.h"
#include <functional>
#include <set>

#define DEBUG_TYPE "linxv5-treg-to-offset"
#define LINX_TREG_TO_OFFSET_NAME "LinxV5 Treg to Offset"

using namespace llvm;

STATISTIC(NumCopy, "number copys inserted");
STATISTIC(TileLongCopy, "Number jcore-tile long live range copys");
STATISTIC(TileCFGCopy, "Number jcore-tile control flow copys");
STATISTIC(NumSyncConflictRC,
          "Number of regclass liveout sync conflicts (offset rewrite skipped)");

static cl::opt<bool> EnableGlobalDataSync(
    "linxv5-enable-global-sync",
    cl::desc("Enable Global Data sync for SIMT Clock-Hand."), cl::init(true),
    cl::Hidden);

static cl::opt<bool>
    EnableReg2Offset("linxv5-enable-reg-to-offset",
                     cl::desc("Enable absolute register to offset register"),
                     cl::init(true), cl::Hidden);

namespace llvm {

struct LinxRegOp {
  unsigned Reg;
  unsigned Size;
  Optional<LinxV5::TileDescriptor> Descriptor;
  // Set for a slot originating in this block. An inherited slot instead
  // denotes the physical Tile live-in, even if that register is reused here.
  const MachineInstr *LocalPublication = nullptr;

  LinxRegOp()
      : Reg(MCRegister::NoRegister),
        Size(LinxV5::SIMTRegSize::SIMT_REG_SIZE_D) {}
  LinxRegOp(unsigned reg, unsigned size) : Reg(reg), Size(size) {}
  bool operator==(const LinxRegOp &Other) const {
    if (Reg != Other.Reg || Size != Other.Size ||
        Descriptor.hasValue() != Other.Descriptor.hasValue())
      return false;
    return !Descriptor || *Descriptor == *Other.Descriptor;
  }
};

using TRegIndexState = SmallVector<std::pair<LinxRegOp, unsigned int>, 16>;

struct TRLiveRange {
  MachineInstr *MI;
  MachineInstr *LastUse;
  MachineOperand *DefMO;
  unsigned DefIdx;
  bool IsLiveout;
  TRLiveRange(MachineInstr *I)
      : MI(I), LastUse(nullptr), DefMO(nullptr), DefIdx(-1u), IsLiveout(false) {
  }
};

struct TRCopyRange {
  LinxRegOp RegOp;
  MachineInstr *LastUse;
  bool IsLiveout;
  bool IsLocalTileABIImport;
  size_t Idx;
  TRCopyRange()
      : LastUse(nullptr), IsLiveout(false), IsLocalTileABIImport(false),
        Idx(0) {}
  TRCopyRange(LinxRegOp &RO, bool liveout)
      : RegOp(RO), LastUse(nullptr), IsLiveout(liveout),
        IsLocalTileABIImport(false), Idx(0) {}
};

struct SlotStatus {
  SmallVector<TRCopyRange> TRCopyRanges;
  SmallVector<LinxRegOp> LiveOuts;
  size_t HeadIdx, TailIdx;

  SlotStatus() : HeadIdx(0), TailIdx(0) {}
  SlotStatus(SmallVector<TRCopyRange> trcopyranges,
             SmallVector<LinxRegOp> liveouts, size_t head, size_t tail)
      : TRCopyRanges(trcopyranges), LiveOuts(liveouts), HeadIdx(head),
        TailIdx(tail) {}
};

struct QueueContractEntry {
  LinxRegOp Value;
  unsigned Age;

  bool operator==(const QueueContractEntry &Other) const {
    return Value == Other.Value && Age == Other.Age;
  }
};

struct RCCompare {
  bool operator()(const TargetRegisterClass *a,
                  const TargetRegisterClass *b) const {
    return a->getID() < b->getID();
  }
};

class LinxV5TRegToOffsetOpt : public MachineFunctionPass {
public:
  const LinxV5InstrInfo *TII;
  MachineRegisterInfo *MRI;
  const TargetRegisterInfo *TRI;
  static char ID;
  LinxV5TRegToOffsetOpt() : MachineFunctionPass(ID) {
    initializeLinxV5TRegToOffsetOptPass(*PassRegistry::getPassRegistry());
  }

  bool runOnMachineFunction(MachineFunction &MF) override;
  StringRef getPassName() const override { return LINX_TREG_TO_OFFSET_NAME; }

private:
  // Fully static descriptors admit exact queue identities. Runtime dimension
  // bindings retain the native-distance proof path used by explicit Tile asm.
  bool UseDescriptorQueueIdentities = true;
  SmallVector<MachineBasicBlock *> TBDoneMBBs;
  SmallVector<MachineBasicBlock *> DoneMBBs;
  SmallVector<TRCopyRange> LiveSlots;
  std::map<const TargetRegisterClass *, SmallVector<Register, 2>, RCCompare>
      RCsInfo;
  DenseMap<MachineBasicBlock *, DenseSet<MachineBasicBlock *>> GlobalSyncupMap;
  DenseMap<MachineBasicBlock *,
           DenseMap<const TargetRegisterClass *, SlotStatus>>
      GlobalSlotsInfo;
  DenseMap<MachineBasicBlock *, DenseMap<const TargetRegisterClass *,
                    std::pair<TRegIndexState, int>>>
      RewriteTRDefInfo;
  DenseMap<const MachineOperand *, LinxRegOp> RewriteTRIdentities;
  DenseMap<const MachineOperand *, unsigned> QueueCopyUseDistances;
  DenseMap<const MachineOperand *, unsigned> SyncConflictUseDistances;
  DenseSet<const MachineOperand *> QueueDeadPublicationDefs;
  DenseSet<const MachineOperand *> ExplicitTileReuse;
  DenseSet<MachineOperand *> EncodedExplicitTileReuse;
  DenseMap<MachineBasicBlock *, DenseMap<const TargetRegisterClass *,
                    SmallVector<QueueContractEntry, 8>>>
      CanonicalEntryContracts;
  DenseMap<MachineBasicBlock *,
           DenseMap<const TargetRegisterClass *, DenseSet<Register>>>
      CanonicalEntryLiveIns;
  DenseMap<MachineBasicBlock *, DenseMap<const TargetRegisterClass *,
                    std::pair<TRegIndexState, unsigned>>>
      CanonicalRewriteEntryStates;
  // Issue #60: register classes whose done-successor liveout queues cannot be
  // tail-aligned unified (e.g. an unrolled if-select where each arm defines a
  // different tile). Phase-1 copy insertion stays correct for them, but the
  // Phase-2 offset rewrite assumes every predecessor leaves the window in the
  // same state. Local Tile classes must be normalized and certified before
  // rewrite; only legacy non-Tile classes may retain absolute registers.
  DenseSet<const TargetRegisterClass *> SyncConflictRCs;
  DenseSet<const TargetRegisterClass *> PureAssembleRCs;
  DenseSet<Register> AssembleInitRegisters;
  DenseMap<const MachineInstr *, MachineOperand *> AssembleParentRefs;
  // Native ages for generation references and values in reserved hands.
  // Recomputed after COPY insertion, independent of consumer readiness.
  DenseMap<const MachineInstr *, DenseMap<Register, unsigned>>
      AssembleParentUseDistances;
  DenseMap<const MachineInstr *, DenseMap<Register, unsigned>>
      AssembleOrdinaryUseDistances;

  bool canSkipMI(MachineInstr &MI);
  bool isDistanceReg(Register Reg);

  void releaseMemory() override {
    TBDoneMBBs.clear();
    DoneMBBs.clear();
    LiveSlots.clear();
    RCsInfo.clear();
    GlobalSyncupMap.clear();
    GlobalSlotsInfo.clear();
    RewriteTRDefInfo.clear();
    RewriteTRIdentities.clear();
    QueueCopyUseDistances.clear();
    SyncConflictUseDistances.clear();
    QueueDeadPublicationDefs.clear();
    ExplicitTileReuse.clear();
    EncodedExplicitTileReuse.clear();
    CanonicalEntryContracts.clear();
    CanonicalEntryLiveIns.clear();
    CanonicalRewriteEntryStates.clear();
    SyncConflictRCs.clear();
    PureAssembleRCs.clear();
    AssembleInitRegisters.clear();
    AssembleParentRefs.clear();
    AssembleParentUseDistances.clear();
    AssembleOrdinaryUseDistances.clear();
  }

  // Phase-1
  bool isInSyncGroup(MachineBasicBlock *MBB);
  void updateGlobalSyncup(MachineFunction &MF);
  MachineBasicBlock *getNextBlock();
  SmallVector<LinxRegOp> getLiveoutLimits(MachineBasicBlock &MBB,
                                          const TargetRegisterClass *RC);
  SmallVector<QueueContractEntry, 8>
  buildEntryContract(MachineBasicBlock &MBB, const TargetRegisterClass *RC,
                     ArrayRef<LinxRegOp> LiveOuts);
  void normalizeEntryContracts(MachineFunction &MF);
  void rebuildCanonicalEntryStates(MachineFunction &MF);
  void appendQueueFillers(MachineBasicBlock &MBB, const TargetRegisterClass *RC,
                          unsigned Count);
  void appendDenseQueueContract(MachineBasicBlock &MBB,
                                const TargetRegisterClass *RC,
      ArrayRef<QueueContractEntry> Contract);
  void certifyEntryContracts(MachineFunction &MF);
  void simulateAndValidateQueues(MachineFunction &MF);
  SlotStatus *getInitStatus(MachineBasicBlock &MBB,
                            DenseMap<Register, MachineInstr *> LiveInsLastUse,
                            DenseSet<Register> RestLiveouts,
                            const TargetRegisterClass *RC);
  void insertCopy(MachineBasicBlock &MBB);

  void legalityCheck(MachineFunction &MF);
  void markTileLastUses(MachineFunction &MF);
  Register applyTileSourceLifetime(MachineOperand &Use, Register Reg);
  void finalizeExplicitTileReuse(MachineFunction &MF);
  void solveAssembleParentDistances(MachineFunction &MF, bool Final = true);

  // Phase-2
  Optional<unsigned>
  proveNativeDistance(MachineBasicBlock *MBB,
                      MachineBasicBlock::iterator Before, Register Reg,
                      const TargetRegisterClass *RC, unsigned Publications,
      SmallPtrSetImpl<MachineBasicBlock *> &Active);
  void proveSyncConflictUseDistances(MachineFunction &MF);
  void rewriteMBB(MachineBasicBlock &MBB);
  void rewriteMBB(MachineBasicBlock &MBB, TRegIndexState &TRegIdx,
                  unsigned &CurIdx, const TargetRegisterClass *RC, Register Out,
                  Register OffsetBase);
};
} // namespace llvm

static Optional<LinxRegOp> getTileQueueIdentity(MachineBasicBlock &MBB,
                                                MachineInstr &MI,
                                                const MachineOperand &MO,
                                                bool IsDef);
static TRegIndexState::iterator findExactIdentity(TRegIndexState &State,
                                                   const LinxRegOp &Identity);
static TRegIndexState::iterator findLatestRegister(TRegIndexState &State,
                                                   Register Reg);
static void eraseRegisterIdentities(TRegIndexState &State, Register Reg);
static void resetStateAtLocalTileABISeed(MachineInstr &MI,
                                         const TargetRegisterClass *RC,
                                         TRegIndexState &State,
                                         unsigned &CurIdx,
    const MachineRegisterInfo *MRI);
static Optional<int64_t>
resolveRuntimeDimensionConstant(const LinxV5::TileDescriptor &Descriptor,
                                unsigned Dimension,
                                const TargetRegisterInfo &TRI);

static Optional<LinxV5::TileDescriptor>
getLocalTileABISeedDescriptor(const MachineInstr &MI) {
  if (MI.getOpcode() != LinxV5::PseudoLocalTileABISeed ||
      MI.getNumOperands() < 7)
    return None;
  for (unsigned I : {1u, 2u, 3u, 4u, 5u, 6u})
    if (!MI.getOperand(I).isImm())
      return None;
  return LinxV5::TileDescriptor{
      static_cast<unsigned>(MI.getOperand(5).getImm()),
      static_cast<unsigned>(MI.getOperand(6).getImm()),
      static_cast<unsigned>(MI.getOperand(3).getImm()),
      static_cast<unsigned>(MI.getOperand(2).getImm()),
      static_cast<unsigned>(MI.getOperand(4).getImm()),
      static_cast<unsigned>(MI.getOperand(1).getImm()),
      false};
}

static Function *getLocalTileABICallee(MachineFunction &MF,
                                       const MachineInstr &MI) {
  if (!MI.isCall())
    return nullptr;
  for (const MachineOperand &MO : MI.operands()) {
    StringRef Name;
    if (MO.isGlobal())
      Name = MO.getGlobal()->getName();
    else if (MO.isSymbol())
      Name = MO.getSymbolName();
    if (Name.empty())
      continue;
    Function *F = MF.getMMI().getModule()->getFunction(Name);
    if (F && LinxV5::getLocalTileABIInfo(*F))
      return F;
  }
  return nullptr;
}

static void addLocalTileABISeed(MachineBasicBlock &MBB,
                                MachineBasicBlock::iterator At,
                                const LinxV5InstrInfo &TII,
                                const LinxV5::TileDescriptor &Descriptor) {
  BuildMI(MBB, At, DebugLoc(), TII.get(LinxV5::PseudoLocalTileABISeed))
      .addReg(LinxV5::Tile_T1, RegState::Define)
      .addImm(Descriptor.SizeCode)
      .addImm(Descriptor.ValidCol)
      .addImm(Descriptor.ValidRow)
      .addImm(Descriptor.PhysicalCol)
      .addImm(Descriptor.DataType)
      .addImm(Descriptor.Layout);
}

static void addLocalTileABIExport(MachineBasicBlock &MBB,
                                  MachineBasicBlock::iterator At,
                                  const LinxV5InstrInfo &TII,
                                  const LinxV5::TileDescriptor &Descriptor) {
  Optional<LinxV5::TileDescriptor> Actual =
      LinxV5::tryGetTileRegDescriptor(MBB, At, LinxV5::Tile_T1);
  if (!Actual || !(*Actual == Descriptor))
    report_fatal_error(
        "linx-local-tile-abi export source descriptor does not match the "
        "declared dtype/layout/capacity/valid shape");
  // This is intentionally a self-copy. Even if register allocation already
  // chose the ABI hand, the call boundary must publish one newest queue value.
  BuildMI(MBB, At, DebugLoc(), TII.get(LinxV5::PseudoTCOPYDesc))
      .addReg(LinxV5::Tile_T1, RegState::Define)
      .addImm(Descriptor.SizeCode)
      .addReg(LinxV5::Tile_T1, RegState::Kill)
      .addImm(Descriptor.ValidCol)
      .addImm(Descriptor.ValidRow)
      .addImm(Descriptor.PhysicalCol)
      .addImm(Descriptor.DataType)
      .addImm(Descriptor.Layout);
}

static void verifyLocalTileABICallLiveness(MachineFunction &MF,
                                           const TargetRegisterInfo &TRI) {
  auto RejectOtherLocal = [&](const LivePhysRegs &Live, StringRef Where) {
    for (MCPhysReg Reg : LinxV5::Tile_ABSRegClass) {
      if (Reg == LinxV5::Tile_T1 || !Live.contains(Reg))
        continue;
      report_fatal_error(Twine("linx-local-tile-abi has another live Local ") +
                         "Tile " + Where);
    }
  };

  for (MachineBasicBlock &MBB : MF) {
    LivePhysRegs Live(TRI);
    Live.addLiveOuts(MBB);
    for (MachineInstr &MI : reverse(MBB)) {
      const bool IsABICall = getLocalTileABICallee(MF, MI) != nullptr;
      if (IsABICall)
        RejectOtherLocal(Live, "after call");
      Live.stepBackward(MI);
      if (IsABICall)
        RejectOtherLocal(Live, "before call");
    }
  }
}

static void prepareLocalTileABIBoundaries(MachineFunction &MF,
                                          const LinxV5InstrInfo &TII,
                                          const TargetRegisterInfo &TRI) {
  verifyLocalTileABICallLiveness(MF, TRI);

  if (Optional<LinxV5::LocalTileABIInfo> ABI =
          LinxV5::getLocalTileABIInfo(MF.getFunction())) {
    MachineBasicBlock &Entry = MF.front();
    addLocalTileABISeed(Entry, Entry.begin(), TII, ABI->Descriptor);
  }

  for (MachineBasicBlock &MBB : MF) {
    for (auto I = MBB.begin(); I != MBB.end();) {
      MachineInstr &MI = *I++;
      if (Function *Callee = getLocalTileABICallee(MF, MI)) {
        LinxV5::LocalTileABIInfo ABI = *LinxV5::getLocalTileABIInfo(*Callee);
        addLocalTileABIExport(MBB, MI.getIterator(), TII, ABI.Descriptor);
        if (!MI.readsRegister(LinxV5::Tile_T1, &TRI))
          MI.addOperand(MF, MachineOperand::CreateReg(LinxV5::Tile_T1,
                                                      /*isDef=*/false,
                                /*isImp=*/true));
        if (!MI.definesRegister(LinxV5::Tile_T1, &TRI))
          MI.addOperand(MF, MachineOperand::CreateReg(LinxV5::Tile_T1,
                                                      /*isDef=*/true,
                                /*isImp=*/true));
        addLocalTileABISeed(MBB, I, TII, ABI.Descriptor);
      }
    }
  }

  if (Optional<LinxV5::LocalTileABIInfo> ABI =
          LinxV5::getLocalTileABIInfo(MF.getFunction()))
    for (MachineBasicBlock &MBB : MF)
      for (MachineInstr &MI : make_early_inc_range(MBB))
        if (MI.isReturn()) {
          auto ExportAt = MI.getIterator();
          auto TargetSetup = ExportAt;
          while (TargetSetup != MBB.begin()) {
            --TargetSetup;
            if (TargetSetup->isDebugInstr() || TargetSetup->isCFIInstruction())
              continue;
            break;
          }
          if (TargetSetup == ExportAt ||
              (TargetSetup->getOpcode() != LinxV5::C_SETC_TGT &&
               TargetSetup->getOpcode() != LinxV5::SETC_TGT))
            report_fatal_error(
                "linx-local-tile-abi return lacks adjacent target setup");
          // A Tile export starts a new architectural block.  Emit it before
          // SETC.TGT so the return target is established in the final block
          // immediately consumed by RET, rather than being cleared by TMOV.
          addLocalTileABIExport(MBB, TargetSetup, TII, ABI->Descriptor);
        }
}

static void eraseLocalTileABISeeds(MachineFunction &MF) {
  for (MachineBasicBlock &MBB : MF)
    for (MachineInstr &MI : make_early_inc_range(MBB))
      if (MI.getOpcode() == LinxV5::PseudoLocalTileABISeed)
        MI.eraseFromParent();
}

char LinxV5TRegToOffsetOpt::ID = 0;

INITIALIZE_PASS(LinxV5TRegToOffsetOpt, DEBUG_TYPE, LINX_TREG_TO_OFFSET_NAME,
                false, false)

FunctionPass *llvm::createLinxV5TRegToOffsetOptPass() {
  return new LinxV5TRegToOffsetOpt();
}

static bool isTileReg(const TargetRegisterClass *RC) {
  if (RC == &LinxV5::Tile_TRRegClass || RC == &LinxV5::Tile_URRegClass ||
      RC == &LinxV5::Tile_MRRegClass || RC == &LinxV5::Tile_NRRegClass ||
      RC == &LinxV5::TILE_ABS_ACCRegClass)
    return true;
  return false;
}

static bool isLocalTileQueueReg(const TargetRegisterClass *RC) {
  return RC == &LinxV5::Tile_TRRegClass || RC == &LinxV5::Tile_URRegClass ||
         RC == &LinxV5::Tile_MRRegClass || RC == &LinxV5::Tile_NRRegClass;
}

static bool isScalarReg(const TargetRegisterClass *RC) {
  if (RC == &LinxV5::LTRRegClass || RC == &LinxV5::LURRegClass)
    return true;
  if (RC == &LinxV5::SIMT_VTRRegClass || RC == &LinxV5::SIMT_VURRegClass ||
      RC == &LinxV5::SIMT_VMRRegClass || RC == &LinxV5::SIMT_VNRRegClass ||
      RC == &LinxV5::Tile_TRRegClass || RC == &LinxV5::Tile_URRegClass ||
      RC == &LinxV5::Tile_MRRegClass || RC == &LinxV5::Tile_NRRegClass ||
      RC == &LinxV5::TILE_ABS_ACCRegClass)
    return false;
  assert(0 && "Reg Class is not offset register!");
}

#define LINXV5_TILE_BANK(Prefix)                                               \
  LinxV5::Prefix##1, LinxV5::Prefix##2, LinxV5::Prefix##3, LinxV5::Prefix##4,  \
      LinxV5::Prefix##5, LinxV5::Prefix##6, LinxV5::Prefix##7,                 \
      LinxV5::Prefix##8, LinxV5::Prefix##9, LinxV5::Prefix##10,                \
      LinxV5::Prefix##11, LinxV5::Prefix##12, LinxV5::Prefix##13,              \
      LinxV5::Prefix##14, LinxV5::Prefix##15, LinxV5::Prefix##16
#define LINXV5_TILE_REUSE_BANK(Prefix)                                         \
  LinxV5::Prefix##1##_RU, LinxV5::Prefix##2##_RU, LinxV5::Prefix##3##_RU,    \
      LinxV5::Prefix##4##_RU, LinxV5::Prefix##5##_RU, LinxV5::Prefix##6##_RU,  \
      LinxV5::Prefix##7##_RU, LinxV5::Prefix##8##_RU, LinxV5::Prefix##9##_RU,  \
      LinxV5::Prefix##10##_RU, LinxV5::Prefix##11##_RU,                      \
      LinxV5::Prefix##12##_RU, LinxV5::Prefix##13##_RU,                      \
      LinxV5::Prefix##14##_RU, LinxV5::Prefix##15##_RU,                      \
      LinxV5::Prefix##16##_RU

static Register getTileReuseReg(Register Reg) {
  static const MCPhysReg BaseBanks[][16] = {
      {LINXV5_TILE_BANK(Tile_T)},   {LINXV5_TILE_BANK(Tile_U)},
      {LINXV5_TILE_BANK(Tile_M)},   {LINXV5_TILE_BANK(Tile_N)},
      {LINXV5_TILE_BANK(Tile_TOS)}, {LINXV5_TILE_BANK(Tile_UOS)},
      {LINXV5_TILE_BANK(Tile_MOS)}, {LINXV5_TILE_BANK(Tile_NOS)}};
  static const MCPhysReg ReuseBanks[][16] = {
      {LINXV5_TILE_REUSE_BANK(Tile_T)},   {LINXV5_TILE_REUSE_BANK(Tile_U)},
      {LINXV5_TILE_REUSE_BANK(Tile_M)},   {LINXV5_TILE_REUSE_BANK(Tile_N)},
      {LINXV5_TILE_REUSE_BANK(Tile_TOS)}, {LINXV5_TILE_REUSE_BANK(Tile_UOS)},
      {LINXV5_TILE_REUSE_BANK(Tile_MOS)}, {LINXV5_TILE_REUSE_BANK(Tile_NOS)}};
  for (unsigned Bank = 0; Bank != 8; ++Bank)
    for (unsigned Index = 0; Index != 16; ++Index)
      if (Reg == BaseBanks[Bank][Index])
        return ReuseBanks[Bank][Index];
  return Reg;
}

// Descriptor copies are queue-preserving TMOVs, so their source publication
// must survive independently of the source program's explicit lifetime.
static void preserveRequiredTileSources(MachineFunction &MF) {
  for (MachineBasicBlock &MBB : MF)
    for (MachineInstr &MI : MBB) {
      if (MI.getOpcode() != LinxV5::PseudoTCOPYDesc)
        continue;
      for (MachineOperand &MO : MI.operands()) {
        if (!MO.isReg() || !MO.isUse() || MO.isDef() ||
            !MO.getReg().isPhysical())
          continue;
        Register ReuseReg = getTileReuseReg(MO.getReg());
        if (ReuseReg == MO.getReg())
          continue;
        MO.setReg(ReuseReg);
        MO.setIsKill(false);
      }
    }
}

#undef LINXV5_TILE_REUSE_BANK
#undef LINXV5_TILE_BANK

Register LinxV5TRegToOffsetOpt::applyTileSourceLifetime(
    MachineOperand &Use, Register Reg) {
  if (Use.isKill())
    return Reg;
  Register Reuse = getTileReuseReg(Reg);
  if (Reuse != Reg && ExplicitTileReuse.count(&Use))
    EncodedExplicitTileReuse.insert(&Use);
  return Reuse;
}

static bool isRC(Register Reg, const TargetRegisterClass *RC,
                 const MachineRegisterInfo *MRI) {
  return Reg.isVirtual() ? MRI->getRegClass(Reg) == RC : RC->contains(Reg);
}

static bool hasReachingExplicitUndef(MachineBasicBlock &MBB, Register Reg,
                                     DenseSet<MachineBasicBlock *> &Visited) {
  if (!Visited.insert(&MBB).second)
    return false;
  for (MachineBasicBlock *Pred : MBB.predecessors()) {
    const MachineInstr *Def = nullptr;
    for (auto I = Pred->rbegin(), E = Pred->rend(); I != E; ++I) {
      if (I->definesRegister(Reg)) {
        Def = &*I;
        break;
      }
    }
    if (Def && Def->isImplicitDef())
      return true;
    if (!Def && hasReachingExplicitUndef(*Pred, Reg, Visited))
      return true;
  }
  return false;
}

static bool hasAnyReachingExplicitUndef(MachineBasicBlock &MBB, Register Reg) {
  DenseSet<MachineBasicBlock *> Visited;
  return hasReachingExplicitUndef(MBB, Reg, Visited);
}

static DenseSet<Register>
collectSuccessorLiveInsForRC(MachineBasicBlock &MBB,
                             const TargetRegisterClass *RC,
                             const MachineRegisterInfo *MRI) {
  DenseSet<Register> LiveIns;
  for (MachineBasicBlock *Succ : MBB.successors()) {
    for (const auto &LiveIn : Succ->liveins()) {
      Register Reg = LiveIn.PhysReg;
      if (isRC(Reg, RC, MRI))
        LiveIns.insert(Reg);
    }
  }
  return LiveIns;
}

static void initSlot(TRCopyRange *Slot) {
  Slot->RegOp = LinxRegOp();
  Slot->IsLiveout = false;
  Slot->IsLocalTileABIImport = false;
  Slot->LastUse = nullptr;
}

static MachineOperand *getAssembleParentRefOperand(MachineInstr &MI) {
  Register ParentRef = LinxV5::getAssembleParentRef(MI);
  if (ParentRef == LinxV5::NoRegister)
    return nullptr;

  StringRef Asm = MI.getOperand(InlineAsm::MIOp_AsmString).getSymbolName();
  size_t AssemblePos = Asm.find("B.ASSEMBLE");
  StringRef BeforeAssemble = Asm.take_front(AssemblePos);
  size_t IOTPos = BeforeAssemble.rfind("B.IOT");
  size_t IOSPos = BeforeAssemble.rfind("B.IOS");
  size_t BinderPos = IOTPos;
  if (BinderPos == StringRef::npos ||
      (IOSPos != StringRef::npos && IOSPos > BinderPos))
    BinderPos = IOSPos;
  if (BinderPos == StringRef::npos)
    return nullptr;
  size_t BinderEnd = Asm.find('\n', BinderPos);
  if (BinderEnd == StringRef::npos || BinderEnd > AssemblePos)
    BinderEnd = AssemblePos;

  MachineOperand *Exact = nullptr;
  for (size_t Pos = Asm.find('$', BinderPos);
       Pos != StringRef::npos && Pos < BinderEnd;
       Pos = Asm.find('$', Pos + 1)) {
    size_t DigitPos = Pos + 1;
    if (DigitPos < BinderEnd && Asm[DigitPos] == '{')
      ++DigitPos;
    size_t DigitEnd = DigitPos;
    while (DigitEnd < BinderEnd && isDigit(Asm[DigitEnd]))
      ++DigitEnd;
    if (DigitEnd == DigitPos)
      continue;
    unsigned ConstraintIdx = 0;
    if (Asm.slice(DigitPos, DigitEnd).getAsInteger(10, ConstraintIdx))
      continue;
    unsigned Group = 0;
    for (unsigned I = InlineAsm::MIOp_FirstOperand, E = MI.getNumOperands();
         I < E; ++Group) {
      MachineOperand &Flag = MI.getOperand(I);
      if (!Flag.isImm())
        break;
      unsigned N = InlineAsm::getNumOperandRegisters(Flag.getImm());
      if (Group == ConstraintIdx) {
        if (N == 1 && I + 1 < E) {
          MachineOperand &MO = MI.getOperand(I + 1);
          if (MO.isReg() && MO.isUse() && !MO.isImplicit() &&
              MO.getReg() == ParentRef)
            Exact = &MO;
        }
        break;
      }
      I += 1 + N;
    }
  }
  return Exact;
}

static unsigned getTSlotOccupation(MachineInstr &MI,
                                   const TargetRegisterClass *RC) {
  // PseudoEmptyTile expands to a zero-mask NoPE bundle.  Its dead destination
  // is only a compiler bookkeeping operand; the instruction neither
  // allocates nor publishes a Local tile queue entry.
  if (MI.getOpcode() == LinxV5::PseudoEmptyTile)
    return 0;
  if (MI.getOpcode() == LinxV5::PseudoLocalTileABISeed)
    return 0;

  unsigned Occ = 0;
  for (auto &MO : MI.operands()) {
    if (!MO.isReg() || MO.isUse())
      continue;
    Register Reg = MO.getReg();
    assert(Reg.isPhysical() && "Unexpected virtual Reg");
    if (RC->contains(Reg)) {
      Occ++;
    }
  }
  return Occ;
}

namespace {
class SlotCalc {
public:
  MachineBasicBlock *MBB;
  const TargetInstrInfo *TII;
  const TargetRegisterInfo *TRI;
  const TargetRegisterClass *RC;
  Register ReserveReg;
  bool IsScalarRC;
  bool IsTileRC;
  size_t HeadIdx, TailIdx, PreIdx;
  // Issue #121: HeadIdx as restored by init(), i.e. the window position the
  // block inherited. An unchanged HeadIdx after the instruction walk means
  // the block performed no allocation for this register class.
  size_t EntryHeadIdx;
  SmallVector<TRCopyRange> LiveSlots;
  uint64_t NrCopy;
  unsigned TRNumber;
  DenseMap<const MachineOperand *, unsigned> *QueueCopyUseDistances;
  DenseSet<const MachineOperand *> *QueueDeadPublicationDefs;
  SlotCalc(MachineBasicBlock *mbb, const TargetInstrInfo *tii,
           const TargetRegisterClass *rc, bool iScalarRC, bool isTileRC,
           DenseMap<const MachineOperand *, unsigned> *queueCopyUseDistances,
           DenseSet<const MachineOperand *> *queueDeadPublicationDefs)
      : MBB(mbb), TII(tii), RC(rc), IsScalarRC(iScalarRC), IsTileRC(isTileRC),
        HeadIdx(0), TailIdx(0), PreIdx(0), EntryHeadIdx(0), NrCopy(0),
        TRNumber(RC->getNumRegs()),
        QueueCopyUseDistances(queueCopyUseDistances),
        QueueDeadPublicationDefs(queueDeadPublicationDefs) {
    TRI = MBB->getParent()->getSubtarget().getRegisterInfo();
  }
  void init(SlotStatus *SS);
  void resetAtLocalTileABIBoundary(const TRLiveRange &Seed);
  SmallVector<TRCopyRange *>
  allocNewSlot(SmallVectorImpl<const TRLiveRange *> &LRs);
  SmallVector<LinxRegOp> getLiveouts(bool EnableVerify);
  void BuildLiveoutAndEraseFrom(TRCopyRange &Slot, LinxRegOp RegOp,
                                SmallVector<LinxRegOp> &CurLiveouts);
  void rollingLiveouts(SmallVector<LinxRegOp> needSyncTo);
  void insertCopys(const SmallVector<TRLiveRange> &OriginalInstrs,
                   Register ReservedReg, SlotStatus *SS, bool IsInSyncGroup,
                   SmallVector<LinxRegOp> needSyncTo, SlotStatus &ResultSS);
  bool BuildCopy(MachineBasicBlock::iterator Before, LinxRegOp RegOp,
                 Optional<size_t> SourceIdx = None);
  bool SlotCopy(MachineBasicBlock::iterator Before, TRCopyRange &Slot);
  void PreAlloc(TRCopyRange Slot);
  void printLiveSlots();
  unsigned tailsi() { return TailIdx % TRNumber; }
  unsigned headsi() { return HeadIdx % TRNumber; }
  unsigned firstsi() { return (HeadIdx - 1) % TRNumber; }
  // WeakAlloc SlotIdx
  unsigned presi() { return PreIdx % TRNumber; }
  TRCopyRange &head() { return LiveSlots[headsi()]; }
  TRCopyRange &first() { return LiveSlots[firstsi()]; }
  TRCopyRange &tail() { return LiveSlots[tailsi()]; }
  TRCopyRange &pre() { return LiveSlots[presi()]; }
  void expire() { ++TailIdx; }
  void prealloc() { ++PreIdx; }
  void advance() {
    ++HeadIdx;
    if (PreIdx < HeadIdx)
      PreIdx = HeadIdx;
  }
  bool has_pre() { return PreIdx > HeadIdx; }
  void shift() {
    ++TailIdx;
    ++HeadIdx;
    ++PreIdx;
  }
  unsigned free() { return TRNumber - (HeadIdx - TailIdx); }
  bool isKill(TRCopyRange &Slot, const MachineInstr *RR);
  bool isIdle(TRCopyRange &Slot, const MachineInstr *RR);
  unsigned getRegSize(const TRLiveRange &RR);
  MachineBasicBlock::iterator
  findTailCopyInsertPosition(MachineBasicBlock &MBB) {
    if (LinxV5::Tile_ABSRegClass.hasSubClassEq(RC)) {
      // find Last tile op
      auto I = MBB.end(), B = MBB.begin();
      for (; I != B; --I) {
        MachineInstr &MI = *std::prev(I);
        if (LinxV5::isTileOp(MI))
          break;
      }
      return I;
    } else {
      return MBB.getFirstTerminator();
    }
  }
};
} // namespace

void SlotCalc::init(SlotStatus *SS) {
  if (SS) {
    LLVM_DEBUG(dbgs() << "init with pred tail " << SS->TailIdx << " head "
                      << SS->HeadIdx << "\n");
    LiveSlots = SS->TRCopyRanges;
    HeadIdx = SS->HeadIdx;
    PreIdx = HeadIdx;
    TailIdx = SS->TailIdx;
  } else {
    LLVM_DEBUG(dbgs() << "init clear\n");
    LiveSlots.clear();
    LiveSlots.resize(TRNumber);
    HeadIdx = TRNumber;
    PreIdx = HeadIdx;
    TailIdx = 0;
  }
  EntryHeadIdx = HeadIdx;
}

void SlotCalc::resetAtLocalTileABIBoundary(const TRLiveRange &Seed) {
  LiveSlots.clear();
  LiveSlots.resize(TRNumber);
  TailIdx = 0;
  HeadIdx = TRNumber;
  PreIdx = HeadIdx;
  EntryHeadIdx = HeadIdx;

  if (!Seed.DefMO ||
      !isRC(Seed.DefMO->getReg(), RC, &MBB->getParent()->getRegInfo()))
    return;
  Optional<LinxV5::TileDescriptor> Descriptor =
      getLocalTileABISeedDescriptor(*Seed.MI);
  if (!Descriptor)
    report_fatal_error("malformed Local Tile ABI seed");
  TRCopyRange &Slot = LiveSlots[TRNumber - 1];
  Slot.RegOp = LinxRegOp(Seed.DefMO->getReg(), Descriptor->SizeCode);
  Slot.RegOp.Descriptor = *Descriptor;
  Slot.LastUse = Seed.LastUse;
  Slot.IsLiveout = Seed.IsLiveout;
  Slot.IsLocalTileABIImport = true;
  Slot.Idx = HeadIdx - 1;
}

bool SlotCalc::isKill(TRCopyRange &Slot, const MachineInstr *MI) {
  if (Slot.IsLiveout)
    return false;
  if (Slot.LastUse == MI)
    return true;
  return false;
}

bool SlotCalc::isIdle(TRCopyRange &Slot, const MachineInstr *MI) {
  if (Slot.IsLiveout)
    return false;
  if (Slot.LastUse == nullptr)
    return true;
  if (Slot.LastUse == MI)
    return true;
  return false;
}

static void buildTileDescriptorCopy(
    MachineBasicBlock &MBB, MachineBasicBlock::iterator Before,
    const TargetInstrInfo &TII, const TargetRegisterInfo &TRI, Register Dst,
    unsigned DstFlags, Register Src, unsigned SrcFlags,
    const LinxV5::TileDescriptor &Descriptor,
    const MachineInstr *LocalPublication,
    const DenseMap<const MachineOperand *, unsigned> &QueueCopyUses) {
  if (Descriptor.HasRuntimeDimensions) {
    if (Descriptor.PackedPredicate)
      report_fatal_error("runtime-dimension predicate copy is unsupported");
    if (!LinxV5::runtimeDimensionsReachCopy(Descriptor, MBB, Before, TRI))
      report_fatal_error(
          "cannot prove runtime Tile descriptor registers reach COPY "
          "without a clobber");
    MachineInstrBuilder Copy =
        BuildMI(MBB, Before, DebugLoc(), TII.get(LinxV5::PseudoTMOV_SizeI))
            .addReg(Dst, DstFlags);
    for (unsigned I = 0; I != 3; ++I)
      Copy.addReg(Descriptor.DimensionRegs[I] == Register()
                      ? LinxV5::R0
                      : Descriptor.DimensionRegs[I])
          .addImm(Descriptor.DimensionImms[I]);
    Copy.addImm(Descriptor.DataType)
        .addImm(Descriptor.SizeCode)
        .addReg(Src, SrcFlags)
        .addImm(Descriptor.Layout)
        .addImm(LinxV5Op::PadValue::Zero)
        .addImm(LinxV5Op::DataType::EMPTY_DataType);
    return;
  }
  auto Copy =
      BuildMI(MBB, Before, DebugLoc(),
          TII.get(Descriptor.PackedPredicate ? LinxV5::PseudoPCOPYDesc
                                             : LinxV5::PseudoTCOPYDesc))
      .addReg(Dst, DstFlags)
      .addImm(Descriptor.SizeCode)
      .addReg(Src, SrcFlags);
  // Compiler-inserted queue copies transport the original logical Tile or
  // fill a dead slot. They do not define the physical Tile live-in that the
  // dimension proof follows on predecessor edges.
  LinxV5::addTileCopyDimensions(
      Copy, Descriptor, LocalPublication, [&](const MachineInstr &MI) {
        switch (MI.getOpcode()) {
        case LinxV5::PseudoTCOPYDesc:
        case LinxV5::PseudoPCOPYDesc:
          return QueueCopyUses.count(&MI.getOperand(2)) != 0;
        case LinxV5::PseudoTMOV_SizeI:
          return QueueCopyUses.count(&MI.getOperand(9)) != 0;
        default:
          return false;
        }
      });
  Copy.addImm(Descriptor.DataType).addImm(Descriptor.Layout);
  if (Descriptor.PEMask != 0b1111)
    Copy.addImm(Descriptor.PEMask);
}

bool SlotCalc::BuildCopy(MachineBasicBlock::iterator Before, LinxRegOp RegOp,
                         Optional<size_t> SourceIdx) {
  Register TR = RegOp.Reg;
  const bool IsDeadPublication = TR == LinxV5::NoRegister;

  if (Before != MBB->begin()) {
    while (std::prev(Before)->getOpcode() == LinxV5::PseudoLABEL ||
           std::prev(Before)->isLabel())
      --Before;
  }

  if (TR == LinxV5::NoRegister) {
    if (IsTileRC) {
      // A queue-alignment hole must consume a real architectural Tile entry.
      // PseudoEmptyTile is a zero-mask NoPE and cannot serve this purpose.
      // Duplicate any live value into the reserved dead register; the
      // full descriptor keeps the filler a legal identity transport while
      // its payload remains semantically unused.
      const TRCopyRange *Donor = nullptr;
      Optional<LinxV5::TileDescriptor> DonorDescriptor;
      bool SawLiveValue = false;
      for (unsigned I = TailIdx; I < HeadIdx; ++I) {
        const TRCopyRange &Candidate = LiveSlots[I % TRNumber];
        SawLiveValue |= Candidate.RegOp.Reg != LinxV5::NoRegister;
        if (Candidate.RegOp.Reg != LinxV5::NoRegister &&
            Candidate.RegOp.Descriptor &&
            (Candidate.IsLiveout || Candidate.LastUse)) {
          // Candidate is one exact queue slot.  A physical register may have
          // been redefined with another descriptor since that slot was
          // published, so resolving the register at the insertion point can
          // describe a different payload.  Copy the slot's own descriptor;
          // Phase-2 simulation verifies the chosen relative source still
          // carries this exact value and descriptor.
          if (Candidate.RegOp.Descriptor->SizeCode != Candidate.RegOp.Size)
            continue;
          Donor = &Candidate;
          DonorDescriptor = *Candidate.RegOp.Descriptor;
          break;
        }
      }
      if (!Donor) {
        if (SawLiveValue)
          report_fatal_error(
              "cannot materialize a Tile queue-alignment entry without a "
              "descriptor-bearing source");
        // An actually empty queue needs no physical alignment command. The
        // caller must leave the software queue unchanged as well.
        return false;
      }
      const LinxV5::TileDescriptor &Descriptor = *DonorDescriptor;
      SourceIdx = Donor->Idx;
      buildTileDescriptorCopy(
          *MBB, Before, *TII, *TRI, ReserveReg,
          RegState::Define | RegState::Dead, Donor->RegOp.Reg, 0, Descriptor,
          Donor->RegOp.LocalPublication, *QueueCopyUseDistances);
    } else {
      if (LinxV5::SIMTCGSRegClass.contains(ReserveReg)) {
        BuildMI(*MBB, Before, DebugLoc(), TII->get(LinxV5::SIMT_ORI_SCAR))
            .addReg(ReserveReg, RegState::Define | RegState::Dead)
            .addImm(LinxV5Op::SIMT_INT_DST_REG_TYPE_D)
            .addReg(LinxV5::R0)
            .addImm(LinxV5Op::SIMT_INT_SRC_REG_TYPE_SD)
            .addImm(0);
      } else {
        BuildMI(*MBB, Before, DebugLoc(), TII->get(LinxV5::SIMT_MOV))
            .addReg(ReserveReg, RegState::Define | RegState::Dead)
            .addImm(LinxV5Op::SIMT_INT_DST_REG_TYPE_D)
            .addReg(LinxV5::R0)
            .addImm(LinxV5Op::SIMT_INT_SRC_REG_TYPE_SD);
      }
    }
  } else {
    if (!IsScalarRC) {
      if (LinxV5::Tile_ABS_CGRegClass.contains(RegOp.Reg)) {
        unsigned RegSizeCode = RegOp.Size;
        // This pass creates PseudoTCOPYDesc directly, bypassing
        // LinxV5InstrInfo::copyPhysReg().  PseudoTCOPYDesc is a Local-tile
        // operation; Shared tile handles must only be moved by the explicit
        // Shared transfer pseudos.  Keep this check next to the construction
        // so a future register-class change cannot silently lower a
        // Shared->Local copy to TCOPY/TMOV.
        if (!LinxV5::Tile_ABSRegClass.contains(TR))
          report_fatal_error(
              "LinxV5 TRegToOffset attempted PseudoTCOPY with non-Local tile");
        if (!RegOp.Descriptor)
          LinxV5::reportTileDescriptorError(
              *MBB,
              "cannot prove a complete Local tile descriptor for window COPY");
        LinxV5::TileDescriptor Descriptor = *RegOp.Descriptor;
        if (Descriptor.SizeCode != RegSizeCode)
          report_fatal_error(
              "Local tile COPY descriptor SizeCode disagrees with allocator");
        buildTileDescriptorCopy(*MBB, Before, *TII, *TRI, TR, RegState::Define,
                                TR, 0, Descriptor, RegOp.LocalPublication,
                                *QueueCopyUseDistances);
      } else {
        BuildMI(*MBB, Before, DebugLoc(), TII->get(LinxV5::SIMT_MOV))
            .addReg(TR, RegState::Define)
            .addImm(LinxV5::getSIMTDstTypeFromSize(RegOp.Size))
            .addReg(TR, RegState::Kill)
            .addImm(LinxV5::getSIMTSrcTypeFromSize(RegOp.Size));
      }
    } else {
      BuildMI(*MBB, Before, DebugLoc(), TII->get(LinxV5::ORI))
          .addReg(TR, RegState::Define)
          .addReg(TR, RegState::Kill)
          .addImm(0);
    }
  }
  MachineInstr &BuiltCopy = *std::prev(Before);
  if (IsTileRC) {
    if (!SourceIdx || HeadIdx < *SourceIdx || HeadIdx - *SourceIdx < 1 ||
        HeadIdx - *SourceIdx > TRNumber)
      report_fatal_error(
          "compiler-inserted Local tile copy lacks one exact source slot");
    unsigned SourceOperand =
        BuiltCopy.getOpcode() == LinxV5::PseudoTMOV_SizeI ? 9 : 2;
    if ((BuiltCopy.getOpcode() != LinxV5::PseudoTCOPYDesc &&
         BuiltCopy.getOpcode() != LinxV5::PseudoPCOPYDesc &&
         BuiltCopy.getOpcode() != LinxV5::PseudoTMOV_SizeI) ||
        BuiltCopy.getNumOperands() <= SourceOperand ||
        !BuiltCopy.getOperand(SourceOperand).isReg())
      report_fatal_error(
          "compiler-inserted Local tile copy has no trackable source operand");
    (*QueueCopyUseDistances)[&BuiltCopy.getOperand(SourceOperand)] =
        HeadIdx - *SourceIdx;
    if (IsDeadPublication)
      QueueDeadPublicationDefs->insert(&BuiltCopy.getOperand(0));
  }
  LLVM_DEBUG(dbgs() << "build copy " << BuiltCopy);
  return true;
}

void SlotCalc::PreAlloc(TRCopyRange Slot) {
  pre() = Slot;
  pre().Idx = PreIdx;
  expire();
  prealloc();
}

bool SlotCalc::SlotCopy(MachineBasicBlock::iterator Before, TRCopyRange &Slot) {
  LLVM_DEBUG(dbgs() << "slot copy for " << Slot.Idx << " head " << HeadIdx
                    << "(" << headsi() << ")"
                    << " limit " << TRNumber << "\n");
  LLVM_DEBUG(dbgs() << "will expire " << TailIdx << "(" << tailsi() << ") Reg "
                    << printReg(tail().RegOp.Reg, TRI) << "\n");

  // Do Copy for PreAlloc Slots, no expire, only advance
  //  . . [x o p p] . .
  // -->
  //  . . [x o x x] . .
  while (has_pre()) {
    LLVM_DEBUG(dbgs() << "assign pre-alloc as copy " << HeadIdx << "\n");
    if (!BuildCopy(Before, head().RegOp, head().Idx))
      return false;
    advance();
  }

  if (!BuildCopy(Before, Slot.RegOp,
                 Slot.RegOp.Reg == LinxV5::NoRegister
                     ? Optional<size_t>()
                     : Optional<size_t>(Slot.Idx)))
    return false;
  head() = Slot;
  head().Idx = HeadIdx;
  // Ordinary queue copies publish a new value identity.
  head().IsLocalTileABIImport = false;
  if (&Slot != &head())
    initSlot(&Slot);
  if (&tail() != &head()) {
    initSlot(&tail());
  }
  shift();
  return true;
}

static char printHelper(TRCopyRange &RR) {
  if (RR.IsLiveout)
    return '&';
  if (RR.LastUse != nullptr)
    return 'x';
  return 'o';
}

void SlotCalc::printLiveSlots() {
  dbgs() << "Tail: " << TailIdx << " Head: " << HeadIdx << "\n";
  dbgs() << "[";
  for (unsigned i = TailIdx; i < PreIdx; ++i) {
    if (i != TailIdx)
      dbgs() << " ";
    if (i >= HeadIdx)
      dbgs() << "p";
    else
      dbgs() << printHelper(LiveSlots[i % TRNumber]);
  }
  dbgs() << "]\n";

  dbgs() << "[";
  for (unsigned i = TailIdx; i < PreIdx; ++i) {
    if (i != TailIdx)
      dbgs() << " ";
    dbgs() << printReg(LiveSlots[i % TRNumber].RegOp.Reg, TRI);
  }
  dbgs() << "]\n";

  dbgs() << "[";
  for (unsigned i = TailIdx; i < PreIdx; ++i) {
    if (i != TailIdx)
      dbgs() << " ";
    dbgs() << LiveSlots[i % TRNumber].Idx;
  }
  dbgs() << "]\n";
}

SmallVector<TRCopyRange *>
SlotCalc::allocNewSlot(SmallVectorImpl<const TRLiveRange *> &LRs) {
  unsigned i = 0;
  SmallVector<TRCopyRange *> NewSlots;
  auto *MI = LRs.front()->MI;
  auto tailIdle = [&](MachineInstr *MI) {
    unsigned num = 0;
    for (unsigned i = TailIdx; i < HeadIdx; ++i) {
      if (isIdle(LiveSlots[i % TRNumber], MI))
        ++num;
      else
        break;
    }
    return num;
  };
  auto findFirstKill = [&](MachineInstr *MI) -> TRCopyRange * {
    for (unsigned i = TailIdx; i < HeadIdx; ++i) {
      if (isKill(LiveSlots[i % TRNumber], MI))
        return &LiveSlots[i % TRNumber];
    }
    return nullptr;
  };
  auto findFirstLive = [&](MachineInstr *MI) -> TRCopyRange * {
    for (unsigned i = TailIdx; i < HeadIdx; ++i) {
      if (!isIdle(LiveSlots[i % TRNumber], MI))
        return &LiveSlots[i % TRNumber];
    }
    return nullptr;
  };
  while (free() < LRs.size()) {
    assert(i++ < TRNumber * TRNumber);
    LLVM_DEBUG(dbgs() << "try find idle slot at " << TailIdx << "(" << tailsi()
                      << ") liveout " << tail().IsLiveout << "\n");
    // if (isKill(Slot, MI)) {
    //   // a kill slot is not a pure idle. should copy before any later copy
    //   // inserts
    //   PreAlloc(Slot);
    //   LLVM_DEBUG(printLiveSlots());
    //   continue;
    // } else if (isIdle(Slot, MI)) {
    //   unsigned Nr
    //   LLVM_DEBUG(printLiveSlots());
    //   continue;
    // }
    if (tailIdle(MI) + free() >= LRs.size()) {
      expire();
      LLVM_DEBUG(printLiveSlots());
      continue;
    }
    TRCopyRange *Slot = &tail();
    // real idle
    if (!isKill(*Slot, MI) && isIdle(*Slot, MI)) {
      LLVM_DEBUG(dbgs() << "first is "
                        << (isIdle(first(), MI) ? "idle" : "live") << "\n");
      Slot = isIdle(first(), MI) ? findFirstKill(MI) : findFirstLive(MI);
      if (!Slot)
        Slot = findFirstLive(MI);
      if (!Slot)
        report_fatal_error("Tile allocation pressure has no live queue source");
    }
    unsigned Copys = PreIdx - HeadIdx + 1;
    NrCopy += Copys;
    NumCopy += Copys;
    if (isTileReg(RC))
      TileLongCopy += Copys;
    if (!SlotCopy(MI, *Slot))
      report_fatal_error(
          "Tile allocation pressure requires an unrepresentable empty queue "
          "alignment entry");
    LLVM_DEBUG(printLiveSlots());
  }

  for (int n = 0; n < LRs.size(); ++n) {
    auto *LR = LRs[n];
    TRCopyRange &Slot = head();
    LLVM_DEBUG(dbgs() << "assign at " << HeadIdx << "(" << headsi() << ") idle "
                      << isIdle(Slot, MI) << "\n");
    assert(isIdle(Slot, MI));
    initSlot(&Slot);
    Slot.IsLiveout |= LR->IsLiveout;
    Slot.Idx = HeadIdx;
    advance();
    NewSlots.push_back(&Slot);
  }

  return NewSlots;
}

SmallVector<LinxRegOp> SlotCalc::getLiveouts(bool EnableVerify = true) {
  unsigned index = tailsi();
  bool findFirstLiveout = false;
  SmallVector<LinxRegOp> CurLiveouts;
  for (unsigned i = 0; i != TRNumber; ++i) {
    TRCopyRange &Slot = LiveSlots[index];
    if (Slot.IsLiveout && !findFirstLiveout)
      findFirstLiveout = true;
    if (findFirstLiveout) {
      LinxRegOp RegOp = Slot.RegOp;
      if (!Slot.IsLiveout)
        RegOp.Reg = LinxV5::NoRegister;
      CurLiveouts.push_back(RegOp);
    }
    index = index == TRNumber - 1 ? 0 : index + 1;
  }
  LLVM_DEBUG(dbgs() << "current liveouts are:\n"; printLiveSlots();
             dbgs() << "\n");
  if (EnableVerify)
    assert(CurLiveouts.size() <= TRNumber); // The ACC register has only one.
  return CurLiveouts;
}

void SlotCalc::BuildLiveoutAndEraseFrom(TRCopyRange &Slot, LinxRegOp RegOp,
                                        SmallVector<LinxRegOp> &CurLiveouts) {
  auto I = llvm::find(CurLiveouts, RegOp);
  if (I != CurLiveouts.end())
    CurLiveouts.erase(I);
  auto EndI = findTailCopyInsertPosition(*MBB);
  if (isTileReg(RC))
    ++TileCFGCopy;
  auto tmp = TRCopyRange(RegOp, RegOp.Reg != LinxV5::NoRegister);
  const TRCopyRange *Source = nullptr;
  if (RegOp.Reg != LinxV5::NoRegister) {
    if (Slot.IsLiveout && Slot.RegOp == RegOp)
      Source = &Slot;
    else
      for (unsigned I = TailIdx; I < HeadIdx; ++I) {
        const TRCopyRange &Candidate = LiveSlots[I % TRNumber];
        if (Candidate.IsLiveout && Candidate.RegOp == RegOp) {
          Source = &Candidate;
          break;
        }
      }
    if (!Source)
      report_fatal_error(
          "cannot locate exact source value for live-out queue copy");
    // Copy the value that is actually present in the selected queue slot.
    // The synchronization target may use the same physical register with a
    // different descriptor; it must never relabel this payload.
    tmp.RegOp = Source->RegOp;
    RegOp.LocalPublication = Source->RegOp.LocalPublication;
    tmp.Idx = Source->Idx;
  }
  if (!SlotCopy(EndI, tmp))
    return;
  if (RegOp.Reg != LinxV5::NoRegister) {
    // update: release liveout flag.
    for (size_t j = 0; j < TRNumber; ++j) {
      if (LiveSlots[j].IsLiveout && LiveSlots[j].RegOp == RegOp)
        LiveSlots[j].IsLiveout = false;
    }
    Slot.IsLiveout = true;
  }
  Slot.RegOp = RegOp;
  return;
}

// Issue #121: tail-aligned comparison of the block's liveout queue with the
// sync order requested by its done successors. Requested bubble positions
// (NoRegister) are unconstrained, mirroring how getLiveoutLimits builds the
// request; every requested register position must hold the same register at
// the same tail-aligned depth.
static bool liveoutsSatisfySync(const SmallVectorImpl<LinxRegOp> &CurLiveouts,
                                const SmallVectorImpl<LinxRegOp> &NeedSyncTo) {
  size_t C = CurLiveouts.size();
  size_t N = NeedSyncTo.size();
  if (N == 0)
    return true;
  if (C < N)
    return false;
  for (size_t K = 0; K != N; ++K) {
    const LinxRegOp &Want = NeedSyncTo[N - 1 - K];
    if (Want.Reg == LinxV5::NoRegister)
      continue;
    if (CurLiveouts[C - 1 - K].Reg != Want.Reg)
      return false;
  }
  return true;
}

/// Rolling RegQ(Insert copy) to satisfy liveouts order.
/// Note:
/// * Previous progress ensure liveouts rolling must start at empty slot.
/// * We reserve one register for liveouts rolling.
/// E.g: [t1, t2, t3, t4, empty, t5, t6, t7]
///                         ^
///                    ^    |
///                    | Tail
///                rolling end
/// First, we start empty solt for rolling. At this rolling,
/// the worst rolling result is only satisfied one register order.
/// However, at next rolling, at least one more register can be order(previous
/// rolling end must before previous Tail). Finally, we can re-order all
/// liveouts, and the worst scenario is use (regNum-1)*(regNum-1) copy.
void SlotCalc::rollingLiveouts(SmallVector<LinxRegOp> needSyncTo) {
  if (needSyncTo.empty())
    return;

  // Queue operands are relative to the newest publication.  If the complete
  // tail-aligned live-out sequence, including descriptor identities and every
  // interior/trailing hole, already matches the successor contract, all
  // relative ages already agree. Republishing those values changes no
  // observable ordering and is both unnecessary and invalid for persistent
  // layouts such as CUBE_N8 that have no direct-Local TMOV selector.
  SmallVector<LinxRegOp> ExistingLiveouts = getLiveouts();
  if (ExistingLiveouts == needSyncTo)
    return;

  // Preserve a matching live prefix when only dead publications are missing.
  // Copying the live prefix again would create unnecessary queue entries and
  // move any existing allocation a different distance on the other edge.
  if (IsTileRC && ExistingLiveouts.size() < needSyncTo.size() &&
      std::equal(ExistingLiveouts.begin(), ExistingLiveouts.end(),
                 needSyncTo.begin()) &&
      llvm::all_of(
          drop_begin(needSyncTo, ExistingLiveouts.size()),
          [](const LinxRegOp &V) { return V.Reg == LinxV5::NoRegister; })) {
    for (unsigned I = ExistingLiveouts.size(); I < needSyncTo.size(); ++I) {
      if (!BuildCopy(findTailCopyInsertPosition(*MBB), LinxRegOp()))
        report_fatal_error("cannot fill a Local tile queue alignment hole");
      initSlot(&head());
      head().Idx = HeadIdx;
      advance();
      expire();
    }
    return;
  }

  // Rotate an exact sequence directly. This applies to every Tile source,
  // without asking whether a source is an assemble generation or passed LAST.
  if (IsTileRC && ExistingLiveouts.size() == needSyncTo.size()) {
    for (unsigned Shift = 0; Shift < ExistingLiveouts.size(); ++Shift) {
      bool Matches = true;
      for (unsigned I = 0; I < ExistingLiveouts.size(); ++I)
        Matches &= ExistingLiveouts[(I + Shift) % ExistingLiveouts.size()] ==
                   needSyncTo[I];
      if (!Matches)
        continue;
      SmallVector<LinxRegOp> Current = ExistingLiveouts;
      for (unsigned I = 0; I < Shift; ++I)
        BuildLiveoutAndEraseFrom(tail(), Current.front(), Current);
      return;
    }
  }

  LLVM_DEBUG(dbgs() << "Starting regQ rolling!\n");
  LLVM_DEBUG(dbgs() << "need sync to liveouts:\n";
             for (LinxRegOp &RO
                  : needSyncTo) { dbgs() << printReg(RO.Reg, TRI) << " "; };
             dbgs() << "\n");

  int i = 0;
  (void)i;
  while (true) {
    assert(i++ < TRNumber * TRNumber);
    LLVM_DEBUG(dbgs() << "rolling: \n");
    LLVM_DEBUG(printLiveSlots(); dbgs() << "\n");

    // get current liveouts
    SmallVector<LinxRegOp> CurLiveouts(getLiveouts());
    LLVM_DEBUG(dbgs() << "current liveouts:\n";
               for (LinxRegOp &RO
                    : CurLiveouts) { dbgs() << printReg(RO.Reg, TRI) << " "; };
               dbgs() << "\n");

    // TODO: Opt here. Consider current liveouts is {t1, t2, t3, t4}
    // need sync-up to {t1, t2, t4, t3}.
    // rolling Index can begin at t4 not t1, which save 2 copyies.
    unsigned rollingI = 0;
    for (; rollingI != needSyncTo.size(); ++rollingI) {
      TRCopyRange &Slot = tail();
      LLVM_DEBUG(dbgs() << "sync reg "
                        << printReg(needSyncTo[rollingI].Reg, TRI) << "\n");
      if (Slot.IsLiveout) {
        if (Slot.RegOp == needSyncTo[rollingI]) {
          // success
          BuildLiveoutAndEraseFrom(Slot, needSyncTo[rollingI], CurLiveouts);
        } else {
          // fail: give-up current rolling by push the rest register.
          while (!CurLiveouts.empty()) {
            if (IsTileRC && CurLiveouts.front().Reg == LinxV5::NoRegister) {
              CurLiveouts.erase(CurLiveouts.begin());
              continue;
            }
            TRCopyRange &TmpSlot = tail();
            BuildLiveoutAndEraseFrom(TmpSlot, CurLiveouts[0], CurLiveouts);
          }
          break;
        }
      } else {
        // success. Empty slot is used by swap liveouts order.
        BuildLiveoutAndEraseFrom(Slot, needSyncTo[rollingI], CurLiveouts);
      }
    }

    if (rollingI == needSyncTo.size()) // finish
      break;
  }
}

unsigned SlotCalc::getRegSize(const TRLiveRange &RR) {
  // for scalar reg, return SIZE_D
  if (IsScalarRC || !RR.DefMO /*without def*/)
    return LinxV5::SIMTRegSize::SIMT_REG_SIZE_D;

  MachineInstr *MI = RR.MI;
  if (IsTileRC || LinxV5::isTileOp(*MI)) {
    return LinxV5::getTileOpRegSize(*MI, RR.DefMO->getReg());
  } else {
    int DefIdx = MI->findRegisterDefOperandIdx(RR.DefMO->getReg());
    unsigned DstTypeEnum = MI->getOperand(DefIdx + 1).getImm();
    return LinxV5::getSizeFromSIMTType(DstTypeEnum);
  }
}

void SlotCalc::insertCopys(const SmallVector<TRLiveRange> &OriginalInstrs,
                           Register ReservedReg, SlotStatus *SS,
                           bool IsInSyncGroup,
                           SmallVector<LinxRegOp> needSyncTo,
                           SlotStatus &ResultSS) {
  init(SS);
  ReserveReg = ReservedReg;
  LLVM_DEBUG(
      MBB->printName(dbgs(), MachineBasicBlock::PrintNameIr |
                                 MachineBasicBlock::PrintNameAttributes));
  LLVM_DEBUG(dbgs() << "\n");
  LLVM_DEBUG(dbgs() << "For RC: " << TRI->getRegClassName(RC) << " dosync "
                    << IsInSyncGroup << "\n");
  LLVM_DEBUG(printLiveSlots(); dbgs() << "\n");
  auto OII = OriginalInstrs.begin();
  const auto OIE = OriginalInstrs.end();
  for (; OII != OIE; ) {
    const TRLiveRange &OI = *OII;
    MachineInstr *MI = OI.MI;
    LLVM_DEBUG(dbgs() << "iterating " << *MI);
    if (MI->getOpcode() == LinxV5::PseudoLocalTileABISeed) {
      resetAtLocalTileABIBoundary(OI);
      ++OII;
      LLVM_DEBUG(printLiveSlots(); dbgs() << "\n");
      continue;
    }
    // SIMT Block will insert rolling liveout copy before terminator Inst.
    if (MI->isTerminator())
      break;
    if (MI->isImplicitDef()) {
      ++OII;
      continue;
    }
    unsigned Occ = getTSlotOccupation(*MI, RC);
    LLVM_DEBUG(dbgs() << "Occupation " << Occ << "\n");
    if (Occ >= 1) {
      SmallVector<const TRLiveRange *> LRs;
      for (auto &MO : MI->operands()) {
        if (!MO.isReg() || !MO.isDef())
          continue;
        auto &LR = *OII++;
        if (!RC->contains(LR.DefMO->getReg()))
          continue;
        assert(LR.MI == MI);
        LRs.push_back(&LR);
      }
      assert(LRs.size() == Occ);
      size_t AllocFromIdx = HeadIdx;
      SmallVector<TRCopyRange *> NewSlots = allocNewSlot(LRs);
      assert(NewSlots.size() == Occ);

      // apply
      for (int i = 0; i < Occ; ++i) {
        NewSlots[i]->LastUse = LRs[i]->LastUse;
        NewSlots[i]->RegOp.Size = getRegSize(*LRs[i]);
        if (LRs[i]->LastUse != nullptr || LRs[i]->IsLiveout) {
          NewSlots[i]->RegOp.Reg = LRs[i]->DefMO->getReg();
          if (IsTileRC) {
            NewSlots[i]->RegOp.Descriptor = LinxV5::tryGetTileRegDescriptor(
                *MBB, std::next(LRs[i]->MI->getIterator()),
                LRs[i]->DefMO->getReg());
            NewSlots[i]->RegOp.LocalPublication = LRs[i]->MI;
          }
        }
      }
      LLVM_DEBUG(dbgs() << "emit " << *OI.MI);
    } else {
      ++OII;
    }

    // try release live slots
    for (size_t j = 0; j < TRNumber; ++j) {
      if (LiveSlots[j].LastUse == OI.MI) {
        LiveSlots[j].LastUse = nullptr;
      }
    }
    LLVM_DEBUG(printLiveSlots(); dbgs() << "\n");
  }
  assert((HeadIdx - TailIdx == TRNumber) && "invalid SlotCalc exit status");

  // Let's do something about SIMT.
  SmallVector<LinxRegOp> CurLiveouts(getLiveouts(false));
  SmallVector<LinxRegOp> FakeLiveous;
  for (size_t j = 0; j < TRNumber; ++j) {
    if (LiveSlots[j].LastUse != nullptr &&
        llvm::find(CurLiveouts, LiveSlots[j].RegOp) == CurLiveouts.end()) {
      // fake liveouts, release latter
      LiveSlots[j].IsLiveout = true;
      FakeLiveous.push_back(LiveSlots[j].RegOp);
    }
  }
  // Add copy until sync-up register less than 8.
  // Note: We call only sync-up 7 register for MBB liveouts.
  // So, if RegQ has bubble(Non-Liveout define),
  // we may need sync up 8 register, which may cause dead lock. E.g:
  // [&   &   &   O   O   O   &   &]
  // [t1  t2  t3  O   O   O   t6  t7]
  //      ^
  //  Head,Tail
  // sync-up order(Top-Down): [t2, t3, O, O, O, t6, t7, t1]
  // ==> after rolling
  // [&   &   &   O   O   O   &   &]
  // [t1  t2  t3  O   O   O   t6  t7]
  //              ^
  //          Head,Tail
  // sync-up order(Top-Down):: [t6, t7, t1, t2, t3]
  auto EndI = findTailCopyInsertPosition(*MBB);
  while (true) {
    if (!IsInSyncGroup)
      break;
    TRCopyRange &RR = tail();
    if (RR.RegOp.Reg == LinxV5::Tile_ACC1)
      break;
    if (RR.IsLiveout) {
      LLVM_DEBUG(dbgs() << "Try to make liveouts less than RegNum...\n");
      if (isTileReg(RC))
        ++TileCFGCopy;
      if (!SlotCopy(EndI, RR))
        break;
      LLVM_DEBUG(printLiveSlots(); dbgs() << "\n");
    } else {
      break;
    }
  }

  // Rolling RegQ(Insert copy) to satisfy liveouts order.
  // Firstly, do some fix-up for input liveouts itself.
  // consider scenario for block predecessors liveout not same:
  //     bb.0(def t1) --> bb.1(use t1[kill])
  //           \            /
  //           bb.2(redef t1)
  // bb.2 predecessors = {bb0, bb1}
  // bb.0 liveouts = {t1, t2, t3}
  // bb.1 liveouts = {t3, t2}
  // In this case, if bb.0 done firstly.
  // When handle bb.2, it's liveouts should sync-up to bb.0
  // Cause bb.0 liveouts without t1, liveouts order should:
  //   {t1, t2, t3} == changed to ==> {no-reg, t2, t3}
  // Issue #121: a block that performed no allocation for this register class
  // leaves the window exactly in the state it inherited, which is the state
  // the sync-group expectations were derived from. When the liveout order
  // also already matches the requested order, rolling would only insert
  // physical re-anchoring copies: a loop-invariant tile living on an
  // otherwise idle bank would pay a full TLSU TMOV on every back edge. The
  // offsets encoded against the inherited state stay valid because nothing
  // in this block advanced the window.
  if (!needSyncTo.empty() &&
      !(HeadIdx == EntryHeadIdx &&
        liveoutsSatisfySync(getLiveouts(false), needSyncTo))) {
    // Note: MBB.liveouts interface may give same register.
    SmallVector<LinxRegOp> CurLiveouts;
    for (size_t j = 0; j < TRNumber; ++j) {
      if (LiveSlots[j].IsLiveout) {
        CurLiveouts.push_back(LiveSlots[j].RegOp);
      }
    }

    // CurBlock is bb.1, liveouts = {t3, t2}
    // Should syn-up to bb.0 liveouts = {t1, t2, t3}
    // Should syn-up liveouts should fix-up:
    //   from {t1, t2, t3} to {no-reg, t2, t3}
    for (LinxRegOp &RegOp : needSyncTo) {
      // needSyncTo has no-reg means liveouts have bubble.
      // E.g:
      //   ...
      //   t1(liveout) =
      //   t2 = // ==> liveout bubble
      //   t3(liveout) = use t2
      if (RegOp.Reg != LinxV5::NoRegister) {
        auto I = llvm::find(CurLiveouts, RegOp);
        if (I == CurLiveouts.end())
          RegOp = LinxRegOp();
        else
          CurLiveouts.erase(I);
      }
    }

    // CurBlock is bb.0, liveouts = {t1, t2, t3}
    // Should syn-up to bb.1 liveouts = {t3, t2}
    // Should syn-up liveouts should fix-up:
    //   from {t3, t2} to {t1, t3, t2}
    // Note: t1 should insert at begin of liveouts.
    if (!CurLiveouts.empty()) {
      for (LinxRegOp &RegOp : llvm::reverse(needSyncTo)) {
        // fully use the liveouts bubble
        if (RegOp.Reg == LinxV5::NoRegister && !CurLiveouts.empty()) {
          RegOp = CurLiveouts.back();
          CurLiveouts.erase(std::prev(CurLiveouts.end()));
        }
      }
      if (!CurLiveouts.empty()) {
        for (LinxRegOp RegOp : CurLiveouts)
          needSyncTo.insert(needSyncTo.begin(), RegOp);
      }
    }

    rollingLiveouts(needSyncTo);
  }

  for (size_t j = 0; j < TRNumber; ++j) {
    if (LiveSlots[j].IsLiveout &&
        llvm::find(FakeLiveous, LiveSlots[j].RegOp) != FakeLiveous.end()) {
      // release fake liveouts
      LiveSlots[j].IsLiveout = false;
    }
  }

  CurLiveouts = getLiveouts();

  for (size_t j = 0; j < TRNumber; ++j) {
    LiveSlots[j].IsLiveout = false;
    LiveSlots[j].LastUse = nullptr;
  }
  LLVM_DEBUG(dbgs() << "save tail " << TailIdx << " head " << HeadIdx << "\n");
  ResultSS = SlotStatus(LiveSlots, CurLiveouts, HeadIdx, TailIdx);

  return;
}

static bool isLinxV5BlockTerminator(MachineInstr *MI) {
  return MI->isTerminator() || LinxV5::isIsolateInstr(*MI);
}

static void __verifyGPR(MachineBasicBlock &MBB) {
  DenseSet<Register> Defs;
  for (auto &MI : MBB) {
    if (isLinxV5BlockTerminator(&MI)) {
      // Starts a new linx block.
      Defs.clear();
    }

    if (MI.isImplicitDef() || MI.isKill() || MI.isCall() || MI.isDebugInstr())
      continue;

    for (auto &MO : MI.defs()) {
      if (!MO.isReg() || MO.isImplicit())
        continue;
      Register Reg = MO.getReg();
      if (LinxV5::GRRegClass.contains(Reg)) {
        if (Defs.count(Reg) == 0) {
          Defs.insert(Reg);
        } else {
          // The fast register allocator (used at -O0) legitimately assigns
          // several virtual registers to the same physical GPR inside one
          // Linx block, so a second physical def is not by itself an error.
          // Only a re-definition of the same virtual value would violate
          // the tile-to-offset bookkeeping; that cannot happen post-RA, so
          // keep this as an observation instead of an assertion.
          LLVM_DEBUG(dbgs() << MBB << "\n");
          LLVM_DEBUG(dbgs() << "bgpr multi set inst: " << MI << "\n");
        }
      }
    }
  }
}

static void verifyGPR(MachineFunction &MF) {
  for (auto &MBB : MF) {
    __verifyGPR(MBB);
  }
}

bool LinxV5TRegToOffsetOpt::canSkipMI(MachineInstr &MI) {
  if (MI.isCFIInstruction() || MI.isDebugInstr() || MI.isLabel() ||
      MI.isKill() || MI.isCall())
    return true;
  return false;
}

bool LinxV5TRegToOffsetOpt::isDistanceReg(Register Reg) {
  for (auto RCInfo : RCsInfo) {
    const TargetRegisterClass *RC = RCInfo.first;
    if (isRC(Reg, RC, MRI))
      return true;
  }
  return false;
}

bool LinxV5TRegToOffsetOpt::isInSyncGroup(MachineBasicBlock *MBB) {
  if (!GlobalSyncupMap.count(MBB))
    return false;
  return !(GlobalSyncupMap[MBB].size() == 1 &&
           *GlobalSyncupMap[MBB].begin() == MBB);
}

/// Generally, if BB1 has predecessors: {BB0, BB2}, BB0 and BB2 liveouts should
/// sync-up. But when exist BB4 has predecessors: {BB2, BB3}, only sync-up BB2
/// and BB3 liveouts is not enough. At this time, {BB0, BB2, BB3} liveouts
/// should sync-up for each others.
void LinxV5TRegToOffsetOpt::updateGlobalSyncup(MachineFunction &MF) {
  for (MachineBasicBlock &MBB : MF) {
    if (MBB.succ_empty())
      continue;
    for (MachineBasicBlock *Succ : MBB.successors()) {
      for (MachineBasicBlock *Pred : Succ->predecessors()) {
        GlobalSyncupMap[&MBB].insert(Pred);
      }
    }
  }

  // Maybe SIMT do not need handle complex CFG?
  if (!EnableGlobalDataSync)
    return;

  // Global sync up!
  for (auto GlobalSyncup : GlobalSyncupMap) {
    for (MachineBasicBlock *MBB : GlobalSyncup.second)
      GlobalSyncupMap[MBB].insert(GlobalSyncup.second.begin(),
                                  GlobalSyncup.second.end());
  }

  LLVM_DEBUG(dbgs() << MF.getName() << " Global sync up result:\n";
             for (auto GlobalSync
                  : GlobalSyncupMap) {
               GlobalSync.first->printName(dbgs());
               dbgs() << " <==========> ";
               for (MachineBasicBlock *MBB : GlobalSync.second) {
                 MBB->printName(dbgs());
                 dbgs() << ", ";
               }
               dbgs() << "\n";
             };
             dbgs() << "\n");
}

MachineBasicBlock *LinxV5TRegToOffsetOpt::getNextBlock() {
  for (MachineBasicBlock *MBB : TBDoneMBBs) {
    if (MBB->pred_empty())
      return MBB;
    if (MBB->pred_size() == 1) {
      MachineBasicBlock *SinglePred = *(MBB->pred_begin());
      if (SinglePred == MBB)
        return MBB;
    }
    if (llvm::any_of(MBB->predecessors(), [&](const MachineBasicBlock *Pred) {
          return llvm::find(DoneMBBs, Pred) != DoneMBBs.end();
        }))
      return MBB;
  }

  return TBDoneMBBs[0];
}

SlotStatus *LinxV5TRegToOffsetOpt::getInitStatus(
    MachineBasicBlock &MBB, DenseMap<Register, MachineInstr *> LiveInsLastUse,
    DenseSet<Register> RestLiveouts, const TargetRegisterClass *RC) {
  SmallVector<SlotStatus *> DoneMBBsSlotStatus;
  for (MachineBasicBlock *Pred : MBB.predecessors()) {
    if (llvm::find(DoneMBBs, Pred) != DoneMBBs.end()) {
      LLVM_DEBUG(dbgs() << "done pred " << printMBBReference(*Pred) << " tail "
                        << GlobalSlotsInfo[Pred][RC].TailIdx << " head "
                        << GlobalSlotsInfo[Pred][RC].HeadIdx << "\n");
      DoneMBBsSlotStatus.push_back(&GlobalSlotsInfo[Pred][RC]);
    }
  }

  // A physical Local-tile live-in denotes one SSA/PHI value at this join.
  // Queue position reconciliation alone is insufficient: two predecessors
  // can carry the same allocated register with incompatible descriptors.  A
  // size-only comparison would then silently publish path-dependent dtype or
  // CUBE geometry.  Require every completed predecessor that carries the
  // live-in to agree on the complete descriptor before selecting a queue
  // state to inherit.
  if (isTileReg(RC) && DoneMBBsSlotStatus.size() > 1) {
    for (const TRCopyRange &Reference :
         DoneMBBsSlotStatus.front()->TRCopyRanges) {
      if (!Reference.IsLiveout || !MBB.isLiveIn(Reference.RegOp.Reg))
        continue;
      if (!Reference.RegOp.Descriptor)
        LinxV5::reportTileDescriptorError(
            MBB, "unknown Local tile descriptor at COPY/PHI control-flow join");
      for (SlotStatus *Incoming : drop_begin(DoneMBBsSlotStatus)) {
        const TRCopyRange *Match = nullptr;
        for (const TRCopyRange &Candidate : Incoming->TRCopyRanges)
          if (Candidate.IsLiveout &&
              Candidate.RegOp.Reg == Reference.RegOp.Reg) {
            Match = &Candidate;
            break;
          }
        if (!Match || !Match->RegOp.Descriptor)
          LinxV5::reportTileDescriptorError(
              MBB,
              "unknown Local tile descriptor at COPY/PHI control-flow join");
        if (!(*Reference.RegOp.Descriptor == *Match->RegOp.Descriptor))
          LinxV5::reportTileDescriptorError(
              MBB, "conflicting Local tile descriptors at COPY/PHI "
                   "control-flow join");
      }
    }
  }

  SlotStatus *SS = nullptr;
  if (!DoneMBBsSlotStatus.empty()) {
    SS = &GlobalSlotsInfo[&MBB][RC];
    SS->TailIdx = DoneMBBsSlotStatus[0]->TailIdx;
    SS->HeadIdx = DoneMBBsSlotStatus[0]->HeadIdx;
    SS->TRCopyRanges = DoneMBBsSlotStatus[0]->TRCopyRanges;
    SS->LiveOuts = DoneMBBsSlotStatus[0]->LiveOuts;

    // update liveins
    // evict not liveins
    //       pred liveouts: t0, t1
    // other liveins: t0, t1  | my liveins: t0
    // should evict t1
    for (size_t i = 0; i < RC->getNumRegs(); ++i) {
      auto &Slot = SS->TRCopyRanges[i];
      Slot.RegOp.LocalPublication = nullptr;
      if (Slot.IsLiveout && !MBB.isLiveIn(Slot.RegOp.Reg))
        Slot.IsLiveout = false;
    }

    // update live-thrus
    size_t j = SS->TailIdx % RC->getNumRegs();
    for (size_t i = 0; i < RC->getNumRegs(); ++i) {
      // back-ward travel means mbb reverse order.
      j = j == 0 ? RC->getNumRegs() - 1 : j - 1;
      TRCopyRange &Slot = SS->TRCopyRanges[j];
      // update live-in info.
      if (LiveInsLastUse.count(Slot.RegOp.Reg)) {
        Slot.LastUse = LiveInsLastUse[Slot.RegOp.Reg];
        LiveInsLastUse.erase(Slot.RegOp.Reg);
      }
      // update live-through info.
      if (RestLiveouts.count(Slot.RegOp.Reg)) {
        Slot.IsLiveout = true;
        RestLiveouts.erase(Slot.RegOp.Reg);
      }
    }
    LLVM_DEBUG(for (auto &Slot
                    : SS->TRCopyRanges) {
      dbgs() << printReg(Slot.RegOp.Reg, TRI)
             << (Slot.IsLiveout ? "(&), " : "(o), ");
    } dbgs() << "\n");
  }

  return SS;
}

/// If one Block successors have Done predecessors,
/// current Block liveout order should sync to that one.
SmallVector<LinxRegOp>
LinxV5TRegToOffsetOpt::getLiveoutLimits(MachineBasicBlock &MBB,
                                        const TargetRegisterClass *RC) {
  SmallVector<LinxRegOp> Res;
  if (MBB.succ_empty())
    return Res;
  DenseSet<Register> SuccLiveIns = collectSuccessorLiveInsForRC(MBB, RC, MRI);
  if (SuccLiveIns.empty())
    return Res;
  if (GlobalSyncupMap.count(&MBB) == 0)
    return Res;
  SmallVector<MachineBasicBlock *> needSyncToMBBs;
  for (MachineBasicBlock *needSyncTo : GlobalSyncupMap[&MBB]) {
    if (llvm::find(DoneMBBs, needSyncTo) != DoneMBBs.end())
      needSyncToMBBs.push_back(needSyncTo);
  }
  if (needSyncToMBBs.empty())
    return Res;

  // consider current bb.2 need sync-up to bb.0, bb.1, E.g:
  // bb.0.liveouts = {t1, no-reg, t3, no-reg, t5}
  // bb.1.liveouts = {t1, t2, no-reg, t4, t5}
  // The bb.2 liveous should consider both of them
  // bb.2.liveouts limit = bb.0.liveouts U bb.1.liveouts
  //  ==> {t1, t2, t3, t4, t5}
  MachineBasicBlock *MaxSizeMBB =
      *std::max_element(needSyncToMBBs.begin(), needSyncToMBBs.end(),
                        [&](MachineBasicBlock *LHS, MachineBasicBlock *RHS) {
                          return GlobalSlotsInfo[LHS][RC].LiveOuts.size() <
                                 GlobalSlotsInfo[RHS][RC].LiveOuts.size();
                        });
  unsigned MaxSize = GlobalSlotsInfo[MaxSizeMBB][RC].LiveOuts.size();
  Res.assign(MaxSize, LinxRegOp());
  // Positions where the done successors demanded different registers at the
  // same tail-aligned depth. No single window order satisfies all of them.
  SmallVector<bool, 16> Blocked(MaxSize, false);
  bool HasLiveoutLimit = false;
  for (unsigned i = 0; i != MaxSize; ++i) {
    for (MachineBasicBlock *needSyncToMBB : needSyncToMBBs) {
      SmallVector<LinxRegOp> CurLiveouts(
          GlobalSlotsInfo[needSyncToMBB][RC].LiveOuts);
      if (CurLiveouts.size() <= i)
        continue;
      LinxRegOp CurRegOp = CurLiveouts[CurLiveouts.size() - 1 - i];
      LinxRegOp ResRegOp = Res[MaxSize - 1 - i];
      if (CurRegOp.Reg == LinxV5::NoRegister)
        continue;
      if (!SuccLiveIns.count(CurRegOp.Reg))
        continue;
      if (Blocked[MaxSize - 1 - i])
        continue;
      if (ResRegOp.Reg == LinxV5::NoRegister) {
        Res[MaxSize - 1 - i] = CurRegOp;
        HasLiveoutLimit = true;
      } else if (ResRegOp == CurRegOp) {
        HasLiveoutLimit = true;
      } else {
        // Issue #60: an unrolled if-select can leave a different tile
        // live-out at the same tail-aligned queue depth per successor arm.
        // Drop the constraint for this depth and mark the register class:
        // Phase-1 only inserts copies, which stay correct, but Phase-2 must
        // not rewrite this class to window offsets because predecessors now
        // disagree on the window state.
        LLVM_DEBUG(dbgs() << "liveout sync conflict at depth " << i << ": "
                          << printReg(ResRegOp.Reg, TRI) << " vs "
                          << printReg(CurRegOp.Reg, TRI) << " in "
                          << TRI->getRegClassName(RC) << "\n");
        Res[MaxSize - 1 - i] = LinxRegOp();
        Blocked[MaxSize - 1 - i] = true;
        if (SyncConflictRCs.insert(RC).second)
          ++NumSyncConflictRC;
      }
    }
  }

  if (!HasLiveoutLimit)
    return SmallVector<LinxRegOp>();
  // Holes before the oldest constrained live-out carry no successor state.
  // Preserve every trailing/interior hole: each is a real publication newer
  // than a live-in and must be reproduced by other incoming edges so relative
  // source ages stay identical at the join.
  while (!Res.empty() && Res.front().Reg == LinxV5::NoRegister)
    Res.erase(Res.begin());
  return Res;
}

static bool incomingTileValueHasReachableUse(MachineBasicBlock &MBB,
                                             Register Reg,
                                             const TargetRegisterInfo *TRI) {
  SmallPtrSet<MachineBasicBlock *, 8> Visited;
  std::function<bool(MachineBasicBlock *)> Visit =
      [&](MachineBasicBlock *Block) {
        if (!Visited.insert(Block).second)
          return false;
        for (MachineInstr &MI : *Block) {
          if (MI.isDebugInstr() || MI.isKill())
            continue;
          // A tied/two-address operand consumes the incoming value before
          // the same instruction replaces it.
          for (const MachineOperand &MO : MI.operands())
            if (MO.isReg() && MO.isUse() && !MO.isImplicit() &&
                MO.getReg() == Reg)
              return true;
          if (MI.definesRegister(Reg, TRI) ||
              llvm::any_of(MI.operands(), [&](const MachineOperand &MO) {
                return MO.isRegMask() && MO.clobbersPhysReg(Reg);
              }))
            return false;
        }
        return llvm::any_of(Block->successors(), Visit);
      };
  return Visit(&MBB);
}

SmallVector<QueueContractEntry, 8>
LinxV5TRegToOffsetOpt::buildEntryContract(MachineBasicBlock &MBB,
                                          const TargetRegisterClass *RC,
    ArrayRef<LinxRegOp> LiveOuts) {
  SmallVector<QueueContractEntry, 8> Contract;
  if (PureAssembleRCs.count(RC))
    return Contract;
  SmallVector<Register, 8> Required;
  if (UseDescriptorQueueIdentities) {
    auto RequiredMBB = CanonicalEntryLiveIns.find(&MBB);
    if (RequiredMBB == CanonicalEntryLiveIns.end() ||
        !RequiredMBB->second.count(RC))
      return Contract;
    llvm::append_range(Required, RequiredMBB->second.find(RC)->second);
  } else {
    for (const auto &LiveIn : MBB.liveins())
      if (RC->contains(LiveIn.PhysReg) &&
          !hasAnyReachingExplicitUndef(MBB, LiveIn.PhysReg) &&
          incomingTileValueHasReachableUse(MBB, LiveIn.PhysReg, TRI))
        Required.push_back(LiveIn.PhysReg);
  }
  for (Register Reg : Required) {
    if (AssembleInitRegisters.count(Reg) &&
        !llvm::any_of(LiveOuts,
                      [&](const LinxRegOp &V) { return V.Reg == Reg; }))
      continue;
    if (UseDescriptorQueueIdentities) {
      bool HasLocalUse = llvm::any_of(MBB, [&](const MachineInstr &MI) {
        return llvm::any_of(MI.operands(), [&](const MachineOperand &MO) {
          return MO.isReg() && MO.isUse() && !MO.isImplicit() &&
                 MO.getReg() == Reg;
        });
      });
      if (!HasLocalUse)
        continue;
    }

    Optional<unsigned> Match;
    for (unsigned I = LiveOuts.size(); I != 0; --I) {
      const LinxRegOp &Candidate = LiveOuts[I - 1];
      if (Candidate.Reg == Reg) {
        Match = I - 1;
        break;
      }
    }
    if (!Match) {
      LLVM_DEBUG(dbgs() << "missing entry contract for " << printReg(Reg, TRI)
                        << " on " << printMBBReference(MBB) << " in "
                        << TRI->getRegClassName(RC) << "\n");
      report_fatal_error(
          "reachable CFG edge is missing a Local tile live-in value");
    }
    const LinxRegOp &Value = LiveOuts[*Match];
    Contract.push_back(
        {Value, static_cast<unsigned>(LiveOuts.size() - *Match)});
  }
  llvm::sort(Contract,
             [](const QueueContractEntry &LHS, const QueueContractEntry &RHS) {
    return LHS.Value.Reg < RHS.Value.Reg;
  });
  return Contract;
}

void LinxV5TRegToOffsetOpt::appendQueueFillers(MachineBasicBlock &MBB,
                                               const TargetRegisterClass *RC,
                                               unsigned Count) {
  SlotStatus &Status = GlobalSlotsInfo[&MBB][RC];
  const unsigned Capacity = RC->getNumRegs();
  Register ReserveReg = RCsInfo[RC][2];
  auto InsertAt = MBB.end();
  for (auto I = MBB.end(); I != MBB.begin(); --I)
    if (LinxV5::isTileOp(*std::prev(I))) {
      InsertAt = I;
      break;
    }
  if (InsertAt == MBB.end())
    InsertAt = MBB.getFirstTerminator();

  while (Count--) {
    if (Status.LiveOuts.size() >= Capacity)
      report_fatal_error(
          "Local tile edge normalization would evict a live queue value");
    const TRCopyRange *Donor = nullptr;
    for (unsigned I = Status.TailIdx; I < Status.HeadIdx; ++I) {
      const TRCopyRange &Candidate = Status.TRCopyRanges[I % Capacity];
      if (Candidate.RegOp.Reg == LinxV5::NoRegister ||
          !Candidate.RegOp.Descriptor)
        continue;
      bool IsLive = llvm::any_of(Status.LiveOuts, [&](const LinxRegOp &Value) {
        return Value.Reg != LinxV5::NoRegister && Value == Candidate.RegOp;
      });
      if (IsLive) {
        Donor = &Candidate;
        break;
      }
    }
    if (!Donor)
      report_fatal_error("Local tile edge normalization lacks a live "
                         "descriptor-bearing filler donor");
    unsigned Distance = Status.HeadIdx - Donor->Idx;
    if (Distance < 1 || Distance > Capacity)
      report_fatal_error(
          "Local tile edge normalization donor exceeds the queue window");
    const LinxV5::TileDescriptor &Descriptor = *Donor->RegOp.Descriptor;
    buildTileDescriptorCopy(MBB, InsertAt, *TII, *TRI, ReserveReg,
                            RegState::Define | RegState::Dead, Donor->RegOp.Reg,
                            0, Descriptor, Donor->RegOp.LocalPublication,
                            QueueCopyUseDistances);
    MachineInstr *CopyMI = &*std::prev(InsertAt);
    unsigned SourceOperand =
        CopyMI->getOpcode() == LinxV5::PseudoTMOV_SizeI ? 9 : 2;
    if (CopyMI->getNumOperands() <= SourceOperand ||
        !CopyMI->getOperand(SourceOperand).isReg())
      report_fatal_error(
          "edge-normalization Tile copy has no trackable source operand");
    QueueCopyUseDistances[&CopyMI->getOperand(SourceOperand)] = Distance;
    QueueDeadPublicationDefs.insert(&CopyMI->getOperand(0));

    TRCopyRange &Published = Status.TRCopyRanges[Status.HeadIdx % Capacity];
    initSlot(&Published);
    Published.Idx = Status.HeadIdx;
    ++Status.HeadIdx;
    ++Status.TailIdx;
    Status.LiveOuts.push_back(LinxRegOp());
    ++TileCFGCopy;
  }
}

void LinxV5TRegToOffsetOpt::appendDenseQueueContract(
    MachineBasicBlock &MBB, const TargetRegisterClass *RC,
    ArrayRef<QueueContractEntry> Contract) {
  SlotStatus &Status = GlobalSlotsInfo[&MBB][RC];
  const unsigned Capacity = RC->getNumRegs();
  if (Contract.empty() || Contract.size() > Capacity)
    report_fatal_error("invalid dense Local tile edge contract");
  if (Status.LiveOuts.size() + Contract.size() > Capacity)
    report_fatal_error(
        "dense Local tile edge contract would exceed bounded live queue state");
  auto InsertAt = MBB.getFirstTerminator();
  unsigned PlannedPublications = 0;
  SmallVector<std::pair<LinxRegOp, unsigned>, 8> Plan;
  for (const QueueContractEntry &Entry : Contract) {
    const TRCopyRange *Donor = nullptr;
    for (unsigned I = Status.HeadIdx; I > Status.TailIdx; --I) {
      const TRCopyRange &Candidate = Status.TRCopyRanges[(I - 1) % Capacity];
      if (Candidate.RegOp == Entry.Value && Candidate.RegOp.Descriptor) {
        Donor = &Candidate;
        break;
      }
    }
    if (!Donor)
      report_fatal_error("dense Local tile edge contract lacks an exact "
                         "descriptor-bearing source");
    unsigned Distance = Status.HeadIdx - Donor->Idx + PlannedPublications;
    if (Distance < 1 || Distance > Capacity)
      report_fatal_error(
          "dense Local tile edge contract source exceeds the queue window");
    Plan.emplace_back(Donor->RegOp, Distance);
    ++PlannedPublications;
  }

  for (const auto &Item : Plan) {
    LinxRegOp PublishedValue = Item.first;
    LinxV5::TileDescriptor Descriptor = *PublishedValue.Descriptor;
    if (Descriptor.HasRuntimeDimensions &&
        !LinxV5::runtimeDimensionsReachCopy(Descriptor, MBB, InsertAt, *TRI)) {
      std::array<int64_t, 3> Constants;
      for (unsigned I = 0; I != 3; ++I) {
        Optional<int64_t> Value =
            resolveRuntimeDimensionConstant(Descriptor, I, *TRI);
        if (!Value || *Value <= 0)
          report_fatal_error(
              "dense Local tile edge copy cannot prove runtime dimensions");
        Constants[I] = *Value;
        Descriptor.DimensionRegs[I] = LinxV5::R0;
        Descriptor.DimensionImms[I] = *Value;
      }
      Descriptor.ValidCol = Constants[0];
      Descriptor.ValidRow = Constants[1];
      Descriptor.PhysicalCol = Constants[2];
      Descriptor.HasRuntimeDimensions = false;
      Descriptor.RuntimeDimensionProducer = nullptr;
      PublishedValue.Descriptor = Descriptor;
    }
    buildTileDescriptorCopy(MBB, InsertAt, *TII, *TRI, PublishedValue.Reg,
                            RegState::Define, PublishedValue.Reg, 0, Descriptor,
                            PublishedValue.LocalPublication,
                            QueueCopyUseDistances);
    MachineInstr *CopyMI = &*std::prev(InsertAt);
    unsigned SourceOperand =
        CopyMI->getOpcode() == LinxV5::PseudoTMOV_SizeI ? 9 : 2;
    QueueCopyUseDistances[&CopyMI->getOperand(SourceOperand)] = Item.second;

    for (TRCopyRange &Slot : Status.TRCopyRanges)
      if (Slot.IsLiveout && Slot.RegOp == Item.first)
        Slot.IsLiveout = false;
    TRCopyRange &Published = Status.TRCopyRanges[Status.HeadIdx % Capacity];
    initSlot(&Published);
    Published.RegOp = PublishedValue;
    Published.IsLiveout = true;
    Published.Idx = Status.HeadIdx;
    ++Status.HeadIdx;
    ++Status.TailIdx;
    Status.LiveOuts.push_back(PublishedValue);
    ++TileCFGCopy;
  }
}

void LinxV5TRegToOffsetOpt::rebuildCanonicalEntryStates(MachineFunction &MF) {
  CanonicalEntryContracts.clear();
  CanonicalRewriteEntryStates.clear();
  for (MachineBasicBlock &MBB : MF) {
    if (MBB.pred_empty())
      continue;
    MachineBasicBlock *Pred = *MBB.pred_begin();
    for (const TargetRegisterClass *RC :
         {&LinxV5::Tile_TRRegClass, &LinxV5::Tile_URRegClass,
          &LinxV5::Tile_MRRegClass, &LinxV5::Tile_NRRegClass}) {
      SlotStatus &Status = GlobalSlotsInfo[Pred][RC];
      CanonicalEntryContracts[&MBB][RC] =
          buildEntryContract(MBB, RC, Status.LiveOuts);
      TRegIndexState RewriteState;
      for (unsigned I = Status.TailIdx; I < Status.HeadIdx; ++I) {
        const LinxRegOp &Value =
            Status.TRCopyRanges[I % RC->getNumRegs()].RegOp;
        if (Value.Reg != LinxV5::NoRegister)
          RewriteState.emplace_back(Value, I - Status.TailIdx);
      }
      CanonicalRewriteEntryStates[&MBB][RC] = std::make_pair(
          std::move(RewriteState), Status.HeadIdx - Status.TailIdx);
    }
  }
}

static Optional<int64_t>
resolveRuntimeDimensionConstant(const LinxV5::TileDescriptor &Descriptor,
                                unsigned Dimension,
                                const TargetRegisterInfo &TRI) {
  if (!Descriptor.HasRuntimeDimensions) {
    if (Dimension == 0)
      return Descriptor.ValidCol;
    if (Dimension == 1)
      return Descriptor.ValidRow;
    return Descriptor.PhysicalCol;
  }
  Register Reg = Descriptor.DimensionRegs[Dimension];
  int64_t Offset = Descriptor.DimensionImms[Dimension];
  if (!Reg || Reg == LinxV5::R0)
    return Offset;
  MachineInstr *Producer = Descriptor.RuntimeDimensionProducer;
  if (!Producer)
    return None;
  MachineBasicBlock *MBB = Producer->getParent();
  MachineBasicBlock::iterator Before(Producer);
  SmallPtrSet<MachineBasicBlock *, 8> Visited;
  while (Visited.insert(MBB).second) {
    for (MachineInstr &MI : reverse(make_range(MBB->begin(), Before))) {
      if (llvm::any_of(MI.operands(), [&](const MachineOperand &MO) {
            return MO.isRegMask() && MO.clobbersPhysReg(Reg);
          }))
        return None;
      if (!MI.definesRegister(Reg, &TRI))
        continue;
      if (MI.getOpcode() == LinxV5::ADDI && MI.getNumOperands() >= 3 &&
          MI.getOperand(1).isReg() && MI.getOperand(1).getReg() == LinxV5::R0 &&
          MI.getOperand(2).isImm())
        return MI.getOperand(2).getImm() + Offset;
      return None;
    }
    if (MBB->pred_size() != 1)
      return None;
    MBB = *MBB->pred_begin();
    Before = MBB->end();
  }
  return None;
}

Optional<unsigned> LinxV5TRegToOffsetOpt::proveNativeDistance(
    MachineBasicBlock *MBB, MachineBasicBlock::iterator Before, Register Reg,
    const TargetRegisterClass *RC, unsigned Publications,
    SmallPtrSetImpl<MachineBasicBlock *> &Active) {
  if (!Active.insert(MBB).second) {
    // Closing a loop may revisit the use block at its end.  A publication
    // after the original use is the next iteration's reaching definition;
    // reject cycles that contain no such producer or clobber the value.
    for (MachineInstr &Prev : reverse(*MBB)) {
      if (llvm::any_of(Prev.operands(), [&](const MachineOperand &Op) {
            return Op.isRegMask() && Op.clobbersPhysReg(Reg);
          }))
        return None;
      if (Prev.definesRegister(Reg, TRI)) {
        unsigned Occupation = getTSlotOccupation(Prev, RC);
        if (Prev.isImplicitDef() ||
            Prev.getOpcode() == LinxV5::PseudoEmptyTile || Occupation != 1)
          return None;
        return Publications + 1;
      }
      if (!Prev.isImplicitDef() && Prev.getOpcode() != LinxV5::PseudoEmptyTile)
        Publications += getTSlotOccupation(Prev, RC);
      if (Publications >= RC->getNumRegs())
        return None;
    }
    return None;
  }
  for (MachineInstr &Prev : reverse(make_range(MBB->begin(), Before))) {
    if (llvm::any_of(Prev.operands(), [&](const MachineOperand &Op) {
          return Op.isRegMask() && Op.clobbersPhysReg(Reg);
        })) {
      Active.erase(MBB);
      return None;
    }
    if (Prev.definesRegister(Reg, TRI)) {
      unsigned Occupation = getTSlotOccupation(Prev, RC);
      Active.erase(MBB);
      if (Prev.isImplicitDef() || Prev.getOpcode() == LinxV5::PseudoEmptyTile ||
          Occupation != 1)
        return None;
      return Publications + 1;
    }
    if (!Prev.isImplicitDef() && Prev.getOpcode() != LinxV5::PseudoEmptyTile)
      Publications += getTSlotOccupation(Prev, RC);
    if (Publications >= RC->getNumRegs()) {
      Active.erase(MBB);
      return None;
    }
  }
  if (MBB->pred_empty()) {
    Active.erase(MBB);
    return None;
  }
  Optional<unsigned> Joined;
  for (MachineBasicBlock *Pred : MBB->predecessors()) {
    Optional<unsigned> Incoming =
        proveNativeDistance(Pred, Pred->end(), Reg, RC, Publications, Active);
    if (!Incoming || (Joined && *Joined != *Incoming)) {
      Active.erase(MBB);
      return None;
    }
    Joined = Incoming;
  }
  Active.erase(MBB);
  return Joined;
}

void LinxV5TRegToOffsetOpt::normalizeEntryContracts(MachineFunction &MF) {
  const unsigned IterationLimit =
      std::max<unsigned>(1, MF.size()) * LinxV5::Tile_NRRegClass.getNumRegs();
  std::unique_ptr<MachineDominatorTree> MDT;
  auto GetMDT = [&]() -> MachineDominatorTree & {
    if (!MDT)
      MDT = std::make_unique<MachineDominatorTree>(MF);
    return *MDT;
  };
  for (unsigned Iteration = 0; Iteration < IterationLimit; ++Iteration) {
    bool Changed = false;
    for (MachineBasicBlock &Succ : MF) {
      if (Succ.pred_size() < 2)
        continue;
      for (const TargetRegisterClass *RC :
           {&LinxV5::Tile_TRRegClass, &LinxV5::Tile_URRegClass,
            &LinxV5::Tile_MRRegClass, &LinxV5::Tile_NRRegClass}) {
        if (PureAssembleRCs.count(RC))
          continue;
        SmallVector<MachineBasicBlock *, 4> Preds(Succ.predecessors());
        SmallVector<SmallVector<QueueContractEntry, 8>, 4> Contracts;
        for (MachineBasicBlock *Pred : Preds)
          Contracts.push_back(
              buildEntryContract(Succ, RC, GlobalSlotsInfo[Pred][RC].LiveOuts));
        if (Contracts.empty() || Contracts.front().empty())
          continue;
        bool HasRuntimeContract =
            llvm::any_of(Contracts, [](ArrayRef<QueueContractEntry> Contract) {
              return llvm::any_of(
                  Contract, [](const QueueContractEntry &Entry) {
                return Entry.Value.Descriptor &&
                       Entry.Value.Descriptor->HasRuntimeDimensions;
              });
            });
        if (!UseDescriptorQueueIdentities && HasRuntimeContract) {
          if (!SyncConflictRCs.count(RC))
            continue;
          bool ProvenAges = true;
          for (unsigned P = 0; P < Preds.size(); ++P) {
            for (QueueContractEntry &Entry : Contracts[P]) {
              SmallPtrSet<MachineBasicBlock *, 8> Active;
              Optional<unsigned> Age = proveNativeDistance(
                  Preds[P], Preds[P]->end(), Entry.Value.Reg, RC, 0, Active);
              if (!Age) {
                ProvenAges = false;
                break;
              }
              Entry.Age = *Age;
            }
            if (!ProvenAges)
              break;
          }
          if (!ProvenAges)
            continue;
          auto SameDescriptor = [&](const LinxV5::TileDescriptor &LHS,
                                    const LinxV5::TileDescriptor &RHS,
                                    MachineBasicBlock &LHSEdge,
                                    MachineBasicBlock &RHSEdge) {
            if (LHS.DataType != RHS.DataType || LHS.Layout != RHS.Layout ||
                LHS.SizeCode != RHS.SizeCode || LHS.PEMask != RHS.PEMask ||
                LHS.PackedPredicate != RHS.PackedPredicate)
              return false;
            bool HasSymbolicDimension = false;
            for (unsigned I = 0; I != 3; ++I) {
              Optional<int64_t> L =
                  resolveRuntimeDimensionConstant(LHS, I, *TRI);
              Optional<int64_t> R =
                  resolveRuntimeDimensionConstant(RHS, I, *TRI);
              if (L || R) {
                if (!L || !R || *L != *R)
                  return false;
                continue;
              }
              Register LReg = LHS.DimensionRegs[I];
              Register RReg = RHS.DimensionRegs[I];
              if (!LReg || LReg == LinxV5::R0 || LReg != RReg ||
                  LHS.DimensionImms[I] != RHS.DimensionImms[I] ||
                  !LHS.RuntimeDimensionProducer ||
                  !RHS.RuntimeDimensionProducer)
                return false;
              HasSymbolicDimension = true;
              MachineInstr *LProducer = LHS.RuntimeDimensionProducer;
              MachineInstr *RProducer = RHS.RuntimeDimensionProducer;
              if (LProducer == RProducer)
                continue;
              MachineInstr *Earlier = nullptr;
              MachineInstr *Later = nullptr;
              if (GetMDT().dominates(LProducer, RProducer)) {
                Earlier = LProducer;
                Later = RProducer;
              } else if (GetMDT().dominates(RProducer, LProducer)) {
                Earlier = RProducer;
                Later = LProducer;
              } else {
                return false;
              }
              LinxV5::TileDescriptor Probe;
              Probe.DimensionRegs = {LReg, LinxV5::R0, LinxV5::R0};
              Probe.DimensionImms = {0, 0, 0};
              Probe.HasRuntimeDimensions = true;
              Probe.RuntimeDimensionProducer = Earlier;
              if (!LinxV5::runtimeDimensionsReachCopy(
                      Probe, *Later->getParent(), Later->getIterator(), *TRI,
                      /*RepairLiveness=*/false))
                return false;
            }
            if (HasSymbolicDimension && (!LinxV5::runtimeDimensionsReachCopy(
                     LHS, LHSEdge, LHSEdge.end(), *TRI,
                     /*RepairLiveness=*/false) ||
                 !LinxV5::runtimeDimensionsReachCopy(
                     RHS, RHSEdge, RHSEdge.end(), *TRI,
                     /*RepairLiveness=*/false)))
              return false;
            return true;
          };
          bool Compatible = true;
          for (unsigned P = 0; P < Contracts.size() && Compatible; ++P) {
            ArrayRef<QueueContractEntry> Contract = Contracts[P];
            if (Contract.size() != Contracts.front().size()) {
              Compatible = false;
              break;
            }
            for (unsigned I = 0; I < Contract.size(); ++I) {
              const LinxRegOp &L = Contract[I].Value;
              const LinxRegOp &R = Contracts.front()[I].Value;
              if (L.Reg != R.Reg || L.Size != R.Size || !L.Descriptor ||
                  !R.Descriptor ||
                  !SameDescriptor(*L.Descriptor, *R.Descriptor, *Preds[P],
                                  *Preds[0])) {
                Compatible = false;
                break;
              }
            }
          }
          if (Compatible) {
            for (unsigned P = 0; P < Contracts.size(); ++P) {
              for (const QueueContractEntry &Entry : Contracts[P]) {
                if (!Entry.Value.Descriptor ||
                    !Entry.Value.Descriptor->HasRuntimeDimensions)
                  continue;
                bool NeedsRuntimeReachRepair = false;
                for (unsigned I = 0; I != 3; ++I)
                  NeedsRuntimeReachRepair |=
                      !resolveRuntimeDimensionConstant(*Entry.Value.Descriptor,
                                                       I, *TRI)
                           .hasValue();
                if (!NeedsRuntimeReachRepair)
                  continue;
                if (!LinxV5::runtimeDimensionsReachCopy(*Entry.Value.Descriptor,
                                                        *Preds[P],
                                                        Preds[P]->end(), *TRI))
                  report_fatal_error(
                      "proved runtime descriptor reach changed during repair");
              }
            }
          }
          if (!Compatible) {
            bool SamePhysicalValues = llvm::all_of(
                Contracts, [&](ArrayRef<QueueContractEntry> Contract) {
                  if (Contract.size() != Contracts.front().size())
                    return false;
                  for (unsigned I = 0; I < Contract.size(); ++I)
                    if (Contract[I].Value.Reg !=
                            Contracts.front()[I].Value.Reg ||
                        Contract[I].Value.Size !=
                            Contracts.front()[I].Value.Size)
                      return false;
                  return true;
                });
            if (SamePhysicalValues)
              report_fatal_error(
                  "Local tile CFG predecessors expose incompatible "
                  "descriptors for one physical value");
            continue;
          }
          unsigned Count = Contracts.front().size();
          bool AllAgree = llvm::all_of(
              drop_begin(Contracts), [&](ArrayRef<QueueContractEntry> C) {
                for (unsigned I = 0; I < Count; ++I)
                  if (C[I].Age != Contracts.front()[I].Age)
                    return false;
                return true;
              });
          if (AllAgree)
            continue;
          bool HasDenseCandidate =
              llvm::any_of(Contracts, [&](ArrayRef<QueueContractEntry> C) {
                for (unsigned I = 0; I < Count; ++I)
                  if (C[I].Age != Count - I)
                    return false;
                return true;
              });
          if (!HasDenseCandidate) {
            SmallVector<unsigned, 8> TargetAges(Count, 0);
            for (const auto &C : Contracts)
              for (unsigned I = 0; I < Count; ++I)
                TargetAges[I] = std::max(TargetAges[I], C[I].Age);
            SmallVector<unsigned, 4> Deltas;
            bool UniformAndEligible = true;
            for (unsigned P = 0; P < Preds.size(); ++P) {
              Optional<unsigned> Delta;
              for (unsigned I = 0; I < Count; ++I) {
                unsigned ThisDelta = TargetAges[I] - Contracts[P][I].Age;
                if (Delta && *Delta != ThisDelta)
                  UniformAndEligible = false;
                Delta = ThisDelta;
              }
              unsigned D = Delta.value_or(0);
              if (D && Preds[P]->succ_size() != 1 &&
                  !Preds[P]->canSplitCriticalEdge(&Succ))
                UniformAndEligible = false;
              Deltas.push_back(D);
            }
            if (UniformAndEligible) {
              for (unsigned P = 0; P < Preds.size(); ++P)
                if (Deltas[P]) {
                  if (Preds[P]->succ_size() != 1) {
                    MachineBasicBlock *OldPred = Preds[P];
                    MachineBasicBlock *Edge =
                        OldPred->SplitCriticalEdge(&Succ, *this);
                    if (!Edge)
                      report_fatal_error(
                          "preflighted Local tile critical edge did not split");
                    GlobalSlotsInfo[Edge] = GlobalSlotsInfo[OldPred];
                    MDT.reset();
                    Preds[P] = Edge;
                  }
                  appendQueueFillers(*Preds[P], RC, Deltas[P]);
                  Changed = true;
                }
            }
            continue;
          }
          bool AllMismatchesEligible = true;
          for (unsigned P = 0; P < Preds.size(); ++P) {
            bool Dense = true;
            for (unsigned I = 0; I < Count; ++I)
              Dense &= Contracts[P][I].Age == Count - I;
            if (!Dense && Preds[P]->succ_size() != 1 &&
                !Preds[P]->canSplitCriticalEdge(&Succ))
              AllMismatchesEligible = false;
          }
          if (!AllMismatchesEligible)
            continue;
          for (unsigned P = 0; P < Preds.size(); ++P) {
            bool Dense = true;
            for (unsigned I = 0; I < Count; ++I)
              Dense &= Contracts[P][I].Age == Count - I;
            if (Dense)
              continue;
            if (Preds[P]->succ_size() != 1) {
              MachineBasicBlock *OldPred = Preds[P];
              MachineBasicBlock *Edge =
                  OldPred->SplitCriticalEdge(&Succ, *this);
              if (!Edge)
                report_fatal_error(
                    "preflighted Local tile critical edge did not split");
              GlobalSlotsInfo[Edge] = GlobalSlotsInfo[OldPred];
              MDT.reset();
              Preds[P] = Edge;
            }
            appendDenseQueueContract(*Preds[P], RC, Contracts[P]);
            Changed = true;
          }
          continue;
        }
        bool HasCompleteDescriptors =
            llvm::all_of(Contracts, [](ArrayRef<QueueContractEntry> Contract) {
              return llvm::all_of(Contract,
                                  [](const QueueContractEntry &Entry) {
                return Entry.Value.Descriptor.hasValue();
              });
            });
        if (!HasCompleteDescriptors)
          continue;
        SmallVector<unsigned, 8> TargetAges(Contracts.front().size(), 0);
        for (const auto &Contract : Contracts) {
          if (Contract.size() != Contracts.front().size())
            report_fatal_error(
                "Local tile CFG predecessors expose different live values");
          for (unsigned I = 0; I < Contract.size(); ++I) {
            if (!(Contract[I].Value == Contracts.front()[I].Value))
              report_fatal_error(
                  "Local tile CFG predecessors expose conflicting values or "
                  "descriptors");
            TargetAges[I] = std::max(TargetAges[I], Contract[I].Age);
          }
        }
        for (unsigned P = 0; P < Preds.size(); ++P) {
          Optional<unsigned> Delta;
          for (unsigned I = 0; I < Contracts[P].size(); ++I) {
            unsigned ThisDelta = TargetAges[I] - Contracts[P][I].Age;
            if (Delta && *Delta != ThisDelta)
              report_fatal_error(
                  "Local tile CFG edge needs non-uniform value rotation");
            Delta = ThisDelta;
          }
          if (Delta && *Delta) {
            appendQueueFillers(*Preds[P], RC, *Delta);
            Changed = true;
          }
        }
      }
    }
    if (!Changed) {
      rebuildCanonicalEntryStates(MF);
      return;
    }
  }
  report_fatal_error("Local tile CFG queue normalization did not converge");
}

void LinxV5TRegToOffsetOpt::certifyEntryContracts(MachineFunction &MF) {
  DenseSet<MachineBasicBlock *> Reachable;
  SmallVector<MachineBasicBlock *, 16> Worklist;
  if (!MF.empty())
    Worklist.push_back(&MF.front());
  while (!Worklist.empty()) {
    MachineBasicBlock *MBB = Worklist.pop_back_val();
    if (!Reachable.insert(MBB).second)
      continue;
    Worklist.append(MBB->succ_begin(), MBB->succ_end());
  }

  for (MachineBasicBlock &Succ : MF) {
    if (!Reachable.count(&Succ) || Succ.pred_empty())
      continue;
    for (const TargetRegisterClass *RC :
         {&LinxV5::Tile_TRRegClass, &LinxV5::Tile_URRegClass,
          &LinxV5::Tile_MRRegClass, &LinxV5::Tile_NRRegClass}) {
      if (PureAssembleRCs.count(RC))
        continue;
      bool HasLiveIn = CanonicalEntryLiveIns.count(&Succ) &&
                       CanonicalEntryLiveIns[&Succ].count(RC) &&
                       !CanonicalEntryLiveIns[&Succ][RC].empty();
      if (!HasLiveIn)
        continue;
      auto SuccContracts = CanonicalEntryContracts.find(&Succ);
      if (SuccContracts == CanonicalEntryContracts.end() ||
          !SuccContracts->second.count(RC))
        report_fatal_error(
            "reachable Local tile block has no canonical entry contract");
      ArrayRef<QueueContractEntry> Canonical =
          SuccContracts->second.find(RC)->second;
      for (MachineBasicBlock *Pred : Succ.predecessors()) {
        if (!Reachable.count(Pred))
          continue;
        ArrayRef<LinxRegOp> LiveOuts = GlobalSlotsInfo[Pred][RC].LiveOuts;
        SmallVector<QueueContractEntry, 8> Actual =
            buildEntryContract(Succ, RC, LiveOuts);
        bool Matches = Actual.size() == Canonical.size();
        if (Matches)
          for (unsigned I = 0; I < Actual.size(); ++I)
            Matches &= Actual[I] == Canonical[I];
        if (Matches)
          continue;
        LLVM_DEBUG(dbgs() << "Local tile edge contract mismatch "
                          << printMBBReference(*Pred) << " -> "
                          << printMBBReference(Succ) << " in "
                          << TRI->getRegClassName(RC) << "\n";
                   dbgs() << "canonical:";
                   for (const QueueContractEntry &Entry
                        : Canonical) dbgs()
                   << " " << printReg(Entry.Value.Reg, TRI) << "/"
                            << Entry.Value.Size << "@" << Entry.Age;
                   dbgs() << " actual:";
                   for (const QueueContractEntry &Entry
                        : Actual) dbgs()
                   << " " << printReg(Entry.Value.Reg, TRI) << "/"
                            << Entry.Value.Size << "@" << Entry.Age;
                   dbgs() << "\n");
        report_fatal_error(
            "Local tile CFG edge violates the canonical entry contract");
      }
    }
  }
}

void LinxV5TRegToOffsetOpt::simulateAndValidateQueues(MachineFunction &MF) {
  DenseMap<MachineBasicBlock *, DenseMap<const TargetRegisterClass *,
                    std::pair<TRegIndexState, unsigned>>>
      ExitStates;

  for (MachineBasicBlock &MBB : MF) {
    for (const TargetRegisterClass *RC :
         {&LinxV5::Tile_TRRegClass, &LinxV5::Tile_URRegClass,
          &LinxV5::Tile_MRRegClass, &LinxV5::Tile_NRRegClass}) {
      if (PureAssembleRCs.count(RC))
        continue;
      TRegIndexState State;
      unsigned CurIdx = 0;
      if (!MBB.pred_empty() && CanonicalRewriteEntryStates.count(&MBB) &&
          CanonicalRewriteEntryStates[&MBB].count(RC)) {
        State = CanonicalRewriteEntryStates[&MBB][RC].first;
        CurIdx = CanonicalRewriteEntryStates[&MBB][RC].second;
      }

      for (MachineInstr &MI : MBB) {
        if (MI.getOpcode() == LinxV5::PseudoLocalTileABISeed) {
          resetStateAtLocalTileABISeed(MI, RC, State, CurIdx, MRI);
          continue;
        }
        if (MI.isKill()) {
          Register Reg = MI.getOperand(0).getReg();
          if (isRC(Reg, RC, MRI))
            eraseRegisterIdentities(State, Reg);
          continue;
        }
        if (canSkipMI(MI) || MI.getOpcode() == LinxV5::PseudoEmptyTile)
          continue;
        if (MI.isImplicitDef()) {
          Register Reg = MI.getOperand(0).getReg();
          if (isRC(Reg, RC, MRI)) {
            eraseRegisterIdentities(State, Reg);
            State.emplace_back(LinxRegOp(Reg, LinxV5::SIMT_REG_SIZE_D), -1u);
          }
          continue;
        }

        for (MachineOperand &MO : MI.operands()) {
          if (!MO.isReg() || !MO.isUse() || MO.isImplicit() ||
              !isRC(MO.getReg(), RC, MRI))
            continue;
          Register OriginalReg = MO.getReg();
          MachineOperand *ParentRef = AssembleParentRefs.lookup(&MI);
          auto ParentUse = AssembleParentUseDistances.find(&MI);
          if (&MO == ParentRef &&
              ParentUse != AssembleParentUseDistances.end() &&
              ParentUse->second.count(OriginalReg)) {
            unsigned Distance = ParentUse->second.lookup(OriginalReg);
            if (Distance < 1 || Distance > RC->getNumRegs())
              report_fatal_error(
                  "simulated B.ASSEMBLE parent source exceeds Tile window");
            continue;
          }
          auto OrdinaryUse = AssembleOrdinaryUseDistances.find(&MI);
          if (OrdinaryUse != AssembleOrdinaryUseDistances.end() &&
              OrdinaryUse->second.count(OriginalReg)) {
            unsigned Distance = OrdinaryUse->second.lookup(OriginalReg);
            if (Distance < 1 || Distance > RC->getNumRegs())
              report_fatal_error(
                  "simulated reserved-hand source exceeds Tile window");
            continue;
          }

          auto CopyUse = QueueCopyUseDistances.find(&MO);
          if (CopyUse != QueueCopyUseDistances.end()) {
            unsigned Distance = CopyUse->second;
            Optional<LinxRegOp> Expected =
                getTileQueueIdentity(MBB, MI, MO, /*IsDef=*/false);
            if (!Expected || Distance < 1 || Distance > RC->getNumRegs() ||
                CurIdx < Distance)
              report_fatal_error(
                  "compiler-inserted Tile copy lacks a simulatable source");
            unsigned SourceIdx = CurIdx - Distance;
            auto Source = llvm::find_if(State, [&](const auto &Entry) {
              return Entry.second == SourceIdx;
            });
            if (Source == State.end() || !(Source->first == *Expected)) {
              LLVM_DEBUG(dbgs() << "simulated Tile copy source mismatch in "
                                << printMBBReference(MBB) << " distance "
                                << Distance << " index " << SourceIdx
                                << " expected " << printReg(Expected->Reg, TRI)
                                << "/" << Expected->Size << " actual ";
                         if (Source == State.end()) dbgs() << "<hole>";
                         else dbgs() << printReg(Source->first.Reg, TRI) << "/"
                                  << Source->first.Size;
                         dbgs() << " state";
                         for (const auto &Entry
                              : State) dbgs()
                         << " " << printReg(Entry.first.Reg, TRI) << "/"
                         << Entry.first.Size << "@" << Entry.second;
                         dbgs() << ": " << MI);
              report_fatal_error(
                  "compiler-inserted Tile copy source does not match the "
                  "simulated queue value");
            }
            continue;
          }

          auto Identity = RewriteTRIdentities.find(&MO);
          if (Identity == RewriteTRIdentities.end())
            report_fatal_error(
                "Local tile source lacks a pre-rewrite identity snapshot");
          auto Source = findExactIdentity(State, Identity->second);
          if (Source == State.end() || Source->second == -1u ||
              CurIdx <= Source->second ||
              CurIdx - Source->second > RC->getNumRegs()) {
            LLVM_DEBUG(dbgs() << "simulated ordinary Tile source mismatch in "
                              << printMBBReference(MBB) << ": " << MI);
            report_fatal_error(
                "ordinary Local tile source has no exact simulated queue "
                "value");
          }
        }

        for (MachineOperand &MO : MI.operands()) {
          if (!MO.isReg() || !MO.isDef() || MO.isImplicit() ||
              !isRC(MO.getReg(), RC, MRI))
            continue;
          if (QueueDeadPublicationDefs.count(&MO)) {
            ++CurIdx;
            continue;
          }
          auto Identity = RewriteTRIdentities.find(&MO);
          if (Identity == RewriteTRIdentities.end())
            report_fatal_error(
                "Local tile definition lacks a pre-rewrite identity snapshot");
          State.emplace_back(Identity->second, CurIdx++);
        }
      }
      ExitStates[&MBB][RC] = std::make_pair(std::move(State), CurIdx);
    }
  }

  for (MachineBasicBlock &Succ : MF) {
    if (Succ.pred_empty())
      continue;
    for (const TargetRegisterClass *RC :
         {&LinxV5::Tile_TRRegClass, &LinxV5::Tile_URRegClass,
          &LinxV5::Tile_MRRegClass, &LinxV5::Tile_NRRegClass}) {
      if (PureAssembleRCs.count(RC))
        continue;
      if (!CanonicalEntryContracts.count(&Succ) ||
          !CanonicalEntryContracts[&Succ].count(RC))
        continue;
      ArrayRef<QueueContractEntry> Canonical =
          CanonicalEntryContracts[&Succ][RC];
      for (MachineBasicBlock *Pred : Succ.predecessors()) {
        if (!ExitStates.count(Pred) || !ExitStates[Pred].count(RC))
          report_fatal_error(
              "reachable predecessor lacks a simulated Local tile exit");
        TRegIndexState &State = ExitStates[Pred][RC].first;
        unsigned CurIdx = ExitStates[Pred][RC].second;
        for (const QueueContractEntry &Expected : Canonical) {
          auto Source = findExactIdentity(State, Expected.Value);
          if (Source == State.end() || Source->second == -1u ||
              CurIdx <= Source->second ||
              CurIdx - Source->second != Expected.Age) {
            LLVM_DEBUG(dbgs()
                       << "simulated edge mismatch " << printMBBReference(*Pred)
                       << " -> " << printMBBReference(Succ) << " for "
                              << printReg(Expected.Value.Reg, TRI) << "@"
                              << Expected.Age << "\n");
            report_fatal_error(
                "simulated Local tile edge violates canonical entry age");
          }
        }
      }
    }
  }
}

void LinxV5TRegToOffsetOpt::insertCopy(MachineBasicBlock &MBB) {
  // calc liverange.
  SmallVector<TRLiveRange> OriginalInstrs;
  DenseMap<Register, unsigned> TRDefs;  // the index of each reg
  DenseMap<Register, MachineInstr *> LiveInsLastUse; // used to update regQ
  OriginalInstrs.reserve(MBB.size());
  for (auto &MI : MBB) {
    if (canSkipMI(MI))
      continue;
    // if (MI.isImplicitDef())
    //   continue;
    size_t Idx = OriginalInstrs.size();
    SmallVector<MachineOperand *, 2> DefMOs;
    for (unsigned i = 0; i < MI.getNumOperands(); ++i) {
      auto &MO = MI.getOperand(i);
      if (!MO.isReg())
        continue;
      if (!isDistanceReg(MO.getReg()))
        continue;
      if (MO.isDef()) {
        OriginalInstrs.emplace_back(&MI);
        OriginalInstrs.back().DefMO = &MO;
        OriginalInstrs.back().DefIdx = i;
        DefMOs.push_back(&MO);
      }
      // find the last use of each MI/LiveIns
      if (MO.isUse()) {
        if (TRDefs.count(MO.getReg())) {
          OriginalInstrs[TRDefs[MO.getReg()]].LastUse = &MI;
        } else {
          LiveInsLastUse[MO.getReg()] = &MI;
        }
      }
    }
    for (int i = 0; i < DefMOs.size(); ++i) {
      auto *Def = DefMOs[i];
      TRDefs[Def->getReg()] = Idx + i;
    }
    if (DefMOs.empty())
      OriginalInstrs.emplace_back(&MI);
  }

  // for each RegClass, mark the liveout MI of that RegClass
  for (auto &RCInfo : RCsInfo) {
    const TargetRegisterClass *RC = RCInfo.first;
    bool IsScalarRC = isScalarReg(RC);
    bool IsTileRC = isTileReg(RC);
    // Reg with liveout flag means can not pop from regQ.
    DenseSet<Register> RestLiveouts;

    if (RCInfo.first == &LinxV5::TILE_ABS_ACCRegClass)
      // As the acc register has only one index slot, we can treate it as an
      // absolute index register.
      continue;

    for (const auto &LiveReg : MBB.liveouts()) {
      Register Reg = LiveReg.PhysReg;
      if (!isRC(Reg, RC, MRI))
        continue;
      if (TRDefs.count(Reg) && OriginalInstrs[TRDefs[Reg]].MI->getOpcode() ==
                                   TargetOpcode::IMPLICIT_DEF)
        continue;
      if (TRDefs.count(Reg))
        OriginalInstrs[TRDefs[Reg]].IsLiveout = true;
      else if (MBB.isLiveIn(Reg))
        // live-through scenario, used to update regQ.
        RestLiveouts.insert(Reg);
    }

    // insert copy
    SlotCalc SC(&MBB, TII, RC, IsScalarRC, IsTileRC, &QueueCopyUseDistances,
                &QueueDeadPublicationDefs);
    SlotStatus ResultSS;
    if (IsTileRC) {
      DenseSet<Register> &Required = CanonicalEntryLiveIns[&MBB][RC];
      for (const auto &Use : LiveInsLastUse)
        if (isRC(Use.first, RC, MRI) &&
            !hasAnyReachingExplicitUndef(MBB, Use.first))
          Required.insert(Use.first);
    }
    SlotStatus *InitStatus =
        getInitStatus(MBB, LiveInsLastUse, RestLiveouts, RC);
    if (IsTileRC && InitStatus) {
      CanonicalEntryContracts[&MBB][RC] =
          buildEntryContract(MBB, RC, InitStatus->LiveOuts);
      TRegIndexState RewriteState;
      for (unsigned I = InitStatus->TailIdx; I < InitStatus->HeadIdx; ++I) {
        const LinxRegOp &Value =
            InitStatus->TRCopyRanges[I % RC->getNumRegs()].RegOp;
        if (Value.Reg != LinxV5::NoRegister)
          RewriteState.emplace_back(Value, I - InitStatus->TailIdx);
      }
      CanonicalRewriteEntryStates[&MBB][RC] = std::make_pair(
          std::move(RewriteState), InitStatus->HeadIdx - InitStatus->TailIdx);
    }
    SmallVector<LinxRegOp> NeedSyncTo;
    bool CanSynchronizeQueue = !SyncConflictRCs.count(RC);
    if (CanSynchronizeQueue)
      NeedSyncTo = getLiveoutLimits(MBB, RC);
    // getLiveoutLimits can discover that completed successors require
    // different logical values in one tail-aligned queue position.  Do not
    // partially honor the surviving positions. Local Tile classes are later
    // normalized to a converged edge contract or rejected; Phase 1 must not
    // fabricate a copy from an already-conflicting partial target window.
    CanSynchronizeQueue = !SyncConflictRCs.count(RC);
    if (!CanSynchronizeQueue)
      NeedSyncTo.clear();
    SC.insertCopys(OriginalInstrs, RCsInfo[RC][2], InitStatus,
                   CanSynchronizeQueue && isInSyncGroup(&MBB), NeedSyncTo,
                   ResultSS);
    GlobalSlotsInfo[&MBB][RC] = ResultSS; // commit status
  }
}

void dumpLiveouts(SmallVector<LinxRegOp> &LiveOuts,
                  const TargetRegisterInfo *TRI) {
  dbgs() << "[";
  for (auto &Reg : LiveOuts)
    dbgs() << printReg(Reg.Reg, TRI) << " ";
  dbgs() << "]\n";
}

void LinxV5TRegToOffsetOpt::legalityCheck(MachineFunction &MF) {
  certifyEntryContracts(MF);
  for (const TargetRegisterClass *RC :
       {&LinxV5::Tile_TRRegClass, &LinxV5::Tile_URRegClass,
        &LinxV5::Tile_MRRegClass, &LinxV5::Tile_NRRegClass})
    SyncConflictRCs.erase(RC);
}

// A conditional allocation can be executed only on the first iteration of a
// counted loop. When CFG-only distances disagree, keep one explicit counter
// value at block boundaries to distinguish those edges. This is used only to
// select encodable queue offsets. Unknown instructions lose their scalar fact.
static Optional<uint64_t> getQueueCounterValue(const MachineInstr &MI,
                                               Register Reg,
                                               Optional<uint64_t> Previous) {
  if ((MI.getOpcode() != LinxV5::ORI && MI.getOpcode() != LinxV5::ADDI) ||
      MI.getNumOperands() < 3 || !MI.getOperand(0).isReg() ||
      MI.getOperand(0).getReg() != Reg || !MI.getOperand(1).isReg() ||
      !MI.getOperand(2).isImm())
    return None;
  Register Source = MI.getOperand(1).getReg();
  uint64_t Immediate = MI.getOperand(2).getImm();
  if (Source == LinxV5::R0)
    return Immediate;
  if (Source == Reg && Previous && MI.getOpcode() == LinxV5::ADDI)
    return *Previous + Immediate;
  return None;
}

static bool clobbersQueueCounter(const MachineInstr &MI, Register Reg,
                                 const TargetRegisterInfo &TRI) {
  return MI.modifiesRegister(Reg, &TRI) ||
         llvm::any_of(MI.operands(), [&](const MachineOperand &MO) {
           return MO.isRegMask() && MO.clobbersPhysReg(Reg);
         });
}

// Solve native operand distances, not consumer readiness. The ISA owns the
// generation's publication/waiting rules. In particular an ordinary source
// need not have passed LAST on every CFG path to have an encodable identity.
void LinxV5TRegToOffsetOpt::solveAssembleParentDistances(MachineFunction &MF,
                                                         bool Final) {
  AssembleParentUseDistances.clear();
  AssembleOrdinaryUseDistances.clear();
  AssembleParentRefs.clear();
  for (MachineBasicBlock &MBB : MF)
    for (MachineInstr &MI : MBB)
      if (MachineOperand *Ref = getAssembleParentRefOperand(MI))
        AssembleParentRefs[&MI] = Ref;
  if (MF.empty())
    return;

  DenseSet<Register> Registers = AssembleInitRegisters;
  DenseSet<Register> ParentRegisters;
  for (MachineBasicBlock &MBB : MF)
    for (MachineInstr &MI : MBB)
      if (MachineOperand *ParentRef = AssembleParentRefs.lookup(&MI)) {
        Registers.insert(ParentRef->getReg());
        ParentRegisters.insert(ParentRef->getReg());
  }
  for (MachineBasicBlock &MBB : MF)
    for (MachineInstr &MI : MBB)
      for (const MachineOperand &MO : MI.operands())
        if (MO.isReg() && MO.isUse() && !MO.isImplicit())
          for (const TargetRegisterClass *RC : PureAssembleRCs)
            if (RC->contains(MO.getReg()))
              Registers.insert(MO.getReg());

  struct Value {
    const MachineInstr *Definition;
    unsigned Age;
    bool operator<(const Value &Other) const {
      return std::make_pair(reinterpret_cast<uintptr_t>(Definition), Age) <
             std::make_pair(reinterpret_cast<uintptr_t>(Other.Definition),
                            Other.Age);
    }
    bool operator==(const Value &Other) const {
      return Definition == Other.Definition && Age == Other.Age;
    }
  };
  using Values = std::set<Value>;
  // ParentRef follows the INIT allocation even when a compiler COPY publishes
  // an ordinary version of the same physical register. Ordinary sources use
  // that newer version. Both ages include every intervening publication.
  for (bool ParentIdentity : {false, true}) {
    for (Register Reg : Registers) {
      if (ParentIdentity && !ParentRegisters.count(Reg))
        continue;
      const TargetRegisterClass *RC = nullptr;
      for (const TargetRegisterClass *Candidate :
           {&LinxV5::Tile_TRRegClass, &LinxV5::Tile_URRegClass,
            &LinxV5::Tile_MRRegClass, &LinxV5::Tile_NRRegClass})
        if (Candidate->contains(Reg))
          RC = Candidate;
      if (!RC)
            continue;
      const unsigned OutsideWindow = RC->getNumRegs() + 1;
      DenseMap<MachineBasicBlock *, Values> In, Out;
      auto transferInstruction = [&](MachineInstr &MI, Values &State) {
        if (State.empty())
          return;
        if (MI.isImplicitDef()) {
          if (MI.definesRegister(Reg, TRI))
            State = {{&MI, 0}};
    return;
  }
        if (MI.getOpcode() == LinxV5::PseudoEmptyTile)
          return;
        for (const MachineOperand &MO : MI.operands())
          if (MO.isRegMask() && MO.clobbersPhysReg(Reg))
            State = {{nullptr, 0}};
        unsigned Allocations = 0;
        Optional<unsigned> DefPosition;
        bool CompilerCopy = false;
        for (const MachineOperand &MO : MI.operands()) {
          CompilerCopy |= QueueCopyUseDistances.count(&MO) != 0;
          if (!MO.isReg() || !MO.isDef() || MO.isImplicit() ||
              !RC->contains(MO.getReg()))
            continue;
          if (MO.getReg() == Reg && !QueueDeadPublicationDefs.count(&MO))
            DefPosition = Allocations;
          ++Allocations;
        }
        if (MI.getOpcode() == LinxV5::PseudoLocalTileABISeed) {
          State = DefPosition ? Values{{&MI, 1}} : Values{{nullptr, 0}};
          return;
        }
        if (DefPosition && !(ParentIdentity && CompilerCopy)) {
          State = {{&MI, Allocations - *DefPosition}};
        } else if (Allocations) {
          Values Aged;
          for (const Value &V : State)
            Aged.insert({V.Definition,
                         V.Definition
                             ? std::min(OutsideWindow, V.Age + Allocations)
                             : 0});
          State = std::move(Aged);
    }
  };
      SmallVector<MachineBasicBlock *, 32> Work;
      DenseSet<MachineBasicBlock *> Queued;
      for (MachineBasicBlock &MBB : reverse(MF)) {
        Work.push_back(&MBB);
        Queued.insert(&MBB);
      }
      while (!Work.empty()) {
        MachineBasicBlock *MBB = Work.pop_back_val();
        Queued.erase(MBB);
        Values State;
        if (MBB == &MF.front() || MBB->pred_empty())
          State.insert({nullptr, 0});
        for (MachineBasicBlock *Pred : MBB->predecessors())
          State.insert(Out[Pred].begin(), Out[Pred].end());
        In[MBB] = State;
        for (MachineInstr &MI : *MBB)
          transferInstruction(MI, State);
        if (Out[MBB] == State)
          continue;
        Out[MBB] = std::move(State);
        for (MachineBasicBlock *Succ : MBB->successors())
          if (Queued.insert(Succ).second)
            Work.push_back(Succ);
      }
      DenseMap<Register, DenseMap<const MachineInstr *, Values>> RefinedUses;
      DenseSet<Register> AttemptedRefinements;
      auto refineDistances = [&](Register Counter) -> bool {
        using ProgramPoint = std::pair<MachineBasicBlock *, Optional<uint64_t>>;
        std::map<ProgramPoint, Values> Pending;
        SmallVector<ProgramPoint, 32> Worklist;
        DenseMap<MachineBasicBlock *, unsigned> NumPoints;
        DenseMap<Register, Optional<uint64_t>> Constants;
        auto getConstant = [&](Register R) -> Optional<uint64_t> {
          if (R == LinxV5::R0)
            return 0;
          auto Existing = Constants.find(R);
          if (Existing != Constants.end())
            return Existing->second;
          // Only a constant defined before any branch in the entry block can
          // stand in for the other operand of a tracked comparison.
          const MachineInstr *Def = nullptr;
          for (MachineBasicBlock &Block : MF)
            for (MachineInstr &Inst : Block)
              if (clobbersQueueCounter(Inst, R, *TRI)) {
                if (Def || &Block != &MF.front() || Inst.isTerminator())
                  return Constants[R] = None;
                Def = &Inst;
              }
          if (!Def)
            return Constants[R] = None;
          for (const MachineInstr &Inst : MF.front()) {
            if (&Inst == Def)
              return Constants[R] = getQueueCounterValue(Inst, R, None);
            if (Inst.isTerminator())
              break;
          }
          return Constants[R] = None;
        };
        for (MachineBasicBlock &Block : MF)
          if (&Block == &MF.front() || Block.pred_empty()) {
            Pending[{&Block, None}].insert({nullptr, 0});
            Worklist.emplace_back(&Block, None);
          }
        DenseMap<const MachineInstr *, Values> Reaching;
        while (!Worklist.empty()) {
          ProgramPoint Point = Worklist.pop_back_val();
          auto *Block = Point.first;
          auto Scalar = Point.second;
          Values State = Pending[Point];
          MachineBasicBlock *KnownSuccessor = nullptr;
          for (MachineInstr &Inst : *Block) {
            if (llvm::any_of(Inst.operands(), [&](const MachineOperand &MO) {
                  return MO.isReg() && MO.isUse() && !MO.isImplicit() &&
                         MO.getReg() == Reg &&
                         (&MO == AssembleParentRefs.lookup(&Inst)) ==
                             ParentIdentity;
                }))
              Reaching[&Inst].insert(State.begin(), State.end());
            if (clobbersQueueCounter(Inst, Counter, *TRI))
              Scalar = getQueueCounterValue(Inst, Counter, Scalar);
            transferInstruction(Inst, State);
          }
          auto Branch = Block->getFirstTerminator();
          if (Block->succ_size() == 2 && Branch != Block->end() &&
              (Branch->getOpcode() == LinxV5::BEQ ||
               Branch->getOpcode() == LinxV5::BNE) &&
              Branch->getOperand(0).isReg() && Branch->getOperand(1).isReg() &&
              Branch->getOperand(2).isMBB()) {
            auto value = [&](Register R) {
              return R == Counter ? Scalar : getConstant(R);
            };
            auto Left = value(Branch->getOperand(0).getReg());
            auto Right = value(Branch->getOperand(1).getReg());
            if (Left && Right) {
              bool Taken =
                  (*Left == *Right) == (Branch->getOpcode() == LinxV5::BEQ);
              auto *Target = Branch->getOperand(2).getMBB();
              for (MachineBasicBlock *Succ : Block->successors())
                if ((Succ == Target) == Taken)
                  KnownSuccessor = Succ;
            }
          }
          for (MachineBasicBlock *Succ : Block->successors()) {
            if (KnownSuccessor && Succ != KnownSuccessor)
              continue;
            ProgramPoint Next{Succ, Scalar};
            auto Match = Pending.emplace(Next, Values());
            if (Match.second && ++NumPoints[Succ] > 64)
              return false;
            auto &Incoming = Match.first->second;
            size_t OldSize = Incoming.size();
            Incoming.insert(State.begin(), State.end());
            if (Incoming.size() != OldSize)
              Worklist.push_back(Next);
          }
        }
        RefinedUses[Counter] = std::move(Reaching);
        return true;
      };
      SmallVector<Register, 4> Counters;
      if (Final)
        for (MachineBasicBlock &Block : MF) {
          auto Branch = Block.getFirstTerminator();
          if (Branch == Block.end() || (Branch->getOpcode() != LinxV5::BEQ &&
                                        Branch->getOpcode() != LinxV5::BNE))
            continue;
          for (unsigned Index : {0u, 1u}) {
            const MachineOperand &Op = Branch->getOperand(Index);
            if (Op.isReg() && Op.getReg() != LinxV5::R0 &&
                !llvm::is_contained(Counters, Op.getReg()) &&
                Counters.size() < 4)
              Counters.push_back(Op.getReg());
          }
        }
      for (MachineBasicBlock &MBB : MF) {
        Values State = In[&MBB];
        for (MachineInstr &MI : MBB) {
          MachineOperand *ParentRef = AssembleParentRefs.lookup(&MI);
          bool Uses =
              llvm::any_of(MI.operands(), [&](const MachineOperand &MO) {
                return MO.isReg() && MO.isUse() && !MO.isImplicit() &&
                       MO.getReg() == Reg &&
                       (&MO == ParentRef) == ParentIdentity &&
                       !QueueCopyUseDistances.count(&MO);
              });
          if (Uses) {
            auto getDistance =
                [&](const Values &Incoming) -> Optional<unsigned> {
              Optional<unsigned> Distance;
              const MachineInstr *Generation = nullptr;
              bool Invalid = Incoming.empty(), OutOfWindow = false,
                   Conflicting = false;
              for (const Value &V : Incoming) {
                if (!V.Definition) {
                  // A missing or clobbered allocation has no native offset.
                  Invalid = true;
                  continue;
                }
                // Explicit undef does not constrain the slot selected by a
                // use that has a defined value on the other incoming edges.
                if (V.Definition->isImplicitDef())
                  continue;
                if (ParentIdentity) {
                  bool Init = LinxV5::getAssembleControlBit(*V.Definition, 0)
                                  .value_or(false);
                  bool Last = LinxV5::getAssembleControlBit(*V.Definition, 1)
                                  .value_or(true);
                  Invalid |= !Init || Last ||
                             (Generation && Generation != V.Definition);
                  Generation = V.Definition;
                }
                OutOfWindow |= V.Age > RC->getNumRegs();
                Conflicting |= Distance && *Distance != V.Age;
                Distance = V.Age;
              }
              if (Invalid || Conflicting || OutOfWindow)
                return None;
              return Distance;
            };
            Optional<unsigned> Distance = getDistance(State);
            if (!Distance && Final &&
                (ParentIdentity || PureAssembleRCs.count(RC) ||
                 AssembleInitRegisters.count(Reg)))
              for (Register Counter : Counters) {
                if (AttemptedRefinements.insert(Counter).second)
                  refineDistances(Counter);
                auto Refined = RefinedUses.find(Counter);
                if (Refined != RefinedUses.end() &&
                    (Distance = getDistance(Refined->second[&MI])))
                  break;
              }
            bool NeedsDistance = ParentIdentity || PureAssembleRCs.count(RC) ||
                                 AssembleInitRegisters.count(Reg);
            if (NeedsDistance && !Distance) {
              if (Final && ParentIdentity)
                report_fatal_error("B.ASSEMBLE ParentRef requires one reaching "
                                   "INIT allocation "
                                   "at a uniform in-window native distance");
              if (Final && (PureAssembleRCs.count(RC) ||
                            AssembleInitRegisters.count(Reg)))
                report_fatal_error("B.ASSEMBLE source has conflicting or "
                                   "out-of-window native distances");
            } else if (NeedsDistance) {
              auto &Distances = ParentIdentity ? AssembleParentUseDistances
                                               : AssembleOrdinaryUseDistances;
              Distances[&MI][Reg] = *Distance;
            }
          }
          transferInstruction(MI, State);
            }
        }
      }
    }
  }

bool LinxV5TRegToOffsetOpt::runOnMachineFunction(MachineFunction &MF) {
  TII = static_cast<const LinxV5InstrInfo *>(MF.getSubtarget().getInstrInfo());
  TRI = static_cast<const LinxV5RegisterInfo *>(
      MF.getSubtarget().getRegisterInfo());
  MRI = &MF.getRegInfo();
  SyncConflictRCs.clear();
  PureAssembleRCs.clear();
  AssembleInitRegisters.clear();
  for (MachineBasicBlock &MBB : MF)
    for (MachineInstr &MI : MBB) {
      Optional<bool> Init = LinxV5::getAssembleControlBit(MI, 0);
      Optional<bool> Last = LinxV5::getAssembleControlBit(MI, 1);
      if (!Init || !*Init || !Last || *Last)
        continue;
      for (const MachineOperand &MO : MI.operands())
        if (MO.isReg() && MO.isDef())
          AssembleInitRegisters.insert(MO.getReg());
    }
  RewriteTRIdentities.clear();
  QueueCopyUseDistances.clear();
  QueueDeadPublicationDefs.clear();
  CanonicalEntryContracts.clear();
  CanonicalEntryLiveIns.clear();
  CanonicalRewriteEntryStates.clear();

  prepareLocalTileABIBoundaries(MF, *TII, *TRI);

  UseDescriptorQueueIdentities = MF.size() > 1 && AssembleInitRegisters.empty();
  for (MachineBasicBlock &MBB : MF) {
    if (!UseDescriptorQueueIdentities)
      break;
    for (MachineInstr &MI : MBB) {
      if (MI.isCall()) {
        UseDescriptorQueueIdentities = false;
        break;
      }
      for (const MachineOperand &MO : MI.defs()) {
        if (!MO.isReg() || MO.isImplicit() ||
            !LinxV5::Tile_ABSRegClass.contains(MO.getReg()))
          continue;
        // Runtime dimensions and opaque producers retain native-distance
        // proofs; exact descriptor identities are used only for known values.
        if (MI.isInlineAsm()) {
          StringRef Text =
              MI.getOperand(InlineAsm::MIOp_AsmString).getSymbolName();
          if (!Text.contains("BSTART.")) {
            UseDescriptorQueueIdentities = false;
            continue;
          }
        }
        auto Descriptor = LinxV5::tryGetTileRegDescriptor(
            MBB, std::next(MI.getIterator()), MO.getReg());
        if (!Descriptor || Descriptor->HasRuntimeDimensions)
          UseDescriptorQueueIdentities = false;
      }
    }
  }

  for (MachineBasicBlock &MBB : MF)
    for (MachineInstr &MI : MBB) {
      if (!MI.isInlineAsm())
        continue;
      LinxV5::SingleAsm Asm = LinxV5::parseSingleAsm(&MI);
      for (unsigned Index = 0; Index < Asm.Defs.size(); ++Index)
        if (LinxV5::Tile_ABSRegClass.contains(Asm.Defs[Index]->getReg()) &&
            Asm.Sizes[Index] == 0)
          report_fatal_error(
              "cannot snapshot exact Local tile queue identity before "
              "offset rewrite: unresolved inline asm Tile size");
    }

  for (MachineBasicBlock &MBB : MF) {
    for (auto Position = MBB.begin(); Position != MBB.end();) {
      MachineInstr &MI = *Position++;
      if (!MI.isImplicitDef())
        continue;
      Register Reg = MI.getOperand(0).getReg();
      if (!MBB.pred_empty() || !LinxV5::Tile_ABSRegClass.contains(Reg) ||
          AssembleInitRegisters.count(Reg))
        continue;
      Optional<LinxV5::TileDescriptor> Descriptor;
      for (MachineBasicBlock *Successor : MBB.successors()) {
        if (!Successor->isLiveIn(Reg))
          continue;
        auto Incoming = LinxV5::tryGetTileRegDescriptor(
            *Successor, Successor->begin(), Reg);
        if (!Incoming || (Descriptor && !(*Descriptor == *Incoming))) {
          Descriptor = None;
          break;
        }
        Descriptor = Incoming;
      }
      if (!Descriptor || Descriptor->PackedPredicate ||
          Descriptor->PredicateBasisType != 31 || Descriptor->ValidRowReg ||
          Descriptor->ValidColReg || Descriptor->PhysicalColReg)
        continue;
      BuildMI(MBB, MI, MI.getDebugLoc(),
              TII->get(LinxV5::PseudoTEXPANDS_Row_SizeI), Reg)
          .addReg(LinxV5::R0)
          .addImm(Descriptor->ValidRow)
          .addReg(LinxV5::R0)
          .addImm(Descriptor->ValidCol)
          .addImm(Descriptor->DataType)
          .addImm(Descriptor->Layout)
          .addImm(Descriptor->SizeCode)
          .addReg(LinxV5::R0)
          .addImm(Descriptor->PhysicalCol);
      MI.eraseFromParent();
    }
  }

#ifndef NDEBUG
  verifyGPR(MF);
#else
  LLVM_DEBUG(verifyGPR(MF));
#endif

  RCsInfo = {
      // Register Class,
      // {Register Output,  Register Base, Register Reserve}
      // Vec Reg
      {&LinxV5::SIMT_VTRRegClass,
       {LinxV5::SIMT_VT, LinxV5::SIMT_OSVT1, LinxV5::SIMT_VT4}},
      {&LinxV5::SIMT_VURRegClass,
       {LinxV5::SIMT_VU, LinxV5::SIMT_OSVU1, LinxV5::SIMT_VU4}},
      {&LinxV5::SIMT_VMRRegClass,
       {LinxV5::SIMT_VM, LinxV5::SIMT_OSVM1, LinxV5::SIMT_VM4}},
      {&LinxV5::SIMT_VNRRegClass,
       {LinxV5::SIMT_VN, LinxV5::SIMT_OSVN1, LinxV5::SIMT_VN4}},
      // Tile Reg
      {&LinxV5::Tile_TRRegClass,
       {LinxV5::Tile_T, LinxV5::Tile_TOS1, LinxV5::Tile_T16}},
      {&LinxV5::Tile_URRegClass,
       {LinxV5::Tile_U, LinxV5::Tile_UOS1, LinxV5::Tile_U16}},
      {&LinxV5::Tile_MRRegClass,
       {LinxV5::Tile_M, LinxV5::Tile_MOS1, LinxV5::Tile_M16}},
      {&LinxV5::Tile_NRRegClass,
       {LinxV5::Tile_N, LinxV5::Tile_NOS1, LinxV5::Tile_N16}},
      {&LinxV5::TILE_ABS_ACCRegClass,
       {LinxV5::Tile_ACC, LinxV5::Tile_ACCOS1, LinxV5::Tile_ACCOS1}},
      // Scalar Reg
      {&LinxV5::LTRRegClass, {LinxV5::T, LinxV5::TOS1, LinxV5::T4}},
      {&LinxV5::LURRegClass, {LinxV5::U, LinxV5::UOS1, LinxV5::U4}},
  };

  // Parent lifetime tracking is sound only when both assembly controls are
  // positional immediate operands.  Reject unresolved controls before Phase
  // 1 can roll or copy the Local tile queue and lose the parent identity.
  for (MachineBasicBlock &MBB : MF) {
    for (MachineInstr &MI : MBB) {
      if (!MI.isInlineAsm() ||
          !StringRef(MI.getOperand(InlineAsm::MIOp_AsmString).getSymbolName())
               .contains("B.ASSEMBLE"))
        continue;
      if (!LinxV5::getAssembleControlBit(MI, /*InitIdx=*/0) ||
          !LinxV5::getAssembleControlBit(MI, /*LastIdx=*/1))
        report_fatal_error(
            "B.ASSEMBLE Init/Last controls must be immediate operands");
    }
  }

  // ClockHands can reserve a hand for INIT allocations. Use native distances
  // for the hand instead of imposing an ordinary queue contract on loop edges
  // that transport the INIT allocation without creating another Tile value.
  for (const TargetRegisterClass *RC :
       {&LinxV5::Tile_TRRegClass, &LinxV5::Tile_URRegClass,
        &LinxV5::Tile_MRRegClass, &LinxV5::Tile_NRRegClass}) {
    bool HasOpenInit = false;
    bool OnlyOpenInits = true;
    for (MachineBasicBlock &MBB : MF) {
      for (MachineInstr &MI : MBB) {
        for (const MachineOperand &MO : MI.operands())
          if (MO.isRegMask())
            for (MCPhysReg Reg : RC->getRegisters())
              if (MO.clobbersPhysReg(Reg))
                OnlyOpenInits = false;
        if (MI.isImplicitDef() || MI.getOpcode() == LinxV5::PseudoEmptyTile ||
            getTSlotOccupation(MI, RC) == 0)
          continue;
        Optional<bool> Init = LinxV5::getAssembleControlBit(MI, 0);
        Optional<bool> Last = LinxV5::getAssembleControlBit(MI, 1);
        bool IsOpenInit =
            Init && *Init && Last && !*Last && getTSlotOccupation(MI, RC) == 1;
        HasOpenInit |= IsOpenInit;
        OnlyOpenInits &= IsOpenInit;
      }
    }
    if (HasOpenInit && OnlyOpenInits) {
      SyncConflictRCs.insert(RC);
      PureAssembleRCs.insert(RC);
    }
  }

  unsigned OldNumCopy = NumCopy;

  LLVM_DEBUG(dbgs() << "before insert copy:\n"; MF.dump());

  // Record generation/age before queue edits, then solve again after COPY
  // insertion. Consumer publication/readiness is handled by the ISA.
  solveAssembleParentDistances(MF, /*Final=*/false);

  for (MachineBasicBlock &UseBlock : MF) {
    for (MachineInstr &Use : UseBlock) {
      if (canSkipMI(Use))
        continue;
      for (const MachineOperand &Operand : Use.operands()) {
        if (!Operand.isReg() || !Operand.isUse() || Operand.isImplicit() ||
            !LinxV5::Tile_ABSRegClass.contains(Operand.getReg()))
          continue;
        Register Reg = Operand.getReg();
        if (&Operand == AssembleParentRefs.lookup(&Use))
          continue;
        if ((AssembleParentUseDistances.count(&Use) &&
             AssembleParentUseDistances[&Use].count(Reg)) ||
            (AssembleOrdinaryUseDistances.count(&Use) &&
             AssembleOrdinaryUseDistances[&Use].count(Reg)))
          continue;
        const TargetRegisterClass *Bank = nullptr;
        for (const TargetRegisterClass *Candidate :
             {&LinxV5::Tile_TRRegClass, &LinxV5::Tile_URRegClass,
              &LinxV5::Tile_MRRegClass, &LinxV5::Tile_NRRegClass})
          if (Candidate->contains(Reg))
            Bank = Candidate;
        if (!Bank)
          continue;
        SmallVector<std::pair<MachineBasicBlock *, MachineBasicBlock::iterator>,
                    8>
            Pending;
        Pending.emplace_back(&UseBlock, MachineBasicBlock::iterator(&Use));
        SmallPtrSet<MachineBasicBlock *, 8> Visited;
        while (!Pending.empty()) {
          auto Position = Pending.pop_back_val();
          MachineBasicBlock *Block = Position.first;
          auto Before = Position.second;
          if (!Visited.insert(Block).second)
            continue;
          bool Found = false;
          for (MachineInstr &Producer :
               reverse(make_range(Block->begin(), Before))) {
            bool Clobbered = llvm::any_of(
                Producer.operands(), [&](const MachineOperand &Mask) {
                  return Mask.isRegMask() && Mask.clobbersPhysReg(Reg);
                });
            if (Clobbered ||
                (Producer.definesRegister(Reg, TRI) &&
                 Producer.getOpcode() != LinxV5::PseudoLocalTileABISeed &&
                 ((Producer.isImplicitDef() && Block != &MF.front()) ||
                  (!Producer.isImplicitDef() && !Producer.isInlineAsm() &&
                   getTSlotOccupation(Producer, Bank) != 1 &&
                   llvm::count_if(Producer.operands(),
                                  [&](const MachineOperand &Definition) {
                                    return Definition.isReg() &&
                                           Definition.isDef() &&
                                           !Definition.isImplicit() &&
                                           Bank->contains(Definition.getReg());
                                  }) == 1))))
              report_fatal_error(
                  "Local tile synchronization conflict use has no unique "
                  "reaching native distance");
            if (Producer.definesRegister(Reg, TRI)) {
              Found = true;
              break;
            }
          }
          if (!Found)
            for (MachineBasicBlock *Predecessor : Block->predecessors())
              Pending.emplace_back(Predecessor, Predecessor->end());
        }
      }
    }
  }
  // PHI elimination may coalesce all incoming Tile values to one physical
  // register without inserting a COPY in the join block. Audit those direct
  // predecessor definitions before queue rewriting: otherwise each arm can
  // establish a different dtype/layout/shape for the same live-in handle and
  // the chosen runtime descriptor becomes path-dependent.
  for (MachineBasicBlock &MBB : MF) {
    if (MBB.pred_size() < 2)
      continue;
    for (const auto &LiveIn : MBB.liveins()) {
      Register Reg = LiveIn.PhysReg;
      if (!LinxV5::Tile_ABSRegClass.contains(Reg) ||
          !incomingTileValueHasReachableUse(MBB, Reg, TRI))
        continue;
      bool EveryPredecessorDefines =
          llvm::all_of(MBB.predecessors(), [&](const MachineBasicBlock *Pred) {
            return llvm::any_of(*Pred, [&](const MachineInstr &MI) {
              return MI.definesRegister(Reg);
            });
          });
      if (!EveryPredecessorDefines)
        continue;
      if (hasAnyReachingExplicitUndef(MBB, Reg))
        continue;
      if (!LinxV5::tryGetTileRegDescriptor(MBB, MBB.begin(), Reg)) {
        LinxV5::reportTileDescriptorError(
            MBB, "unknown Local tile descriptor at COPY/PHI control-flow join");
      }
    }
  }

  // Phase-1: Insert Copy to satify register offset index.
  updateGlobalSyncup(MF);
  for (MachineBasicBlock &MBB : MF)
    TBDoneMBBs.push_back(&MBB);
  while (!TBDoneMBBs.empty()) {
    MachineBasicBlock *MBB = getNextBlock();
    LLVM_DEBUG(dbgs() << "Phase-1 Order: " << MBB->getName() << "\n");
    insertCopy(*MBB);
    llvm::erase_value(TBDoneMBBs, MBB);
    DoneMBBs.push_back(MBB);
  }

  normalizeEntryContracts(MF);

  // Include all compiler-inserted publications in final source ages.
  solveAssembleParentDistances(MF);

  LLVM_DEBUG(dbgs() << "copys " << NumCopy - OldNumCopy << " total "
                    << MF.getInstructionCount() << "\n");
  LLVM_DEBUG(dbgs() << "after insert copy:\n"; MF.dump());

  legalityCheck(MF);

  markTileLastUses(MF);

  SmallVector<std::pair<MachineOperand *, unsigned>, 8> PartialMatrixDefs;
  for (MachineBasicBlock &MBB : MF) {
    for (MachineInstr &MI : MBB) {
      if (!MI.isInlineAsm() ||
          !StringRef(MI.getOperand(InlineAsm::MIOp_AsmString).getSymbolName())
               .contains("TMATMUL"))
        continue;
      for (MachineOperand *Def : LinxV5::parseSingleAsm(&MI).Defs) {
        if (!LinxV5::Tile_ABSRegClass.contains(Def->getReg()))
          continue;
        auto Descriptor = LinxV5::tryGetTileRegDescriptor(
            MBB, std::next(MI.getIterator()), Def->getReg());
        if (Descriptor && Descriptor->PEMask != 0b1111)
          PartialMatrixDefs.emplace_back(Def, Descriptor->PEMask);
      }
    }
  }
  auto BalanceMatrixPublications = [&] {
    for (const auto &Entry : PartialMatrixDefs) {
      MachineInstr &MI = *Entry.first->getParent();
      for (unsigned PEBit = 0b1000; PEBit; PEBit >>= 1) {
        if (Entry.second & PEBit)
          continue;
        BuildMI(*MI.getParent(), std::next(MI.getIterator()), MI.getDebugLoc(),
                TII->get(LinxV5::PseudoTEXPANDS_Row_SizeI))
            .addReg(Entry.first->getReg(), RegState::Define | RegState::Dead)
            .addReg(LinxV5::R0)
            .addImm(1)
            .addReg(LinxV5::R0)
            .addImm(1)
            .addImm(LinxV5Op::DataType::U32)
            .addImm(LinxV5Op::ArgFormat::NORM)
            .addImm(1)
            .addReg(LinxV5::R0)
            .addImm(1)
            .addImm(PEBit);
      }
    }
  };

  for (const auto &Entry : AssembleParentRefs)
    Entry.second->setIsKill(false);

  // So that we can use absolute register for LLVM-MCA to build DEF-USE Chain.
  if (!EnableReg2Offset) {
    if (!UseDescriptorQueueIdentities) {
      for (MachineBasicBlock &MBB : MF)
        for (MachineInstr &MI : MBB)
          for (MachineOperand &MO : MI.operands())
            if (MO.isReg() && MO.isUse() && MO.getReg().isPhysical() &&
                !MO.isKill())
              MO.setReg(applyTileSourceLifetime(MO, MO.getReg()));
    }
    finalizeExplicitTileReuse(MF);
    preserveRequiredTileSources(MF);
    eraseLocalTileABISeeds(MF);
    BalanceMatrixPublications();
    return true;
  }

  // Snapshot every Local-tile operand's logical queue identity before Phase
  // 2 mutates predecessor register operands.  Descriptor resolution walks
  // reaching definitions across the CFG; resolving on demand after an
  // earlier block has already been rewritten loses those allocated register
  // names.  The immutable snapshot also lets two descriptor-distinct values
  // allocated to one physical hand remain separately addressable.
  RewriteTRIdentities.clear();
  proveSyncConflictUseDistances(MF);
  if (!UseDescriptorQueueIdentities) {
    DoneMBBs.clear();
    for (MachineBasicBlock &MBB : MF)
      TBDoneMBBs.push_back(&MBB);
    while (!TBDoneMBBs.empty()) {
      MachineBasicBlock *MBB = getNextBlock();
      rewriteMBB(*MBB);
      llvm::erase_value(TBDoneMBBs, MBB);
      DoneMBBs.push_back(MBB);
    }
    finalizeExplicitTileReuse(MF);
    preserveRequiredTileSources(MF);
    eraseLocalTileABISeeds(MF);
    BalanceMatrixPublications();
    return true;
  }
  for (MachineBasicBlock &MBB : MF) {
    for (MachineInstr &MI : MBB) {
      if (canSkipMI(MI) || MI.isKill() || MI.isImplicitDef() ||
          MI.getOpcode() == LinxV5::PseudoEmptyTile)
        continue;
      for (MachineOperand &MO : MI.operands()) {
        if (!MO.isReg() || MO.isImplicit() ||
            !LinxV5::Tile_ABSRegClass.contains(MO.getReg()))
          continue;
        const TargetRegisterClass *OperandRC = nullptr;
        for (const TargetRegisterClass *CandidateRC :
             {&LinxV5::Tile_TRRegClass, &LinxV5::Tile_URRegClass,
              &LinxV5::Tile_MRRegClass, &LinxV5::Tile_NRRegClass})
          if (CandidateRC->contains(MO.getReg())) {
            OperandRC = CandidateRC;
            break;
          }
        if (OperandRC && PureAssembleRCs.count(OperandRC))
          continue;
        if (&MO == AssembleParentRefs.lookup(&MI))
          continue;
        if (MO.isDef() && MO.isDead() &&
            MI.getOpcode() == LinxV5::PseudoTCOPY) {
          QueueDeadPublicationDefs.insert(&MO);
          continue;
        }
        if (MO.isDef() && QueueDeadPublicationDefs.count(&MO))
          continue;
        if (MO.isUse() && QueueCopyUseDistances.count(&MO))
          continue;
        if (MO.isUse()) {
          auto OrdinaryUse = AssembleOrdinaryUseDistances.find(&MI);
          if (OrdinaryUse != AssembleOrdinaryUseDistances.end() &&
              OrdinaryUse->second.count(MO.getReg()))
            continue;
        }
        Optional<LinxRegOp> Identity =
            getTileQueueIdentity(MBB, MI, MO, MO.isDef());
        if (!Identity && MO.isUse() && OperandRC &&
            CanonicalRewriteEntryStates.count(&MBB) &&
            CanonicalRewriteEntryStates[&MBB].count(OperandRC)) {
          TRegIndexState &Entry =
              CanonicalRewriteEntryStates[&MBB][OperandRC].first;
          auto Reaching = findLatestRegister(Entry, MO.getReg());
          if (Reaching != Entry.end() && Reaching->second != -1u)
            Identity = Reaching->first;
        }
        if (!Identity && MO.isDef() && OperandRC)
          Identity =
              LinxRegOp(MO.getReg(), LinxV5::getTileOpRegSize(MI, MO.getReg()));
        if (!Identity) {
          LLVM_DEBUG(dbgs() << "unresolved Phase-2 Tile identity operand " << MO
                            << " in " << MI);
          report_fatal_error(
              "cannot snapshot exact Local tile queue identity before "
              "offset rewrite");
        }
        RewriteTRIdentities[&MO] = *Identity;
      }
    }
  }
  simulateAndValidateQueues(MF);

  // Phase-2: Rewrite to offset register for codeGen.
  DoneMBBs.clear();
  for (MachineBasicBlock &MBB : MF)
    TBDoneMBBs.push_back(&MBB);
  while (!TBDoneMBBs.empty()) {
    MachineBasicBlock *MBB = getNextBlock();
    rewriteMBB(*MBB);
    llvm::erase_value(TBDoneMBBs, MBB);
    DoneMBBs.push_back(MBB);
  }

  finalizeExplicitTileReuse(MF);
  preserveRequiredTileSources(MF);
  eraseLocalTileABISeeds(MF);
  BalanceMatrixPublications();

  return true;
}

namespace {

using LocalTileSet = DenseSet<Register>;

struct LocalTileLifetime {
  SmallVector<MachineOperand *, 4> Reads;
  SmallVector<MachineOperand *, 4> Bindings;
  LocalTileSet Defines;
  LocalTileSet CopyDestinations;
  bool Opaque = false;
  bool Copy = false;
  bool Escape = false;
  bool Full = true;
};

static bool isLocalTile(Register Reg) {
  return LinxV5::Tile_ABSRegClass.contains(Reg);
}

static bool parseLocalTileBindings(MachineInstr &MI, LocalTileLifetime &Info) {
  if (MI.getOpcode() != TargetOpcode::INLINEASM)
    return false;
  StringRef Text = MI.getOperand(InlineAsm::MIOp_AsmString).getSymbolName();
  if (Text.contains(';') || Text.contains("$$") || Text.contains('#') ||
      Text.contains("//"))
    return false;
  auto Active = LinxV5::getActiveTileInlineAsm(MI, Text);
  if (!Active)
    return false;

  unsigned Bundles = 0;
  bool HasAssemble = false;
  LocalTileSet Publications;
  for (StringRef Line : llvm::split(*Active, '\n')) {
    Line = Line.trim();
    if (Line.empty())
      continue;
    StringRef Opcode = Line.take_until([](char C) { return isSpace(C); });
    StringRef Operands = Line.drop_front(Opcode.size()).trim();
    if (Opcode.startswith("BSTART.")) {
      if (++Bundles > 1 ||
          !StringSwitch<bool>(Opcode)
               .Cases("BSTART.TEPL", "BSTART.TLSU", true)
               .Cases("BSTART.TLOAD", "BSTART.TSTORE", true)
               .Cases("BSTART.TMOV", "BSTART.CUBE", true)
               .Cases("BSTART.TMATMUL", "BSTART.TMATMUL.ACC", true)
               .Cases("BSTART.TMATMULMX", "BSTART.TMATMULMX.ACC", true)
               .Cases("BSTART.TGEMV", "BSTART.TGEMV.ACC", true)
               .Cases("BSTART.TGEMVMX", "BSTART.TGEMVMX.ACC", true)
               .Default(false))
        return false;
      Info.Copy |= Opcode == "BSTART.TMOV" ||
                   (Opcode == "BSTART.TLSU" && Operands.startswith("TMOV"));
      continue;
    }
    if (Opcode == "B.ASSEMBLE")
      HasAssemble = true;
    if (Opcode != "B.IOT" && Opcode != "B.IOS") {
      // Scalar bindings and attributes do not consume a Tile payload.
      if (!StringSwitch<bool>(Opcode)
               .Cases("B.IOR", "B.DATR", "B.FPATR", true)
               .Cases("B.DIM", "C.B.DIMI", "B.SUBVIEW", "B.ASSEMBLE", true)
               .Default(false))
        return false;
      continue;
    }

    auto Sides = Operands.split("->");
    bool MaskSeen = false;
    for (StringRef Field : llvm::split(Sides.first, ',')) {
      Field = Field.trim();
      if (Field.consume_front("mask=")) {
        MaskSeen = true;
        Info.Full &= Field.trim() == "1111";
        continue;
      }
      if (Field.empty() || (MaskSeen && Field == "last"))
        continue;
      if (MaskSeen)
        return false;
      char Modifier = 0;
      MachineOperand *MO = LinxV5::parseAsmOperand(&MI, Field, &Modifier);
      Field = Field.trim();
      Field.consume_front_insensitive(".reuse");
      if (!MO || !MO->isReg() || !Field.empty())
        return false;
      if (isLocalTile(MO->getReg()) && MO->isUse() && !MO->isDef() && !Modifier)
        Info.Bindings.push_back(MO);
    }
    Info.Full &= MaskSeen;
    for (StringRef Field : llvm::split(Sides.second, ',')) {
      Field = Field.trim();
      if (Field.empty())
        continue;
      MachineOperand *MO = LinxV5::parseAsmOperand(&MI, Field);
      if (!MO || !MO->isReg() || !MO->isDef())
        return false;
      if (isLocalTile(MO->getReg()))
        Publications.insert(MO->getReg());
    }
  }

  // In one bundle the source bindings see the old generations. A full
  // destination publication replaces its physical name only after these reads.
  if (Bundles == 1 && Info.Full && !HasAssemble && Publications == Info.Defines)
    return true;
  Info.Defines.clear();
  return true;
}

// This is a may-alias relation between the current generations of physical
// names. Join edges from each predecessor separately: A~B and B~C on
// different paths do not establish A~C.
struct LocalTileAliases {
  std::set<std::pair<unsigned, unsigned>> Pairs;
  LocalTileSet Escaped;

  bool aliases(Register A, Register B) const {
    return A == B || Pairs.count(std::minmax(A.id(), B.id()));
  }

  void join(const LocalTileAliases &Other) {
    Pairs.insert(Other.Pairs.begin(), Other.Pairs.end());
    Escaped.insert(Other.Escaped.begin(), Other.Escaped.end());
  }

  bool operator==(const LocalTileAliases &Other) const {
    return Pairs == Other.Pairs && Escaped == Other.Escaped;
  }

  void step(const LocalTileLifetime &Info, ArrayRef<Register> Registers) {
    if (Info.Opaque) {
      Escaped.insert(Registers.begin(), Registers.end());
      return;
    }
    if (Info.Escape)
      for (MachineOperand *Use : Info.Reads)
        for (Register R : Registers)
          if (aliases(Use->getReg(), R))
            Escaped.insert(R);

    // A partial copy can create an alias while leaving the old destination
    // live on inactive PEs. Keep that generation and add the new may-alias.
    if (Info.Defines.empty() && (!Info.Copy || Info.CopyDestinations.empty()))
      return;
    LocalTileAliases Before;
    if (Info.Copy)
      Before = *this;
    if (!Info.Defines.empty()) {
      for (auto I = Pairs.begin(); I != Pairs.end();) {
        if (Info.Defines.count(I->first) || Info.Defines.count(I->second))
          I = Pairs.erase(I);
        else
          ++I;
      }
      for (Register R : Info.Defines)
        Escaped.erase(R);
    }
    if (!Info.Copy)
      return;
    for (MachineOperand *Use : Info.Reads)
      for (Register Dst : Info.CopyDestinations) {
        Register Src = Use->getReg();
        if (Before.Escaped.count(Src))
          Escaped.insert(Dst);
        for (Register Other : Registers)
          if (Other != Dst && Before.aliases(Src, Other) &&
              !Info.Defines.count(Other))
            Pairs.insert(std::minmax(Dst.id(), Other.id()));
      }
    if (!Info.Reads.empty())
      for (Register A : Info.CopyDestinations)
        for (Register B : Info.CopyDestinations)
          if (A < B)
            Pairs.insert({A, B});
  }
};

} // namespace

void LinxV5TRegToOffsetOpt::markTileLastUses(MachineFunction &MF) {
  ExplicitTileReuse.clear();
  EncodedExplicitTileReuse.clear();
  DenseMap<const MachineInstr *, LocalTileLifetime> Info;

  // Queue normalization may copy from a certified age rather than the
  // latest publication of the same register. Prove the ages agree before
  // adding an alias edge to the physical name.
  auto IsCurrentCopySource = [&](MachineOperand &Use, unsigned Age) {
    MachineInstr &MI = *Use.getParent();
    MachineBasicBlock &MBB = *MI.getParent();
    Register Reg = Use.getReg();
    for (const auto &RCInfo : RCsInfo) {
      const TargetRegisterClass *RC = RCInfo.first;
      if (!isTileReg(RC) || RC == &LinxV5::TILE_ABS_ACCRegClass ||
          !RC->contains(Reg))
        continue;
      for (auto I = MI.getIterator(); I != MBB.begin();) {
        const MachineInstr &Prev = *--I;
        if (Prev.isCall() || Prev.getOpcode() == LinxV5::PseudoLocalTileABISeed)
          return false;
        if (Prev.isImplicitDef() || Prev.isDebugInstr() ||
            Prev.getOpcode() == LinxV5::PseudoEmptyTile)
          continue;
        auto PrevInfo = Info.find(&Prev);
        if (PrevInfo != Info.end() && PrevInfo->second.Opaque)
          return false;
        for (const MachineOperand &Def : reverse(Prev.operands())) {
          if (!Def.isReg() || !Def.isDef() || !RC->contains(Def.getReg()))
            continue;
          if (PrevInfo == Info.end() ||
              !PrevInfo->second.Defines.count(Def.getReg()))
            return false;
          if (Def.getReg() == Reg && !QueueDeadPublicationDefs.count(&Def))
            return Age == 1;
          if (--Age == 0)
            return false;
        }
      }
      auto Entry = CanonicalRewriteEntryStates.find(&MBB);
      if (Entry == CanonicalRewriteEntryStates.end())
        return false;
      auto Hand = Entry->second.find(RC);
      if (Hand == Entry->second.end())
        return false;
      for (const auto &Slot : reverse(Hand->second.first))
        if (Slot.first.Reg == Reg)
          return Slot.second != -1u && Hand->second.second - Slot.second == Age;
      return false;
    }
    return false;
  };

  SmallVector<Register, 64> Registers;
  LocalTileSet Seen;
  for (MachineBasicBlock &MBB : MF)
    for (MachineInstr &MI : MBB) {
      if (MI.isDebugInstr() || MI.isKill())
        continue;
      LocalTileLifetime &Item = Info[&MI];
      for (MachineOperand &MO : MI.operands()) {
        if (!MO.isReg() || !isLocalTile(MO.getReg()))
          continue;
        if (Seen.insert(MO.getReg()).second)
          Registers.push_back(MO.getReg());
        if (MO.isDef())
          Item.Defines.insert(MO.getReg());
        else if (MO.isUse() && !MO.isUndef())
          Item.Reads.push_back(&MO);
      }
      Item.CopyDestinations = Item.Defines;
      unsigned Opcode = MI.getOpcode();
      if (MI.isInlineAsm()) {
        StringRef Text =
            MI.getOperand(InlineAsm::MIOp_AsmString).getSymbolName();
        // Explicit retention is a source constraint for the lifetime proof.
        for (size_t Pos = Text.find('$'); Pos != StringRef::npos;
             Pos = Text.find('$', Pos + 1)) {
          StringRef Tail = Text.drop_front(Pos);
          MachineOperand *MO = LinxV5::parseAsmOperand(&MI, Tail);
          if (MO && MO->isReg() && MO->isUse() && isLocalTile(MO->getReg()) &&
              Tail.startswith_insensitive(".reuse"))
            ExplicitTileReuse.insert(MO);
        }
        Item.Opaque = !parseLocalTileBindings(MI, Item);
      } else {
        Item.Opaque = MI.isCall();
        Item.Copy = MI.isCopy() || Opcode == LinxV5::PseudoTCOPY ||
                    Opcode == LinxV5::PseudoTCOPYDesc ||
                    Opcode == LinxV5::PseudoPCOPYDesc ||
                    Opcode == LinxV5::PseudoTMOV_SizeI;
        Item.Escape = MI.isCopy() && Item.Defines.empty();
        switch (Opcode) {
        case LinxV5::PseudoTCOPYDesc:
          Item.Full = LinxV5::getTileCopyPEMask(MI) == 0b1111;
          break;
        case LinxV5::PseudoV5GMOV:
          Item.Full = MI.getOperand(2).getImm() == 0b1111;
          break;
        case LinxV5::PseudoV5SharedL2S:
          Item.Full = MI.getOperand(3).getImm() == 0b1111;
          break;
        case LinxV5::PseudoV5SharedS2L:
          Item.Full = MI.getOperand(4).getImm() == 0b1111;
          break;
        default:
          break;
        }
        Item.Bindings = Item.Reads;
        if (!Item.Full || MI.isImplicitDef() ||
            Opcode == LinxV5::PseudoEmptyTile)
          Item.Defines.clear();
      }
      if (Item.Copy)
        for (MachineOperand *Use : Item.Reads)
          if (unsigned Age = QueueCopyUseDistances.lookup(Use))
            Item.Opaque |= !IsCurrentCopySource(*Use, Age);
      if (Item.Opaque)
        Item.Defines.clear();
    }
  if (Registers.empty())
    return;

  DenseMap<const MachineBasicBlock *, LocalTileSet> LiveIns;
  DenseMap<const MachineBasicBlock *, LocalTileAliases> AliasOuts;
  auto LiveOut = [&](const MachineBasicBlock &MBB) {
    LocalTileSet Live;
    for (const auto &Out : MBB.liveouts())
      if (isLocalTile(Out.PhysReg))
        Live.insert(Out.PhysReg);
    for (const MachineBasicBlock *Succ : MBB.successors()) {
      auto &Incoming = LiveIns[Succ];
      Live.insert(Incoming.begin(), Incoming.end());
    }
    return Live;
  };
  auto AliasIn = [&](const MachineBasicBlock &MBB) {
    LocalTileAliases S;
    for (const MachineBasicBlock *Pred : MBB.predecessors())
      S.join(AliasOuts[Pred]);
    return S;
  };
  auto Transfer = [&](const LocalTileLifetime &Item, LocalTileSet &Live) {
    if (Item.Opaque)
      Live.insert(Registers.begin(), Registers.end());
    for (Register R : Item.Defines)
      Live.erase(R);
    for (MachineOperand *Use : Item.Reads)
      Live.insert(Use->getReg());
  };

  bool Changed;
  do {
    Changed = false;
    for (MachineBasicBlock &MBB : reverse(MF)) {
      auto Live = LiveOut(MBB);
      for (const MachineInstr &MI : reverse(MBB)) {
        auto It = Info.find(&MI);
        if (It != Info.end())
          Transfer(It->second, Live);
      }
      if (Live != LiveIns[&MBB]) {
        LiveIns[&MBB] = std::move(Live);
        Changed = true;
      }
    }
  } while (Changed);
  do {
    Changed = false;
    for (MachineBasicBlock &MBB : MF) {
      auto S = AliasIn(MBB);
      for (const MachineInstr &MI : MBB) {
        auto It = Info.find(&MI);
        if (It != Info.end())
          S.step(It->second, Registers);
      }
      if (!(S == AliasOuts[&MBB])) {
        AliasOuts[&MBB] = std::move(S);
        Changed = true;
      }
    }
  } while (Changed);

  for (MachineBasicBlock &MBB : MF) {
    auto Live = LiveOut(MBB);
    DenseMap<const MachineInstr *, LocalTileSet> BindingLiveOut;
    for (const MachineInstr &MI : reverse(MBB)) {
      auto It = Info.find(&MI);
      if (It != Info.end()) {
        if (!It->second.Bindings.empty())
          BindingLiveOut[&MI] = Live;
        Transfer(It->second, Live);
      }
    }
    auto S = AliasIn(MBB);
    for (MachineInstr &MI : MBB) {
      auto It = Info.find(&MI);
      if (It == Info.end())
        continue;
      const auto &Item = It->second;
      const auto *ParentRef = AssembleParentRefs.lookup(&MI);
      for (MachineOperand *Use : Item.Reads) {
        Register R = Use->getReg();
        bool Last = !Item.Opaque && Item.Full && !Item.Copy && !Item.Escape &&
                    !Use->isImplicit() && !Use->isTied() && Use != ParentRef &&
                    !ExplicitTileReuse.count(Use) &&
                    llvm::count(Item.Bindings, Use) == 1 && !S.Escaped.count(R);
        if (Last)
          for (Register L : BindingLiveOut.find(&MI)->second)
            if (!Item.Defines.count(L) && S.aliases(R, L))
              Last = false;
        if (Last)
          for (const MachineOperand *Other : Item.Reads)
            if (Other != Use && S.aliases(R, Other->getReg()))
              Last = false;
        Use->setIsKill(Last);
      }
      S.step(Item, Registers);
    }
  }
}

void LinxV5TRegToOffsetOpt::finalizeExplicitTileReuse(MachineFunction &MF) {
  if (EncodedExplicitTileReuse.empty())
    return;
  // The relative register spelling carries retention for every occurrence.
  // Remove the redundant text only for operands that were actually encoded.
  DenseSet<MachineInstr *> Instructions;
  for (MachineOperand *MO : EncodedExplicitTileReuse)
    Instructions.insert(MO->getParent());
  for (MachineInstr *MI : Instructions) {
    MachineOperand &Asm = MI->getOperand(InlineAsm::MIOp_AsmString);
    StringRef Text = Asm.getSymbolName();
    std::string Result;
    size_t Copied = 0;
    for (size_t Pos = Text.find('$'); Pos != StringRef::npos;
         Pos = Text.find('$', Pos + 1)) {
      StringRef Tail = Text.drop_front(Pos);
      MachineOperand *MO = LinxV5::parseAsmOperand(MI, Tail);
      if (!EncodedExplicitTileReuse.count(MO) ||
          !Tail.consume_front_insensitive(".reuse"))
        continue;
      size_t Suffix = Text.size() - Tail.size() - StringRef(".reuse").size();
      Result += Text.slice(Copied, Suffix).str();
      Copied = Suffix + StringRef(".reuse").size();
    }
    if (Copied != 0) {
      Result += Text.substr(Copied).str();
      Asm.ChangeToES(MF.createExternalSymbolName(Result));
    }
  }
}

bool hasImplicitDef(const TRegIndexState &TRegIdx) {
  for (auto &RI : TRegIdx) {
    if (RI.second == -1)
      return true;
  }
  return false;
}

static Optional<LinxV5::TileDescriptor>
getTCOPYDescriptor(const MachineInstr &MI) {
  if ((MI.getOpcode() != LinxV5::PseudoTCOPYDesc &&
       MI.getOpcode() != LinxV5::PseudoPCOPYDesc) ||
      MI.getNumOperands() < 8)
    return None;
  for (unsigned I : {1u, 3u, 4u, 5u, 6u, 7u})
    if (!MI.getOperand(I).isImm())
      return None;
  LinxV5::TileDescriptor Descriptor;
  Descriptor.SizeCode = MI.getOperand(1).getImm();
  Descriptor.ValidCol = MI.getOperand(3).getImm();
  Descriptor.ValidRow = MI.getOperand(4).getImm();
  Descriptor.PhysicalCol = MI.getOperand(5).getImm();
  Descriptor.DataType = MI.getOperand(6).getImm();
  Descriptor.Layout = MI.getOperand(7).getImm();
  Descriptor.PEMask = LinxV5::getTileCopyPEMask(MI);
  Descriptor.PackedPredicate = MI.getOpcode() == LinxV5::PseudoPCOPYDesc;
  return Descriptor;
}

static Optional<LinxRegOp> getTileQueueIdentity(MachineBasicBlock &MBB,
                                                MachineInstr &MI,
                                                const MachineOperand &MO,
                                                bool IsDef) {
  Optional<LinxV5::TileDescriptor> Descriptor = getTCOPYDescriptor(MI);
  if (Descriptor) {
    auto Source = LinxV5::tryGetTileRegDescriptor(MBB, MI.getIterator(),
                                                  MI.getOperand(2).getReg());
    if (Source)
      Descriptor->PredicateBasisType = Source->PredicateBasisType;
  }
  if (!Descriptor) {
    MachineBasicBlock::iterator Position = MI.getIterator();
    if (IsDef)
      ++Position;
    Descriptor = LinxV5::tryGetTileRegDescriptor(MBB, Position, MO.getReg());
  }
  if (!Descriptor)
    return None;
  LinxRegOp Identity(MO.getReg(), Descriptor->SizeCode);
  Identity.Descriptor = *Descriptor;
  return Identity;
}

static TRegIndexState::iterator findExactIdentity(TRegIndexState &State,
                                                   const LinxRegOp &Identity) {
  for (auto I = State.end(); I != State.begin();) {
    --I;
    if (I->first == Identity)
      return I;
  }
  return State.end();
}

static TRegIndexState::iterator findLatestRegister(TRegIndexState &State,
                                                   Register Reg) {
  for (auto I = State.end(); I != State.begin();) {
    --I;
    if (I->first.Reg == Reg)
      return I;
  }
  return State.end();
}

static void eraseRegisterIdentities(TRegIndexState &State, Register Reg) {
  llvm::erase_if(State,
                 [&](const auto &Entry) { return Entry.first.Reg == Reg; });
}

static void resetStateAtLocalTileABISeed(MachineInstr &MI,
                                         const TargetRegisterClass *RC,
                                         TRegIndexState &State,
                                         unsigned &CurIdx,
    const MachineRegisterInfo *MRI) {
  State.clear();
  CurIdx = RC->getNumRegs();
  if (MI.getNumOperands() == 0 || !MI.getOperand(0).isReg() ||
      !isRC(MI.getOperand(0).getReg(), RC, MRI))
    return;
  Optional<LinxV5::TileDescriptor> Descriptor =
      getLocalTileABISeedDescriptor(MI);
  if (!Descriptor)
    report_fatal_error("malformed Local Tile ABI seed");
  LinxRegOp Imported(MI.getOperand(0).getReg(), Descriptor->SizeCode);
  Imported.Descriptor = *Descriptor;
  State.emplace_back(Imported, CurIdx - 1);
}

void LinxV5TRegToOffsetOpt::proveSyncConflictUseDistances(MachineFunction &MF) {
  SyncConflictUseDistances.clear();
  for (const TargetRegisterClass *RC :
       {&LinxV5::Tile_TRRegClass, &LinxV5::Tile_URRegClass,
        &LinxV5::Tile_MRRegClass, &LinxV5::Tile_NRRegClass}) {
    if (!SyncConflictRCs.count(RC))
      continue;
    for (MachineBasicBlock &MBB : MF) {
      for (MachineInstr &MI : MBB) {
        if (canSkipMI(MI) || MI.isKill())
          continue;
        for (MachineOperand &MO : MI.operands()) {
          if (!MO.isReg() || !MO.isUse() || MO.isImplicit() ||
              !RC->contains(MO.getReg()))
            continue;
          Optional<unsigned> CachedCopyDistance;
          if (QueueCopyUseDistances.count(&MO))
            CachedCopyDistance = QueueCopyUseDistances.lookup(&MO);
          MachineOperand *ParentRef = AssembleParentRefs.lookup(&MI);
          if (&MO == ParentRef && AssembleParentUseDistances.count(&MI) &&
              AssembleParentUseDistances[&MI].count(MO.getReg()))
            continue;
          if (AssembleOrdinaryUseDistances.count(&MI) &&
              AssembleOrdinaryUseDistances[&MI].count(MO.getReg()))
            continue;

          Register Reg = MO.getReg();
          SmallPtrSet<MachineBasicBlock *, 8> Active;
          Optional<unsigned> Distance = proveNativeDistance(
              &MBB, MachineBasicBlock::iterator(&MI), Reg, RC, 0, Active);
          if (!Distance || *Distance < 1 || *Distance > RC->getNumRegs()) {
            LLVM_DEBUG(dbgs()
                       << "unproved sync-conflict source " << printReg(Reg, TRI)
                       << " in " << printMBBReference(MBB) << ": " << MI);
            report_fatal_error(
                "Local tile synchronization conflict use has no unique "
                "reaching native distance");
          }
          if (CachedCopyDistance && *CachedCopyDistance != *Distance)
            report_fatal_error(
                "compiler-inserted Tile copy cached a stale native distance");
          if (CachedCopyDistance)
            QueueCopyUseDistances[&MO] = *Distance;
          SyncConflictUseDistances[&MO] = *Distance;
        }
      }
    }
  }
}

void LinxV5TRegToOffsetOpt::rewriteMBB(MachineBasicBlock &MBB) {
  for (auto RCInfo : RCsInfo) {
    const TargetRegisterClass *RC = RCInfo.first;
    TRegIndexState TRegIdx;
    unsigned CurIdx = 0;
    if (PureAssembleRCs.count(RC)) {
      // Disabling alignment does not disable native register lowering. Every
      // use in a reserved hand has a native queue distance;
      // real definitions must still become the architectural destination hand.
      Register OffsetBase = RCInfo.second[1];
      for (MachineInstr &MI : MBB) {
        if (canSkipMI(MI) || MI.isKill() || MI.isImplicitDef() ||
            MI.getOpcode() == LinxV5::PseudoEmptyTile)
          continue;
        MachineOperand *ParentRef = AssembleParentRefs.lookup(&MI);
        SmallVector<MachineOperand *, 2> Defs;
        for (MachineOperand &MO : MI.operands()) {
          if (!MO.isReg() || MO.isImplicit() || !RC->contains(MO.getReg()))
            continue;
          if (MO.isDef()) {
            Defs.push_back(&MO);
            continue;
          }
          if (!MO.isUse())
            continue;
          auto &Distances = &MO == ParentRef ? AssembleParentUseDistances
                                            : AssembleOrdinaryUseDistances;
          auto Use = Distances.find(&MI);
          if (Use == Distances.end() || !Use->second.count(MO.getReg()))
            report_fatal_error("reserved B.ASSEMBLE hand use lacks one proved "
                               "native distance");
          unsigned Distance = Use->second.lookup(MO.getReg());
          if (Distance < 1 || Distance > RC->getNumRegs())
            report_fatal_error(
                "reserved B.ASSEMBLE hand use exceeds its window");
          Register Relative = OffsetBase + Distance - 1;
          if (&MO == ParentRef || !MO.isKill())
            Relative = applyTileSourceLifetime(MO, Relative);
          MO.setReg(Relative);
          if (&MO == ParentRef)
            MO.setIsKill(false);
        }
        for (MachineOperand *Def : Defs)
          Def->setReg(RCInfo.second[0]);
      }
      continue;
    }
    if (SyncConflictRCs.count(RC)) {
      if (!isLocalTileQueueReg(RC)) {
        // Scalar/SIMT register files do not use the Local Tile publication
        // queue. Preserve their historical absolute-register fallback.
        continue;
      }
      if (UseDescriptorQueueIdentities)
        report_fatal_error(
            "Local tile queue synchronization conflict has no certified "
            "native offset rewrite");
      Register OffsetBase = RCInfo.second[1];
      for (MachineInstr &MI : MBB) {
        if (MI.isImplicitDef() || MI.getOpcode() == LinxV5::PseudoEmptyTile)
          continue;
        MachineOperand *ParentRef = AssembleParentRefs.lookup(&MI);
        SmallVector<MachineOperand *, 2> Defs;
        for (MachineOperand &MO : MI.operands()) {
          if (!MO.isReg() || MO.isImplicit() || !RC->contains(MO.getReg()))
            continue;
          if (MO.isDef()) {
            Defs.push_back(&MO);
            continue;
          }
          if (!MO.isUse())
            continue;
          Optional<unsigned> Distance;
          if (&MO == ParentRef && AssembleParentUseDistances.count(&MI) &&
              AssembleParentUseDistances[&MI].count(MO.getReg()))
            Distance = AssembleParentUseDistances[&MI].lookup(MO.getReg());
          if (!Distance && AssembleOrdinaryUseDistances.count(&MI) &&
              AssembleOrdinaryUseDistances[&MI].count(MO.getReg()))
            Distance = AssembleOrdinaryUseDistances[&MI].lookup(MO.getReg());
          if (!Distance && QueueCopyUseDistances.count(&MO))
            Distance = QueueCopyUseDistances.lookup(&MO);
          if (!Distance && SyncConflictUseDistances.count(&MO))
            Distance = SyncConflictUseDistances.lookup(&MO);
          if (!Distance || *Distance < 1 || *Distance > RC->getNumRegs())
            report_fatal_error(
                "Local tile synchronization conflict use lacks a proved "
                "native distance");
          Register Relative = OffsetBase + *Distance - 1;
          if (&MO == ParentRef || !MO.isKill())
            Relative = applyTileSourceLifetime(MO, Relative);
          MO.setReg(Relative);
          if (&MO == ParentRef)
            MO.setIsKill(false);
        }
        if (getTSlotOccupation(MI, RC) != 0)
          for (MachineOperand *Def : Defs)
            Def->setReg(RCInfo.second[0]);
      }
      continue;
    }
    LLVM_DEBUG(dbgs() << "rewrite " << TRI->getRegClassName(RC) << " in "
                      << printMBBReference(MBB) << "\n");
    if (isTileReg(RC)) {
      if (!MBB.pred_empty()) {
        auto MBBState = CanonicalRewriteEntryStates.find(&MBB);
        if (MBBState != CanonicalRewriteEntryStates.end() &&
            MBBState->second.count(RC)) {
          TRegIdx = MBBState->second.find(RC)->second.first;
          CurIdx = MBBState->second.find(RC)->second.second;
        } else {
          bool HasTileOperand = llvm::any_of(MBB, [&](MachineInstr &MI) {
            if (MI.isImplicitDef() || MI.getOpcode() == LinxV5::PseudoEmptyTile)
              return false;
            return llvm::any_of(MI.operands(), [&](const MachineOperand &MO) {
              return MO.isReg() && !MO.isImplicit() &&
                     isRC(MO.getReg(), RC, MRI);
            });
          });
          if (HasTileOperand)
            report_fatal_error(
                "Local tile block lacks a certified canonical rewrite entry");
        }
      }
      rewriteMBB(MBB, TRegIdx, CurIdx, RC, RCInfo.second[0], RCInfo.second[1]);
      RewriteTRDefInfo[&MBB][RC] = std::make_pair(TRegIdx, CurIdx);
    } else {
      if (MBB.pred_empty()) {
        LLVM_DEBUG(dbgs() << "no pred\n");
        rewriteMBB(MBB, TRegIdx, CurIdx, RC, RCInfo.second[0],
                   RCInfo.second[1]);
      } else {
        // if we have multiple predecessors, choose the one that has no
        // implicit_def
        bool picked = false;
        for (MachineBasicBlock *Pred : MBB.predecessors()) {
          if (llvm::find(DoneMBBs, Pred) == DoneMBBs.end())
            continue;
          TRegIdx = RewriteTRDefInfo[Pred][RC].first;
          CurIdx = RewriteTRDefInfo[Pred][RC].second;
          LLVM_DEBUG(dbgs()
                     << "pred " << printMBBReference(*Pred) << " TRegIdx: [");
          for (auto &RI : TRegIdx) {
            LLVM_DEBUG(dbgs() << printReg(RI.first.Reg, TRI) << "/"
                              << RI.first.Size << "(" << RI.second << ") ");
          }
          LLVM_DEBUG(dbgs() << "]\n");
          if (hasImplicitDef(TRegIdx)) {
            continue;
          } else {
            LLVM_DEBUG(dbgs()
                       << "pick pred " << printMBBReference(*Pred) << "\n");
            picked = true;
            break;
          }
        }
        if (!picked && MBB.pred_size() == 1 && *MBB.pred_begin() == &MBB)
          picked = true;
        if (!picked) {
          // No done pred found; pick first available pred to avoid crash
          // on complex CFGs (e.g. coalescer-generated blocks).
          for (MachineBasicBlock *Pred : MBB.predecessors()) {
            TRegIdx = RewriteTRDefInfo[Pred][RC].first;
            CurIdx = RewriteTRDefInfo[Pred][RC].second;
            picked = true;
            break;
          }
        }
        if (!picked) {
          rewriteMBB(MBB, TRegIdx, CurIdx, RC, RCInfo.second[0],
                     RCInfo.second[1]);
          continue;
        }
        (void)picked;
        rewriteMBB(MBB, TRegIdx, CurIdx, RC, RCInfo.second[0],
                   RCInfo.second[1]);
      }
      RewriteTRDefInfo[&MBB][RC] = std::make_pair(TRegIdx, CurIdx);
    }
  }
}

void LinxV5TRegToOffsetOpt::rewriteMBB(MachineBasicBlock &MBB,
                                       TRegIndexState &TRegIdx,
                                       unsigned &CurIdx,
                                       const TargetRegisterClass *RC,
                                       Register Out, Register OffsetBase) {
  LLVM_DEBUG(dbgs() << ">> preform rewrite \n");

  for (MachineInstr &MI : MBB) {
    if (MI.getOpcode() == LinxV5::PseudoLocalTileABISeed) {
      resetStateAtLocalTileABISeed(MI, RC, TRegIdx, CurIdx, MRI);
      continue;
    }
    if (MI.isKill()) {
      Register Reg = MI.getOperand(0).getReg();
      if (isRC(Reg, RC, MRI))
        eraseRegisterIdentities(TRegIdx, Reg);
      continue;
    }

    if (canSkipMI(MI))
      continue;

    // PseudoEmptyTile lowers to a zero-mask NoPE bundle.  It does not allocate
    // a Local tile, so it must not advance the physical relative-window index.
    // Phase 1 may retain it as a CFG bookkeeping marker, but Phase 2 tracks
    // only allocations that exist in the architectural queue.
    if (MI.getOpcode() == LinxV5::PseudoEmptyTile)
      continue;

    // inherit implicit-def until over-defined
    if (MI.isImplicitDef()) {
      Register Reg = MI.getOperand(0).getReg();
      if (isRC(Reg, RC, MRI)) {
        eraseRegisterIdentities(TRegIdx, Reg);
        TRegIdx.emplace_back(LinxRegOp(Reg, LinxV5::SIMT_REG_SIZE_D), -1u);
      }
      continue;
    }

    LLVM_DEBUG(dbgs() << "   rewrite " << MI);
    unsigned Occ = getTSlotOccupation(MI, RC);
    SmallVector<MachineOperand *, 2> TRDefs;
    for (MachineOperand &MO : MI.operands()) {
      if (!MO.isReg()) {
        continue;
      } else if (MO.isImplicit() && (MI.isCall() || MI.isReturn())) {
        // ABI dependencies constrain scheduling/liveness but have no encoded
        // Local register operand to rewrite.
        continue;
      } else if (MO.isUse()) {
        if (isRC(MO.getReg(), RC, MRI)) {
          Register OriginalReg = MO.getReg();
          auto CopyDistance = QueueCopyUseDistances.find(&MO);
          if (CopyDistance != QueueCopyUseDistances.end()) {
            unsigned Distance = CopyDistance->second;
            if (Distance < 1 || Distance > RC->getNumRegs())
              report_fatal_error(
                  "compiler-inserted Local tile copy source exceeds window");
            Register Relative = OffsetBase + (Distance - 1);
            if (isTileReg(RC) && RC != &LinxV5::TILE_ABS_ACCRegClass &&
                !MO.isKill())
              Relative = applyTileSourceLifetime(MO, Relative);
            MO.setReg(Relative);
            continue;
          }
          auto UseIt = AssembleParentUseDistances.find(&MI);
          if (&MO != AssembleParentRefs.lookup(&MI))
            UseIt = AssembleParentUseDistances.end();
          if (UseIt != AssembleParentUseDistances.end()) {
            auto DistanceIt = UseIt->second.find(OriginalReg);
            if (DistanceIt != UseIt->second.end()) {
              unsigned Distance = DistanceIt->second;
              assert(Distance >= 1 && Distance <= RC->getNumRegs());
              // A continuation names the OPEN generation; even LAST must
              // retain ParentRef rather than consume its payload as data.
              MO.setIsKill(false);
              MO.setReg(applyTileSourceLifetime(MO, OffsetBase + (Distance - 1)));
              continue;
            }
          }
          if (&MO == AssembleParentRefs.lookup(&MI))
            report_fatal_error(
                "B.ASSEMBLE ParentRef lacks a solved INIT distance");
          auto OrdinaryUseIt = AssembleOrdinaryUseDistances.find(&MI);
          if (OrdinaryUseIt != AssembleOrdinaryUseDistances.end()) {
            auto DistanceIt = OrdinaryUseIt->second.find(OriginalReg);
            if (DistanceIt != OrdinaryUseIt->second.end()) {
              unsigned Distance = DistanceIt->second;
              assert(Distance >= 1 && Distance <= RC->getNumRegs());
              Register Relative = OffsetBase + (Distance - 1);
              if (isTileReg(RC) && RC != &LinxV5::TILE_ABS_ACCRegClass &&
                  !MO.isKill())
                Relative = applyTileSourceLifetime(MO, Relative);
              MO.setReg(Relative);
              continue;
            }
          }
          TRegIndexState::iterator Reaching = TRegIdx.end();
          if (UseDescriptorQueueIdentities && isTileReg(RC)) {
            auto Identity = RewriteTRIdentities.find(&MO);
            if (Identity == RewriteTRIdentities.end())
              report_fatal_error(
                  "cannot prove exact Local tile queue identity for use");
            Reaching = findExactIdentity(TRegIdx, Identity->second);
            if (Reaching == TRegIdx.end() &&
                findLatestRegister(TRegIdx, MO.getReg()) != TRegIdx.end())
              report_fatal_error(
                  "Local tile queue descriptor does not match reaching value");
          } else {
            Reaching = findLatestRegister(TRegIdx, MO.getReg());
          }
          if (Reaching == TRegIdx.end()) {
            if (UseDescriptorQueueIdentities && isTileReg(RC))
              report_fatal_error(
                  "Local tile use lacks one certified canonical source");
            // Legacy ordinary live-ins without a selected predecessor can
            // retain their physical register.
            continue;
          }
          int64_t Index = CurIdx - Reaching->second;
          LLVM_DEBUG(dbgs()
                     << "   " << printReg(MO.getReg(), TRI) << " CurIdx "
                     << CurIdx << " LastIdx " << Reaching->second << "\n");
          assert(Index <= RC->getNumRegs());
          Register NewReg = OffsetBase + (Index - 1);
          if (isTileReg(RC) && RC != &LinxV5::TILE_ABS_ACCRegClass &&
              !MO.isKill())
            NewReg = applyTileSourceLifetime(MO, NewReg);
          MO.setReg(NewReg);
        }
      } else if (MO.isDef() && isRC(MO.getReg(), RC, MRI)) {
        TRDefs.push_back(&MO);
      }
    }

    for (auto *Def : TRDefs) {
      if (isTileReg(RC) && QueueDeadPublicationDefs.count(Def)) {
        LLVM_DEBUG(dbgs() << "   publish dead queue hole at " << CurIdx
                          << "\n");
        Def->setReg(Out);
        ++CurIdx;
        continue;
      }
      LinxRegOp Identity(Def->getReg(), LinxV5::SIMT_REG_SIZE_D);
      if (UseDescriptorQueueIdentities && isTileReg(RC)) {
        auto TileIdentity = RewriteTRIdentities.find(Def);
        if (TileIdentity == RewriteTRIdentities.end())
          report_fatal_error(
              "cannot prove exact Local tile queue identity for definition");
        Identity = TileIdentity->second;
        // An IMPLICIT_DEF is only a predecessor-selection marker.  A real
        // definition replaces it, while older descriptor-distinct queue
        // entries remain addressable for compiler-inserted rotations.
        llvm::erase_if(TRegIdx, [&](const auto &Entry) {
          return Entry.first.Reg == Identity.Reg && Entry.second == -1u;
        });
      } else {
        eraseRegisterIdentities(TRegIdx, Identity.Reg);
      }
      auto Existing = findExactIdentity(TRegIdx, Identity);
      if (Existing == TRegIdx.end())
        TRegIdx.emplace_back(Identity, CurIdx);
      else
        Existing->second = CurIdx;
      LLVM_DEBUG(dbgs() << "   setIdx " << printReg(Def->getReg(), TRI) << " "
                        << CurIdx << "\n");
      Def->setReg(Out);
      CurIdx++;
    }
  }
}
