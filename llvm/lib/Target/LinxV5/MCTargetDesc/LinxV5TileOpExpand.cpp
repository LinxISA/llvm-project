//===-- LinxV5TileOpExpand.cpp - LinxV5 Assembler Backend
//------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "LinxV5TileOpExpand.h"
#include "LinxV5BaseInfo.h"
#include "LinxV5CompressInst.h"
#include "llvm/Support/ErrorHandling.h"
#include "LinxV5TileOpReader.h"
#include "MCTargetDesc/LinxV5MCTargetDesc.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/MC/MCInst.h"
#include "llvm/MC/MCInstBuilder.h"
#include "llvm/MC/MCInstrInfo.h"
#include "llvm/MC/MCRegisterInfo.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/CodeGen/TargetRegisterInfo.h"

namespace llvm {

bool expandV5TLSU(const MCInst &Inst, MCContext &Ctx,
                  SmallVectorImpl<MCInst> &Expanded) {
  if (Inst.getOpcode() == LinxV5::PseudoV5GMOV) {
    Expanded.push_back(MCInstBuilder(LinxV5::BSTART_GMOV)
                           .addOperand(Inst.getOperand(1)));
    Expanded.push_back(MCInstBuilder(LinxV5::B_IOT_OneSrc_Dst)
                           .addOperand(Inst.getOperand(0))
                           .addOperand(Inst.getOperand(2))
                           .addOperand(Inst.getOperand(3))
                           .addImm(1)
                           .addOperand(Inst.getOperand(5)));
    Expanded.push_back(MCInstBuilder(LinxV5::B_IO)
                           .addReg(LinxV5::R0)
                           .addOperand(Inst.getOperand(4))
                           .addReg(LinxV5::R0)
                           .addReg(LinxV5::R0));
    normalizeBIOTLifetimeOpcode(Expanded[Expanded.size() - 2]);
    return true;
  }
  if (Inst.getOpcode() != LinxV5::PseudoV5SharedL2S &&
      Inst.getOpcode() != LinxV5::PseudoV5SharedS2L)
    return false;

  Expanded.push_back(MCInstBuilder(LinxV5::BSTART_TMA)
                         .addOperand(Inst.getOperand(2))
                         .addOperand(Inst.getOperand(1)));
  const MCRegisterInfo &MRI = *Ctx.getRegisterInfo();
  if (Inst.getOpcode() == LinxV5::PseudoV5SharedL2S) {
    Expanded.push_back(MCInstBuilder(LinxV5::B_IOS)
                           .addImm(MRI.getEncodingValue(
                               Inst.getOperand(0).getReg()))
                           .addOperand(Inst.getOperand(3))
                           .addOperand(Inst.getOperand(4)));
    Expanded.push_back(MCInstBuilder(LinxV5::B_IOT_OneSrc_NoDst)
                           .addOperand(Inst.getOperand(3))
                           .addImm(1)
                           .addOperand(Inst.getOperand(5)));
  } else {
    MCRegister Reg = Inst.getOperand(3).getReg();
    bool Reuse = Reg >= LinxV5::Shared_S0_RU && Reg <= LinxV5::Shared_S63_RU;
    Expanded.push_back(MCInstBuilder(LinxV5::B_IOS)
                           .addImm(MRI.getEncodingValue(Reg) |
                                   (Reuse ? 0u : 0x40u))
                           .addOperand(Inst.getOperand(4))
                           .addImm(0));
    Expanded.push_back(MCInstBuilder(LinxV5::B_IOT_NoSrc_Dst)
                           .addOperand(Inst.getOperand(0))
                           .addOperand(Inst.getOperand(4))
                           .addOperand(Inst.getOperand(5))
                           .addImm(1));
  }
  for (MCInst &Command : Expanded)
    normalizeBIOTLifetimeOpcode(Command);
  return true;
}

bool expandIndexedTLSURange(const MCInst &Inst, const MCInstrInfo &MII,
                            const MCSubtargetInfo &STI, MCContext &Ctx,
                            SmallVectorImpl<MCInst> &Expanded) {
  MCInst Legacy = Inst;
  unsigned Opcode = 0;
  switch (Inst.getOpcode()) {
  case LinxV5::PseudoMGATHER_MASK_SizeI_Range: Opcode = LinxV5::PseudoMGATHER_MASK_SizeI; break;
  case LinxV5::PseudoMGATHER_GPR_Masked_SizeI_Range: Opcode = LinxV5::PseudoMGATHER_GPR_Masked_SizeI; break;
  case LinxV5::PseudoMSCATTER_MASK_SizeI_Range: Opcode = LinxV5::PseudoMSCATTER_MASK_SizeI; break;
  case LinxV5::PseudoMSCATTER_GPR_Masked_SizeI_Range: Opcode = LinxV5::PseudoMSCATTER_GPR_Masked_SizeI; break;
  case LinxV5::PseudoMGATHER_ADD_SizeI_Range: Opcode = LinxV5::PseudoMGATHER_ADD_SizeI; break;
  case LinxV5::PseudoMGATHER_ADD_Masked_SizeI_Range: Opcode = LinxV5::PseudoMGATHER_ADD_Masked_SizeI; break;
  case LinxV5::PseudoMSCATTER_ADD_SizeI_Range: Opcode = LinxV5::PseudoMSCATTER_ADD_SizeI; break;
  case LinxV5::PseudoMSCATTER_ADD_Predicate_Range: Opcode = LinxV5::PseudoMSCATTER_ADD_Predicate; break;
  default: return false;
  }
  unsigned N = Inst.getNumOperands();
  MCOperand Minimum = Inst.getOperand(N - 2);
  MCOperand Maximum = Inst.getOperand(N - 1);
  if (!Minimum.isReg() || !Maximum.isReg() || Minimum.getReg() == LinxV5::R0)
    report_fatal_error("indexed range requires a nonzero minimum selector");
  Legacy.setOpcode(Opcode);
  Legacy.erase(Legacy.begin() + N - 2, Legacy.end());
  const bool Predicate = Opcode == LinxV5::PseudoMSCATTER_ADD_Predicate;
  const bool MaskedGather = Opcode == LinxV5::PseudoMGATHER_GPR_Masked_SizeI;
  const bool MaskedScatter = Opcode == LinxV5::PseudoMSCATTER_GPR_Masked_SizeI;
  const bool MaskedAdd = Opcode == LinxV5::PseudoMGATHER_ADD_Masked_SizeI;
  MCOperand Base;
  if (Predicate) {
    expandPredicateScatterAdd(Legacy, Expanded);
    Base = Legacy.getOperand(3);
    Expanded.pop_back(); // Replace legacy flagged Base+zero mask record.
  } else if (MaskedGather || MaskedScatter || MaskedAdd) {
    unsigned Layout = MaskedScatter ? 6 : 7;
    unsigned PredInv = MaskedScatter ? 12 : MaskedAdd ? 14 : 13;
    unsigned BaseIndex = MaskedScatter ? 11 : MaskedAdd ? 13 : 12;
    unsigned MaskIndex = MaskedScatter ? 9 : MaskedAdd ? 11 : 10;
    Base = Legacy.getOperand(BaseIndex);
    Expanded.push_back(MCInstBuilder(LinxV5::BSTART_TMA)
        .addOperand(Legacy.getOperand(5)).addImm(getPseudoTILEOpcode(Opcode)));
    Expanded.push_back(MCInstBuilder(LinxV5::BDATR_EXEC_MASK)
        .addOperand(Legacy.getOperand(Layout)).addImm(0).addImm(31)
        .addOperand(MaskedScatter ? MCOperand::createImm(0) : Legacy.getOperand(6))
        .addImm(0).addImm(0).addImm(0).addImm(0)
        .addOperand(Legacy.getOperand(PredInv))
        .addOperand(Legacy.getOperand(PredInv + 1)));
    for (unsigned D = 0; D != 3; ++D) {
      unsigned R = D == 1 ? 3 : 1;
      Expanded.push_back(MCInstBuilder(LinxV5::B_DIM).addImm(D)
          .addOperand(Legacy.getOperand(R)).addOperand(Legacy.getOperand(R + 1)));
    }
    if (MaskedScatter)
      Expanded.push_back(MCInstBuilder(LinxV5::B_IOT_TwoSrc_NoDst)
          .addImm(15).addImm(1).addOperand(Legacy.getOperand(0))
          .addOperand(Legacy.getOperand(8)));
    else if (MaskedAdd)
      Expanded.push_back(MCInstBuilder(LinxV5::B_IOT_TwoSrc_Dst)
          .addOperand(Legacy.getOperand(0)).addImm(15)
          .addOperand(Legacy.getOperand(8)).addImm(1)
          .addOperand(Legacy.getOperand(9)).addOperand(Legacy.getOperand(10)));
    else
      Expanded.push_back(MCInstBuilder(LinxV5::B_IOT_OneSrc_Dst)
          .addOperand(Legacy.getOperand(0)).addImm(15)
          .addOperand(Legacy.getOperand(8)).addImm(1)
          .addOperand(Legacy.getOperand(9)));
    Expanded.push_back(MCInstBuilder(LinxV5::B_IO).addReg(LinxV5::R0)
        .addOperand(Base).addOperand(Minimum).addOperand(Maximum));
    // Current bounded builtin profiles use one low GPR mask word.
    Expanded.push_back(MCInstBuilder(LinxV5::B_IOR_EXEC_MASK)
        .addOperand(Legacy.getOperand(MaskIndex)).addReg(LinxV5::R0)
        .addReg(LinxV5::R0));
  } else {
    Base = Legacy.getOperand(Legacy.getNumOperands() - 1);
    Expanded.push_back(MCInstBuilder(LinxV5::BSTART_TMA)
        .addOperand(Legacy.getOperand(5)).addImm(getPseudoTILEOpcode(Opcode)));
    for (const MCInst &C : getBARGFromInst(Legacy, MII)) Expanded.push_back(C);
    for (const MCInst &C : getBDIMFromInst(Legacy, MII)) Expanded.push_back(C);
    for (const MCInst &C : getBIOTFromInst(Legacy, MII)) Expanded.push_back(C);
  }
  if (!(MaskedGather || MaskedScatter || MaskedAdd))
    Expanded.push_back(MCInstBuilder(LinxV5::B_IO).addReg(LinxV5::R0)
        .addOperand(Base).addOperand(Minimum).addOperand(Maximum));
  for (MCInst &C : Expanded) {
    MCInst Compressed;
    if (LinxV5::tryCompressInst(Compressed, C, STI, Ctx)) C = Compressed;
  }
  return true;
}

bool expandPredicateScatterAdd(const MCInst &Inst,
                              SmallVectorImpl<MCInst> &Expanded) {
  if (Inst.getOpcode() != LinxV5::PseudoMSCATTER_ADD_Predicate)
    return false;
  Expanded.push_back(MCInstBuilder(LinxV5::BSTART_TMA)
                         .addOperand(Inst.getOperand(7))
                         .addImm(LinxV5Op::TileOPTMA::MSCATTER_ADD));
  Expanded.push_back(MCInstBuilder(LinxV5::BDATR_EXEC_MASK)
                         .addOperand(Inst.getOperand(8)).addImm(0).addImm(31)
                         .addImm(0).addImm(0).addImm(0).addImm(0).addImm(0)
                         .addOperand(Inst.getOperand(9)).addImm(0));
  for (unsigned Dimension = 0; Dimension < 3; ++Dimension)
    Expanded.push_back(MCInstBuilder(LinxV5::B_DIM)
                           .addImm(Dimension).addReg(LinxV5::R0)
                           .addOperand(Inst.getOperand(
                               Dimension == 0 ? 5 : Dimension == 1 ? 4 : 6)));
  Expanded.push_back(MCInstBuilder(LinxV5::B_IOT_TwoSrc_NoDst)
                         .addImm(15).addImm(0)
                         .addOperand(Inst.getOperand(1))
                         .addOperand(Inst.getOperand(0)));
  Expanded.push_back(MCInstBuilder(LinxV5::B_IOT_OneSrc_NoDst)
                         .addImm(15).addImm(1)
                         .addOperand(Inst.getOperand(2)));
  Expanded.push_back(MCInstBuilder(LinxV5::B_IOR_EXEC_MASK)
                         .addOperand(Inst.getOperand(3))
                         .addReg(LinxV5::R0).addReg(LinxV5::R0));
  return true;
}

static bool isTileReuseReg(MCRegister Reg) {
  return (Reg >= LinxV5::Tile_T1_RU && Reg <= LinxV5::Tile_T16_RU) ||
         (Reg >= LinxV5::Tile_U1_RU && Reg <= LinxV5::Tile_U16_RU) ||
         (Reg >= LinxV5::Tile_M1_RU && Reg <= LinxV5::Tile_M16_RU) ||
         (Reg >= LinxV5::Tile_N1_RU && Reg <= LinxV5::Tile_N16_RU) ||
         (Reg >= LinxV5::Tile_TOS1_RU && Reg <= LinxV5::Tile_TOS16_RU) ||
         (Reg >= LinxV5::Tile_UOS1_RU && Reg <= LinxV5::Tile_UOS16_RU) ||
         (Reg >= LinxV5::Tile_MOS1_RU && Reg <= LinxV5::Tile_MOS16_RU) ||
         (Reg >= LinxV5::Tile_NOS1_RU && Reg <= LinxV5::Tile_NOS16_RU);
}

void normalizeBIOTLifetimeOpcode(MCInst &Inst) {
  unsigned Src0 = 0;
  unsigned Src1 = 0;
  bool HasOneSource = false;
  bool HasDst = false;

  switch (Inst.getOpcode()) {
  default:
    return;
  case LinxV5::B_IOT_OneSrc_Dst:
  case LinxV5::B_IOT_OneSrc_Dst_Reuse:
    HasOneSource = true;
    HasDst = true;
    Src0 = 4;
    break;
  case LinxV5::B_IOT_OneSrc_NoDst:
  case LinxV5::B_IOT_OneSrc_NoDst_Reuse:
    HasOneSource = true;
    Src0 = 2;
    break;
  case LinxV5::B_IOT_TwoSrc_Dst:
  case LinxV5::B_IOT_TwoSrc_Dst_Reuse0:
  case LinxV5::B_IOT_TwoSrc_Dst_Reuse1:
  case LinxV5::B_IOT_TwoSrc_Dst_ReuseBoth:
    HasDst = true;
    Src0 = 4;
    Src1 = 5;
    break;
  case LinxV5::B_IOT_TwoSrc_NoDst:
  case LinxV5::B_IOT_TwoSrc_NoDst_Reuse0:
  case LinxV5::B_IOT_TwoSrc_NoDst_Reuse1:
  case LinxV5::B_IOT_TwoSrc_NoDst_ReuseBoth:
    Src0 = 2;
    Src1 = 3;
    break;
  }

  if (Inst.getNumOperands() <= Src0 || !Inst.getOperand(Src0).isReg() ||
      (!HasOneSource &&
       (Inst.getNumOperands() <= Src1 || !Inst.getOperand(Src1).isReg())))
    return;

  bool Reuse0 = isTileReuseReg(Inst.getOperand(Src0).getReg());
  if (HasOneSource) {
    Inst.setOpcode(HasDst ? (Reuse0 ? LinxV5::B_IOT_OneSrc_Dst_Reuse
                                   : LinxV5::B_IOT_OneSrc_Dst)
                          : (Reuse0 ? LinxV5::B_IOT_OneSrc_NoDst_Reuse
                                   : LinxV5::B_IOT_OneSrc_NoDst));
    return;
  }

  bool Reuse1 = isTileReuseReg(Inst.getOperand(Src1).getReg());
  if (HasDst) {
    Inst.setOpcode(Reuse0 && Reuse1 ? LinxV5::B_IOT_TwoSrc_Dst_ReuseBoth
                   : Reuse0         ? LinxV5::B_IOT_TwoSrc_Dst_Reuse0
                   : Reuse1         ? LinxV5::B_IOT_TwoSrc_Dst_Reuse1
                                    : LinxV5::B_IOT_TwoSrc_Dst);
  } else {
    Inst.setOpcode(Reuse0 && Reuse1 ? LinxV5::B_IOT_TwoSrc_NoDst_ReuseBoth
                   : Reuse0         ? LinxV5::B_IOT_TwoSrc_NoDst_Reuse0
                   : Reuse1         ? LinxV5::B_IOT_TwoSrc_NoDst_Reuse1
                                    : LinxV5::B_IOT_TwoSrc_NoDst);
  }
}

bool expandMaskedGPRCompare(const MCInst &Inst, const MCSubtargetInfo &STI,
                            MCContext &Ctx, SmallVectorImpl<MCInst> &Expanded) {
  const bool Scalar = Inst.getOpcode() == LinxV5::PseudoTCMPS_GPR_Masked;
  if (!Scalar && Inst.getOpcode() != LinxV5::PseudoTCMP_GPR_Masked)
    return false;
  // These are CodeGen-only bounded forms. Check the complete profile before
  // appending native commands, including the selector lost by the old printer.
  if (Inst.getNumOperands() != 11 || !Inst.getOperand(0).isReg() ||
      !Inst.getOperand(7).isReg() || !Inst.getOperand(8).isReg() ||
      !Inst.getOperand(10).isReg() || !Inst.getOperand(1).isReg() ||
      Inst.getOperand(1).getReg() != LinxV5::R0 ||
      !Inst.getOperand(2).isImm() || Inst.getOperand(2).getImm() != 32 ||
      !Inst.getOperand(3).isReg() ||
      Inst.getOperand(3).getReg() != LinxV5::R0 ||
      !Inst.getOperand(4).isImm() ||
      (Inst.getOperand(4).getImm() != 1 && Inst.getOperand(4).getImm() != 2) ||
      !Inst.getOperand(5).isImm() ||
      (Inst.getOperand(5).getImm() != LinxV5Op::DataType::FP32 &&
       Inst.getOperand(5).getImm() != LinxV5Op::DataType::FP16) ||
      ((Inst.getOperand(5).getImm() == LinxV5Op::DataType::FP32) !=
       (Inst.getOperand(4).getImm() == 1)) ||
      !Inst.getOperand(6).isImm() || Inst.getOperand(6).getImm() != 29 ||
      !Inst.getOperand(9).isImm() || Inst.getOperand(9).getImm() < 0 ||
      Inst.getOperand(9).getImm() > 5)
    report_fatal_error(
        "masked GPR compare expansion requires an exact admitted FP32/FP16 "
        "CUBE_M32 profile and comparison 0..5");

  Expanded.push_back(MCInstBuilder(LinxV5::BSTART_TEPL_NoMode)
                         .addOperand(Inst.getOperand(5))
                         .addImm(Scalar ? 45 : 13)); // TCMPS / TCMP
  // Compare field applicability requires NORM; the source Tile descriptor
  // carries CUBE geometry. ZERO inactive results have no merge dependency.
  Expanded.push_back(MCInstBuilder(LinxV5::BDATR_EXEC_MASK)
                         .addImm(0).addImm(0).addImm(31)
                         .addImm(LinxV5Op::PadValue::Zero)
                         .addOperand(Inst.getOperand(9))
                         .addImm(0).addImm(0).addImm(0).addImm(0).addImm(1));
  // FP16 logical64 has two physical columns; FP32 keeps the omitted LB0=1.
  if (Inst.getOperand(4).getImm() == 2)
    Expanded.push_back(
        MCInstBuilder(LinxV5::B_DIM).addImm(0).addReg(LinxV5::R0).addImm(2));
  Expanded.push_back(MCInstBuilder(LinxV5::B_DIM)
                         .addImm(1).addReg(LinxV5::R0).addImm(32));
  if (Inst.getOperand(4).getImm() == 2)
    Expanded.push_back(
        MCInstBuilder(LinxV5::B_DIM).addImm(2).addReg(LinxV5::R0).addImm(2));
  if (Scalar)
    Expanded.push_back(MCInstBuilder(LinxV5::B_IOT_OneSrc_NoDst)
                           .addImm(0b1111).addImm(1)
                           .addOperand(Inst.getOperand(7)));
  else
    Expanded.push_back(MCInstBuilder(LinxV5::B_IOT_TwoSrc_NoDst)
                           .addImm(0b1111).addImm(1)
                           .addOperand(Inst.getOperand(7))
                           .addOperand(Inst.getOperand(8)));
  Expanded.push_back(MCInstBuilder(LinxV5::B_IOR_EXEC_MASK_DST)
                         .addOperand(Inst.getOperand(0))
                         .addOperand(Inst.getOperand(Scalar ? 8 : 10))
                         .addOperand(Scalar ? Inst.getOperand(10)
                                            : MCOperand::createReg(LinxV5::R0))
                         .addReg(LinxV5::R0));
  // Share compression as well as expansion so -S roundtrips reproduce the
  // exact native .text bytes emitted by the object path.
  for (MCInst &Command : Expanded) {
    MCInst Compressed;
    if (LinxV5::tryCompressInst(Compressed, Command, STI, Ctx))
      Command = Compressed;
  }
  return true;
}

bool expandMaskedGPRTNeg(const MCInst &Inst, const MCSubtargetInfo &STI,
                         MCContext &Ctx, SmallVectorImpl<MCInst> &Expanded) {
  if (Inst.getOpcode() != LinxV5::PseudoTNEG_GPR_Masked_SizeI)
    return false;
  if (Inst.getNumOperands() != 10 || !Inst.getOperand(0).isReg() ||
      !Inst.getOperand(1).isReg() ||
      Inst.getOperand(1).getReg() != LinxV5::R0 ||
      !Inst.getOperand(2).isImm() || Inst.getOperand(2).getImm() != 32 ||
      !Inst.getOperand(3).isReg() ||
      Inst.getOperand(3).getReg() != LinxV5::R0 ||
      !Inst.getOperand(4).isImm() ||
      (Inst.getOperand(4).getImm() != 1 && Inst.getOperand(4).getImm() != 2) ||
      !Inst.getOperand(5).isImm() ||
      (Inst.getOperand(5).getImm() != LinxV5Op::DataType::FP32 &&
       Inst.getOperand(5).getImm() != LinxV5Op::DataType::FP16) ||
      ((Inst.getOperand(5).getImm() == LinxV5Op::DataType::FP32) !=
       (Inst.getOperand(4).getImm() == 1)) ||
      !Inst.getOperand(6).isImm() || Inst.getOperand(6).getImm() != 29 ||
      !Inst.getOperand(7).isImm() || Inst.getOperand(7).getImm() != 1 ||
      !Inst.getOperand(8).isReg() || !Inst.getOperand(9).isReg())
    report_fatal_error("masked TNEG expansion requires exact FP32/FP16 "
                       "CUBE_M32 and 128-byte destination");
  Expanded.push_back(MCInstBuilder(LinxV5::BSTART_TEPL_NoMode)
                         .addOperand(Inst.getOperand(5))
                         .addImm(17));
  Expanded.push_back(MCInstBuilder(LinxV5::BDATR_EXEC_MASK)
                         .addImm(29).addImm(0).addImm(31)
                         .addImm(LinxV5Op::PadValue::Null)
                         .addImm(0).addImm(0).addImm(0).addImm(0)
                         .addImm(0).addImm(1)); // PredInv=0, ZERO inactive
  if (Inst.getOperand(4).getImm() == 2)
    Expanded.push_back(
        MCInstBuilder(LinxV5::B_DIM).addImm(0).addReg(LinxV5::R0).addImm(2));
  Expanded.push_back(MCInstBuilder(LinxV5::B_DIM)
                         .addImm(1).addReg(LinxV5::R0).addImm(32));
  if (Inst.getOperand(4).getImm() == 2)
    Expanded.push_back(
        MCInstBuilder(LinxV5::B_DIM).addImm(2).addReg(LinxV5::R0).addImm(2));
  Expanded.push_back(MCInstBuilder(LinxV5::B_IOT_OneSrc_Dst)
                         .addOperand(Inst.getOperand(0)).addImm(0b1111)
                         .addOperand(Inst.getOperand(7)).addImm(1)
                         .addOperand(Inst.getOperand(8)));
  Expanded.push_back(MCInstBuilder(LinxV5::B_IOR_EXEC_MASK)
                         .addOperand(Inst.getOperand(9))
                         .addReg(LinxV5::R0).addReg(LinxV5::R0));
  for (MCInst &Command : Expanded) {
    MCInst Compressed;
    if (LinxV5::tryCompressInst(Compressed, Command, STI, Ctx))
      Command = Compressed;
  }
  return true;
}

static cl::opt<bool> EnableDimOpt("linxv5-enable-dim-opt",
                                  cl::desc("B.DIM Coding Optimization"),
                                  cl::init(true), cl::Hidden);

llvm::SmallVector<MCInst> getBIORFromInst(MCInst Inst, llvm::SmallVector<unsigned> inVec) {
  // The load local address pseudo-instruction "PS.B.IOR" is used in PC-relative
  // addressing of local symbols:
  //   PS.B.IOR [$reglistIn], [$reglistOut]
  // expands to
  //   B.IOR [$reglistIn], [$reglistOut]
  //   B.IOR [$reglistIn], [$reglistOut]
  //   ....
  llvm::SmallVector<MCInst> McVec;

  unsigned int InstNums =
      inVec.size() % 3 == 0 ? (inVec.size() / 3) : (inVec.size() / 3) + 1;
  unsigned int inID = 0;
  for (int i = 0; i < InstNums; ++i) {
    unsigned int RegSrc0 = LinxV5::R0;
    unsigned int RegSrc1 = LinxV5::R0;
    unsigned int RegSrc2 = LinxV5::R0;
    if (inID < inVec.size())
      RegSrc0 = inVec[inID++];
    if (inID < inVec.size())
      RegSrc1 = inVec[inID++];
    if (inID < inVec.size())
      RegSrc2 = inVec[inID++];
    McVec.push_back(MCInstBuilder(LinxV5::B_IO)
                        .addOperand(MCOperand::createReg(LinxV5::R0))
                        .addOperand(MCOperand::createReg(RegSrc0))
                        .addOperand(MCOperand::createReg(RegSrc1))
                        .addOperand(MCOperand::createReg(RegSrc2)));
  }
  return McVec;
}

llvm::SmallVector<MCInst> getBIORFromInstByIndex(MCInst Inst, int inIndex) {
  llvm::SmallVector<unsigned> inVec;
  for (unsigned i = 0; (inIndex + i) < Inst.getNumOperands(); i++) {
    unsigned Reg = Inst.getOperand(inIndex + i).getReg();
    if (Reg <= LinxV5::R23 && Reg >= LinxV5::R0)
      inVec.push_back(Reg);
  }
  return getBIORFromInst(Inst, inVec);
}

llvm::SmallVector<MCInst> getBARGFromInst(const MCInst &Inst, const MCInstrInfo &MII) {
  llvm::SmallVector<MCInst> MCVec;
  switch (Inst.getOpcode()) {
  default:
    break;
    MCVec.push_back(
        MCInstBuilder(LinxV5::BDATR)
            .addOperand(Inst.getOperand(8))
            .addOperand(Inst.getOperand(9))
            .addOperand(Inst.getOperand(6))
            .addOperand(MCOperand::createImm(LinxV5Op::PadValue::Null))
            .addOperand(MCOperand::createImm(LinxV5Op::CmpMode::EQ))
            .addOperand(MCOperand::createImm(LinxV5Op::RMode::RNONE))
            .addOperand(MCOperand::createImm(LinxV5Op::Sat::NOSAT))
            .addOperand(MCOperand::createImm(LinxV5Op::ByteID::BYTE0)));
    break;
  case LinxV5::PseudoTMOV_SizeI:
    MCVec.push_back(
        MCInstBuilder(LinxV5::BDATR)
            .addOperand(Inst.getOperand(10))
            .addOperand(MCOperand::createImm(LinxV5Op::Canon::NORMAL_CANON))
            .addOperand(
                MCOperand::createImm(LinxV5Op::DataType::EMPTY_DataType))
            .addOperand(Inst.getOperand(11))
            .addOperand(MCOperand::createImm(LinxV5Op::CmpMode::EQ))
            .addOperand(MCOperand::createImm(LinxV5Op::RMode::RNONE))
            .addOperand(MCOperand::createImm(LinxV5Op::Sat::NOSAT))
            .addOperand(MCOperand::createImm(LinxV5Op::ByteID::BYTE0)));
    break;
  case LinxV5::PseudoTLOAD_noDsrc_noDdst:
  case LinxV5::PseudoTLOADSpillDesc:
  case LinxV5::PseudoTLOAD_noDsrc_Ddst:
    MCVec.push_back(
        MCInstBuilder(LinxV5::BDATR)
            .addOperand(Inst.getOperand(9))
            .addOperand(MCOperand::createImm(LinxV5Op::Canon::NORMAL_CANON))
            .addOperand(
                MCOperand::createImm(LinxV5Op::DataType::EMPTY_DataType))
            .addOperand(Inst.getOperand(10))
            .addOperand(MCOperand::createImm(LinxV5Op::CmpMode::EQ))
            .addOperand(MCOperand::createImm(LinxV5Op::RMode::RNONE))
            .addOperand(MCOperand::createImm(LinxV5Op::Sat::NOSAT))
            .addOperand(MCOperand::createImm(LinxV5Op::ByteID::BYTE0)));
    break;
  case LinxV5::PseudoTLOAD_Dsrc_noDdst:
  case LinxV5::PseudoTLOAD_Dsrc_Ddst:
    MCVec.push_back(
        MCInstBuilder(LinxV5::BDATR)
            .addOperand(Inst.getOperand(10))
            .addOperand(MCOperand::createImm(LinxV5Op::Canon::NORMAL_CANON))
            .addOperand(
                MCOperand::createImm(LinxV5Op::DataType::EMPTY_DataType))
            .addOperand(Inst.getOperand(11))
            .addOperand(MCOperand::createImm(LinxV5Op::CmpMode::EQ))
            .addOperand(MCOperand::createImm(LinxV5Op::RMode::RNONE))
            .addOperand(MCOperand::createImm(LinxV5Op::Sat::NOSAT))
            .addOperand(MCOperand::createImm(LinxV5Op::ByteID::BYTE0)));
    break;
  case LinxV5::PseudoTSTORE_noDsrc_noDdst:
  case LinxV5::PseudoTSTORE_noDsrc_Ddst:
    // Ordinary stores require zero padding; only explicit CUBE conversion
    // stores permit the legacy Null encoding.
    MCVec.push_back(
        MCInstBuilder(LinxV5::BDATR)
            .addOperand(Inst.getOperand(8))
            .addOperand(MCOperand::createImm(LinxV5Op::Canon::NORMAL_CANON))
            .addOperand(
                MCOperand::createImm(LinxV5Op::DataType::EMPTY_DataType))
            .addOperand(MCOperand::createImm(
                LinxV5Op::isCubeStoreConversion(Inst.getOperand(8).getImm())
                    ? LinxV5Op::PadValue::Null
                    : LinxV5Op::PadValue::Zero))
            .addOperand(MCOperand::createImm(LinxV5Op::CmpMode::EQ))
            .addOperand(MCOperand::createImm(LinxV5Op::RMode::RNONE))
            .addOperand(MCOperand::createImm(LinxV5Op::Sat::NOSAT))
            .addOperand(MCOperand::createImm(LinxV5Op::ByteID::BYTE0)));
    break;
  case LinxV5::PseudoTSTORE_Dsrc_noDdst:
  case LinxV5::PseudoTSTORE_Dsrc_Ddst:
    MCVec.push_back(
        MCInstBuilder(LinxV5::BDATR)
            .addOperand(Inst.getOperand(9))
            .addOperand(MCOperand::createImm(LinxV5Op::Canon::NORMAL_CANON))
            .addOperand(
                MCOperand::createImm(LinxV5Op::DataType::EMPTY_DataType))
            .addOperand(MCOperand::createImm(
                LinxV5Op::isCubeStoreConversion(Inst.getOperand(9).getImm())
                    ? LinxV5Op::PadValue::Null
                    : LinxV5Op::PadValue::Zero))
            .addOperand(MCOperand::createImm(LinxV5Op::CmpMode::EQ))
            .addOperand(MCOperand::createImm(LinxV5Op::RMode::RNONE))
            .addOperand(MCOperand::createImm(LinxV5Op::Sat::NOSAT))
            .addOperand(MCOperand::createImm(LinxV5Op::ByteID::BYTE0)));
    break;
  case LinxV5::PseudoMGATHER_MASK_SizeI:
    MCVec.push_back(
        MCInstBuilder(LinxV5::BDATR)
            .addOperand(Inst.getOperand(10))
            .addOperand(MCOperand::createImm(0))
            .addOperand(MCOperand::createImm(LinxV5Op::DataType::EMPTY_DataType))
            .addOperand(Inst.getOperand(6))
            .addOperand(MCOperand::createImm(LinxV5Op::CmpMode::EQ))
            .addOperand(MCOperand::createImm(LinxV5Op::RMode::RNONE))
            .addOperand(MCOperand::createImm(LinxV5Op::Sat::NOSAT))
            .addOperand(MCOperand::createImm(LinxV5Op::ByteID::BYTE0)));
    break;
  case LinxV5::PseudoMGATHER_ADD_SizeI:
    MCVec.push_back(
        MCInstBuilder(LinxV5::BDATR)
            .addOperand(MCOperand::createImm(0))
            .addOperand(MCOperand::createImm(0))
            .addOperand(MCOperand::createImm(LinxV5Op::DataType::EMPTY_DataType))
            .addOperand(Inst.getOperand(6))
            .addOperand(MCOperand::createImm(LinxV5Op::CmpMode::EQ))
            .addOperand(MCOperand::createImm(LinxV5Op::RMode::RNONE))
            .addOperand(MCOperand::createImm(LinxV5Op::Sat::NOSAT))
            .addOperand(MCOperand::createImm(LinxV5Op::ByteID::BYTE0)));
    break;
  case LinxV5::PseudoMSCATTER_ADD_SizeI:
    MCVec.push_back(
        MCInstBuilder(LinxV5::BDATR)
            .addOperand(MCOperand::createImm(0))
            .addOperand(MCOperand::createImm(0))
            .addOperand(MCOperand::createImm(LinxV5Op::DataType::EMPTY_DataType))
            .addOperand(MCOperand::createImm(LinxV5Op::PadValue::Null))
            .addOperand(MCOperand::createImm(LinxV5Op::CmpMode::EQ))
            .addOperand(MCOperand::createImm(LinxV5Op::RMode::RNONE))
            .addOperand(MCOperand::createImm(LinxV5Op::Sat::NOSAT))
            .addOperand(MCOperand::createImm(LinxV5Op::ByteID::BYTE0)));
    break;
  }
  return MCVec;
}

void getPseudoCallBIOTBySrcDstNum(llvm::SmallVector<MCInst> &McVec,
                                  MCInst Inst, const MCInstrInfo &MII) {
  TileCallReader CallReader(Inst, MII);
  unsigned TileDstNum = CallReader.getTileDstNum();
  unsigned TileSrcNum = CallReader.getTileSrcNum();

  if (TileDstNum == 0 && TileSrcNum == 0) {
    if (CallReader.HasS())
      // v5 B_IOT_NoSrc_Dst: (outs DstTile), (ins PE_MASK, TSize, Last)
      McVec.push_back(MCInstBuilder(LinxV5::B_IOT_NoSrc_Dst)
                          .addOperand(CallReader.getS())              // DstTile (OUT)
                          .addOperand(MCOperand::createImm(0b1111))  // PE_MASK=all
                          .addOperand(CallReader.getStackSize())      // TSize
                          .addOperand(MCOperand::createImm(1)));     // Last
    return;
  }

  auto getOpcode = [&](unsigned numSrc, bool hasDst) -> unsigned {
    switch (numSrc) {
    case 0:
      return LinxV5::B_IOT_NoSrc_Dst;
    case 1:
      return hasDst ? LinxV5::B_IOT_OneSrc_Dst : LinxV5::B_IOT_OneSrc_NoDst;
    case 2:
      return hasDst ? LinxV5::B_IOT_TwoSrc_Dst : LinxV5::B_IOT_TwoSrc_NoDst;
    default:
      llvm_unreachable("Invalid b.io src count");
    }
  };

  unsigned srcIdx = 0;
  unsigned dstIdx = 0;

  if (CallReader.HasS())
    // v5 B_IOT_NoSrc_Dst: (outs DstTile), (ins PE_MASK, TSize, Last)
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_NoSrc_Dst)
                        .addOperand(CallReader.getS())              // DstTile (OUT)
                        .addOperand(MCOperand::createImm(0b1111))  // PE_MASK=all
                        .addOperand(CallReader.getStackSize())      // TSize
                        .addOperand(MCOperand::createImm(0)));     // Last (not last)

  // B.IO only can take at most 2 src, 1 dst
  while (srcIdx < TileSrcNum || dstIdx < TileDstNum) {
    unsigned remainingSrc = TileSrcNum - srcIdx;
    unsigned remainingDst = TileDstNum - dstIdx;
    unsigned thisSrcCount = std::min(2u, remainingSrc);
    bool hasDst = (remainingDst > 0);
    bool isLast = (remainingSrc <= 2 && remainingDst <= 1);

    MCInstBuilder builder(getOpcode(thisSrcCount, hasDst));

    // MC operands list all defs before uses.
    if (hasDst)
      builder.addOperand(CallReader.getTileDst(dstIdx));

    // PE_MASK initialized to all-1 (1111) for all PEs.
    builder.addOperand(MCOperand::createImm(0b1111));  // PE_MASK=all

    if (hasDst) {
      builder.addOperand(CallReader.getTileSize(dstIdx));  // TSize
    }
    // NoDst forms have no TSize operand in v5.

    builder.addOperand(MCOperand::createImm(isLast ? 1 : 0));  // Last

    for (unsigned i = 0; i < thisSrcCount; i++)
      builder.addOperand(CallReader.getTileSrc(srcIdx++));

    if (hasDst)
      dstIdx++;

    McVec.push_back(builder);
  }
}

