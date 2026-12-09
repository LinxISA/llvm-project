# RUN: llvm-mc -triple=linx64v5 -show-encoding %s | FileCheck %s --check-prefix=ENC
# RUN: llvm-mc -triple=linx64v5 -filetype=obj %s -o %t
# RUN: llvm-objdump -d --no-show-raw-insn --disassembler-options=no-tile-macros %t | FileCheck %s --check-prefix=DIS
# RUN: clang --target=linx64v5 -c %s -o %t.clang
# RUN: llvm-objdump -d --no-show-raw-insn --disassembler-options=no-tile-macros %t.clang | FileCheck %s --check-prefix=DIS

BSTART.TLSU TLOAD, FP32
B.IOS ->S7<128B>
BSTOP

BSTART.CUBE TMATMUL, FP32
B.IOS S7.reuse
B.IOT last, ->T<128B>
BSTOP

# Former SA.OPEN/CLOSE prototype words are unassigned and must not decode.
.byte 0x2b, 0x80, 0x71, 0x08
.byte 0x2b, 0x00, 0x70, 0x0c

# A legacy all-PE source binder has nonzero former PEMode bits and is reserved.
.byte 0x13, 0x1e, 0x70, 0x00

# ENC: B.IOS ->S7<128B>{{.*}}encoding: [0x13,0x90,0x70,0x00]
# ENC: B.IOS S7.reuse{{.*}}encoding: [0x13,0x10,0x70,0x00]
# ENC: B.IOT ->t<128B>, last{{.*}}encoding: [0x13,0xe0,0x08,0x00]

# DIS: B.IOS ->S7<128B>
# DIS: B.IOS S7.reuse
# DIS: B.IOT ->t<128B>, last
# DIS-COUNT-3: <unknown>
