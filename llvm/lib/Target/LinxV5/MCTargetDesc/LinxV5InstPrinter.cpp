//===-- LinxV5InstPrinter.cpp - Convert LinxV5 MCInst to asm syntax ------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This class prints an LinxV5 MCInst to a .s file.
//
//===----------------------------------------------------------------------===//

#include "LinxV5InstPrinter.h"
#include "LinxV5BaseInfo.h"
#include "LinxV5FPATR.h"
#include "LinxV5MCExpr.h"
#include "LinxV5TileMacroCatalog.h"
#include "MCTargetDesc/LinxV5CompressInst.h"
#include "MCTargetDesc/LinxV5TileMacroReport.h"
#include "llvm/ADT/SmallString.h"
#include "llvm/ADT/Optional.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/MC/MCAsmInfo.h"
#include "llvm/MC/MCExpr.h"
#include "llvm/MC/MCInst.h"
#include "llvm/MC/MCInstrInfo.h"
#include "llvm/MC/MCRegisterInfo.h"
#include "llvm/MC/MCSubtargetInfo.h"
#include "llvm/MC/MCSymbol.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/ErrorHandling.h"
#include "llvm/Support/FormattedStream.h"
#include "llvm/Support/raw_ostream.h"
#include <cctype>
#include <unordered_map>

using namespace llvm;

#define DEBUG_TYPE "asm-printer"

// Include the auto-generated portion of the assembly writer.
#define PRINT_ALIAS_INSTR
#include "LinxV5GenAsmWriter.inc"

static cl::opt<bool>
    NoAliases("linxv5-no-aliases",
              cl::desc("Disable the emission of assembler pseudo instructions"),
              cl::init(false), cl::Hidden);

static bool DisableTileMacros = false;

bool llvm::useLinxV5TileMacroAliases() {
  return !NoAliases && !DisableTileMacros;
}

bool LinxV5InstPrinter::applyTargetSpecificCLOption(StringRef Opt) {
  if (Opt == "no-tile-macros") {
    DisableTileMacros = true;
    return true;
  }
  return false;
}

static cl::opt<bool>
    ArchRegNames("linxv5-arch-reg-names",
                 cl::desc("Print architectural register names rather than the "
                          "ABI names (such as r1 instead of sp)"),
                 cl::init(false), cl::Hidden);

static Optional<unsigned> getCubeTileOp(const MCInst &MI) {
  if (MI.getOpcode() == LinxV5::BSTART_CUBE && MI.getNumOperands() >= 2 &&
      MI.getOperand(1).isImm())
    return MI.getOperand(1).getImm();
  switch (MI.getOpcode()) {
  case LinxV5::BSTART_TMATMUL:
    return LinxV5Op::TileOPCUBE::MAMULB;
  case LinxV5::BSTART_TMATMUL_BIAS:
    return LinxV5Op::TileOPCUBE::MAMULBAC;
  case LinxV5::BSTART_TMATMUL_ACC:
    return LinxV5Op::TileOPCUBE::MAMULB_ACC;
  case LinxV5::BSTART_TMATMULMX:
    return LinxV5Op::TileOPCUBE::MAMULBMX;
  case LinxV5::BSTART_TMATMULMX_BIAS:
    return LinxV5Op::TileOPCUBE::MAMULBMXAC;
  case LinxV5::BSTART_TMATMULMX_ACC:
    return LinxV5Op::TileOPCUBE::MAMULBMX_ACC;
  case LinxV5::BSTART_TGEMV:
    return LinxV5Op::TileOPCUBE::TGEMV;
  case LinxV5::BSTART_TGEMV_BIAS:
    return LinxV5Op::TileOPCUBE::TGEMV_BIAS;
  case LinxV5::BSTART_TGEMV_ACC:
    return LinxV5Op::TileOPCUBE::TGEMV_ACC;
  case LinxV5::BSTART_TGEMVMX:
    return LinxV5Op::TileOPCUBE::TGEMVMX;
  case LinxV5::BSTART_TGEMVMX_BIAS:
    return LinxV5Op::TileOPCUBE::TGEMVMX_BIAS;
  case LinxV5::BSTART_TGEMVMX_ACC:
    return LinxV5Op::TileOPCUBE::TGEMVMX_ACC;
  default:
    return None;
  }
}

void LinxV5InstPrinter::printInst(const MCInst *MI, uint64_t Address,
                                  StringRef Annot, const MCSubtargetInfo &STI,
                                  raw_ostream &O) {
  if (MI->getOpcode() == LinxV5::B_VIEW_SRC0 ||
      MI->getOpcode() == LinxV5::B_VIEW_SRC1 ||
      MI->getOpcode() == LinxV5::B_VIEW_DST) {
    bool Dest = MI->getOpcode() == LinxV5::B_VIEW_DST;
    O << "\tB.VIEW\t" << (Dest ? "Dst" :
        MI->getOpcode() == LinxV5::B_VIEW_SRC0 ? "Src0" : "Src1") << ", [";
    for (unsigned A = 0; A < 2; ++A) {
      bool Expand = MI->getOperand(A + 2).getImm();
      if (A)
        O << ", ";
      if (!Expand || MI->getOperand(A).getReg() != LinxV5::R0)
        printRegName(O, MI->getOperand(A).getReg());
      if (Expand)
        O << ':';
    }
    O << ']';
    if (MI->getOperand(4).getImm())
      O << (Dest ? ", INIT" : ".T");
    if (Dest && MI->getOperand(5).getImm())
      O << ", LAST";
    printAnnotation(O, Annot);
    return;
  }
  // PTO-ISA #236 union tracking: BSTART.CUBE Matrix functions reinterpret
  // the following B.DATR PadValueOrByteId[1:0] as CCTRL. The disassembler
  // feeds instructions sequentially through this printer, so remember
  // whether the current bundle head is a CUBE Matrix operation. Any other
  // BSTART or the bundle terminator (BSTOP) leaves the CUBE context.
  if (Optional<unsigned> CubeTileOp = getCubeTileOp(*MI)) {
    // TileOPCUBE functions 0-2/4-6 (TMATMUL family) and 16-18/20-22 (TGEMV
    // family) are the Matrix operations whose B.DATR PadValueOrByteId is
    // the CCTRL union; the operand order is (DataType, TileOP).
    InCUBEHeader = false;
    unsigned Fn = *CubeTileOp;
    InCUBEHeader = (Fn <= 6 && Fn != 3) || (Fn >= 16 && Fn != 19);
  } else if ((LinxV5II::isBSTART(MII.get(MI->getOpcode()).TSFlags) &&
              !LinxV5II::isBlockModifier(
                  MII.get(MI->getOpcode()).TSFlags)) ||
             MI->getOpcode() == LinxV5::BSTOP) {
    InCUBEHeader = false;
  }

  if (MI->getOpcode() == LinxV5::PseudoTileMacroDisasm) {
    // A folded macro represents a complete bundle, so it cannot leave CUBE
    // header state active for the next physical instruction.
    InCUBEHeader = false;
    // Commit output only after the entire macro has been validated; an
    // invalid fold reports a coverage diagnostic and prints a placeholder
    // instead of aborting the disassembly.
    SmallString<256> Macro;
    raw_svector_ostream MacroOS(Macro);
    if (!printTileMacroDisasm(MI, STI, MacroOS)) {
      LinxV5::reportInvalidTileOpMacro(Address);
      O << "\t<incomplete TileOp macro>";
      printAnnotation(O, Annot);
      return;
    }
    O << '\t' << Macro;
    printAnnotation(O, Annot);
    return;
  }
  // PTO v0.58 reissue: B.IOS prints a source or destination form depending on
  // TSize (0 => "S<id>, mask=...", nonzero => "mask=..., ->S<id><size>").
  if (MI->getOpcode() == LinxV5::B_IOS) {
    printB_IOS(MI, STI, O);
    printAnnotation(O, Annot);
    return;
  }
  if (MI->getOpcode() == LinxV5::B_IO) {
    printB_IOR(MI, STI, O);
    printAnnotation(O, Annot);
    return;
  }
  if (MI->getOpcode() == LinxV5::B_FPATR) {
    printFPATR(MI, O);
    printAnnotation(O, Annot);
    return;
  }
  if (NoAliases || !printAliasInstr(MI, Address, STI, O)) {
    printInstruction(MI, Address, STI, O);
  }
  printAnnotation(O, Annot);
}

