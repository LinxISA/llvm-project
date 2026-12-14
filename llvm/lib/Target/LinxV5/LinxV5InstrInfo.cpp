//===-- LinxV5InstrInfo.cpp - LinxV5 Instruction Information ---*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file contains the LinxV5 implementation of the TargetInstrInfo class.
//
//===----------------------------------------------------------------------===//

#include "LinxV5InstrInfo.h"
#include "LinxV5.h"
#include "LinxV5MachineFunctionInfo.h"
#include "LinxV5Subtarget.h"
#include "LinxV5TargetMachine.h"
#include "LinxV5TileDimension.h"
#include "MCTargetDesc/LinxV5BaseInfo.h"
#include "MCTargetDesc/LinxV5MatInt.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/Statistic.h"
#include "llvm/ADT/StringSwitch.h"
#include "llvm/CodeGen/LiveIntervals.h"
#include "llvm/CodeGen/LivePhysRegs.h"
#include "llvm/CodeGen/LiveRangeEdit.h"
#include "llvm/CodeGen/LiveRegMatrix.h"
#include "llvm/CodeGen/MachineFunctionPass.h"
#include "llvm/CodeGen/MachineInstrBuilder.h"
#include "llvm/CodeGen/MachineRegisterInfo.h"
#include "llvm/CodeGen/PseudoSourceValue.h"
#include "llvm/CodeGen/RegisterScavenging.h"
#include "llvm/IR/DerivedTypes.h"
#include "llvm/IR/DiagnosticInfo.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/LLVMContext.h"
#include "llvm/MC/MCAsmInfo.h"
#include "llvm/MC/TargetRegistry.h"
#include "llvm/Support/ErrorHandling.h"
#include "llvm/Support/MathExtras.h"

#include <queue>
#include <tuple>

using namespace llvm;

#define GET_INSTRINFO_CTOR_DTOR
#define GET_INSTRMAP_INFO
#include "LinxV5GenInstrInfo.inc"

#define DEBUG_TYPE "linxv5-instr-info"

static cl::opt<bool> DisableConstCheap(
    "disable-linxv5-const-cheap", cl::Hidden, cl::init(false),
    cl::desc("Do not treate an immediate/symbol as cheap as a move"));

static cl::opt<bool> EnableBFIOpt(
    "linxv5-enable-bfi-opt", cl::Hidden, cl::init(true),
    cl::desc("Optimize symmetric 64-bit const inst sequence with BFI."));

STATISTIC(NumStoreReg, "Number of store regs to stack slots");
STATISTIC(NumTileSpill, "Number of jcore-tile reg spills");

Optional<LinxV5::LocalTileABIInfo>
LinxV5::getLocalTileABIInfo(const Function &F) {
  Attribute Attr = F.getFnAttribute("linx-local-tile-abi");
  if (!Attr.isValid())
    return None;

  if (!F.getAttributes().hasRetAttr(Attribute::InReg))
    report_fatal_error(
        "linx-local-tile-abi requires an explicit inreg return marker");

  SmallVector<StringRef, 3> Fields;
  Attr.getValueAsString().split(Fields, ':');
  if (Fields.size() != 3)
    report_fatal_error("malformed linx-local-tile-abi attribute");

  unsigned ArgumentIndex = 0;
  unsigned PhysicalCols = 0;
  unsigned ValidCols = 0;
  if (Fields[0].getAsInteger(10, ArgumentIndex) ||
      Fields[1].getAsInteger(10, PhysicalCols) ||
      Fields[2].getAsInteger(10, ValidCols))
    report_fatal_error("non-numeric linx-local-tile-abi attribute");

  const bool SupportedProfile =
      (PhysicalCols == 128 && (ValidCols == 128 || ValidCols == 32)) ||
      (PhysicalCols == 2048 && ValidCols == 2048);
  if (!SupportedProfile || ArgumentIndex >= F.arg_size())
    report_fatal_error("unsupported linx-local-tile-abi profile");

  auto *ArgumentTy = dyn_cast<FixedVectorType>(
      F.getFunctionType()->getParamType(ArgumentIndex));
  auto *ReturnTy = dyn_cast<FixedVectorType>(F.getReturnType());
  auto IsExactType = [&](FixedVectorType *Ty) {
    return Ty && Ty->getElementType()->isIntegerTy(32) &&
           Ty->getNumElements() == PhysicalCols;
  };
  if (!IsExactType(ArgumentTy) || !IsExactType(ReturnTy))
    report_fatal_error(
        "linx-local-tile-abi type does not match its U32 NORM profile");

  Optional<unsigned> SizeCode =
      LinxV5SizeCode::sizeCodeForBytes(uint64_t{PhysicalCols} * 4);
  if (!SizeCode)
    report_fatal_error("linx-local-tile-abi capacity is not encodable");

  LocalTileABIInfo Info;
  Info.ArgumentIndex = ArgumentIndex;
  Info.Descriptor = TileDescriptor{
      LinxV5Op::DataType::U32, LinxV5Op::ArgFormat::NORM,
      /*ValidRow=*/1, ValidCols, PhysicalCols, *SizeCode,
      /*PackedPredicate=*/false};
  return Info;
}
STATISTIC(NumTileReload, "Number of jcore-tile reg reloads");

static inline MachineOperand *getAsmOperand(MachineInstr *MI, unsigned Val) {
  unsigned OpNo = InlineAsm::MIOp_FirstOperand;
  while (OpNo < MI->getNumOperands() && MI->getOperand(OpNo).isImm()) {
    unsigned Count =
        InlineAsm::getNumOperandRegisters(MI->getOperand(OpNo).getImm());
    if (Count >= MI->getNumOperands() - OpNo)
      return nullptr;
    if (!Val)
      return Count ? &MI->getOperand(OpNo + 1) : nullptr;
    --Val;
    OpNo += Count + 1;
  }
  return nullptr;
}

MachineOperand *LinxV5::parseAsmOperand(MachineInstr *MI, StringRef &Text,
                                       char *Modifier) {
  StringRef Remainder = Text;
  if (!Remainder.consume_front("$"))
    return nullptr;
  bool Braced = Remainder.consume_front("{");
  StringRef Digits = Remainder.take_while(isDigit);
  unsigned Group;
  if (Digits.getAsInteger(10, Group))
    return nullptr;
  Remainder = Remainder.drop_front(Digits.size());
  char Code = 0;
  if (Braced) {
    if (Remainder.consume_front(":")) {
      if (Remainder.empty() || Remainder.front() == '}')
        return nullptr;
      Code = Remainder.front();
      Remainder = Remainder.drop_front();
    }
    if (!Remainder.consume_front("}"))
      return nullptr;
  }
  Text = Remainder;
  if (Modifier)
    *Modifier = Code;
  return getAsmOperand(MI, Group);
}

static const char *parseAsmOperand(MachineInstr *MI, const char *Text,
                                   MachineOperand *&MO) {
  StringRef Remainder = Text;
  MO = LinxV5::parseAsmOperand(MI, Remainder);
  return Remainder.data() == Text ? nullptr : Remainder.data();
}

// parse '${1}<${2}>'
static bool parseTileDstWithSize(LinxV5::SingleAsm &SA, MachineInstr *MI,
                                 StringRef &Text) {
  MachineOperand *Dst = LinxV5::parseAsmOperand(MI, Text);
  if (!Dst)
    return false;

  // v5: "->$N" without <size> — size is now TSize=%c[N] earlier in the
  // string, not embedded in the dst operand. Record def with size=0
  // (implicit/unknown); callers handle size=0 by falling back to other
  // size sources (e.g. TileDType).
  if (!Text.consume_front("<")) {
    // v5 form: ->dst without <size>
    SA.Defs.push_back(Dst);
    SA.Sizes.push_back(0);
    return true;
  }

  size_t End = Text.find('>');
  if (End == StringRef::npos)
    return false;
  StringRef Field = Text.take_front(End);
  unsigned SizeCode = 0;
  if (Field.startswith("$")) {
    MachineOperand *Size = LinxV5::parseAsmOperand(MI, Field);
    if (!Field.empty())
      return false;
    if (Size && Size->isImm())
      SizeCode = Size->getImm();
  } else {
    while (SizeCode <= LinxV5SizeCode::SharedMaxSizeCode &&
           Field != LinxV5SizeCode::sizeCodeToString(SizeCode))
      ++SizeCode;
    if (SizeCode > LinxV5SizeCode::SharedMaxSizeCode)
      return false;
  }
  SA.Defs.push_back(Dst);
  // The <size> field is expected to bind an immediate TSize code ("i"
  // constraint).  If it resolves to a register (or cannot be resolved) instead
  // of an immediate -- e.g. a TileOP region row-expand whose "->dst<%Z>"
  // selector points at the subview range-base GPR (issue #109) -- do not read
  // it with getImm(): that aborts codegen here, in the TReg-to-Offset pass,
  // long before the AsmPrinter's :Z handler can emit its "0B" sentinel.  Record
  // an unknown size (0) and let downstream size resolution proceed, matching
  // the v5 no-<size> fallback above and the AsmPrinter's parallel :Z guard.
  SA.Sizes.push_back(SizeCode);
  Text = Text.drop_front(End + 1);
  return true;
}

static inline const char *skipSeparator(const char *p) {
  while (*p == ',' || *p == ' ' || *p == '\t')
    ++p;
  return p;
}

static bool isMatrixInlineAsm(StringRef Text) {
  return Text.startswith("BSTART.TGEMV") || Text.startswith("BSTART.TMATMUL") ||
         Text.startswith("BSTART.CUBE TGEMV") ||
         Text.startswith("BSTART.CUBE TMATMUL");
}

// Descriptor analysis sees the unexpanded asm template. In particular, the
// CScale templates spell the same destination in both arms of a constant .if.
// Select the active arm before counting destinations or mathematical sources.
// This deliberately accepts only constant operands and simple comparisons;
// unknown assembler expressions cannot prove a descriptor.
static Optional<std::string> getActiveMatrixInlineAsm(MachineInstr &MI,
                                                      StringRef Text) {
  auto Constant = [&](StringRef Field) -> Optional<int64_t> {
    Field = Field.trim();
    if (Field.consume_front("${")) {
      if (!Field.consume_back(":c}"))
        return None;
      unsigned Index;
      if (Field.getAsInteger(10, Index))
        return None;
      MachineOperand *MO = getAsmOperand(&MI, Index);
      if (!MO || !MO->isImm())
        return None;
      return MO->getImm();
    }
    int64_t Value;
    if (Field.getAsInteger(0, Value))
      return None;
    return Value;
  };
  auto Condition = [&](auto &&Self, StringRef Expr) -> Optional<bool> {
    Expr = Expr.trim();
    // LLVM asm escapes a literal '$' with '$$' and a literal '|' with '$|'.
    // Matrix templates use the latter for assembler logical OR.
    for (StringRef Op : {StringRef("$|$|"), StringRef("||"), StringRef("&&")}) {
      unsigned Depth = 0;
      for (size_t I = 0; I < Expr.size(); ++I) {
        if (Expr[I] == '(')
          ++Depth;
        else if (Expr[I] == ')') {
          if (!Depth)
            return None;
          --Depth;
        } else if (!Depth && Expr.substr(I).startswith(Op)) {
          auto Left = Self(Self, Expr.take_front(I));
          auto Right = Self(Self, Expr.drop_front(I + Op.size()));
          if (!Left || !Right)
            return None;
          return Op == "&&" ? *Left && *Right : *Left || *Right;
        }
      }
      if (Depth)
        return None;
    }
    if (Expr.startswith("(") && Expr.endswith(")"))
      return Self(Self, Expr.drop_front().drop_back());
    for (StringRef Op : {StringRef("=="), StringRef("!=")}) {
      size_t Pos = Expr.find(Op);
      if (Pos == StringRef::npos)
        continue;
      auto Left = Constant(Expr.take_front(Pos));
      auto Right = Constant(Expr.drop_front(Pos + Op.size()));
      if (!Left || !Right)
        return None;
      return Op == "==" ? *Left == *Right : *Left != *Right;
    }
    auto Value = Constant(Expr);
    if (!Value)
      return None;
    return *Value != 0;
  };
  struct Conditional {
    bool ParentActive;
    bool Taken;
    bool SawElse = false;
  };
  SmallVector<Conditional, 4> Stack;
  bool Active = true;
  std::string Result;
  SmallVector<StringRef, 32> Lines;
  Text.split(Lines, '\n');
  for (StringRef Line : Lines) {
    StringRef Directive = Line.trim();
    if (Directive.consume_front(".if ")) {
      auto Value =
          Active ? Condition(Condition, Directive) : Optional<bool>(false);
      if (!Value)
        return None;
      Stack.push_back({Active, *Value});
      Active = Active && *Value;
    } else if (Directive.consume_front(".elseif ")) {
      if (Stack.empty() || Stack.back().SawElse)
        return None;
      auto Value = Stack.back().ParentActive && !Stack.back().Taken
                       ? Condition(Condition, Directive)
                       : Optional<bool>(false);
      if (!Value)
        return None;
      auto &Top = Stack.back();
      Active = Top.ParentActive && !Top.Taken && *Value;
      Top.Taken |= *Value;
    } else if (Directive == ".else") {
      if (Stack.empty() || Stack.back().SawElse)
        return None;
      auto &Top = Stack.back();
      Active = Top.ParentActive && !Top.Taken;
      Top.SawElse = true;
    } else if (Directive == ".endif") {
      if (Stack.empty())
        return None;
      Active = Stack.pop_back_val().ParentActive;
    } else if (Directive.startswith(".if")) {
      return None;
    } else if (Active) {
      Result.append(Line.data(), Line.size());
      Result.push_back('\n');
    }
  }
  if (!Stack.empty())
    return None;
  return Result;
}

LinxV5::SingleAsm LinxV5::parseSingleAsm(MachineInstr *MI) {
  assert(MI->isInlineAsm() && "parseSingleAsm only works on inline asms");

  // Count the number of register definitions to find the asm string.
  unsigned NumDefs = 0;
  for (; MI->getOperand(NumDefs).isReg() && MI->getOperand(NumDefs).isDef();
       ++NumDefs)
    assert(NumDefs != MI->getNumOperands() - 2 && "No asm string?");

  assert(MI->getOperand(NumDefs).isSymbol() && "No asm string?");

  // Disassemble the AsmStr, printing out the literal pieces, the operands, etc.
  const char *AsmStr = MI->getOperand(NumDefs).getSymbolName();
  Optional<std::string> ActiveText;
  if (isMatrixInlineAsm(AsmStr)) {
    ActiveText = getActiveMatrixInlineAsm(*MI, AsmStr);
    if (!ActiveText)
      return {};
    AsmStr = ActiveText->c_str();
  }
  return parseSingleAsm(MI, AsmStr);
}

LinxV5::SingleAsm LinxV5::parseSingleAsm(MachineInstr *MI, StringRef Text) {
  SingleAsm SA;
  size_t Arrow;
  while ((Arrow = Text.find("->")) != StringRef::npos) {
    Text = Text.drop_front(Arrow + 2).ltrim(" \t");
    while (parseTileDstWithSize(SA, MI, Text))
      Text = Text.ltrim(", \t");
  }
  return SA;
}

bool LinxV5::isTileOp(const MachineInstr &MI) {
  if (MI.isInlineAsm()) {
    const MachineRegisterInfo &MRI = MI.getParent()->getParent()->getRegInfo();
    for (auto &MO : MI.operands()) {
      if (!MO.isReg())
        continue;
      Register Reg = MO.getReg();
      if (Reg.isPhysical() && LinxV5::Tile_ABSRegClass.contains(Reg))
        return true;
      if (Reg.isVirtual() &&
          LinxV5::Tile_ABSRegClass.hasSubClassEq(MRI.getRegClass(Reg)))
        return true;
    }
    return false;
  }
  uint64_t TSFlags = MI.getDesc().TSFlags;
  return LinxV5II::isTileOp(TSFlags);
}

Optional<bool> LinxV5::getAssembleControlBit(const MachineInstr &MI,
                                             unsigned OperandIndex) {
  if (!MI.isInlineAsm())
    return None;
  StringRef Asm(MI.getOperand(InlineAsm::MIOp_AsmString).getSymbolName());
  size_t Pos = Asm.find("B.ASSEMBLE");
  if (Pos == StringRef::npos)
    return None;
  Pos += strlen("B.ASSEMBLE");
  unsigned ConstraintIdx = 0;
  for (unsigned Seen = 0; Seen <= OperandIndex; ++Seen) {
    size_t Dollar = Asm.find_first_of("$%", Pos);
    if (Dollar == StringRef::npos)
      return None;
    Pos = Dollar;
    StringRef Digits;
    if (Asm[Pos] == '$') {
      ++Pos;
      if (Pos < Asm.size() && Asm[Pos] == '{') {
        size_t Close = Asm.find('}', Pos);
        if (Close == StringRef::npos)
          return None;
        StringRef Body = Asm.substr(Pos + 1, Close - Pos - 1);
        size_t Colon = Body.find(':');
        if (Colon != StringRef::npos)
          Body = Body.substr(0, Colon);
        Digits = Body;
        Pos = Close + 1;
      } else {
        size_t End = Asm.find_first_not_of("0123456789", Pos);
        Digits = Asm.slice(Pos, End == StringRef::npos ? Asm.size() : End);
        Pos = End == StringRef::npos ? Asm.size() : End;
      }
    } else {
      ++Pos;
      if (Pos < Asm.size() && Asm[Pos] == 'c')
        ++Pos;
      if (Pos < Asm.size() && Asm[Pos] == '[')
        return None;
      size_t End = Asm.find_first_not_of("0123456789", Pos);
      Digits = Asm.slice(Pos, End == StringRef::npos ? Asm.size() : End);
      Pos = End == StringRef::npos ? Asm.size() : End;
    }
    if (Digits.empty() || Digits.getAsInteger(10, ConstraintIdx))
      return None;
  }
  unsigned Group = 0;
  for (unsigned I = InlineAsm::MIOp_FirstOperand, E = MI.getNumOperands();
       I < E; ++Group) {
    const MachineOperand &Flag = MI.getOperand(I);
    if (!Flag.isImm())
      return None;
    unsigned N = InlineAsm::getNumOperandRegisters(Flag.getImm());
    if (Group == ConstraintIdx) {
      if (N != 1 || I + 1 >= E || !MI.getOperand(I + 1).isImm())
        return None;
      return MI.getOperand(I + 1).getImm() != 0;
    }
    I += 1 + N;
  }
  return None;
}

static bool isLocalTileReg(const MachineRegisterInfo &MRI, Register Reg) {
  if (Reg.isPhysical())
    return LinxV5::Tile_ABSRegClass.contains(Reg);
  return LinxV5::Tile_ABSRegClass.hasSubClassEq(MRI.getRegClass(Reg));
}

Register LinxV5::getAssembleParentRef(const MachineInstr &MI) {
  if (!MI.isInlineAsm() ||
      !StringRef(MI.getOperand(InlineAsm::MIOp_AsmString).getSymbolName())
           .contains("B.ASSEMBLE"))
    return LinxV5::NoRegister;

  // INIT publishes a destination.  Only a destination-free continuation has
  // a ParentRef.  The modifier attaches to the immediately preceding B.IOT
  // or B.IOS source-form binder, whose final Local tile operand is ParentRef;
  // earlier operands in the same binder are numeric writer fragments.
  if (llvm::any_of(MI.operands(), [](const MachineOperand &MO) {
        return MO.isReg() && MO.isDef() && !MO.isImplicit();
      }))
    return LinxV5::NoRegister;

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
    return LinxV5::NoRegister;

  size_t BinderEnd = Asm.find('\n', BinderPos);
  if (BinderEnd == StringRef::npos || BinderEnd > AssemblePos)
    BinderEnd = AssemblePos;

  const MachineRegisterInfo &MRI = MI.getParent()->getParent()->getRegInfo();
  Register ParentRef = LinxV5::NoRegister;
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
    const MachineOperand *MO = nullptr;
    for (unsigned I = InlineAsm::MIOp_FirstOperand, E = MI.getNumOperands();
         I < E; ++Group) {
      const MachineOperand &Flag = MI.getOperand(I);
      if (!Flag.isImm())
        break;
      unsigned N = InlineAsm::getNumOperandRegisters(Flag.getImm());
      if (Group == ConstraintIdx) {
        if (N == 1 && I + 1 < E)
          MO = &MI.getOperand(I + 1);
        break;
      }
      I += 1 + N;
    }
    if (!MO || !MO->isReg() || !MO->isUse() || MO->isImplicit())
      continue;
    Register Reg = MO->getReg();
    if (isLocalTileReg(MRI, Reg))
      ParentRef = Reg;
  }
  return ParentRef;
}

static bool isSharedTileReg(const MachineRegisterInfo &MRI, Register Reg) {
  if (Reg.isPhysical())
    return LinxV5::Shared_ABSRegClass.contains(Reg);
  return LinxV5::Shared_ABSRegClass.hasSubClassEq(MRI.getRegClass(Reg));
}

unsigned LinxV5::getTileOpRegSize(MachineInstr &MI, Register Reg) {
  if (MI.getOpcode() == LinxV5::PseudoV5GMOV)
    return MI.getOperand(3).getImm();
  if (MI.getOpcode() == LinxV5::PseudoV5SharedS2L)
    return MI.getOperand(5).getImm();
  if (MI.getOpcode() == LinxV5::PseudoTCOPY ||
      (MI.getOpcode() == LinxV5::PseudoTCOPYDesc ||
       MI.getOpcode() == LinxV5::PseudoPCOPYDesc)) {
    return MI.getOperand(1).getImm();
  } else if (MI.getOpcode() == LinxV5::PseudoTMOV_SizeI) {
    return MI.getOperand(8).getImm();
  } else if (MI.getOpcode() == LinxV5::PseudoTADD_Masked_SizeI) {
    return MI.getOperand(7).getImm();
  } else if (MI.getOpcode() == LinxV5::PseudoTSUB_Masked_SizeI) {
    return MI.getOperand(7).getImm();
  } else if (MI.getOpcode() == LinxV5::PseudoTBinary_SizeI) {
    return MI.getOperand(7).getImm();
  } else if ((MI.getOpcode() == LinxV5::PseudoTCMP_SizeI ||
              MI.getOpcode() == LinxV5::PseudoTCMP_Row_SizeI)) {
    return MI.getOperand(7).getImm();
  } else if ((MI.getOpcode() == LinxV5::PseudoTSEL_SizeI ||
              MI.getOpcode() == LinxV5::PseudoTSEL_Row_SizeI)) {
    return MI.getOperand(7).getImm();
  } else if (MI.getOpcode() == LinxV5::PseudoTSEL_GPR_SizeI) {
    return MI.getOperand(7).getImm();
  } else if ((MI.getOpcode() == LinxV5::PseudoTEXPANDS_SizeI ||
              MI.getOpcode() == LinxV5::PseudoTEXPANDS_Row_SizeI)) {
    return MI.getOperand(7).getImm();
  } else if (MI.getOpcode() == LinxV5::PseudoTLEA_SizeI) {
    return MI.getOperand(7).getImm();
  } else if ((MI.getOpcode() == LinxV5::PseudoTCI_EW_SizeI ||
              MI.getOpcode() == LinxV5::PseudoTCI_EW_Row_SizeI)) {
    return MI.getOperand(7).getImm();
  } else if (MI.getOpcode() == LinxV5::PseudoMGATHER_MASK_SizeI) {
    return MI.getOperand(7).getImm();
  } else if (MI.getOpcode() == LinxV5::PseudoMGATHER_GPR_Masked_SizeI) {
    return MI.getOperand(8).getImm();
  } else if (MI.getOpcode() == LinxV5::PseudoMSCATTER_MASK_SizeI) {
    return MI.getOperand(6).getImm();
  } else if (MI.getOpcode() == LinxV5::PseudoMSCATTER_GPR_Masked_SizeI) {
    return MI.getOperand(7).getImm();
  } else if (MI.getOpcode() == LinxV5::PseudoMGATHER_ADD_SizeI) {
    return MI.getOperand(7).getImm();
  } else if (MI.getOpcode() == LinxV5::PseudoMGATHER_ADD_Masked_SizeI) {
    return MI.getOperand(8).getImm();
  } else if (MI.getOpcode() == LinxV5::PseudoMSCATTER_ADD_SizeI) {
    return MI.getOperand(6).getImm();
  } else if (MI.isInlineAsm()) {
    LinxV5::SingleAsm SA = parseSingleAsm(&MI);
    for (int i = 0; i < SA.Defs.size(); ++i) {
      if (SA.Defs[i]->getReg() == Reg)
        return SA.Sizes[i];
    }
    report_fatal_error("Can not find tile definition in inline asm");
  } else {
    // FIXME: this is a magic num
    unsigned di = 0;
    for (; di < MI.getNumExplicitDefs(); ++di) {
      if (MI.getOperand(di).getReg() == Reg)
        break;
    }
    if (di == MI.getNumExplicitDefs())
      report_fatal_error("Can not find tile definition in machine instruction");
    unsigned Idx = MI.getNumExplicitDefs() + 7 + di;
    return MI.getOperand(Idx).getImm();
  }
}

