//===-- LinxV5Disassembler.cpp - Disassembler for LinxV5 ---------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file implements the LinxV5Disassembler class.
//
//===----------------------------------------------------------------------===//
#include "MCTargetDesc/LinxV5InstPrinter.h"

#include "MCTargetDesc/LinxV5BaseInfo.h"
#include "MCTargetDesc/LinxV5MCTargetDesc.h"
#include "MCTargetDesc/LinxV5TileMacroCatalog.h"
#include "MCTargetDesc/LinxV5TileMacroReport.h"
#include "TargetInfo/LinxV5TargetInfo.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/MC/MCContext.h"
#include "llvm/MC/MCDecoderOps.h"
#include "llvm/MC/MCDisassembler/MCDisassembler.h"
#include "llvm/MC/MCInst.h"
#include "llvm/MC/MCInstrInfo.h"
#include "llvm/MC/MCRegisterInfo.h"
#include "llvm/MC/MCSubtargetInfo.h"
#include "llvm/MC/TargetRegistry.h"
#include "llvm/Support/Endian.h"

using namespace llvm;

#define DEBUG_TYPE "linxv5-disassembler"

typedef MCDisassembler::DecodeStatus DecodeStatus;

namespace {
class LinxV5Disassembler : public MCDisassembler {
  std::unique_ptr<MCInstrInfo const> const MCII;

public:
  LinxV5Disassembler(const MCSubtargetInfo &STI, MCContext &Ctx,
                     MCInstrInfo const *MCII)
      : MCDisassembler(STI, Ctx), MCII(MCII) {}

  DecodeStatus getInstruction(MCInst &Instr, uint64_t &Size,
                              ArrayRef<uint8_t> Bytes, uint64_t Address,
                              raw_ostream &CStream) const override;
};
} // end anonymous namespace

static MCDisassembler *createLinxV5Disassembler(const Target &T,
                                                const MCSubtargetInfo &STI,
                                                MCContext &Ctx) {
  return new LinxV5Disassembler(STI, Ctx, T.createMCInstrInfo());
}

extern "C" LLVM_EXTERNAL_VISIBILITY void LLVMInitializeLinxV5Disassembler() {
  TargetRegistry::RegisterMCDisassembler(getTheLinx64V5Target(),
                                         createLinxV5Disassembler);
  TargetRegistry::RegisterMCDisassembler(getTheLinx64V5beTarget(),
                                         createLinxV5Disassembler);
}

static DecodeStatus DecodeLoopRegRegisterClass(MCInst &Inst, uint64_t RegNo,
                                               uint64_t Address,
                                               const MCDisassembler *Decoder) {
  uint64_t Enc = RegNo & 0x1f;
  assert(((RegNo >> 5) | 2) == 2 && "invalid LoopReg Ext encoding!");
  MCRegister Reg = MCRegister::NoRegister;
  switch (Enc)
  {
  case 0b00000:
    Reg = LinxV5::SIMT_LC0;
    break;
  case 0b00001:
    Reg = LinxV5::SIMT_LB0;
    break;
  case 0b00100:
    Reg = LinxV5::SIMT_LC1;
    break;
  case 0b00101:
    Reg = LinxV5::SIMT_LB1;
    break;
  case 0b01000:
    Reg = LinxV5::SIMT_LC2;
    break;
  case 0b01001:
    Reg = LinxV5::SIMT_LB2;
    break;
  default: return MCDisassembler::Fail;
  }
  Inst.addOperand(MCOperand::createReg(Reg));
  return MCDisassembler::Success;
}

static DecodeStatus DecodeMCSrcRegisterClass(MCInst &Inst, uint64_t RegNo,
                                             uint64_t Address,
                                             const MCDisassembler *Decoder) {
  if (RegNo >= 32)
    return MCDisassembler::Fail;

  MCRegister Reg;
  if (RegNo <= 23)
    Reg = LinxV5::R0 + RegNo;
  else if (RegNo <= 27)
    Reg = LinxV5::TOS1 + RegNo - 24;
  else
    Reg = LinxV5::UOS1 + RegNo - 28;

  Inst.addOperand(MCOperand::createReg(Reg));
  return MCDisassembler::Success;
}

static MCRegister DecodeMCDst(uint64_t RegNo) {
  if (RegNo >= 32)
    return MCRegister::NoRegister;

  MCRegister Reg;
  if (RegNo <= 23)
    Reg = LinxV5::R0 + RegNo;
  else if (RegNo == 24)
    Reg = LinxV5::TX2;
  else if (RegNo == 25)
    Reg = LinxV5::UX2;
  else if (RegNo == 26)
    Reg = LinxV5::TX4;
  else if (RegNo == 27)
    Reg = LinxV5::UX4;
  else if (RegNo == 30)
    Reg = LinxV5::U;
  else if (RegNo == 31)
    Reg = LinxV5::T;
  else
    return MCRegister::NoRegister;
  return Reg;
}

static DecodeStatus DecodeMCDstRegisterClass(MCInst &Inst, uint64_t RegNo,
                                             uint64_t Address,
                                             const MCDisassembler *Decoder) {
  MCRegister Reg = DecodeMCDst(RegNo);
  if (Reg == MCRegister::NoRegister)
    return MCDisassembler::Fail;

  Inst.addOperand(MCOperand::createReg(Reg));
  return MCDisassembler::Success;
}

static DecodeStatus
DecodeMCDstNoRARegisterClass(MCInst &Inst, uint64_t RegNo, uint64_t Address,
                             const MCDisassembler *Decoder) {
  MCRegister Reg = DecodeMCDst(RegNo);
  if (Reg == MCRegister::NoRegister || Reg == LinxV5::R10)
    return MCDisassembler::Fail;

  Inst.addOperand(MCOperand::createReg(Reg));
  return MCDisassembler::Success;
}

static DecodeStatus DecodeSIMT_SRCRegisterClass(MCInst &Inst, uint64_t RegNo,
                                                uint64_t Address,
                                                const MCDisassembler *Decoder) {
  MCRegister Reg;
  if (RegNo >= 0 && RegNo <= 3)
    Reg = LinxV5::SIMT_OSVT1 + RegNo;
  else if (RegNo <= 15)
    Reg = LinxV5::SIMT_OSVU1 + RegNo - 8;
  else if (RegNo <= 23)
    Reg = LinxV5::SIMT_OSVM1 + RegNo - 16;
  else if (RegNo <= 31)
    Reg = LinxV5::SIMT_OSVN1 + RegNo - 24;
  else if (RegNo >= 32 && RegNo <= 43)
    Reg = LinxV5::SIMT_RI0 + RegNo - 32;
  else if (RegNo >= 56 && RegNo <= 59)
    Reg = LinxV5::SIMT_OST1 + RegNo - 56;
  else if (RegNo >= 60 && RegNo <= 63)
    Reg = LinxV5::SIMT_OSU1 + RegNo - 60;
  else if (RegNo == 64)
    Reg = LinxV5::SIMT_LC0;
  else if (RegNo == 65)
    Reg = LinxV5::SIMT_LB0;
  else if (RegNo == 68)
    Reg = LinxV5::SIMT_LC1;
  else if (RegNo == 69)
    Reg = LinxV5::SIMT_LB1;
  else if (RegNo == 72)
    Reg = LinxV5::SIMT_LC2;
  else if (RegNo == 73)
    Reg = LinxV5::SIMT_LB2;
  else if (RegNo >= 80 && RegNo <= 87)
    Reg = LinxV5::SIMT_TA + RegNo - 80;
  else if (RegNo == 88)
    Reg = LinxV5::SIMT_TO;
  else if (RegNo >= 89 && RegNo <= 91)
    Reg = LinxV5::SIMT_TO1 + RegNo - 89;
  else if (RegNo == 92)
    Reg = LinxV5::SIMT_P;
  else if (RegNo == 95)
    Reg = LinxV5::R0;
  // v5: SIMT source reuse registers (extenc=11, RegNo 96-123) removed.
  else
    return MCDisassembler::Fail;

  Inst.addOperand(MCOperand::createReg(Reg));
  return MCDisassembler::Success;
}

static DecodeStatus DecodeSIMT_DSTRegisterClass(MCInst &Inst, uint64_t RegNo,
                                                uint64_t Address,
                                                const MCDisassembler *Decoder) {
  MCRegister Reg;
  if (RegNo == 0)
    Reg = LinxV5::SIMT_VT;
  else if (RegNo == 1)
    Reg = LinxV5::SIMT_VU;
  else if (RegNo == 2)
    Reg = LinxV5::SIMT_VM;
  else if (RegNo == 3)
    Reg = LinxV5::SIMT_VN;
  else if (RegNo >= 32 && RegNo <= 43)
    Reg = LinxV5::SIMT_RO0 + RegNo - 32;
  else if (RegNo == 62)
    Reg = LinxV5::SIMT_U;
  else if (RegNo == 63)
    Reg = LinxV5::SIMT_T;
  else if (RegNo == 92)
    Reg = LinxV5::SIMT_P;
  else
    return MCDisassembler::Fail;

  Inst.addOperand(MCOperand::createReg(Reg));
  return MCDisassembler::Success;
}

static DecodeStatus DecodeSIMT_SRC_VecRegisterClass(MCInst &Inst, uint64_t RegNo,
                                                uint64_t Address,
                                                const MCDisassembler *Decoder) {
  return DecodeSIMT_SRCRegisterClass(Inst, RegNo, Address, Decoder);
}

static DecodeStatus DecodeSIMT_SRC_ScalarRegisterClass(MCInst &Inst, uint64_t RegNo,
                                                uint64_t Address,
                                                const MCDisassembler *Decoder) {
  return DecodeSIMT_SRCRegisterClass(Inst, RegNo, Address, Decoder);
}

static DecodeStatus DecodeSIMT_DST_ScalarRegisterClass(MCInst &Inst, uint64_t RegNo,
                                                uint64_t Address,
                                                const MCDisassembler *Decoder) {
  return DecodeSIMT_DSTRegisterClass(Inst, RegNo, Address, Decoder);
}

static DecodeStatus DecodeSIMT_DST_VecRegisterClass(MCInst &Inst, uint64_t RegNo,
                                                uint64_t Address,
                                                const MCDisassembler *Decoder) {
  return DecodeSIMT_DSTRegisterClass(Inst, RegNo, Address, Decoder);
}

static DecodeStatus
DecodeSIMT_DST_CMP_ScalarRegisterClass(MCInst &Inst, uint64_t RegNo,
                                       uint64_t Address,
                                       const MCDisassembler *Decoder) {
  return DecodeSIMT_DSTRegisterClass(Inst, RegNo, Address, Decoder);
}