void LinxV5InstPrinter::printFPATR(const MCInst *MI, raw_ostream &O) {
  O << "\tB.FPATR\t";
  for (auto Field : enumerate(LinxV5FPATR::getFieldNames())) {
    if (Field.index())
      O << ", ";
    int64_t Value = MI->getOperand(Field.index()).getImm();
    auto ModeNames = LinxV5FPATR::getModeNames(Field.index());
    if (Field.index() == 2) {
      auto Widths = LinxV5FPATR::getGroupWidths();
      if (Value >= 0 && static_cast<uint64_t>(Value) < Widths.size())
        O << Field.value() << '=' << Widths[Value];
      else
        O << "GroupNCode=" << Value;
    } else {
      O << Field.value() << '=';
      if (Value >= 0 && static_cast<uint64_t>(Value) < ModeNames.size() &&
          !ModeNames[Value].empty())
        O << ModeNames[Value];
      else
        O << Value;
    }
  }
}

void LinxV5InstPrinter::printRegName(raw_ostream &O, unsigned RegNo) const {
  O << getRegisterName(RegNo);
}

void LinxV5InstPrinter::printOperand(const MCInst *MI, unsigned OpNo,
                                     const MCSubtargetInfo &STI, raw_ostream &O,
                                     const char *Modifier) {
  assert((!Modifier || Modifier[0] == 0) && "No modifiers supported");
  const MCOperand &MO = MI->getOperand(OpNo);

  if (MO.isReg()) {
    printRegName(O, MO.getReg());
    return;
  }

  if (MO.isImm()) {
    O << MO.getImm();
    return;
  }

  assert(MO.isExpr() && "Unknown operand kind in printOperand");
  MO.getExpr()->print(O, &MAI);
}

void LinxV5InstPrinter::printBranchOperand(const MCInst *MI, uint64_t Address,
                                           unsigned OpNo,
                                           const MCSubtargetInfo &STI,
                                           raw_ostream &O) {
  const MCOperand &MO = MI->getOperand(OpNo);
  // C.SETRET displays the raw halfword count even in objdump address mode.
  if (MI->getOpcode() == LinxV5::C_ADDPC || !MO.isImm())
    return printOperand(MI, OpNo, STI, O);

  if (PrintBranchImmAsAddress) {
    uint64_t Target = Address + MO.getImm();
    O << formatHex(Target);
  } else {
    O << MO.getImm();
  }
}

void LinxV5InstPrinter::printBareBlock(const MCInst *MI, unsigned OpNo,
                                       const MCSubtargetInfo &STI,
                                       raw_ostream &O) {
  const MCOperand &MO = MI->getOperand(OpNo);
  assert(MO.isBareSymbolRef() &&
         "printBareBlock can only print block operands");
  printOperand(MI, OpNo, STI, O);
  O << ".bstart";
}

void LinxV5InstPrinter::printSIMTRegOp(const MCInst *MI, unsigned OpNo,
                          const MCSubtargetInfo &STI, raw_ostream &O) {
  const MCOperand &MO = MI->getOperand(OpNo);
  switch(MI->getOpcode()) {
    default:
      break;
    case LinxV5::SIMT_ADD:
    case LinxV5::SIMT_SUB:
    case LinxV5::SIMT_CSEL:
      if (MO.isImm() && MO.getImm() == 0b11)
        O << ".neg";
      break;
    case LinxV5::SIMT_AND:
    case LinxV5::SIMT_OR:
    case LinxV5::SIMT_XOR:
     if (MO.isImm() && MO.getImm() == 0b11)
        O << ".not";
      break;
  }
}

const char *LinxV5InstPrinter::getRegisterName(unsigned RegNo) {
  return getRegisterName(RegNo, ArchRegNames ? LinxV5::NoRegAltName
                                             : LinxV5::ABIRegAltName);
}

void LinxV5InstPrinter::printLinxV5SrcRType(const MCInst *MI, unsigned OpNo,
                                            const MCSubtargetInfo &STI,
                                            raw_ostream &O) {
  const MCOperand &MO = MI->getOperand(OpNo);

  switch (MI->getOpcode()) {
  default:
    llvm_unreachable("Unsupport Inst for LinxV5 SrcType!");
  case LinxV5::ADD: {
    std::string TypeStr[4] = {"", ".sw", ".uw", ".neg"};
    O << TypeStr[MO.getImm()];
  }
  }
}

void LinxV5InstPrinter::printRegWithSrcRTypeImpl(const MCInst *MI,
                                                 unsigned OpNo,
                                                 const MCSubtargetInfo &STI,
                                                 raw_ostream &O,
                                                 StringRef Asm) {
  unsigned Reg = MI->getOperand(OpNo).getReg();
  O << getRegisterName(Reg) << Asm;
}

void LinxV5InstPrinter::printLinxV5SrcRShamt(const MCInst *MI, unsigned OpNo,
                                             const MCSubtargetInfo &STI,
                                             raw_ostream &O) {
  const MCOperand &MO = MI->getOperand(OpNo);
  if (MO.getImm() != 0)
    O << "<<" << MO.getImm();
}

