# RUN: llvm-mc -triple=linx64v5 -filetype=obj %s -o %t
# RUN: llvm-objdump -d --no-show-raw-insn --mattr=+gqm-pair %t | FileCheck %s

# Legacy QMT is unavailable in paired mode.  The overlapping legacy bare
# QPUSH word is the valid paired PUSH with High=zero.
# CHECK: <unknown>
# CHECK-NEXT: hl.qpush{{.*}}[a0], a1, zero, {{.*}}->a2

.byte 0x0e,0x00,0x7d,0x02,0x01,0x00
.byte 0x0e,0x00,0x7d,0x12,0x31,0x00