llvm::SmallVector<MCInst> getBATTRFromInst(MCInst Inst,
                                           const MCInstrInfo &MII) {
  llvm::SmallVector<MCInst> McVec;

  // MX matmul family:
  // If DataTypeA != DataTypeB, emit:
  //   B.ATTR DataTypeB
  // If DataTypeA == DataTypeB, no B.ATTR is needed.
  if (isActiveMatrixPseudo(Inst.getOpcode())) {
    constexpr unsigned DataTypeAOpNo = 7;
    constexpr unsigned DataTypeBOpNo = 8;

    assert(Inst.getNumOperands() > DataTypeBOpNo &&
           "Unexpected operand layout for MX matmul pseudo");

    const MCOperand &DataTypeA = Inst.getOperand(DataTypeAOpNo);
    const MCOperand &DataTypeB = Inst.getOperand(DataTypeBOpNo);

    assert(DataTypeA.isImm() && DataTypeB.isImm() &&
           "DataType operands of MX matmul pseudo must be immediates");

    if (DataTypeA.getImm() == DataTypeB.getImm())
      return McVec;

    McVec.push_back(
        MCInstBuilder(LinxV5::BDATR)
            .addOperand(MCOperand::createImm(0))
            .addOperand(MCOperand::createImm(LinxV5Op::Canon::NORMAL_CANON))
            .addOperand(MCOperand::createImm(DataTypeB.getImm()))
            .addOperand(MCOperand::createImm(LinxV5Op::PadValue::Null))
            .addOperand(MCOperand::createImm(LinxV5Op::CmpMode::EQ))
            .addOperand(MCOperand::createImm(LinxV5Op::RMode::RNONE))
            .addOperand(MCOperand::createImm(LinxV5Op::Sat::NOSAT))
            .addOperand(MCOperand::createImm(LinxV5Op::ByteID::BYTE0)));
    return McVec;
  }

  TileCallReader CallReader(Inst, MII);
  if (CallReader.HasDR() && CallReader.getDR().getImm() == LinxV5Op::DREnum::DR)
    McVec.push_back(
        MCInstBuilder(LinxV5::BCATR)
            .addOperand(MCOperand::createImm(0))
            .addOperand(MCOperand::createImm(LinxV5Op::DREnum::DR)));
  return McVec;
}

