# RUN: llvm-mc -triple=linx64v5 -show-encoding %s | FileCheck %s --check-prefix=ENC
# RUN: llvm-mc -triple=linx64v5 -filetype=obj %s -o %t
# RUN: llvm-objdump -d --no-show-raw-insn --disassembler-options=no-tile-macros %t | FileCheck %s --check-prefix=DIS

BSTART.SYS FALL
SA.OPEN S7, r3
BSTOP

BSTART.TLSU TLOAD, FP32
B.IOS ->S7<128B>
BSTOP

BSTART.CUBE TMATMUL, FP32
B.IOS S7.reuse
B.IOT last, ->T<128B>
BSTOP

BSTART.SYS FALL
SA.CLOSE S7
BSTOP

# A legacy all-PE source binder has nonzero former PEMode bits and is reserved.
.byte 0x13, 0x1e, 0x70, 0x00

# ENC: sa.open S7, a1{{.*}}encoding: [0x2b,0x80,0x71,0x08]
# ENC: B.IOS ->S7<128B>
# ENC: B.IOS S7.reuse
# ENC: B.IOT ->t<128B>, last
# ENC: sa.close S7{{.*}}encoding: [0x2b,0x00,0x70,0x0c]

# DIS: sa.open S7, a1
# DIS: B.IOS ->S7<128B>
# DIS: B.IOS S7.reuse
# DIS: B.IOT ->t<128B>, last
# DIS: sa.close S7
# DIS: <unknown>