bool LinxV5::isIsolateInstr(MachineInstr &MI) {
  uint64_t TSFlags = MI.getDesc().TSFlags;
  const LinxV5Subtarget &STI =
      MI.getParent()->getParent()->getSubtarget<LinxV5Subtarget>();
  return LinxV5II::isTileOp(TSFlags) || LinxV5II::isHeaderOnly(TSFlags) ||
         (MI.isInlineAsm() && !STI.isSIMT());
}

bool LinxV5::isHeaderIsolationInstr(MachineInstr &MI) {
  uint64_t TSFlags = MI.getDesc().TSFlags;
  switch (MI.getOpcode()) {
  case LinxV5::SSR_GET:
  case LinxV5::HL_SSR_GET:
  case LinxV5::SSR_SET:
  case LinxV5::HL_SSR_SET:
  case LinxV5::SYNC_CORE:
  case LinxV5::PseudoV5SharedL2S:
  case LinxV5::PseudoV5SharedS2L:
    return true;
  default:
    break;
  }
  return isIsolateInstr(MI) ||
         LinxV5II::getPEMask(TSFlags) == LinxV5II::PET_SYS;
}

bool LinxV5::isRAInstrOfInlineASMBlock(MachineInstr &MI) {
  switch (MI.getOpcode()) {
  case TargetOpcode::COPY:
  case LinxV5::LDI:
  case LinxV5::SDI:
  case LinxV5::ADDI:
  case LinxV5::SUBI:
  case LinxV5::ORI:
  case LinxV5::XORI:
  case LinxV5::LUI:
    return true;
  default:
    return false;
  }
}

bool LinxV5::isPhysScratchRegAvailable(MachineBasicBlock &MBB,
                                       MachineBasicBlock::iterator At,
                                       Register Reg) {
  for (auto &MI : make_range(At, MBB.end())) {
    // meet use first, busy if not undef.
    if (auto *MO = MI.findRegisterUseOperand(Reg)) {
      if (MO->isUndef())
        continue;
      return false;
    }

    // meet def first, idle.
    if (MI.findRegisterDefOperand(Reg))
      return true;
  }
  // didn't meet any use or def, idle.
  return true;
}

unsigned LinxV5::getSizeFromSIMTType(unsigned DstTypeEnum) {
  switch (DstTypeEnum & 3) {
  case 0:
    return SIMTRegSize::SIMT_REG_SIZE_D; // D type
  case 1:
    return SIMTRegSize::SIMT_REG_SIZE_W; // W type
  case 2:
    return SIMTRegSize::SIMT_REG_SIZE_H; // H type
  case 3:
    return SIMTRegSize::SIMT_REG_SIZE_B; // B type
  default:
    report_fatal_error("unexpected SIMT Reg Type!");
  }
}

unsigned LinxV5::getSIMTDstTypeFromBits(unsigned Bits) {
  switch (Bits) {
  case 64:
    return LinxV5Op::SIMT_INT_DST_REG_TYPE_D; // D type
  case 32:
    return LinxV5Op::SIMT_INT_DST_REG_TYPE_W; // W type
  case 16:
    return LinxV5Op::SIMT_INT_DST_REG_TYPE_H; // H type
  case 8:
    return LinxV5Op::SIMT_INT_DST_REG_TYPE_B; // B type
  default:
    report_fatal_error("unexpected reg bits!");
  }
}

unsigned LinxV5::getSIMTDstTypeFromSize(unsigned RegSize) {
  switch (RegSize) {
  case SIMTRegSize::SIMT_REG_SIZE_D:
    return LinxV5Op::SIMT_INT_DST_REG_TYPE_D; // D type
  case SIMTRegSize::SIMT_REG_SIZE_W:
    return LinxV5Op::SIMT_INT_DST_REG_TYPE_W; // W type
  case SIMTRegSize::SIMT_REG_SIZE_H:
    return LinxV5Op::SIMT_INT_DST_REG_TYPE_H; // H type
  case SIMTRegSize::SIMT_REG_SIZE_B:
    return LinxV5Op::SIMT_INT_DST_REG_TYPE_B; // B type
  default:
    report_fatal_error("unexpected reg size!");
  }
}

unsigned LinxV5::getSIMTSrcTypeFromSize(unsigned RegSize) {
  switch (RegSize) {
  case SIMTRegSize::SIMT_REG_SIZE_D:
    return LinxV5Op::SIMT_INT_SRC_REG_TYPE_UD; // D type
  case SIMTRegSize::SIMT_REG_SIZE_W:
    return LinxV5Op::SIMT_INT_SRC_REG_TYPE_UW; // W type
  case SIMTRegSize::SIMT_REG_SIZE_H:
    return LinxV5Op::SIMT_INT_SRC_REG_TYPE_UH; // H type
  case SIMTRegSize::SIMT_REG_SIZE_B:
    return LinxV5Op::SIMT_INT_SRC_REG_TYPE_UB; // B type
  default:
    report_fatal_error("unexpected reg size!");
  }
}

unsigned LinxV5::getUseRegSizeAtSingleBlock(MachineBasicBlock &MBB,
                                            MachineBasicBlock::iterator MBBI,
                                            MCRegister Reg, bool &FindDef) {
  for (MachineInstr &MI : make_range(MBBI, MBB.end())) {
    if (MI.readsRegister(Reg)) {
      if (MI.getOpcode() == TargetOpcode::COPY) {
        Register DstReg = MI.getOperand(0).getReg();
        return LinxV5::getUseRegSize(MBB, MI.getIterator(), DstReg);
      }
      int UseIdx = MI.findRegisterUseOperandIdx(Reg);
      if (!MI.getOperand(UseIdx + 1).isImm())
        return SIMTRegSize::SIMT_REG_SIZE_W;
      unsigned UseRegTypeEnum = MI.getOperand(UseIdx + 1).getImm();
      return LinxV5::getSizeFromSIMTType(UseRegTypeEnum);
    }
    if (MI.definesRegister(Reg)) {
      FindDef = true;
      return 0;
    }
  }
  return 0;
}

// Return 0 if no UseReg found (redefined before use)
unsigned LinxV5::getUseRegSize(MachineBasicBlock &MBB,
                               MachineBasicBlock::iterator MBBI,
                               MCRegister Reg) {
  bool FindDef = false;
  unsigned RegSize =
      getUseRegSizeAtSingleBlock(MBB, std::next(MBBI), Reg, FindDef);
  if (FindDef)
    return 0;

  if (RegSize)
    return RegSize;

  std::queue<MachineBasicBlock *> Queue;
  SmallDenseSet<MachineBasicBlock *> Candidates; // for loop
  Candidates.insert(&MBB);
  for (MachineBasicBlock *Succ : MBB.successors()) {
    if (!Candidates.count(Succ) || Succ == &MBB) {
      Queue.push(Succ);
      Candidates.insert(Succ);
    }
  }

  while (!Queue.empty()) {
    MachineBasicBlock *Top = Queue.front();
    Queue.pop();
    FindDef = false;
    RegSize = getUseRegSizeAtSingleBlock(*Top, Top->begin(), Reg, FindDef);
    if (RegSize)
      return RegSize;
    if (FindDef)
      continue;
    for (MachineBasicBlock *Succ : Top->successors()) {
      if (!Candidates.count(Succ)) {
        Queue.push(Succ);
        Candidates.insert(Succ);
      }
    }
  }

  return 0;
}

static unsigned getTileRegSizeImpl(MachineBasicBlock &MBB,
                                   MachineBasicBlock::iterator MBBI,
                                   MCRegister Reg, bool isSpill);

static unsigned getTileRegSizeAtSingleBlock(MachineBasicBlock &MBB,
                                            MachineBasicBlock::iterator MBBI,
                                            MCRegister Reg, bool isSpill) {
  for (MachineInstr &MI : reverse(make_range(MBB.begin(), MBBI))) {
    for (int i = 0; i < MI.getNumOperands(); ++i) {
      auto &MO = MI.getOperand(i);
      if (!MO.isReg() || !MO.isDef())
        continue;
      if (MO.getReg() != Reg)
        continue;
      if (MI.getOpcode() == TargetOpcode::COPY) {
        Register SrcReg = MI.getOperand(1).getReg();
        return getTileRegSizeImpl(MBB, MI.getIterator(), SrcReg, isSpill);
      }
      if (MI.getOpcode() == LinxV5::PseudoTReload && isSpill)
        return 0;
      if (MI.getOpcode() == LinxV5::IMPLICIT_DEF)
        return 0;
      unsigned RegSizeMask = LinxV5::getTileOpRegSize(MI, Reg);
      return RegSizeMask + 1;
    }
  }
  return 0;
}

static unsigned getTileRegSizeImpl(MachineBasicBlock &MBB,
                                   MachineBasicBlock::iterator MBBI,
                                   MCRegister Reg, bool isSpill) {
  unsigned RegSize =
      getTileRegSizeAtSingleBlock(MBB, std::next(MBBI), Reg, isSpill);
  if (RegSize)
    return RegSize;

  std::queue<MachineBasicBlock *> Queue;
  SmallDenseSet<MachineBasicBlock *> Candidates; // for loop
  Candidates.insert(&MBB);
  for (MachineBasicBlock *Pred : MBB.predecessors()) {
    if (!Candidates.count(Pred)) {
      Queue.push(Pred);
      Candidates.insert(Pred);
    }
  }

  while (!Queue.empty()) {
    MachineBasicBlock *Top = Queue.front();
    Queue.pop();
    RegSize = getTileRegSizeAtSingleBlock(*Top, Top->end(), Reg, isSpill);
    if (RegSize)
      return RegSize;
    for (MachineBasicBlock *Pred : Top->predecessors()) {
      if (!Candidates.count(Pred)) {
        Queue.push(Pred);
        Candidates.insert(Pred);
      }
    }
  }
  // No error is reported here, and `getTileRegSize` returns -1(0 - 1) to allow
  // the frame index correction to be determined.
  if (isSpill)
    return 0;

  report_fatal_error("Can not find Copy Use at SIMT Mode!");
}

unsigned LinxV5::getTileRegSize(MachineBasicBlock &MBB,
                                MachineBasicBlock::iterator MBBI,
                                MCRegister Reg, bool isSpill) {
  return getTileRegSizeImpl(MBB, MBBI, Reg, isSpill) - 1;
}

unsigned LinxV5::getTileDataTypeBits(unsigned DataType) {
  using namespace LinxV5Op;
  switch (DataType) {
  case DataType::FP64:
  case DataType::S64:
  case DataType::U64:
    return 64;
  case DataType::FP32:
  case DataType::TF32:
  case DataType::HF32:
  case DataType::S32:
  case DataType::U32:
    return 32;
  case DataType::FP16:
  case DataType::BF16:
  case DataType::S16:
  case DataType::U16:
    return 16;
  case DataType::HiF8:
  case DataType::e4m3:
  case DataType::e5m2:
  case DataType::e3m2:
  case DataType::e2m3:
  case DataType::e8m0:
  case DataType::e6m2:
  case DataType::rcpe6m2:
  case DataType::S8:
  case DataType::U8:
    return 8;
  case DataType::e2m1x2:
  case DataType::e1m2x2:
  case DataType::HiF4x2:
  case DataType::S4x2:
  case DataType::U4x2:
    return 4;
  default:
    return 0;
  }
}

static Optional<unsigned> getInlineAsmOperandImmediate(MachineInstr &MI,
                                                       StringRef Text,
                                                       size_t Before) {
  size_t Start = Text.take_front(std::min(Before + 1, Text.size())).rfind("${");
  if (Start == StringRef::npos)
    return None;
  size_t Digit = Start + 2;
  size_t End = Digit;
  while (End < Text.size() && isDigit(Text[End]))
    ++End;
  unsigned Index = 0;
  if (End == Digit || Text.slice(Digit, End).getAsInteger(10, Index))
    return None;
  MachineOperand *MO = getAsmOperand(&MI, Index);
  if (!MO || !MO->isImm())
    return None;
  return static_cast<unsigned>(MO->getImm());
}

struct InlineAsmDimension {
  Register Reg = LinxV5::R0;
  int64_t Imm = 1;
};

// Match the assembler's case-insensitive LB tokens and optional whitespace
// after the arrow. Keep slices into the original template so operand-reference
// offsets (including ${N:modifier}) remain valid.
static size_t findInlineAsmDimension(StringRef Text, unsigned Dimension) {
  std::string Name = (Twine("lb") + Twine(Dimension)).str();
  size_t Pos = 0;
  while ((Pos = Text.find("->", Pos)) != StringRef::npos) {
    StringRef Token = Text.drop_front(Pos + 2).ltrim();
    if (Token.take_front(Name.size()).equals_insensitive(Name) &&
        (Token.size() == Name.size() ||
         (!isAlnum(Token[Name.size()]) && Token[Name.size()] != '_')))
      return Pos;
    Pos += 2;
  }
  return StringRef::npos;
}

static Optional<InlineAsmDimension>
getInlineAsmDimensionOperand(MachineInstr &MI, StringRef Text,
                             unsigned Dimension) {
  size_t End = findInlineAsmDimension(Text, Dimension);
  if (End == StringRef::npos)
    return InlineAsmDimension{}; // Only truly omitted dimensions default to one.
  std::string Lower = Text.take_front(End).lower();
  size_t Start = StringRef(Lower).rfind("b.dim");
  if (Start == StringRef::npos ||
      (Start && (isAlnum(Text[Start - 1]) || Text[Start - 1] == '_')))
    return None;
  StringRef Line = Text.slice(Start + strlen("B.DIM"), End).trim();
  auto Fields = Line.split(',');
  StringRef Base = Fields.first.trim();
  StringRef Offset = Fields.second.rtrim(" \t,").ltrim();
  int64_t Imm = 0;
  if (Offset.startswith("${")) {
    size_t Marker = Offset.find(':');
    if (Marker == StringRef::npos)
      return None;
    Optional<unsigned> Value = getInlineAsmOperandImmediate(
        MI, Text, Offset.data() - Text.data() + Marker);
    if (!Value)
      return None;
    Imm = *Value;
  } else if (Offset.getAsInteger(10, Imm)) {
    return None;
  }
  if (Base.equals_insensitive("zero"))
    return InlineAsmDimension{LinxV5::R0, Imm};

  MachineOperand *MO = nullptr;
  const char *After = parseAsmOperand(&MI, Base.data(), MO);
  if (!After || After != Base.end() || !MO || !MO->isReg() || MO->isUndef())
    return None;
  return InlineAsmDimension{MO->getReg(), Imm};
}

static Optional<unsigned> getStaticTileDimensionRegister(
    MachineBasicBlock &MBB, MachineBasicBlock::iterator Before, Register Reg) {
  LinxV5::TileDimensionValueAnalysis Values(*MBB.getParent());
  auto Value = Values.resolve(MBB, Before, Reg);
  return Value ? Value->Constant : None;
}

static Optional<unsigned> getInlineAsmDimension(MachineInstr &MI,
                                                StringRef Text,
                                                unsigned Dimension) {
  auto Binding = getInlineAsmDimensionOperand(MI, Text, Dimension);
  if (!Binding)
    return None;
  auto Base = getStaticTileDimensionRegister(*MI.getParent(), MI.getIterator(),
                                             Binding->Reg);
  if (!Base)
    return None;
  int64_t Value = *Base + Binding->Imm;
  if (Value < 0 || static_cast<uint64_t>(Value) > UINT32_MAX)
    return None;
  return static_cast<unsigned>(Value);
}

using DimensionValue = LinxV5::TileDimensionValue;

static Optional<DimensionValue> resolveDimensionValue(
    MachineBasicBlock &MBB, MachineBasicBlock::iterator Before, Register Reg) {
  LinxV5::TileDimensionValueAnalysis Values(*MBB.getParent());
  auto Value = Values.resolve(MBB, Before, Reg);
  if (!Value || Value->Constant)
    return None;
  return *Value;
}

static bool getDynamicInlineAsmDimension(MachineInstr &MI, StringRef Text,
                                         unsigned Dimension, Register &Reg,
                                         const MachineInstr *&Definition,
                                         const MachineBasicBlock *&Merge) {
  auto Binding = getInlineAsmDimensionOperand(MI, Text, Dimension);
  if (!Binding || Binding->Reg == LinxV5::R0 || Binding->Imm != 0)
    return false;
  auto Value = resolveDimensionValue(*MI.getParent(), MI.getIterator(),
                                     Binding->Reg);
  if (!Value)
    return false;
  Reg = Value->Reg;
  Definition = Value->Definition;
  Merge = Value->Merge;
  return true;
}

static Register getPublishedDimension(MachineInstr &MI, unsigned Dimension) {
  if (MI.getOpcode() == LinxV5::PseudoTCOPYDesc ||
      MI.getOpcode() == LinxV5::PseudoPCOPYDesc) {
    if (MI.getNumExplicitOperands() <= 3 + Dimension)
      return Register();
    const MachineOperand &MO = MI.getOperand(3 + Dimension);
    return MO.isReg() && !MO.isUndef() ? MO.getReg() : Register();
  }
  if (!MI.isInlineAsm())
    return Register();
  StringRef Text = MI.getOperand(InlineAsm::MIOp_AsmString).getSymbolName();
  // An omitted LB2 defaults to ValidCol for dynamic row-major geometry.
  if (Dimension == 2 && findInlineAsmDimension(Text, 2) == StringRef::npos)
    Dimension = 0;
  auto Binding = getInlineAsmDimensionOperand(MI, Text, Dimension);
  return Binding && Binding->Imm == 0 ? Binding->Reg : Register();
}

// A late queue COPY introduces scalar uses after register allocation. Resolve
// the logical shape value first, then find a location that still contains it.
// Recovery is opt-in for the queue pass; ordinary physical COPY lowering keeps
// rejecting clobbered dimensions unless a current register can prove the value.
static Optional<Register>
prepareCopyDimension(MachineInstr &Copy, unsigned Dimension,
                     Register IdentityReg,
                     const MachineInstr *LocalQueuePublication,
                     function_ref<bool(const MachineInstr &)> IsQueueCopy) {
  MachineBasicBlock &MBB = *Copy.getParent();
  MachineFunction &MF = *MBB.getParent();
  MachineBasicBlock::iterator Before = Copy.getIterator();
  const auto &ST = MF.getSubtarget<LinxV5Subtarget>();
  const auto &TRI = *ST.getRegisterInfo();
  const auto &TII = *ST.getInstrInfo();
  auto HasValue = [&](Register R, Optional<int> Spill = None) {
    return LinxV5::proveTileCopyDimension(
        Copy, Copy.getOperand(2).getReg(), R, Spill,
        [&](MachineInstr &MI) { return getPublishedDimension(MI, Dimension); },
        LocalQueuePublication, IsQueueCopy);
  };
  Register Available;
  if (HasValue(IdentityReg))
    Available = IdentityReg;
  if (!Available)
    for (MCPhysReg R : LinxV5::GRRegClass)
      if (R != IdentityReg && R != LinxV5::R0 && R != LinxV5::R1 &&
          HasValue(R)) {
        Available = R;
        break;
      }
  if (Available) {
    // The proof above covers reaching definitions. Keep liveness consistent
    // with the extra use as well, including paths crossing basic blocks.
    using Position =
        std::pair<MachineBasicBlock *, MachineBasicBlock::iterator>;
    SmallVector<Position, 8> Work{{&MBB, Before}};
    SmallPtrSet<MachineBasicBlock *, 16> VisitedEnds;
    while (!Work.empty()) {
      Position Pos = Work.pop_back_val();
      MachineBasicBlock *B = Pos.first;
      auto End = Pos.second;
      bool FoundDef = false;
      for (MachineInstr &MI : reverse(make_range(B->begin(), End))) {
        for (MachineOperand &MO : MI.operands())
          if (MO.isReg() && MO.isUse() && MO.getReg() &&
              TRI.regsOverlap(MO.getReg(), Available))
            MO.setIsKill(false);
        if (MI.modifiesRegister(Available, &TRI)) {
          for (MachineOperand &MO : MI.operands())
            if (MO.isReg() && MO.isDef() && MO.getReg() &&
                TRI.regsOverlap(MO.getReg(), Available))
              MO.setIsDead(false);
          FoundDef = true;
          break;
        }
      }
      if (!FoundDef) {
        if (!B->isLiveIn(Available))
          B->addLiveIn(Available);
        for (MachineBasicBlock *Pred : B->predecessors())
          if (VisitedEnds.insert(Pred).second)
            Work.emplace_back(Pred, Pred->end());
      }
    }
    return Available;
  }
  if (!IsQueueCopy || ST.isSIMT())
    return None;

  // Search only existing, private spill slots whose reaching contents agree
  // on every path. Frame indices alone are not value identities.
  auto &MFI = MF.getFrameInfo();
  Optional<int> Spill;
  for (int FI = MFI.getObjectIndexBegin(), E = MFI.getObjectIndexEnd(); FI != E;
       ++FI) {
    if (MFI.isDeadObjectIndex(FI) || !MFI.isSpillSlotObjectIndex(FI) ||
        MFI.isAliasedObjectIndex(FI) || MFI.getObjectSize(FI) != 8)
      continue;
    if (HasValue(Register(), FI)) {
      Spill = FI;
      break;
    }
  }
  if (!Spill)
    return None;

  LivePhysRegs Live(TRI);
  Live.addLiveOuts(MBB);
  for (MachineInstr &MI : reverse(make_range(Before, MBB.end())))
    Live.stepBackward(MI);
  // Earlier dimensions have already been appended to the partially built COPY.
  // They must not be selected as scratch for a subsequent dimension reload.
  for (const MachineOperand &MO : Copy.operands())
    if (MO.isReg() && MO.isUse() && MO.getReg().isPhysical())
      Live.addReg(MO.getReg());
  BitVector Allocatable = TRI.getAllocatableSet(MF, &LinxV5::GRRegClass);
  Register Scratch;
  const uint32_t *Preserved =
      TRI.getCallPreservedMask(MF, MF.getFunction().getCallingConv());
  for (MCPhysReg R : LinxV5::GRRegClass) {
    // Never introduce a new callee-saved clobber after prologue insertion.
    if (Allocatable.test(R) &&
        (!Preserved || MachineOperand::clobbersPhysReg(Preserved, R)) &&
        Live.available(MF.getRegInfo(), R)) {
      Scratch = R;
      break;
    }
  }
  if (!Scratch)
    return None;
  Register Base;
  int64_t Offset = ST.getFrameLowering()
                       ->getFrameIndexReference(MF, *Spill, Base)
                       .getFixed();
  auto *MMO = MF.getMachineMemOperand(
      MachinePointerInfo::getFixedStack(MF, *Spill), MachineMemOperand::MOLoad,
      8, MFI.getObjectAlign(*Spill));
  // This pass runs after PEI. Emit final physical instructions, without new
  // frame objects, virtual registers or frame-index operands.
  if (Offset % 8 == 0 && isInt<12>(Offset / 8)) {
    BuildMI(MBB, Before, Copy.getDebugLoc(), TII.get(LinxV5::LDI), Scratch)
        .addReg(Base)
        .addImm(Offset / 8)
        .addMemOperand(MMO);
  } else {
    TII.movImm(MBB, Before, Copy.getDebugLoc(), Scratch, Offset);
    BuildMI(MBB, Before, Copy.getDebugLoc(), TII.get(LinxV5::LD), Scratch)
        .addReg(Base)
        .addReg(Scratch, RegState::Kill)
        .addImm(0)
        .addMemOperand(MMO);
  }
  if (!HasValue(Scratch))
    report_fatal_error("recovered Local tile COPY dimension changed value");
  return Scratch;
}