llvm::SmallVector<MCInst> getBIOTFromInst(MCInst Inst, const MCInstrInfo &MII) {
  llvm::SmallVector<MCInst> McVec;
  const MCInstrDesc &Desc = MII.get(Inst.getOpcode());
  uint64_t TSFlags = Desc.TSFlags;

  // VCALL/MCALL
  if (LinxV5II::isTileOp(TSFlags) && !LinxV5II::isHeaderOnly(TSFlags)) {
    getPseudoCallBIOTBySrcDstNum(McVec, Inst, MII);
    return McVec;
  }
  switch (Inst.getOpcode()) {
  default:
    llvm_unreachable("Can not find BIO From Pseudo Inst!");
  // v5 basic TMATMUL: D = A * B. Unified ordinary-Tile result model:
  //   Op0=DstTile(def), Op1..6=dims, Op7=DataTypeA, Op8=DataTypeB,
  //   Op9=TileSize, Op10=SrcTile0(A), Op11=SrcTile1(B).
  // Emit one B.IOT TwoSrc_Dst carrying both sources plus the ordinary dst.
  case LinxV5::PseudoMAMULB_SizeI:
  case LinxV5::PseudoMAMULB_Masked_SizeI:
  case LinxV5::PseudoTGEMV_SizeI:
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_TwoSrc_Dst)
                        .addOperand(Inst.getOperand(0))             // DstTile
                        .addOperand(MCOperand::createImm(0b1111))   // PE_MASK
                        .addOperand(Inst.getOperand(9))             // TSize
                        .addOperand(MCOperand::createImm(1))        // Last=1
                        .addOperand(Inst.getOperand(10))            // SrcTile0 (A)
                        .addOperand(Inst.getOperand(11)));          // SrcTile1 (B)
    break;
  case LinxV5::PseudoMAMULB_SharedRight_SizeI:
    // v5 Shared Right: B is bound by C.B.IOS, not in B.IOT. Only A remains in
    // the source stream; the ordinary dst still carries last. The C.B.IOS
    // binder itself is emitted by expandPseudoCCall from the SharedTID operand.
    //   Op0=DstTile(def), Op9=TileSize, Op10=SrcTile0(A), Op11=SharedTID.
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_OneSrc_Dst)
                        .addOperand(Inst.getOperand(0))             // DstTile
                        .addOperand(MCOperand::createImm(0b1111))   // PE_MASK (fixed)
                        .addOperand(Inst.getOperand(9))             // TSize
                        .addOperand(MCOperand::createImm(1))        // Last=1
                        .addOperand(Inst.getOperand(10)));          // SrcTile0 (A)
    break;
  case LinxV5::PseudoMAMULBAC_SizeI:
  case LinxV5::PseudoMAMULBACC_SizeI:
    if (Inst.getOpcode() == LinxV5::PseudoMAMULBAC_SizeI) {
      // v5: B_IOT_TwoSrc_Dst(PE_MASK, TSize, Last, SrcTile0, SrcTile1, DstTile)
      McVec.push_back(MCInstBuilder(LinxV5::B_IOT_TwoSrc_Dst)
                          .addOperand(Inst.getOperand(0))  // DstTile
                          .addOperand(MCOperand::createImm(0b1111))  // PE_MASK
                          .addOperand(Inst.getOperand(9))            // TSize
                          .addOperand(MCOperand::createImm(0))       // Last=0
                          .addOperand(Inst.getOperand(10))            // SrcTile0
                          .addOperand(Inst.getOperand(11)));  // SrcTile1
      // v5: B_IOT_OneSrc_NoDst(PE_MASK, Last, SrcTile0)
      McVec.push_back(MCInstBuilder(LinxV5::B_IOT_OneSrc_NoDst)
                          .addOperand(MCOperand::createImm(0b1111))  // PE_MASK
                          .addOperand(MCOperand::createImm(1))       // Last=1
                          .addOperand(Inst.getOperand(12)));         // SrcTile0
      break;
    }
    // v5: B_IOT_TwoSrc_Dst(PE_MASK, TSize, Last, SrcTile0, SrcTile1, DstTile)
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_TwoSrc_Dst)
                        .addOperand(Inst.getOperand(0))  // DstTile
                        .addOperand(MCOperand::createImm(0b1111))  // PE_MASK
                        .addOperand(Inst.getOperand(9))            // TSize
                        .addOperand(MCOperand::createImm(1))       // Last=1
                        .addOperand(Inst.getOperand(10))            // SrcTile0
                        .addOperand(Inst.getOperand(11)));  // SrcTile1
    break;
  case LinxV5::PseudoTGEMV_BIAS_SizeI:
  case LinxV5::PseudoTGEMV_ACC_SizeI:
    // TGEMV BIAS/ACC layout: Dst, dimensions/types, size, then three
    // sources. Keep the destination on the first packet and Last on the
    // final source packet.
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_TwoSrc_Dst)
                        .addOperand(Inst.getOperand(0))
                        .addOperand(MCOperand::createImm(0b1111))
                        .addOperand(Inst.getOperand(9))
                        .addOperand(MCOperand::createImm(0))
                        .addOperand(Inst.getOperand(10))
                        .addOperand(Inst.getOperand(11)));
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_OneSrc_NoDst)
                        .addOperand(MCOperand::createImm(0b1111))
                        .addOperand(MCOperand::createImm(1))
                        .addOperand(Inst.getOperand(12)));
    break;
  case LinxV5::PseudoMAMULBMX_SizeI:
  case LinxV5::PseudoMAMULBMXAC_SizeI:
  case LinxV5::PseudoMAMULBMXACC_SizeI:
    if (Inst.getOpcode() == LinxV5::PseudoMAMULBMXAC_SizeI) {
      // v5: B_IOT_TwoSrc_NoDst(PE_MASK, Last, SrcTile0, SrcTile1)
      McVec.push_back(MCInstBuilder(LinxV5::B_IOT_TwoSrc_NoDst)
                          .addOperand(MCOperand::createImm(0b1111))  // PE_MASK
                          .addOperand(MCOperand::createImm(0))       // Last=0
                          .addOperand(Inst.getOperand(10))          // SrcTile0
                          .addOperand(Inst.getOperand(11)));        // SrcTile1
      McVec.push_back(MCInstBuilder(LinxV5::B_IOT_TwoSrc_NoDst)
                          .addOperand(MCOperand::createImm(0b1111))  // PE_MASK
                          .addOperand(MCOperand::createImm(0))       // Last=0
                          .addOperand(Inst.getOperand(12))          // SrcTile0
                          .addOperand(Inst.getOperand(13)));        // SrcTile1
      // v5: B_IOT_OneSrc_Dst(PE_MASK, TSize, Last, SrcTile0, DstTile)
      McVec.push_back(MCInstBuilder(LinxV5::B_IOT_OneSrc_Dst)
                          .addOperand(Inst.getOperand(0))   // DstTile
                          .addOperand(MCOperand::createImm(0b1111))  // PE_MASK
                          .addOperand(Inst.getOperand(9))            // TSize
                          .addOperand(MCOperand::createImm(1))       // Last=1
                          .addOperand(Inst.getOperand(14))); // SrcTile0
      break;
    }
    // v5: B_IOT_TwoSrc_NoDst(PE_MASK, Last, SrcTile0, SrcTile1)
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_TwoSrc_NoDst)
                        .addOperand(MCOperand::createImm(0b1111))  // PE_MASK
                        .addOperand(MCOperand::createImm(0))       // Last=0
                        .addOperand(Inst.getOperand(10))          // SrcTile0
                        .addOperand(Inst.getOperand(11)));        // SrcTile1
    // v5: B_IOT_TwoSrc_Dst(PE_MASK, TSize, Last, SrcTile0, SrcTile1, DstTile)
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_TwoSrc_Dst)
                        .addOperand(Inst.getOperand(0))   // DstTile
                        .addOperand(MCOperand::createImm(0b1111))  // PE_MASK
                        .addOperand(Inst.getOperand(9))            // TSize
                        .addOperand(MCOperand::createImm(1))       // Last=1
                        .addOperand(Inst.getOperand(12))            // SrcTile0
                        .addOperand(Inst.getOperand(13)));  // SrcTile1
    break;
  case LinxV5::PseudoTGEMVMX_SizeI:
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_TwoSrc_NoDst)
                        .addOperand(MCOperand::createImm(0b1111))
                        .addOperand(MCOperand::createImm(0))
                        .addOperand(Inst.getOperand(10))
                        .addOperand(Inst.getOperand(11)));
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_TwoSrc_Dst)
                        .addOperand(Inst.getOperand(0))
                        .addOperand(MCOperand::createImm(0b1111))
                        .addOperand(Inst.getOperand(9))
                        .addOperand(MCOperand::createImm(1))
                        .addOperand(Inst.getOperand(12))
                        .addOperand(Inst.getOperand(13)));
    break;
  case LinxV5::PseudoTGEMVMX_BIAS_SizeI:
  case LinxV5::PseudoTGEMVMX_ACC_SizeI:
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_TwoSrc_NoDst)
                        .addOperand(MCOperand::createImm(0b1111))
                        .addOperand(MCOperand::createImm(0))
                        .addOperand(Inst.getOperand(10))
                        .addOperand(Inst.getOperand(11)));
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_TwoSrc_NoDst)
                        .addOperand(MCOperand::createImm(0b1111))
                        .addOperand(MCOperand::createImm(0))
                        .addOperand(Inst.getOperand(12))
                        .addOperand(Inst.getOperand(13)));
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_OneSrc_Dst)
                        .addOperand(Inst.getOperand(0))
                        .addOperand(MCOperand::createImm(0b1111))
                        .addOperand(Inst.getOperand(9))
                        .addOperand(MCOperand::createImm(1))
                        .addOperand(Inst.getOperand(14)));
    break;
  case LinxV5::PseudoMAMULBMXB_SizeI:
  case LinxV5::PseudoMAMULBMXBAC_SizeI:
  case LinxV5::PseudoMAMULBMXBACC_SizeI:
    if (Inst.getOpcode() == LinxV5::PseudoMAMULBMXBAC_SizeI) {
      // v5: B_IOT_TwoSrc_NoDst(PE_MASK, Last, SrcTile0, SrcTile1)
      McVec.push_back(MCInstBuilder(LinxV5::B_IOT_TwoSrc_NoDst)
                          .addOperand(MCOperand::createImm(0b1111))  // PE_MASK
                          .addOperand(MCOperand::createImm(0))       // Last=0
                          .addOperand(Inst.getOperand(10))          // SrcTile0
                          .addOperand(Inst.getOperand(11)));        // SrcTile1
      // v5: B_IOT_TwoSrc_Dst(PE_MASK, TSize, Last, SrcTile0, SrcTile1, DstTile)
      McVec.push_back(MCInstBuilder(LinxV5::B_IOT_TwoSrc_Dst)
                          .addOperand(Inst.getOperand(0))   // DstTile
                          .addOperand(MCOperand::createImm(0b1111))  // PE_MASK
                          .addOperand(Inst.getOperand(9))            // TSize
                          .addOperand(MCOperand::createImm(1))       // Last=1
                          .addOperand(Inst.getOperand(12))            // SrcTile0
                          .addOperand(Inst.getOperand(13)));  // SrcTile1
      break;
    }
    // v5: B_IOT_TwoSrc_NoDst(PE_MASK, Last, SrcTile0, SrcTile1)
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_TwoSrc_NoDst)
                        .addOperand(MCOperand::createImm(0b1111))  // PE_MASK
                        .addOperand(MCOperand::createImm(0))       // Last=0
                        .addOperand(Inst.getOperand(10))          // SrcTile0
                        .addOperand(Inst.getOperand(11)));        // SrcTile1
    // v5: B_IOT_OneSrc_Dst(PE_MASK, TSize, Last, SrcTile0, DstTile)
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_OneSrc_Dst)
                        .addOperand(Inst.getOperand(0))   // DstTile
                        .addOperand(MCOperand::createImm(0b1111))  // PE_MASK
                        .addOperand(Inst.getOperand(9))            // TSize
                        .addOperand(MCOperand::createImm(1))       // Last=1
                        .addOperand(Inst.getOperand(12)));  // SrcTile0
    break;
    // v5: NoSrc_Dst(PE_MASK, TSize, Last)
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_NoSrc_Dst)
                        .addOperand(MCOperand::createImm(0b1111))  // PE_MASK
                        .addOperand(Inst.getOperand(7))             // TSize
                        .addOperand(MCOperand::createImm(1)));     // Last
    break;
  case LinxV5::PseudoESAVE:
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_NoSrc_Dst)
                        .addOperand(Inst.getOperand(0))            // DstTile
                        .addOperand(MCOperand::createImm(0b1111))  // PE_MASK
                        .addOperand(Inst.getOperand(1))            // TSize(StackSize)
                        .addOperand(MCOperand::createImm(1)));     // Last
    break;
  case LinxV5::PseudoERCOV:
    // v5: OneSrc_NoDst(PE_MASK, Last, SrcTile0)
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_OneSrc_NoDst)
                        .addOperand(MCOperand::createImm(0b1111))  // PE_MASK
                        .addOperand(MCOperand::createImm(1))       // Last
                        .addOperand(Inst.getOperand(0)));          // SrcTile0
    break;
  case LinxV5::PseudoEmptyTile:
  case LinxV5::PseudoEmptyTileASM:
    // PTO defines a zero PE mask as a strict no-op. Keep a legal destination
    // SizeCode for the bundle shape, but do not allocate a tile or perform a
    // memory access for this clock-hand placeholder.
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_NoSrc_Dst)
                        .addOperand(Inst.getOperand(0))            // DstTile
                        .addOperand(MCOperand::createImm(0))       // PE_MASK
                        .addOperand(Inst.getOperand(1))            // TSize
                        .addOperand(MCOperand::createImm(1)));     // Last
    break;
  case LinxV5::PseudoTMOV_SizeI:
    // v5: OneSrc_Dst(PE_MASK, TSize, Last, SrcTile0, DstTile)
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_OneSrc_Dst)
                        .addOperand(Inst.getOperand(0))  // DstTile
                        .addOperand(MCOperand::createImm(0b1111))  // PE_MASK
                        .addOperand(Inst.getOperand(8))            // TSize
                        .addOperand(MCOperand::createImm(1))       // Last
                        .addOperand(Inst.getOperand(9)));  // SrcTile0
    break;
  case LinxV5::PseudoTCOPY: {
    // v5: OneSrc_Dst(PE_MASK, TSize, Last, SrcTile0, DstTile)
    // PseudoTCOPY operands: [0]=DstTile(def), [1]=TileSize(imm), [2]=SrcTile.
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_OneSrc_Dst)
                        .addOperand(Inst.getOperand(0))  // DstTile
                        .addOperand(MCOperand::createImm(0b1111))  // PE_MASK
                        .addOperand(Inst.getOperand(1))            // TSize
                        .addOperand(MCOperand::createImm(1))       // Last
                        .addOperand(Inst.getOperand(2)));  // SrcTile0
    break;
  }
  case LinxV5::PseudoTSTORE_noDsrc_noDdst:
  case LinxV5::PseudoTSTORE_noDsrc_Ddst:
  case LinxV5::PseudoTSTORE_Dsrc_noDdst:
  case LinxV5::PseudoTSTORE_Dsrc_Ddst:
    // v5: OneSrc_NoDst(PE_MASK, Last, SrcTile0)
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_OneSrc_NoDst)
                        .addOperand(MCOperand::createImm(0b1111))  // PE_MASK
                        .addOperand(MCOperand::createImm(1))       // Last
                        .addOperand(Inst.getOperand(0)));          // SrcTile0
    break;
  case LinxV5::PseudoTLOAD_noDsrc_noDdst:
  case LinxV5::PseudoTLOADSpillDesc:
  case LinxV5::PseudoTLOAD_noDsrc_Ddst:
  case LinxV5::PseudoTLOAD_Dsrc_noDdst:
  case LinxV5::PseudoTLOAD_Dsrc_Ddst:
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_NoSrc_Dst)
                        .addOperand(Inst.getOperand(0))            // DstTile
                        .addOperand(MCOperand::createImm(0b1111))  // PE_MASK
                        .addOperand(Inst.getOperand(8))            // TSize
                        .addOperand(MCOperand::createImm(1)));     // Last
    break;
  case LinxV5::PseudoMGATHER_MASK_SizeI:
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_TwoSrc_Dst)
                        .addOperand(Inst.getOperand(0))
                        .addOperand(MCOperand::createImm(0b1111))
                        .addOperand(Inst.getOperand(7))
                        .addOperand(MCOperand::createImm(1))
                        .addOperand(Inst.getOperand(8))
                        .addOperand(Inst.getOperand(9)));
    break;
  case LinxV5::PseudoMGATHER_ADD_SizeI:
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_TwoSrc_Dst)
                        .addOperand(Inst.getOperand(0))
                        .addOperand(MCOperand::createImm(0b1111))
                        .addOperand(Inst.getOperand(7))
                        .addOperand(MCOperand::createImm(1))
                        .addOperand(Inst.getOperand(8))
                        .addOperand(Inst.getOperand(9)));
    break;
  case LinxV5::PseudoMSCATTER_ADD_SizeI:
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_TwoSrc_NoDst)
                        .addOperand(MCOperand::createImm(0b1111))
                        .addOperand(MCOperand::createImm(1))
                        .addOperand(Inst.getOperand(0))
                        .addOperand(Inst.getOperand(7)));
    break;
  case LinxV5::PseudoMSCATTER_MASK_SizeI:
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_TwoSrc_NoDst)
                        .addOperand(MCOperand::createImm(0b1111))
                        .addOperand(MCOperand::createImm(0))
                        .addOperand(Inst.getOperand(0))
                        .addOperand(Inst.getOperand(7)));
    McVec.push_back(MCInstBuilder(LinxV5::B_IOT_OneSrc_NoDst)
                        .addOperand(MCOperand::createImm(0b1111))
                        .addOperand(MCOperand::createImm(1))
                        .addOperand(Inst.getOperand(8)));
    break;
  }
  return McVec;
}