template <unsigned S>
void LinxV5InstPrinter::printImmShifted(const MCInst *MI, unsigned OpNo,
                                        const MCSubtargetInfo &STI,
                                        raw_ostream &O) {
  int64_t Imm = MI->getOperand(OpNo).getImm();
  O << (Imm << S);
}

template <unsigned S>
void LinxV5InstPrinter::printShamtImmPlus(const MCInst *MI, unsigned OpNo,
                                          const MCSubtargetInfo &STI,
                                          raw_ostream &O) {
  unsigned Imm = MI->getOperand(OpNo).getImm();
  if (Imm + S != 0)
    O << "<<" << (Imm + S);
}

void LinxV5InstPrinter::printShamtImm(const MCInst *MI, unsigned OpNo,
                                      const MCSubtargetInfo &STI,
                                      raw_ostream &O) {
  unsigned Imm = MI->getOperand(OpNo).getImm();
  if (Imm != 0)
    O << "<<" << Imm;
}

void LinxV5InstPrinter::printSIMTIntSrcRegType(const MCInst *MI, unsigned OpNo,
                                               const MCSubtargetInfo &STI,
                                               raw_ostream &O) {

  if (OpNo > 0) {
    auto RegNo = MI->getOperand(OpNo - 1).getReg();
    if (LinxV5MCRegisterClasses[LinxV5::SIMT_TileBaseRegClassID].contains(
            RegNo) ||
        RegNo == LinxV5::SIMT_P)
        return;
  }
  unsigned Imm = MI->getOperand(OpNo).getImm();
  switch (Imm) {
  default:
    O << "unexpected SIMT src register type!";
    break;
  case LinxV5Op::SIMT_INT_SRC_REG_TYPE_UD:
    O << ".ud";
    break;
  case LinxV5Op::SIMT_INT_SRC_REG_TYPE_UW:
    O << ".uw";
    break;
  case LinxV5Op::SIMT_INT_SRC_REG_TYPE_UH:
    O << ".uh";
    break;
  case LinxV5Op::SIMT_INT_SRC_REG_TYPE_UB:
    O << ".ub";
    break;
  case LinxV5Op::SIMT_INT_SRC_REG_TYPE_SD:
    O << ".sd";
    break;
  case LinxV5Op::SIMT_INT_SRC_REG_TYPE_SW:
    O << ".sw";
    break;
  case LinxV5Op::SIMT_INT_SRC_REG_TYPE_SH:
    O << ".sh";
    break;
  case LinxV5Op::SIMT_INT_SRC_REG_TYPE_SB:
    O << ".sb";
    break;
  }
}

void LinxV5InstPrinter::printSIMTFloatSrcRegType(const MCInst *MI,
                                                 unsigned OpNo,
                                                 const MCSubtargetInfo &STI,
                                                 raw_ostream &O) {
  if (OpNo > 0) {
    auto RegNo = MI->getOperand(OpNo - 1).getReg();
    if (LinxV5MCRegisterClasses[LinxV5::SIMT_TileBaseRegClassID].contains(
            RegNo)) {
        O << "unexpected SIMT src register type!";
        return;
    }
  }
  unsigned Imm = MI->getOperand(OpNo).getImm();
  switch (Imm) {
  default:
    O << "unexpected SIMT src register type!";
    break;
  case LinxV5Op::SIMT_FLOAT_SRC_REG_TYPE_FD:
    O << ".fd";
    break;
  case LinxV5Op::SIMT_FLOAT_SRC_REG_TYPE_FS:
    O << ".fs";
    break;
  case LinxV5Op::SIMT_FLOAT_SRC_REG_TYPE_FH:
    O << ".fh";
    break;
  case LinxV5Op::SIMT_FLOAT_SRC_REG_TYPE_FB:
    O << ".fb";
    break;
  case LinxV5Op::SIMT_FLOAT_SRC_REG_TYPE_BF:
    O << ".bf";
    break;
  case LinxV5Op::SIMT_FLOAT_SRC_REG_TYPE_FLB:
    O << ".flb";
    break;
  }
}

void LinxV5InstPrinter::printSIMTDstRegType(const MCInst *MI, unsigned OpNo,
                                            const MCSubtargetInfo &STI,
                                            raw_ostream &O) {
  if (OpNo > 0) {
    auto RegNo = MI->getOperand(OpNo - 1).getReg();
    if (RegNo == LinxV5::SIMT_P)
        return;
  }
  unsigned Imm = MI->getOperand(OpNo).getImm();
  switch (Imm) {
  default:
    O << "unexpected SIMT dst register type!";
    break;
  case LinxV5Op::SIMT_INT_DST_REG_TYPE_D:
    O << ".d";
    break;
  case LinxV5Op::SIMT_INT_DST_REG_TYPE_W:
    O << ".w";
    break;
  case LinxV5Op::SIMT_INT_DST_REG_TYPE_H:
    O << ".h";
    break;
  case LinxV5Op::SIMT_INT_DST_REG_TYPE_B:
    O << ".b";
    break;
  }
}

void LinxV5InstPrinter::printDstRWithArrow(const MCInst *MI, unsigned OpNo,
                                           const MCSubtargetInfo &STI,
                                           raw_ostream &O) {
  unsigned Reg = MI->getOperand(OpNo).getReg();
  O << "\t->" << getRegisterName(Reg);
}

void LinxV5InstPrinter::printGPRPlusImm(const MCInst *MI, unsigned OpNo,
                                           const MCSubtargetInfo &STI,
                                           raw_ostream &O) {
  unsigned Reg = MI->getOperand(OpNo).getReg();
  if (Reg == LinxV5::R0 && MI->getOperand(OpNo + 1).getImm() != 0) {
    return;
  }
  O << getRegisterName(Reg);
}

void LinxV5InstPrinter::printDRImm(const MCInst *MI, unsigned OpNo,
                                   const MCSubtargetInfo &STI, raw_ostream &O) {
  unsigned Imm = MI->getOperand(OpNo).getImm();
  switch (Imm) {
  case 0:
    O << "MR";
    break;
  case 1:
    O << "DR";
    break;
  default:
    return;
  }
}

void LinxV5InstPrinter::printPlusImm17(const MCInst *MI, unsigned OpNo,
                                           const MCSubtargetInfo &STI,
                                           raw_ostream &O) {
  unsigned Imm = MI->getOperand(OpNo).getImm();
  if (Imm == 0) {
    return;
  }
  if (MI->getOperand(OpNo - 1).getReg() == LinxV5::R0) {
    O << Imm;
    return;
  }
  O << "+" << Imm;
}

void LinxV5InstPrinter::printGroupOp(const MCInst *MI, unsigned OpNo,
                                           const MCSubtargetInfo &STI,
                                           raw_ostream &O) {
  unsigned Imm = MI->getOperand(OpNo).getImm();
  assert(Imm <= 0b1 && "Group only can be 0 or 1");
  if (Imm == 1) {
    O << ", last";
  }
}

