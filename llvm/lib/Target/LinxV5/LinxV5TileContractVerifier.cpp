//===-- LinxV5TileContractVerifier.cpp - explicit Tile IR contracts
//--------===//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//===----------------------------------------------------------------------===//

#include "LinxV5.h"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/Analysis/CFG.h"
#include "llvm/Analysis/ValueTracking.h"
#include "llvm/IR/DiagnosticInfo.h"
#include "llvm/IR/Dominators.h"
#include "llvm/IR/InstIterator.h"
#include "llvm/IR/IntrinsicInst.h"
#include "llvm/InitializePasses.h"
#include "llvm/Pass.h"
#include "llvm/Support/ErrorHandling.h"

using namespace llvm;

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
         Name.startswith("llvm.linx.experimental.ew.mask.");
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
  for (Instruction &I : instructions(F)) {
    Type *MemoryType = nullptr;
    if (auto *Load = dyn_cast<LoadInst>(&I))
      MemoryType = Load->getType();
    if (auto *Store = dyn_cast<StoreInst>(&I))
      MemoryType = Store->getValueOperand()->getType();
    if (MemoryType && MemoryType->isVectorTy())
      reject(F, &I, "Local Tile ABI left an unpromoted vector payload access");
  }
  SmallVector<Value *, 16> Carriers;
  for (Argument &A : F.args())
    if (A.getType()->isVectorTy())
      Carriers.push_back(&A);
  for (Instruction &I : instructions(F))
    if (I.getType()->isVectorTy())
      Carriers.push_back(&I);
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

static void verifyContracts(Function &F) {
  rejectRetiredContracts(F);
  DominatorTree DT(F);
  verifyLocalTileCallBoundaries(F, DT);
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
    verifyContracts(F);
  return PreservedAnalyses::all();
}
