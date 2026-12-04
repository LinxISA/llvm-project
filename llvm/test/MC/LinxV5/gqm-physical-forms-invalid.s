# RUN: not llvm-mc -triple=linx64v5 -show-encoding %s 2>&1 | FileCheck %s

# CHECK: error: unknown operand
# CHECK: error: Match Instruction Error!
hl.qmt.i a0, ->a2
hl.qpop a0, ->a2