bool isZeroRegAndOneImm(MCOperand &RegOp, MCOperand &ImmOp) {
  if (!EnableDimOpt)
    return false;

  // Determine reg zero.
  bool isZeroReg = RegOp.isReg() && RegOp.getReg() == LinxV5::R0;

  // Determine imm 1.
  bool isZeroImm = ImmOp.isImm() && ImmOp.getImm() == 1;

  return (isZeroReg && isZeroImm);
}

bool isZeroRegAndOneImm(const MCInst &Inst, unsigned i) {
  if (i + 1 >= Inst.getNumOperands())
    return false;

  const MCOperand &RegOp = Inst.getOperand(i);
  const MCOperand &ImmOp = Inst.getOperand(i + 1);

  // Determine reg zero.
  bool isZeroReg = RegOp.isReg() && RegOp.getReg() == LinxV5::R0;

  // A new Tile block initializes every dimension register to 1.
  bool isOneImm = ImmOp.isImm() && ImmOp.getImm() == 1;

  return isZeroReg && isOneImm;
}

llvm::SmallVector<MCInst> getBDIMFromInst(MCInst Inst, const MCInstrInfo &MII) {
  llvm::SmallVector<MCInst> McVec;
  using namespace LinxV5;
  const MCInstrDesc &Desc = MII.get(Inst.getOpcode());
  uint64_t TSFlags = Desc.TSFlags;

  // VCALL/MCALL
  if (LinxV5II::isTileOp(TSFlags) && !LinxV5II::isHeaderOnly(TSFlags)) {
    TileCallReader CallReader(Inst, MII);
    auto RegM = CallReader.getDimMReg();
    auto ImmM = CallReader.getDimMImm();

    auto RegN = CallReader.getDimNReg();
    auto ImmN = CallReader.getDimNImm();

    auto RegK = CallReader.getDimKReg();
    auto ImmK = CallReader.getDimKImm();

    // ->lb0
    if (!isZeroRegAndOneImm(RegM, ImmM))
      McVec.push_back(MCInstBuilder(LinxV5::B_DIM)
                          .addOperand(MCOperand::createImm(0))
                          .addOperand(RegM)
                          .addOperand(ImmM));

    // ->lb1
    if (!isZeroRegAndOneImm(RegN, ImmN))
      McVec.push_back(MCInstBuilder(LinxV5::B_DIM)
                          .addOperand(MCOperand::createImm(1))
                          .addOperand(RegN)
                          .addOperand(ImmN));

    // ->lb2
    if (!isZeroRegAndOneImm(RegK, ImmK))
      McVec.push_back(MCInstBuilder(LinxV5::B_DIM)
                          .addOperand(MCOperand::createImm(2))
                          .addOperand(RegK)
                          .addOperand(ImmK));
    return McVec;
  }
  switch (Inst.getOpcode()) {
  case PseudoTMOV_SizeI: {
    // ->lb0
    McVec.push_back(MCInstBuilder(LinxV5::B_DIM)
                        .addOperand(MCOperand::createImm(0))
                        .addOperand(Inst.getOperand(1))
                        .addOperand(Inst.getOperand(2)));

    // ->lb1
    McVec.push_back(MCInstBuilder(LinxV5::B_DIM)
                        .addOperand(MCOperand::createImm(1))
                        .addOperand(Inst.getOperand(3))
                        .addOperand(Inst.getOperand(4)));
    break;
  }
  case PseudoMGATHER_MASK_SizeI:
  case PseudoMSCATTER_MASK_SizeI:
  case PseudoMGATHER_ADD_SizeI:
  case PseudoMSCATTER_ADD_SizeI:
    if (!isZeroRegAndOneImm(Inst, 1))
      McVec.push_back(MCInstBuilder(LinxV5::B_DIM)
                          .addOperand(MCOperand::createImm(0))
                          .addOperand(Inst.getOperand(1))
                          .addOperand(Inst.getOperand(2)));
    if (!isZeroRegAndOneImm(Inst, 3))
      McVec.push_back(MCInstBuilder(LinxV5::B_DIM)
                          .addOperand(MCOperand::createImm(1))
                          .addOperand(Inst.getOperand(3))
                          .addOperand(Inst.getOperand(4)));
    break;
  case PseudoTLOAD_noDsrc_noDdst:
  case PseudoTLOADSpillDesc:
  case PseudoTSTORE_noDsrc_noDdst:
  case PseudoTLOAD_noDsrc_Ddst:
  case PseudoTSTORE_noDsrc_Ddst:
  case PseudoTLOAD_Dsrc_noDdst:
  case PseudoTSTORE_Dsrc_noDdst:
  case PseudoTLOAD_Dsrc_Ddst:
  case PseudoTSTORE_Dsrc_Ddst:
  case PseudoMAMULB_SizeI:
  case PseudoMAMULBAC_SizeI:
  case PseudoMAMULBACC_SizeI:
  case PseudoMAMULBMX_SizeI:
  case PseudoMAMULBMXB_SizeI:
  case PseudoMAMULBMXAC_SizeI:
  case PseudoMAMULBMXBAC_SizeI:
  case PseudoMAMULBMXACC_SizeI:
  case PseudoMAMULBMXBACC_SizeI:
  case PseudoTGEMV_SizeI:
  case PseudoTGEMV_BIAS_SizeI:
  case PseudoTGEMV_ACC_SizeI:
  case PseudoTGEMVMX_SizeI:
  case PseudoTGEMVMX_BIAS_SizeI:
  case PseudoTGEMVMX_ACC_SizeI: {
    // ->lb0
    if (!isZeroRegAndOneImm(Inst, 1))
      McVec.push_back(MCInstBuilder(LinxV5::B_DIM)
                          .addOperand(MCOperand::createImm(0))
                          .addOperand(Inst.getOperand(1))
                          .addOperand(Inst.getOperand(2)));

    // ->lb1
    if (!isZeroRegAndOneImm(Inst, 3))
      McVec.push_back(MCInstBuilder(LinxV5::B_DIM)
                          .addOperand(MCOperand::createImm(1))
                          .addOperand(Inst.getOperand(3))
                          .addOperand(Inst.getOperand(4)));
    // ->lb2
    if (!isZeroRegAndOneImm(Inst, 5))
      McVec.push_back(MCInstBuilder(LinxV5::B_DIM)
                          .addOperand(MCOperand::createImm(2))
                          .addOperand(Inst.getOperand(5))
                          .addOperand(Inst.getOperand(6)));
    break;
  }
  }
  return McVec;
}