void LinxV5InstPrinter::printSIMTSrcReg(const MCInst *MI, unsigned OpNo,
                                           const MCSubtargetInfo &STI,
                                           raw_ostream &O) {
  unsigned Reg = MI->getOperand(OpNo).getReg();
  O << getRegisterName(Reg);
}

void LinxV5InstPrinter::printLoopBRegDstRWithArrow(const MCInst *MI, unsigned OpNo,
                                           const MCSubtargetInfo &STI,
                                           raw_ostream &O) {
  unsigned Imm = MI->getOperand(OpNo).getImm();
  O << "\t->lb" << Imm;
}

void LinxV5InstPrinter::printDepSrcReg(const MCInst *MI, unsigned OpNo,
                  const MCSubtargetInfo &STI,raw_ostream &O) {
  unsigned Reg = MI->getOperand(OpNo).getReg();
  if(Reg != 0 && Reg != LinxV5::Dep_DOS0)
    O << getRegisterName(Reg);
}

void LinxV5InstPrinter::printTileSrcReg(const MCInst *MI, unsigned OpNo,
                  const MCSubtargetInfo &STI,raw_ostream &O) {
  const MCOperand &MO = MI->getOperand(OpNo);
  if (MO.isReg()) {
    // Reuse registers have canonical names ending in `.reuse`; the selected
    // B.IOT opcode carries the same lifetime decision in the encoding.
    O << getRegisterName(MO.getReg());
    return;
  }
  // Keep the printer diagnostic rather than aborting when a pseudo expansion
  // supplies an operand of the wrong kind. This is especially useful for
  // generated CUBE bundles, whose source operands are assembled manually.
  printOperand(MI, OpNo, STI, O);
}
void LinxV5InstPrinter::printTileDstReg(const MCInst *MI, unsigned OpNo,
                  const MCSubtargetInfo &STI,raw_ostream &O) {
  unsigned Reg = MI->getOperand(OpNo).getReg();
  O << "\t->" << getRegisterName(Reg);
}

void LinxV5InstPrinter::printGPRWithBracket(const MCInst *MI, unsigned OpNo,
                  const MCSubtargetInfo &STI,raw_ostream &O) {
  unsigned Reg = MI->getOperand(OpNo).getReg();
  O << "<" << getRegisterName(Reg) << ">";
}

void LinxV5InstPrinter::printTileSizeWithBracket(
    const MCInst *MI, unsigned OpNo, const MCSubtargetInfo &STI,
    raw_ostream &O) {
  if (MI->getOperand(OpNo).isExpr()) {
    const MCExpr *Expr = MI->getOperand(OpNo).getExpr();
    O << "<";
    Expr->print(O, &MAI);
    O << ">";
    return;
  }

  static constexpr const char *TileSizes[] = {
      "0B",    "128B", "256B", "512B",  "1KB",   "2KB",  "4KB",
      "8KB",   "16KB", "32KB", "64KB",  "128KB", "256KB"};
  unsigned Imm = MI->getOperand(OpNo).getImm();
  if (Imm < sizeof(TileSizes) / sizeof(TileSizes[0]))
    O << "<" << TileSizes[Imm] << ">";
}

void LinxV5InstPrinter::printPE_MASK(const MCInst *MI, unsigned OpNo,
                    const MCSubtargetInfo &STI, raw_ostream &O) {
  // v5 PE_MASK: 4-bit {PE0,PE1,PE2,PE3}, 1000=PE0..1111=all. Print as
  // "mask=NNNN" binary for readability.
  if (MI->getOperand(OpNo).isImm()) {
    unsigned Imm = MI->getOperand(OpNo).getImm();
    if (STI.getFeatureBits()[LinxV5::FeatureCore4Smt2Placement] && Imm == 0)
      Imm = 0xf;
    O << "mask=" << ((Imm >> 3) & 1) << ((Imm >> 2) & 1) << ((Imm >> 1) & 1) << (Imm & 1);
  }
}

void LinxV5InstPrinter::printSharedTID(const MCInst *MI, unsigned OpNo,
                    const MCSubtargetInfo &STI, raw_ostream &O) {
  // PTO v0.58 reissue: Shared architectural ID prints as "S" followed by the
  // absolute index (S0..S63); no '#' prefix.
  const MCOperand &MO = MI->getOperand(OpNo);
  int64_t Value;
  if (MO.isImm())
    Value = MO.getImm();
  else if (MO.isExpr() && MO.getExpr()->evaluateAsAbsolute(Value))
    ;
  else {
    if (MO.isExpr())
      MO.getExpr()->print(O, &MAI);
    return;
  }
  O << "S" << (Value & 0x3f);
}

void LinxV5InstPrinter::printSharedTIDWithArrow(const MCInst *MI, unsigned OpNo,
                    const MCSubtargetInfo &STI, raw_ostream &O) {
  // PTO v0.58 reissue: destination Shared ID prints as "->S" + index.
  O << "->";
  printSharedTID(MI, OpNo, STI, O);
}

// PTO canonical B.IOR spelling.  B_IO has a fixed four-register encoding;
// Only trailing zero sources may be elided. An interior zero is positional:
// dropping it changes the selectors when this text is assembled again.
void LinxV5InstPrinter::printB_IOR(const MCInst *MI,
                                   const MCSubtargetInfo &STI,
                                   raw_ostream &O) {
  O << "\tB.IOR\t[";
  unsigned LastSource = 3;
  while (LastSource && MI->getOperand(LastSource).getReg() == LinxV5::R0)
    --LastSource;
  bool Printed = false;
  for (unsigned OpNo = 1; OpNo <= LastSource; ++OpNo) {
    unsigned Reg = MI->getOperand(OpNo).getReg();
    if (Printed)
      O << ", ";
    printRegName(O, Reg);
    Printed = true;
  }
  O << "], ";
  unsigned Dst = MI->getOperand(0).getReg();
  if (Dst == LinxV5::R0)
    O << "[]";
  else {
    O << "->";
    printRegName(O, Dst);
  }
}

// PTO v0.58 reissue: print a complete B.IOS binder. TSize=0 selects the
// source form ("B.IOS S17, mask=1111"); a nonzero TSize selects the
// destination form ("B.IOS mask=0011, ->S12<128B>"). Operands:
// 0=SharedTID, 1=PE_MASK, 2=TSize.
void LinxV5InstPrinter::printB_IOS(const MCInst *MI, const MCSubtargetInfo &STI,
                                   raw_ostream &O) {
  unsigned TSize = MI->getOperand(2).getImm();
  O << "\tB.IOS\t";
  if (TSize == 0) {
    // source form
    printSharedTID(MI, 0, STI, O);
    if ((MI->getOperand(0).getImm() & 0x40) == 0)
      O << ".reuse";
    O << ", ";
    printPE_MASK(MI, 1, STI, O);
  } else {
    // destination form
    printPE_MASK(MI, 1, STI, O);
    O << ", ->";
    printSharedTID(MI, 0, STI, O);
    printTileSizeWithBracket(MI, 2, STI, O);
  }
}