void LinxV5::addTileCopyDimensions(
    MachineInstrBuilder &Copy, const TileDescriptor &Descriptor,
    const MachineInstr *LocalQueuePublication,
    function_ref<bool(const MachineInstr &)> IsQueueCopy) {
  auto AddDimension = [&](unsigned Dimension, unsigned Immediate,
                          Register Reg) {
    if (!Reg) {
      Copy.addImm(Immediate);
      return;
    }
    auto Prepared = prepareCopyDimension(*Copy, Dimension, Reg,
                                         LocalQueuePublication, IsQueueCopy);
    if (!Prepared)
      report_fatal_error("Local tile COPY dimension value is no longer available");
    Copy.addReg(*Prepared);
  };
  AddDimension(0, Descriptor.ValidCol, Descriptor.ValidColReg);
  AddDimension(1, Descriptor.ValidRow, Descriptor.ValidRowReg);
  AddDimension(2, Descriptor.PhysicalCol, Descriptor.PhysicalColReg);
}

unsigned LinxV5::getTileCopyPEMask(const MachineInstr &MI) {
  return MI.getOpcode() == LinxV5::PseudoTCOPYDesc &&
                 MI.getNumExplicitOperands() > 8
             ? MI.getOperand(8).getImm()
             : 0b1111;
}

static bool hasInlineAsmDimension(StringRef Text, unsigned Dimension) {
  return findInlineAsmDimension(Text, Dimension) != StringRef::npos;
}

static Optional<unsigned> getInlineAsmDataType(MachineInstr &MI,
                                               StringRef Text);

static Optional<unsigned>
getInlineAsmLayout(MachineInstr &MI, StringRef Text,
                   bool AllowConversionResultType = false) {
  struct ConditionalLayout {
    const char *Needle;
    unsigned Result;
  } Cases[] = {{"== 29", LinxV5Op::ArgFormat::CUBE_M32},
               {"== 31", LinxV5Op::ArgFormat::CUBE_M16},
               {"== 21", LinxV5Op::ArgFormat::CUBE_M32},
               {"== 22", LinxV5Op::ArgFormat::CUBE_M16}};
  bool HasConditionalLayout = false;
  Optional<unsigned> ConditionalActual;
  for (const ConditionalLayout &Case : Cases) {
    size_t Pos = Text.find(Case.Needle);
    if (Pos == StringRef::npos)
      continue;
    HasConditionalLayout = true;
    Optional<unsigned> Actual = getInlineAsmOperandImmediate(MI, Text, Pos);
    if (!Actual)
      return None;
    if (ConditionalActual && *ConditionalActual != *Actual)
      return None;
    ConditionalActual = *Actual;
    unsigned Expected = 0;
    StringRef(Case.Needle).drop_front(3).getAsInteger(10, Expected);
    if (Actual && *Actual == Expected)
      return Case.Result;
  }
  if (HasConditionalLayout && ConditionalActual &&
      *ConditionalActual == LinxV5Op::ArgFormat::ND2M16 &&
      Text.contains("B.DATR ND2M16"))
    return LinxV5Op::ArgFormat::CUBE_M16;
  if (HasConditionalLayout && ConditionalActual &&
      *ConditionalActual == LinxV5Op::ArgFormat::ND2N8 &&
      Text.contains("B.DATR ND2N8"))
    return LinxV5Op::ArgFormat::ND2N8;
  // Do not select text from an inactive conditional branch.  The complete
  // layout must be statically resolved before a typed COPY can be emitted.
  if (HasConditionalLayout)
    return LinxV5Op::ArgFormat::NORM;
  if (Text.contains("B.DATR CUBE_M32") || Text.contains("B.DATR ND2M32"))
    return LinxV5Op::ArgFormat::CUBE_M32;
  if (Text.contains("B.DATR CUBE_M16") || Text.contains("B.DATR ND2M16"))
    return LinxV5Op::ArgFormat::CUBE_M16;
  if (Text.contains("B.DATR NORM"))
    return LinxV5Op::ArgFormat::NORM;
  if (!Text.contains("B.DATR"))
    return LinxV5Op::ArgFormat::NORM;

  bool DefaultLayout = true;
  SmallVector<StringRef, 8> AttributeLines;
  Text.split(AttributeLines, '\n');
  for (StringRef Line : AttributeLines) {
    Line = Line.trim();
    if (!Line.consume_front("B.DATR"))
      continue;
    SmallVector<StringRef, 4> Fields;
    Line.trim().split(Fields, ',');
    StringRef Pad = Fields.front().trim();
    if (Pad != "Zero" && Pad != "Max" && Pad != "Min" && Pad != "Null") {
      DefaultLayout = false;
      break;
    }
    if (Fields.size() != 1 && Fields.size() != 2 && Fields.size() != 4) {
      DefaultLayout = false;
      break;
    }
    if (Fields.size() >= 2) {
      StringRef Mode = Fields[1].trim();
      if (Mode != "EQ" && Mode != "NE" && Mode != "LT" && Mode != "LE" &&
          Mode != "GT" && Mode != "GE") {
        DefaultLayout = false;
        break;
      }
    }
    if (Fields.size() == 4 &&
        (Fields[2].trim() != "RNONE" || Fields[3].trim() != "sat")) {
      DefaultLayout = false;
      break;
    }
  }
  if (DefaultLayout)
    return LinxV5Op::ArgFormat::NORM;

  // Conversions may spell only dtype and rounding in B.DATR.
  // Every possible attribute line then has the architectural default NORM
  // layout. Require exact two-field spellings; TCVT result typing and source
  // dtype are checked separately against the reaching producer.
  size_t BStart = Text.find("BSTART.");
  if (BStart == StringRef::npos)
    return None;
  StringRef Header = Text.drop_front(BStart).split('\n').first;
  Optional<unsigned> HeaderType = getInlineAsmDataType(MI, Header);
  if (!HeaderType || *HeaderType == LinxV5Op::DataType::EMPTY_DataType)
    return None;
  bool IsConvert = AllowConversionResultType &&
                   (Header.startswith("BSTART.TEPL 27,") ||
                    Header.startswith("BSTART.TEPL TCVT,"));
  SmallVector<StringRef, 8> Lines;
  Text.split(Lines, '\n');
  bool SawAttribute = false;
  for (StringRef Line : Lines) {
    Line = Line.trim();
    if (!Line.consume_front("B.DATR"))
      continue;
    Line = Line.trim();
    auto Fields = Line.split(',');
    StringRef Type = Fields.first.trim();
    std::string UpperRounding = Fields.second.trim().upper();
    StringRef Rounding = UpperRounding;
    if (Rounding != "RNONE" && Rounding != "RNE" && Rounding != "RTZ" &&
         Rounding != "RTM" && Rounding != "RTP" && Rounding != "RNA" &&
         Rounding != "RTO" && Rounding != "RHB")
      return None;
    Optional<unsigned> ResultType = getInlineAsmDataType(
        MI, (Twine("BSTART.TEPL TCVT, ") + Type).str());
    if (!ResultType ||
        *ResultType == LinxV5Op::DataType::EMPTY_DataType ||
        (!IsConvert && *ResultType != *HeaderType))
      return None;
    SawAttribute = true;
  }
  return SawAttribute ? Optional<unsigned>(LinxV5Op::ArgFormat::NORM) : None;
}

static Optional<unsigned> getInlineAsmDataType(MachineInstr &MI,
                                               StringRef Text) {
  // Read the header's type field, never a later attribute's :D operand.
  // TileOP also binds dtype immediates with the ordinary :c modifier.
  size_t BStart = Text.find("BSTART.");
  if (BStart == StringRef::npos)
    return None;
  StringRef Header = Text.drop_front(BStart).split('\n').first;
  size_t Comma = Header.find(',');
  StringRef Token;
  if (Header.startswith("BSTART.TEPL ") ||
      Header.startswith("BSTART.TLSU ") ||
      Header.startswith("BSTART.SFU ") ||
      Header.startswith("BSTART.CUBE ")) {
    if (Comma == StringRef::npos)
      return None;
    Token = Header.drop_front(Comma + 1).trim();
  } else {
    size_t Space = Header.find_first_of(" \t");
    if (Space == StringRef::npos)
      return None;
    Token = Header.drop_front(Space + 1).trim();
  }
  Token = Token.split(',').first.trim();
  if (Token.startswith("${")) {
    StringRef Index = Token;
    Index.consume_front("${");
    if (!Index.consume_back(":D}") && !Index.consume_back(":c}"))
      return None;
    unsigned Number;
    if (Index.getAsInteger(10, Number))
      return None;
    MachineOperand *Operand = getAsmOperand(&MI, Number);
    if (!Operand || !Operand->isImm() || Operand->getImm() < 0 ||
        Operand->getImm() > LinxV5Op::DataType::EMPTY_DataType)
      return None;
    return static_cast<unsigned>(Operand->getImm());
  }
  Token = Token.take_while(
      [](char C) { return isAlnum(C) || C == '_'; });
  if (Token.empty())
    return None;

  unsigned Numeric = 0;
  if (!Token.getAsInteger(10, Numeric))
    return Numeric <= LinxV5Op::DataType::EMPTY_DataType
               ? Optional<unsigned>(Numeric)
               : None;

  return StringSwitch<Optional<unsigned>>(Token.upper())
      .Case("FP64", LinxV5Op::DataType::FP64)
      .Case("FP32", LinxV5Op::DataType::FP32)
      .Case("TF32", LinxV5Op::DataType::TF32)
      .Case("HF32", LinxV5Op::DataType::HF32)
      .Case("FP16", LinxV5Op::DataType::FP16)
      .Case("BF16", LinxV5Op::DataType::BF16)
      .Case("HIF8", LinxV5Op::DataType::HiF8)
      .Case("E4M3", LinxV5Op::DataType::e4m3)
      .Case("E5M2", LinxV5Op::DataType::e5m2)
      .Case("E3M2", LinxV5Op::DataType::e3m2)
      .Case("E2M3", LinxV5Op::DataType::e2m3)
      .Case("E2M1X2", LinxV5Op::DataType::e2m1x2)
      .Case("E1M2X2", LinxV5Op::DataType::e1m2x2)
      .Case("E8M0", LinxV5Op::DataType::e8m0)
      .Case("HIF4X2", LinxV5Op::DataType::HiF4x2)
      .Case("E6M2", LinxV5Op::DataType::e6m2)
      .Case("RCPE6M2", LinxV5Op::DataType::rcpe6m2)
      .Case("S64", LinxV5Op::DataType::S64)
      .Case("S32", LinxV5Op::DataType::S32)
      .Case("S16", LinxV5Op::DataType::S16)
      .Case("S8", LinxV5Op::DataType::S8)
      .Case("S4X2", LinxV5Op::DataType::S4x2)
      .Case("U64", LinxV5Op::DataType::U64)
      .Case("U32", LinxV5Op::DataType::U32)
      .Case("U16", LinxV5Op::DataType::U16)
      .Case("U8", LinxV5Op::DataType::U8)
      .Case("U4X2", LinxV5Op::DataType::U4x2)
      .Case("DTYPE_NONE", LinxV5Op::DataType::EMPTY_DataType)
      .Default(None);
}

[[noreturn]] void LinxV5::reportTileDescriptorError(MachineBasicBlock &MBB,
                                                    const Twine &Message) {
  Function &F = MBB.getParent()->getFunction();
  F.getContext().diagnose(
      DiagnosticInfoUnsupported(F, Message, DebugLoc(), DS_Error));
  report_fatal_error("Local tile descriptor lowering failed",
                     /*gen_crash_diag=*/false);
}

static LinxV5::TileDescriptor
checkedTileDescriptor(LinxV5::TileDescriptor Descriptor,
                      MachineInstr *Producer = nullptr) {
  auto Reject = [&](const Twine &Message) -> void {
    if (Producer)
      LinxV5::reportTileDescriptorError(*Producer->getParent(), Message);
    report_fatal_error(Message);
  };
  if (Descriptor.HasRuntimeDimensions) {
    if (Descriptor.PackedPredicate ||
        !LinxV5::getTileDataTypeBits(Descriptor.DataType) ||
        Descriptor.SizeCode == 0 || Descriptor.SizeCode > 12 ||
        !Descriptor.RuntimeDimensionProducer)
      Reject("invalid runtime Local tile COPY descriptor");
    return Descriptor;
  }
  unsigned TypeBits = LinxV5::getTileDataTypeBits(Descriptor.DataType);
  if (!TypeBits || (!Descriptor.ValidRow && !Descriptor.ValidRowReg) ||
      (!Descriptor.ValidCol && !Descriptor.ValidColReg) ||
      (!Descriptor.PhysicalCol && !Descriptor.PhysicalColReg) ||
      Descriptor.SizeCode == 0 || Descriptor.SizeCode > 12)
    Reject(Twine("invalid Local tile descriptor for typed COPY: rows=") +
           Twine(Descriptor.ValidRow) +
           (Descriptor.ValidRowReg ? "(dynamic)" : "") + ", cols=" +
           Twine(Descriptor.ValidCol) +
           (Descriptor.ValidColReg ? "(dynamic)" : "") + ", physicalCols=" +
           Twine(Descriptor.PhysicalCol) +
           (Descriptor.PhysicalColReg ? "(dynamic)" : "") + ", dtype=" +
           Twine(Descriptor.DataType) + ", layout=" +
           Twine(Descriptor.Layout) + ", size=" +
           Twine(Descriptor.SizeCode));

  uint64_t CapacityBits =
      (uint64_t{1} << (Descriptor.SizeCode + 6)) * 8;
  if (Descriptor.Layout == LinxV5Op::ArgFormat::ND2N8) {
    // N8 storage is the valid rectangle rounded to K x 8 CELLs, not a
    // capacity-derived row-major rectangle. In particular, its physical
    // row stride need not divide the power-of-two allocation capacity.
    if (Descriptor.ValidRowReg || Descriptor.ValidColReg ||
        Descriptor.PhysicalColReg)
      Reject("dynamic N8 Local tile COPY descriptor is unsupported");
    uint64_t StorageRows =
        alignTo(uint64_t(Descriptor.ValidRow), 128 / TypeBits);
    uint64_t StorageCols = alignTo(uint64_t(Descriptor.ValidCol), 8);
    if ((TypeBits == 64 && Descriptor.DataType != LinxV5Op::DataType::U64) ||
        StorageRows > 65535 || StorageCols > 65535 ||
        StorageRows * StorageCols * TypeBits > CapacityBits)
      Reject("N8 descriptor geometry does not fit capacity");
    Descriptor.PhysicalCol = StorageCols;
    return Descriptor;
  }
  if (Descriptor.Layout == LinxV5Op::ArgFormat::CUBE_M16 ||
      Descriptor.Layout == LinxV5Op::ArgFormat::CUBE_M32) {
    unsigned Rows = Descriptor.Layout == LinxV5Op::ArgFormat::CUBE_M16
                        ? 16 : 32;
    if (Descriptor.Core4Placement) {
      if (!Descriptor.PEMask || Descriptor.ValidRow > Rows * 4)
        Reject("Core4 CUBE descriptor exceeds four row bands");
      unsigned StorageRows =
          alignTo(std::max(Descriptor.ValidRow, 1u), Rows);
      if (CapacityBits % (uint64_t(StorageRows) * TypeBits))
        Reject(
            Twine("Core4 CUBE descriptor capacity cannot be divided into row bands: rows=") +
            Twine(Descriptor.ValidRow) +
            ", dtype=" + Twine(Descriptor.DataType) +
            ", size=" + Twine(Descriptor.SizeCode) +
            ", peMask=" + Twine(Descriptor.PEMask));
      Descriptor.PhysicalCol =
          CapacityBits / (uint64_t(StorageRows) * TypeBits);
      if (Descriptor.ValidCol > Descriptor.PhysicalCol)
        Reject(
            Twine("Core4 CUBE descriptor valid columns exceed capacity: rows=") +
            Twine(Descriptor.ValidRow) +
            ", cols=" + Twine(Descriptor.ValidCol) +
            ", physical-cols=" + Twine(Descriptor.PhysicalCol) +
            ", dtype=" + Twine(Descriptor.DataType) +
            ", size=" + Twine(Descriptor.SizeCode) +
            ", peMask=" + Twine(Descriptor.PEMask));
      return Descriptor;
    }
    if (CapacityBits % (Rows * TypeBits) || Descriptor.ValidRow > Rows ||
        Descriptor.ValidCol > CapacityBits / (Rows * TypeBits))
      Reject(
          Twine("CUBE descriptor geometry does not fit exact capacity: rows=") +
          Twine(Descriptor.ValidRow) + ", cols=" + Twine(Descriptor.ValidCol) +
          ", dtype=" + Twine(Descriptor.DataType) +
          ", size=" + Twine(Descriptor.SizeCode));
    Descriptor.PhysicalCol = CapacityBits / (Rows * TypeBits);
    Descriptor.PhysicalColReg = Register();
    Descriptor.PhysicalColDef = nullptr;
    Descriptor.PhysicalColMerge = nullptr;
  }
  if (!Descriptor.PhysicalColReg && !Descriptor.ValidColReg &&
      Descriptor.PhysicalCol < Descriptor.ValidCol)
    Reject("invalid Local tile descriptor for typed COPY");
  if (Descriptor.PackedPredicate) {
    if (Descriptor.ValidRowReg || Descriptor.ValidColReg ||
        Descriptor.PhysicalColReg)
      Reject("dynamic packed predicate COPY is unsupported");
    bool SupportedShape =
        (Descriptor.ValidRow == 1 &&
         (Descriptor.PhysicalCol == 128 ||
          Descriptor.PhysicalCol == 2048)) ||
        ((Descriptor.ValidRow == 1 || Descriptor.ValidRow == 16) &&
         Descriptor.PhysicalCol == 32);
    if (Descriptor.DataType != LinxV5Op::DataType::U8 ||
        Descriptor.Layout != LinxV5Op::ArgFormat::NORM ||
        !SupportedShape ||
        CapacityBits / 8 <
            uint64_t{Descriptor.ValidRow} * Descriptor.PhysicalCol)
      Reject("invalid packed NORM predicate COPY descriptor");
    return Descriptor;
  }
  if (Descriptor.PhysicalColReg)
    return Descriptor;
  uint64_t RowBits = uint64_t{Descriptor.PhysicalCol} * TypeBits;
  bool RowMajor = Descriptor.Layout == LinxV5Op::ArgFormat::NORM;
  bool RowLocalPairs =
      RowMajor && (Descriptor.DataType == LinxV5Op::DataType::e2m1x2 ||
                   Descriptor.DataType == LinxV5Op::DataType::e1m2x2);
  if (RowLocalPairs)
    RowBits = ((uint64_t{Descriptor.PhysicalCol} + 1) / 2) * 8;
  // Odd RowMajor FP profiles admit a capacity tail. Match DerivedTileRows:
  // complete rows fit by floor division; packed FP4 pads each row to a byte.
  bool AllowsCapacityTail =
      RowMajor && !isPowerOf2_32(Descriptor.PhysicalCol) &&
      (RowLocalPairs || Descriptor.DataType == LinxV5Op::DataType::FP32 ||
       Descriptor.DataType == LinxV5Op::DataType::FP16 ||
       Descriptor.DataType == LinxV5Op::DataType::BF16);
  if (!RowBits || (!AllowsCapacityTail && CapacityBits % RowBits) ||
      CapacityBits / RowBits < Descriptor.ValidRow)
    Reject(
        Twine(
            "Local tile descriptor geometry does not fit its SizeCode: rows=") +
        Twine(Descriptor.ValidRow) + ", cols=" + Twine(Descriptor.ValidCol) +
        ", physicalCols=" + Twine(Descriptor.PhysicalCol) + ", dtype=" +
        Twine(Descriptor.DataType) + ", layout=" + Twine(Descriptor.Layout) +
        ", size=" + Twine(Descriptor.SizeCode));
  return Descriptor;
}

LinxV5::TileDescriptor LinxV5::getTileSpillDescriptor(const MachineInstr &MI) {
  if (MI.getNumExplicitOperands() != 8 && MI.getNumExplicitOperands() != 9 &&
      MI.getNumExplicitOperands() != 10 &&
      MI.getNumExplicitOperands() != 14 &&
      MI.getNumExplicitOperands() != 15)
    report_fatal_error("invalid Tile spill descriptor operands");
  TileDescriptor D{static_cast<unsigned>(MI.getOperand(5).getImm()),
                   static_cast<unsigned>(MI.getOperand(6).getImm()),
                   static_cast<unsigned>(MI.getOperand(3).getImm()),
                   static_cast<unsigned>(MI.getOperand(2).getImm()),
                   static_cast<unsigned>(MI.getOperand(4).getImm()),
                   static_cast<unsigned>(MI.getOperand(7).getImm())};
  if (MI.getNumExplicitOperands() == 9) {
    D.Core4Placement = MI.getOperand(8).getImm() == 1;
  } else if (MI.getNumExplicitOperands() == 10) {
    D.PredicateBasisType = MI.getOperand(8).getImm();
    D.PEMask = MI.getOperand(9).getImm();
  } else if (MI.getNumExplicitOperands() >= 14) {
    unsigned Marker = MI.getNumExplicitOperands() == 15
                          ? MI.getOperand(14).getImm()
                          : 0;
    bool RuntimeDimensions = Marker & 1;
    D.Core4Placement = Marker & 2;
    for (unsigned I = 0; I != 3; ++I) {
      Register Reg = MI.getOperand(8 + I * 2).getReg();
      int64_t Imm = MI.getOperand(9 + I * 2).getImm();
      if (RuntimeDimensions) {
        D.DimensionRegs[I] = Reg;
        D.DimensionImms[I] = Imm;
      } else if (I == 0) {
        D.ValidColReg = Reg == LinxV5::R0 ? Register() : Reg;
        D.ValidCol = Imm;
      } else if (I == 1) {
        D.ValidRowReg = Reg == LinxV5::R0 ? Register() : Reg;
        D.ValidRow = Imm;
      } else {
        D.PhysicalColReg = Reg == LinxV5::R0 ? Register() : Reg;
        D.PhysicalCol = Imm;
      }
    }
    if (RuntimeDimensions) {
      D.HasRuntimeDimensions = true;
      D.RuntimeDimensionProducer = const_cast<MachineInstr *>(&MI);
    }
  }
  return D;
}

void LinxV5::addTileSpillDescriptor(MachineInstrBuilder &MI,
                                  const TileDescriptor &D) {
  MI.addImm(D.ValidCol).addImm(D.ValidRow).addImm(D.PhysicalCol)
      .addImm(D.DataType).addImm(D.Layout).addImm(D.SizeCode);
  bool HasDynamicDimensions =
      D.HasRuntimeDimensions || D.ValidColReg || D.ValidRowReg ||
      D.PhysicalColReg;
  if (HasDynamicDimensions) {
    if (D.getStorageKind() != TileStorageKind::Numeric)
      report_fatal_error(
          "runtime-dimension predicate Tile spilling is unsupported");
    std::array<Register, 3> Regs = D.DimensionRegs;
    std::array<int64_t, 3> Imms = D.DimensionImms;
    if (!D.HasRuntimeDimensions) {
      Regs = {D.ValidColReg, D.ValidRowReg, D.PhysicalColReg};
      Imms = {D.ValidCol, D.ValidRow, D.PhysicalCol};
    }
    for (unsigned I = 0; I != 3; ++I)
      MI.addReg(Regs[I] == Register() ? LinxV5::R0 : Regs[I]).addImm(Imms[I]);
    unsigned Marker = (D.HasRuntimeDimensions ? 1 : 0) |
                      (D.Core4Placement ? 2 : 0);
    if (Marker)
      MI.addImm(Marker);
  } else if (D.getStorageKind() == TileStorageKind::PredicateCell) {
    MI.addImm(D.PredicateBasisType).addImm(D.PEMask);
  } else if (D.Core4Placement)
    MI.addImm(1);
}