llvm::SmallVector<MCInst> getBIORFromInst(MCInst Inst, const MCInstrInfo &MII) {
  llvm::SmallVector<MCInst> McVec;
  const MCInstrDesc &Desc = MII.get(Inst.getOpcode());
  uint64_t TSFlags = Desc.TSFlags;

  // VCALL/MCALL
  if (LinxV5II::isTileOp(TSFlags) && !LinxV5II::isHeaderOnly(TSFlags)) {
    TileCallReader CallReader(Inst, MII);
    if (CallReader.HasRegInList()) {
      llvm::SmallVector<unsigned> GPRInList = CallReader.getGPRInList();
      McVec = getBIORFromInst(Inst, GPRInList);
    }
    return McVec;
  }
  switch (Inst.getOpcode()) {
  default:
    break;
  case LinxV5::PseudoTLOAD_Dsrc_noDdst:
  case LinxV5::PseudoTLOAD_Dsrc_Ddst:
  case LinxV5::PseudoTLOAD_noDsrc_noDdst:
  case LinxV5::PseudoTLOADSpillDesc:
  case LinxV5::PseudoTLOAD_noDsrc_Ddst:
  case LinxV5::PseudoTSTORE_Dsrc_noDdst:
  case LinxV5::PseudoTSTORE_Dsrc_Ddst:
  case LinxV5::PseudoTSTORE_noDsrc_noDdst:
  case LinxV5::PseudoTSTORE_noDsrc_Ddst:
  case LinxV5::PseudoMGATHER_MASK_SizeI:
  case LinxV5::PseudoMSCATTER_MASK_SizeI:
  case LinxV5::PseudoMGATHER_ADD_SizeI:
  case LinxV5::PseudoMSCATTER_ADD_SizeI:
    llvm::SmallVector<unsigned> GPRInList;
    for (int i = Inst.getNumOperands() - 1; i >= 0; i--) {
      auto CurMO = Inst.getOperand(i);
      if (!CurMO.isReg() ||
          !LinxV5MCRegisterClasses[LinxV5::GRRegClassID].contains(
              CurMO.getReg()))
        break;
      GPRInList.emplace_back(CurMO.getReg());
    }
    // need reverse
    std::reverse(GPRInList.begin(), GPRInList.end());
    McVec = getBIORFromInst(Inst, GPRInList);
    break;
  }
  return McVec;
}

