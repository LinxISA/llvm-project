//===-- LinxV5BaseInfo.h - Top level definitions for LinxV5 MC -*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file contains small standalone enum definitions for the LinxV5 target
// useful for the compiler back-end and the MC libraries.
//
//===----------------------------------------------------------------------===//
#ifndef LLVM_LIB_TARGET_LINXV5_MCTARGETDESC_LINXBASEINFO_H
#define LLVM_LIB_TARGET_LINXV5_MCTARGETDESC_LINXBASEINFO_H

#include "MCTargetDesc/LinxV5MCTargetDesc.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/ADT/StringSwitch.h"
#include "llvm/MC/MCInstrDesc.h"
#include "llvm/MC/SubtargetFeature.h"
#include "llvm/Support/LinxV5ISAInfo.h"
#include "llvm/Support/MachineValueType.h"

namespace llvm {

// LinxV5II - This namespace holds all of the target specific flags that
// instruction info tracks. All definitions must match LinxV5InstrFormats.td.
namespace LinxV5Shareability {
// Returns zero for an excluded or unsupported base opcode.
unsigned scopedOpcode(unsigned Base, unsigned Scope);
unsigned codegenOpcode(unsigned Base, unsigned Scope);
unsigned baseOpcode(unsigned Scoped);
constexpr uint64_t Marker = 1ULL << 22;
inline bool isScoped(uint64_t Flags) { return Flags & Marker; }
} // namespace LinxV5Shareability

namespace LinxV5II {
enum TII {
  // {0~7} For MC Fix-up
  InstFormatDefault = 0,
  InstFormat_ADDI = 1,
  InstFormat_StoreI_UnScaled = 2,
  InstFormat_LoadI_UnScaled = 3,
  InstFormat_SIMT_BRANCH = 4,
  InstFormat_SIMT_JUMP = 5,
  InstFormat_REDUCE = 6,
  InstFormat_Load_Symbol = 7,
  InstFormat_Store_Symbol = 8,
  InstFormat_BRANCH = 9,
  InstFormat_Load_Symbol_TARGET_42 = 10,
  InstFormat_Store_Symbol_TARGET_42 = 11,
  InstFormat_BRANCH_22 = 12,
  InstFormat_Load_Symbol_TARGET_29 = 13,
  InstFormat_Store_Symbol_TARGET_29 = 14,
  InstFormatFP = 15,
  InstFormat_STACK_SIZE = 16,

  InstFormat_BSTART_First = 32,
  InstFormat_BSTART_WITH_TARGET_12 = InstFormat_BSTART_First,
  InstFormat_BSTART_WITHOUT_TARGET_16 = InstFormat_BSTART_First + 1,
  InstFormat_BSTART_WITH_TARGET_17 = InstFormat_BSTART_First + 2,
  InstFormat_BSTART_WITH_TARGET_25 = InstFormat_BSTART_First + 3,
  InstFormat_BSTART_WITH_TARGET_29 = InstFormat_BSTART_First + 4,
  InstFormat_BSTART_WITH_TARGET_42 = InstFormat_BSTART_First + 5,
  InstFormat_BSTART_WITHOUT_TARGET_32 = InstFormat_BSTART_First + 6,
  InstFormat_BSTART_Last = InstFormat_BSTART_First + 32,

  InstFormatBlockModifier = 64,

  InstFormatMask = 255,

  // {8~15} For PE Type
  PETypeShift = 8,
  PET_STD = 0b00000001 << PETypeShift,
  PET_FP = 0b00000010 << PETypeShift,
  PET_SYS = 0b00000100 << PETypeShift,
  PET_FVEC = 0b00001000 << PETypeShift,
  PET_ALL = 255 << PETypeShift,
  PETypeMark = 255 << PETypeShift,

  // {16~19} For TileOp Property
  TOP_Not = 1ULL << 16, // not tile op
  TOP_VEC = 2ULL << 16,
  TOP_MTC = 3ULL << 16,
  TOP_CUBE = 4UL << 16,
  TOP_TEPL = 5UL << 16,
  TileOpPropertyMask = ((1ULL << 4) - 1) << 16,

