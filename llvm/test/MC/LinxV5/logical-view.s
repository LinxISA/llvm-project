// RUN: llvm-mc -triple=linx64v5 -show-encoding %s | FileCheck %s --check-prefix=ENC
// RUN: llvm-mc -triple=linx64v5 -filetype=obj %s -o %t.o
// RUN: llvm-objdump -d --no-show-raw-insn %t.o | FileCheck %s --check-prefix=DIS

.text
B.VIEW Src0, [a0:, a1:].T
B.VIEW Src1, [:, a1]
B.VIEW Dst, [a0, :], INIT, LAST
B.VIEW Src0, [:,:]
B.VIEW Src1, [zero, zero].T
B.VIEW Dst, [a0:, a1:], LAST

// ENC: encoding: [0x43,0xc0,0x2d,0x86]
// ENC: encoding: [0x43,0x50,0x0d,0x06]
// ENC: encoding: [0x43,0xe0,0x2c,0xc0]
// ENC: encoding: [0x43,0xc0,0x0d,0x00]
// ENC: encoding: [0x43,0x50,0x0c,0x80]
// ENC: encoding: [0x43,0xe0,0x2d,0x46]
// DIS: B.VIEW Src0, [a0:, a1:].T
// DIS: B.VIEW Src1, [:, a1]
// DIS: B.VIEW Dst, [a0, :], INIT, LAST
// DIS: B.VIEW Src0, [:, :]
// DIS: B.VIEW Src1, [zero, zero].T
// DIS: B.VIEW Dst, [a0:, a1:], LAST