void LinxV5InstPrinter::printTSize(const MCInst *MI, unsigned OpNo,
                    const MCSubtargetInfo &STI, raw_ostream &O) {
  // v5 TSize: print as "TSize=N" decimal for round-trip.
  if (MI->getOperand(OpNo).isImm()) {
    O << "TSize=" << MI->getOperand(OpNo).getImm();
  }
}

void LinxV5InstPrinter::printBStartWithoutTargetBrType(
    const MCInst *MI, unsigned OpNo, const MCSubtargetInfo &STI,
    raw_ostream &O) {
  unsigned Imm = MI->getOperand(OpNo).getImm();
  switch (Imm) {
  default:
    O << "unexpected BStart Branch Type!";
    break;
  case LinxV5Op::BranchType::FALL:
    O << "";
    break;
  case LinxV5Op::BranchType::IND:
    O << "IND";
    break;
  case LinxV5Op::BranchType::ICALL:
    O << "ICALL";
    break;
  case LinxV5Op::BranchType::RET:
    O << "RET";
    break;
  }
}

void LinxV5InstPrinter::printBAttrType(const MCInst *MI, unsigned OpNo,
                                       const MCSubtargetInfo &STI,
                                       raw_ostream &O) {
  unsigned Imm = MI->getOperand(OpNo).getImm();
  std::vector<std::string> vec;
  if ((Imm & LinxV5Op::AttrType::TRAP) == LinxV5Op::AttrType::TRAP)
    vec.push_back("TRAP");
  if ((Imm & LinxV5Op::AttrType::ATOMIC) == LinxV5Op::AttrType::ATOMIC)
    vec.push_back("ATOMIC");

  if ((Imm & LinxV5Op::AttrType::AQRL) == LinxV5Op::AttrType::AQRL)
    vec.push_back("AQRL");
  else if ((Imm & LinxV5Op::AttrType::RL) == LinxV5Op::AttrType::RL)
    vec.push_back("RL");
  else if ((Imm & LinxV5Op::AttrType::AQ) == LinxV5Op::AttrType::AQ)
    vec.push_back("AQ");

  if ((Imm & LinxV5Op::AttrType::FAR) == LinxV5Op::AttrType::FAR)
    vec.push_back("FAR");

  for (int i = 0; i < vec.size(); ++i) {
    O << vec[i];
    if (i != vec.size() - 1)
      O << ",";
  }
}

void LinxV5InstPrinter::printBArgFormat(const MCInst *MI, unsigned OpNo,
                                        const MCSubtargetInfo &STI,
                                        raw_ostream &O) {
  unsigned Imm = MI->getOperand(OpNo).getImm();
  switch (Imm) {
#define TRANS(NAME, CODE)                                                      \
  case LinxV5Op::ArgFormat::NAME:                                              \
    O << #NAME;                                                                \
    break;
#include "LinxV5TileTrans.def"
#undef TRANS
  default:
    O << "reserve";
    break;
  }
}

void LinxV5InstPrinter::printSubviewSizeCode(const MCInst *MI, unsigned OpNo,
                                             const MCSubtargetInfo &STI,
                                             raw_ostream &O) {
  // B.SUBVIEW size code 1..12; prints the decimal code. (0/13..15 are
  // reserved and never reach the printer.)
  if (MI->getOperand(OpNo).isImm())
    O << MI->getOperand(OpNo).getImm();
}

void LinxV5InstPrinter::printWriterSizeCode(const MCInst *MI, unsigned OpNo,
                                            const MCSubtargetInfo &STI,
                                            raw_ostream &O) {
  // B.ASSEMBLE writer size code (PTO-ISA #265) 0..12; prints the decimal
  // code.
  if (MI->getOperand(OpNo).isImm())
    O << MI->getOperand(OpNo).getImm();
}

void LinxV5InstPrinter::printCorePEMask(const MCInst *MI, unsigned OpNo,
                                        const MCSubtargetInfo &STI,
                                        raw_ostream &O) {
  O << MI->getOperand(OpNo).getImm();
}

void LinxV5InstPrinter::printRMode(const MCInst *MI, unsigned OpNo,
                                   const MCSubtargetInfo &STI, raw_ostream &O) {
  unsigned Imm = MI->getOperand(OpNo).getImm();
  switch (Imm) {
#define RMODE(NAME, CODE)                                                      \
  case LinxV5Op::RMode::NAME:                                                  \
    O << #NAME;                                                                \
    break;
#include "LinxV5TileRMode.def"
#undef RMODE
  default:
    O << "reserve";
    break;
  }
}

void LinxV5InstPrinter::printPadValue(const MCInst *MI, unsigned OpNo,
                                        const MCSubtargetInfo &STI,
                                        raw_ostream &O) {
  unsigned Imm = MI->getOperand(OpNo).getImm();
  // PTO-ISA #236: inside a BSTART.CUBE Matrix bundle (TMATMUL*/TGEMV*
  // functions) this 2-bit field is the CCTRL union, not padding. Print the
  // semantic CCTRL names so the disassembly cannot be misread as a padding
  // policy. The encoding is shared with PadValue (00 Zero / 01 Max /
  // 10 Min / 11 Null), so re-parsing either spelling round-trips.
  if (InCUBEHeader && MI->getOpcode() == LinxV5::BDATR) {
    switch (Imm) {
    case 0:
      O << "CCTRL.None";
      return;
    case 1:
      O << "CCTRL.RawAccumulator";
      return;
    case 2:
      O << "CCTRL.InternalAccHint";
      return;
    case 3:
      O << "CCTRL.RawAccumulatorInternalAccHint";
      return;
    }
  }
  switch (Imm) {
  case LinxV5Op::PadValue::Zero:
    O << "Zero";
    break;
  case LinxV5Op::PadValue::Max:
    O << "Max";
    break;
  case LinxV5Op::PadValue::Min:
    O << "Min";
    break;
  case LinxV5Op::PadValue::Null:
    O << "Null";
    break;
  default:
    O << "Others";
    break;
  }
}

