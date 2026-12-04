//===-- LinxV5TileDefinedness.cpp - Publish typed undefined PHI inputs -------===//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "LinxV5.h"
#include "LinxV5InstrInfo.h"
#include "MCTargetDesc/LinxV5BaseInfo.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/CodeGen/MachineFunctionPass.h"
#include "llvm/CodeGen/MachineInstrBuilder.h"
#include "llvm/CodeGen/MachineRegisterInfo.h"
#include "llvm/InitializePasses.h"
#include "llvm/IR/InlineAsm.h"
#include "llvm/Support/MathExtras.h"
#include "llvm/Support/Regex.h"

using namespace llvm;
namespace {
class LinxV5TileDefinedness : public MachineFunctionPass {
  // Accept only the closed, unmasked TileOP comparison schema. In particular,
  // PEMask in a legacy descriptor alone cannot prove a full B.IOT mask, and an
  // extra tile/scalar binding can be an execution predicate. Unknown assembly
  // keeps the ordinary diagnostic path rather than losing definedness state.
  static bool isUnmaskedComparison(StringRef Text, bool Scalar) {
    static const Regex DataAttributes(
        "^B[.]DATR Zero, (EQ|NE|LT|GT|LE|GE)$");
    static const Regex Dimension(
        "^B[.]DIM (zero|\\$[0-9]+), ([-]?[0-9]+|\\$\\{[0-9]+:c\\}), ->lb[012]$");
    static const Regex TileBinding(
        "^B[.]IOT \\$[0-9]+(, \\$[0-9]+)?, mask=1111, last, "
        "->\\$[0-9]+<\\$\\{[0-9]+:Z\\}>$");
    static const Regex ScalarBinding("^B[.]IOR \\[\\$[0-9]+\\], ?\\[\\]$");
    SmallVector<StringRef, 12> Lines;
    Text.split(Lines, '\n');
    unsigned Starts = 0, Attributes = 0, Bindings = 0, Scalars = 0;
    for (StringRef Line : Lines) {
      Line = Line.trim();
      if (Line.empty())
        continue;
      if (Line.startswith("BSTART.TEPL "))
        ++Starts;
      else if (DataAttributes.match(Line))
        ++Attributes;
      else if (Dimension.match(Line))
        continue;
      else if (TileBinding.match(Line)) {
        // TCMP has exactly two mathematical tile sources; TCMPS has one.
        unsigned Sources = Line.take_front(Line.find("mask=")).count('$');
        if (Sources != (Scalar ? 1u : 2u))
          return false;
        ++Bindings;
      } else if (Scalar && ScalarBinding.match(Line))
        ++Scalars;
      else
        return false;
    }
    return Starts == 1 && Attributes == 1 && Bindings == 1 && Scalars <= 1;
  }