static DecodeStatus DecodeTILE_SRCRegisterClass(MCInst &Inst, uint64_t RegNo,
                                                uint64_t Address,
                                                const MCDisassembler *Decoder) {
  if (RegNo >= 64)
    return MCDisassembler::Fail;

  unsigned SourceIndex = 0;
  for (const MCOperand &Op : Inst) {
    if (Op.isReg() &&
        LinxV5MCRegisterClasses[LinxV5::TILE_SRCRegClassID].contains(
            Op.getReg()))
      ++SourceIndex;
  }

  bool Reuse = false;
  switch (Inst.getOpcode()) {
  default:
    break;
  case LinxV5::B_IOT_OneSrc_Dst_Reuse:
  case LinxV5::B_IOT_OneSrc_NoDst_Reuse:
  case LinxV5::B_IOT_TwoSrc_Dst_ReuseBoth:
  case LinxV5::B_IOT_TwoSrc_NoDst_ReuseBoth:
    Reuse = true;
    break;
  case LinxV5::B_IOT_TwoSrc_Dst_Reuse0:
  case LinxV5::B_IOT_TwoSrc_NoDst_Reuse0:
    Reuse = SourceIndex == 0;
    break;
  case LinxV5::B_IOT_TwoSrc_Dst_Reuse1:
  case LinxV5::B_IOT_TwoSrc_NoDst_Reuse1:
    Reuse = SourceIndex == 1;
    break;
  }

  MCRegister Reg;
  if (RegNo <= 15) {
    Reg = RegNo + (Reuse ? LinxV5::Tile_TOS1_RU : LinxV5::Tile_TOS1);
  } else if (RegNo <= 31) {
    Reg = RegNo - 16 +
          (Reuse ? LinxV5::Tile_UOS1_RU : LinxV5::Tile_UOS1);
  } else if (RegNo <= 47) {
    Reg = RegNo - 32 +
          (Reuse ? LinxV5::Tile_MOS1_RU : LinxV5::Tile_MOS1);
  } else {
    Reg = RegNo - 48 +
          (Reuse ? LinxV5::Tile_NOS1_RU : LinxV5::Tile_NOS1);
  }
  Inst.addOperand(MCOperand::createReg(Reg));
  return MCDisassembler::Success;
}

static DecodeStatus DecodeTILE_DSTRegisterClass(MCInst &Inst, uint64_t RegNo,
                                                uint64_t Address,
                                                const MCDisassembler *Decoder) {
  MCRegister Reg;
  if (RegNo == 0)
    Reg = LinxV5::Tile_T;
  else if (RegNo == 1)
    Reg = LinxV5::Tile_U;
  else if (RegNo == 2)
    Reg = LinxV5::Tile_M;
  else if (RegNo == 3)
    Reg = LinxV5::Tile_N;
  else if (RegNo == 4)
    Reg = LinxV5::Tile_ACC;
  else if (RegNo == 5)
    Reg = LinxV5::Tile_S;
  else
    return MCDisassembler::Fail;

  Inst.addOperand(MCOperand::createReg(Reg));
  return MCDisassembler::Success;
}

static DecodeStatus DecodeDep_SRCRegisterClass(MCInst &Inst, uint64_t RegNo,
                                                uint64_t Address,
                                                const MCDisassembler *Decoder) {
  MCRegister Reg;
  if (RegNo >= 9)
    return MCDisassembler::Fail;
  Reg = LinxV5::Dep_DOS0 + RegNo;
  Inst.addOperand(MCOperand::createReg(Reg));
  return MCDisassembler::Success;
}

template <unsigned N>
static DecodeStatus decodeSImmOperandAndLsl1(MCInst &Inst, uint64_t Imm,
                                             int64_t Address,
                                             const MCDisassembler *Decoder) {
  assert(isUInt<N>(Imm) && "Invalid immediate");
  // Sign-extend the number in the bottom N bits of Imm after accounting for
  // the fact that the N bit immediate is stored in N-1 bits (the LSB is
  // always zero)
  Inst.addOperand(MCOperand::createImm(SignExtend64<N>(Imm << 1)));
  return MCDisassembler::Success;
}

template <unsigned N>
static DecodeStatus decodeSImmOperandAndLsl3(MCInst &Inst, uint64_t Imm,
                                             int64_t Address,
                                             const MCDisassembler *Decoder) {
  assert(isUInt<N>(Imm) && "Invalid immediate");
  // Sign-extend the number in the bottom N bits of Imm after accounting for
  // the fact that the N bit immediate is stored in N-1 bits (the LSB is
  // always zero)
  Inst.addOperand(MCOperand::createImm(SignExtend64<N>(Imm << 3)));
  return MCDisassembler::Success;
}

template <unsigned N>
static DecodeStatus decodeUImmOperandAndLsl1(MCInst &Inst, uint64_t Imm,
                                             int64_t Address,
                                             const MCDisassembler *Decoder) {
  assert(isUInt<N>(Imm) && "Invalid immediate");
  // Sign-extend the number in the bottom N bits of Imm after accounting for
  // the fact that the N bit immediate is stored in N-1 bits (the LSB is
  // always zero)
  Inst.addOperand(MCOperand::createImm(Imm << 1));
  return MCDisassembler::Success;
}

template <unsigned N>
static DecodeStatus decodeUImmOperandAndPlus1(MCInst &Inst, uint64_t Imm,
                                             int64_t Address,
                                             const MCDisassembler *Decoder) {
  assert(isUInt<N>(Imm) && "Invalid immediate");
  // Plus 1 to the number
  Inst.addOperand(MCOperand::createImm(Imm + 1));
  return MCDisassembler::Success;
}

// Extract bits v[begin:end], where range is inclusive, and begin must be < 63.
static uint32_t extractBits(uint64_t v, uint32_t begin, uint32_t end) {
  return (v & ((1ULL << (begin + 1)) - 1)) >> end;
}

template <unsigned N>
static DecodeStatus decodeUImmOperand(MCInst &Inst, uint64_t Imm,
                                      int64_t Address,
                                      const MCDisassembler *Decoder) {
  assert(isUInt<N>(Imm) && "Invalid immediate");
  Inst.addOperand(MCOperand::createImm(Imm));
  return MCDisassembler::Success;
}

static DecodeStatus decodeArchitectureEnterType(
    MCInst &Inst, uint64_t Imm, int64_t Address,
    const MCDisassembler *Decoder) {
  if (Imm > 1)
    return MCDisassembler::Fail;
  Inst.addOperand(MCOperand::createImm(Imm));
  return MCDisassembler::Success;
}

template <unsigned N>
static DecodeStatus decodeSImmOperand(MCInst &Inst, uint64_t Imm,
                                      int64_t Address,
                                      const MCDisassembler *Decoder) {
  assert(isUInt<N>(Imm) && "Invalid immediate");
  // Sign-extend the number in the bottom N bits of Imm
  Inst.addOperand(MCOperand::createImm(SignExtend64<N>(Imm)));
  return MCDisassembler::Success;
}

template <unsigned N>
static DecodeStatus decodeSImmShiftN(MCInst &Inst, uint64_t Imm,
                                     int64_t Address,
                                     const MCDisassembler *Decoder) {
  assert(isUInt<N + 5>(Imm) && "Invalid immediate");
  uint64_t shift = Imm & 0x1f;
  uint64_t base = Imm >> 5;
  Inst.addOperand(MCOperand::createImm(SignExtend64<N>(base) << shift));
  return MCDisassembler::Success;
}

template <unsigned N>
static DecodeStatus decodeUImmShiftN(MCInst &Inst, uint64_t Imm,
                                     int64_t Address,
                                     const MCDisassembler *Decoder) {
  assert(isUInt<N + 5>(Imm) && "Invalid immediate");
  uint64_t shift = Imm & 0x1f;
  uint64_t base = Imm >> 5;
  Inst.addOperand(MCOperand::createImm((base) << shift));
  return MCDisassembler::Success;
}

template <class InsnType>
static DecodeStatus decodeFail(MCInst &Inst, const InsnType &insn,
                               int64_t Address, const MCDisassembler *Decoder) {
  return MCDisassembler::Fail;
}

// B.DATR/tile layout transport operand decoder. Receives the already
// extracted 5-bit layout code; only the active ISA assigned set decodes,
// and reserved codes (2,5,7,12..16,19) fail closed so a raw word with
// a reserved layout prints <unknown>.
template <typename InsnType>
static DecodeStatus decodeBArgFormat(MCInst &Inst, const InsnType &insn,
                                     int64_t Address,
                                     const MCDisassembler *Decoder) {
  uint64_t Code = static_cast<uint64_t>(insn) & 0x1f;
  switch (Code) {
  case LinxV5Op::ArgFormat::OHWI2NK:
  case LinxV5Op::ArgFormat::OIHW2NK:
  case LinxV5Op::ArgFormat::NORM:
  case LinxV5Op::ArgFormat::ND2DN:
  case LinxV5Op::ArgFormat::ND2ZN:
  case LinxV5Op::ArgFormat::ND2NZ:
  case LinxV5Op::ArgFormat::DN2ND:
  case LinxV5Op::ArgFormat::DN2ZN:
  case LinxV5Op::ArgFormat::DN2NZ:
  case LinxV5Op::ArgFormat::ZN2ND:
  case LinxV5Op::ArgFormat::ZN2DN:
  case LinxV5Op::ArgFormat::ZN2NZ:
  case LinxV5Op::ArgFormat::ND2M32:
  case LinxV5Op::ArgFormat::ND2M16:
  case LinxV5Op::ArgFormat::ND2N8:
  case LinxV5Op::ArgFormat::M322ND:
  case LinxV5Op::ArgFormat::M162ND:
  case LinxV5Op::ArgFormat::N82ND:
  case LinxV5Op::ArgFormat::NZ2ND:
  case LinxV5Op::ArgFormat::NZ2DN:
  case LinxV5Op::ArgFormat::CUBE_M32:
  case LinxV5Op::ArgFormat::NZ2ZN:
  case LinxV5Op::ArgFormat::CUBE_M16:
    Inst.addOperand(MCOperand::createImm(Code));
    return MCDisassembler::Success;
  default:
    return MCDisassembler::Fail; // reserved layout code
  }
}