LinxV5::TileDescriptor
LinxV5::getPredicateSpillCarrier(const TileDescriptor &D) {
  // Only fully published static integer CUBE predicates are supported. The
  // numeric carrier owns its own capacity; a PredicateCell's U8 allocation
  // cannot be reused as the allocation size of its 16/32-bit representation.
  if (D.PackedPredicate || D.HasRuntimeDimensions || D.ValidRowReg ||
      D.ValidColReg || D.PhysicalColReg || D.PEMask != 15 ||
      (D.Layout != LinxV5Op::ArgFormat::CUBE_M16 &&
       D.Layout != LinxV5Op::ArgFormat::CUBE_M32) ||
      (D.PredicateBasisType != LinxV5Op::DataType::S16 &&
       D.PredicateBasisType != LinxV5Op::DataType::U16 &&
       D.PredicateBasisType != LinxV5Op::DataType::S32 &&
       D.PredicateBasisType != LinxV5Op::DataType::U32))
    report_fatal_error("PredicateCell spill requires a static S16/U16/S32/U32 "
                       "CUBE_M16/M32 descriptor with full PE mask");
  unsigned Rows = D.Layout == LinxV5Op::ArgFormat::CUBE_M16 ? 16 : 32;
  unsigned Bits = getTileDataTypeBits(D.PredicateBasisType);
  uint64_t Bytes = PowerOf2Ceil(std::max<uint64_t>(
      128, uint64_t(Rows) * D.ValidCol * Bits / 8));
  if (!D.ValidRow || D.ValidRow > Rows || !D.ValidCol || Bytes > 64 * 1024)
    report_fatal_error("PredicateCell spill numeric carrier exceeds capacity");
  return TileDescriptor{D.PredicateBasisType, D.Layout, D.ValidRow, D.ValidCol,
                        static_cast<unsigned>(Bytes * 8 / (Rows * Bits)),
                        static_cast<unsigned>(Log2_64(Bytes) - 6)};
}

// These reductions encode source geometry in B.DIM but publish a different
// result rectangle (PTO spec 8f589b7, row/column reduction contracts).
static Optional<unsigned> getInlineAsmReductionSelector(MachineInstr &MI,
                                                        StringRef Text) {
  size_t Start = Text.find("BSTART.");
  if (Start == StringRef::npos)
    return None;
  StringRef Header = Text.drop_front(Start).split('\n').first;
  if (!Header.consume_front("BSTART.TEPL") &&
      !Header.consume_front("BSTART.SFU"))
    return None;
  StringRef Operation = Header.split(',').first.trim();
  Optional<unsigned> Selector;
  if (Operation.startswith("${") && Operation.endswith(":c}")) {
    Selector = getInlineAsmOperandImmediate(
        MI, Text, Operation.data() - Text.data() + Operation.find(':'));
  } else {
    unsigned Value;
    if (!Operation.getAsInteger(0, Value))
      Selector = Value;
    else
      Selector = StringSwitch<Optional<unsigned>>(Operation)
                     .Case("TROWSUM", 64)
                     .Case("TROWMAX", 65)
                     .Case("TROWMIN", 66)
                     .Case("TROWPROD", 67)
                     .Case("TROWARGMAX", 76)
                     .Case("TROWARGMIN", 77)
                     .Case("TCOLSUM", 80)
                     .Case("TCOLMAX", 81)
                     .Case("TCOLMIN", 82)
                     .Case("TCOLPROD", 83)
                     .Case("TCOLARGMAX", 92)
                     .Case("TCOLARGMIN", 93)
                     .Default(None);
  }
  if (Selector && ((*Selector >= 64 && *Selector <= 67) ||
                   (*Selector >= 76 && *Selector <= 77) ||
                   (*Selector >= 80 && *Selector <= 83) ||
                   (*Selector >= 92 && *Selector <= 93)))
    return Selector;
  return None;
}

static bool isColumnReduction(unsigned Selector) {
  return (Selector >= 80 && Selector <= 83) || Selector == 92 || Selector == 93;
}

static bool isArgReduction(unsigned Selector) {
  return Selector == 76 || Selector == 77 || Selector == 92 || Selector == 93;
}

// Column ARG results use U32 cells, independently of the source dtype and LB2.
// Static writer geometry must agree with the allocated CUBE capacity before
// checkedTileDescriptor normalizes the physical columns. For dynamic LB0,
// preserve the valid-column operand and obtain only the physical width here.
static unsigned getCubeColumnArgPhysicalCols(MachineInstr &MI, unsigned Layout,
                                            unsigned SizeCode,
                                            Optional<int64_t> ValidCol) {
  if (SizeCode == 0 || SizeCode > 12)
    LinxV5::reportTileDescriptorError(*MI.getParent(),
                                    "invalid column ARG result SizeCode");
  unsigned Rows = Layout == LinxV5Op::ArgFormat::CUBE_M16 ? 16 : 32;
  unsigned CellCols = Layout == LinxV5Op::ArgFormat::CUBE_M16 ? 2 : 1;
  uint64_t CapacityBits = (uint64_t{1} << (SizeCode + 6)) * 8;
  unsigned CapacityCols = CapacityBits / (Rows * 32);
  if (CapacityBits % (Rows * 32) || CapacityCols % CellCols ||
      (ValidCol &&
       (*ValidCol <= 0 ||
        alignTo(static_cast<uint64_t>(*ValidCol), CellCols) != CapacityCols)))
    LinxV5::reportTileDescriptorError(
        *MI.getParent(),
        Twine("column ARG result shape does not match CUBE capacity: cols=") +
            Twine(ValidCol.value_or(0)) + ", capacityCols=" +
            Twine(CapacityCols) + ", size=" + Twine(SizeCode));
  return CapacityCols;
}

using DescriptorPosition =
    std::tuple<MachineBasicBlock *, const MachineInstr *, Register>;

struct DescriptorResolutionContext : SmallVector<DescriptorPosition, 8> {
  struct CachedDescriptor {
    Optional<LinxV5::TileDescriptor> Descriptor;
    bool Absent;
  };
  DenseMap<DescriptorPosition, CachedDescriptor> Cache;
  unsigned Cycles = 0;
  Optional<unsigned> UnsupportedCooperativeGroupM;
  bool VirtualSSA = false;
};

static Optional<LinxV5::TileDescriptor> resolveTileDescriptor(
    MachineBasicBlock &MBB, MachineBasicBlock::iterator Before, Register Reg,
    DescriptorResolutionContext &Active, bool *Absent = nullptr);

// Shared ND produced by the forward CUBE transport retains its backing dtype.
// Follow COPYs and require every reaching producer to agree. Unknown Shared
// producers must not invent a dtype for a reverse TMOV's COPY or spill.
static Optional<unsigned> resolveSharedNDDataType(
    MachineBasicBlock &MBB, MachineBasicBlock::iterator Before, Register Reg,
    DescriptorResolutionContext &Active) {
  DescriptorPosition Key{&MBB, Before == MBB.end() ? nullptr : &*Before, Reg};
  if (is_contained(Active, Key)) {
    ++Active.Cycles;
    return None;
  }
  Active.push_back(Key);
  auto Resolve = [&]() -> Optional<unsigned> {
    for (MachineInstr &MI : reverse(make_range(MBB.begin(), Before))) {
      if (!MI.definesRegister(Reg))
        continue;
      if (MI.isCopy())
        return resolveSharedNDDataType(MBB, MI.getIterator(),
                                       MI.getOperand(1).getReg(), Active);
      if (!MI.isInlineAsm())
        return None;
      StringRef Text = MI.getOperand(InlineAsm::MIOp_AsmString).getSymbolName();
      if ((!Text.startswith("BSTART.TMOV ") &&
           !Text.startswith("BSTART.TLSU TMOV,") &&
           !Text.startswith("BSTART.TLSU 2,")) ||
          (!Text.contains("B.DATR M322ND,") &&
           !Text.contains("B.DATR M162ND,")))
        return None;
      auto Type = getInlineAsmDataType(MI, Text);
      if (!Type)
        return None;
      if (*Type == LinxV5Op::DataType::EMPTY_DataType) {
        size_t Binder = Text.find("B.IOT ");
        if (Binder == StringRef::npos)
          return None;
        StringRef Source = Text.drop_front(Binder + strlen("B.IOT ")).ltrim();
        MachineOperand *Local = nullptr;
        if (!parseAsmOperand(&MI, Source.data(), Local) || !Local ||
            !Local->isReg())
          return None;
        auto Descriptor = resolveTileDescriptor(MBB, MI.getIterator(),
                                                Local->getReg(), Active);
        // A generic carrier load may be S32/NORM even when the C++ object
        // holds packed b4 or another backing type. Only a proven CUBE
        // producer supplies the semantic dtype required here.
        if (!Descriptor || Descriptor->PackedPredicate ||
            (Descriptor->Layout != LinxV5Op::ArgFormat::CUBE_M32 &&
             Descriptor->Layout != LinxV5Op::ArgFormat::CUBE_M16))
          return None;
        Type = Descriptor->DataType;
      }
      if (!LinxV5::getTileDataTypeBits(*Type))
        return None;
      return Type;
    }
    Optional<unsigned> Joined;
    for (MachineBasicBlock *Pred : MBB.predecessors()) {
      auto Incoming = resolveSharedNDDataType(*Pred, Pred->end(), Reg, Active);
      if (!Incoming || (Joined && Joined != Incoming))
        return None;
      Joined = Incoming;
    }
    return Joined;
  };
  auto Result = Resolve();
  Active.pop_back();
  return Result;
}

static Optional<LinxV5::TileDescriptor> getLogicalTileDescriptor(
    MachineInstr &MI, LinxV5::TileDescriptor Result, Register Left,
    Register Right, DescriptorResolutionContext &Active,
    bool *Absent) {
  Result.Core4Placement |= MI.getParent()
                               ->getParent()
                               ->getSubtarget<LinxV5Subtarget>()
                               .enableCore4Smt2Placement();
  if (Result.DataType != LinxV5Op::DataType::U8 ||
      (Result.Layout != LinxV5Op::ArgFormat::CUBE_M16 &&
       Result.Layout != LinxV5Op::ArgFormat::CUBE_M32))
    return checkedTileDescriptor(Result);
  bool LeftAbsent = false;
  bool RightAbsent = false;
  auto LeftDescriptor = resolveTileDescriptor(
      *MI.getParent(), MI.getIterator(), Left, Active, &LeftAbsent);
  auto RightDescriptor = resolveTileDescriptor(
      *MI.getParent(), MI.getIterator(), Right, Active, &RightAbsent);
  if (!LeftDescriptor || !RightDescriptor) {
    const auto &Known = LeftDescriptor ? LeftDescriptor : RightDescriptor;
    if (Known && (LeftDescriptor ? RightAbsent : LeftAbsent) &&
        Known->PredicateBasisType == 31 && !Known->PackedPredicate &&
        LinxV5::getTileDataTypeBits(Known->DataType) == 8 &&
        Known->Layout == Result.Layout && Known->ValidRow == Result.ValidRow &&
        Known->ValidCol == Result.ValidCol &&
        Known->SizeCode == Result.SizeCode &&
        Known->ValidRowReg == Result.ValidRowReg &&
        Known->ValidColReg == Result.ValidColReg &&
        Known->ValidRowMerge == Result.ValidRowMerge &&
        Known->ValidRowDef == Result.ValidRowDef &&
        Known->ValidColMerge == Result.ValidColMerge &&
        Known->ValidColDef == Result.ValidColDef)
      return checkedTileDescriptor(Result);
    if (Absent && (LeftDescriptor || LeftAbsent) &&
        (RightDescriptor || RightAbsent))
      *Absent = true;
    return None;
  }
  if (LeftDescriptor->PredicateBasisType == 31 &&
      RightDescriptor->PredicateBasisType == 31)
    return checkedTileDescriptor(Result);
  for (const auto &Source : {*LeftDescriptor, *RightDescriptor})
    if (Source.PackedPredicate ||
        LinxV5::getTileDataTypeBits(Source.DataType) != 8 ||
        Source.Layout != Result.Layout || Source.ValidRow != Result.ValidRow ||
        Source.ValidCol != Result.ValidCol ||
        Source.SizeCode != Result.SizeCode ||
        Source.ValidRowReg != Result.ValidRowReg ||
        Source.ValidColReg != Result.ValidColReg ||
        Source.ValidRowMerge != Result.ValidRowMerge ||
        Source.ValidRowDef != Result.ValidRowDef ||
        Source.ValidColMerge != Result.ValidColMerge ||
        Source.ValidColDef != Result.ValidColDef)
      return None;
  if (LeftDescriptor->PredicateBasisType != 31 &&
      RightDescriptor->PredicateBasisType != 31)
    Result.PredicateBasisType = LinxV5Op::DataType::U8;
  return checkedTileDescriptor(Result);
}

static unsigned getCubeAccumulatorType(unsigned Left, unsigned Right) {
  auto IsFloating = [](unsigned Type) {
    switch (Type) {
    case LinxV5Op::DataType::FP64:
    case LinxV5Op::DataType::FP32:
    case LinxV5Op::DataType::TF32:
    case LinxV5Op::DataType::HF32:
    case LinxV5Op::DataType::FP16:
    case LinxV5Op::DataType::BF16:
    case LinxV5Op::DataType::HiF8:
    case LinxV5Op::DataType::e4m3:
    case LinxV5Op::DataType::e5m2:
    case LinxV5Op::DataType::e3m2:
    case LinxV5Op::DataType::e2m3:
    case LinxV5Op::DataType::e2m1x2:
    case LinxV5Op::DataType::e1m2x2:
    case LinxV5Op::DataType::HiF4x2:
      return true;
    default:
      return false;
    }
  };
  auto IsSigned = [](unsigned Type) {
    return Type == LinxV5Op::DataType::S64 ||
           Type == LinxV5Op::DataType::S32 ||
           Type == LinxV5Op::DataType::S16 ||
           Type == LinxV5Op::DataType::S8 ||
           Type == LinxV5Op::DataType::S4x2;
  };
  if (IsFloating(Left) || IsFloating(Right))
    return LinxV5Op::DataType::FP32;
  if (IsSigned(Left) || IsSigned(Right))
    return LinxV5Op::DataType::S32;
  return LinxV5Op::DataType::U32;
}

static Optional<unsigned> getMatrixFPATROutputType(unsigned Mode) {
  switch (Mode) {
  case 0:
  case 27:
  case 38:
    return LinxV5Op::DataType::FP32;
  case 1:
  case 4:
  case 5:
  case 32:
  case 33:
    return LinxV5Op::DataType::FP16;
  case 2:
  case 3:
  case 23:
  case 24:
    return LinxV5Op::DataType::S8;
  case 12:
  case 13:
  case 19:
  case 20:
    return LinxV5Op::DataType::S16;
  case 16:
  case 34:
  case 35:
  case 36:
  case 39:
    return LinxV5Op::DataType::BF16;
  case 17:
  case 18:
    return LinxV5Op::DataType::S4x2;
  case 25:
  case 28:
    return LinxV5Op::DataType::HiF8;
  case 26:
  case 37:
    return LinxV5Op::DataType::e4m3;
  default:
    return None;
  }
}

// Resolve each FPATR field independently. Legacy templates use immediate asm
// operands while newer templates also spell the fields as literal numbers.
static Optional<SmallVector<unsigned, 10>>
getMatrixInlineAsmAttributes(MachineInstr &MI, StringRef Text) {
  size_t Start = Text.find("B.FPATR");
  if (Start == StringRef::npos)
    return SmallVector<unsigned, 10>(10, 0);
  SmallVector<StringRef, 10> Fields;
  Text.drop_front(Start + strlen("B.FPATR"))
      .split('\n')
      .first.split(Fields, ',');
  if (Fields.size() != 10)
    return None;
  SmallVector<unsigned, 10> Values;
  for (StringRef Field : Fields) {
    Field = Field.trim();
    if (Field.startswith("${") && Field.endswith(":c}")) {
      auto Value = getInlineAsmOperandImmediate(
          MI, Text, Field.data() - Text.data() + Field.find(':'));
      if (!Value)
        return None;
      Values.push_back(*Value);
    } else {
      unsigned Value;
      if (Field.getAsInteger(10, Value))
        return None;
      Values.push_back(Value);
    }
  }
  if (Values[2] > 9 || Values[3] > 1 || Values[4] > 1)
    return None;
  return Values;
}

struct MatrixInlineAsmSources {
  SmallVector<MachineOperand *, 6> Local;
  SmallVector<MachineOperand *, 4> Shared;
};

// Constraint slots can include unused CScale/scale carriers and need not be in
// architectural order. Only source-form binders contribute mathematical inputs.
static Optional<MatrixInlineAsmSources>
getMatrixInlineAsmSources(MachineInstr &MI, StringRef Text) {
  MatrixInlineAsmSources Result;
  SmallVector<StringRef, 32> Lines;
  Text.split(Lines, '\n');
  for (StringRef Line : Lines) {
    Line = Line.trim();
    bool Shared = Line.consume_front("B.IOS ");
    if (!Shared && !Line.consume_front("B.IOT "))
      continue;
    Line = Line.ltrim();
    unsigned Count = 0;
    while (Line.startswith("$")) {
      MachineOperand *Source = nullptr;
      const char *After = parseAsmOperand(&MI, Line.data(), Source);
      if (!After || !Source || !Source->isReg() ||
          isSharedTileReg(MI.getParent()->getParent()->getRegInfo(),
                          Source->getReg()) != Shared ||
          ++Count > (Shared ? 1u : 2u))
        return None;
      if (Shared)
        Result.Shared.push_back(Source);
      else
        Result.Local.push_back(Source);
      Line = Line.drop_front(After - Line.data()).ltrim();
      if (!Line.consume_front(","))
        break;
      Line = Line.ltrim();
    }
  }
  return Result;
}

