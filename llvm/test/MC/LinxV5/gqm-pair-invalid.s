# RUN: not llvm-mc -triple=linx64v5 -mattr=+gqm-pair -show-encoding %s 2>&1 | FileCheck %s

# CHECK-COUNT-2: error: HL.QMT is unavailable with +gqm-pair
# CHECK: error: unknown operand
hl.qmt a0, zero, ->a2
hl.qmt.inter a0, zero, ->a2
hl.qpush a0, a1, ->a2