// B.IOS SizeCode operand decoder. The operand decoder receives the
// already-extracted 4-bit field value (fieldFromInstruction(insn, 15, 4) in
// the generated table), not the full instruction word. SizeCode=0 is the
// source form; 1..12 are destination capacities; 13..15 are reserved and
// rejected.
template <typename InsnType>
static DecodeStatus decodeBIOSDstTSize(MCInst &Inst, const InsnType &insn,
                                       int64_t Address,
                                       const MCDisassembler *Decoder) {
  uint64_t SizeCode = static_cast<uint64_t>(insn) & 0xf;
  if (SizeCode > 12)
    return MCDisassembler::Fail; // reserved 13..15
  Inst.addOperand(MCOperand::createImm(SizeCode));
  return MCDisassembler::Success;
}

// B.IOT destination SizeCode operand decoder (Local SizeCode contract
// 1..10). A size code of 0 encodes the source-only form, and 11..15 are
// reserved, so an instruction word that lands on a B_IOT_*_Dst form with
// any of these must fail to decode as a destination (the decoder then falls
// through to the source-only form for SizeCode=0).
template <typename InsnType>
static DecodeStatus decodeBIOTDstSizeCode(MCInst &Inst, const InsnType &insn,
                                          int64_t Address,
                                          const MCDisassembler *Decoder) {
  uint64_t SizeCode = static_cast<uint64_t>(insn) & 0xf;
  if (SizeCode < 1 || SizeCode > 10)
    return MCDisassembler::Fail; // source form (0) or reserved (11..15)
  Inst.addOperand(MCOperand::createImm(SizeCode));
  return MCDisassembler::Success;
}

// B.SUBVIEW SubviewSizeCode operand decoder (ADR-0098): receives the
// already-extracted 4-bit field value; only 1..12 decode, 0/13..15 fail.
template <typename InsnType>
static DecodeStatus decodeSUBVIEWSizeCode(MCInst &Inst, const InsnType &insn,
                                          int64_t Address,
                                          const MCDisassembler *Decoder) {
  uint64_t SizeCode = static_cast<uint64_t>(insn) & 0xf;
  if (SizeCode < 1 || SizeCode > 12)
    return MCDisassembler::Fail; // reserved 0, 13..15
  Inst.addOperand(MCOperand::createImm(SizeCode));
  return MCDisassembler::Success;
}

// B.ASSEMBLE WriterSizeCode operand decoder (PTO-ISA #265): 0..12 decode;
// 13..15 reserved. Zero is reserved for discarded groups; whether a writer
// participates is a bundle-level property, so the decoder only enforces the
// raw range.
template <typename InsnType>
static DecodeStatus decodeWriterSizeCode(MCInst &Inst, const InsnType &insn,
                                         int64_t Address,
                                         const MCDisassembler *Decoder) {
  uint64_t SizeCode = static_cast<uint64_t>(insn) & 0xf;
  if (SizeCode > 12)
    return MCDisassembler::Fail; // reserved 13..15
  Inst.addOperand(MCOperand::createImm(SizeCode));
  return MCDisassembler::Success;
}

template <typename InsnType>
static DecodeStatus decodeCorePEMask(MCInst &Inst, const InsnType &Insn,
                                     uint64_t Address,
                                     const MCDisassembler *Decoder) {
  if (Insn == 0 || Insn > 15)
    return MCDisassembler::Fail;
  Inst.addOperand(MCOperand::createImm(Insn));
  return MCDisassembler::Success;
}

// PEMode operand decoder: receives the already-extracted 3-bit mode value
// (fieldFromInstruction(insn, 9, 3) in the generated table) and expands it
// back to the 4-bit semantic mask that the printer renders as mask=NNNN.
template <typename InsnType>
static DecodeStatus decodePEMode(MCInst &Inst, const InsnType &insn,
                                 int64_t Address,
                                 const MCDisassembler *Decoder) {
  uint64_t Mode = static_cast<uint64_t>(insn) & 0x7;
  Inst.addOperand(MCOperand::createImm(LinxV5PEMode::maskForMode(Mode)));
  return MCDisassembler::Success;
}

#include "LinxV5GenDisassemblerTables.inc"

enum DecoderNS {
  STD = 0b00,
  SYS = 0b01,
  FP = 0b10,
  Last = FP,
};

static bool isShareSpace(ArrayRef<uint8_t> Bytes) {
  if ((Bytes[0] & 0x7) == 0x3 || (Bytes[0] & 0x7) == 0x5)
    return true;
  return false;
}

static DecodeStatus decodeBIOTLifetimeEncoding(MCInst &MI, uint32_t Insn,
                                               uint64_t Address,
                                               const MCDisassembler *Decoder) {
  if ((Insn & 0x7f) != 0x13)
    return MCDisassembler::Fail;

  unsigned Func = fieldFromInstruction(Insn, 12, 3);
  bool TwoSources = Func == 0b010 || Func == 0b011 || Func == 0b100 ||
                    Func == 0b111;
  bool OneSourceReuse = Func == 0b101 && !fieldFromInstruction(Insn, 26, 1);
  if (!TwoSources && !OneSourceReuse)
    return MCDisassembler::Fail;
  if (Func == 0b101 && fieldFromInstruction(Insn, 27, 5) != 0)
    return MCDisassembler::Fail;

  // [18:15] is the destination SizeCode and [11:9] is the encoded PEMode; a
  // source-only form fixes both to zero.
  unsigned SizeCode = fieldFromInstruction(Insn, 15, 4);
  unsigned DstTile = fieldFromInstruction(Insn, 7, 2);
  bool HasDst = SizeCode != 0 || DstTile != 0;

  if (TwoSources) {
    bool Reuse0 = Func == 0b011 || Func == 0b100;
    bool Reuse1 = Func == 0b111 || Func == 0b100;
    if (HasDst)
      MI.setOpcode(Reuse0 && Reuse1 ? LinxV5::B_IOT_TwoSrc_Dst_ReuseBoth
                   : Reuse0         ? LinxV5::B_IOT_TwoSrc_Dst_Reuse0
                   : Reuse1         ? LinxV5::B_IOT_TwoSrc_Dst_Reuse1
                                    : LinxV5::B_IOT_TwoSrc_Dst);
    else
      MI.setOpcode(Reuse0 && Reuse1 ? LinxV5::B_IOT_TwoSrc_NoDst_ReuseBoth
                   : Reuse0         ? LinxV5::B_IOT_TwoSrc_NoDst_Reuse0
                   : Reuse1         ? LinxV5::B_IOT_TwoSrc_NoDst_Reuse1
                                    : LinxV5::B_IOT_TwoSrc_NoDst);
  } else {
    MI.setOpcode(HasDst ? LinxV5::B_IOT_OneSrc_Dst_Reuse
                        : LinxV5::B_IOT_OneSrc_NoDst_Reuse);
  }

  // Operand order mirrors the generated decoder: definitions first, then the
  // PEMode, the destination SizeCode, the last flag, and the sources.
  if (HasDst && DecodeTILE_DSTRegisterClass(MI, DstTile, Address, Decoder) ==
                    MCDisassembler::Fail)
    return MCDisassembler::Fail;
  if (decodePEMode(MI, fieldFromInstruction(Insn, 9, 3), Address, Decoder) ==
      MCDisassembler::Fail)
    return MCDisassembler::Fail;
  if (HasDst &&
      decodeBIOTDstSizeCode(MI, SizeCode, Address, Decoder) ==
          MCDisassembler::Fail)
    return MCDisassembler::Fail;
  if (decodeUImmOperand<1>(MI, fieldFromInstruction(Insn, 19, 1), Address,
                           Decoder) == MCDisassembler::Fail)
    return MCDisassembler::Fail;

  if (DecodeTILE_SRCRegisterClass(MI, fieldFromInstruction(Insn, 20, 6),
                                  Address, Decoder) == MCDisassembler::Fail)
    return MCDisassembler::Fail;
  if (TwoSources &&
      DecodeTILE_SRCRegisterClass(MI, fieldFromInstruction(Insn, 26, 6),
                                  Address, Decoder) == MCDisassembler::Fail)
    return MCDisassembler::Fail;
  return MCDisassembler::Success;
}

// PTO-ISA 0.58.4 ADR-0098 range modifiers: fail-closed validation of a
// decoded B.SUBVIEW/B.ASSEMBLE word. The field-level operand decoders
// enforce raw ranges, but the following cross-field contracts can only be
// checked against the full word:
//   B.SUBVIEW: SubviewSizeCode must be 1..12; RegSrc 0..23
//   B.ASSEMBLE: WriterSizeCode 0..12 raw (13..15 reserved); RegSrc 0..23
// Any violation makes the word fail to decode (<unknown>) instead of
// printing a semantically-illegal instruction.
static bool subviewWordIllegal(uint64_t Insn) {
  uint64_t SubviewSizeCode = (Insn >> 7) & 0xf;
  if (SubviewSizeCode < 1 || SubviewSizeCode > 12)
    return true;
  uint64_t RegSrc = (Insn >> 15) & 0x1f;
  if (RegSrc > 23)
    return true;
  return false;
}

static bool assembleWordIllegal(uint64_t Insn) {
  // PTO-ISA #265: field 5 is WriterSizeCode, the current writer extent.
  // Raw values 0..12 decode in every phase (zero is reserved for discarded
  // groups); INIT parent capacity comes from the allocating destination
  // B.IOT, so no INIT<->zero cross-field rule applies to the bare word.
  uint64_t WriterSizeCode = (Insn >> 7) & 0xf;
  if (WriterSizeCode > 12)
    return true; // reserved 13..15
  uint64_t RegSrc = (Insn >> 15) & 0x1f;
  if (RegSrc > 23)
    return true;
  return false;
}