llvm::SmallVector<MCInst> getBTEXTTFromInst(MCInst Inst, const MCInstrInfo &MII) {
  using namespace LinxV5;
  llvm::SmallVector<MCInst> McVec;
  const MCInstrDesc &Desc = MII.get(Inst.getOpcode());
  uint64_t TSFlags = Desc.TSFlags;
  // VCALL/MCALL
  if (LinxV5II::isTileOp(TSFlags) && !LinxV5II::isHeaderOnly(TSFlags)) {
    TileCallReader CallReader(Inst, MII);
    McVec.push_back(
        MCInstBuilder(LinxV5::BTEXT).addOperand(CallReader.getCallee()));
  }
  return McVec;
}

llvm::SmallVector<MCInst> getBIODFromInst(MCInst Inst, const MCInstrInfo &MII) {
  llvm::SmallVector<MCInst> McVec;
  using namespace LinxV5;
  const MCInstrDesc &Desc = MII.get(Inst.getOpcode());
  uint64_t TSFlags = Desc.TSFlags;
  // VCALL/MCALL
  if (LinxV5II::isTileOp(TSFlags) && !LinxV5II::isHeaderOnly(TSFlags)) {
    TileCallReader CallReader(Inst, MII);
    bool HasDepSrc = CallReader.getDepSrcNum() > 0;
    bool HasDepDst = CallReader.HasDepOutput();
    if (HasDepSrc && HasDepDst) {
      McVec.push_back(MCInstBuilder(LinxV5::B_IOD_Dst)
                        .addOperand(CallReader.getDepSrc(0)));
      return McVec;
    }

    if (HasDepSrc && !HasDepDst) {
      McVec.push_back(MCInstBuilder(LinxV5::B_IOD_Nodst)
                        .addOperand(CallReader.getDepSrc(0)));
      return McVec;
    }

    if (!HasDepSrc && HasDepDst) {
      McVec.push_back(MCInstBuilder(LinxV5::B_IOD_Dst)
                        .addOperand(MCOperand::createReg(0)));
      return McVec;
    }

    return McVec;
  }

  switch (Inst.getOpcode()) {
  case PseudoTLOAD_noDsrc_Ddst:
  case PseudoTSTORE_noDsrc_Ddst:
    McVec.push_back(MCInstBuilder(LinxV5::B_IOD_Dst)
                        .addOperand(MCOperand::createReg(0)));

    break;
  case PseudoTSTORE_Dsrc_Ddst:
    McVec.push_back(MCInstBuilder(LinxV5::B_IOD_Dst)
                        .addOperand(Inst.getOperand(8)));
    break;
  case PseudoTLOAD_Dsrc_Ddst:
    McVec.push_back(MCInstBuilder(LinxV5::B_IOD_Dst)
                        .addOperand(Inst.getOperand(9)));
    break;

  case PseudoTSTORE_Dsrc_noDdst:
    McVec.push_back(MCInstBuilder(LinxV5::B_IOD_Nodst)
                        .addOperand(Inst.getOperand(8)));
    break;
  case PseudoTLOAD_Dsrc_noDdst:
    McVec.push_back(
        MCInstBuilder(LinxV5::B_IOD_Nodst).addOperand(Inst.getOperand(9)));

    break;
  }
  return McVec;
}

