# RUN: not llvm-mc -triple=linx64v5 -show-encoding %s 2>&1 | FileCheck %s

# CHECK: error: paired HL.QPUSH requires +gqm-pair
# CHECK: error: Match Instruction Error!
hl.qpush [a0], a1, a2, ->a3
hl.qinit [a0], a1, ->a3