static Optional<LinxV5::TileDescriptor>
getLegacyInlineAsmTileDescriptor(MachineInstr &MI, Register Reg,
                                 DescriptorResolutionContext &Active) {
  LinxV5::SingleAsm SA = LinxV5::parseSingleAsm(&MI);
  Optional<unsigned> SizeCode;
  for (unsigned I = 0; I < SA.Defs.size(); ++I)
    if (SA.Defs[I]->getReg() == Reg) {
      SizeCode = SA.Sizes[I];
      break;
    }
  if (!SizeCode || *SizeCode == 0 || *SizeCode > 12)
    return None;

  StringRef Text = MI.getOperand(InlineAsm::MIOp_AsmString).getSymbolName();
  Optional<std::string> ActiveText;
  if (isMatrixInlineAsm(Text)) {
    ActiveText = getActiveMatrixInlineAsm(MI, Text);
    if (!ActiveText)
      return None;
    Text = *ActiveText;
  }
  Optional<unsigned> DataType = getInlineAsmDataType(MI, Text);
  Optional<unsigned> MatrixLeftType = DataType;
  Optional<unsigned> Layout = getInlineAsmLayout(MI, Text);
  Optional<InlineAsmDimension> ValidColDim =
      getInlineAsmDimensionOperand(MI, Text, 0);
  Optional<InlineAsmDimension> ValidRowDim =
      getInlineAsmDimensionOperand(MI, Text, 1);
  Optional<InlineAsmDimension> PhysicalColDim =
      getInlineAsmDimensionOperand(MI, Text, 2);
  bool HasPhysicalCol = hasInlineAsmDimension(Text, 2);
  unsigned PEMask = 0b1111;
  if (!ValidColDim || !ValidRowDim || !PhysicalColDim)
    return None;
  if (!HasPhysicalCol)
    *PhysicalColDim = *ValidColDim;
  const bool CubeFamily =
      Text.contains("BSTART.TGEMV") || Text.contains("BSTART.TMATMUL") ||
      Text.contains("BSTART.CUBE TGEMV") ||
      Text.contains("BSTART.CUBE TMATMUL");
  if (!Layout && CubeFamily && PhysicalColDim->Reg == LinxV5::R0) {
    if (PhysicalColDim->Imm == 32)
      Layout = LinxV5Op::ArgFormat::CUBE_M32;
    else if (PhysicalColDim->Imm == 16)
      Layout = LinxV5Op::ArgFormat::CUBE_M16;
  }
  if (CubeFamily) {
    // Matrix templates pass compile-time shapes through GPR constraints.
    // Fold those reaching constants before deciding whether COPY needs live
    // runtime dimensions under the explicit instruction contract.
    for (auto *Dimension : {&ValidColDim, &ValidRowDim, &PhysicalColDim}) {
      if ((*Dimension)->Reg == LinxV5::R0)
        continue;
      if (auto Value = getStaticTileDimensionRegister(
              *MI.getParent(), MI.getIterator(), (*Dimension)->Reg))
        *Dimension = InlineAsmDimension{LinxV5::R0, *Value + (*Dimension)->Imm};
    }
    size_t Attribute = Text.find("B.DATR");
    size_t ResultType =
        Attribute == StringRef::npos ? StringRef::npos
                                     : Text.find(":D}", Attribute);
    Optional<unsigned> MatrixRightType =
        Attribute == StringRef::npos ? MatrixLeftType : None;
    if (ResultType != StringRef::npos)
      MatrixRightType = getInlineAsmOperandImmediate(MI, Text, ResultType);
    else if (Attribute != StringRef::npos) {
      StringRef RightType = Text.drop_front(Attribute + strlen("B.DATR"))
                                .split(',').first.trim();
      MatrixRightType = getInlineAsmDataType(
          MI, (Twine("BSTART.TMATMUL ") + RightType).str());
    }

    if (!MatrixLeftType || !MatrixRightType)
      return None;
    DataType = getCubeAccumulatorType(*MatrixLeftType, *MatrixRightType);
    auto Attributes = getMatrixInlineAsmAttributes(MI, Text);
    if (!Attributes ||
        SA.Defs.size() != 1 + (*Attributes)[3] + (*Attributes)[4])
      return None;
    unsigned Ordinal = 0;
    while (SA.Defs[Ordinal]->getReg() != Reg)
      ++Ordinal;
    // D, RowMaxOut and GroupMaxOut all publish EffectiveDType. Only their
    // valid widths and independently allocated capacities differ.
    if ((*Attributes)[0])
      DataType = getMatrixFPATROutputType((*Attributes)[0]);

    // Matrix D is an M x N accumulator/result in A's persistent CUBE_M
    // layout.  LB2 is K and never describes D's physical columns.
    const bool WithAccumulator =
        Text.contains("TGEMV.ACC") || Text.contains("TGEMVMX.ACC") ||
        Text.contains("TMATMUL.ACC") || Text.contains("TMATMULMX.ACC");
    const bool IsMX = Text.contains("TMATMULMX") || Text.contains("TGEMVMX");
    auto Sources = getMatrixInlineAsmSources(MI, Text);
    if (!Sources)
      return None;
    auto GroupSize = [IsMX](unsigned Type) {
      return 1u + (IsMX && LinxV5Op::matrixMXTypeNeedsScale(Type));
    };
    unsigned SharedCount = Sources->Shared.size();
    unsigned RightGroup = GroupSize(*MatrixRightType);
    bool SharedLeft = SharedCount == GroupSize(*MatrixLeftType) + RightGroup;
    if (SharedCount && !SharedLeft && SharedCount != RightGroup)
      return None;
    unsigned LeftOrdinal = WithAccumulator ? 1 : 0;
    MachineOperand *Accumulator = nullptr;
    if (WithAccumulator) {
      if (Sources->Local.empty())
        return None;
      Accumulator = Sources->Local.front();
    }
    MachineOperand *LeftSource = nullptr;
    if (!SharedLeft) {
      if (Sources->Local.size() <= LeftOrdinal)
        return None;
      LeftSource = Sources->Local[LeftOrdinal];
    }
    const bool Core4 = MI.getParent()->getParent()
                           ->getSubtarget<LinxV5Subtarget>()
                           .enableCore4Smt2Placement();
    // A Core4 producer defines a whole logical tile. In particular, a
    // loop-carried COPY must keep group_M when reconstructing its valid
    // rectangle; a smaller per-PE height inflates PhysicalCol at equal TSize.
    auto CooperativeRows = [Core4](int64_t GroupM) -> unsigned {
      return Core4 ? static_cast<unsigned>(GroupM) : (GroupM <= 64 ? 16 : 32);
    };
    auto IsSupportedCooperativeGroupM = [&](int64_t GroupM) {
      if (Core4)
        return GroupM > 0 && GroupM <= 128;
      if (GroupM == 16 || GroupM == 32 || GroupM == 48 || GroupM == 64 ||
          GroupM == 96 || GroupM == 128) {
        unsigned Rows = GroupM <= 64 ? 16 : 32;
        PEMask = 0b1111 & (0b1111 << (4 - GroupM / Rows));
        return true;
      }
      if (GroupM > 0 && GroupM <= 128)
        Active.UnsupportedCooperativeGroupM = GroupM;
      return false;
    };
    if (SharedLeft) {
      if (ValidColDim->Reg != LinxV5::R0) {
        auto GroupM = getStaticTileDimensionRegister(
            *MI.getParent(), MI.getIterator(), ValidColDim->Reg);
        if (!GroupM)
          return None;
        ValidColDim =
            InlineAsmDimension{LinxV5::R0, *GroupM + ValidColDim->Imm};
      }
      if (Text.contains("TGEMV") || ValidColDim->Reg != LinxV5::R0 ||
          !IsSupportedCooperativeGroupM(ValidColDim->Imm))
        return None;
      unsigned Rows = CooperativeRows(ValidColDim->Imm);
      Layout = Rows <= 16 ? LinxV5Op::ArgFormat::CUBE_M16
                          : LinxV5Op::ArgFormat::CUBE_M32;
      if (WithAccumulator) {
        auto Descriptor = resolveTileDescriptor(
            *MI.getParent(), MI.getIterator(), Accumulator->getReg(), Active);
        // A loop-carried C may recurse back to this producer. The complete
        // cooperative group_M already proves the per-PE M layout, so absence
        // of a reaching C descriptor must not break the fixed point.
        if (Descriptor && Descriptor->Layout != *Layout)
          return None;
      }
      ValidColDim = InlineAsmDimension{LinxV5::R0, Rows};
    } else {
      Optional<LinxV5::TileDescriptor> LeftDescriptor =
          resolveTileDescriptor(*MI.getParent(), MI.getIterator(),
                                LeftSource->getReg(), Active);
      if (!LeftDescriptor ||
          (LeftDescriptor->Layout != LinxV5Op::ArgFormat::CUBE_M16 &&
           LeftDescriptor->Layout != LinxV5Op::ArgFormat::CUBE_M32))
        return None;
      Layout = LeftDescriptor->Layout;
      if (SharedCount) {
        if (ValidColDim->Reg != LinxV5::R0) {
          auto GroupM = getStaticTileDimensionRegister(
              *MI.getParent(), MI.getIterator(), ValidColDim->Reg);
          if (!GroupM)
            return None;
          ValidColDim = InlineAsmDimension{
              LinxV5::R0, *GroupM + ValidColDim->Imm};
        }
        if (Text.contains("TGEMV") ||
            !IsSupportedCooperativeGroupM(ValidColDim->Imm))
          return None;
        unsigned Rows = CooperativeRows(ValidColDim->Imm);
        unsigned ExpectedLayout = Rows <= 16 ? LinxV5Op::ArgFormat::CUBE_M16
                                             : LinxV5Op::ArgFormat::CUBE_M32;
        if (*Layout != ExpectedLayout)
          return None;
        ValidColDim = InlineAsmDimension{LinxV5::R0, Rows};
      }
    }
    Register TGEMVEncodedM = ValidColDim->Reg;
    std::swap(ValidColDim, ValidRowDim);
    // TGEMV is architecturally a one-row operation.  Some legacy inline-asm
    // templates still carry a runtime LB0 operand, but it is not part of the
    // published D descriptor.
    if (Text.contains("TGEMV")) {
      ValidRowDim = InlineAsmDimension{LinxV5::R0, 1};
      // The legacy template still encodes LB0 through this operand even
      // though TGEMV's architectural M is one.  Descriptor analysis must not
      // leave its producer eligible for removal while the inline asm retains
      // the explicit use.
      if (TGEMVEncodedM && TGEMVEncodedM != LinxV5::R0)
        for (MachineOperand &MO : MI.operands())
          if (MO.isReg() && MO.isUse() && MO.getReg() == TGEMVEncodedM)
            MO.setIsKill(false);
    }
    // Each published destination owns its shape and capacity. B.DIM N is
    // D's width, never RowMaxOut's or GroupMaxOut's width. Inputs retain
    // their reaching producer descriptors and are not retyped here.
    if ((*Attributes)[3] && Ordinal == 1)
      ValidColDim = InlineAsmDimension{LinxV5::R0, 1};
    else if (Ordinal != 0) {
      if (!(*Attributes)[4] || !(*Attributes)[2])
        return None;
      if (ValidColDim->Reg != LinxV5::R0) {
        auto Columns = getStaticTileDimensionRegister(
            *MI.getParent(), MI.getIterator(), ValidColDim->Reg);
        if (!Columns)
          return None;
        ValidColDim =
            InlineAsmDimension{LinxV5::R0, *Columns + ValidColDim->Imm};
      }
      unsigned Code = (*Attributes)[2];
      unsigned GroupColumns = Code == 1 ? 8 : Code == 2 ? 16 : 16 * (Code - 1);
      ValidColDim->Imm = divideCeil(ValidColDim->Imm, GroupColumns);
    }
    unsigned Rows = *Layout == LinxV5Op::ArgFormat::CUBE_M16 ? 16 : 32;
    if (!DataType)
      return None;
    unsigned Bits = LinxV5::getTileDataTypeBits(*DataType);
    uint64_t CapacityBits = (uint64_t{1} << (*SizeCode + 6)) * 8;
    if (!Bits || CapacityBits % (Rows * Bits))
      return None;
    PhysicalColDim = InlineAsmDimension{
        LinxV5::R0, static_cast<int64_t>(CapacityBits / (Rows * Bits))};
  }
  Optional<unsigned> Reduction = getInlineAsmReductionSelector(MI, Text);
  const bool CubeColumnArg =
      Reduction && isColumnReduction(*Reduction) && isArgReduction(*Reduction) &&
      DataType && *DataType != LinxV5Op::DataType::EMPTY_DataType && Layout &&
      (*Layout == LinxV5Op::ArgFormat::CUBE_M16 ||
       *Layout == LinxV5Op::ArgFormat::CUBE_M32);
  if (CubeColumnArg) {
    Optional<int64_t> StaticValidCol;
    if (ValidColDim->Reg == LinxV5::R0)
      StaticValidCol = ValidColDim->Imm;
    DataType = LinxV5Op::DataType::U32;
    ValidRowDim = InlineAsmDimension{LinxV5::R0, 1};
    PhysicalColDim = InlineAsmDimension{
        LinxV5::R0,
        getCubeColumnArgPhysicalCols(MI, *Layout, *SizeCode, StaticValidCol)};
  }
  bool HasRuntimeDimensions = ValidColDim->Reg != LinxV5::R0 ||
                              ValidRowDim->Reg != LinxV5::R0 ||
                              PhysicalColDim->Reg != LinxV5::R0;

  unsigned ValidCol = HasRuntimeDimensions ? 0 : ValidColDim->Imm;
  unsigned ValidRow = HasRuntimeDimensions ? 0 : ValidRowDim->Imm;
  unsigned PhysicalCol = HasRuntimeDimensions ? 0 : PhysicalColDim->Imm;
  if (!DataType || *DataType == LinxV5Op::DataType::EMPTY_DataType ||
      !Layout || (!HasRuntimeDimensions && (!ValidCol || !ValidRow)))
    return None;

  if (!HasRuntimeDimensions && Text.contains("TLOAD") &&
      (*Layout == LinxV5Op::ArgFormat::CUBE_M32 ||
       *Layout == LinxV5Op::ArgFormat::CUBE_M16) &&
      (Text.contains("B.DATR ND2M32") ||
       Text.contains("B.DATR ND2M16"))) {
    unsigned ParentRows = *Layout == LinxV5Op::ArgFormat::CUBE_M16 ? 16 : 32;
    unsigned TypeBits = LinxV5::getTileDataTypeBits(*DataType);
    uint64_t CapacityBits = (uint64_t{1} << (*SizeCode + 6)) * 8;
    if (!TypeBits || CapacityBits % (ParentRows * TypeBits))
      return None;
    PhysicalCol = CapacityBits / (ParentRows * TypeBits);
  }

  // PTO destination-shape defaults resolve an omitted LB2 to ValidCol.  Tile
  // capacity determines the remaining physical rows; it must never invent
  // additional columns.  Public CUBE TCI forms carry LB2 explicitly.
  if (Reduction && !CubeColumnArg) {
    if (HasRuntimeDimensions)
      return None;
    const bool Cube = *Layout == LinxV5Op::ArgFormat::CUBE_M16 ||
                      *Layout == LinxV5Op::ArgFormat::CUBE_M32;
    if (!Cube && *Layout != LinxV5Op::ArgFormat::NORM)
      return None;
    if (isArgReduction(*Reduction))
      *DataType = LinxV5Op::DataType::U32;
    if (isColumnReduction(*Reduction)) {
      ValidRow = 1;
      if (Cube) {
        unsigned Bits = LinxV5::getTileDataTypeBits(*DataType);
        if (!Bits)
          return None;
        unsigned CellBits = *Layout == LinxV5Op::ArgFormat::CUBE_M16 ? 64 : 32;
        unsigned CellCols = std::max(1u, CellBits / Bits);
        PhysicalCol = alignTo(ValidCol, CellCols);
      }
    } else {
      ValidCol = 1;
      if (!Cube)
        PhysicalCol = 1;
    }
  }
  LinxV5::TileDescriptor Descriptor{
      *DataType, *Layout, ValidRow, ValidCol, PhysicalCol, *SizeCode};
  Descriptor.PEMask = PEMask;
  Descriptor.Core4Placement =
      MI.getParent()->getParent()->getSubtarget<LinxV5Subtarget>()
          .enableCore4Smt2Placement();
  if (HasRuntimeDimensions) {
    if (PEMask != 0b1111)
      return None;
    Descriptor.DimensionRegs = {ValidColDim->Reg, ValidRowDim->Reg,
                                PhysicalColDim->Reg};
    Descriptor.DimensionImms = {ValidColDim->Imm, ValidRowDim->Imm,
                                PhysicalColDim->Imm};
    Descriptor.HasRuntimeDimensions = true;
    Descriptor.RuntimeDimensionProducer = &MI;
  }
  return checkedTileDescriptor(Descriptor, &MI);
}

static Optional<LinxV5::TileDescriptor> getInlineAsmTileDescriptor(
    MachineInstr &MI, Register Reg,
    DescriptorResolutionContext &Active, bool *Absent) {
  LinxV5::SingleAsm SA = LinxV5::parseSingleAsm(&MI);
  Optional<unsigned> SizeCode;
  for (unsigned I = 0; I < SA.Defs.size(); ++I)
    if (SA.Defs[I]->getReg() == Reg) {
      SizeCode = SA.Sizes[I];
      break;
    }
  if (!SizeCode || *SizeCode == 0)
    return None;

  StringRef Text =
      MI.getOperand(InlineAsm::MIOp_AsmString).getSymbolName();
  Optional<unsigned> DataType = getInlineAsmDataType(MI, Text);
  Optional<unsigned> Layout = getInlineAsmLayout(MI, Text, true);
  bool IsSharedNDToCube =
      (Text.startswith("BSTART.TMOV DTYPE_NONE") ||
       Text.startswith("BSTART.TLSU TMOV, DTYPE_NONE") ||
       Text.startswith("BSTART.TLSU 2, DTYPE_NONE")) &&
      (Text.contains("B.DATR ND2M32,") || Text.contains("B.DATR ND2M16,")) &&
      Layout && (*Layout == LinxV5Op::ArgFormat::CUBE_M32 ||
                 *Layout == LinxV5Op::ArgFormat::CUBE_M16);
  if (IsSharedNDToCube) {
    size_t Binder = Text.find("B.IOS ");
    if (Binder == StringRef::npos)
      return None;
    StringRef Source = Text.drop_front(Binder + strlen("B.IOS ")).ltrim();
    MachineOperand *Shared = nullptr;
    if (!parseAsmOperand(&MI, Source.data(), Shared) || !Shared ||
        !Shared->isReg() ||
        !isSharedTileReg(MI.getParent()->getParent()->getRegInfo(),
                         Shared->getReg()))
      return None;
    DataType = resolveSharedNDDataType(*MI.getParent(), MI.getIterator(),
                                       Shared->getReg(), Active);
  }
  Optional<unsigned> ValidCol = getInlineAsmDimension(MI, Text, 0);
  Optional<unsigned> ValidRow = getInlineAsmDimension(MI, Text, 1);
  Optional<unsigned> PhysicalCol = getInlineAsmDimension(MI, Text, 2);
  LinxV5::TileDescriptor Dimensions;
  if (!ValidCol && getDynamicInlineAsmDimension(
                       MI, Text, 0, Dimensions.ValidColReg,
                       Dimensions.ValidColDef, Dimensions.ValidColMerge))
    ValidCol = 0;
  if (!ValidRow && getDynamicInlineAsmDimension(
                       MI, Text, 1, Dimensions.ValidRowReg,
                       Dimensions.ValidRowDef, Dimensions.ValidRowMerge))
    ValidRow = 0;
  if (!PhysicalCol &&
      getDynamicInlineAsmDimension(MI, Text, 2, Dimensions.PhysicalColReg,
                                   Dimensions.PhysicalColDef,
                                   Dimensions.PhysicalColMerge))
    PhysicalCol = 0;
  auto WithDimensions = [&](LinxV5::TileDescriptor Result) {
    Result.Core4Placement =
        MI.getParent()->getParent()->getSubtarget<LinxV5Subtarget>()
            .enableCore4Smt2Placement();
    Result.ValidColReg = Dimensions.ValidColReg;
    Result.ValidRowReg = Dimensions.ValidRowReg;
    Result.PhysicalColReg = Dimensions.PhysicalColReg;
    Result.ValidColDef = Dimensions.ValidColDef;
    Result.ValidColMerge = Dimensions.ValidColMerge;
    Result.ValidRowDef = Dimensions.ValidRowDef;
    Result.ValidRowMerge = Dimensions.ValidRowMerge;
    Result.PhysicalColDef = Dimensions.PhysicalColDef;
    Result.PhysicalColMerge = Dimensions.PhysicalColMerge;
    return Result;
  };
  bool HasPhysicalCol = hasInlineAsmDimension(Text, 2);
  if (Text.contains("BSTART.TMATMUL") || Text.contains("BSTART.TGEMV") ||
      Text.contains("BSTART.CUBE TMATMUL") ||
      Text.contains("BSTART.CUBE TGEMV"))
    return getLegacyInlineAsmTileDescriptor(MI, Reg, Active);
  bool IsConvert = Text.startswith("BSTART.TEPL 27,") ||
                   Text.startswith("BSTART.TEPL TCVT,");
  if (IsConvert) {
    size_t Attributes = Text.find("B.DATR");
    if (Attributes == StringRef::npos)
      return None;
    StringRef AttributeLine = Text.drop_front(Attributes + strlen("B.DATR"))
                                  .split('\n').first;
    auto Fields = AttributeLine.split(',');
    StringRef ResultType = Fields.first.trim();
    // The named legacy spelling includes layout before the result dtype.
    if (ResultType == "NORM" || ResultType == "CUBE_M16" ||
        ResultType == "CUBE_M32")
      ResultType = Fields.second.split(',').first.trim();
    DataType = getInlineAsmDataType(
        MI, (Twine("BSTART.TEPL TCVT, ") + ResultType).str());
  }
  bool HasDerivedPhysicalCol = false;
  if (IsConvert) {
    size_t Binding = Text.find("B.IOT");
    if (Binding == StringRef::npos)
      return None;
    StringRef SourceText = Text.drop_front(Binding + strlen("B.IOT")).ltrim();
    MachineOperand *Source = nullptr;
    if (!parseAsmOperand(&MI, SourceText.data(), Source) || !Source ||
        !Source->isReg())
      return None;
    Optional<LinxV5::TileDescriptor> SourceDescriptor = resolveTileDescriptor(
        *MI.getParent(), MI.getIterator(), Source->getReg(), Active);
    if (!SourceDescriptor)
      return None;
    bool CubeSource = SourceDescriptor->Layout == LinxV5Op::ArgFormat::CUBE_M16 ||
                      SourceDescriptor->Layout == LinxV5Op::ArgFormat::CUBE_M32;
    auto SourceType = getInlineAsmDataType(MI, Text.split('\n').first);
    // PTO-TILE-TCVT permits a numeric operation view over a differently
    // typed backing carrier. Equal-width non-packed types preserve physical
    // geometry; the persistent source descriptor must not be retagged.
    // Packed 4-bit carriers still require an exact dtype match.
    if (!SourceType)
      return None;
    if (*SourceType != SourceDescriptor->DataType) {
      unsigned ViewBits = LinxV5::getTileDataTypeBits(*SourceType);
      unsigned BackingBits =
          LinxV5::getTileDataTypeBits(SourceDescriptor->DataType);
      if (!ViewBits || ViewBits == 4 || ViewBits != BackingBits ||
          SourceDescriptor->PackedPredicate ||
          (*SourceType == LinxV5Op::DataType::rcpe6m2 &&
           SourceDescriptor->DataType != LinxV5Op::DataType::e6m2))
        return None;
    }
    if (!DataType || !ValidCol || !ValidRow)
      return None;
    if (CubeSource) {
      Layout = SourceDescriptor->Layout;
      unsigned Rows = *Layout == LinxV5Op::ArgFormat::CUBE_M16 ? 16 : 32;
      unsigned Bits = LinxV5::getTileDataTypeBits(*DataType);
      if (!Bits)
        return None;
      PhysicalCol = ((uint64_t{1} << (*SizeCode + 6)) * 8) / (Rows * Bits);
      HasDerivedPhysicalCol = true;
      if (Text.contains("B.ASSEMBLE")) {
        if (Dimensions.ValidRowReg || Dimensions.ValidColReg)
          return None;
        ValidRow = Rows;
        ValidCol = PhysicalCol;
      }
    }
  }
  if (!DataType || *DataType == LinxV5Op::DataType::EMPTY_DataType ||
      !Layout || !ValidCol || !ValidRow || !PhysicalCol ||
      (!*ValidCol && !Dimensions.ValidColReg) ||
      (!*ValidRow && !Dimensions.ValidRowReg))
    return None;

  // PTO destination-shape defaults resolve an omitted LB2 to ValidCol.  Tile
  // capacity determines the remaining physical rows; it must never invent
  // additional columns.  Public CUBE TCI forms carry LB2 explicitly.
  if (!HasPhysicalCol && !HasDerivedPhysicalCol) {
    *PhysicalCol = *ValidCol;
    Dimensions.PhysicalColReg = Dimensions.ValidColReg;
    Dimensions.PhysicalColDef = Dimensions.ValidColDef;
    Dimensions.PhysicalColMerge = Dimensions.ValidColMerge;
  }
  if (Optional<unsigned> Reduction = getInlineAsmReductionSelector(MI, Text)) {
    const bool Cube = *Layout == LinxV5Op::ArgFormat::CUBE_M16 ||
                      *Layout == LinxV5Op::ArgFormat::CUBE_M32;
    if (!Cube && *Layout != LinxV5Op::ArgFormat::NORM)
      return None;
    if (isArgReduction(*Reduction))
      *DataType = LinxV5Op::DataType::U32;
    if (isColumnReduction(*Reduction)) {
      *ValidRow = 1;
      Dimensions.ValidRowReg = Register();
      Dimensions.ValidRowDef = nullptr;
      Dimensions.ValidRowMerge = nullptr;
      if (Cube) {
        if (isArgReduction(*Reduction)) {
          Optional<int64_t> StaticValidCol;
          if (!Dimensions.ValidColReg)
            StaticValidCol = *ValidCol;
          *PhysicalCol = getCubeColumnArgPhysicalCols(
              MI, *Layout, *SizeCode, StaticValidCol);
          Dimensions.PhysicalColReg = Register();
          Dimensions.PhysicalColDef = nullptr;
          Dimensions.PhysicalColMerge = nullptr;
        } else {
          if (Dimensions.ValidColReg)
            return None;
          unsigned Bits = LinxV5::getTileDataTypeBits(*DataType);
          if (!Bits)
            return None;
          unsigned CellBits = *Layout == LinxV5Op::ArgFormat::CUBE_M16 ? 64 : 32;
          unsigned CellCols = std::max(1u, CellBits / Bits);
          *PhysicalCol = alignTo(*ValidCol, CellCols);
        }
      }
    } else {
      *ValidCol = 1;
      Dimensions.ValidColReg = Register();
      Dimensions.ValidColDef = nullptr;
      Dimensions.ValidColMerge = nullptr;
      if (!Cube) {
        *PhysicalCol = 1;
        Dimensions.PhysicalColReg = Register();
        Dimensions.PhysicalColDef = nullptr;
        Dimensions.PhysicalColMerge = nullptr;
      }
    }
  }
  bool IsPredicate =
      Text.startswith("BSTART.TEPL TCMPS,") ||
       Text.startswith("BSTART.TEPL TCMP,") ||
       Text.startswith("BSTART.TEPL 45,") ||
       Text.startswith("BSTART.TEPL 13,");
  bool IsSelect = Text.startswith("BSTART.TEPL TSEL,") ||
                  Text.startswith("BSTART.TEPL TSELS,") ||
                  Text.startswith("BSTART.TEPL 26,") ||
                  Text.startswith("BSTART.TEPL 58,");
  if ((IsPredicate || IsSelect) && *Layout == LinxV5Op::ArgFormat::NORM) {
    size_t Binding = Text.find("B.IOT");
    MachineOperand *Source = nullptr;
    if (Binding == StringRef::npos ||
        !parseAsmOperand(&MI, Text.drop_front(Binding + strlen("B.IOT"))
                                   .ltrim().data(), Source) ||
        !Source || !Source->isReg())
      return None;
    auto Input = resolveTileDescriptor(
        *MI.getParent(), MI.getIterator(), Source->getReg(), Active);
    if (!Input)
      return None;
    if (Input->Layout == LinxV5Op::ArgFormat::CUBE_M16 ||
        Input->Layout == LinxV5Op::ArgFormat::CUBE_M32)
      Layout = Input->Layout;
  }
  bool CubePredicate = IsPredicate &&
      (*Layout == LinxV5Op::ArgFormat::CUBE_M16 ||
       *Layout == LinxV5Op::ArgFormat::CUBE_M32);
  if (CubePredicate) {
    LinxV5::TileDescriptor Descriptor{
        LinxV5Op::DataType::U8, *Layout, *ValidRow, *ValidCol, *PhysicalCol,
        *SizeCode};
    Descriptor.PredicateBasisType = *DataType;
    size_t Binding = Text.rfind("B.IOT");
    if (Binding != StringRef::npos) {
      StringRef Line = Text.drop_front(Binding).split('\n').first;
      size_t Mask = Line.find("mask=");
      unsigned Value;
      if (Mask == StringRef::npos ||
          Line.drop_front(Mask + 5).split(',').first.trim()
              .getAsInteger(2, Value) || Value > 15)
        return None;
      Descriptor.PEMask = Value;
    }
    return checkedTileDescriptor(WithDimensions(Descriptor));
  }
  bool IsLogical = Text.startswith("BSTART.TEPL TAND,") ||
                   Text.startswith("BSTART.TEPL TOR,") ||
                   Text.startswith("BSTART.TEPL TXOR,") ||
                   Text.startswith("BSTART.TEPL 6,") ||
                   Text.startswith("BSTART.TEPL 7,") ||
                   Text.startswith("BSTART.TEPL 8,");
  if (Text.startswith("BSTART.TEPL ${")) {
    auto Selector = getInlineAsmOperandImmediate(MI, Text, Text.find(':'));
    IsLogical = Selector && (*Selector == 6 || *Selector == 7 || *Selector == 8);
  }
  bool IsMove = Text.startswith("BSTART.TLSU TMOV,") && !IsSharedNDToCube;
  if (IsLogical || IsMove) {
    if (Text.contains("B.SUBVIEW") &&
        (Dimensions.ValidRowReg || Dimensions.ValidColReg ||
         Dimensions.PhysicalColReg))
      return None;
    size_t Binding = Text.find("B.IOT");
    if (Binding == StringRef::npos)
      return None;
    StringRef Sources = Text.drop_front(Binding + strlen("B.IOT")).ltrim();
    MachineOperand *Left = nullptr;
    const char *After = parseAsmOperand(&MI, Sources.data(), Left);
    if (!After || !Left || !Left->isReg())
      return None;
    LinxV5::TileDescriptor Result = WithDimensions(LinxV5::TileDescriptor{
        *DataType, *Layout, *ValidRow, *ValidCol, *PhysicalCol, *SizeCode});
    if (Text.contains("B.ASSEMBLE") &&
        (Result.Layout == LinxV5Op::ArgFormat::CUBE_M16 ||
         Result.Layout == LinxV5Op::ArgFormat::CUBE_M32)) {
      if (Result.ValidRowReg || Result.ValidColReg)
        return None;
      size_t Modifier = Text.find("B.ASSEMBLE");
      StringRef Fields = Text.drop_front(Modifier + strlen("B.ASSEMBLE"));
      for (unsigned Field = 0; Field != 4; ++Field)
        Fields = Fields.split(',').second;
      Fields = Fields.split('\n').first.trim();
      unsigned WriterSize = 0;
      if (Fields.startswith("${")) {
        auto Value = getInlineAsmOperandImmediate(
            MI, Text, Fields.data() - Text.data() + Fields.find(':'));
        if (!Value)
          return None;
        WriterSize = *Value;
      } else if (Fields.getAsInteger(10, WriterSize)) {
        return None;
      }
      if (!WriterSize || WriterSize > Result.SizeCode)
        return None;
      unsigned Rows = Result.Layout == LinxV5Op::ArgFormat::CUBE_M16 ? 16 : 32;
      uint64_t WriterBytes = uint64_t{Rows} * Result.ValidCol *
                             LinxV5::getTileDataTypeBits(Result.DataType) / 8;
      if (Result.ValidRow != Rows ||
          WriterBytes != (uint64_t{1} << (WriterSize + 6)))
        return None;
      Result.ValidCol *= 1u << (Result.SizeCode - WriterSize);
      Result.PhysicalCol = Result.ValidCol;
    }
    if (IsMove) {
      auto Source = resolveTileDescriptor(*MI.getParent(), MI.getIterator(),
                                          Left->getReg(), Active);
      if (!Source || Source->DataType != Result.DataType ||
          Source->Layout != Result.Layout)
        return None;
      if (!Text.contains("B.SUBVIEW") &&
          (Source->ValidCol != Result.ValidCol ||
           Source->ValidRow != Result.ValidRow ||
           Source->SizeCode != Result.SizeCode ||
           Source->ValidColReg != Result.ValidColReg ||
           Source->ValidRowReg != Result.ValidRowReg ||
           Source->ValidColMerge != Result.ValidColMerge ||
           Source->ValidColDef != Result.ValidColDef ||
           Source->ValidRowMerge != Result.ValidRowMerge ||
           Source->ValidRowDef != Result.ValidRowDef))
        return None;
      Result.PredicateBasisType = Source->PredicateBasisType;
      return checkedTileDescriptor(Result);
    }
    MachineOperand *Right = nullptr;
    if (!parseAsmOperand(&MI, skipSeparator(After), Right) || !Right ||
        !Right->isReg())
      return None;
    auto Writer = Result;
    Writer.ValidCol = *ValidCol;
    if (Text.contains("B.ASSEMBLE")) {
      unsigned Rows = Result.Layout == LinxV5Op::ArgFormat::CUBE_M16 ? 16 : 32;
      uint64_t Bytes = uint64_t{Rows} * Writer.ValidCol *
                       LinxV5::getTileDataTypeBits(Writer.DataType) / 8;
      if (Bytes < 128 || !isPowerOf2_64(Bytes))
        return None;
      Writer.SizeCode = Log2_64(Bytes) - 6;
    }
    auto Descriptor = getLogicalTileDescriptor(
        MI, Writer, Left->getReg(), Right->getReg(), Active, Absent);
    if (!Descriptor)
      return None;
    Descriptor->ValidCol = Result.ValidCol;
    Descriptor->PhysicalCol = Result.PhysicalCol;
    Descriptor->SizeCode = Result.SizeCode;
    return checkedTileDescriptor(*Descriptor);
  }
  return checkedTileDescriptor(WithDimensions(LinxV5::TileDescriptor{
      *DataType, *Layout, *ValidRow, *ValidCol, *PhysicalCol, *SizeCode}));
}