unsigned getPseudoTILEOpcode(unsigned Opcode) {
  static const llvm::DenseMap<unsigned, unsigned> PseudoToOpc = {
      {LinxV5::PseudoMAMULB_SizeI, LinxV5Op::TileOPCUBE::MAMULB},
      {LinxV5::PseudoMAMULB_Masked_SizeI, LinxV5Op::TileOPCUBE::MAMULB},
      {LinxV5::PseudoMAMULB_SharedRight_SizeI, LinxV5Op::TileOPCUBE::MAMULB},
      {LinxV5::PseudoMAMULBAC_SizeI, LinxV5Op::TileOPCUBE::MAMULBAC},
      {LinxV5::PseudoMAMULBMX_SizeI, LinxV5Op::TileOPCUBE::MAMULBMX},
      {LinxV5::PseudoMAMULBMXB_SizeI, LinxV5Op::TileOPCUBE::MAMULBMX},
      {LinxV5::PseudoMAMULBMXAC_SizeI, LinxV5Op::TileOPCUBE::MAMULBMXAC},
      {LinxV5::PseudoMAMULBMXBAC_SizeI, LinxV5Op::TileOPCUBE::MAMULBMXAC},
      {LinxV5::PseudoMAMULBMXACC_SizeI, LinxV5Op::TileOPCUBE::MAMULBMX_ACC},
      {LinxV5::PseudoMAMULBMXBACC_SizeI, LinxV5Op::TileOPCUBE::MAMULBMX_ACC},
      {LinxV5::PseudoTLOAD_noDsrc_noDdst, LinxV5Op::TileOPTMA::TLOAD},
      {LinxV5::PseudoTLOADSpillDesc, LinxV5Op::TileOPTMA::TLOAD},
      {LinxV5::PseudoTSTORE_noDsrc_noDdst, LinxV5Op::TileOPTMA::TSTORE},
      {LinxV5::PseudoTLOAD_noDsrc_Ddst, LinxV5Op::TileOPTMA::TLOAD},
      {LinxV5::PseudoTSTORE_noDsrc_Ddst, LinxV5Op::TileOPTMA::TSTORE},
      {LinxV5::PseudoTLOAD_Dsrc_noDdst, LinxV5Op::TileOPTMA::TLOAD},
      {LinxV5::PseudoTSTORE_Dsrc_noDdst, LinxV5Op::TileOPTMA::TSTORE},
      {LinxV5::PseudoTLOAD_Dsrc_Ddst, LinxV5Op::TileOPTMA::TLOAD},
      {LinxV5::PseudoTSTORE_Dsrc_Ddst, LinxV5Op::TileOPTMA::TSTORE},
      {LinxV5::PseudoMGATHER_MASK_SizeI, LinxV5Op::TileOPTMA::MGATHER_MASK},
      {LinxV5::PseudoMGATHER_GPR_Masked_SizeI,
       LinxV5Op::TileOPTMA::MGATHER},
      {LinxV5::PseudoMSCATTER_MASK_SizeI, LinxV5Op::TileOPTMA::MSCATTER_MASK},
      {LinxV5::PseudoMSCATTER_GPR_Masked_SizeI,
       LinxV5Op::TileOPTMA::MSCATTER},
      {LinxV5::PseudoMGATHER_ADD_SizeI, LinxV5Op::TileOPTMA::MGATHER_ADD},
      {LinxV5::PseudoMGATHER_ADD_Masked_SizeI,
       LinxV5Op::TileOPTMA::MGATHER_ADD},
      {LinxV5::PseudoMSCATTER_ADD_SizeI, LinxV5Op::TileOPTMA::MSCATTER_ADD},
      {LinxV5::PseudoMAMULBACC_SizeI, LinxV5Op::TileOPCUBE::MAMULB_ACC},
      {LinxV5::PseudoTGEMV_SizeI, LinxV5Op::TileOPCUBE::TGEMV},
      {LinxV5::PseudoTGEMV_BIAS_SizeI, LinxV5Op::TileOPCUBE::TGEMV_BIAS},
      {LinxV5::PseudoTGEMV_ACC_SizeI, LinxV5Op::TileOPCUBE::TGEMV_ACC},
      {LinxV5::PseudoTGEMVMX_SizeI, LinxV5Op::TileOPCUBE::TGEMVMX},
      {LinxV5::PseudoTGEMVMX_BIAS_SizeI, LinxV5Op::TileOPCUBE::TGEMVMX_BIAS},
      {LinxV5::PseudoTGEMVMX_ACC_SizeI, LinxV5Op::TileOPCUBE::TGEMVMX_ACC},
      {LinxV5::PseudoESAVE, LinxV5Op::TileOPTEPL::ESAVE},
      {LinxV5::PseudoERCOV, LinxV5Op::TileOPTEPL::ERCOV}};

  return PseudoToOpc.lookup(Opcode);
}