void LinxV5InstPrinter::printCmpMode(const MCInst *MI, unsigned OpNo,
                                     const MCSubtargetInfo &STI,
                                     raw_ostream &O) {
  unsigned Imm = MI->getOperand(OpNo).getImm();
  switch (Imm) {
  case LinxV5Op::CmpMode::EQ:
    O << "Eq";
    break;
  case LinxV5Op::CmpMode::NE:
    O << "NE";
    break;
  case LinxV5Op::CmpMode::LT:
    O << "LT";
    break;
  case LinxV5Op::CmpMode::GT:
    O << "GT";
    break;
  case LinxV5Op::CmpMode::LE:
    O << "LE";
    break;
  case LinxV5Op::CmpMode::GE:
    O << "GE";
    break;
  default:
    O << Imm;
    break;
  }
}

void LinxV5InstPrinter::printCanon(const MCInst *MI, unsigned OpNo,
                                   const MCSubtargetInfo &STI, raw_ostream &O) {
  unsigned Imm = MI->getOperand(OpNo).getImm();
  switch (Imm) {
  case LinxV5Op::Canon::NORMAL_CANON:
    O << ".normal";
    break;
  case LinxV5Op::Canon::CANON:
    O << ".canon";
    break;
  default:
    O << "<invalid-canon>";
    break;
  }
}

void LinxV5InstPrinter::printSat(const MCInst *MI, unsigned OpNo,
                                 const MCSubtargetInfo &STI, raw_ostream &O) {
  unsigned Imm = MI->getOperand(OpNo).getImm();
  switch (Imm) {
  case LinxV5Op::Sat::NOSAT:
    O << "nosat";
    break;
  case LinxV5Op::Sat::SAT:
    O << "sat";
    break;
  default:
    O << "<invalid-sat>";
    break;
  }
}

void LinxV5InstPrinter::printByteID(const MCInst *MI, unsigned OpNo,
                                    const MCSubtargetInfo &STI, raw_ostream &O) {
  unsigned Imm = MI->getOperand(OpNo).getImm();
  switch (Imm) {
  case LinxV5Op::ByteID::BYTE0:
    O << "byte0";
    break;
  case LinxV5Op::ByteID::BYTE1:
    O << "byte1";
    break;
  case LinxV5Op::ByteID::BYTE2:
    O << "byte2";
    break;
  case LinxV5Op::ByteID::BYTE3:
    O << "byte3";
    break;
  default:
    O << "<invalid-byteid>";
    break;
  }
}

void LinxV5InstPrinter::printGPRBitMap(const MCInst *MI, unsigned OpNo,
                                       const MCSubtargetInfo &STI,
                                       raw_ostream &O) {
  unsigned long Imm = MI->getOperand(OpNo).getImm();
  bool First = true;
  for (unsigned i = 0, e = 24; i != e; ++i) {
    if (Imm & (0b1 << i)) {
      if (First)
        First = false;
      else
        O << ", ";
      unsigned Reg = LinxV5::R0 + i;
      O << getRegisterName(Reg);
    }
  }
}

void LinxV5InstPrinter::printPseudoBIO(const MCInst *MI, unsigned OpNo,
                                       const MCSubtargetInfo &STI,
                                       raw_ostream &O) {
  unsigned long mask = MI->getOperand(OpNo).getImm();
  std::vector<std::string> vec;
  for (unsigned i = 0; i < 24; i++) {
    if ((mask >> i) & 1) {
      vec.push_back(getRegisterName(LinxV5::R0 + i));
    }
  }

  for (int i = 0; i < vec.size(); ++i) {
    O << vec[i];
    if (i != vec.size() - 1)
      O << ",";
  }
}

void LinxV5InstPrinter::printGPRList(const MCInst *MI, unsigned OpNo,
                                     const MCSubtargetInfo &STI,
                                     raw_ostream &O) {
  unsigned Reg;
  std::vector<std::string> vec;
  for (unsigned i = 0; (OpNo + i) < MI->getNumOperands(); i++) {
    Reg = MI->getOperand(OpNo + i).getReg();
    vec.push_back(getRegisterName(Reg));
  }

  for (int i = 0; i < vec.size(); ++i) {
    O << vec[i];
    if (i != vec.size() - 1)
      O << ",";
  }
}

void LinxV5InstPrinter::printFenceFlag(const MCInst *MI, unsigned OpNo,
                                       const MCSubtargetInfo &STI,
                                       raw_ostream &O) {
  // The normative syntax uses explicit raw four-bit masks, including zero.
  O << MI->getOperand(OpNo).getImm();
}

void LinxV5InstPrinter::printBstartDataType(const MCInst *MI, unsigned OpNo,
                                            const MCSubtargetInfo &STI,
                                            raw_ostream &O) {
  unsigned Imm = MI->getOperand(OpNo).getImm();
  switch (Imm) {
  case LinxV5Op::DataType::FP64:
    O << "FP64";
    break;
  case LinxV5Op::DataType::FP32:
    O << "FP32";
    break;
  case LinxV5Op::DataType::TF32:
    O << "TF32";
    break;
  case LinxV5Op::DataType::HF32:
    O << "HF32";
    break;
  case LinxV5Op::DataType::FP16:
    O << "FP16";
    break;
  case LinxV5Op::DataType::BF16:
    O << "BF16";
    break;
  case LinxV5Op::DataType::HiF8:
    O << "HiF8";
    break;
  case LinxV5Op::DataType::e4m3:
    O << "e4m3";
    break;
  case LinxV5Op::DataType::e5m2:
    O << "e5m2";
    break;
  case LinxV5Op::DataType::e3m2:
    O << "e3m2";
    break;
  case LinxV5Op::DataType::e2m3:
    O << "e2m3";
    break;
  case LinxV5Op::DataType::e2m1x2:
    O << "e2m1x2";
    break;
  case LinxV5Op::DataType::e1m2x2:
    O << "e1m2x2";
    break;
  case LinxV5Op::DataType::e8m0:
    O << "e8m0";
    break;
  case LinxV5Op::DataType::HiF4x2:
    O << "HiF4x2";
    break;
  case LinxV5Op::DataType::e6m2:
    O << "e6m2";
    break;
  case LinxV5Op::DataType::rcpe6m2:
    O << "rcpe6m2";
    break;
  case LinxV5Op::DataType::S64:
    O << "S64";
    break;
  case LinxV5Op::DataType::S32:
    O << "S32";
    break;
  case LinxV5Op::DataType::S16:
    O << "S16";
    break;
  case LinxV5Op::DataType::S8:
    O << "S8";
    break;
  case LinxV5Op::DataType::S4x2:
    O << "S4x2";
    break;
  case LinxV5Op::DataType::U64:
    O << "U64";
    break;
  case LinxV5Op::DataType::U32:
    O << "U32";
    break;
  case LinxV5Op::DataType::U16:
    O << "U16";
    break;
  case LinxV5Op::DataType::U8:
    O << "U8";
    break;
  case LinxV5Op::DataType::U4x2:
    O << "U4x2";
    break;
  case LinxV5Op::DataType::EMPTY_DataType:
    O << "DTYPE_NONE";
    break;
  default:
    O << "<invalid-dtype>";
    break;
  }
}