  // {48~63} for constraint
  ConstraintShift = 47,
  IsHeaderOnlyMask = 1ULL << (ConstraintShift + 1),
  IsDisassembleOnlyMask = 1ULL << (ConstraintShift + 2),
  HasDepOutputMask = 1ULL << (ConstraintShift + 3),
};

// Helper functions to read TSFlags.

static inline bool isTileOpAtVEC(uint64_t TSFlags) {
  return (TSFlags & TileOpPropertyMask) == TOP_VEC;
}

static inline bool isTileOpAtMTC(uint64_t TSFlags) {
  return (TSFlags & TileOpPropertyMask) == TOP_MTC;
}

static inline bool isTileOpAtCUBE(uint64_t TSFlags) {
  return (TSFlags & TileOpPropertyMask) == TOP_CUBE;
}

static inline bool isTileOpAtTEPL(uint64_t TSFlags) {
  return (TSFlags & TileOpPropertyMask) == TOP_TEPL;
}

static inline bool isTileOp(uint64_t TSFlags) {
  return isTileOpAtVEC(TSFlags) || isTileOpAtMTC(TSFlags) ||
         isTileOpAtCUBE(TSFlags) || isTileOpAtTEPL(TSFlags);
}

static inline bool isHeaderOnly(uint64_t TSFlags) {
  return (TSFlags & IsHeaderOnlyMask);
}

/// \returns the format of the instruction.
static inline unsigned getFormat(uint64_t TSFlags) {
  return (TSFlags & InstFormatMask);
}

static inline bool isBSTART(uint64_t TSFlags) {
  unsigned Format = getFormat(TSFlags);
  return Format >= InstFormat_BSTART_First && Format <= InstFormat_BSTART_Last;
}

static inline bool isBlockModifier(uint64_t TSFlags) {
  return getFormat(TSFlags) == InstFormatBlockModifier ||
         getFormat(TSFlags) == InstFormat_STACK_SIZE;
}

static inline bool isMicroInstr(uint64_t TSFlags) {
  return !isHeaderOnly(TSFlags) && getFormat(TSFlags) < InstFormat_BSTART_First;
}

static inline bool isFPInstr(uint64_t TSFlags) {
  return getFormat(TSFlags) == InstFormatFP;
}

// Helper functions to get PE_Type.
static inline unsigned getPEMask(uint64_t TSFlags) {
  unsigned Mask = (TSFlags & PETypeMark);
  if (Mask == 0) {
    // llvm backend instructions
    Mask = PET_ALL;
  }
  return Mask;
}

static inline unsigned evalPETypeFromMask(unsigned Mask) {
  return 1 << countTrailingZeros(Mask);
}

static inline unsigned evalPEType(uint64_t TSFlags) {
  return evalPETypeFromMask(getPEMask(TSFlags));
}

// LinxV5 Specific Machine Operand Flags
enum TOF {
  MO_None = 0,
  MO_TPCREL = 1,
  MO_CALL = 2,
  MO_TPREL_LO = 3,
  MO_TPREL_HI = 4,
  MO_TPCREL_LO = 5,
  MO_TPCREL_HI = 6,
  MO_TPREL = 7,