// isActiveMatrixPseudo identifies every active Matrix CUBE operation
// (TMATMUL/TMATMULMX family). Per the DavinciOO v5 contract every supported
// CUBE bundle must carry exactly one B.FPATR, so this predicate drives
// B.FPATR emission in expandPseudoCCall. The SharedRight and Higher variants
// are members of the same family and are included. The deleted
// TMATMUL*_FIXP opcodes (Function 9-14) are intentionally absent; they are
// reserved/illegal. TGEMV pseudos are added here once defined in
// LinxV5InstrInfo.td (Function 16/17/18/20/21/22).
bool isActiveMatrixPseudo(unsigned Opcode) {
  switch (Opcode) {
  case LinxV5::PseudoMAMULB_SizeI:
  case LinxV5::PseudoMAMULB_Masked_SizeI:
  case LinxV5::PseudoMAMULB_SharedRight_SizeI:
  case LinxV5::PseudoMAMULBAC_SizeI:
  case LinxV5::PseudoMAMULBACC_SizeI:
  case LinxV5::PseudoMAMULBMX_SizeI:
  case LinxV5::PseudoMAMULBMXB_SizeI:
  case LinxV5::PseudoMAMULBMXAC_SizeI:
  case LinxV5::PseudoMAMULBMXBAC_SizeI:
  case LinxV5::PseudoMAMULBMXACC_SizeI:
  case LinxV5::PseudoMAMULBMXBACC_SizeI:
  case LinxV5::PseudoTGEMV_SizeI:
  case LinxV5::PseudoTGEMV_BIAS_SizeI:
  case LinxV5::PseudoTGEMV_ACC_SizeI:
  case LinxV5::PseudoTGEMVMX_SizeI:
  case LinxV5::PseudoTGEMVMX_BIAS_SizeI:
  case LinxV5::PseudoTGEMVMX_ACC_SizeI:
    return true;
  default:
    return false;
  }
}

} // namespace llvm