static DecodeStatus decodeOneLinxV5Instruction(MCInst &MI, uint64_t &Size,
                                               ArrayRef<uint8_t> Bytes,
                                               uint64_t Address,
                                               const MCDisassembler *Decoder,
                                               const MCSubtargetInfo &STI) {
  uint64_t Insn;
  DecodeStatus Result;

  if (Bytes.empty()) {
    Size = 0;
    return MCDisassembler::Fail;
  }
  if (Bytes.size() >= 2 &&
      (support::endian::read16le(Bytes.data()) & 0xf0ff) == 0x001f) {
    Size = Bytes.size() >= 8 ? 8 : 0;
    if (!Size) return MCDisassembler::Fail;
    unsigned Scope = (Bytes[1] & 3);
    unsigned Length = (Bytes[1] >> 2) & 3;
    if (Scope == 3 || Length == 3) return MCDisassembler::Fail;
    unsigned InnerBytes = 2 * (Length + 1);
    for (unsigned I = 2 + InnerBytes; I < 8; ++I)
      if (Bytes[I]) return MCDisassembler::Fail;
    uint64_t DecodedSize = 0;
    // Preserve the base decoder's canonical ignored-field aliases and use
    // outer TPC for PC-relative operands. The payload is never a second insn.
    DecodeStatus Inner = decodeOneLinxV5Instruction(
        MI, DecodedSize, Bytes.slice(2, InnerBytes), Address, Decoder, STI);
    if (Inner == MCDisassembler::Fail || DecodedSize != InnerBytes)
      return MCDisassembler::Fail;
    unsigned Scoped = LinxV5Shareability::scopedOpcode(MI.getOpcode(), Scope);
    if (!Scoped) return MCDisassembler::Fail;
    MI.setOpcode(Scoped);
    return Inner;
  }
  if ((Bytes[0] & 0xf) == 0xf) {
    if (Bytes.size() < 8) {
      Size = 0;
      return MCDisassembler::Fail;
    }
    Size = 8;
    Insn = support::endian::read64le(Bytes.data());
    Result = decodeInstruction(DecoderTable64, MI, Insn, Address, Decoder, STI);
  } else {
    if ((Bytes[0] & 0xf) == 0xe) { // HL.BSTART.STD/SYS/FP
      if (Bytes.size() < 6) {
        Size = 0;
        return MCDisassembler::Fail;
      }
      Size = 6;
      Insn = support::endian::read32le(Bytes.data()) |
             (uint64_t(support::endian::read16le(Bytes.data() + 4)) << 32);
      Result =
          decodeInstruction(DecoderTable48, MI, Insn, Address, Decoder, STI);
    } else if ((Bytes[0] & 0x1) == 0x1 && (Bytes[0] & 0xf) != 0xf) {
      if (Bytes.size() < 4) {
        Size = 0;
        return MCDisassembler::Fail;
      }
      Size = 4;
      Insn = support::endian::read32le(Bytes.data());
      if ((Insn & 0xe0fff) == 0xc0043 && ((Insn >> 12) & 7) >= 4 &&
          ((Insn >> 12) & 7) <= 6 &&
          (((Insn >> 20) & 31) > 23 || ((Insn >> 25) & 31) > 23 ||
           (((Insn >> 12) & 7) != 6 && ((Insn >> 30) & 1))))
        return MCDisassembler::Fail;
      // PTO-ISA 0.58.4 ADR-0098 range modifiers: reject words that hit the
      // B.SUBVIEW/B.ASSEMBLE match but carry an illegal cross-field
      // combination, before the table decoder can print them. Size stays 4
      // so the disassembler skips the whole word and re-aligns (<unknown>
      // is printed for the illegal word, then decoding continues).
      if (((Insn & 0x787f) == 0x0053 && subviewWordIllegal(Insn)) ||
          ((Insn & 0x707f) == 0x1053 && assembleWordIllegal(Insn))) {
        return MCDisassembler::Fail;
      }
      // B.IOS bit 26 is defined only for a source (SizeCode=0). A destination
      // carrying it is reserved rather than a second spelling of the same ID.
      if ((Insn & 0xf00871ffULL) == 0x00001013ULL &&
          fieldFromInstruction(Insn, 15, 4) != 0 &&
          fieldFromInstruction(Insn, 26, 1) != 0)
        return MCDisassembler::Fail;
      // Canonicalize assigned non-writing/ignored aliases before decoding.
      // These fields are not operands of the canonical PTO assembly syntax.
      if ((Insn & 0x707f) == 0x7009 || (Insn & 0x707f) == 0x7029)
        Insn &= ~uint64_t(0xf80); // PRF/PRFI.U RegDst is ignored.
      if ((Insn & 0x7800707f) == 0x0000000b ||
          (Insn & 0x7800707f) == 0x0800000b ||
          (Insn & 0x7800707f) == 0x1000000b ||
          (Insn & 0x7800707f) == 0x1800000b)
        Insn &= ~uint64_t(0x1f00000); // LR SrcZero is an ignored alias.
      unsigned Func = (Insn >> 12) & 7;
      bool AtomicResult = (Insn & 0x7f) == 0x1b ||
                          ((Insn & 0x7f) == 0x0b &&
                           (Func == 0 || Func == 1 || Func == 2 ||
                            Func == 4 || Func == 6));
      unsigned Dst = (Insn >> 7) & 31;
      if (AtomicResult && Dst >= 24 && Dst <= 29)
        Insn &= ~uint64_t(0xf80); // Canonical discard spelling is zero.
      Result =
          decodeInstruction(DecoderTable32, MI, Insn, Address, Decoder, STI);
      // The generated decoder only covers the non-lifetime B.IOT variants;
      // the additive reuse/last-use forms fall back to the lifetime decoder.
      if (Result == MCDisassembler::Fail) {
        MI.clear();
        Result = decodeBIOTLifetimeEncoding(MI, static_cast<uint32_t>(Insn),
                                            Address, Decoder);
      }
    } else {
      if (Bytes.size() < 2) {
        Size = 0;
        return MCDisassembler::Fail;
      }
      Size = 2;
      Insn = support::endian::read16le(Bytes.data());
      Result =
          decodeInstruction(DecoderTable16, MI, Insn, Address, Decoder, STI);
    }
  }

  return Result;
}

static bool equalIgnoringUnderscores(StringRef LHS, StringRef RHS) {
  size_t LI = 0;
  size_t RI = 0;
  while (true) {
    while (LI != LHS.size() && LHS[LI] == '_')
      ++LI;
    while (RI != RHS.size() && RHS[RI] == '_')
      ++RI;
    if (LI == LHS.size() || RI == RHS.size())
      return LI == LHS.size() && RI == RHS.size();
    if (LHS[LI++] != RHS[RI++])
      return false;
  }
}

