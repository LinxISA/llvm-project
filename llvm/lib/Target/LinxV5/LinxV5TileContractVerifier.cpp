//===-- LinxV5TileContractVerifier.cpp - explicit Tile IR contracts
//--------===//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//===----------------------------------------------------------------------===//

#include "LinxV5.h"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/CodeGen/ValueTypes.h"
#include "llvm/Analysis/CFG.h"
#include "llvm/Analysis/ValueTracking.h"
#include "llvm/IR/DiagnosticInfo.h"
#include "llvm/IR/Dominators.h"
#include "llvm/IR/InstIterator.h"
#include "llvm/IR/InlineAsm.h"
#include "llvm/IR/IntrinsicInst.h"
#include "llvm/IR/IntrinsicsLinx.h"
#include "llvm/InitializePasses.h"
#include "llvm/Pass.h"
#include "llvm/Support/ErrorHandling.h"

using namespace llvm;

extern cl::opt<bool> EnableAllVectorAsTilereg;

namespace {
static void reject(Function &F, const Instruction *I, const Twine &Message) {
  F.getContext().diagnose(DiagnosticInfoUnsupported(
      F, Message, I ? I->getDebugLoc() : DebugLoc(), DS_Error));
  report_fatal_error("invalid Linx Tile IR contract", false);
}

static bool retiredName(StringRef Name) {
  return Name.startswith("linx.elementwise") ||
         Name.startswith("linx.pto.element.") ||
         Name.startswith("llvm.loop.linx.pto.element.") ||
         Name.startswith("pto.element.view:") ||
         Name.startswith("llvm.linx.experimental.element.") ||
         Name.startswith("llvm.linx.experimental.ew.");
}

// Diagnostic only: never recover, transform or infer an element region.
static void rejectRetiredContracts(Function &F) {
  auto Check = [&](StringRef Name, const Instruction *I = nullptr) {
    if (retiredName(Name))
      reject(F, I,
             "Linx element-for/element-if IR has been removed; "
             "emit explicit Tile operations and execution masks");
  };
  Check(F.getName());
  for (Attribute A : F.getAttributes().getFnAttrs())
    if (A.isStringAttribute())
      Check(A.getKindAsString());
  SmallVector<StringRef, 32> Kinds;
  F.getContext().getMDKindNames(Kinds);
  auto CheckMetadata = [&](const auto &Object, const Instruction *I) {
    SmallVector<std::pair<unsigned, MDNode *>, 8> Nodes;
    Object.getAllMetadata(Nodes);
    for (auto &Node : Nodes)
      Check(Kinds[Node.first], I);
  };
  CheckMetadata(F, nullptr);
  for (Instruction &I : instructions(F)) {
    CheckMetadata(I, &I);
    if (auto *Loop = I.getMetadata(LLVMContext::MD_loop))
      for (const MDOperand &Operand : drop_begin(Loop->operands()))
        if (auto *Property = dyn_cast_or_null<MDNode>(Operand.get()))
          if (Property->getNumOperands())
            if (auto *Key = dyn_cast_or_null<MDString>(Property->getOperand(0)))
              Check(Key->getString(), &I);
    auto *Call = dyn_cast<CallBase>(&I);
    Function *Callee = Call ? Call->getCalledFunction() : nullptr;
    if (!Callee)
      continue;
    Check(Callee->getName(), &I);
    if (Callee->getIntrinsicID() == Intrinsic::ptr_annotation &&
        Call->arg_size() >= 2) {
      StringRef Text;
      if (getConstantStringInfo(Call->getArgOperand(1), Text))
        Check(Text, &I);
    }
  }
}

// A vector is not necessarily a Tile. Seed from explicit register/ABI
// contracts and propagate only through operations that preserve the carrier.
// In the all-vector-as-tilereg mode, native fixed vectors of at least 128 B
// also use Tile registers (the same cutoff as LinxV5TargetLowering).
static SmallPtrSet<Value *, 32> collectTileCarriers(Function &F,
                                                    bool IncludeNativeVectors = true) {
  SmallPtrSet<Value *, 32> Tiles;
  auto Mark = [&](Value *V) {
    if (V && V->getType()->isVectorTy() && !isa<Constant>(V))
      Tiles.insert(V);
  };
  auto MarkABIArgument = [&](Function &Callee, auto GetArgument) {
    unsigned Index = 0;
    StringRef Profile =
        Callee.getFnAttribute("linx-local-tile-abi").getValueAsString();
    if (!Profile.split(':').first.getAsInteger(10, Index) &&
        Index < Callee.arg_size())
      Mark(GetArgument(Index));
  };
  if (F.hasFnAttribute("linx-local-tile-abi"))
    MarkABIArgument(F, [&](unsigned I) { return F.getArg(I); });

  auto NativeTileType = [&](Value *V) {
    if (!IncludeNativeVectors)
      return false;
    auto *Ty = dyn_cast<FixedVectorType>(V->getType());
    if (!EnableAllVectorAsTilereg || !Ty ||
        F.getParent()->getDataLayout().getTypeSizeInBits(Ty) < 1024)
      return false;
    return EVT::getEVT(Ty).isSimple();
  };
  for (Argument &A : F.args())
    if (NativeTileType(&A))
      Mark(&A);
  for (Instruction &I : instructions(F)) {
    if (NativeTileType(&I))
      Mark(&I);
    auto *Call = dyn_cast<CallBase>(&I);
    if (!Call)
      continue;
    if (Function *Callee = Call->getCalledFunction()) {
      if (Callee->hasFnAttribute("linx-local-tile-abi")) {
        Mark(Call);
        MarkABIArgument(*Callee, [&](unsigned I) -> Value * {
          return I < Call->arg_size() ? Call->getArgOperand(I) : nullptr;
        });
      } else if (Callee->getName().startswith("llvm.linx.blk.") ||
                 Callee->getName().startswith("llvm.linx.vcall.") ||
                 Callee->getName().startswith("llvm.linx.mcall.")) {
        Mark(Call);
        for (Value *Arg : Call->args())
          Mark(Arg);
      } else if (Callee->getIntrinsicID() == Intrinsic::linx_tile_hand_hint) {
        Mark(Call);
        if (Call->arg_size() >= 1)
          Mark(Call->getArgOperand(0));
      }
      continue;
    }
    auto *Asm = dyn_cast<InlineAsm>(Call->getCalledOperand());
    if (!Asm)
      continue;
    auto Constraints = Asm->ParseConstraints();
    auto IsTile = [&](const InlineAsm::ConstraintInfo &C) {
      return llvm::is_contained(C.Codes, "Tr");
    };
    unsigned ArgIndex = 0, OutputIndex = 0;
    for (const auto &C : Constraints) {
      bool Tile = IsTile(C);
      if (C.Type == InlineAsm::isInput)
        for (const std::string &Code : C.Codes) {
          unsigned Output;
          if (!StringRef(Code).getAsInteger(10, Output) &&
              Output < Constraints.size())
            Tile |= IsTile(Constraints[Output]);
        }
      if (C.Type == InlineAsm::isOutput && !C.isIndirect) {
        if (Tile) {
          Mark(Call);
          for (User *U : Call->users())
            if (auto *Extract = dyn_cast<ExtractValueInst>(U))
              if (Extract->getIndices().size() == 1 &&
                  Extract->getIndices()[0] == OutputIndex)
                Mark(Extract);
        }
        ++OutputIndex;
      }
      if (C.hasArg()) {
        if (Tile && ArgIndex < Call->arg_size())
          Mark(Call->getArgOperand(ArgIndex));
        ++ArgIndex;
      }
    }
  }

  bool Changed;
  do {
    Changed = false;
    for (Instruction &I : instructions(F)) {
      if (!I.getType()->isVectorTy() ||
          !(isa<PHINode>(I) || isa<SelectInst>(I) || isa<BitCastInst>(I) ||
            isa<FreezeInst>(I)))
        continue;
      bool Tile = Tiles.count(&I) ||
                  llvm::any_of(I.operands(), [&](Value *V) {
                    return Tiles.count(V);
                  });
      if (!Tile)
        continue;
      Changed |= Tiles.insert(&I).second;
      for (Value *Operand : I.operands())
        if (Operand->getType()->isVectorTy() && !isa<Constant>(Operand))
          Changed |= Tiles.insert(Operand).second;
    }
  } while (Changed);
  return Tiles;
}

static void verifyLocalTileCallBoundaries(Function &F, DominatorTree &DT) {
  SmallVector<CallInst *, 4> Calls;
  for (Instruction &I : instructions(F))
    if (auto *Call = dyn_cast<CallInst>(&I))
      if (Call->getCalledFunction() &&
          Call->getCalledFunction()->hasFnAttribute("linx-local-tile-abi")) {
        if (!Call->getAttributes().hasRetAttr(Attribute::InReg))
          reject(F, Call, "Local Tile ABI call result requires inreg");
        Calls.push_back(Call);
      }
  if (Calls.empty())
    return;
  // Tile loads/stores are supported by normal lowering. Only values live
  // across an actual ABI call need a preservation check.
  auto Carriers = collectTileCarriers(F);
  for (CallInst *Call : Calls)
    for (Value *Carrier : Carriers) {
      auto *Definition = dyn_cast<Instruction>(Carrier);
      if (Carrier == Call || (Definition && !DT.dominates(Definition, Call)))
        continue;
      SmallPtrSet<BasicBlock *, 1> Kills;
      if (Definition)
        Kills.insert(Definition->getParent());
      for (User *U : Carrier->users()) {
        auto *Use = dyn_cast<Instruction>(U);
        if (!Use || Use == Call || isa<DbgInfoIntrinsic>(Use))
          continue;
        bool Live = false;
        if (auto *Phi = dyn_cast<PHINode>(Use)) {
          for (unsigned I = 0; I < Phi->getNumIncomingValues(); ++I) {
            if (Phi->getIncomingValue(I) != Carrier)
              continue;
            BasicBlock *Edge = Phi->getIncomingBlock(I);
            if (Edge == Call->getParent()) {
              Live = true;
              break;
            }
            SmallVector<BasicBlock *, 4> Starts(successors(Call->getParent()));
            Live |= !Starts.empty() &&
                    isPotentiallyReachableFromMany(Starts, Edge, &Kills, &DT);
          }
        } else if (Use->getParent() == Call->getParent()) {
          Live = Call->comesBefore(Use);
          if (!Live && !Definition) {
            SmallVector<BasicBlock *, 4> Starts(successors(Call->getParent()));
            Live = !Starts.empty() &&
                   isPotentiallyReachableFromMany(Starts, Use->getParent(),
                                                  nullptr, &DT);
          }
        } else {
          // Re-executing the defining block creates the next dynamic value;
          // paths through that block do not keep this generation live.
          SmallVector<BasicBlock *, 4> Starts(successors(Call->getParent()));
          Live = !Starts.empty() && isPotentiallyReachableFromMany(
                                        Starts, Use->getParent(), &Kills, &DT);
        }
        if (Live)
          reject(
              F, Call,
              "Local Tile ABI cannot preserve another live Tile across a call");
      }
    }
}

// Fail closed if an explicit Tile register value is loaded from or stored to
// memory via an ordinary vector load/store after full optimization (e.g. a
// non-inlined function taking pto::Tile& by reference, Issue #120). Ordinary
// vector loads/stores only carry byte width and drop Tile dtype/layout/valid
// shape contracts, which would otherwise silently lower to NORM/S32 and abort
// at runtime.
static void verifyNoRawTileCarrierMemoryAccess(Function &F) {
  if (!EnableAllVectorAsTilereg || F.hasOptNone())
    return;
  auto ExplicitTiles = collectTileCarriers(F, /*IncludeNativeVectors=*/false);
  if (ExplicitTiles.empty())
    return;
  const DataLayout &DL = F.getParent()->getDataLayout();
  auto IsTileVectorType = [&](Type *Ty) {
    auto *VT = dyn_cast<FixedVectorType>(Ty);
    return VT && DL.getTypeSizeInBits(VT).getFixedValue() >= 1024;
  };
  for (Instruction &I : instructions(F)) {
    if (auto *LI = dyn_cast<LoadInst>(&I)) {
      if (IsTileVectorType(LI->getType()) && ExplicitTiles.count(LI))
        reject(F, LI,
               "non-inlined Tile carrier memory load is not supported "
               "(raw vector load drops Tile dtype/layout/valid-shape contract; "
               "mark helper always_inline or use explicit TLOAD/TSTORE)");
    } else if (auto *SI = dyn_cast<StoreInst>(&I)) {
      Value *V = SI->getValueOperand();
      if (IsTileVectorType(V->getType()) && ExplicitTiles.count(V))
        reject(F, SI,
               "non-inlined Tile carrier memory store is not supported "
               "(raw vector store drops Tile dtype/layout/valid-shape contract; "
               "mark helper always_inline or use explicit TLOAD/TSTORE)");
    }
  }
}

static void verifyContracts(Function &F, bool RejectRawTileMem = false) {
  rejectRetiredContracts(F);
  DominatorTree DT(F);
  verifyLocalTileCallBoundaries(F, DT);
  if (RejectRawTileMem)
    verifyNoRawTileCarrierMemoryAccess(F);
}

class LinxV5TileContractVerifierLegacy : public FunctionPass {
public:
  static char ID;
  LinxV5TileContractVerifierLegacy() : FunctionPass(ID) {}
  bool runOnFunction(Function &F) override {
    verifyContracts(F);
    return false;
  }
  void getAnalysisUsage(AnalysisUsage &AU) const override {
    AU.setPreservesAll();
  }
};
} // namespace

char LinxV5TileContractVerifierLegacy::ID = 0;
INITIALIZE_PASS(LinxV5TileContractVerifierLegacy, "linxv5-tile-contract-verify",
                "Verify explicit Linx Tile IR contracts", false, true)

FunctionPass *llvm::createLinxV5TileContractVerifierPass() {
  return new LinxV5TileContractVerifierLegacy();
}

PreservedAnalyses
LinxV5TileContractVerifierPass::run(Function &F, FunctionAnalysisManager &) {
  if (Early)
    rejectRetiredContracts(F);
  else
    verifyContracts(F, RejectRawTileMem);
  return PreservedAnalyses::all();
}