void LinxV5InstPrinter::printTileOPTMA(const MCInst *MI, unsigned OpNo,
                                       const MCSubtargetInfo &STI,
                                       raw_ostream &O) {
  unsigned Imm = MI->getOperand(OpNo).getImm();
  switch (Imm) {
  case LinxV5Op::TileOPTMA::TLOAD:
    O << "TLOAD";
    break;
  case LinxV5Op::TileOPTMA::TSTORE:
    O << "TSTORE";
    break;
  case LinxV5Op::TileOPTMA::TMOV:
    O << "TMOV";
    break;
  case LinxV5Op::TileOPTMA::TPREFETCH:
    O << "TPREFETCH";
    break;
  case LinxV5Op::TileOPTMA::MGATHER:
    O << "MGATHER";
    break;
  case LinxV5Op::TileOPTMA::MSCATTER:
    O << "MSCATTER";
    break;
  case LinxV5Op::TileOPTMA::MGATHER_MASK:
    O << "MGATHER.MASK";
    break;
  case LinxV5Op::TileOPTMA::MSCATTER_MASK:
    O << "MSCATTER.MASK";
    break;
  // PTO v0.58 TLSU GM atom/reduction functions.
  case LinxV5Op::TileOPTMA::MGATHER_CAS:
    O << "MGATHER.CAS";
    break;
  case LinxV5Op::TileOPTMA::MGATHER_EXCH:
    O << "MGATHER.EXCH";
    break;
  case LinxV5Op::TileOPTMA::MGATHER_MAX:
    O << "MGATHER.MAX";
    break;
  case LinxV5Op::TileOPTMA::MGATHER_MIN:
    O << "MGATHER.MIN";
    break;
  case LinxV5Op::TileOPTMA::MGATHER_ADD:
    O << "MGATHER.ADD";
    break;
  case LinxV5Op::TileOPTMA::MGATHER_INC:
    O << "MGATHER.INC";
    break;
  case LinxV5Op::TileOPTMA::MGATHER_DEC:
    O << "MGATHER.DEC";
    break;
  case LinxV5Op::TileOPTMA::MGATHER_AND:
    O << "MGATHER.AND";
    break;
  case LinxV5Op::TileOPTMA::MGATHER_OR:
    O << "MGATHER.OR";
    break;
  case LinxV5Op::TileOPTMA::MGATHER_XOR:
    O << "MGATHER.XOR";
    break;
  case LinxV5Op::TileOPTMA::MSCATTER_MAX:
    O << "MSCATTER.MAX";
    break;
  case LinxV5Op::TileOPTMA::MSCATTER_MIN:
    O << "MSCATTER.MIN";
    break;
  case LinxV5Op::TileOPTMA::MSCATTER_ADD:
    O << "MSCATTER.ADD";
    break;
  case LinxV5Op::TileOPTMA::MSCATTER_INC:
    O << "MSCATTER.INC";
    break;
  case LinxV5Op::TileOPTMA::MSCATTER_DEC:
    O << "MSCATTER.DEC";
    break;
  case LinxV5Op::TileOPTMA::MSCATTER_AND:
    O << "MSCATTER.AND";
    break;
  case LinxV5Op::TileOPTMA::MSCATTER_OR:
    O << "MSCATTER.OR";
    break;
  case LinxV5Op::TileOPTMA::MSCATTER_XOR:
    O << "MSCATTER.XOR";
    break;
  case LinxV5Op::TileOPTMA::MSCATTER_POPC:
    O << "MSCATTER.POPC";
    break;
  case LinxV5Op::TileOPTMA::TIMG2COL:
    O << "TIMG2COL";
    break;
  default:
    O << Imm;
    break;
  }
}

void LinxV5InstPrinter::printTileOPCUBE(const MCInst *MI, unsigned OpNo,
                                        const MCSubtargetInfo &STI,
                                        raw_ostream &O) {
  unsigned Imm = MI->getOperand(OpNo).getImm();
  switch (Imm) {
  case LinxV5Op::TileOPCUBE::MAMULB:
    O << "TMATMUL";
    break;
  case LinxV5Op::TileOPCUBE::MAMULBAC:
    O << "TMATMUL.BIAS";
    break;
  case LinxV5Op::TileOPCUBE::MAMULB_ACC:
    O << "TMATMUL.ACC";
    break;
  case LinxV5Op::TileOPCUBE::MAMULBMX:
    O << "TMATMULMX";
    break;
  case LinxV5Op::TileOPCUBE::MAMULBMXAC:
    O << "TMATMULMX.BIAS";
    break;
  case LinxV5Op::TileOPCUBE::MAMULBMX_ACC:
    O << "TMATMULMX.ACC";
    break;
  case LinxV5Op::TileOPCUBE::TGEMV:
    O << "TGEMV";
    break;
  case LinxV5Op::TileOPCUBE::TGEMV_BIAS:
    O << "TGEMV.BIAS";
    break;
  case LinxV5Op::TileOPCUBE::TGEMV_ACC:
    O << "TGEMV.ACC";
    break;
  case LinxV5Op::TileOPCUBE::TGEMVMX:
    O << "TGEMVMX";
    break;
  case LinxV5Op::TileOPCUBE::TGEMVMX_BIAS:
    O << "TGEMVMX.BIAS";
    break;
  case LinxV5Op::TileOPCUBE::TGEMVMX_ACC:
    O << "TGEMVMX.ACC";
    break;
  default:
    O << Imm;
    break;
  }
}