static Optional<LinxV5::TileDescriptor> getDefinedTileDescriptor(
    MachineInstr &MI, Register Reg,
    DescriptorResolutionContext &Active, bool *Absent) {
  auto CheckDescriptor = [&](LinxV5::TileDescriptor Descriptor,
                             MachineInstr *Producer = nullptr) {
    Descriptor.Core4Placement |= MI.getParent()
                                     ->getParent()
                                     ->getSubtarget<LinxV5Subtarget>()
                                     .enableCore4Smt2Placement();
    return checkedTileDescriptor(Descriptor, Producer);
  };
  if (MI.getOpcode() == LinxV5::PseudoV5GMOV)
    return resolveTileDescriptor(*MI.getParent(), MI.getIterator(),
                                 MI.getOperand(5).getReg(), Active);
  if (MI.getOpcode() == LinxV5::PseudoV5SharedS2L)
    return resolveTileDescriptor(*MI.getParent(), MI.getIterator(),
                                 MI.getOperand(3).getReg(), Active);
  if (MI.getOpcode() == LinxV5::PseudoV5SharedL2S)
    return resolveTileDescriptor(*MI.getParent(), MI.getIterator(),
                                 MI.getOperand(5).getReg(), Active);
  if (MI.getOpcode() == LinxV5::PseudoLocalTileABISeed)
    return CheckDescriptor(LinxV5::TileDescriptor{
        static_cast<unsigned>(MI.getOperand(5).getImm()),
        static_cast<unsigned>(MI.getOperand(6).getImm()),
        static_cast<unsigned>(MI.getOperand(3).getImm()),
        static_cast<unsigned>(MI.getOperand(2).getImm()),
        static_cast<unsigned>(MI.getOperand(4).getImm()),
        static_cast<unsigned>(MI.getOperand(1).getImm()), false});

  if ((MI.getOpcode() == LinxV5::PseudoTCOPYDesc ||
       MI.getOpcode() == LinxV5::PseudoPCOPYDesc)) {
    auto Dimension = [&](unsigned Index, Register &DimensionReg,
                         const MachineInstr *&Definition,
                         const MachineBasicBlock *&Merge) -> unsigned {
      const MachineOperand &Operand = MI.getOperand(Index);
      if (Operand.isImm())
        return Operand.getImm();
      if (auto Constant = getStaticTileDimensionRegister(
              *MI.getParent(), MI.getIterator(), Operand.getReg()))
        return *Constant;
      auto Value = resolveDimensionValue(*MI.getParent(), MI.getIterator(),
                                         Operand.getReg());
      if (!Value)
        report_fatal_error("cannot resolve Local tile COPY dimension value");
      DimensionReg = Value->Reg;
      Definition = Value->Definition;
      Merge = Value->Merge;
      return 0;
    };
    LinxV5::TileDescriptor Result;
    Result.DataType = MI.getOperand(6).getImm();
    Result.Layout = MI.getOperand(7).getImm();
    Result.SizeCode = MI.getOperand(1).getImm();
    Result.PEMask = LinxV5::getTileCopyPEMask(MI);
    Result.PackedPredicate = MI.getOpcode() == LinxV5::PseudoPCOPYDesc;
    Result.ValidCol = Dimension(3, Result.ValidColReg, Result.ValidColDef,
                                Result.ValidColMerge);
    Result.ValidRow = Dimension(4, Result.ValidRowReg, Result.ValidRowDef,
                                Result.ValidRowMerge);
    Result.PhysicalCol =
        Dimension(5, Result.PhysicalColReg, Result.PhysicalColDef,
                  Result.PhysicalColMerge);
    auto Descriptor = CheckDescriptor(Result);
    if (Descriptor.Layout == LinxV5Op::ArgFormat::CUBE_M16 ||
        Descriptor.Layout == LinxV5Op::ArgFormat::CUBE_M32) {
      auto Source = resolveTileDescriptor(*MI.getParent(), MI.getIterator(),
                                          MI.getOperand(2).getReg(), Active,
                                          Absent);
      if (!Source)
        return None;
      Descriptor.PredicateBasisType = Source->PredicateBasisType;
    }
    return Descriptor;
  }

  if (MI.getOpcode() == LinxV5::PseudoTCMP_Row_SizeI ||
      MI.getOpcode() == LinxV5::PseudoTCMP_SizeI) {
    // The pseudo retains source layout for typed copies; MC encodes the
    // TCMP operation view with Layout=0 as required by the ISA.
    if (MI.getOperand(1).getReg() == LinxV5::R0 &&
        MI.getOperand(3).getReg() == LinxV5::R0 &&
        (MI.getOperand(6).getImm() == LinxV5Op::ArgFormat::CUBE_M16 ||
         MI.getOperand(6).getImm() == LinxV5Op::ArgFormat::CUBE_M32)) {
      LinxV5::TileDescriptor Result{
          LinxV5Op::DataType::U8,
          static_cast<unsigned>(MI.getOperand(6).getImm()),
          static_cast<unsigned>(MI.getOperand(2).getImm()),
          static_cast<unsigned>(MI.getOperand(4).getImm()), 1,
          static_cast<unsigned>(MI.getOperand(7).getImm())};
      Result.PredicateBasisType = MI.getOperand(5).getImm();
      return CheckDescriptor(Result);
    }
    if (MI.getOperand(1).getReg() != LinxV5::R0 ||
        MI.getOperand(3).getReg() != LinxV5::R0 ||
        MI.getOperand(6).getImm() != 0)
      return None;
    unsigned Rows = MI.getOperand(2).getImm();
    unsigned Cols = MI.getOperand(4).getImm();
    unsigned DType = MI.getOperand(5).getImm();
    unsigned PhysicalCols = MI.getOpcode() == LinxV5::PseudoTCMP_Row_SizeI
                                ? MI.getOperand(11).getImm()
                                : Cols;
    bool U32Row =
        Rows == 1 && DType == LinxV5Op::DataType::U32 &&
        ((PhysicalCols == 128 && (Cols == 32 || Cols == 128)) ||
         (PhysicalCols == 2048 && Cols == 2048));
    bool F32Tile = DType == LinxV5Op::DataType::FP32 &&
                   PhysicalCols == 32 && Cols == 32 &&
                   (Rows == 1 || Rows == 16);
    if (!U32Row && !F32Tile)
      return None;
    return CheckDescriptor(LinxV5::TileDescriptor{
        LinxV5Op::DataType::U8, LinxV5Op::ArgFormat::NORM, Rows, Cols,
        PhysicalCols, static_cast<unsigned>(MI.getOperand(7).getImm()), true});
  }

  if (MI.getOpcode() == LinxV5::PseudoTMOV_SizeI) {
    LinxV5::TileDescriptor Descriptor{
        static_cast<unsigned>(MI.getOperand(7).getImm()),
        static_cast<unsigned>(MI.getOperand(10).getImm()),
        0, 0, 0, static_cast<unsigned>(MI.getOperand(8).getImm())};
    for (unsigned I = 0; I != 3; ++I) {
      Descriptor.DimensionRegs[I] = MI.getOperand(1 + I * 2).getReg();
      Descriptor.DimensionImms[I] = MI.getOperand(2 + I * 2).getImm();
    }
    Descriptor.HasRuntimeDimensions = llvm::any_of(
        Descriptor.DimensionRegs,
        [](Register Reg) { return Reg != LinxV5::R0; });
    if (Descriptor.HasRuntimeDimensions)
      Descriptor.RuntimeDimensionProducer = &MI;
    if (!Descriptor.HasRuntimeDimensions) {
      Descriptor.ValidCol = Descriptor.DimensionImms[0];
      Descriptor.ValidRow = Descriptor.DimensionImms[1];
      Descriptor.PhysicalCol = Descriptor.DimensionImms[2];
    }
    return CheckDescriptor(Descriptor);
  }

  if (MI.getOpcode() == LinxV5::PseudoMGATHER_MASK_SizeI) {
    if (MI.getOperand(1).getReg() != LinxV5::R0 ||
        MI.getOperand(3).getReg() != LinxV5::R0)
      return None;
    unsigned ValidCol = MI.getOperand(2).getImm();
    return CheckDescriptor(LinxV5::TileDescriptor{
        static_cast<unsigned>(MI.getOperand(5).getImm()),
        static_cast<unsigned>(MI.getOperand(10).getImm()),
        static_cast<unsigned>(MI.getOperand(4).getImm()), ValidCol, ValidCol,
        static_cast<unsigned>(MI.getOperand(7).getImm())});
  }

  if (MI.getOpcode() == LinxV5::PseudoMGATHER_GPR_Masked_SizeI) {
    if (!MI.getOperand(1).isReg() || MI.getOperand(1).getReg() != LinxV5::R0 ||
        !MI.getOperand(3).isReg() || MI.getOperand(3).getReg() != LinxV5::R0)
      return None;
    // TLSU operands carry LB0 (columns) before LB1 (rows), unlike the
    // elementwise arithmetic pseudos below. Omitted LB2 defaults to LB0.
    unsigned ValidCol = MI.getOperand(2).getImm();
    return CheckDescriptor(LinxV5::TileDescriptor{
        static_cast<unsigned>(MI.getOperand(5).getImm()),
        static_cast<unsigned>(MI.getOperand(7).getImm()),
        static_cast<unsigned>(MI.getOperand(4).getImm()), ValidCol, ValidCol,
        static_cast<unsigned>(MI.getOperand(8).getImm())});
  }

  if (MI.getOpcode() == LinxV5::PseudoTLOAD_noDsrc_noDdst ||
      MI.getOpcode() == LinxV5::PseudoTLOAD_noDsrc_Ddst ||
      MI.getOpcode() == LinxV5::PseudoTLOAD_Dsrc_noDdst ||
      MI.getOpcode() == LinxV5::PseudoTLOAD_Dsrc_Ddst) {
    if (!MI.getOperand(1).isReg() || MI.getOperand(1).getReg() != LinxV5::R0 ||
        !MI.getOperand(3).isReg() || MI.getOperand(3).getReg() != LinxV5::R0 ||
        !MI.getOperand(5).isReg() || MI.getOperand(5).getReg() != LinxV5::R0)
      return None;
    unsigned LayoutOperand =
        (MI.getOpcode() == LinxV5::PseudoTLOAD_Dsrc_noDdst ||
         MI.getOpcode() == LinxV5::PseudoTLOAD_Dsrc_Ddst)
            ? 10
            : 9;
    unsigned Layout = MI.getOperand(LayoutOperand).getImm();
    if (Layout == LinxV5Op::ArgFormat::ND2M32)
      Layout = LinxV5Op::ArgFormat::CUBE_M32;
    else if (Layout == LinxV5Op::ArgFormat::ND2M16)
      Layout = LinxV5Op::ArgFormat::CUBE_M16;
    else if (Layout != LinxV5Op::ArgFormat::NORM &&
             Layout != LinxV5Op::ArgFormat::CUBE_M32 &&
             Layout != LinxV5Op::ArgFormat::CUBE_M16 &&
             Layout != LinxV5Op::ArgFormat::ND2N8)
      return None;
    return CheckDescriptor(LinxV5::TileDescriptor{
        static_cast<unsigned>(MI.getOperand(7).getImm()), Layout,
        static_cast<unsigned>(MI.getOperand(4).getImm()),
        static_cast<unsigned>(MI.getOperand(2).getImm()),
        static_cast<unsigned>(MI.getOperand(6).getImm()),
        static_cast<unsigned>(MI.getOperand(8).getImm())});
  }

  if (MI.getOpcode() == LinxV5::PseudoTLOADSpillDesc)
    return CheckDescriptor(LinxV5::TileDescriptor{
        static_cast<unsigned>(MI.getOperand(14).getImm()),
        static_cast<unsigned>(MI.getOperand(15).getImm()),
        static_cast<unsigned>(MI.getOperand(12).getImm()),
        static_cast<unsigned>(MI.getOperand(11).getImm()),
        static_cast<unsigned>(MI.getOperand(13).getImm()),
        static_cast<unsigned>(MI.getOperand(16).getImm())}, &MI);

  if (MI.getOpcode() == LinxV5::PseudoTReloadDesc)
    return CheckDescriptor(LinxV5::getTileSpillDescriptor(MI), &MI);

  switch (MI.getOpcode()) {
  case LinxV5::PseudoTADD_Masked_SizeI:
  case LinxV5::PseudoTSUB_Masked_SizeI:
  case LinxV5::PseudoTBinary_SizeI:
  case LinxV5::PseudoTSEL_Row_SizeI:
  case LinxV5::PseudoTSEL_SizeI:
  case LinxV5::PseudoTSEL_GPR_SizeI:
  case LinxV5::PseudoTEXPANDS_Row_SizeI:
  case LinxV5::PseudoTEXPANDS_SizeI:
  case LinxV5::PseudoTLEA_SizeI:
  case LinxV5::PseudoTCI_EW_Row_SizeI:
  case LinxV5::PseudoTCI_EW_SizeI: {
    if (!MI.getOperand(1).isReg() || MI.getOperand(1).getReg() != LinxV5::R0 ||
        !MI.getOperand(3).isReg() || MI.getOperand(3).getReg() != LinxV5::R0)
      return None;
    unsigned ValidRow = MI.getOperand(2).getImm();
    unsigned ValidCol = MI.getOperand(4).getImm();
    unsigned DataType = MI.getOperand(5).getImm();
    if (MI.getOpcode() == LinxV5::PseudoTLEA_SizeI) {
      // TLEA names the index dtype but publishes signed/unsigned B64 byte
      // displacements. A copy must preserve the result descriptor.
      if (DataType == LinxV5Op::DataType::S32 ||
          DataType == LinxV5Op::DataType::S64)
        DataType = LinxV5Op::DataType::S64;
      else if (DataType == LinxV5Op::DataType::U32 ||
               DataType == LinxV5Op::DataType::U64)
        DataType = LinxV5Op::DataType::U64;
      else
        return None;
    }
    unsigned Layout = MI.getOperand(6).getImm();
    unsigned SizeCode = MI.getOperand(7).getImm();
    // These pseudos omit LB2 under the common destination-shape contract.
    // Capacity supplies additional physical rows, never extra columns.
    unsigned PhysicalCol = ValidCol;
    switch (MI.getOpcode()) {
    case LinxV5::PseudoTCI_EW_Row_SizeI:
      PhysicalCol = MI.getOperand(10).getImm();
      break;
    case LinxV5::PseudoTSEL_Row_SizeI:
      PhysicalCol = MI.getOperand(11).getImm();
      break;
    case LinxV5::PseudoTEXPANDS_Row_SizeI:
      PhysicalCol = MI.getOperand(9).getImm();
      break;
    default:
      break;
    }
    LinxV5::TileDescriptor Result{
        DataType, Layout, ValidRow, ValidCol, PhysicalCol, SizeCode};
    if (MI.getOpcode() == LinxV5::PseudoTBinary_SizeI) {
      unsigned Selector = MI.getOperand(10).getImm();
      if (Selector == LinxV5Op::TileOPTEPL::TAND ||
          Selector == LinxV5Op::TileOPTEPL::TOR ||
          Selector == LinxV5Op::TileOPTEPL::TXOR)
        return getLogicalTileDescriptor(MI, Result, MI.getOperand(8).getReg(),
                                        MI.getOperand(9).getReg(), Active,
                                        Absent);
    }
    return CheckDescriptor(Result);
  }
  default:
    break;
  }
  if (MI.isInlineAsm()) {
    if (auto Descriptor = getInlineAsmTileDescriptor(MI, Reg, Active, Absent))
      return Descriptor;
    return getLegacyInlineAsmTileDescriptor(MI, Reg, Active);
  }
  return None;
}

bool LinxV5::followsKnownNoReturnCall(const MachineBasicBlock &MBB) {
  const MachineBasicBlock *Current = &MBB;
  SmallPtrSet<const MachineBasicBlock *, 4> Seen;
  while (Seen.insert(Current).second) {
    for (const MachineInstr &MI : reverse(*Current)) {
      if (!MI.isCall())
        continue;
      for (const MachineOperand &MO : MI.operands()) {
        if (!MO.isSymbol())
          continue;
        StringRef Name = MO.getSymbolName();
        return Name == "abort" || Name == "__assert_fail";
      }
      return false;
    }
    if (Current->pred_size() != 1)
      return false;
    Current = *Current->pred_begin();
  }
  return false;
}

static Optional<LinxV5::TileDescriptor> resolveTileDescriptorImpl(
    MachineBasicBlock &MBB, MachineBasicBlock::iterator Before, Register Reg,
    DescriptorResolutionContext &Active, bool *Absent) {
  if (Absent)
    *Absent = false;
  DescriptorPosition Key{&MBB, Before == MBB.end() ? nullptr : &*Before, Reg};
  if (is_contained(Active, Key)) {
    ++Active.Cycles;
    if (Absent)
      *Absent = true;
    return None;
  }
  Active.push_back(Key);

  for (MachineInstr &MI : reverse(make_range(MBB.begin(), Before))) {
    if (!MI.definesRegister(Reg))
      continue;
    Optional<LinxV5::TileDescriptor> Result;
    if (MI.isImplicitDef()) {
      if (Absent)
        *Absent = true;
    } else if (MI.getOpcode() == TargetOpcode::COPY)
      Result = resolveTileDescriptor(MBB, MI.getIterator(),
                                     MI.getOperand(1).getReg(), Active, Absent);
    else
      Result = getDefinedTileDescriptor(MI, Reg, Active, Absent);
    Active.pop_back();
    return Result;
  }

  Optional<LinxV5::TileDescriptor> Joined;
  for (MachineBasicBlock *Pred : MBB.predecessors()) {
    // Some C library declarations in freestanding TileOP headers omit the
    // noreturn attribute. The generated CFG then contains a synthetic return
    // edge after the standard non-returning failure routines. That edge is
    // unreachable and must not contribute a stale Tile descriptor to a join.
    if (LinxV5::followsKnownNoReturnCall(*Pred))
      continue;
    bool IncomingAbsent = false;
    Optional<LinxV5::TileDescriptor> Incoming =
        resolveTileDescriptor(*Pred, Pred->end(), Reg, Active, &IncomingAbsent);
    if (!Incoming && IncomingAbsent)
      continue;
    if (!Incoming) {
      Active.pop_back();
      return None;
    }
    if (Joined && !(*Joined == *Incoming))
      LinxV5::reportTileDescriptorError(
          MBB,
          "conflicting Local tile descriptors at COPY/PHI control-flow join");
    Joined = *Incoming;
  }
  Active.pop_back();
  if (!Joined && Absent && !MBB.pred_empty())
    *Absent = true;
  return Joined;
}

static Optional<LinxV5::TileDescriptor> resolveTileDescriptor(
    MachineBasicBlock &MBB, MachineBasicBlock::iterator Before, Register Reg,
    DescriptorResolutionContext &Active, bool *Absent) {
  if (Active.VirtualSSA && Reg.isVirtual()) {
    MachineInstr *Definition = MBB.getParent()->getRegInfo().getVRegDef(Reg);
    if (!Definition || Definition->isImplicitDef()) {
      if (Absent)
        *Absent = true;
      return None;
    }
    DescriptorPosition Position{Definition->getParent(), Definition, Reg};
    auto Cached = Active.Cache.find(Position);
    if (Cached != Active.Cache.end()) {
      if (Absent)
        *Absent = Cached->second.Absent;
      return Cached->second.Descriptor;
    }
    if (is_contained(Active, Position)) {
      ++Active.Cycles;
      if (Absent)
        *Absent = true;
      return None;
    }
    unsigned Cycles = Active.Cycles;
    bool ResultAbsent = false;
    Active.push_back(Position);
    Optional<LinxV5::TileDescriptor> Result;
    if (Definition->isCopy()) {
      Result = resolveTileDescriptor(*Definition->getParent(),
                                     Definition->getIterator(),
                                     Definition->getOperand(1).getReg(), Active,
                                     &ResultAbsent);
    } else if (Definition->isPHI()) {
      for (unsigned I = 1; I < Definition->getNumOperands(); I += 2) {
        bool Missing = false;
        auto Incoming = resolveTileDescriptor(
            *Definition->getParent(), Definition->getIterator(),
            Definition->getOperand(I).getReg(), Active, &Missing);
        if (!Incoming && Missing)
          continue;
        if (!Incoming || (Result && !(*Result == *Incoming))) {
          Active.pop_back();
          return None;
        }
        Result = Incoming;
      }
      if (!Result)
        ResultAbsent = true;
    } else {
      Result = getDefinedTileDescriptor(*Definition, Reg, Active, &ResultAbsent);
    }
    Active.pop_back();
    if (Cycles == Active.Cycles)
      Active.Cache.insert({Position, {Result, ResultAbsent}});
    if (Absent)
      *Absent = ResultAbsent;
    return Result;
  }
  DescriptorPosition Key{&MBB, Before == MBB.end() ? nullptr : &*Before, Reg};
  auto Cached = Active.Cache.find(Key);
  if (Cached != Active.Cache.end()) {
    if (Absent)
      *Absent = Cached->second.Absent;
    return Cached->second.Descriptor;
  }
  unsigned Cycles = Active.Cycles;
  bool ResultAbsent = false;
  auto Result =
      resolveTileDescriptorImpl(MBB, Before, Reg, Active, &ResultAbsent);
  if (Cycles == Active.Cycles)
    Active.Cache.insert({Key, {Result, ResultAbsent}});
  if (Absent)
    *Absent = ResultAbsent;
  return Result;
}

