# RUN: llvm-mc -triple=linx64v5 -show-encoding %s | FileCheck %s
# RUN: llvm-mc -triple=linx64v5 -filetype=obj %s -o - \
# RUN:   | llvm-objdump -d --disassembler-options=no-tile-macros --no-show-raw-insn - | FileCheck --check-prefix=DIS %s

# Assigned memory conversion layouts may share B.DATR with destination type,
# padding and rounding. Direct Local codes 29/31 are covered by the reserved
# layout negative tests and do not appear here.
BSTART.TLSU TLOAD, FP32
# CHECK: B.DATR ND2M32, e8m0, Null, RTM
# DIS: B.DATR ND2M32, e8m0, Null, RTM
B.DATR ND2M32, e8m0, Null, RTM

BSTART.TLSU TLOAD, FP32
# CHECK: B.DATR ND2M16, BF16, Null, RNE
# DIS: B.DATR ND2M16, BF16, Null, RNE
B.DATR ND2M16, BF16, Null, RNE

BSTART.TLSU TSTORE, FP32
# CHECK: B.DATR M322ND, e8m0, Null, RTM
# DIS: B.DATR M322ND, e8m0, Null, RTM
B.DATR M322ND, e8m0, Null, RTM

# Weight layout remains a TLOAD-only memory-side meaning.
BSTART.TLSU TLOAD, FP32
# CHECK: B.DATR OHWI2NK.normal, Zero
# DIS: B.DATR OHWI2NK.normal, Zero
B.DATR 10, DTYPE_NONE, Zero