static bool tryDecodeTileMacro(MCInst &MI, uint64_t &Size,
                               ArrayRef<uint8_t> Bytes, uint64_t Address,
                               const MCDisassembler *Decoder,
                               const MCSubtargetInfo &STI,
                               const MCInstrInfo &MII) {
  MCInst Header;
  uint64_t HeaderSize = 0;
  if (decodeOneLinxV5Instruction(Header, HeaderSize, Bytes, Address, Decoder,
                                 STI) != MCDisassembler::Success)
    return false;

  TileMacroHeaderKind HeaderKind;
  unsigned Selector = 0;
  unsigned DataType = 0;
  const TileMacroOperationDesc *Operation = nullptr;
  if (Header.getOpcode() == LinxV5::BSTART_TEPL_NoMode &&
      Header.getNumOperands() == 2) {
    HeaderKind = TileMacroHeaderKind::TEPL;
    DataType = Header.getOperand(0).getImm();
    Selector = Header.getOperand(1).getImm();
  } else if (Header.getOpcode() == LinxV5::BSTART_TMA &&
             Header.getNumOperands() == 2) {
    HeaderKind = TileMacroHeaderKind::TLSU;
    DataType = Header.getOperand(0).getImm();
    Selector = Header.getOperand(1).getImm();
    if (Selector == 6 || Selector == 7)
      return false;
  } else if (Header.getOpcode() == LinxV5::BSTART_TIMG2COL &&
             Header.getNumOperands() == 1) {
    HeaderKind = TileMacroHeaderKind::TLSU;
    DataType = Header.getOperand(0).getImm();
    Selector = 28;
  } else if (Header.getOpcode() == LinxV5::BSTART_CUBE &&
             Header.getNumOperands() == 2) {
    HeaderKind = TileMacroHeaderKind::CUBE;
    DataType = Header.getOperand(0).getImm();
    Selector = Header.getOperand(1).getImm();
  } else if (Header.getOpcode() == LinxV5::BSTART_GMOV &&
             Header.getNumOperands() == 1) {
    HeaderKind = TileMacroHeaderKind::GMOV;
    DataType = Header.getOperand(0).getImm();
    Selector = 13;
  } else if (Header.getNumOperands() == 1 &&
             Header.getOperand(0).isImm()) {
    // Standalone PTO 0.58.7 headers use dedicated opcodes and carry only the
    // dtype operand. Recover their catalog identity from the TableGen opcode
    // name so every exact TLSU/CUBE form remains eligible for macro folding.
    StringRef OpcodeName = MII.getName(Header.getOpcode());
    if (!OpcodeName.consume_front("BSTART_"))
      return false;
    for (unsigned I = 0; I != TileMacroOperationCount; ++I) {
      const TileMacroOperationDesc &Candidate = TileMacroOperations[I];
      if ((Candidate.HeaderKind == TileMacroHeaderKind::TLSU ||
           Candidate.HeaderKind == TileMacroHeaderKind::CUBE) &&
          equalIgnoringUnderscores(OpcodeName, Candidate.Mnemonic)) {
        Operation = &Candidate;
        HeaderKind = Candidate.HeaderKind;
        Selector = Candidate.Selector;
        DataType = Header.getOperand(0).getImm();
        break;
      }
    }
    if (!Operation)
      return false;
  } else {
    return false;
  }

  if (!Operation) {
    for (unsigned I = 0; I != TileMacroOperationCount; ++I) {
      if (TileMacroOperations[I].HeaderKind == HeaderKind &&
          TileMacroOperations[I].Selector == Selector) {
        Operation = &TileMacroOperations[I];
        break;
      }
    }
  }
  if (!Operation)
    return false;

  uint64_t Offset = HeaderSize;
  SmallVector<MCInst, 16> Commands;
  enum class TileMacroBoundary : unsigned {
    ExplicitBSTOP,
    NextBSTART,
    EndOfSection,
    NextNonModifier,
    NextStandaloneModifier,
    DecodeFailure,
    Limit,
  };
  TileMacroBoundary Boundary = TileMacroBoundary::EndOfSection;
  while (true) {
    if (Offset >= Bytes.size()) {
      Boundary = TileMacroBoundary::EndOfSection;
      break;
    }
    MCInst Command;
    uint64_t CommandSize = 0;
    if (decodeOneLinxV5Instruction(Command, CommandSize, Bytes.slice(Offset),
                                   Address + Offset, Decoder,
                                   STI) != MCDisassembler::Success) {
      Boundary = TileMacroBoundary::DecodeFailure;
      break;
    }
    uint64_t TSFlags = MII.get(Command.getOpcode()).TSFlags;
    // TRACE is a standalone annotation, not part of the TileOp expansion.
    // Leave its bytes for the next getInstruction call.
    if (Command.getOpcode() == LinxV5::B_HINT_TRACE_BEGIN ||
        Command.getOpcode() == LinxV5::B_HINT_TRACE_END) {
      Boundary = TileMacroBoundary::NextStandaloneModifier;
      break;
    }
    if (Command.getOpcode() == LinxV5::BSTOP ||
        Command.getOpcode() == LinxV5::BSTOP_C) {
      Commands.push_back(Command);
      Offset += CommandSize;
      Boundary = TileMacroBoundary::ExplicitBSTOP;
      break;
    }
    if (LinxV5II::isBSTART(TSFlags) && !LinxV5II::isBlockModifier(TSFlags)) {
      // A repeated header may begin a continuation generation, but the
      // catalog currently describes one binder generation per macro.  Do not
      // consume the next header (or speculate over its body): doing so would
      // make a fail-closed physical disassembly skip instructions.  The next
      // call to getInstruction will decode the continuation independently.
      Boundary = TileMacroBoundary::NextBSTART;
      break;
    }
    if (!LinxV5II::isBlockModifier(TSFlags)) {
      Boundary = TileMacroBoundary::NextNonModifier;
      break;
    }
    Commands.push_back(Command);
    Offset += CommandSize;
    if (Commands.size() == 32) {
      Boundary = TileMacroBoundary::Limit;
      break;
    }
  }
  ArrayRef<MCInst> Body = Commands;
  if (!Body.empty() && (Body.back().getOpcode() == LinxV5::BSTOP ||
                        Body.back().getOpcode() == LinxV5::BSTOP_C))
    Body = Body.drop_back();
  bool NonCanonicalBoundary = Boundary == TileMacroBoundary::DecodeFailure ||
                              Boundary == TileMacroBoundary::Limit;

  struct IOTShape {
    unsigned Sources = 0;
    bool Destination = false;
    unsigned Mask = 0;
    bool Last = false;
  };
  auto decodeIOTShape = [&](const MCInst &Inst, IOTShape &Shape) {
    switch (Inst.getOpcode()) {
    case LinxV5::B_IOT_NoSrc_Dst:
      Shape.Destination = true;
      Shape.Mask = Inst.getOperand(1).getImm();
      Shape.Last = Inst.getOperand(3).getImm();
      return true;
    case LinxV5::B_IOT_OneSrc_Dst:
    case LinxV5::B_IOT_OneSrc_Dst_Reuse:
      Shape.Sources = 1;
      Shape.Destination = true;
      Shape.Mask = Inst.getOperand(1).getImm();
      Shape.Last = Inst.getOperand(3).getImm();
      return true;
    case LinxV5::B_IOT_TwoSrc_Dst:
    case LinxV5::B_IOT_TwoSrc_Dst_Reuse0:
    case LinxV5::B_IOT_TwoSrc_Dst_Reuse1:
    case LinxV5::B_IOT_TwoSrc_Dst_ReuseBoth:
      Shape.Sources = 2;
      Shape.Destination = true;
      Shape.Mask = Inst.getOperand(1).getImm();
      Shape.Last = Inst.getOperand(3).getImm();
      return true;
    case LinxV5::B_IOT_OneSrc_NoDst:
    case LinxV5::B_IOT_OneSrc_NoDst_Reuse:
      Shape.Sources = 1;
      Shape.Mask = Inst.getOperand(0).getImm();
      Shape.Last = Inst.getOperand(1).getImm();
      return true;
    case LinxV5::B_IOT_TwoSrc_NoDst:
    case LinxV5::B_IOT_TwoSrc_NoDst_Reuse0:
    case LinxV5::B_IOT_TwoSrc_NoDst_Reuse1:
    case LinxV5::B_IOT_TwoSrc_NoDst_ReuseBoth:
      Shape.Sources = 2;
      Shape.Mask = Inst.getOperand(0).getImm();
      Shape.Last = Inst.getOperand(1).getImm();
      return true;
    default:
      return false;
    }
  };
  auto bindingForMember =
      [&](const TileMacroFormDesc &Form,
          unsigned MemberIndex) -> const TileMacroBindingDesc * {
    for (unsigned I = 0; I != Form.NumBindings; ++I) {
      const auto &Binding = TileMacroBindings[Form.FirstBinding + I];
      if (MemberIndex >= Binding.FirstMember &&
          MemberIndex < Binding.FirstMember + Binding.NumMembers)
        return &Binding;
    }
    return nullptr;
  };
  auto isLocalDestination = [&](TileMacroBindingKind Kind) {
    return Kind == TileMacroBindingKind::LocalDestination ||
           Kind == TileMacroBindingKind::PredicateTileDestination ||
           Kind == TileMacroBindingKind::PredicateCellDestination;
  };
  auto hasTarget = [&](const TileMacroFormDesc &Form, TileMacroTargetKind Kind,
                       TileMacroTargetSlot Slot, int Group) {
    for (unsigned I = 0; I != Form.NumConfigs; ++I) {
      const auto &Config = TileMacroConfigs[Form.FirstConfig + I];
      for (unsigned T = 0; T != Config.NumTargets; ++T) {
        const auto &Target = TileMacroConfigTargets[Config.FirstTarget + T];
        if (Target.Kind == Kind && Target.Slot == Slot &&
            (Group < 0 || Target.Group == Group))
          return true;
      }
    }
    return false;
  };
  auto targetConfig =
      [&](const TileMacroFormDesc &Form, TileMacroTargetKind Kind,
          TileMacroTargetSlot Slot) -> const TileMacroConfigDesc * {
    for (unsigned I = 0; I != Form.NumConfigs; ++I) {
      const auto &Config = TileMacroConfigs[Form.FirstConfig + I];
      for (unsigned T = 0; T != Config.NumTargets; ++T) {
        const auto &Target = TileMacroConfigTargets[Config.FirstTarget + T];
        if (Target.Kind == Kind && Target.Slot == Slot)
          return &Config;
      }
    }
    return nullptr;
  };
  auto conditionEnabled = [&](StringRef Condition, const MCInst *FPATR) {
    if (Condition.empty())
      return true;
    if (Condition == "DataType=U8")
      return DataType == LinxV5Op::DataType::U8;
    if (Condition == "AType requires MX scale")
      return LinxV5Op::matrixMXTypeNeedsScale(DataType);
    if (Condition == "BType requires MX scale") {
      unsigned Type = DataType;
      if (!Body.empty() && Body.front().getOpcode() == LinxV5::BDATR)
        Type = Body.front().getOperand(2).getImm();
      return LinxV5Op::matrixMXTypeNeedsScale(Type);
    }
    if (!FPATR || FPATR->getNumOperands() != 10)
      return false;
    if (Condition == "RowMax&&RowMaxInit")
      return FPATR->getOperand(3).getImm() && FPATR->getOperand(5).getImm();
    if (Condition == "PreMode=vector")
      return LinxV5Op::tileMacroPreQuantVector(FPATR->getOperand(0).getImm());
    if (Condition == "PreMode=scalar")
      return LinxV5Op::tileMacroPreQuantScalar(FPATR->getOperand(0).getImm());
    if (Condition == "PostMode=vector")
      return FPATR->getOperand(1).getImm() == 3;
    if (Condition == "PostMode=scalar")
      return FPATR->getOperand(1).getImm() == 2;
    if (Condition == "RowMax")
      return FPATR->getOperand(3).getImm() != 0;
    if (Condition == "GroupMax")
      return FPATR->getOperand(4).getImm() != 0;
    if (Condition == "CScale")
      return FPATR->getOperand(9).getImm() != 0;
    return false;
  };

  auto matchesForm = [&](const TileMacroFormDesc &Form,
                         bool AllowAdjacentIOTCompaction) {
    if (!Form.CanonicalWithoutRuntimeState)
      return false;
    const TileMacroConfigDesc *HeaderConfig = targetConfig(
        Form, TileMacroTargetKind::Header, TileMacroTargetSlot::DataType);
    if (!HeaderConfig)
      return false;
    StringRef HeaderField = HeaderConfig->Field;
    if ((HeaderField == "U8" && DataType != LinxV5Op::DataType::U8) ||
        (HeaderField == "U32" && DataType != LinxV5Op::DataType::U32) ||
        (HeaderField == "DTYPE_NONE" &&
         DataType != LinxV5Op::DataType::EMPTY_DataType))
      return false;

    const bool IndexedRange = StringRef(Form.FormID).contains("-range");
    unsigned RangePosition = UINT_MAX;
    unsigned Pos = 0;
    const MCInst *DATR = nullptr;
    const MCInst *FPATR = nullptr;
    // B.DATR/B.FPATR are header commands: they may also appear after the
    // binders (e.g. the row-expand layout selector follows B.IOT/B.SUBVIEW),
    // so pick the first of each anywhere in the modifier stream and mark the
    // position consumed below.
    unsigned DATRIndex = UINT_MAX, FPATRIndex = UINT_MAX;
    for (unsigned I = 0; I != Body.size(); ++I) {
      if (((Body[I].getOpcode() == LinxV5::BDATR ||
            Body[I].getOpcode() == LinxV5::BDATR_EXEC_MASK) && DATR) ||
          (Body[I].getOpcode() == LinxV5::B_FPATR && FPATR))
        return false;
      if ((Body[I].getOpcode() == LinxV5::BDATR ||
           Body[I].getOpcode() == LinxV5::BDATR_EXEC_MASK) &&
          DATRIndex == UINT_MAX) {
        DATR = &Body[I];
        DATRIndex = I;
      }
      if (Body[I].getOpcode() == LinxV5::B_FPATR && FPATRIndex == UINT_MAX) {
        FPATR = &Body[I];
        FPATRIndex = I;
      }
    }
    while (Pos < Body.size() &&
           (Body[Pos].getOpcode() == LinxV5::BDATR ||
            Body[Pos].getOpcode() == LinxV5::BDATR_EXEC_MASK ||
            Body[Pos].getOpcode() == LinxV5::B_FPATR))
      ++Pos;

    bool AllowsDATR = false;
    bool RequiresDATR = false;
    bool AllowsFPATR = false;
    bool RequiresFPATR = false;
    for (unsigned I = 0; I != Form.NumConfigs; ++I) {
      const auto &Config = TileMacroConfigs[Form.FirstConfig + I];
      for (unsigned T = 0; T != Config.NumTargets; ++T) {
        const auto &Target = TileMacroConfigTargets[Config.FirstTarget + T];
        if (Target.Kind == TileMacroTargetKind::DATR) {
          AllowsDATR = true;
          RequiresDATR |= !Config.Optional && !Config.Default;
        }
        if (Target.Kind == TileMacroTargetKind::FPATR) {
          AllowsFPATR = true;
          RequiresFPATR |= !Config.Optional;
        }
      }
    }
    if (StringRef(Form.Spelling).startswith("TSTORE.ATOMIC_") && !DATR)
      return false;
    if ((DATR && !AllowsDATR) || (!DATR && RequiresDATR) ||
        (FPATR && !AllowsFPATR) || (!FPATR && RequiresFPATR))
      return false;
    if (DATR) {
      bool ExecutionMask = hasTarget(Form, TileMacroTargetKind::DATR,
                                     TileMacroTargetSlot::PredInv, -1);
      // Zero-valued mask attributes decode as the ordinary eight-field DATR.
      if (DATR->getNumOperands() != (ExecutionMask ? 10u : 8u) &&
          !(IndexedRange && ExecutionMask && DATR->getNumOperands() == 8))
        return false;
      unsigned Layout = DATR->getOperand(0).getImm();
      unsigned Canon = DATR->getOperand(1).getImm();
      unsigned DstType = DATR->getOperand(2).getImm();
      unsigned Pad = DATR->getOperand(3).getImm();
      unsigned Cmp = DATR->getOperand(4).getImm();
      unsigned Round = DATR->getOperand(5).getImm();
      unsigned Sat = DATR->getOperand(6).getImm();
      unsigned Byte = DATR->getOperand(7).getImm();
      if (StringRef(Form.Spelling) == "TSTORE" && Canon != 0)
        return false;
      if (Operation->HeaderKind == TileMacroHeaderKind::CUBE && (Pad & 2) &&
          !StringRef(Operation->Mnemonic).endswith("_ACC"))
        return false;
      if (!hasTarget(Form, TileMacroTargetKind::DATR,
                     TileMacroTargetSlot::Layout, -1) &&
          Layout != 0)
        return false;
      const auto *LayoutConfig = targetConfig(Form, TileMacroTargetKind::DATR,
                                              TileMacroTargetSlot::Layout);
      if (LayoutConfig && StringRef(LayoutConfig->Field) == "WeightLayout" &&
          !LinxV5Op::isWeightLayout(Layout))
        return false;
      if (LayoutConfig && StringRef(LayoutConfig->Field) == "CubeLayout") {
        if ((StringRef(Form.Spelling).startswith("TLOAD") &&
             !LinxV5Op::isCubeLoadConversion(Layout)) ||
            (StringRef(Form.Spelling).startswith("TSTORE") &&
             !LinxV5Op::isCubeStoreConversion(Layout)))
          return false;
      }
      if (LayoutConfig && StringRef(LayoutConfig->Field) == "Layout") {
        if ((StringRef(Form.Spelling) == "TLOAD" &&
             LinxV5Op::isCubeLoadConversion(Layout)) ||
            (StringRef(Form.Spelling).startswith("TSTORE") &&
             LinxV5Op::isCubeStoreConversion(Layout)))
          return false;
      }
      if (!hasTarget(Form, TileMacroTargetKind::DATR,
                     TileMacroTargetSlot::Canonicalize, -1) &&
          Canon != 0)
        return false;
      if (!hasTarget(Form, TileMacroTargetKind::DATR,
                     TileMacroTargetSlot::DataType, -1) &&
          DstType != LinxV5Op::DataType::EMPTY_DataType)
        return false;
      if (!hasTarget(Form, TileMacroTargetKind::DATR,
                     TileMacroTargetSlot::CMode, -1) &&
          Cmp != 0)
        return false;
      const auto *CModeConfig = targetConfig(Form, TileMacroTargetKind::DATR,
                                             TileMacroTargetSlot::CMode);
      if (CModeConfig && CModeConfig->Constraint &&
          StringRef(CModeConfig->Constraint).startswith("Atomic")) {
        unsigned Expected = StringSwitch<unsigned>(
            StringRef(CModeConfig->Constraint).drop_front(6))
            .Case("ADD", 0).Case("MIN", 1).Case("MAX", 2)
            .Case("AND", 3).Case("OR", 4).Case("XOR", 5)
            .Case("INC", 6).Case("DEC", 7).Default(32);
        if (Cmp != Expected || Canon != LinxV5Op::Canon::CANON ||
            !LinxV5Op::atomicTStoreDataTypeLegal(Cmp, DataType) ||
            Layout == LinxV5Op::ArgFormat::N82ND)
          return false;
      }
      if (!hasTarget(Form, TileMacroTargetKind::DATR,
                     TileMacroTargetSlot::RMode, -1) &&
          Round != 0)
        return false;
      if (!hasTarget(Form, TileMacroTargetKind::DATR, TileMacroTargetSlot::Sat,
                     -1) &&
          Sat != 0)
        return false;
      const auto *PadConfig =
          targetConfig(Form, TileMacroTargetKind::DATR,
                       TileMacroTargetSlot::PadValueOrByteId);
      if (PadConfig && StringRef(PadConfig->Field) == "CCTRL" &&
          PadConfig->Constraint &&
          StringRef(PadConfig->Constraint) == "InternalAccHint" && Pad != 2)
        return false;
      if (!PadConfig) {
        bool OrdinaryStore = StringRef(Operation->Mnemonic) == "TSTORE" &&
                             !LinxV5Op::isCubeStoreConversion(Layout);
        unsigned DefaultPad =
            Operation->HeaderKind == TileMacroHeaderKind::CUBE || OrdinaryStore
                ? LinxV5Op::PadValue::Zero
                : LinxV5Op::PadValue::Null;
        if (Pad != DefaultPad || Byte != 0)
          return false;
      }
      if (PadConfig && StringRef(PadConfig->Field) == "PadValue" && Byte != 0)
        return false;
      if (PadConfig && StringRef(PadConfig->Field) == "CCTRL" && Byte != 0)
        return false;
      if (PadConfig && StringRef(PadConfig->Field) == "PadValueOrByteId" &&
          Pad != LinxV5Op::PadValue::Null && Byte != 0)
        return false;

    }

    bool SeenDim[3] = {false, false, false};
    SmallVector<unsigned, 3> DimPositions;
    for (unsigned I = 0; I != Body.size(); ++I) {
      if (Body[I].getOpcode() != LinxV5::B_DIM &&
          Body[I].getOpcode() != LinxV5::C_B_DIMI)
        continue;
      unsigned Slot = Body[I].getOperand(0).getImm();
      if (Slot >= 3 || SeenDim[Slot])
        return false;
      TileMacroTargetSlot TargetSlot = Slot == 0   ? TileMacroTargetSlot::LB0
                                       : Slot == 1 ? TileMacroTargetSlot::LB1
                                                   : TileMacroTargetSlot::LB2;
      if (!hasTarget(Form, TileMacroTargetKind::DIM, TargetSlot, -1))
        return false;
      SeenDim[Slot] = true;
      DimPositions.push_back(I);
    }
    for (unsigned I = 0; I != Form.NumConfigs; ++I) {
      const auto &Config = TileMacroConfigs[Form.FirstConfig + I];
      if (!Config.Constraint || !Config.IsDimension)
        continue;
      const auto *Target = targetConfig(Form, TileMacroTargetKind::DIM,
                                       TileMacroTargetSlot::LB0);
      if (StringRef(Config.Field) != "M" || !Target)
        continue;
      bool Unit = true;
      for (unsigned P : DimPositions) {
        const auto &D = Body[P];
        if (D.getOperand(0).getImm() == 0)
          Unit = D.getOpcode() == LinxV5::C_B_DIMI
                     ? D.getOperand(1).getImm() == 1
                     : D.getOperand(1).getReg() == LinxV5::R0 &&
                           D.getOperand(2).getImm() == 1;
      }
      if ((StringRef(Config.Constraint) == "1" && !Unit) ||
          (StringRef(Config.Constraint) == "NonUnitM" && Unit))
        return false;
    }
    // A missing B.DIM command denotes the architectural per-block default of
    // 1. It can therefore satisfy a form whose source-level dimension is
    // required even though no physical dimension command was encoded.

    const unsigned OperandStart = Pos;
    SmallVector<bool, 32> Consumed(Body.size(), false);
    for (unsigned I : DimPositions)
      Consumed[I] = true;
    for (unsigned I = 0; I != OperandStart; ++I)
      Consumed[I] = true;
    if (DATRIndex != UINT_MAX && DATRIndex >= OperandStart)
      Consumed[DATRIndex] = true;
    if (FPATRIndex != UINT_MAX && FPATRIndex >= OperandStart)
      Consumed[FPATRIndex] = true;
    auto commandMatchesKind = [&](unsigned Position,
                                  TileMacroCommandKind Kind) {
      if (Position >= Body.size() || Consumed[Position])
        return false;
      if (Kind == TileMacroCommandKind::IOS)
        return Body[Position].getOpcode() == LinxV5::B_IOS;
      if (Kind == TileMacroCommandKind::IOR)
        return Body[Position].getOpcode() == LinxV5::B_IO;
      if (Kind == TileMacroCommandKind::ExecMask)
        return Body[Position].getOpcode() == LinxV5::B_IOR_EXEC_MASK ||
               Body[Position].getOpcode() == LinxV5::B_IOR_EXEC_MASK_DST;
      IOTShape Shape;
      return decodeIOTShape(Body[Position], Shape);
    };
    auto findCommand = [&](TileMacroCommandKind Kind) {
      for (unsigned I = OperandStart; I != Body.size(); ++I)
        if (commandMatchesKind(I, Kind))
          return I;
      return unsigned(Body.size());
    };
    auto markConsumed = [&](unsigned Begin, unsigned End) {
      for (unsigned I = Begin; I != End; ++I)
        Consumed[I] = true;
    };

    auto consumeRangeModifiers = [&](ArrayRef<unsigned> SourceMembers,
                                     int DestinationMember,
                                     unsigned DestinationSize,
                                     unsigned &Position) {
      bool SourceSeen[2] = {false, false};
      bool DestinationSeen = false;
      while (Position < Body.size()) {
        const MCInst &Modifier = Body[Position];
        if (Modifier.getOpcode() == LinxV5::B_SUBVIEW) {
          if (Modifier.getNumOperands() != 4)
            return false;
          unsigned SourceSelect = Modifier.getOperand(0).getImm();
          if (SourceSelect >= SourceMembers.size() || SourceSelect >= 2 ||
              SourceSeen[SourceSelect])
            return false;
          unsigned Member = SourceMembers[SourceSelect];
          if (!(TileMacroBindingMembers[Member].ModifierFlags & 1) ||
              Modifier.getOperand(3).getImm() == 0 ||
              Modifier.getOperand(3).getImm() > 12)
            return false;
          SourceSeen[SourceSelect] = true;
          ++Position;
          continue;
        }
        if (Modifier.getOpcode() == LinxV5::B_ASSEMBLE) {
          int AssembleMember = DestinationMember;
          if (AssembleMember < 0) {
            for (unsigned Member : SourceMembers)
              if (TileMacroBindingMembers[Member].ModifierFlags & 12) {
                AssembleMember = Member;
                break;
              }
          }
          if (Modifier.getNumOperands() != 5 || AssembleMember < 0 ||
              DestinationSeen ||
              !(TileMacroBindingMembers[AssembleMember].ModifierFlags &
                (DestinationMember >= 0 ? 2 : 12)))
            return false;

          // B.ASSEMBLE is a generation modifier.  Do not restrict folding to
          // the old INIT_LAST/WriterSizeCode=1 spelling: PTO-ISA #265 permits
          // INIT, MIDDLE, LAST and INIT_LAST, and the writer size is the
          // current writer extent (0..12), not a boolean parent-size marker.
          unsigned Init = Modifier.getOperand(0).getImm();
          unsigned Last = Modifier.getOperand(1).getImm();
          unsigned RegSrc = Modifier.getOperand(2).getReg();
          unsigned WriterSize = Modifier.getOperand(4).getImm();
          unsigned PhaseFlag = Last ? 8 : 4;
          if (Init > 1 || Last > 1 || RegSrc < LinxV5::R0 ||
              RegSrc > LinxV5::R23 || WriterSize > 12 ||
              (DestinationMember >= 0 &&
               (DestinationSize == 0 || DestinationSize > 12)) ||
              (DestinationMember < 0 && DestinationSize != 0))
            return false;
          if (DestinationMember < 0 &&
              !(TileMacroBindingMembers[AssembleMember].ModifierFlags &
                PhaseFlag))
            return false;

          // A single binder can carry only one generation phase.  The
          // generation may be continued by later bundles; this local check
          // deliberately preserves the phase in the folded macro rather than
          // pretending that an INIT is an INIT_LAST operation.
          DestinationSeen = DestinationMember >= 0;
          ++Position;
          continue;
        }
        break;
      }
      return true;
    };

    SmallVector<unsigned, 16> IOTPositions;
    bool SawMask = false;
    unsigned CommonMask = 0;
    for (unsigned C = 0; C != Form.NumCommands; ++C) {
      const auto &Expected = TileMacroCommands[Form.FirstCommand + C];
      SmallVector<unsigned, 8> Members;
      bool HasRequired = false;
      for (unsigned M = 0; M != Expected.NumMembers; ++M) {
        unsigned Member =
            TileMacroCommandMembers[Expected.FirstMember + M].BindingMember;
        const auto &Desc = TileMacroBindingMembers[Member];
        bool Enabled =
            !Desc.Condition || conditionEnabled(Desc.Condition, FPATR);
        if (!Enabled)
          continue;
        Members.push_back(Member);
        HasRequired |= !Desc.Optional && !Desc.Default;
        HasRequired |= Desc.Condition != nullptr;
      }
      if (Members.empty())
        continue;
      if (Expected.Kind == TileMacroCommandKind::IOT) {
        // CodeGen may compact adjacent source/source/destination schema roles
        // into one B.IOT. Validate the complete adjacent role set against that
        // record instead of requiring one physical B.IOT per catalog command.
        for (unsigned Next = C + 1;
             AllowAdjacentIOTCompaction && Next != Form.NumCommands; ++Next) {
          const auto &Adjacent =
              TileMacroCommands[Form.FirstCommand + Next];
          if (IndexedRange || Adjacent.Kind != TileMacroCommandKind::IOT)
            break;
          for (unsigned M = 0; M != Adjacent.NumMembers; ++M) {
            unsigned Member =
                TileMacroCommandMembers[Adjacent.FirstMember + M].BindingMember;
            const auto &Desc = TileMacroBindingMembers[Member];
            bool Enabled =
                !Desc.Condition || conditionEnabled(Desc.Condition, FPATR);
            if (!Enabled)
              continue;
            Members.push_back(Member);
            HasRequired |= !Desc.Optional && !Desc.Default;
            HasRequired |= Desc.Condition != nullptr;
          }
          C = Next;
        }
      }
      Pos = findCommand(Expected.Kind);
      if (Expected.Kind == TileMacroCommandKind::IOT) {
        if (Pos >= Body.size()) {
          if (HasRequired)
            return false;
          continue;
        }
        unsigned RequiredSources = 0, MaxSources = 0;
        bool RequiredDestination = false, AllowsDestination = false;
        for (unsigned Member : Members) {
          const auto *Binding = bindingForMember(Form, Member);
          bool Destination = Binding && isLocalDestination(Binding->Kind);
          if (Destination) {
            AllowsDestination = true;
            RequiredDestination |= !TileMacroBindingMembers[Member].Optional;
          } else {
            ++MaxSources;
            RequiredSources += !TileMacroBindingMembers[Member].Optional ||
                               TileMacroBindingMembers[Member].Condition;
          }
        }
        SmallVector<unsigned, 2> SourceMembers;
        int DestinationMember = -1;
        for (unsigned Member : Members) {
          const auto *Binding = bindingForMember(Form, Member);
          if (Binding && isLocalDestination(Binding->Kind))
            DestinationMember = Member;
          else
            SourceMembers.push_back(Member);
        }
        unsigned SeenSources = 0;
        bool SeenDestination = false;
        do {
          Pos = findCommand(TileMacroCommandKind::IOT);
          if (Pos >= Body.size())
            return false;
          IOTShape Actual;
          if (!decodeIOTShape(Body[Pos], Actual) ||
              SeenSources + Actual.Sources > MaxSources ||
              (Actual.Destination &&
               (!AllowsDestination || SeenDestination)))
            return false;
          // An emitted encoding names an exact physical grouping. In
          // particular, a packed parent binder must not also match its
          // split variant merely because their source counts add up.
          if ((!AllowAdjacentIOTCompaction || Form.Encoding ||
               StringRef(Operation->Mnemonic) == "TMATMUL") &&
              (Actual.Sources != MaxSources ||
               Actual.Destination != AllowsDestination))
            return false;
          if (!SawMask) {
            SawMask = true;
            CommonMask = Actual.Mask;
          } else if (CommonMask != Actual.Mask)
            return false;
          SmallVector<unsigned, 2> RangeSources;
          for (unsigned I = 0; I != Actual.Sources; ++I)
            RangeSources.push_back(SourceMembers[SeenSources + I]);
          unsigned CommandStart = Pos;
          IOTPositions.push_back(Pos++);
          if (!consumeRangeModifiers(
                  RangeSources,
                  Actual.Destination ? DestinationMember : -1,
                  Actual.Destination ? Body[CommandStart].getOperand(2).getImm()
                                     : 0,
                  Pos))
            return false;
          markConsumed(CommandStart, Pos);
          SeenSources += Actual.Sources;
          SeenDestination |= Actual.Destination;
        } while (SeenSources < RequiredSources ||
                 (RequiredDestination && !SeenDestination));
      } else if (Expected.Kind == TileMacroCommandKind::IOS) {
        for (unsigned Member : Members) {
          const auto *Binding = bindingForMember(Form, Member);
          bool Required = !TileMacroBindingMembers[Member].Optional ||
                          TileMacroBindingMembers[Member].Condition;
          if (Pos >= Body.size() || Body[Pos].getOpcode() != LinxV5::B_IOS) {
            if (Required)
              return false;
            continue;
          }
          bool Destination =
              Binding &&
              Binding->Kind == TileMacroBindingKind::SharedDestination;
          unsigned SizeCode = Body[Pos].getOperand(2).getImm();
          if (Destination != (SizeCode != 0))
            return false;
          unsigned Mask = Body[Pos].getOperand(1).getImm();
          if (!SawMask) {
            SawMask = true;
            CommonMask = Mask;
          } else if (CommonMask != Mask)
            return false;
          ++Pos;
          SmallVector<unsigned, 1> RangeSources;
          int RangeDestination = -1;
          if (Destination)
            RangeDestination = Member;
          else
            RangeSources.push_back(Member);
          unsigned CommandStart = Pos - 1;
          if (!consumeRangeModifiers(RangeSources, RangeDestination, SizeCode,
                                     Pos))
            return false;
          markConsumed(CommandStart, Pos);
        }
      } else {
        bool Present = commandMatchesKind(Pos, Expected.Kind);
        if (IndexedRange && Expected.Kind == TileMacroCommandKind::IOR) {
          if (!Present ||
              (Body[Pos].getOperand(2).getReg() == LinxV5::R0 &&
               Body[Pos].getOperand(3).getReg() == LinxV5::R0))
            return false;
          RangePosition = Pos;
        }
        if (IndexedRange && Expected.Kind == TileMacroCommandKind::ExecMask) {
          if (!Present || RangePosition == UINT_MAX || Pos != RangePosition + 1 ||
              !DATR || (DATR->getOperand(0).getImm() != 29 &&
                        DATR->getOperand(0).getImm() != 31))
            return false;
          // Eight-bit CUBE execution masks require two words; other admitted
          // indexed transfer widths require one. The final flag makes zero
          // selectors real mask words, not missing operands.
          unsigned Words = LinxV5Op::indexedTLSUMaskWords(DataType);
          auto knownDimension = [&](unsigned Slot) -> uint64_t {
            for (unsigned P : DimPositions) {
              const MCInst &Dim = Body[P];
              if (Dim.getOperand(0).getImm() != Slot)
                continue;
              if (Dim.getOpcode() == LinxV5::C_B_DIMI)
                return Dim.getOperand(1).getImm();
              return Dim.getOperand(1).getReg() == LinxV5::R0
                         ? Dim.getOperand(2).getImm()
                         : 1;
            }
            return 1;
          };
          if (!Words || Members.size() != Words ||
              !LinxV5Op::indexedTLSUMaskShapeLegal(
                  DataType, DATR->getOperand(0).getImm(),
                  knownDimension(1), knownDimension(0)))
            return false;
        }
        if (!Present) {
          if (HasRequired)
            return false;
          continue;
        }
        bool Allowed[5] = {false, false, false, false, false};
        bool Required[5] = {false, false, false, false, false};
        for (unsigned Member : Members) {
          const auto &Desc = TileMacroBindingMembers[Member];
          unsigned Slot = Desc.Slot == TileMacroMemberSlot::RegDst    ? 0
                          : Desc.Slot == TileMacroMemberSlot::RegSrc0 ? 1
                          : Desc.Slot == TileMacroMemberSlot::RegSrc1 ? 2
                          : Desc.Slot == TileMacroMemberSlot::RegSrc2 ? 3
                                                                      : 4;
          Allowed[Slot] = true;
          Required[Slot] = !Desc.Optional && !Desc.Default;
          Required[Slot] |= Desc.Condition != nullptr;
        }
        for (unsigned Slot = 0; Slot != 4; ++Slot) {
          bool SourceOnly = Body[Pos].getOpcode() == LinxV5::B_IOR_EXEC_MASK;
          bool Nonzero = !(SourceOnly && Slot == 0) &&
              Body[Pos].getOperand(SourceOnly ? Slot - 1 : Slot).getReg() !=
                  LinxV5::R0;
          if (IndexedRange && !(SourceOnly && Slot == 0) &&
              (Body[Pos].getOperand(SourceOnly ? Slot - 1 : Slot).getReg() < LinxV5::R0 ||
               Body[Pos].getOperand(SourceOnly ? Slot - 1 : Slot).getReg() > LinxV5::R23))
            return false;
          // A present IOR may explicitly bind the architectural zero GPR.
          // Missing required operands are rejected when the record is absent.
          if (Nonzero && !Allowed[Slot])
            return false;
        }
        unsigned CommandStart = Pos++;
        if (Allowed[4]) {
          if (Pos >= Body.size() || Body[Pos].getOpcode() != LinxV5::B_IO)
            return !Required[4] && Pos == Body.size();
          if (Body[Pos].getOperand(0).getReg() != LinxV5::R0 ||
              Body[Pos].getOperand(2).getReg() != LinxV5::R0 ||
              Body[Pos].getOperand(3).getReg() != LinxV5::R0)
            return false;
          ++Pos;
        }
        markConsumed(CommandStart, Pos);
      }
    }
    for (unsigned I = OperandStart; I != Body.size(); ++I)
      if (!Consumed[I])
        return false;
    for (unsigned I = 0; I != IOTPositions.size(); ++I) {
      IOTShape Shape;
      decodeIOTShape(Body[IOTPositions[I]], Shape);
      if (Shape.Last != (I + 1 == IOTPositions.size()))
        return false;
    }
    bool ScaleA = LinxV5Op::matrixMXTypeNeedsScale(DataType);
    unsigned BType = DataType;
    if (!Body.empty() && Body.front().getOpcode() == LinxV5::BDATR)
      BType = Body.front().getOperand(2).getImm();
    bool ScaleB = LinxV5Op::matrixMXTypeNeedsScale(BType);
    auto scaleConstraintSatisfied = [&](StringRef Constraint) {
      return Constraint == "NoMXScale"       ? !ScaleA && !ScaleB
             : Constraint == "MXScaleAOnly" ? ScaleA && !ScaleB
             : Constraint == "MXScaleBOnly" ? !ScaleA && ScaleB
             : Constraint == "BothMXScales" ? ScaleA && ScaleB
             : Constraint == "AtLeastOneMXScale" ? ScaleA || ScaleB
                                                    : true;
    };
    for (unsigned I = 0; I != Form.NumConfigs; ++I) {
      const auto &Config = TileMacroConfigs[Form.FirstConfig + I];
      // A constrained zero FPATR field must agree with the encoded value,
      // just as it does in macro assembly. An omitted FPATR defaults to zero.
      if (Config.Constraint && StringRef(Config.Constraint) == "0") {
        for (unsigned T = 0; T != Config.NumTargets; ++T) {
          const auto &Target =
              TileMacroConfigTargets[Config.FirstTarget + T];
          if (Target.Kind == TileMacroTargetKind::FPATR && FPATR &&
              FPATR->getOperand(unsigned(Target.Slot) -
                                unsigned(TileMacroTargetSlot::PreQuantMode))
                      .getImm() != 0)
            return false;
        }
      }
      if (Config.Constraint && StringRef(Config.Constraint) == "VectorParameter" &&
          (!FPATR || !LinxV5Op::tileMacroPreQuantVector(
                         FPATR->getOperand(0).getImm())))
        return false;
      if (Config.Constraint && StringRef(Config.Field) == "PostMode" &&
          StringRef(Config.Constraint) == "3" &&
          (!FPATR || FPATR->getOperand(1).getImm() != 3))
        return false;
      if (Config.Constraint && StringRef(Config.Field) == "CScale" &&
          StringRef(Config.Constraint) == "1" &&
          (!FPATR || !FPATR->getOperand(9).getImm()))
        return false;
      if (Config.Constraint && StringRef(Config.Constraint) == "AllPE" &&
          SawMask && CommonMask != 0xf)
        return false;
      if (Config.Constraint && !scaleConstraintSatisfied(Config.Constraint))
        return false;
    }
    return true;
  };

  const TileMacroFormDesc *MatchedForm = nullptr;
  unsigned FormIndex = 0;
  bool UsedAdjacentIOTCompaction = false;
  // The pinned catalog describes both the base operand plan and a legacy
  // *_MASK alias. Try the base spelling first, then the additional-input
  // plan. Both expand to the same physical header.
  const TileMacroOperationDesc *WithMask = nullptr;
  if (HeaderKind == TileMacroHeaderKind::TLSU) {
    if (Selector == LinxV5Op::MGATHER)
      WithMask = findTileMacroOperation("MGATHER_MASK");
    else if (Selector == LinxV5Op::MSCATTER)
      WithMask = findTileMacroOperation("MSCATTER_MASK");
  }
  for (const auto *Plan : {Operation, WithMask}) {
    if (!Plan || MatchedForm)
      break;
    Operation = Plan;
    // Prefer an explicit Encoding alternative with the exact physical grouping,
    // then the default form's exact grouping. An emitted matrix alternative can
    // share a grouping with the generic default form but names its transport
    // roles explicitly. Only try legacy adjacent-role compaction when neither
    // exact interpretation applies. Ambiguity within a priority remains an error.
    for (unsigned Pass = 0; Pass != 3; ++Pass) {
      const bool AllowAdjacentIOTCompaction = Pass == 2;
      MatchedForm = nullptr;
      for (unsigned I = 0; I != Operation->NumForms; ++I) {
        unsigned CandidateIndex = Operation->FirstForm + I;
        const auto &Candidate = TileMacroForms[CandidateIndex];
        if ((Pass == 0 && !Candidate.Encoding) ||
            (Pass == 1 && Candidate.Encoding))
          continue;
        if (NonCanonicalBoundary ||
            !matchesForm(Candidate, AllowAdjacentIOTCompaction))
          continue;
        if (MatchedForm)
          return false;
        MatchedForm = &TileMacroForms[CandidateIndex];
        FormIndex = CandidateIndex;
      }
      if (MatchedForm) {
        UsedAdjacentIOTCompaction = AllowAdjacentIOTCompaction;
        break;
      }
    }
  }
  if (!MatchedForm)
    return false;
  MI.clear();
  MI.setOpcode(LinxV5::PseudoTileMacroDisasm);
  MI.addOperand(MCOperand::createImm(FormIndex));
  MI.addOperand(MCOperand::createImm(DataType));
  MI.addOperand(MCOperand::createImm(Commands.size()));
  MI.addOperand(MCOperand::createImm(UsedAdjacentIOTCompaction));
  for (const MCInst &Command : Commands) {
    MI.addOperand(MCOperand::createImm(Command.getOpcode()));
    MI.addOperand(MCOperand::createImm(Command.getNumOperands()));
    for (const MCOperand &Operand : Command) {
      if (Operand.isReg()) {
        MI.addOperand(MCOperand::createImm(1));
        MI.addOperand(MCOperand::createImm(Operand.getReg()));
      } else if (Operand.isImm()) {
        MI.addOperand(MCOperand::createImm(0));
        MI.addOperand(MCOperand::createImm(Operand.getImm()));
      } else {
        return false;
      }
    }
  }
  Size = Offset;
  return true;
}