LinxV5::TileDescriptor
LinxV5::getTileRegDescriptor(MachineBasicBlock &MBB,
                             MachineBasicBlock::iterator MBBI,
                             MCRegister Reg) {
  DescriptorResolutionContext Active;
  Optional<TileDescriptor> Descriptor =
      resolveTileDescriptor(MBB, MBBI, Reg, Active);
  if (!Descriptor && Active.UnsupportedCooperativeGroupM)
    reportTileDescriptorError(
        MBB, Twine("cannot lower Local tile COPY/PHI of a cooperative "
                   "TMATMUL result with group_M=") +
                 Twine(*Active.UnsupportedCooperativeGroupM) +
                 ": per-PE result shape or participation is not uniform");
  if (!Descriptor)
    reportTileDescriptorError(
        MBB, "cannot prove a complete Local tile descriptor for COPY/PHI");
  return *Descriptor;
}

Optional<LinxV5::TileDescriptor>
LinxV5::tryGetTileRegDescriptor(MachineBasicBlock &MBB,
                                MachineBasicBlock::iterator MBBI,
                                MCRegister Reg) {
  DescriptorResolutionContext Active;
  return resolveTileDescriptor(MBB, MBBI, Reg, Active);
}

Optional<LinxV5::TileDescriptor>
LinxV5::tryGetVirtualTileDescriptor(MachineFunction &MF, Register Reg) {
  DescriptorResolutionContext Active;
  Active.VirtualSSA = true;
  return resolveTileDescriptor(MF.front(), MF.front().begin(), Reg, Active);
}

static bool instructionClobbersPhysReg(const MachineInstr &MI, Register Reg,
                                       const TargetRegisterInfo &TRI) {
  if (MI.definesRegister(Reg, &TRI))
    return true;
  return llvm::any_of(MI.operands(), [&](const MachineOperand &MO) {
    return MO.isRegMask() && MO.clobbersPhysReg(Reg);
  });
}

bool LinxV5::runtimeDimensionsReachCopy(
    const TileDescriptor &Descriptor, MachineBasicBlock &Target,
    MachineBasicBlock::iterator Before, const TargetRegisterInfo &TRI,
    bool RepairLiveness) {
  MachineInstr *Producer = Descriptor.RuntimeDimensionProducer;
  if (!Producer || Producer->getParent()->getParent() != Target.getParent())
    return false;
  SmallVector<MachineOperand *, 16> UsesWithStaleKills;
  SmallVector<std::pair<MachineBasicBlock *, Register>, 16> NewLiveIns;
  for (Register Reg : Descriptor.DimensionRegs) {
    if (!Reg || Reg == LinxV5::R0)
      continue;
    auto RecordUse = [&](MachineOperand &MO) {
      if (MO.isReg() && MO.isUse() && MO.getReg() &&
          TRI.regsOverlap(MO.getReg(), Reg) && MO.isKill())
        UsesWithStaleKills.push_back(&MO);
    };
    for (MachineOperand &MO : Producer->operands())
      RecordUse(MO);
    auto Scan = [&](MachineBasicBlock::iterator Begin,
                    MachineBasicBlock::iterator End) {
      for (MachineInstr &MI : llvm::make_range(Begin, End)) {
        if (instructionClobbersPhysReg(MI, Reg, TRI))
          return false;
        for (MachineOperand &MO : MI.operands())
          RecordUse(MO);
      }
      return true;
    };
    MachineBasicBlock *Start = Producer->getParent();
    MachineBasicBlock::iterator ProducerIt(Producer);
    if (Start == &Target) {
      bool ProducerBeforeCopy = false;
      for (auto It = Start->begin(); It != Before; ++It)
        ProducerBeforeCopy |= &*It == Producer;
      if (!ProducerBeforeCopy || !Scan(std::next(ProducerIt), Before))
        return false;
      continue;
    }
    if (!Scan(std::next(ProducerIt), Start->end()))
      return false;
    SmallVector<MachineBasicBlock *, 8> Work(1, &Target);
    SmallPtrSet<MachineBasicBlock *, 16> Visited;
    bool ReachedProducer = false;
    while (!Work.empty()) {
      MachineBasicBlock *MBB = Work.pop_back_val();
      if (!Visited.insert(MBB).second)
        continue;
      if (MBB == &Target) {
        if (!Scan(MBB->begin(), Before))
          return false;
      } else if (!Scan(MBB->begin(), MBB->end())) {
        return false;
      }
      NewLiveIns.emplace_back(MBB, Reg);
      if (MBB->pred_empty())
        return false;
      for (MachineBasicBlock *Pred : MBB->predecessors()) {
        if (Pred == Start)
          ReachedProducer = true;
        else
          Work.push_back(Pred);
      }
    }
    if (!ReachedProducer)
      return false;
  }
  if (RepairLiveness) {
    for (MachineOperand *MO : UsesWithStaleKills)
      MO->setIsKill(false);
    for (auto &LiveIn : NewLiveIns)
      if (!LiveIn.first->isLiveIn(LiveIn.second))
        LiveIn.first->addLiveIn(LiveIn.second);
  }
  return true;
}

bool LinxV5::enableBFIOpt() { return EnableBFIOpt; }

LinxV5InstrInfo::LinxV5InstrInfo(LinxV5Subtarget &STI)
    : LinxV5GenInstrInfo(LinxV5::ADJCALLSTACKDOWN, LinxV5::ADJCALLSTACKUP),
      STI(STI) {}

bool LinxV5InstrInfo::isSchedulingBoundary(const MachineInstr &MI,
                                           const MachineBasicBlock *MBB,
                                           const MachineFunction &MF) const {
  if (TargetInstrInfo::isSchedulingBoundary(MI, MBB, MF))
    return true;

  if (LinxV5::isTileOp(MI))
    return true;

  if (MI.getOpcode() == LinxV5::SYNC_CORE)
    return true;

  if (MF.getSubtarget<LinxV5Subtarget>().isSIMT() &&
      MI.modifiesRegister(LinxV5::SIMT_P, STI.getRegisterInfo()))
    return true;

  return false;
}

MachineBasicBlock::iterator
LinxV5InstrInfo::getFirstInsertionPoint(MachineBasicBlock &MBB) const {
  MachineBasicBlock::iterator I = TargetInstrInfo::getFirstInsertionPoint(MBB);
  if (!MBB.getParent()->getSubtarget<LinxV5Subtarget>().isSIMT())
    return I;

  while (I != MBB.end()) {
    unsigned Opc = I->getOpcode();
    if (Opc != LinxV5::LinxV5PseudoCopy2P &&
        Opc != LinxV5::LinxV5PseudoCopy2PTerm)
      break;
    ++I;
  }
  return I;
}

unsigned LinxV5InstrInfo::isLoadFromStackSlot(const MachineInstr &MI,
                                              int &FrameIndex) const {
  switch (MI.getOpcode()) {
  default:
    return 0;
  // LinxV5's instructions.
  case LinxV5::LBI:
  case LinxV5::LHI:
  case LinxV5::LWI:
  case LinxV5::LDI:
  case LinxV5::LBUI:
  case LinxV5::LHUI:
  case LinxV5::LWUI:
    break;
  }

  if (MI.getOperand(1).isFI() && MI.getOperand(2).isImm() &&
      MI.getOperand(2).getImm() == 0) {
    FrameIndex = MI.getOperand(1).getIndex();
    return MI.getOperand(0).getReg();
  }

  return 0;
}

unsigned LinxV5InstrInfo::isStoreToStackSlot(const MachineInstr &MI,
                                             int &FrameIndex) const {
  switch (MI.getOpcode()) {
  default:
    return 0;
  case LinxV5::SBI:
  case LinxV5::SHI:
  case LinxV5::SWI:
  case LinxV5::SDI:
    break;
  }

  if (MI.getOperand(1).isFI() && MI.getOperand(2).isImm() &&
      MI.getOperand(2).getImm() == 0) {
    FrameIndex = MI.getOperand(1).getIndex();
    return MI.getOperand(0).getReg();
  }

  return 0;
}

void LinxV5InstrInfo::copyPhysReg(MachineBasicBlock &MBB,
                                  MachineBasicBlock::iterator MBBI,
                                  const DebugLoc &DL, MCRegister DstReg,
                                  MCRegister SrcReg, bool KillSrc) const {
  if (SrcReg == LinxV5::Tile_ACC1 || DstReg == LinxV5::Tile_ACC1)
    report_fatal_error("could not copy phys `acc' reg, please manually copy it "
                       "to vec tile reg by blk_acccvt()/TCVT()");
  if (LinxV5::Shared_ABSRegClass.contains(SrcReg) ||
      LinxV5::Shared_ABSRegClass.contains(DstReg))
    report_fatal_error(
        "cannot copy a Shared register: Shared handles have no MOVR/copy "
        "instruction; use B.IOS to publish or keep the handle in Shared_ABS");
  auto *TRI =
      MBB.getParent()->getSubtarget<LinxV5Subtarget>().getRegisterInfo();
  auto &MRI = MBB.getParent()->getRegInfo();
  // Shared tile handles and Local tiles are different architectural register
  // files.  A generic COPY between them must not be lowered to TCOPY/TMOV:
  // those operations have Local tile operands only.  Shared<->Local transfers
  // are represented by the explicit V5 shared intrinsics and their dedicated
  // pseudos instead.
  if ((isLocalTileReg(MRI, DstReg) && isSharedTileReg(MRI, SrcReg)) ||
      (isSharedTileReg(MRI, DstReg) && isLocalTileReg(MRI, SrcReg)))
    report_fatal_error("cannot copy between LinxV5 Local tiles and Shared tile handles");
  if (MBB.getParent()->getSubtarget<LinxV5Subtarget>().isSIMT()) {
    assert(!LinxV5::GRRegClass.contains(DstReg) && "must reduce inst!");
    assert(!(LinxV5::SIMTCGSLRegClass.contains(DstReg) &&
             !TRI->isUniformReg(MRI, SrcReg, false)) &&
           "invalid copy VecReg to ScalarReg!");
    unsigned RegSize = 0;
    RegSize = LinxV5::getUseRegSize(MBB, MBBI, DstReg);
    if (RegSize && LinxV5::SIMTCGSLRegClass.contains(DstReg))
      BuildMI(MBB, MBBI, DL, get(LinxV5::SIMT_ORI_SCAR), DstReg)
          .addImm(LinxV5::getSIMTDstTypeFromSize(RegSize))
          .addReg(SrcReg, getKillRegState(KillSrc))
          .addImm(LinxV5::getSIMTSrcTypeFromSize(RegSize))
          .addImm(0);
    else if (RegSize && LinxV5::SIMTCGVLRegClass.contains(DstReg))
      BuildMI(MBB, MBBI, DL, get(LinxV5::SIMT_MOV), DstReg)
          .addImm(LinxV5::getSIMTDstTypeFromSize(RegSize))
          .addReg(SrcReg, getKillRegState(KillSrc))
          .addImm(LinxV5::getSIMTSrcTypeFromSize(RegSize));
    else {
      // dead copy, no user
      if (LinxV5::SIMTCGSLRegClass.contains(DstReg))
        BuildMI(MBB, MBBI, DL, get(LinxV5::SIMT_ORI_SCAR), DstReg)
            .addImm(LinxV5::getSIMTDstTypeFromSize(
                LinxV5::SIMTRegSize::SIMT_REG_SIZE_W))
            .addReg(SrcReg, getKillRegState(KillSrc))
            .addImm(LinxV5::getSIMTSrcTypeFromSize(
                LinxV5::SIMTRegSize::SIMT_REG_SIZE_W))
            .addImm(0);
      else if (LinxV5::SIMTCGVLRegClass.contains(DstReg))
        BuildMI(MBB, MBBI, DL, get(LinxV5::SIMT_MOV), DstReg)
            .addImm(LinxV5::getSIMTDstTypeFromSize(
                LinxV5::SIMTRegSize::SIMT_REG_SIZE_W))
            .addReg(SrcReg, getKillRegState(KillSrc))
            .addImm(LinxV5::getSIMTSrcTypeFromSize(
                LinxV5::SIMTRegSize::SIMT_REG_SIZE_W));
      else {
        errs() << *MBBI;
        report_fatal_error("unexpected copy");
      }
    }
  } else if (LinxV5::Tile_ABS_CGRegClass.contains(DstReg)) {
    LinxV5::TileDescriptor Descriptor =
        LinxV5::getTileRegDescriptor(MBB, MBBI, SrcReg);
    if (Descriptor.HasRuntimeDimensions) {
      if (!LinxV5::runtimeDimensionsReachCopy(Descriptor, MBB, MBBI, *TRI))
        report_fatal_error(
            "cannot lower a physical COPY with runtime Tile descriptor "
            "registers before reaching-definition proof");
      MachineInstrBuilder Copy =
          BuildMI(MBB, MBBI, DL, get(LinxV5::PseudoTMOV_SizeI), DstReg);
      for (unsigned Dimension = 0; Dimension != 3; ++Dimension)
        Copy.addReg(Descriptor.DimensionRegs[Dimension] == Register()
                        ? LinxV5::R0
                        : Descriptor.DimensionRegs[Dimension])
            .addImm(Descriptor.DimensionImms[Dimension]);
      Copy.addImm(Descriptor.DataType)
          .addImm(Descriptor.SizeCode)
          .addReg(SrcReg, getKillRegState(KillSrc))
          .addImm(Descriptor.Layout)
          .addImm(LinxV5Op::PadValue::Zero)
          .addImm(LinxV5Op::DataType::EMPTY_DataType);
      return;
    }
    auto Copy = BuildMI(MBB, MBBI, DL,
            get(Descriptor.PackedPredicate ? LinxV5::PseudoPCOPYDesc
                                           : LinxV5::PseudoTCOPYDesc),
            DstReg)
        .addImm(Descriptor.SizeCode)
        .addReg(SrcReg, getKillRegState(KillSrc));
    LinxV5::addTileCopyDimensions(Copy, Descriptor);
    Copy.addImm(Descriptor.DataType).addImm(Descriptor.Layout);
    if (Descriptor.PEMask != 0b1111)
      Copy.addImm(Descriptor.PEMask);
  } else {
    BuildMI(MBB, MBBI, DL, get(LinxV5::ORI), DstReg)
        .addReg(SrcReg, getKillRegState(KillSrc))
        .addImm(0);
  }

  return;
}

void LinxV5InstrInfo::storeRegToStackSlot(MachineBasicBlock &MBB,
                                          MachineBasicBlock::iterator I,
                                          Register SrcReg, bool IsKill, int FI,
                                          const TargetRegisterClass *RC,
                                          const TargetRegisterInfo *TRI) const {
  DebugLoc DL;
  if (I != MBB.end())
    DL = I->getDebugLoc();

  MachineFunction *MF = MBB.getParent();
  if ((MF->getInfo<LinxV5MachineFunctionInfo>()->hasLocalTileABICall() ||
       LinxV5::getLocalTileABIInfo(MF->getFunction())) &&
      LinxV5::Tile_ABSRegClass.hasSubClassEq(RC))
    report_fatal_error(
        "linx-local-tile-abi cannot spill a Local Tile payload in an ABI "
        "callee or across its call boundary");
  if (LinxV5::Shared_ABSRegClass.hasSubClassEq(RC))
    report_fatal_error(
        "Shared register spill is required, but Shared spill is not "
        "supported by the current LinxV5 ISA");

  MachineFrameInfo &MFI = MF->getFrameInfo();
  MachineMemOperand *MMO = MF->getMachineMemOperand(
      MachinePointerInfo::getFixedStack(*MF, FI), MachineMemOperand::MOStore,
      MFI.getObjectSize(FI), MFI.getObjectAlign(FI));

  ++NumStoreReg;

  bool IsSIMT = MF->getSubtarget<LinxV5Subtarget>().isSIMT();
  if (IsSIMT) {
    BuildMI(MBB, I, DL, get(LinxV5::PseudoVecSpill))
        .addReg(SrcReg, getKillRegState(IsKill))
        .addImm(0) // RegSizeInBytes, 0 for scalar
        .addFrameIndex(FI)
        .addMemOperand(MMO);
    return;
  }

  if (LinxV5::Tile_ABSRegClass.hasSubClassEq(RC)) {
    ++NumTileSpill;
    // Tile_ABS is a 64-bit handle register class, while the smallest legal
    // tile spill fragment is 128 B. FastRA creates the stack object from the
    // register class width, so establish the tile ABI minimum here before
    // frame layout. TileFixup subsequently derives the actual payload and
    // transport, including numeric encoding for PredicateCell values.
    if (MFI.getObjectSize(FI) < 128) {
      MFI.setObjectSize(FI, 128);
      MFI.setObjectAlignment(FI, Align(256));
    }
    BuildMI(MBB, I, DL, get(LinxV5::PseudoTSpill))
        .addReg(SrcReg, getKillRegState(IsKill))
        .addFrameIndex(FI)
        .addMemOperand(MMO);
  } else {
    BuildMI(MBB, I, DL, get(LinxV5::SDI))
        .addReg(SrcReg, getKillRegState(IsKill))
        .addFrameIndex(FI)
        .addImm(0)
        .addMemOperand(MMO);
  }
}

void LinxV5InstrInfo::loadRegFromStackSlot(
    MachineBasicBlock &MBB, MachineBasicBlock::iterator I, Register DstReg,
    int FI, const TargetRegisterClass *RC,
    const TargetRegisterInfo *TRI) const {

  DebugLoc DL;
  if (I != MBB.end())
    DL = I->getDebugLoc();

  MachineFunction *MF = MBB.getParent();
  if (LinxV5::Shared_ABSRegClass.hasSubClassEq(RC))
    report_fatal_error(
        "Shared register reload is required, but Shared reload is not "
        "supported by the current LinxV5 ISA");

  const MachineFrameInfo &MFI = MF->getFrameInfo();
  MachineMemOperand *MMO = MF->getMachineMemOperand(
      MachinePointerInfo::getFixedStack(*MF, FI), MachineMemOperand::MOLoad,
      MFI.getObjectSize(FI), MFI.getObjectAlign(FI));

  if (!LinxV5::GRRegClass.hasSubClassEq(RC) &&
      !LinxV5::LTRRegClass.hasSubClassEq(RC) &&
      !LinxV5::LURRegClass.hasSubClassEq(RC) &&
      !LinxV5::MixedGPRRegClass.hasSubClassEq(RC) &&
      !LinxV5::MixedGPRNoRARegClass.hasSubClassEq(RC) &&
      !LinxV5::Tile_ABSRegClass.hasSubClassEq(RC) &&
      !LinxV5::SIMTCGVRegClass.hasSubClassEq(RC))
    llvm_unreachable("Can't load this register from stack slot");

  bool IsSIMT = MF->getSubtarget<LinxV5Subtarget>().isSIMT();
  if (IsSIMT) {
    BuildMI(MBB, I, DL, get(LinxV5::PseudoVecReload), DstReg)
        .addImm(0)
        .addFrameIndex(FI)
        .addMemOperand(MMO);
    return;
  }

  if (LinxV5::Tile_ABSRegClass.hasSubClassEq(RC)) {
    ++NumTileReload;
    BuildMI(MBB, I, DL, get(LinxV5::PseudoTReload), DstReg)
        .addFrameIndex(FI)
        .addMemOperand(MMO);
  } else {  // Scalar Regs
    BuildMI(MBB, I, DL, get(LinxV5::LDI), DstReg)
        .addFrameIndex(FI)
        .addImm(0)
        .addMemOperand(MMO);
  }
}

static void generateInt32InstSeq(int64_t Val, LinxV5MatInt::InstSeq &Res) {
  if (Val < 0 && isUInt<12>(-Val)) {
    Res.push_back(LinxV5MatInt::Inst(LinxV5::SUBI, -Val));
    return;
  }

  int64_t Lo12 = (uint64_t)Val & 0xfff;
  int64_t Hi20 = Val >> 12;
  assert(isInt<20>(Hi20) && "unexpected Int32!");

  if (Hi20)
    Res.push_back(LinxV5MatInt::Inst(LinxV5::LUI, int64_t(Hi20)));

  if (Lo12 || Hi20 == 0) {
    Res.push_back(LinxV5MatInt::Inst(LinxV5::ADDI, Lo12));
  }
}

static void generateUInt32InstSeq(uint64_t Val, LinxV5MatInt::InstSeq &Res,
                                  bool ZeroExt) {
  int64_t SVal = (int64_t)((int32_t)Val);

  generateInt32InstSeq(SVal, Res);

  if ((uint64_t)SVal != Val && ZeroExt)
    Res.push_back(LinxV5MatInt::Inst(LinxV5::OR_UW, 0));
}

static int getSymmetricWidth(uint64_t Val) {
  int Width = 32;
  uint64_t UMask = 0xFFFFFFFFFFFFFFFFU;
  uint64_t LMask = 0xFFFFFFFF;
  while ((((Val >> Width) ^ Val) & LMask) != 0) {
    Width--;
    LMask >>= 1;
    UMask >>= 2;
  }
  if ((Val & (~UMask)) == 0)
    return Width;
  else
    return 0;
}

void LinxV5::generateMatIntSeq(int64_t Val, LinxV5MatInt::InstSeq &Res,
                               bool HasFloat) {
  if (isInt<32>(Val)) {
    generateInt32InstSeq(Val, Res);
    return;
  } else if (isUInt<32>(Val)) {
    generateUInt32InstSeq(Val, Res, true);
    return;
  }

  uint64_t Hi32 = (static_cast<uint64_t>(Val) >> 32) & 0xFFFFFFFF;
  uint64_t Lo32 = static_cast<uint64_t>(Val) & 0xFFFFFFFF;
  if (enableBFIOpt() && !HasFloat) {
    // Optimize symmetric 64-bit long const with BFI
    int SymmWidth = getSymmetricWidth(static_cast<uint64_t>(Val));
    if (SymmWidth >= 16 && SymmWidth % 8 == 0) {
      uint64_t NewVal =
          static_cast<uint64_t>(Val) >> static_cast<unsigned>(SymmWidth);
      if (isUInt<32>(NewVal)) {
        generateUInt32InstSeq(NewVal, Res, false);
      } else {
        generateInt32InstSeq(NewVal, Res);
      }
      // HL.BFI directly encodes the inclusive immr/imms endpoints. Copy the
      // low SymmWidth bits into [2*SymmWidth-1:SymmWidth].
      unsigned First = static_cast<unsigned>(SymmWidth);
      unsigned Last = 2u * static_cast<unsigned>(SymmWidth) - 1u;
      Res.push_back(
          LinxV5MatInt::Inst(LinxV5::HL_BFI, (Last << 6) | First));
      return;
    }
  }

  // General 64-bit long const
  int64_t Lo = SignExtend64<13>(Val);
  // addi + subi can only present [-4095, 4095], and present 0 twice.
  // but the full range of 13bit integer is [-4096, 4095].
  // so we pick Lo12 for -4096.
  if (Lo == (-4096)) {
    Lo = SignExtend64<12>(Val);
  }
  Val = (uint64_t)Val - (uint64_t)Lo;
  unsigned Shamt = 0;
  // 0xffffffff7fffffff - (-1) = 0xffffffff80000000 is int32
  if (!isInt<32>(Val)) {
    Shamt = findFirstSet(static_cast<uint64_t>(Val));
    assert(Shamt >= 12 && "unexpected trailing zero amount!");
    Val >>= Shamt;
    if (!isInt<12>(Val) && isInt<20>(Val)) {
      Val = (uint64_t)Val << 12;
      Shamt -= 12;
    }
  }

  generateMatIntSeq(Val, Res, HasFloat);

  if (Shamt)
    Res.push_back(LinxV5MatInt::Inst(LinxV5::SLLI, Shamt));

  if (Lo) {
    if (Lo >= 0)
      Res.push_back(LinxV5MatInt::Inst(LinxV5::ADDI, Lo));
    else
      Res.push_back(LinxV5MatInt::Inst(LinxV5::SUBI, -Lo));
  }
}