  // Snapshot predicates before register allocation. Only the numeric 0/1
  // representation may acquire a stack slot; reconstruct a short-lived
  // PredicateCell for each consuming instruction.
  bool legalizePredicateLifetimes(MachineFunction &MF) {
    MachineRegisterInfo &MRI = MF.getRegInfo();
    const TargetInstrInfo *TII = MF.getSubtarget().getInstrInfo();
    struct Candidate {
      MachineInstr *Producer;
      Register Value;
      LinxV5::TileDescriptor Descriptor;
    };
    SmallVector<Candidate, 8> Candidates;
    for (MachineBasicBlock &MBB : MF)
      for (MachineInstr &MI : MBB) {
        if (!MI.isInlineAsm())
          continue;
        StringRef Text = MI.getOperand(InlineAsm::MIOp_AsmString).getSymbolName();
        bool Compare = Text.startswith("BSTART.TEPL 45,") ||
                       Text.startswith("BSTART.TEPL TCMPS,") ||
                       Text.startswith("BSTART.TEPL 13,") ||
                       Text.startswith("BSTART.TEPL TCMP,");
        bool Scalar = Text.startswith("BSTART.TEPL 45,") ||
                      Text.startswith("BSTART.TEPL TCMPS,");
        if (!Compare || !isUnmaskedComparison(Text, Scalar))
          continue;
        for (MachineOperand &MO : MI.operands()) {
          if (!MO.isReg() || !MO.isDef() || MO.isImplicit() ||
              !MO.getReg().isVirtual())
            continue;
          Register Reg = MO.getReg();
          if (!LinxV5::Tile_ABSRegClass.hasSubClassEq(MRI.getRegClass(Reg)))
            continue;
          auto D = LinxV5::tryGetVirtualTileDescriptor(MF, Reg);
          if (!D || D->getStorageKind() != LinxV5::TileStorageKind::PredicateCell ||
              D->HasRuntimeDimensions || D->ValidRowReg || D->ValidColReg ||
              D->PhysicalColReg || D->PEMask != 15 ||
              (D->Layout != LinxV5Op::ArgFormat::CUBE_M16 &&
               D->Layout != LinxV5Op::ArgFormat::CUBE_M32) ||
              (D->PredicateBasisType != LinxV5Op::DataType::U16 &&
               D->PredicateBasisType != LinxV5Op::DataType::S16 &&
               D->PredicateBasisType != LinxV5Op::DataType::U32 &&
               D->PredicateBasisType != LinxV5Op::DataType::S32))
            continue;
          unsigned Rows = D->Layout == LinxV5Op::ArgFormat::CUBE_M16 ? 16 : 32;
          uint64_t NumericBytes = uint64_t(Rows) * D->ValidCol *
              LinxV5::getTileDataTypeBits(D->PredicateBasisType) / 8;
          if (D->ValidRow > Rows || NumericBytes > 256 * 1024)
            continue;
          // Do not speculate across PHIs or reinterpret ordinary vector uses.
          // Even one distant consumer can force a predicate spill.
          unsigned Uses = 0;
          bool Supported = true;
          for (MachineInstr &User : MRI.use_nodbg_instructions(Reg)) {
            ++Uses;
            Supported &= User.isInlineAsm();
          }
          if (Supported && Uses != 0)
            Candidates.push_back({&MI, Reg, *D});
        }
      }
    for (const Candidate &C : Candidates) {
      const auto &D = C.Descriptor;
      MachineInstr &Producer = *C.Producer;
      SmallVector<MachineInstr *, 8> Users;
      for (MachineInstr &User : MRI.use_nodbg_instructions(C.Value))
        if (!is_contained(Users, &User))
          Users.push_back(&User);
      unsigned Rows = D.Layout == LinxV5Op::ArgFormat::CUBE_M16 ? 16 : 32;
      unsigned Bits = LinxV5::getTileDataTypeBits(D.PredicateBasisType);
      unsigned Bytes = PowerOf2Ceil(
          std::max(128u, Rows * D.ValidCol * Bits / 8));
      unsigned Size = Log2_32(Bytes) - 6;
      unsigned Columns = Bytes * 8 / (Rows * Bits);
      auto NewTile = [&]() {
        return MRI.createVirtualRegister(&LinxV5::Tile_ABSRegClass);
      };
      Register Zero = NewTile(), One = NewTile(), Numeric = NewTile();
      Register ScalarOne = MRI.createVirtualRegister(&LinxV5::GRRegClass);
      MachineBasicBlock &MBB = *Producer.getParent();
      auto Insert = std::next(Producer.getIterator());
      DebugLoc DL = Producer.getDebugLoc();
      BuildMI(MBB, Insert, DL, TII->get(LinxV5::ADDI), ScalarOne)
          .addReg(LinxV5::R0).addImm(1);
      auto Fill = [&](Register Dest, Register Scalar) {
        BuildMI(MBB, Insert, DL,
                TII->get(LinxV5::PseudoTEXPANDS_Row_SizeI), Dest)
            .addReg(LinxV5::R0).addImm(D.ValidRow)
            .addReg(LinxV5::R0).addImm(D.ValidCol)
            .addImm(D.PredicateBasisType).addImm(D.Layout).addImm(Size)
            .addReg(Scalar).addImm(Columns);
      };
      Fill(Zero, LinxV5::R0);
      Fill(One, ScalarOne);
      auto Flag = [](unsigned Kind) {
        return InlineAsm::getFlagWordForRegClass(
            InlineAsm::getFlagWord(Kind, 1), LinxV5::Tile_ABSRegClassID);
      };
      auto AddReg = [&](MachineInstrBuilder &B, Register R, bool Def) {
        B.addImm(Flag(Def ? InlineAsm::Kind_RegDef : InlineAsm::Kind_RegUse))
            .addReg(R, Def ? RegState::Define : 0);
      };
      std::string Shape = ("B.DIM zero, " + Twine(D.ValidCol) +
                           ", ->lb0\nB.DIM zero, " + Twine(D.ValidRow) +
                           ", ->lb1\n").str();
      std::string Select = ("BSTART.TEPL TSEL, " + Twine(D.PredicateBasisType) +
          "\n.if ${5:c} == 29\nB.DATR NORM, Null\n"
          ".elseif ${5:c} == 31\nB.DATR NORM, Null\n.endif\n" + Shape +
          "B.DIM zero, " + Twine(Columns) + ", ->lb2\n"
          "B.IOT $1, $2, mask=1111\n"
          "B.IOT $3, mask=1111, last, ->$0<${4:Z}>\n").str();
      auto Save = BuildMI(MBB, Insert, DL, TII->get(TargetOpcode::INLINEASM))
          .addExternalSymbol(MF.createExternalSymbolName(Select))
          .addImm(InlineAsm::Extra_HasSideEffects);
      AddReg(Save, Numeric, true);
      AddReg(Save, C.Value, false);
      AddReg(Save, One, false);
      AddReg(Save, Zero, false);
      Save.addImm(InlineAsm::getFlagWord(InlineAsm::Kind_Imm, 1)).addImm(Size)
          .addImm(InlineAsm::getFlagWord(InlineAsm::Kind_Imm, 1)).addImm(D.Layout);
      std::string Compare = ("BSTART.TEPL TCMPS, " + Twine(D.PredicateBasisType) +
          "\nB.DATR Zero, NE\n" + Shape + "B.DIM zero, " + Twine(Columns) +
          ", ->lb2\nB.IOT $1, mask=1111, last, ->$0<${2:Z}>\n").str();
      for (MachineInstr *User : Users) {
        Register Restored = NewTile();
        auto Restore = BuildMI(*User->getParent(), User->getIterator(),
                               User->getDebugLoc(), TII->get(TargetOpcode::INLINEASM))
            .addExternalSymbol(MF.createExternalSymbolName(Compare))
            .addImm(InlineAsm::Extra_HasSideEffects);
        AddReg(Restore, Restored, true);
        AddReg(Restore, Numeric, false);
        Restore.addImm(InlineAsm::getFlagWord(InlineAsm::Kind_Imm, 1))
            .addImm(D.SizeCode);
        for (MachineOperand &MO : User->operands())
          if (MO.isReg() && MO.isUse() && MO.getReg() == C.Value) {
            MO.setReg(Restored);
            MO.setIsKill(false);
          }
      }
      MRI.clearKillFlags(C.Value);
    }
    return !Candidates.empty();
  }
public:
  static char ID;
  LinxV5TileDefinedness() : MachineFunctionPass(ID) {}
  StringRef getPassName() const override { return "LinxV5 Tile Definedness"; }
  bool runOnMachineFunction(MachineFunction &MF) override {
    MachineRegisterInfo &MRI = MF.getRegInfo();
    if (!MRI.isSSA())
      return false;
    const TargetInstrInfo *TII = MF.getSubtarget().getInstrInfo();
    auto IsTile = [&](Register R) {
      const TargetRegisterClass *RC = MRI.getRegClass(R);
      return LinxV5::Tile_ABSRegClass.hasSubClassEq(RC) ||
             LinxV5::Tile_ABS_CGRegClass.hasSubClassEq(RC);
    };
    SmallVector<MachineInstr *, 8> Seeds;
    for (MachineBasicBlock &MBB : MF)
      for (MachineInstr &MI : MBB)
        if (MI.isImplicitDef() && MI.getOperand(0).getReg().isVirtual() &&
            IsTile(MI.getOperand(0).getReg()))
          Seeds.push_back(&MI);
    bool Changed = false;
    for (MachineInstr *Seed : Seeds) {
      // Undefined ordinary LLVM values may choose zero, but the hardware
      // source must name a real publication. Obtain its storage contract only
      // from concrete inputs of the same SSA PHI/COPY component.
      SmallVector<Register, 8> Work{Seed->getOperand(0).getReg()};
      DenseSet<Register> Seen;
      Optional<LinxV5::TileDescriptor> Descriptor;
      bool Conflict = false;
      while (!Work.empty() && !Conflict) {
        Register Reg = Work.pop_back_val();
        if (!Seen.insert(Reg).second)
          continue;
        for (MachineInstr &User : MRI.use_nodbg_instructions(Reg)) {
          // An open B.ASSEMBLE parent has a separate initialization protocol;
          // publishing it here would consume its reserved hand too early.
          if (User.isInlineAsm() &&
              StringRef(User.getOperand(InlineAsm::MIOp_AsmString)
                            .getSymbolName()).contains("B.ASSEMBLE")) {
            Conflict = true;
            break;
          }
          if (!User.isCopy() && !User.isPHI())
            continue;
          Register Output = User.getOperand(0).getReg();
          if (!Output.isVirtual() || !IsTile(Output))
            continue;
          if (auto D = LinxV5::tryGetVirtualTileDescriptor(MF, Output)) {
            if (Descriptor && !(*Descriptor == *D)) {
              Conflict = true;
              break;
            }
            Descriptor = D;
          }
          Work.push_back(Output);
        }
      }
      if (Conflict || !Descriptor)
        continue;
      const auto &D = *Descriptor;
      bool FillSupported = false;
      switch (D.DataType) {
      case LinxV5Op::DataType::FP64:
      case LinxV5Op::DataType::FP32:
      case LinxV5Op::DataType::TF32:
      case LinxV5Op::DataType::HF32:
      case LinxV5Op::DataType::FP16:
      case LinxV5Op::DataType::BF16:
      case LinxV5Op::DataType::e4m3:
      case LinxV5Op::DataType::e5m2:
      case LinxV5Op::DataType::S64:
      case LinxV5Op::DataType::S32:
      case LinxV5Op::DataType::S16:
      case LinxV5Op::DataType::S8:
      case LinxV5Op::DataType::U64:
      case LinxV5Op::DataType::U32:
      case LinxV5Op::DataType::U16:
      case LinxV5Op::DataType::U8:
        FillSupported = true;
        break;
      }
      if (!FillSupported || D.PredicateBasisType != 31 ||
          D.PackedPredicate || D.HasRuntimeDimensions || D.ValidRowReg ||
          D.ValidColReg || D.PhysicalColReg || D.PEMask != 0b1111 ||
          (D.Layout != LinxV5Op::ArgFormat::NORM &&
           D.Layout != LinxV5Op::ArgFormat::CUBE_M16 &&
           D.Layout != LinxV5Op::ArgFormat::CUBE_M32))
        continue;
      Register Target = Seed->getOperand(0).getReg();
      Register Published = MRI.getRegClass(Target) == &LinxV5::Tile_ABS_CGRegClass
                               ? MRI.createVirtualRegister(&LinxV5::Tile_ABSRegClass)
                               : Target;
      BuildMI(*Seed->getParent(), Seed->getIterator(), Seed->getDebugLoc(),
              TII->get(LinxV5::PseudoTEXPANDS_Row_SizeI), Published)
          .addReg(LinxV5::R0)
          .addImm(D.ValidRow)
          .addReg(LinxV5::R0)
          .addImm(D.ValidCol)
          .addImm(D.DataType)
          .addImm(D.Layout)
          .addImm(D.SizeCode)
          .addReg(LinxV5::R0)
          .addImm(D.PhysicalCol);
      if (Published != Target)
        BuildMI(*Seed->getParent(), Seed->getIterator(), Seed->getDebugLoc(),
                TII->get(TargetOpcode::COPY), Target).addReg(Published);
      Seed->eraseFromParent();
      Changed = true;
    }
    Changed |= legalizePredicateLifetimes(MF);
    return Changed;
  }
};
} // namespace
char LinxV5TileDefinedness::ID = 0;
INITIALIZE_PASS(LinxV5TileDefinedness, "linxv5-tile-definedness",
                "LinxV5 Tile Definedness", false, false)
FunctionPass *llvm::createLinxV5TileDefinednessPass() {
  return new LinxV5TileDefinedness();
}