  // Used to differentiate between target-specific "direct" flags and "bitmask"
  // flags. A machine operand can only have one "direct" flag, but can have
  // multiple "bitmask" flags.
  MO_DIRECT_FLAG_MASK = 31
};
} // namespace LinxV5II

// B.IOT/B.IOS SizeCode / PEMode helpers (PTO-ISA commit 1e91bf9, ADR 0069).
//
// SizeCode  : 4-bit, Inst{18-15}. 0 is the source-only encoding; B.IOT
//             destination uses 1..12 (128 B..256 KiB per PE), B.IOS
//             destination uses 1..12 (128 B..256 KiB per core-wide object); 13..15 are
//             reserved.
//
// PEMode    : 3-bit, Inst{11-9}. The common decoder expands it to a fixed
//             four-PE semantic mask (PE0 sits at bit 3):
//               0->0000  1->1000(PE0)  2->0100(PE1)  3->0010(PE2)
//               4->0001(PE3)  5->1100(PE0+PE1)  6->1110(PE0+PE1+PE2)
//               7->1111(all)
//             Masks with no PEMode (0011,0101,0110,0111,1001,1010,1011,1101)
//             are not encodable and must be rejected.
namespace LinxV5SizeCode {
constexpr unsigned LocalMaxSizeCode = 12;   // B.IOT destination 1..12
constexpr unsigned SharedMaxSizeCode = 12;  // B.IOS destination 1..12
constexpr unsigned ReservedMinSizeCode = 13;

/// SizeCode value -> per-PE bytes (128 * 2^(code-1)). Code must be 1..12.
inline uint64_t bytesForSizeCode(unsigned Code) {
  return 128ULL << (Code - 1);
}

/// Per-PE bytes -> SizeCode, or None if not a legal power of two size.
/// 128 B -> code 1, 256 B -> code 2, ..., 256 KiB -> code 12.
inline Optional<unsigned> sizeCodeForBytes(uint64_t Bytes) {
  if (Bytes < 128 || !isPowerOf2_64(Bytes))
    return None;
  unsigned Code = Log2_64(Bytes) - 6; // 128 -> 1
  if (Code > SharedMaxSizeCode)
    return None;
  return Code;
}

/// Canonical size text for SizeCode 0..12 ("0B","128B",..,"256KB").
inline StringRef sizeCodeToString(unsigned Code) {
  static constexpr const char *Sizes[] = {
      "0B",    "128B", "256B", "512B",  "1KB",   "2KB",  "4KB",
      "8KB",   "16KB", "32KB", "64KB",  "128KB", "256KB"};
  if (Code < sizeof(Sizes) / sizeof(Sizes[0]))
    return Sizes[Code];
  return "?";
}
} // namespace LinxV5SizeCode

namespace LinxV5PEMode {

/// PEMode value -> 4-bit semantic mask (bit 3 is PE0).
constexpr unsigned MaskForMode[8] = {0, 8, 4, 2, 1, 12, 14, 15};

/// 4-bit semantic mask -> PEMode, or None if the mask has no PEMode.
inline Optional<unsigned> modeForMask(unsigned Mask) {
  for (unsigned Mode = 0; Mode < 8; ++Mode)
    if (MaskForMode[Mode] == Mask)
      return Mode;
  return None;
}

/// PEMode value -> 4-bit semantic mask. Mode must be 0..7.
inline unsigned maskForMode(unsigned Mode) {
  assert(Mode < 8 && "PEMode must be 0..7");
  return MaskForMode[Mode];
}
} // namespace LinxV5PEMode

namespace LinxV5TileCall {
struct TileCallEntry {
  int dNum;
  int uNum;
  int RegList;
  int SizeR;
  int MCall;
  int DSrc;
  int DDst;
  int StackIsReg;
  unsigned Insn;
};

#define GET_TileCallTable_DECL
#include "LinxV5GenSearchableTables.inc"
} // namespace LinxV5TileCall

namespace LinxV5Op {
// PTO FPATR numeric modes are not the old abstract none/scalar/vector
// values. F322F16 (1) and F322BF16 (16) require no parameter binder.
inline bool tileMacroPreQuantScalar(unsigned Mode) {
  switch (Mode) {
  case 3: case 5: case 13: case 17: case 19: case 24:
  case 25: case 26: case 27: case 32: case 34: case 35:
    return true;
  default: return false;
  }
}
inline bool tileMacroPreQuantVector(unsigned Mode) {
  switch (Mode) {
  case 2: case 4: case 12: case 18: case 20: case 23:
  case 28: case 33: case 36: case 37: case 38: case 39:
    return true;
  default: return false;
  }
}

enum SrcRType {
  NONE,
  SW,
  UW,
  NEG,
  NOT,
};

struct NONETraits {
  static constexpr const char *Asm = "";
  static constexpr const SrcRType Type = SrcRType::NONE;
};

struct SWTraits {
  static constexpr const char *Asm = ".sw";
  static constexpr const SrcRType Type = SrcRType::SW;
};

struct UWTraits {
  static constexpr const char *Asm = ".uw";
  static constexpr const SrcRType Type = SrcRType::UW;
};

struct NEGTraits {
  static constexpr const char *Asm = ".neg";
  static constexpr const SrcRType Type = SrcRType::NEG;
};

struct NOTTraits {
  static constexpr const char *Asm = ".not";
  static constexpr const SrcRType Type = SrcRType::NOT;
};

enum SIMTIntSrcRegType {
  SIMT_INT_SRC_REG_TYPE_UD = 0,
  SIMT_INT_SRC_REG_TYPE_UW = 1,
  SIMT_INT_SRC_REG_TYPE_UH = 2,
  SIMT_INT_SRC_REG_TYPE_UB = 3,
  SIMT_INT_SRC_REG_TYPE_SD = 4,
  SIMT_INT_SRC_REG_TYPE_SW = 5,
  SIMT_INT_SRC_REG_TYPE_SH = 6,
  SIMT_INT_SRC_REG_TYPE_SB = 7,
  SIMT_INT_SRC_REG_TYPE_NONE // default
};

enum SIMTFloatSrcRegType {
  SIMT_FLOAT_SRC_REG_TYPE_FD = 0,
  SIMT_FLOAT_SRC_REG_TYPE_FS = 1,
  SIMT_FLOAT_SRC_REG_TYPE_FH = 2,
  SIMT_FLOAT_SRC_REG_TYPE_FB = 3,
  SIMT_FLOAT_SRC_REG_TYPE_BF = 6,
  SIMT_FLOAT_SRC_REG_TYPE_FLB = 7,
  SIMT_FLOAT_SRC_REG_TYPE_NONE // default
};

enum SIMTDstRegType {
  SIMT_INT_DST_REG_TYPE_D = 0,
  SIMT_INT_DST_REG_TYPE_W = 1,
  SIMT_INT_DST_REG_TYPE_H = 2,
  SIMT_INT_DST_REG_TYPE_B = 3,
  SIMT_INT_DST_REG_TYPE_NONE // default
};

enum BranchType {
  EMPTY = 0,
  FALL,
  DIRECT,
  COND,
  CALL,
  IND,
  ICALL,
  RET,
};

enum AttrType {
  NONEATTR = 0,
  RL = 0b1,
  AQ = 0b10,
  AQRL = 0b11,
  ATOMIC = 0b100,
  FAR = 0b1000,
  TRAP = 0b10000
};

enum ArgFormat {
#define TRANS(NAME, CODE) NAME = CODE,
#include "LinxV5TileTrans.def"
#undef TRANS
};

// Persistent CUBE cell layout classes carried by Local Matrix descriptors
// (ADR-0071). The GM<->Local transport selectors ND2M32/ND2M16/ND2N8 (load)
// and M322ND/M162ND/N82ND (store) install or read these classes.
enum class CubeLayoutClass { None, M16, M32, N8 };

/// CUBE layout class for a B.DATR Layout transport code (21..26); None for
/// any other code. 21/24 -> M32, 22/25 -> M16, 23/26 -> N8.
inline CubeLayoutClass tileDataLayoutCubeLayout(unsigned Code) {
  switch (Code) {
  case ArgFormat::ND2M32:
  case ArgFormat::M322ND:
    return CubeLayoutClass::M32;
  case ArgFormat::ND2M16:
  case ArgFormat::M162ND:
    return CubeLayoutClass::M16;
  case ArgFormat::ND2N8:
  case ArgFormat::N82ND:
    return CubeLayoutClass::N8;
  default:
    return CubeLayoutClass::None;
  }
}

/// True if Code is one of the six CUBE transport selectors (21..26).
inline bool isCubeConversion(unsigned Code) {
  return tileDataLayoutCubeLayout(Code) != CubeLayoutClass::None;
}

inline bool isWeightLayout(unsigned Code) {
  return Code == ArgFormat::OHWI2NK || Code == ArgFormat::OIHW2NK;
}

/// True if Code is a GM->Local CUBE transport selector (21..23) for TLOAD.
inline bool isCubeLoadConversion(unsigned Code) {
  return Code >= ArgFormat::ND2M32 && Code <= ArgFormat::ND2N8;
}

/// True if Code is a Local->GM CUBE transport selector (24..26) for TSTORE.
inline bool isCubeStoreConversion(unsigned Code) {
  return Code >= ArgFormat::M322ND && Code <= ArgFormat::N82ND;
}

/// CUBE_M32/M16 <-> Shared ND transports accepted by Function 2 TMOV.
/// N8 transports (23/26) remain exclusive to TLOAD/TSTORE.
inline bool isCubeTMovConversion(unsigned Code) {
  return Code == ArgFormat::ND2M32 || Code == ArgFormat::ND2M16 ||
         Code == ArgFormat::M322ND || Code == ArgFormat::M162ND;
}

enum Canon { NORMAL_CANON = 0, CANON = 1, EMPTY_Canon };

enum Sat { NOSAT = 0, SAT = 1, EMPTY_Sat };

enum ByteID { BYTE0 = 0, BYTE1 = 1, BYTE2 = 2, BYTE3 = 3, EMPTY_ByteID };

enum RMode {
#define RMODE(NAME, CODE) NAME = CODE,
#include "LinxV5TileRMode.def"
#undef RMODE
};

enum DataType {
  FP64 = 0,
  FP32 = 1,
  TF32 = 2,
  HF32 = 3,
  FP16 = 4,
  BF16 = 5,
  HiF8 = 6,
  e4m3 = 7,
  e5m2 = 8,
  e3m2 = 9,
  e2m3 = 10,
  e2m1x2 = 11,
  e1m2x2 = 12,
  e8m0 = 13,
  HiF4x2 = 14,
  e6m2 = 15,
  rcpe6m2 = 21,
  S64 = 16,
  S32 = 17,
  S16 = 18,
  S8 = 19,
  S4x2 = 20,
  U64 = 24,
  U32 = 25,
  U16 = 26,
  U8 = 27,
  U4x2 = 28,
  EMPTY_DataType = 31
};

inline bool atomicTStoreDataTypeLegal(unsigned Operation, unsigned Type) {
  if (Operation >= 6)
    return Operation <= 7 && Type == U32;
  if (Operation >= 3)
    return Type == U32 || Type == U64;
  if (Operation >= 1)
    return Type == S32 || Type == S64 || Type == U32 || Type == U64;
  return Type == FP16 || Type == BF16 || Type == FP32 || Type == FP64 ||
         Type == S32 || Type == U32 || Type == U64;
}

// Predicate-GPR carrier widths admitted by the indexed TLSU schema.
// Zero means the dtype has no GPR execution-mask carrier.
inline unsigned indexedTLSUMaskWords(unsigned Type) {
  switch (Type) {
  case FP64: case FP32: case TF32: case HF32: case FP16: case BF16:
  case S64: case S32: case S16: case U64: case U32: case U16:
    return 1;
  case e4m3: case e5m2: case S8: case U8:
    return 2;
  default:
    return 0;
  }
}

// The GPR predicate maps a bounded number of columns across 16 or 32 rows.
// Callers substitute one for a runtime dimension whose value is unknown.
inline bool indexedTLSUMaskShapeLegal(unsigned Type, unsigned Layout,
                                      uint64_t Rows, uint64_t Columns) {
  unsigned Words = indexedTLSUMaskWords(Type);
  if (!Words || (Layout != 29 && Layout != 31))
    return false;
  unsigned RowBits = Layout == 29 ? 32 : 16;
  bool Is32Bit = Type == FP32 || Type == TF32 || Type == HF32 ||
                 Type == S32 || Type == U32;
  unsigned Fields = Layout == 29 || Is32Bit ? 2 : 4;
  return Rows && Rows <= RowBits && Columns && Columns <= Fields * Words;
}

/// Matrix-MX primary types and their scale contract.  HiF4x2 is a Matrix-MX
/// input type with a 64-element raw U32 scale word; the other scaled MX
/// inputs use 32-element E8M0 groups.  These helpers deliberately describe
/// operand typing only; scale tile shape and CUBE cell descriptor legality
/// remain a higher-level tile contract.
inline bool isMatrixMXPrimaryType(unsigned Type) {
  return Type == FP16 || Type == BF16 || Type == e4m3 || Type == e5m2 ||
         Type == e2m1x2 || Type == e1m2x2 || Type == HiF4x2;
}

inline bool matrixMXTypeNeedsScale(unsigned Type) {
  return isMatrixMXPrimaryType(Type) && Type != FP16 && Type != BF16;
}

inline unsigned matrixMXScaleGroupSize(unsigned Type) {
  if (!matrixMXTypeNeedsScale(Type))
    return 0;
  return Type == HiF4x2 ? 64 : 32;
}

inline unsigned matrixMXScaleCarrierType(unsigned Type) {
  if (!matrixMXTypeNeedsScale(Type))
    return EMPTY_DataType;
  return Type == HiF4x2 ? U32 : e8m0;
}

enum PadValue { Zero = 0, Max = 1, Min = 2, Null = 3, EMPTY_PadValue };

enum TileOPMode {
  VS8 = 0b00,
  VS16 = 0b01,
  VS32 = 0b10,
  VS64 = 0b11,
  EMPTY_TileOPMode
};

enum CmpMode { EQ = 0, NE = 1, LT = 2, GT = 3, LE = 4, GE = 5, EMPTY_CmpMode };
enum TEPLMode { gprs = 0b00, tile = 0b01, EMPTY_TEPLMode };

enum TileOPTMA {
  TLOAD = 0,
  TSTORE = 1,
  TMOV = 2,
  TPREFETCH = 3,
  MGATHER = 4,
  MSCATTER = 5,
  // 6 and 7 are reserved. An extra B.IOT input selects masking.
  // PTO v0.58 TLSU Function assignments. Shared movement uses TMOV=2;
  // Function 13 is reserved in the TLSU selector space. GMOV has its own
  // BSTART.GMOV encoding and is not a TileOPTMA selector.
  MGATHER_CAS = 8,
  MGATHER_EXCH = 9,
  MGATHER_MAX = 10,
  MGATHER_MIN = 11,
  MGATHER_ADD = 12,
  MGATHER_INC = 14,
  MGATHER_DEC = 15,
  MGATHER_AND = 16,
  MGATHER_OR = 17,
  MGATHER_XOR = 18,
  MSCATTER_MAX = 19,
  MSCATTER_MIN = 20,
  MSCATTER_ADD = 21,
  MSCATTER_INC = 22,
  MSCATTER_DEC = 23,
  MSCATTER_AND = 24,
  MSCATTER_OR = 25,
  MSCATTER_XOR = 26,
  MSCATTER_POPC = 27,
  // PTO 0.58.6 TLSU Function 28: standalone BSTART.TIMG2COL carrier.
  TIMG2COL = 28,
  EMPTY_TileOPTMA
};

enum DREnum { MR = 0, DR = 1, EMPTY_DREnum };

enum TileOPCUBE {
  // DavinciOO v5 active Matrix Functions (per
  // DavinciOO_intrinsic_changes_since_3b4fe5e.md):
  //   TMATMUL 0, TMATMUL.BIAS 1, TMATMUL.ACC 2,
  //   TMATMULMX 4, TMATMULMX.BIAS 5, TMATMULMX.ACC 6,
  //   TGEMV 16, TGEMV.BIAS 17, TGEMV.ACC 18,
  //   TGEMVMX 20, TGEMVMX.BIAS 21, TGEMVMX.ACC 22.
  // Function 3, 7, 8, 9-15, 19 are reserved/illegal. Function 8 was legacy
  // ACCCVT (removed); 9-14 were the deleted TMATMUL*_FIXP profile and must
  // never be remapped to a public operation.
  MAMULB = 0,
  MAMULBAC = 1,
  MAMULB_ACC = 2,
  MAMULBMX = 4,
  MAMULBMXAC = 5,
  MAMULBMX_ACC = 6,
  TGEMV = 16,
  TGEMV_BIAS = 17,
  TGEMV_ACC = 18,
  TGEMVMX = 20,
  TGEMVMX_BIAS = 21,
  TGEMVMX_ACC = 22,
  EMPTY_TileOPCUBE
};

enum TileOPTEPL {
  TADD = 0x000,
  TSUB = 0x001,
  TMUL = 0x002,
  TDIV = 0x003,
  TREM = 0x004,
  TAND = 0x006,
  TOR = 0x007,
  TXOR = 0x008,
  TSHL = 0x009,
  TSHR = 0x00a,
  TLEA = 0x02e,
  ESAVE = 0b1111110,
  ERCOV = 0b1111111,
  EMPTY_TileOPTEPL
};

enum FenceFlag {
  FF_MEMR = 1 << 0,
  FF_MEMW = 1 << 1,
  FF_DEVO = 1 << 2,
  FF_DEVI = 1 << 3,
  FF_MASK = 15
};

enum WithTargetBranchType {
  DIRECT_TARGET = 1,
  CALL_TARGET = 1,
  COND_TARGET,
};

enum OperandType : unsigned {
  OPERAND_FIRST_LinxV5_IMM = MCOI::OPERAND_FIRST_TARGET,
  OPERAND_UIMM4 = OPERAND_FIRST_LinxV5_IMM,
  OPERAND_UIMM1,
  OPERAND_UIMM2,
  OPERAND_UIMM3,
  OPERAND_UIMM3_64,
  OPERAND_UIMM5,
  OPERAND_UIMM5_32,
  OPERAND_UIMM6,
  OPERAND_UIMM6_64,
  OPERAND_UIMM7,
  OPERAND_UIMM8,
  OPERAND_UIMM12,
  OPERAND_UIMM15,
  OPERAND_UIMM16,
  OPERAND_UIMM17,
  OPERAND_UIMM19,
  OPERAND_UIMM24,
  OPERAND_UIMM32,
  OPERAND_SIMM64,
  OPERAND_SIMM24,
  OPERAND_SIMM12,
  OPERAND_SIMM11,
  OPERAND_SIMM10,
  OPERAND_UIMM10,
  OPERAND_SIMM14,
  OPERAND_UIMM14,
  OPERAND_SIMM9,
  OPERAND_SIMM8,
  OPERAND_SIMM7,
  OPERAND_SIMM6,
  OPERAND_SIMM5,
  OPERAND_SIMM4,
  OPERAND_SIMM3,
  OPERAND_NOT_SIMM12,
  OPERAND_SIMM20,
  OPERAND_SIMM32,
  OPERAND_UIMM20,
  OPERAND_UIMMLOG2XLEN,
  OPERAND_LAST_LinxV5_IMM = OPERAND_UIMMLOG2XLEN
};
} // namespace LinxV5Op

namespace LinxV5ABI {

enum ABI { ABI_LP64, ABI_Unknown };

// Returns the target ABI, or else a StringError if the requested ABIName is
// not supported for the given TT and FeatureBits combination.
ABI computeTargetABI(const Triple &TT, FeatureBitset FeatureBits,
                     StringRef ABIName);

ABI getTargetABI(StringRef ABIName);

// Returns the register used to hold the stack pointer after realignment.
MCRegister getBPReg();

} // namespace LinxV5ABI

namespace LinxV5Features {

// Validates if the given combination of features are valid for the target
// triple. Exits with report_fatal_error if not.
void validate(const Triple &TT, const FeatureBitset &FeatureBits);

} // namespace LinxV5Features

} // namespace llvm

#endif