DecodeStatus LinxV5Disassembler::getInstruction(MCInst &MI, uint64_t &Size,
                                                ArrayRef<uint8_t> Bytes,
                                                uint64_t Address,
                                                raw_ostream &CS) const {
  const bool FoldTileMacros =
      useLinxV5TileMacroAliases() &&
      !STI.getFeatureBits()[LinxV5::FeatureCore4Smt2Placement];
  if (FoldTileMacros &&
      tryDecodeTileMacro(MI, Size, Bytes, Address, this, STI, *MCII))
    return MCDisassembler::Success;
  // A failed fold must not silently pass as macro-covered: report the
  // coverage gap and keep disassembling in physical form, so a single pass
  // over the image surfaces every uncovered TileOp.  The tool exits
  // non-zero if any report was issued.  Explicit no-tile-macros remains
  // available for a plain physical listing without reports.
  MI.clear();
  DecodeStatus Result =
      decodeOneLinxV5Instruction(MI, Size, Bytes, Address, this, STI);
  if (FoldTileMacros && Result != MCDisassembler::Fail) {
    switch (MI.getOpcode()) {
    case LinxV5::BSTART_TEPL_NoMode:
      LinxV5::reportUnfoldableTileOp("BSTART.TEPL", Address);
      break;
    case LinxV5::BSTART_TMA:
      LinxV5::reportUnfoldableTileOp("BSTART.TLSU", Address);
      break;
    case LinxV5::BSTART_CUBE:
      LinxV5::reportUnfoldableTileOp("BSTART.CUBE", Address);
      break;
    case LinxV5::BSTART_GMOV:
      LinxV5::reportUnfoldableTileOp("BSTART.GMOV", Address);
      break;
    case LinxV5::BSTART_TIMG2COL:
      LinxV5::reportUnfoldableTileOp("BSTART.TIMG2COL", Address);
      break;
    default: {
      StringRef OpcodeName = MCII->getName(MI.getOpcode());
      if (!OpcodeName.consume_front("BSTART_"))
        break;
      for (unsigned Index = 0; Index != TileMacroOperationCount; ++Index) {
        const TileMacroOperationDesc &Candidate = TileMacroOperations[Index];
        if ((Candidate.HeaderKind == TileMacroHeaderKind::TLSU ||
             Candidate.HeaderKind == TileMacroHeaderKind::CUBE) &&
            equalIgnoringUnderscores(OpcodeName, Candidate.Mnemonic)) {
          LinxV5::reportUnfoldableTileOp(
              Candidate.HeaderKind == TileMacroHeaderKind::TLSU
                  ? "BSTART.TLSU" : "BSTART.CUBE",
              Address);
          break;
        }
      }
      break;
    }
    }
  }
  return Result;
}