static const std::unordered_map<unsigned, const char *> TileOpMap = {
    {0b00000, "TADD"},
    {0b00001, "TSUB"},
    {0b00010, "TMUL"},
    {0b00011, "TDIV"},
    {0b00100, "TREM"},
    {0b00110, "TAND"},
    {0b00111, "TOR"},
    {0b01000, "TXOR"},
    {0b01001, "TSHL"},
    {0b01010, "TSHR"},
    {0b01011, "TMAX"},
    {0b01100, "TMIN"},
    {0b01101, "TCMP"},
    {0b01111, "TABS"},
    {0b10000, "TNOT"},
    {0b10001, "TNEG"},
    {0b10010, "TEXP"},
    {0b10011, "TLOG"},
    {0b10100, "TRECIP"},
    {0b10101, "TSQRT"},
    {0b10110, "TRSQRT"},
    {0b10111, "TRELU"},
    {0b11010, "TSEL"},
    {0b11011, "TCVT"},
    {0b11100, "TFMA"},

    {0b0100000, "TADDS"},
    {0b0100001, "TSUBS"},
    {0b0100010, "TMULS"},
    {0b0100011, "TDIVS"},
    {0b0100100, "TREMS"},
    {0b0100110, "TANDS"},
    {0b0100111, "TORS"},
    {0b0101000, "TXORS"},
    {0b0101001, "TSHLS"},
    {0b0101010, "TSHRS"},
    {0b0101011, "TMAXS"},
    {0b0101100, "TMINS"},
    {0b0101101, "TCMPS"},
    {0b0101110, "TLEA"},

    {0b0111010, "TSELS"},
    {0b0111011, "TEXPANDS"},

    {0b1000000, "TROWSUM"},
    {0b1000001, "TROWMAX"},
    {0b1000010, "TROWMIN"},
    {0b1000011, "TROWPROD"},
    {0b1000100, "TROWEXPAND"},
    {0b1000101, "TROWEXPANDADD"},
    {0b1000110, "TROWEXPANDSUB"},
    {0b1000111, "TROWEXPANDMUL"},
    {0b1001000, "TROWEXPANDDIV"},
    {0b1001001, "TROWEXPANDMAX"},
    {0b1001010, "TROWEXPANDMIN"},
    {0b1001011, "TROWEXPANDEXPDIF"},
    {0b1001100, "TROWARGMAX"},
    {0b1001101, "TROWARGMIN"},

    {0b1010000, "TCOLSUM"},
    {0b1010001, "TCOLMAX"},
    {0b1010010, "TCOLMIN"},
    {0b1010011, "TCOLPROD"},
    {0b1010100, "TCOLEXPAND"},
    {0b1010101, "TCOLEXPANDADD"},
    {0b1010110, "TCOLEXPANDSUB"},
    {0b1010111, "TCOLEXPANDMUL"},
    {0b1011000, "TCOLEXPANDDIV"},
    {0b1011001, "TCOLEXPANDMAX"},
    {0b1011010, "TCOLEXPANDMIN"},
    {0b1011011, "TCOLEXPANDEXPDIF"},
    {0b1011100, "TCOLARGMAX"},
    {0b1011101, "TCOLARGMIN"},

    {0b1100000, "TCONCAT"},

    {0b1100000, "TCONCAT"},
    {0b1100010, "TEXTRACT"},
    {0b1100011, "TINSERT"},
    {0b1100100, "TIMG2COL"},
    {0b1100101, "TFILLPAD"},
    {0b1100110, "TCI"},
    {0b1100111, "TTRI"},
    {0b1101000, "THISTOGRAM"},
    {0b1101010, "TQUANT"},
    {0b1101011, "TDEQUANT"},
    {0b1101100, "TSORT"},
    {0b1101101, "TMRGSORT"},
    {0b1101110, "TTRANS"},
    {0b1101111, "TGATHER"},
    {0b1110000, "TSCATTER"},
    {0b1110001, "TPARTADD"},
    {0b1110010, "TPARTMUL"},
    {0b1110011, "TPARTMAX"},
    {0b1110100, "TPARTMIN"},
};

static StringRef getCanonicalPEMaskName(unsigned Mask) {
  switch (Mask) {
  case 0x0:
    return "NoPE";
  case 0x8:
    return "PE0";
  case 0x4:
    return "PE1";
  case 0x2:
    return "PE2";
  case 0x1:
    return "PE3";
  case 0xc:
    return "PE0_1";
  case 0xe:
    return "PE0_1_2";
  case 0xf:
    return "AllPE";
  default:
    return "";
  }
}

static unsigned getTileMacroTypeBits(unsigned DataType) {
  switch (DataType) {
  case LinxV5Op::DataType::FP64:
  case LinxV5Op::DataType::S64:
  case LinxV5Op::DataType::U64:
    return 64;
  case LinxV5Op::DataType::FP32:
  case LinxV5Op::DataType::TF32:
  case LinxV5Op::DataType::HF32:
  case LinxV5Op::DataType::S32:
  case LinxV5Op::DataType::U32:
    return 32;
  case LinxV5Op::DataType::FP16:
  case LinxV5Op::DataType::BF16:
  case LinxV5Op::DataType::S16:
  case LinxV5Op::DataType::U16:
    return 16;
  case LinxV5Op::DataType::HiF8:
  case LinxV5Op::DataType::e4m3:
  case LinxV5Op::DataType::e5m2:
  case LinxV5Op::DataType::e3m2:
  case LinxV5Op::DataType::e2m3:
  case LinxV5Op::DataType::e8m0:
  case LinxV5Op::DataType::e6m2:
  case LinxV5Op::DataType::rcpe6m2:
  case LinxV5Op::DataType::S8:
  case LinxV5Op::DataType::U8:
    return 8;
  case LinxV5Op::DataType::e2m1x2:
  case LinxV5Op::DataType::e1m2x2:
  case LinxV5Op::DataType::HiF4x2:
  case LinxV5Op::DataType::S4x2:
  case LinxV5Op::DataType::U4x2:
    return 4;
  default:
    return 0;
  }
}

#include "LinxV5TileMacroPrinter.inc"

void LinxV5InstPrinter::printTileOPTEPL(const MCInst *MI, unsigned OpNo,
                                        const MCSubtargetInfo &STI,
                                        raw_ostream &O) {
  unsigned Imm = MI->getOperand(OpNo).getImm();
  switch (Imm) {
  case LinxV5Op::TileOPTEPL::ESAVE:
    O << "ESAVE";
    break;
  case LinxV5Op::TileOPTEPL::ERCOV:
    O << "ERCOV";
    break;
  default: {
    auto It = TileOpMap.find(Imm);
    if (It != TileOpMap.end()) {
      O << It->second;
    } else {
      O << Imm;
    }
    break;
  }
  }
}

void LinxV5InstPrinter::printTileOPMode(const MCInst *MI, unsigned OpNo,
                                        const MCSubtargetInfo &STI,
                                        raw_ostream &O) {
  unsigned Imm = MI->getOperand(OpNo).getImm();
  switch (Imm) {
  case LinxV5Op::TileOPMode::VS8:
    O << "VS8";
    break;
  case LinxV5Op::TileOPMode::VS16:
    O << "VS16";
    break;
  case LinxV5Op::TileOPMode::VS32:
    O << "VS32";
    break;
  case LinxV5Op::TileOPMode::VS64:
    O << "VS64";
    break;
  default:
    O << Imm;
    break;
  }
}

void LinxV5InstPrinter::printTEPLMode(const MCInst *MI, unsigned OpNo,
                                      const MCSubtargetInfo &STI,
                                      raw_ostream &O) {
  unsigned Imm = MI->getOperand(OpNo).getImm();
  switch (Imm) {
  case LinxV5Op::TEPLMode::gprs:
    O << "gprs";
    break;
  case LinxV5Op::TEPLMode::tile:
    O << "tile";
    break;
  default:
    O << Imm;
    break;
  }
}