unsigned LinxV5::getSIMTDstType(const MVT VT) {
  switch (VT.SimpleTy) {
  case MVT::i8:
    return LinxV5Op::SIMT_INT_DST_REG_TYPE_B;
  case MVT::i16:
    return LinxV5Op::SIMT_INT_DST_REG_TYPE_H;
  case MVT::i32:
    return LinxV5Op::SIMT_INT_DST_REG_TYPE_W;
  case MVT::i64:
    return LinxV5Op::SIMT_INT_DST_REG_TYPE_D;
  default:
    return LinxV5Op::SIMT_INT_DST_REG_TYPE_NONE;
  }
}

unsigned LinxV5::getSIMTSignedSrcType(const MVT VT) {
  switch (VT.SimpleTy) {
  case MVT::i8:
    return LinxV5Op::SIMT_INT_SRC_REG_TYPE_SB;
  case MVT::i16:
    return LinxV5Op::SIMT_INT_SRC_REG_TYPE_SH;
  case MVT::i32:
    return LinxV5Op::SIMT_INT_SRC_REG_TYPE_SW;
  case MVT::i64:
    return LinxV5Op::SIMT_INT_SRC_REG_TYPE_SD;
  default:
    return LinxV5Op::SIMT_INT_SRC_REG_TYPE_NONE;
  }
}

unsigned LinxV5::getSIMTUnsignedSrcType(const MVT VT) {
  switch (VT.SimpleTy) {
  case MVT::i8:
    return LinxV5Op::SIMT_INT_SRC_REG_TYPE_UB;
  case MVT::i16:
    return LinxV5Op::SIMT_INT_SRC_REG_TYPE_UH;
  case MVT::i32:
    return LinxV5Op::SIMT_INT_SRC_REG_TYPE_UW;
  case MVT::i64:
    return LinxV5Op::SIMT_INT_SRC_REG_TYPE_UD;
  default:
    return LinxV5Op::SIMT_INT_SRC_REG_TYPE_NONE;
  }
}

void LinxV5::generateSIMTMatIntSeq(int64_t Val, LinxV5MatInt::SIMTInstSeq &Res,
                                   MVT VT) {
  LinxV5MatInt::InstSeq Seq;
  generateMatIntSeq(Val, Seq, true);
  unsigned DstType = getSIMTDstType(VT);
  unsigned SrcType = getSIMTSignedSrcType(VT);

  for (auto &I : Seq) {
    switch (I.Opc) {
    case LinxV5::LUI:
      Res.push_back(
          LinxV5MatInt::SIMTInst(LinxV5::LUI, DstType, SrcType, I.Imm));
      break;
    case LinxV5::ADDI:
      Res.push_back(LinxV5MatInt::SIMTInst(LinxV5::SIMT_ADDI_SCAR, DstType,
                                           SrcType, I.Imm));
      break;
    case LinxV5::SUBI:
      Res.push_back(LinxV5MatInt::SIMTInst(LinxV5::SIMT_SUBI_SCAR, DstType,
                                           SrcType, I.Imm));
      break;
    case LinxV5::OR_UW:
      if (VT == MVT::i64) {
        Res.back().DstType = getSIMTDstType(MVT::i32);
        Res.push_back(LinxV5MatInt::SIMTInst(LinxV5::SIMT_ICVT_U322U64, DstType,
                                             getSIMTUnsignedSrcType(MVT::i32),
                                             I.Imm));
      }
      break;
    case LinxV5::SLLI:
      Res.push_back(LinxV5MatInt::SIMTInst(LinxV5::SIMT_SLLI_SCAR, DstType,
                                           SrcType, I.Imm));
      break;
    default:
      report_fatal_error("unrecognized MatInt Opcode!");
    }
  }
}

void LinxV5InstrInfo::movImm(MachineBasicBlock &MBB,
                             MachineBasicBlock::iterator MBBI,
                             const DebugLoc &DL, Register DstReg, uint64_t Val,
                             MachineInstr::MIFlag Flag) const {
  int64_t Imm = (int64_t)Val;

  LinxV5MatInt::InstSeq Seq;
  Register SrcReg = LinxV5::R0;
  LinxV5::generateMatIntSeq(Imm, Seq, false);

  for (LinxV5MatInt::Inst &I : Seq) {
    if (I.Opc == LinxV5::LUI) {
      BuildMI(MBB, MBBI, DL, get(I.Opc), DstReg).addImm(I.Imm).setMIFlag(Flag);
    } else if (I.Opc == LinxV5::OR_UW) {
      BuildMI(MBB, MBBI, DL, get(I.Opc), DstReg)
          .addReg(LinxV5::R0)
          .addReg(SrcReg)
          .addImm(I.Imm)
          .setMIFlag(Flag);
    } else {
      BuildMI(MBB, MBBI, DL, get(I.Opc), DstReg)
          .addReg(SrcReg)
          .addImm(I.Imm)
          .setMIFlag(Flag);
    }

    SrcReg = DstReg;
  }
}

// The contents of values added to Cond are not examined outside of
// LinxV5InstrInfo, giving us flexibility in what to push to it. For LinxV5, we
// push BranchOpcode, Reg1, Reg2.
static void parseCondBranch(MachineInstr &LastInst, MachineBasicBlock *&Target,
                            SmallVectorImpl<MachineOperand> &Cond) {
  // Block ends with fall-through condbranch.
  assert(LastInst.getDesc().isConditionalBranch() &&
         "Unknown conditional branch");
  Target = LastInst.getOperand(2).getMBB();
  Cond.push_back(MachineOperand::CreateImm(LastInst.getOpcode()));
  Cond.push_back(LastInst.getOperand(0));
  Cond.push_back(LastInst.getOperand(1));
}

bool LinxV5InstrInfo::analyzeBranch(MachineBasicBlock &MBB,
                                    MachineBasicBlock *&TBB,
                                    MachineBasicBlock *&FBB,
                                    SmallVectorImpl<MachineOperand> &Cond,
                                    bool AllowModify) const {
  // FIX ME: when simt ready here.
  if (STI.isSIMT())
    return true;

  TBB = FBB = nullptr;
  Cond.clear();

  // If the block has no terminators, it just falls into the block after it.
  MachineBasicBlock::iterator I = MBB.getLastNonDebugInstr();
  if (I == MBB.end() || !isUnpredicatedTerminator(*I))
    return false;

  // Count the number of terminators and find the first unconditional or
  // indirect branch.
  MachineBasicBlock::iterator FirstUncondOrIndirectBr = MBB.end();
  int NumTerminators = 0;
  for (auto J = I.getReverse();
       J != MBB.rend() && (J->isDebugInstr() || isUnpredicatedTerminator(*J));
       J++) {
    if (J->isDebugInstr())
      continue;
    NumTerminators++;
    if (J->getDesc().isUnconditionalBranch() ||
        J->getDesc().isIndirectBranch()) {
      FirstUncondOrIndirectBr = J.getReverse();
    }
  }

  // If AllowModify is true, we can erase any terminators after
  // FirstUncondOrIndirectBR.
  if (AllowModify && FirstUncondOrIndirectBr != MBB.end()) {
    while (std::next(FirstUncondOrIndirectBr) != MBB.end()) {
      std::next(FirstUncondOrIndirectBr)->eraseFromParent();
      NumTerminators--;
    }
    I = FirstUncondOrIndirectBr;
  }

  // We can't handle blocks that end in an indirect branch.
  if (I->getDesc().isIndirectBranch())
    return true;

  // We can't handle blocks with more than 2 terminators.
  if (NumTerminators > 2)
    return true;

  // Handle a single unconditional branch.
  if (NumTerminators == 1 && I->getDesc().isUnconditionalBranch()) {
    TBB = getBranchDestBlock(*I);
    return false;
  }

  // Handle a single conditional branch.
  if (NumTerminators == 1 && I->getDesc().isConditionalBranch()) {
    if (I->getOpcode() == LinxV5::PseudoBRCondCARG) {
      TBB = I->getOperand(0).getMBB();
      Cond.push_back(MachineOperand::CreateImm(I->getOpcode()));
      return false;
    }
    parseCondBranch(*I, TBB, Cond);
    return false;
  }

  // Handle a conditional branch followed by an unconditional branch.
  if (NumTerminators == 2 && std::prev(I)->getDesc().isConditionalBranch() &&
      I->getDesc().isUnconditionalBranch()) {
    if (std::prev(I)->getOpcode() == LinxV5::PseudoBRCondCARG) {
      TBB = std::prev(I)->getOperand(0).getMBB();
      Cond.push_back(
          MachineOperand::CreateImm(std::prev(I)->getOpcode()));
    } else {
      parseCondBranch(*std::prev(I), TBB, Cond);
    }
    FBB = getBranchDestBlock(*I);
    return false;
  }

  // Otherwise, we can't handle this.
  return true;
}

unsigned LinxV5InstrInfo::removeBranch(MachineBasicBlock &MBB,
                                       int *BytesRemoved) const {
  if (BytesRemoved)
    *BytesRemoved = 0;
  MachineBasicBlock::iterator I = MBB.getLastNonDebugInstr();
  if (I == MBB.end())
    return 0;

  if (!I->getDesc().isUnconditionalBranch() &&
      !I->getDesc().isConditionalBranch())
    return 0;

  // Remove the branch.
  if (BytesRemoved)
    *BytesRemoved += getInstSizeInBytes(*I);
  I->eraseFromParent();

  I = MBB.end();
  if (I == MBB.begin())
    return 1;
  --I;
  if (!I->getDesc().isConditionalBranch())
    return 1;

  // Remove the branch.
  if (BytesRemoved)
    *BytesRemoved += getInstSizeInBytes(*I);
  I->eraseFromParent();
  return 2;
}

// Inserts a branch into the end of the specific MachineBasicBlock, returning
// the number of instructions inserted.
unsigned LinxV5InstrInfo::insertBranch(
    MachineBasicBlock &MBB, MachineBasicBlock *TBB, MachineBasicBlock *FBB,
    ArrayRef<MachineOperand> Cond, const DebugLoc &DL, int *BytesAdded) const {
  if (BytesAdded)
    *BytesAdded = 0;

  // Shouldn't be a fall through.
  assert(TBB && "insertBranch must not be told to insert a fallthrough");
  assert((Cond.size() == 3 || Cond.size() == 1 || Cond.size() == 0) &&
         "LinxV5 branch conditions have two components!");

  // Unconditional branch.
  if (Cond.empty()) {
    MachineInstr &MI = *BuildMI(&MBB, DL, get(LinxV5::PseudoBR)).addMBB(TBB);
    if (BytesAdded)
      *BytesAdded += getInstSizeInBytes(MI);
    return 1;
  }

  // Either a one or two-way conditional branch.
  unsigned Opc = static_cast<unsigned>(Cond[0].getImm());
  MachineInstr *CondMI;
  if (Cond.size() == 1) {
    assert(Opc == LinxV5::PseudoBRCondCARG &&
           "single-operand condition must be PseudoBRCondCARG");
    CondMI = BuildMI(&MBB, DL, get(Opc)).addMBB(TBB).getInstr();
  } else {
    CondMI = BuildMI(&MBB, DL, get(Opc))
                 .add(Cond[1])
                 .add(Cond[2])
                 .addMBB(TBB)
                 .getInstr();
  }
  if (BytesAdded)
    *BytesAdded += getInstSizeInBytes(*CondMI);

  // One-way conditional branch.
  if (!FBB)
    return 1;

  // Two-way conditional branch.
  MachineInstr &MI = *BuildMI(&MBB, DL, get(LinxV5::PseudoBR)).addMBB(FBB);
  if (BytesAdded)
    *BytesAdded += getInstSizeInBytes(MI);
  return 2;
}

bool LinxV5InstrInfo::reverseBranchCondition(
    SmallVectorImpl<MachineOperand> &Cond) const {
  assert((Cond.size() == 1 || Cond.size() == 3) &&
         "Invalid branch condition!");
  if (Cond.size() == 1) {
    assert(Cond[0].getImm() == LinxV5::PseudoBRCondCARG &&
           "single-operand condition must be PseudoBRCondCARG");
    return true;
  }
  Cond[0].setImm(getOppositeOpcode(Cond[0].getImm()));
  return false;
}

MachineBasicBlock *
LinxV5InstrInfo::getBranchDestBlock(const MachineInstr &MI) const {
  assert(MI.getDesc().isBranch() && "Unexpected opcode!");
  // The branch target is always the last operand.
  unsigned NumOp = MI.getNumExplicitOperands();
  return MI.getOperand(NumOp - 1).getMBB();
}

unsigned LinxV5InstrInfo::getInstSizeInBytes(const MachineInstr &MI) const {
  unsigned Opcode = MI.getOpcode();

  switch (Opcode) {
  default:
    return get(Opcode).getSize();
  case TargetOpcode::EH_LABEL:
  case TargetOpcode::IMPLICIT_DEF:
  case TargetOpcode::KILL:
  case TargetOpcode::DBG_VALUE:
    return 0;
  case TargetOpcode::INLINEASM:
  case TargetOpcode::INLINEASM_BR: {
    const MachineFunction &MF = *MI.getParent()->getParent();
    const auto &TM = static_cast<const LinxV5TargetMachine &>(MF.getTarget());
    return getInlineAsmLength(MI.getOperand(0).getSymbolName(),
                              *TM.getMCAsmInfo());
  }
  }
}

bool LinxV5InstrInfo::isAsCheapAsAMove(const MachineInstr &MI) const {
  const unsigned Opcode = MI.getOpcode();
  switch (Opcode) {
  default:
    break;
  case LinxV5::PseudoVBXCONST: {
    if (DisableConstCheap) {
      break;
    } else {
      return true;
    }
  }
  case LinxV5::ADDI:
  case LinxV5::ORI:
  case LinxV5::XORI:
  case LinxV5::SUBI:
    return (MI.getOperand(1).isReg() &&
            MI.getOperand(1).getReg() == LinxV5::R0) ||
           (MI.getOperand(2).isImm() && MI.getOperand(2).getImm() == 0);
  }
  return MI.isAsCheapAsAMove();
}

// Remat instruction hoist is not performed in the MachineLICM phase.
bool LinxV5InstrInfo::isHoistRemat(const MachineInstr &MI) const {
  return false;
}

bool LinxV5InstrInfo::isReallyTriviallyReMaterializable(
    const MachineInstr &MI) const {
  switch (MI.getOpcode()) {
  case LinxV5::SIMT_ADD:
  case LinxV5::L_ADD_LI:
  case LinxV5::SIMT_ADDI_SCAR:
  case LinxV5::LUI:
    return true;
  default:
    return false;
  }
}

Optional<DestSourcePair>
LinxV5InstrInfo::isCopyInstrImpl(const MachineInstr &MI) const {
  if (MI.isMoveReg())
    return DestSourcePair{MI.getOperand(0), MI.getOperand(1)};
  return None;
}

bool LinxV5InstrInfo::verifyInstruction(const MachineInstr &MI,
                                        StringRef &ErrInfo) const {
  const MCInstrInfo *MCII = STI.getInstrInfo();
  MCInstrDesc const &Desc = MCII->get(MI.getOpcode());

  const MachineRegisterInfo &MRI = MI.getParent()->getParent()->getRegInfo();
  if (MI.getOpcode() == LinxV5::PseudoTCI_EW_Row_SizeI ||
      MI.getOpcode() == LinxV5::PseudoTCI_EW_SizeI) {
    unsigned Type = MI.getOperand(5).getImm();
    if (Type != LinxV5Op::DataType::S16 &&
        Type != LinxV5Op::DataType::S32 &&
        Type != LinxV5Op::DataType::S64 &&
        Type != LinxV5Op::DataType::U16 &&
        Type != LinxV5Op::DataType::U32 &&
        Type != LinxV5Op::DataType::U64) {
      ErrInfo = "TCI requires S16/S32/S64/U16/U32/U64";
      return false;
    }
  }
  auto rejectCrossFileCopy = [&](Register Dst, Register Src) {
    return (isLocalTileReg(MRI, Dst) && isSharedTileReg(MRI, Src)) ||
           (isSharedTileReg(MRI, Dst) && isLocalTileReg(MRI, Src));
  };
  if (MI.isCopy() && MI.getNumExplicitOperands() >= 2 &&
      MI.getOperand(0).isReg() && MI.getOperand(1).isReg() &&
      rejectCrossFileCopy(MI.getOperand(0).getReg(),
                          MI.getOperand(1).getReg())) {
    ErrInfo = "copy between LinxV5 Local tile and Shared tile handle";
    return false;
  }
  if ((MI.getOpcode() == LinxV5::PseudoTCOPY ||
       (MI.getOpcode() == LinxV5::PseudoTCOPYDesc ||
        MI.getOpcode() == LinxV5::PseudoPCOPYDesc)) &&
      MI.getOperand(0).isReg() && MI.getOperand(2).isReg()) {
    Register Dst = MI.getOperand(0).getReg();
    Register Src = MI.getOperand(2).getReg();
    if (!isLocalTileReg(MRI, Dst) || !isLocalTileReg(MRI, Src)) {
      ErrInfo = "PseudoTCOPY requires Local tile source and destination";
      return false;
    }
  }

  for (auto &OI : enumerate(Desc.operands())) {
    unsigned OpType = OI.value().OperandType;
    if (OpType >= LinxV5Op::OPERAND_FIRST_LinxV5_IMM &&
        OpType <= LinxV5Op::OPERAND_LAST_LinxV5_IMM) {
      const MachineOperand &MO = MI.getOperand(OI.index());
      if (MO.isImm()) {
        int64_t Imm = MO.getImm();
        bool Ok;
        switch (OpType) {
        case LinxV5Op::OPERAND_UIMM2:
          Ok = isUInt<2>(Imm);
          break;
        case LinxV5Op::OPERAND_UIMM3:
          Ok = isUInt<3>(Imm);
          break;
        case LinxV5Op::OPERAND_UIMM3_64:
          Ok = Imm >= 1 && Imm <= 8;
          break;
        case LinxV5Op::OPERAND_UIMM4:
          Ok = isUInt<4>(Imm);
          break;
        case LinxV5Op::OPERAND_UIMM5:
          Ok = isUInt<5>(Imm);
          break;
        case LinxV5Op::OPERAND_UIMM5_32:
          Ok = isUInt<5>(Imm-1);
          break;
        case LinxV5Op::OPERAND_UIMM6:
          Ok = isUInt<6>(Imm);
          break;
        case LinxV5Op::OPERAND_UIMM6_64:
          Ok = Imm >= 1 && Imm <= 64;
          break;
        case LinxV5Op::OPERAND_UIMM7:
          Ok = isUInt<7>(Imm);
          break;
        case LinxV5Op::OPERAND_SIMM3:
          Ok = isInt<3>(Imm);
          break;
        case LinxV5Op::OPERAND_SIMM4:
          Ok = isInt<4>(Imm);
          break;
        case LinxV5Op::OPERAND_SIMM5:
          Ok = isInt<5>(Imm);
          break;
        case LinxV5Op::OPERAND_SIMM6:
          Ok = isInt<6>(Imm);
          break;
        case LinxV5Op::OPERAND_SIMM7:
          Ok = isInt<7>(Imm);
          break;
        case LinxV5Op::OPERAND_SIMM8:
          Ok = isInt<8>(Imm);
          break;
        case LinxV5Op::OPERAND_SIMM9:
          Ok = isInt<9>(Imm);
          break;
        case LinxV5Op::OPERAND_SIMM10:
          Ok = isInt<10>(Imm);
          break;
        case LinxV5Op::OPERAND_SIMM11:
          Ok = isInt<11>(Imm);
          break;
        case LinxV5Op::OPERAND_NOT_SIMM12:
          Ok = !isInt<12>(Imm);
          break;
        case LinxV5Op::OPERAND_UIMM12:
          Ok = isUInt<12>(Imm);
          break;
        case LinxV5Op::OPERAND_SIMM12:
          Ok = isInt<12>(Imm);
          break;
        case LinxV5Op::OPERAND_UIMM16:
          Ok = isUInt<16>(Imm);
          break;
        case LinxV5Op::OPERAND_UIMM17:
          Ok = isUInt<17>(Imm);
          break;
        case LinxV5Op::OPERAND_UIMM24:
          Ok = isUInt<24>(Imm);
          break;
        case LinxV5Op::OPERAND_SIMM64:
          Ok = isInt<64>(Imm);
          break;
        case LinxV5Op::OPERAND_UIMM20:
          Ok = isUInt<20>(Imm);
          break;
        case LinxV5Op::OPERAND_SIMM20:
          Ok = isInt<20>(Imm);
          break;
        case LinxV5Op::OPERAND_SIMM32:
          Ok = isInt<32>(Imm);
          break;
        case LinxV5Op::OPERAND_UIMMLOG2XLEN:
          if (STI.getTargetTriple().isArch64Bit())
            Ok = isUInt<6>(Imm);
          else
            Ok = isUInt<5>(Imm);
          break;
        default:
          llvm_unreachable("Unexpected operand type");
        }
        if (!Ok) {
          ErrInfo = "Invalid immediate";
          return false;
        }
      }
    }
  }

  return true;
}

const TargetRegisterClass *
LinxV5InstrInfo::getRegClass(const MCInstrDesc &MCID, unsigned OpNum,
                             const TargetRegisterInfo *TRI,
                             const MachineFunction &MF) const {
  if (LinxV5II::isTileOp(MCID.TSFlags)) {
    if (OpNum >= MCID.getNumOperands()) {
      return &LinxV5::GRNoR0RegClass;
    }
  }
  return TargetInstrInfo::getRegClass(MCID, OpNum, TRI, MF);
}

bool LinxV5InstrInfo::areMemAccessesTriviallyDisjoint(
    const MachineInstr &MIa, const MachineInstr &MIb) const {
  assert(MIa.mayLoadOrStore() && "MIa must be a load or store.");
  assert(MIb.mayLoadOrStore() && "MIb must be a load or store.");
  return false;
}

std::pair<unsigned, unsigned>
LinxV5InstrInfo::decomposeMachineOperandsTargetFlags(unsigned TF) const {
  const unsigned Mask = LinxV5II::MO_DIRECT_FLAG_MASK;
  return std::make_pair(TF & Mask, TF & ~Mask);
}

ArrayRef<std::pair<unsigned, const char *>>
LinxV5InstrInfo::getSerializableDirectMachineOperandTargetFlags() const {
  using namespace LinxV5II;
  static const std::pair<unsigned, const char *> TargetFlags[] = {
      {MO_CALL, "linx-call"},           {MO_TPCREL, "linx-tpcrel"},
      {MO_TPREL_LO, "linx-tprel-lo"},   {MO_TPREL_HI, "linx-tprel-hi"},
      {MO_TPCREL_LO, "linx-tpcrel-lo"}, {MO_TPCREL_HI, "linx-tpcrel-hi"},
      {MO_TPREL, "linx-tprel"}};
  return makeArrayRef(TargetFlags);
}

unsigned LinxV5InstrInfo::getExtendedOpcode(unsigned OpBefore,
                                            unsigned Ext) const {
  if (Ext == 0) return OpBefore;
  unsigned OpAfter = LinxV5InstrExtensionMap[OpBefore][Ext - 1];
  assert(OpAfter != LinxV5::INSTRUCTION_LIST_END &&
         "Can not get the extended opcode for instruction which has no "
         "extension type!");
  return OpAfter;
}

#define OPPOSITE(Cond, Oppo)                                                   \
  {LinxV5::SETC_##Cond##_BR, LinxV5::SETC_##Oppo##_BR},                        \
      {LinxV5::SETC_##Cond##_SW_BR, LinxV5::SETC_##Oppo##_SW_BR},              \
      {LinxV5::SETC_##Cond##_UW_BR, LinxV5::SETC_##Oppo##_UW_BR}, {            \
    LinxV5::SETC_##Cond##I_BR, LinxV5::SETC_##Oppo##I_BR                       \
  }

static DenseMap<unsigned, unsigned> OppositeConditionInstrMap = {
    OPPOSITE(EQ, NE), OPPOSITE(NE, EQ),   OPPOSITE(LT, GE),
    OPPOSITE(GE, LT), OPPOSITE(LTU, GEU), OPPOSITE(GEU, LTU)
};
#undef OPPOSITE

unsigned LinxV5InstrInfo::getOppositeOpcode(unsigned Op) const {
  auto I = OppositeConditionInstrMap.find(Op);
  assert(I != OppositeConditionInstrMap.end() && "unknown condition opcode!");
  return I->second;
}
